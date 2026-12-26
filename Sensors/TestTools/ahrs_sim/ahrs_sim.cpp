// ahrs_sim.cpp - flies a simulated aircraft and compares the attitude filters with the truth.
//
// OLD is the Adafruit NXP filter fed the way IMU_AHRS 1.0.19 does it (m/s^2, fixed 10 ms).
// NEW is Sensors/Libraries/AttitudeFilter.
// FOS is the method of FlyONSPEED (OnSpeed-Gen2, AHRS.ino): airspeed correction in front of a Madgwick filter. No heading.
// ./run.sh        every test, OLD, NEW and FOS
// ./run.sh 24     NEW and FOS, 24 different noise patterns, worst values
// ./run.sh before the sensor dropout tests as the module and the filter handled them up to IMU_AHRS 1.0.25 (a gap in
//                 the readings counted as 0.1 s, no heading set when the compass returns), and the starts in flight as up
//                 to 1.0.26 (the attitude sent after 10 readings), to see what the handling is worth
// Exit code 1 if NEW misses a limit.

#include "Arduino.h"
#include "Adafruit_AHRS_Madgwick.h"
#include "Adafruit_AHRS_NXPFusion.h"
#include "AttitudeFilter.h"
#include <functional>
#include <future>
#include <memory>
#include <random>
#include <string>
#include <vector>

#define VERSION "1.0.5"

static const double D2R = M_PI / 180, G = 9.80665, KT = 0.514444;
static const double FIELD = 53.0, DIP = 69.5 * D2R;     // assumed: about southern Ontario, not measured

struct State { double hdg, roll, pitch, v; };           // rad, m/s
struct Sensors {                                        // errors given to the simulated sensors
    double gyroScale = 1.01, period = 0.0103;           // 1 % gyro scale error, loop 3 % slower than 10 ms
    double gyroBias[3] = {0.05, -0.08, 0.10};           // deg/s, what is left after calibration
    double zeroShift = 0;                               // deg/s, the yaw zero moves by this between 60 and 120 s (warming up)
    double hardIron[3] = {0, 0, 0};                     // uT, a wrong compass: a magnet fixed to the board
    double vibration = 0.5;                             // m/s^2 rms
    double parkedVibration = 0.02;                      // m/s^2 rms below 5 m/s (engine off)
    double speedError = 1.05;                           // airspeed 5 % high
    double tasRatio = 1;                                // true airspeed / indicated airspeed (1.13 at 8,000 ft density altitude)
    double noseUp = 0;                                  // deg, nose above the flight path (angle of attack)
    double slip = 0;                                    // deg, steady sideslip while banked
    double boardTilt = 0;                               // deg, board mounted rolled and pitched by this much
    double gustSpeed = 0;                               // m/s rms, sideways and vertical gusts of about 4 s; the aircraft
                                                        // follows them in about 1 s (4.5 m/s gives 0.2 g rms)
    double push = 0;                                    // m/s^2 rms, a wandering push that never averages out. Harsher than
                                                        // real air: the aircraft would drift sideways without limit
};
// AIRSPEED is the indicated airspeed (0x28), TRUE_AIRSPEED the one the AIR module works out (0x2A)
enum SpeedMode { AIRSPEED, TRUE_AIRSPEED, GPS_WIND, NONE, PITOT_BLOCKED };
struct Test {
    std::string name;
    double v;                                           // m/s at the start
    double length;                                      // s of manoeuvre
    std::function<void(double, State &, double)> fly;   // t, state, dt
    SpeedMode speed = AIRSPEED;
    bool mag = true;
    Sensors s = {};
    double maxTilt = 3, maxHdg = 5;                     // limits for NEW, degrees
    double maxTiltAfter = 3;
    bool restart = false;                               // the module starts in flight, 90 s before the manoeuvre
    bool taxi = false;                                  // taxi with turns and braking right after power-up
    bool knownWeak = false;                             // shown, but does not fail the run
    // Sensor dropouts, handled as IMU_AHRS does (times in s from the start of the manoeuvre):
    double dropAt = 0, dropFor = 0;                     // no accelerometer or gyro readings for this long. The horizon and
                                                        // heading are not judged from the dropout until the filter says it
                                                        // has settled: the module sends "not valid" until then
    double magDropAt = 0, magDropFor = 0;               // no magnetometer for this long
    double startAt = -1;                                // the module starts this long into the manoeuvre. Judged from when it
                                                        // sends an attitude: once the filter says it has settled
    double lowGFor = 0;                                 // 0.8 g less from the start of the module for this long
    double maxHdgAfter = 999;                           // limit for NEW: largest heading error in the 90 s after the manoeuvre
};

