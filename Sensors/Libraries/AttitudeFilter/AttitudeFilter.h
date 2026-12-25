// AttitudeFilter.h - attitude and heading from gyro, accelerometer, magnetometer and speed.
//
// The gyro carries the attitude. The accelerometer slowly corrects pitch and roll, and the magnetometer slowly
// corrects the heading only. It may change the gyro zero only a little (see MAG_BIAS_REST), so it cannot move the horizon.
//
// In a turn the accelerometer does not point at the ground: it points through the cabin floor. The turning force is
// (rotation rate) x (speed), so with a speed it is taken out before the accelerometer is used. Without a usable speed
// the accelerometer is ignored while turning and the gyro carries on alone.
//
// Axes as on the IMU board: X forward, Y left, Z up. Roll right wing down +, pitch nose up +, heading clockwise 0-360.
//
//   AttitudeFilter filter;
//   filter.update(gx, gy, gz,  ax, ay, az,  mag, speed, dt);   // rad/s, m/s^2, uT or NULL, m/s or NAN, seconds
//
// dt is the measured time since the last update. The simulator is Sensors/TestTools/ahrs_sim.

#ifndef ATTITUDE_FILTER_H
#define ATTITUDE_FILTER_H

#include <math.h>
#include <stddef.h>

#define ATTITUDE_FILTER_VERSION "1.0.3"

class AttitudeFilter {
public:
    AttitudeFilter() { begin(); }

    // Start again: the next update takes the attitude straight from the accelerometer and magnetometer.
    void begin();

    // Magnetic field strength from the calibration, uT. A reading more than MAG_TOLERANCE away from it is not used
    // (magnetic disturbance). 0 = accept any strength.
    void setMagField(float uT) { _magField = uT; }

    void update(float gx, float gy, float gz, float ax, float ay, float az, const float *mag, float speed, float dt);

    // A gap in the readings (dt from GAP_MIN to GAP_MAX: the sensor dropped out for a moment). The aircraft kept
    // rotating, so update() turns the attitude by the gap times the average of the rate just before and just after
    // it. That is only a guess, so for a short while the accelerometer may then correct the horizon quickly, as just
    // after a start, but by no more in all than GAP_SHARE of the rotation assumed: a gap while rolling is put right in
    // a second or two, and a gap in straight flight in rough air cannot be made worse by the bumps. The heading and
    // the gyro bias are kept (begin() throws them away and starts from the accelerometer alone, which reads wings
    // level in a balanced turn). Until 1.0.3 a gap counted as 0.1 s at the new rate and the rest was lost: 20 degrees
    // of bank after 0.9 s without readings in a roll, corrected at 0.5 deg/s.
    //
    // settled() is false after a start until the accelerometer has corrected the horizon for SETTLE_LENGTH, and after
    // a gap until that quick correction is used up. Only the time the accelerometer is trusted counts (not while
    // turning with no speed, or in a hard bump). Until then the horizon may still be wrong.
    bool settled() const { return _started && _accAge >= SETTLE_LENGTH && _settleLeft <= 0; }

    // Set the heading from the magnetometer in one step, as at a start. Pitch, roll and the gyro bias are kept. For a
    // magnetometer that comes back after the gyro has carried the heading alone: update() would pull the heading back
    // over MAG_TIME and learn part of the error as gyro bias. False if it was not done: not started yet, or a
    // reading that update() would not use either (wrong strength, or the field straight up or down).
    bool setHeading(const float *mag);

    // The speed to give update(), m/s: the airspeed (it is the right one in wind) from MIN_AIRSPEED up, else the GPS
    // ground speed, else none. Either may be NAN. A blocked pitot (reads 0) therefore falls back to the GPS.
    static float chooseSpeed(float airspeed, float groundSpeed) {
        return airspeed >= MIN_AIRSPEED ? airspeed : groundSpeed;       // a comparison with NAN is false
    }

    float roll() const;             // degrees
    float pitch() const;            // degrees
    float heading() const;          // degrees, 0 to 360
    float turnRate() const { return _turnRate * RAD2DEG; }      // degrees/s, right +
    void bias(float *b) const { for (int i = 0; i < 3; i++) b[i] = _bias[i]; }     // rad/s
    bool magUsed() const { return _magUsed; }

