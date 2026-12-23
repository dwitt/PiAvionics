// ahrs_replay.cpp - runs attitude filters on a recording made in the car, the aircraft or on the bench.
//
// The recording is a CAN log (candump -L format) from the round backup EFIS (BackupEFIS with CAN_LOGGER) with an IMU built
// with RAW_DATA: the readings the module's filter was given, 0x84 to 0x86.
//
// REC is the attitude the module sent (0x48).
// OLD is the same Adafruit NXP filter run here on the recorded readings, as IMU_AHRS does it (each sample counts as 10 ms).
//     If it follows REC, the recording holds what a filter needs.
// NEW is Sensors/Libraries/AttitudeFilter, with the measured time of each sample.
// The speed for NEW: the one given for that time (start-end=km/h, seconds into the recording), else the airspeed (0x28) or
// the GPS ground speed (0x64) as the module chooses them (AttitudeFilter::chooseSpeed), else none.
//
// It prints how each settles whenever the IMU was put down and left still: there the accelerometer gives the true bank and
// pitch and the magnetometer the heading. All values go to build/replay.csv, 10 a second.

#include "Arduino.h"
#include "Adafruit_AHRS_NXPFusion.h"
#include "AttitudeFilter.h"
#include <memory>
#include <vector>

#define VERSION "1.0.1"

static const float RAD = 57.2957795f;
static const float KT = 0.514444f;

struct Row { double t; float roll[4], pitch[4], hdg[4], speed; bool still; };   // 0 sensors only, 1 REC, 2 OLD, 3 NEW
struct Given { double from, to, speed; };

static int16_t s16(const uint8_t *b, int i) { return (int16_t)(b[i] | b[i + 1] << 8); }
static float wrap(float d) { return remainderf(d, 360); }