// As in IMU_AHRS.ino
static const double SENSOR_FAIL = 0.2, SENSOR_GOOD = 0.05, LONG_OUTAGE = 1.0;    // s
static const int MAG_SEED_SAMPLES = 5, READY_UPDATES = 10;
static bool recover = true;                             // false: as the module was before 1.0.26 (./run.sh before)

// FlyONSPEED's processAHRS(), with its settings. It runs at 208 Hz; here at the module's rate, so its two smoothing
// factors are kept as times. Its board sits level, so the installation angles are left out.
class OnSpeedFilter {
public:
    void update(const double *gyro, const double *acc, double speed, double dt) {     // rad/s, m/s^2, m/s or NAN, s
        const double tas = isnan(speed) ? 0 : speed;
        if (!_started) {
            const double n = sqrt(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2]), k = 1 / sqrt(2 * (1 + acc[2] / n));
            _filter.setQuaternion(0.5 / k, acc[1] / n * k, -acc[0] / n * k, 0);
            for (int i = 0; i < 3; i++) _acc[i] = acc[i];
            _tas = tas;
            _started = true;
            return;                                     // the first step has no valid dt
        }
        _tasRate += (1 - exp(-dt / TAS_TIME)) * ((tas - _tas) / dt - _tasRate);
        _tas = tas;
        for (int i = 0; i < 3; i++) _acc[i] += (1 - exp(-dt / ACC_TIME)) * (acc[i] - _acc[i]);
        _filter.updateIMU(gyro[0] / D2R, gyro[1] / D2R, gyro[2] / D2R, _acc[0] - _tasRate, _acc[1] - tas * gyro[2],
                          _acc[2] + tas * gyro[1], dt);
    }
    double roll() { return _filter.getRoll(); }
    double pitch() { return -_filter.getPitch(); }

private:
    static constexpr double ACC_TIME = 0.0765, TAS_TIME = 0.266;    // s, from accSmoothing 0.060899 and iasSmoothing 0.0179
    Adafruit_Madgwick _filter{0.011617f};
    double _acc[3] = {0, 0, 0}, _tas = 0, _tasRate = 0;
    bool _started = false;
};

static double wrap(double d) { return remainder(d, 360); }

struct Result { double tilt = 0, hdg = 0, hdgOut = 0, settle = 0, tiltAfter = 0, hdgAfter = 0, noAttitude = 0; };

static void score(Result &r, double t, double T0, double T1, double tilt, double hdg) {
    if (t < T0) return;
    if (t < T1) { r.tilt = fmax(r.tilt, tilt); r.hdg = fmax(r.hdg, fabs(hdg)); r.hdgOut = hdg; }
    else { r.tiltAfter = fmax(r.tiltAfter, tilt); r.hdgAfter = fmax(r.hdgAfter, fabs(hdg)); if (fabs(hdg) > 2) r.settle = t - T1; }
}

static void bodyFromWorld(const State &s, const double *w, double *b) {
    // world X north, Y west, Z up -> body X forward, Y left, Z up
    const double ch = cos(s.hdg), sh = sin(s.hdg), cp = cos(s.pitch), sp = sin(s.pitch), cr = cos(s.roll), sr = sin(s.roll);
    const double f = ch * w[0] - sh * w[1], l = sh * w[0] + ch * w[1];
    const double x = cp * f + sp * w[2], z = -sp * f + cp * w[2];
    b[0] = x; b[1] = cr * l + sr * z; b[2] = -sr * l + cr * z;
}

static double tiltError(double r1, double p1, double r2, double p2) {   // angle between the two "up" directions, deg
    const double a[3] = {sin(p1), cos(p1) * sin(r1), cos(p1) * cos(r1)}, b[3] = {sin(p2), cos(p2) * sin(r2), cos(p2) * cos(r2)};
    return acos(fmin(1, a[0] * b[0] + a[1] * b[1] + a[2] * b[2])) / D2R;
}