    // Tuning
    static constexpr float ACC_TIME = 20.0f;        // s, how slowly the accelerometer corrects pitch and roll
    static constexpr float MAG_TIME = 20.0f;        // s, how slowly the magnetometer corrects the heading
    static constexpr float START_TIME = 0.5f;       // s, the same for both just after a start. From there it grows with
    static constexpr float START_GROWTH = 0.2f;     // the time since the start (age x this) to the values above
    static constexpr float START_LENGTH = 3.0f;     // s, no slow bias learning before this
    static constexpr float SETTLE_LENGTH = 2.0f;    // s, see settled(): four times START_TIME, so an error is down to 2 %
    static constexpr float GAP_MIN = 0.1f;          // s without readings: from here it is a gap (see settled())
    static constexpr float GAP_MAX = 1.5f;          // s: a longer one is not bridged (the module starts the filter again)
    static constexpr float GAP_SHARE = 0.35f;        // quick correction allowed after a gap, as a share of the rotation assumed
    static constexpr float MAX_PULL = 0.17f;        // the accelerometer never pulls harder than for a 10 deg error

    // Gyro bias. Standing still (no vibration, no rotation) the gyro reads its bias, learned in STILL_TIME. An aircraft
    // with the engine running is never that still. At all other times it is learned slowly, from the corrections above.
    // Learning it quickly in flight runs away: a wrong yaw bias gives a wrong turning force, that tilts the horizon, a
    // tilt gives a wrong compass heading (about 2.7 degrees per degree at our field angle), and that is learned as more
    // yaw bias. Stable while 4 x MAG_TIME is well above tan(field angle) x speed / g: 80 s against 13 s at 90 kt.
    static constexpr float STILL_TIME = 1.0f;       // s
    static constexpr float STILL_WAIT = 1.0f;       // s of stillness first
    static constexpr float STILL_GYRO = 0.0105f;    // rad/s (0.6 deg/s) away from its own average
    static constexpr float STILL_ACC = 0.15f;       // m/s^2 away from its own average
    static constexpr float BIAS_LIMIT = 0.035f;     // rad/s (2 deg/s)

    // How far the magnetometer may move the yaw bias from the last one learned standing still. A wrong compass (steel
    // nearby, poor calibration) looks the same as a gyro bias, and speed x that false turn tilts the horizon: 1.4 deg/s
    // and 2 deg of bank in the car test of 2026-12-23, when this had no limit. If the module has never stood still (it
    // restarted in flight) the bias is not known at all, and it may move further.
    static constexpr float MAG_BIAS_REST = 0.00087f;    // rad/s (0.05 deg/s)
    static constexpr float MAG_BIAS_NO_REST = 0.0087f;  // rad/s (0.5 deg/s)
    static constexpr float MIN_AIRSPEED = 10.0f;    // m/s (about 20 kt): below this the airspeed is mostly wind and noise. At 15
                                                    // the take-off roll tilts the horizon too much (ahrs_sim)
    static constexpr float MIN_SPEED = 4.0f;        // m/s (about 8 kt, 14 km/h): below this the speed does not correct a turn
    static constexpr float SPEED_JUMP = 3.0f;       // m/s between two updates: another source, not an acceleration
    static constexpr float TURNING = 0.0140f;       // rad/s (0.8 deg/s): "turning" when there is no usable speed
    static constexpr float MAG_TURNING = 0.2f;      // magnetometer weight in a turn (a tilt error becomes a heading error)
    static constexpr float MAG_TOLERANCE = 0.25f;

private:
    static constexpr float RAD2DEG = 57.2957795f;
    static constexpr float GRAVITY = 9.80665f;

    void matrix(float R[3][3]) const;
    void rotate(const float *r);                    // turn the attitude by a small body-frame rotation, rad

    float _q[4];                    // body to world. World: X magnetic north, Y west, Z up
    float _bias[3];                 // gyro bias, rad/s
    float _magBias;                 // what the magnetometer added to it since the last standstill, about the vertical, rad/s
    bool _rested;                   // the bias was learned standing still at least once
    float _turnRate;                // about the vertical, right +, rad/s, smoothed over 0.3 s
    float _speedLag, _speedRate, _speedLast;    // for the forward acceleration
    float _gyroAvg[3], _accAvg[3], _still;      // stillness: averages, and how long, s
    float _age;                     // s since the start
    float _accAge;                  // s the accelerometer has been trusted since the start: how quickly it corrects. It
                                    // does not run while the accelerometer cannot be used, so the quick correction is
                                    // still there when it can
    float _settleLeft;              // rad the accelerometer may still move the horizon quickly after a gap
    float _lastRate[3];             // the gyro at the last update, bias taken off, rad/s
    float _magField;
    bool _started, _haveSpeed, _magUsed;
};

#endif