int main(int argc, char **argv) {
    printf("ahrs_replay " VERSION ", AttitudeFilter " ATTITUDE_FILTER_VERSION "\n");
    if (argc < 3) { printf("usage: run.sh recording [start-end=km/h ...]\n"); return 2; }
    std::vector<Given> given;
    for (int i = 3; i < argc; i++) {
        Given g;
        if (sscanf(argv[i], "%lf-%lf=%lf", &g.from, &g.to, &g.speed) != 3) { printf("not understood: %s\n", argv[i]); return 2; }
        g.speed /= 3.6;
        given.push_back(g);
    }
    FILE *in = fopen(argv[2], "r");
    if (!in) { printf("cannot open %s\n", argv[2]); return 2; }

    // the old filter relies on memory that starts at zero
    std::unique_ptr<Adafruit_NXPSensorFusion, void (*)(void *)> oldMem(
        new (calloc(1, sizeof(Adafruit_NXPSensorFusion))) Adafruit_NXPSensorFusion, free);
    Adafruit_NXPSensorFusion &old = *oldMem;
    old.begin(100);
    AttitudeFilter filter;

    std::vector<Row> rows;
    double t0 = -1, t = 0, lastArrival = 0, next = 0, airTime = -9, gpsTime = -9;
    float gyro[3] = {0}, acc[3], mag[3] = {0}, gyroAvg[3] = {0}, accAvg[3] = {0}, magAvg[3] = {0};
    float air = NAN, gps = NAN, rec[3] = {NAN, NAN, NAN};
    double fieldSum = 0;
    int fieldCount = 0, lastNumber = -1, lost = 0, samples = 0, badLines = 0, restarts = 0;
    uint16_t lastStamp = 0, stamp = 0;
    bool haveMag = false, newMag = false;
    double stillFor = 0;

    char line[128];
    while (fgets(line, sizeof(line), in)) {
        double when;
        unsigned id;
        char hex[20] = "";
        if (sscanf(line, "(%lf) can0 %x#%16s", &when, &id, hex) < 2) { badLines++; continue; }
        uint8_t b[8] = {0};
        for (int i = 0; i < 8 && hex[2 * i] && hex[2 * i + 1]; i++) sscanf(hex + 2 * i, "%2hhx", &b[i]);
        if (t0 < 0) t0 = when;
        const double at = when - t0;

        if (id == 0x28) { air = s16(b, 0) == 0x7FFF ? NAN : s16(b, 0) * KT; airTime = at; }
        else if (id == 0x64) { gps = s16(b, 0) == 0x7FFF ? NAN : s16(b, 0) * KT; gpsTime = at; }
        else if (id == 0x48) { for (int i = 0; i < 3; i++) rec[i] = s16(b, 2 * i) == 0x7FFF ? NAN : s16(b, 2 * i) / 10.0f; }
        else if (id == 0x84) { for (int i = 0; i < 3; i++) gyro[i] = s16(b, 2 * i) * 0.01f; stamp = b[6] | b[7] << 8; }
        else if (id == 0x86) { for (int i = 0; i < 3; i++) mag[i] = s16(b, 2 * i) * 0.01f; haveMag = newMag = true; }
        if (id != 0x85) continue;

        // --- one sample: 0x84 and 0x85 (a magnetometer reading comes with every 5th; it is used until the next, as the
        //     module gives its filters one every time)
        for (int i = 0; i < 3; i++) acc[i] = s16(b, 2 * i) * 0.002f;
        const int number = b[6] | b[7] << 8;
        const bool first = lastNumber < 0;
        const int step = (number - lastNumber) & 0xFFFF;
        float dt = (uint16_t)(stamp - lastStamp) * 64e-6f;
        const double gap = when - lastArrival;
        if (!first && (gap > 4 || step > 1000)) { dt = gap; restarts++; }      // the module was switched off or restarted
        else if (!first) lost += step - 1;
        lastNumber = number;
        lastStamp = stamp;
        lastArrival = when;
        if (first) continue;
        samples++;
        t = at;

        // the field strength, for the report, from the first 15 s of readings
        if (newMag && t < 15) { fieldSum += sqrtf(mag[0] * mag[0] + mag[1] * mag[1] + mag[2] * mag[2]); fieldCount++; }
        filter.setMagField(0);              // as in the module: any strength

        float speed = AttitudeFilter::chooseSpeed(at - airTime < 0.5 ? air : NAN, at - gpsTime < 3.5 ? gps : NAN);
        for (const Given &g : given) if (t >= g.from && t < g.to) speed = g.speed;

        if (haveMag) old.update(gyro[0], gyro[1], gyro[2], acc[0], acc[1], acc[2], mag[0], mag[1], mag[2]);
        filter.update(gyro[0] / RAD, gyro[1] / RAD, gyro[2] / RAD, acc[0], acc[1], acc[2], haveMag ? mag : NULL, speed, dt);

        // still: nothing moves away from its own average
        bool quiet = true;
        for (int i = 0; i < 3; i++) {
            if (fabsf(gyro[i] - gyroAvg[i]) > 1.0f || fabsf(acc[i] - accAvg[i]) > 0.15f) quiet = false;
            gyroAvg[i] += fminf(1, dt / 0.5f) * (gyro[i] - gyroAvg[i]);
            accAvg[i] += fminf(1, dt / 0.5f) * (acc[i] - accAvg[i]);
            if (newMag) magAvg[i] += 0.1f * (mag[i] - magAvg[i]);
        }
        newMag = false;
        stillFor = quiet ? stillFor + dt : 0;

        if (t < next) continue;
        next = t + 0.1;
        Row r;
        r.t = t;
        r.speed = speed;
        r.still = stillFor > 0.5;
        const float bank = atan2f(accAvg[1], accAvg[2]), nose = atan2f(accAvg[0], hypotf(accAvg[1], accAvg[2]));
        const float mx = magAvg[0] * cosf(nose) - (magAvg[1] * sinf(bank) + magAvg[2] * cosf(bank)) * sinf(nose);
        const float my = magAvg[1] * cosf(bank) - magAvg[2] * sinf(bank);
        float h0 = atan2f(my, mx) * RAD;
        const float roll[4] = {-bank * RAD, rec[2], -old.getRoll(), -filter.roll()};     // as sent in 0x48: left wing down +
        const float pitch[4] = {nose * RAD, rec[1], -old.getPitch(), filter.pitch()};
        const float hdg[4] = {h0 < 0 ? h0 + 360 : h0, rec[0], 360 - old.getYaw(), filter.heading()};
        for (int k = 0; k < 4; k++) { r.roll[k] = roll[k]; r.pitch[k] = pitch[k]; r.hdg[k] = hdg[k]; }
        rows.push_back(r);
    }
    fclose(in);
    printf("%d samples over %.0f s, %d lost, %d restarts of the module, %d damaged lines, field %.1f uT\n", samples, t, lost, restarts,
           badLines, fieldCount ? fieldSum / fieldCount : 0);
    if (rows.empty()) { printf("no raw data in this recording (0x84, 0x85): was the IMU a RAW_DATA build?\n"); return 1; }

    FILE *out = fopen(argv[1], "w");
    if (out) {
        fprintf(out, "t,still,speed_ms,roll_sensor,roll_rec,roll_old,roll_new,pitch_sensor,pitch_rec,pitch_old,pitch_new,hdg_sensor,hdg_rec,hdg_old,hdg_new\n");
        for (const Row &r : rows) {
            fprintf(out, "%.2f,%d,%.2f", r.t, r.still, r.speed);
            for (const float *v : {r.roll, r.pitch, r.hdg}) for (int k = 0; k < 4; k++) fprintf(out, ",%.2f", v[k]);
            fprintf(out, "\n");
        }
        fclose(out);
    }

    // --- Does OLD follow what the module sent?
    double sum[3] = {0}; float worst[3] = {0}; int n = 0;
    for (const Row &r : rows) {
        if (r.t < 60 || isnan(r.roll[1])) continue;
        const float d[3] = {r.roll[2] - r.roll[1], r.pitch[2] - r.pitch[1], wrap(r.hdg[2] - r.hdg[1])};
        for (int i = 0; i < 3; i++) { sum[i] += d[i] * d[i]; worst[i] = fmaxf(worst[i], fabsf(d[i])); }
        n++;
    }
    if (n) printf("OLD against REC after the first minute: rms bank %.1f, pitch %.1f, heading %.1f (0x48 is up to 0.1 s old while moving)\n",
                  sqrt(sum[0] / n), sqrt(sum[1] / n), sqrt(sum[2] / n));

    // --- Each time it was left still for 20 s or more
    printf("\nLeft still:   largest heading error, and seconds until it stays within 3 deg | the same for bank and pitch (1 deg)\n");
    const char *names[4] = {"", "REC", "OLD", "NEW"};
    for (size_t a = 0; a < rows.size();) {
        if (!rows[a].still) { a++; continue; }
        size_t e = a, last = a;
        while (e < rows.size() && rows[e].t - rows[last].t < 1.5) { if (rows[e].still) last = e; e++; }     // short knocks do not end it
        if (rows[last].t - rows[a].t >= 20) {
            // the truth: the sensors' averages over the whole still period
            double c = 0, s = 0, rr = 0, pp = 0; int m = 0;
            for (size_t i = a; i <= last; i++) {
                if (rows[i].t - rows[a].t < 3) continue;
                c += cosf(rows[i].hdg[0] / RAD); s += sinf(rows[i].hdg[0] / RAD); rr += rows[i].roll[0]; pp += rows[i].pitch[0]; m++;
            }
            const float hdg = atan2(s, c) * RAD, roll = rr / m, pitch = pp / m;
            printf("%5.0f to %.0f s, sensors: heading %.0f, bank %.1f, pitch %.1f\n", rows[a].t, rows[last].t, hdg < 0 ? hdg + 360 : hdg, roll, pitch);
            for (int k = 1; k < 4; k++) {
                float hMax = 0, tMax = 0; double hTime = 0, tTime = 0;
                for (size_t i = a; i <= last; i++) {
                    if (isnan(rows[i].roll[k])) continue;
                    const float h = fabsf(wrap(rows[i].hdg[k] - hdg)), tilt = hypotf(rows[i].roll[k] - roll, rows[i].pitch[k] - pitch);
                    hMax = fmaxf(hMax, h); tMax = fmaxf(tMax, tilt);
                    if (h > 3) hTime = rows[i].t - rows[a].t;
                    if (tilt > 1) tTime = rows[i].t - rows[a].t;
                }
                printf("      %s  heading %5.1f deg, %5.1f s | tilt %4.1f deg, %5.1f s\n", names[k], hMax, hTime, tMax, tTime);
            }
        }
        a = e;
    }
    return 0;
}