static void run(const Test &t, Result &o, Result &n, Result &f3, int seed, bool withOld, std::string *csv) {
    // the old filter relies on memory that starts at zero
    std::unique_ptr<Adafruit_NXPSensorFusion, void (*)(void *)> oldMem(
        new (calloc(1, sizeof(Adafruit_NXPSensorFusion))) Adafruit_NXPSensorFusion, free);
    Adafruit_NXPSensorFusion &old = *oldMem;
    old.begin(100);
    AttitudeFilter filter;
    OnSpeedFilter fos;
    filter.setMagField(0);              // as in the module: any strength
    std::mt19937 rng(seed);
    std::normal_distribution<double> N(0, 1);

    const double h = 0.001, T0 = 180, T1 = T0 + t.length, end = T1 + 90;
    const double power = t.startAt >= 0 ? T0 + t.startAt : t.restart ? T0 - 90 : 0;       // when the module is switched on
    // 60 s standing still, take-off over 20 s, then cruise until the manoeuvre
    State s = {0, 0, t.s.noseUp * D2R, 0}, p = s;
    double gust[2] = {0, 0}, air[2] = {0, 0}, moved[2] = {0, 0}, push[2] = {0, 0};
    double next = 0, last = 0, speedNext = 0, speedNow = NAN, speedLag = 0;
    double vw[3] = {0, 0, 0}, acc[3] = {0, 0, 0}, rate[3] = {0, 0, 0};
    // the module uses a sensor again after SENSOR_GOOD of good readings
    const double dropStart = T0 + t.dropAt, dropEnd = dropStart + t.dropFor + SENSOR_GOOD;
    const double magStart = T0 + t.magDropAt, magEnd = magStart + t.magDropFor;
    bool dropped = false, magSeed = false, settling = false;
    float magRecent[MAG_SEED_SAMPLES][3];
    int magRun = 0, updates = 0;
    bool notReady = t.startAt >= 0;
    for (double time = 0; time < end; time += h) {
        p = s;
        if (time >= 60 && time < T0) s.v = t.v * fmin(1, (time - 60) / 20);
        if (t.taxi && time >= 5 && time < 57) {         // four times: speed up, turn 90 deg, brake
            const double u = fmod(time - 5, 13);
            s.v = 8 * (u < 4 ? u / 4 : u < 9 ? 1 : u < 12 ? (12 - u) / 3 : 0);
            if (u >= 4 && u < 9) s.hdg += 18 * D2R * h;
        }
        if (time >= T0) t.fly(time - T0, s, h);
        // body rates from the change of the Euler angles
        const double dr = (s.roll - p.roll) / h, dp = (s.pitch - p.pitch) / h, dh = (s.hdg - p.hdg) / h;
        const double cr = cos(s.roll), sr = sin(s.roll), cp = cos(s.pitch), sp = sin(s.pitch);
        const double r[3] = {dr - dh * sp, -dp * cr - dh * cp * sr, dp * sr - dh * cp * cr};
        // sideslip builds up with the bank
        const double slip = t.s.slip * D2R * fmin(1, fabs(s.roll) / (10 * D2R));
        for (int i = 0; i < 2; i++) {
            air[i] += -air[i] * h / 4 + t.s.gustSpeed * sqrt(2 * h / 4) * N(rng);
            push[i] += -push[i] * h / 2 + t.s.push * sqrt(2 * h / 2) * N(rng);
            const double a = (air[i] - moved[i]) / 1.0;
            moved[i] += a * h;
            gust[i] = s.v > 20 ? a + push[i] : 0;      // in flight only
        }
        // the velocity lies along the heading; its change is the acceleration
        const double nv[3] = {s.v * cos(s.hdg + slip), -s.v * sin(s.hdg + slip), 0};
        for (int i = 0; i < 3; i++) {
            const double k = h / 0.01;                  // sensor bandwidth
            acc[i] += k * ((nv[i] - vw[i]) / h - acc[i]);
            rate[i] += k * (r[i] - rate[i]);
            vw[i] = nv[i];
        }
        speedLag += h / 0.4 * (s.v - speedLag);         // lag of the AIR module's smoothing
        if (time >= speedNext) {
            speedNext = time + (t.speed == GPS_WIND ? 1.0 : t.speed == TRUE_AIRSPEED ? 0.2 : 0.1);
            switch (t.speed) {
                case AIRSPEED: speedNow = speedLag < 20 * KT ? 0 : round(speedLag * t.s.speedError / t.s.tasRatio / KT) * KT; break;     // whole knots, 0 below 20 kt
                case TRUE_AIRSPEED: speedNow = speedLag < 20 * KT ? 0 : round(speedLag * t.s.speedError / KT * 10) / 10 * KT; break;   // 0.1 knot
                case PITOT_BLOCKED: speedNow = 0; break;
                case NONE: speedNow = NAN; break;
                case GPS_WIND: speedNow = s.v > 1 ? hypot(vw[0] - 20 * KT, vw[1]) : 0; break;     // 20 kt from the north
            }
        }
        if (time < next || time < power) continue;
        next = fmax(next, power) + t.s.period;
        if (t.dropFor > 0 && time >= dropStart && time < dropEnd) { dropped = true; continue; }
        if (dropped) {                                  // back: as the module does it
            dropped = false;
            if (t.dropFor - SENSOR_FAIL > LONG_OUTAGE) filter.begin();
            settling = recover && t.dropFor >= SENSOR_FAIL;
        }
        double dt = time - last;                        // the whole gap after a dropout, as the module measures it
        last = time;
        if (dt <= 0) continue;
        if (!recover) dt = fmin(dt, 0.1);               // the filter up to 1.0.2

        const double up[3] = {acc[0] - gust[0] * sin(s.hdg), acc[1] + gust[0] * cos(s.hdg), acc[2] + G + gust[1] - (time < power + t.lowGFor ? 0.8 * G : 0)}, field[3] = {FIELD * cos(DIP), 0, -FIELD * sin(DIP)};
        double f[3], m[3], g[3];
        bodyFromWorld(s, up, f);
        bodyFromWorld(s, field, m);
        const double bt = t.s.boardTilt * D2R;          // small angles are enough here
        double tr[3] = {rate[0], rate[1], rate[2]};
        for (double *v : {f, m, tr}) {
            const double x = v[0], y = v[1], z = v[2];
            v[0] = x + bt * z; v[1] = y + bt * z; v[2] = z - bt * x - bt * y;
        }
        for (int i = 0; i < 3; i++) {
            const double shift = i == 2 ? t.s.zeroShift * fmin(1, fmax(0, (time - 60) / 60)) : 0;
            g[i] = tr[i] * t.s.gyroScale + (t.s.gyroBias[i] + shift + N(rng) * 0.07) * D2R;
            f[i] += N(rng) * (s.v > 5 ? t.s.vibration : t.s.parkedVibration);
            m[i] += t.s.hardIron[i] + N(rng) * 0.4;
        }
        const float mf[3] = {(float)m[0], (float)m[1], (float)m[2]};
        bool magOn = t.mag || time < T0;
        if (t.magDropFor > 0 && time >= magStart) {
            if (time < magEnd) { magOn = false; magSeed = recover; magRun = 0; }
            else if (magSeed) {                         // back: the heading is set from the average of the first readings
                for (int i = 0; i < 3; i++) magRecent[magRun % MAG_SEED_SAMPLES][i] = mf[i];
                magOn = false;
                if (++magRun >= MAG_SEED_SAMPLES) {
                    float avg[3] = {0, 0, 0};
                    for (int k = 0; k < MAG_SEED_SAMPLES; k++) for (int i = 0; i < 3; i++) avg[i] += magRecent[k][i] / MAG_SEED_SAMPLES;
                    if (filter.setHeading(avg)) magSeed = false;
                }
            }
        }
        filter.update(g[0], g[1], g[2], f[0], f[1], f[2], magOn ? mf : NULL, t.speed == GPS_WIND ? AttitudeFilter::chooseSpeed(NAN, speedNow) : AttitudeFilter::chooseSpeed(speedNow, NAN), dt);     // as in the module
        fos.update(g, f, speedNow, dt);
        // the old module code replaces a lost magnetometer with the filter's own prediction; not repeated here
        if (withOld) old.update(g[0] / D2R, g[1] / D2R, g[2] / D2R, f[0], f[1], f[2], mf[0], mf[1], mf[2]);

        const double hd = s.hdg / D2R;
        const double oh = wrap(360 - old.getYaw() - hd), nh = wrap(filter.heading() - hd);
        const double ot = tiltError(old.getRoll() * D2R, -old.getPitch() * D2R, s.roll, s.pitch);
        const double nt = tiltError(filter.roll() * D2R, filter.pitch() * D2R, s.roll, s.pitch);
        updates++;
        if (notReady && (recover ? updates >= READY_UPDATES && filter.settled() : updates >= READY_UPDATES)) { notReady = false; n.noAttitude = time - power; }
        if (settling && filter.settled()) { settling = false; n.noAttitude = time - dropStart; }
        if (!notReady && !settling && !(magSeed && time >= magEnd)) {     // (the module says the compass is back only once the heading is set)
            score(o, time, T0, T1, ot, oh);
            score(n, time, T0, T1, nt, nh);
            score(f3, time, T0, T1, tiltError(fos.roll() * D2R, fos.pitch() * D2R, s.roll, s.pitch), 0);
        }
        char line[200];
        if (csv && time > T0 - 10 && snprintf(line, sizeof(line), "%s,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n", t.name.c_str(), time - T0, hd, s.roll / D2R,
                                           old.getRoll(), filter.roll(), fos.roll(), oh, nh) > 0) *csv += line;
    }
}

