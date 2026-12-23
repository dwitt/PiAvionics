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

#define ATTITUDE_FILTER_VERSION "1.0.2"

class AttitudeFilter {
public:
    AttitudeFilter() { begin(); }

    // Start again: the next update takes the attitude straight from the accelerometer and magnetometer.
    void begin();

    // Magnetic field strength from the calibration, uT. A reading more than MAG_TOLERANCE away from it is not used
    // (magnetic disturbance). 0 = accept any strength.
    void setMagField(float uT) { _magField = uT; }

    void update(float gx, float gy, float gz, float ax, float ay, float az, const float *mag, float speed, float dt);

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
    float _magField;
    bool _started, _haveSpeed, _magUsed;
};

#endif