// bank smoothly to an angle, hold the turn, roll out; the turn rate follows from the bank
static std::function<void(double, State &, double)> turn(double bank, double hold, double rollTime = 3) {
    return [=](double t, State &s, double dt) {
        double k = t < rollTime ? t / rollTime : t < rollTime + hold ? 1 : fmax(0, 1 - (t - rollTime - hold) / rollTime);
        s.roll = bank * D2R * (0.5 - 0.5 * cos(M_PI * k));
        s.hdg += G * tan(s.roll) / s.v * dt;
    };
}

int main(int argc, char **argv) {
    const int seeds = argc > 1 ? atoi(argv[1]) : 0;
    if (argc > 1 && std::string(argv[1]) == "before") recover = false;
    const double V = 90 * KT, std3 = atan(V * 3 * D2R / G) / D2R;      // bank for 3 deg/s
    auto flat = [](double rate, double angle) {
        return [=](double t, State &s, double dt) { if (t < angle / rate) s.hdg += rate * D2R * dt; };
    };
    Sensors bad; bad.gyroScale = 1.03; bad.speedError = 0.85; bad.vibration = 1.5;
    Sensors engine; engine.parkedVibration = 0.5;
    Sensors nose, slip, board, gusts;
    nose.noseUp = 6; slip.slip = 5; board.boardTilt = 2; gusts.gustSpeed = 4.5;
    Sensors pushed; pushed.push = 2;
    Sensors magnet, warm, offZero;
    magnet.hardIron[0] = 10; magnet.hardIron[1] = -5;
    warm.zeroShift = 0.2; offZero.gyroBias[2] = -0.4;
    std::vector<Test> tests = {
        {"bench: 90 deg in 1 s, flat", 0, 1, flat(90, 90)},
        {"bench: 90 deg in 3 s, flat", 0, 3, flat(30, 90)},
        {"standard turn, 30 deg", V, 13, turn(std3, 7)},
        {"standard turn, 90 deg", V, 33, turn(std3, 27)},
        {"standard turn, 180 deg", V, 63, turn(std3, 57)},
        {"standard turn, two circles", V, 243, turn(std3, 237)},
        {"gentle turn, 5 deg bank", V, 66, turn(5, 60)},
        {"left standard turn, 180 deg", V, 63, turn(-std3, 57)},
        {"steep turn, 45 deg bank, 360", V, 35, turn(45, 29)},
        {"S-turns, 30 deg bank", V, 60, [](double t, State &s, double dt) {
            if (t > 60) return;
            s.roll = 30 * D2R * sin(2 * M_PI * t / 20); s.hdg += G * tan(s.roll) / s.v * dt; }},
        {"take-off roll, 0 to 60 kt in 12 s", 0, 12, [](double t, State &s, double dt) { if (t < 12) s.v += 60 * KT / 12 * dt; }},
        {"slow down, 90 to 60 kt in 10 s", V, 10, [](double t, State &s, double dt) { if (t < 10) s.v -= 30 * KT / 10 * dt; }},
        {"poor sensors, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, bad, 5, 10, 5},
        {"nose 6 deg up, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, nose},
        {"nose 6 deg up, steep 360", V, 35, turn(45, 29), AIRSPEED, true, nose, 6, 10, 6},
        {"5 deg sideslip, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, slip},
        {"board 2 deg off, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, board, 5, 10, 5},
        {"gusts 0.2 g, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, gusts, 5, 10, 5},
        {"endless 0.2 g push, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, pushed, 5, 10, 5, false, false, true},
        {"taxi at once, then standard 180", V, 63, turn(std3, 57), AIRSPEED, true, {}, 3, 5, 3, false, true},
        {"same, engine already running", V, 63, turn(std3, 57), AIRSPEED, true, engine, 3, 5, 3, false, true},
        {"taxi, compass lost in the turn", V, 63, turn(std3, 57), AIRSPEED, false, {}, 3, 5, 3, false, true},
        {"130 kt, standard 180", 130 * KT, 63, turn(atan(130 * KT * 3 * D2R / G) / D2R, 57)},
        {"module restarts in flight", V, 63, turn(std3, 57), AIRSPEED, true, {}, 5, 10, 5, true},
        {"restarts in flight, 130 kt, gusts", 130 * KT, 63, turn(atan(130 * KT * 3 * D2R / G) / D2R, 57), AIRSPEED, true, gusts, 6, 15, 6, true},
        {"compass lost, standard 180", V, 63, turn(std3, 57), AIRSPEED, false},
        {"airspeed lost, GPS speed, 20 kt wind", V, 63, turn(std3, 57), GPS_WIND, true, {}, 6, 10, 6},
        {"no speed at all, standard 180", V, 63, turn(std3, 57), NONE, true, {}, 6, 10, 6},
        {"no speed at all, 5 deg bank", V, 66, turn(5, 60), NONE, true, {}, 6, 10, 6},
        {"no speed at all, 2.5 deg bank", V, 66, turn(2.5, 60), NONE, true, {}, 6, 10, 6},
        {"pitot blocked (reads 0), standard 180", V, 63, turn(std3, 57), PITOT_BLOCKED, true, {}, 6, 10, 6},
        // a wrong compass must not move the horizon; its heading error is not judged
        {"wrong compass, standard 180", V, 63, turn(std3, 57), AIRSPEED, true, magnet, 3, 999},
        {"wrong compass, two circles", V, 243, turn(std3, 237), AIRSPEED, true, magnet, 3, 999},
        {"wrong compass, 130 kt, 180", 130 * KT, 63, turn(atan(130 * KT * 3 * D2R / G) / D2R, 57), AIRSPEED, true, magnet, 3, 999},
        {"wrong compass, four turns of 90", V, 240, [](double t, State &s, double dt) {
            const double k = fmod(t, 60);       // 30 s of turn, 30 s straight
            s.roll = (t < 240 && k < 30) ? atan(s.v * 3 * D2R / G) * (0.5 - 0.5 * cos(M_PI * fmin(1, fmin(k, 30 - k) / 3))) : 0;
            s.hdg += G * tan(s.roll) / s.v * dt; }, AIRSPEED, true, magnet, 3, 999},
        {"gyro zero moves 0.2 deg/s, 180", V, 63, turn(std3, 57), AIRSPEED, true, warm, 3, 10},
        // horizon only: the heading is up to 20 deg off, it takes minutes to learn the zero without a standstill
        {"restart in flight, zero 0.4 deg/s off", V, 63, turn(std3, 57), AIRSPEED, true, offZero, 5, 999, 5, true},
    };
    // Sensor dropouts (BUG_SCAN.md items 6 and 7). The horizon is judged from when the filter says it has settled.
    // What is lost in the gap cannot all be found again: the filter assumes the rotation went on at the average rate,
    // and the accelerometer then corrects quickly. That works with a good airspeed in smooth air. With the GPS speed
    // in wind, or in rough air, the accelerometer is itself up to 12 deg wrong in a steep turn, and part of the error
    // stays for some 20 s (limits 15 deg; it was 30 deg and a minute before AttitudeFilter 1.0.3).
    auto dropout = [&](const char *name, std::function<void(double, State &, double)> fly, double length, double at, double lasts,
                       SpeedMode speed = AIRSPEED, Sensors sensors = {}) {
        Test t = {name, V, length, fly, speed, true, sensors, 3, 5, 3};
        t.dropAt = at; t.dropFor = lasts;
        tests.push_back(t);
    };
    // the same quick roll into a steep turn with nothing lost, to compare with
    tests.push_back({"quick roll to 45 deg, GPS speed", V, 33, turn(45, 29, 1.8), GPS_WIND, true, {}, 15, 10, 8});
    tests.push_back({"quick roll to 45 deg, gusts", V, 33, turn(45, 29, 1.8), AIRSPEED, true, gusts, 6, 10, 6});
    dropout("IMU lost 0.9 s, rolling to 45 deg", turn(45, 29, 1.8), 33, 0.4, 0.9);      // rolling at about 25 deg/s
    dropout("IMU lost 0.9 s, rolling out", turn(45, 29, 1.8), 33, 31.0, 0.9);
    dropout("IMU lost 0.5 s in a standard turn", turn(std3, 57), 63, 20, 0.5);
    dropout("IMU lost 0.9 s, rolling, GPS speed", turn(45, 29, 1.8), 33, 0.4, 0.9, GPS_WIND);
    tests.back().maxTilt = 15; tests.back().maxTiltAfter = 10; tests.back().maxHdg = 10;
    dropout("IMU lost 0.9 s, rolling, gusts", turn(45, 29, 1.8), 33, 0.4, 0.9, AIRSPEED, gusts);
    tests.back().maxTilt = 15; tests.back().maxTiltAfter = 10; tests.back().maxHdg = 10;
    // a gap while not rolling must not let the bumps in (limits as "gusts 0.2 g, standard 180")
    dropout("IMU lost 0.5 s, straight, gusts", [](double, State &, double) {}, 30, 10, 0.5, AIRSPEED, gusts);
    tests.back().maxTilt = tests.back().maxTiltAfter = 5; tests.back().maxHdg = 10;
    dropout("IMU lost 0.5 s, standard turn, gusts", turn(std3, 57), 63, 20, 0.5, AIRSPEED, gusts);
    tests.back().maxTilt = tests.back().maxTiltAfter = 5; tests.back().maxHdg = 10;
    dropout("IMU lost 3 s in a steep turn (restart)", turn(45, 29, 1.8), 33, 10, 3);
    tests.back().maxTilt = tests.back().maxTiltAfter = 5; tests.back().maxHdg = 10;
    dropout("IMU lost 0.9 s, rolling, no speed", turn(45, 29, 1.8), 33, 0.4, 0.9, NONE);
    // (nothing to correct the horizon with until the turn ends: no attitude is sent until then)
    // The module starts in flight, in the manoeuvre (BUG_SCAN.md item 38): the accelerometer reads wings level in a turn
    auto start = [&](const char *name, std::function<void(double, State &, double)> fly, double length, double at, double lowG,
                     SpeedMode speed = AIRSPEED) {
        Test t = {name, V, length, fly, speed, true, {}, 5, 10, 5};
        t.startAt = at; t.lowGFor = lowG;
        tests.push_back(t);
    };
    start("module starts in a standard turn", turn(std3, 57), 63, 20, 0);
    start("module starts in a steep turn", turn(45, 29), 35, 10, 0);
    start("module starts in a turn, no speed", turn(std3, 57), 63, 20, 0, NONE);
    start("module starts in 0.3 s of 0.2 g", [](double, State &, double) {}, 30, 10, 0.3);
    // Indicated against true airspeed at 8,000 ft density altitude (item 17), in long turns. The pitot reads true here.
    // (The heading error of 5 to 9 deg is the 1 % gyro scale error over two minutes of turning, the same with either speed)
    Sensors high; high.tasRatio = 1.13; high.speedError = 1;
    tests.push_back({"8,000 ft, 30 deg bank, indicated", V, 126, turn(30, 120), AIRSPEED, true, high, 3, 10, 3, false, false, true});
    tests.push_back({"8,000 ft, 30 deg bank, true", V, 126, turn(30, 120), TRUE_AIRSPEED, true, high, 3, 10, 3});
    tests.push_back({"8,000 ft, 45 deg bank, indicated", V, 126, turn(45, 120), AIRSPEED, true, high, 3, 10, 3, false, false, true});
    tests.push_back({"8,000 ft, 45 deg bank, true", V, 126, turn(45, 120), TRUE_AIRSPEED, true, high, 3, 10, 3});
    tests.push_back({"take-off roll, true airspeed", 0, 12, [](double t, State &s, double dt) { if (t < 12) s.v += 60 * KT / 12 * dt; }, TRUE_AIRSPEED});
    tests.push_back({"slow down, true airspeed", V, 10, [](double t, State &s, double dt) { if (t < 10) s.v -= 30 * KT / 10 * dt; }, TRUE_AIRSPEED});
    tests.push_back({"steep turn, 45 deg, true airspeed", V, 35, turn(45, 29), TRUE_AIRSPEED});
    {
        // the compass is away for two minutes of straight flight and a turn, with a yaw zero the module never learned
        Test t = {"compass back after 2 min, zero off", V, 120, [](double t, State &s, double dt) {
            const double k = t - 60;
            s.roll = (k > 0 && k < 30) ? atan(s.v * 3 * D2R / G) * (0.5 - 0.5 * cos(M_PI * fmin(1, fmin(k, 30 - k) / 3))) : 0;
            s.hdg += G * tan(s.roll) / s.v * dt; }, AIRSPEED, true, warm, 3, 999, 3};
        t.magDropAt = 0; t.magDropFor = 120; t.maxHdgAfter = 5;     // (the zero that is off leaves about 3 deg)
        tests.push_back(t);
        t.name = "compass back in a turn, zero off";
        t.fly = [](double t, State &s, double dt) {
            const double k = t - 100;       // the turn is still going on when the compass returns
            s.roll = (k > 0 && k < 60) ? atan(s.v * 3 * D2R / G) * (0.5 - 0.5 * cos(M_PI * fmin(1, fmin(k, 60 - k) / 3))) : 0;
            s.hdg += G * tan(s.roll) / s.v * dt; };
        t.maxHdgAfter = 8;                  // (in a turn the compass has less say, so the zero that is off leaves more)
        tests.push_back(t);
    }
    // one thread per test; each result is written only by its own thread
    struct Out { Result o, n, f; int misses = 0, fosMisses = 0; std::string csv; };
    std::vector<std::future<Out>> jobs;
    for (const Test &t : tests) jobs.push_back(std::async(std::launch::async, [&t, seeds] {
        Out out;
        for (int k = 0; k < (seeds ? seeds : 1); k++) {
            Result o, n, f;
            run(t, o, n, f, seeds ? k + 1 : 7, !seeds, seeds ? NULL : &out.csv);
            if (n.tilt > t.maxTilt || n.tiltAfter > t.maxTiltAfter || n.hdg > t.maxHdg || n.hdgAfter > t.maxHdgAfter) out.misses++;
            if (f.tilt > t.maxTilt || f.tiltAfter > t.maxTiltAfter) out.fosMisses++;
            out.f.tilt = fmax(out.f.tilt, f.tilt); out.f.tiltAfter = fmax(out.f.tiltAfter, f.tiltAfter);
            out.o = o;
            out.n.tilt = fmax(out.n.tilt, n.tilt); out.n.tiltAfter = fmax(out.n.tiltAfter, n.tiltAfter);
            out.n.hdg = fmax(out.n.hdg, n.hdg); out.n.settle = fmax(out.n.settle, n.settle);
            out.n.hdgAfter = fmax(out.n.hdgAfter, n.hdgAfter); out.n.noAttitude = fmax(out.n.noAttitude, n.noAttitude);
            if (fabs(n.hdgOut) > fabs(out.n.hdgOut)) out.n.hdgOut = n.hdgOut;
        }
        return out;
    }));

    printf("ahrs_sim %s, AttitudeFilter %s, %s. Degrees.\n", VERSION, ATTITUDE_FILTER_VERSION, seeds ? "worst of all noise patterns" : "one noise pattern");
    printf("tilt = largest horizon error in the turn, after = largest in the 90 s after, hdg = largest heading error in the turn,\n");
    printf("out = heading error at roll-out, settle = s until the heading stays within 2 deg\n"
           "FOS = FlyONSPEED's method: horizon only, judged by the same horizon limits; it does not fail the run\n\n");
    if (!seeds) printf("%-38s | %-35s | %-35s | %-13s |\n", "", "OLD", "NEW", "FOS");
    if (!seeds) printf("%-38s |  tilt  after   hdg    out settle  |  tilt  after   hdg    out settle  |  tilt  after  |\n", "");
    else printf("%-38s | %-35s | %-13s |\n%-38s |  tilt  after   hdg    out settle  |  tilt  after  |\n", "", "NEW", "FOS", "");
    FILE *csv = seeds ? NULL : fopen("ahrs_sim.csv", "w");
    if (csv) fprintf(csv, "test,t,true_heading,true_roll,old_roll,new_roll,fos_roll,old_heading_error,new_heading_error\n");
    int failed = 0;
    for (size_t i = 0; i < tests.size(); i++) {
        const Test &t = tests[i];
        const Out r = jobs[i].get();
        const Result &o = r.o, &n = r.n;
        if (r.misses && !t.knownWeak) failed++;
        printf("%-38s ", t.name.c_str());
        if (!seeds && t.mag) printf("| %5.1f %6.1f %5.1f %6.1f %5.0f   ", o.tilt, o.tiltAfter, o.hdg, o.hdgOut, o.settle);
        else if (!seeds) printf("| %-35s ", "not simulated");
        printf("| %5.1f %6.1f %5.1f %6.1f %5.0f   | %5.1f %6.1f  | ", n.tilt, n.tiltAfter, n.hdg, n.hdgOut, n.settle, r.f.tilt, r.f.tiltAfter);
        if (r.fosMisses) printf("FOS MISS %d of %d, ", r.fosMisses, seeds ? seeds : 1);
        if (!r.misses) printf("NEW ok");
        else printf("NEW MISS %d of %d%s", r.misses, seeds ? seeds : 1, t.knownWeak ? " (known weak)" : "");
        if (t.dropFor > 0 || t.startAt >= 0) printf(", no attitude sent for %.1f s", n.noAttitude);
        if (t.magDropFor > 0) printf(", heading error after the compass is back %.1f", n.hdgAfter);
        printf("\n");
        if (csv) fputs(r.csv.c_str(), csv);
    }
    if (csv) fclose(csv);
    printf("\n%s\n", failed ? "NEW: SOME LIMITS MISSED" : "NEW: ALL WITHIN LIMITS");
    return failed ? 1 : 0;
}
