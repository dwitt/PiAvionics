// AttitudeFilter.cpp - see AttitudeFilter.h

#include "AttitudeFilter.h"

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void AttitudeFilter::begin() {
    _q[0] = 1; _q[1] = _q[2] = _q[3] = 0;
    _bias[0] = _bias[1] = _bias[2] = 0;
    _turnRate = _speedLag = _speedRate = _speedLast = _age = _accAge = _settleLeft = 0;
    for (int i = 0; i < 3; i++) _gyroAvg[i] = _accAvg[i] = _lastRate[i] = 0;
    _still = _magBias = 0;
    _rested = false;
    _started = _haveSpeed = _magUsed = false;
    _magField = 0;
}

void AttitudeFilter::matrix(float R[3][3]) const {
    const float w = _q[0], x = _q[1], y = _q[2], z = _q[3];
    R[0][0] = 1 - 2 * (y * y + z * z); R[0][1] = 2 * (x * y - z * w);     R[0][2] = 2 * (x * z + y * w);
    R[1][0] = 2 * (x * y + z * w);     R[1][1] = 1 - 2 * (x * x + z * z); R[1][2] = 2 * (y * z - x * w);
    R[2][0] = 2 * (x * z - y * w);     R[2][1] = 2 * (y * z + x * w);     R[2][2] = 1 - 2 * (x * x + y * y);
}

void AttitudeFilter::rotate(const float *r) {
    // exact for any angle; the series is used near zero
    const float a2 = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
    const float a = sqrtf(a2);
    const float s = (a > 1e-3f) ? sinf(a * 0.5f) / a : 0.5f - a2 / 48.0f;
    const float c = (a > 1e-3f) ? cosf(a * 0.5f) : 1.0f - a2 / 8.0f;
    const float x = r[0] * s, y = r[1] * s, z = r[2] * s;
    const float q0 = _q[0], q1 = _q[1], q2 = _q[2], q3 = _q[3];
    _q[0] = q0 * c - q1 * x - q2 * y - q3 * z;
    _q[1] = q0 * x + q1 * c + q2 * z - q3 * y;
    _q[2] = q0 * y - q1 * z + q2 * c + q3 * x;
    _q[3] = q0 * z + q1 * y - q2 * x + q3 * c;
    const float n = 1.0f / sqrtf(_q[0] * _q[0] + _q[1] * _q[1] + _q[2] * _q[2] + _q[3] * _q[3]);
    for (int i = 0; i < 4; i++) _q[i] *= n;
}

void AttitudeFilter::update(float gx, float gy, float gz, float ax, float ay, float az, const float *mag, float speed,
                            float dt) {
    if (!(dt > 0)) return;
    const float gap = (_started && dt > GAP_MIN && dt <= GAP_MAX) ? dt : 0;     // readings were missed (see settled())
    if (dt > 0.1f) dt = 0.1f;       // a long gap: do not turn a stale rate into a big jump

    // --- Start: pitch and roll from the accelerometer, heading from the first magnetometer correction
    if (!_started) {
        const float n = sqrtf(ax * ax + ay * ay + az * az);
        if (n < 0.5f * GRAVITY) return;
        // the shortest rotation that takes "up" as measured to world Z
        const float ux = ax / n, uy = ay / n, uz = az / n;
        if (uz > -0.99f) {
            const float k = 1.0f / sqrtf(2 * (1 + uz));
            _q[0] = 0.5f / k; _q[1] = uy * k; _q[2] = -ux * k; _q[3] = 0;
        } else {
            _q[0] = 0; _q[1] = 1; _q[2] = _q[3] = 0;
        }
        if (mag) {
            float R[3][3];
            matrix(R);
            const float mx = R[0][0] * mag[0] + R[0][1] * mag[1] + R[0][2] * mag[2];
            const float my = R[1][0] * mag[0] + R[1][1] * mag[1] + R[1][2] * mag[2];
            const float e = -atan2f(my, mx);
            const float r[3] = {R[2][0] * e, R[2][1] * e, R[2][2] * e};
            rotate(r);
        }
        _started = true;
    }
    const bool starting = _age < START_LENGTH;
    const bool settling = _accAge < START_LENGTH || _settleLeft > 0;       // just started, or after a gap
    _age += dt;
    const float accTime = _settleLeft > 0 ? START_TIME : fminf(ACC_TIME, fmaxf(START_TIME, _accAge * START_GROWTH));
    const float magTime = fminf(MAG_TIME, fmaxf(START_TIME, _age * START_GROWTH));
    const bool moving = !isnan(speed) && speed >= MIN_SPEED;

    // --- Standing still: the gyro reads its bias
    const float gyro[3] = {gx, gy, gz}, acc[3] = {ax, ay, az};
    bool quiet = !moving;
    for (int i = 0; i < 3; i++) {
        if (fabsf(gyro[i]) > BIAS_LIMIT || fabsf(gyro[i] - _gyroAvg[i]) > STILL_GYRO || fabsf(acc[i] - _accAvg[i]) > STILL_ACC) quiet = false;
        _gyroAvg[i] += clampf(dt / 0.5f, 0, 1) * (gyro[i] - _gyroAvg[i]);
        _accAvg[i] += clampf(dt / 0.5f, 0, 1) * (acc[i] - _accAvg[i]);
    }
    _still = quiet ? _still + dt : 0;
    if (_still > STILL_WAIT) {
        for (int i = 0; i < 3; i++) _bias[i] += clampf(dt / STILL_TIME, 0, 1) * (_gyroAvg[i] - _bias[i]);
        _magBias = 0;
        _rested = true;
    }

    // --- Gyro
    const float w[3] = {gx - _bias[0], gy - _bias[1], gz - _bias[2]};
    float step[3] = {w[0] * dt, w[1] * dt, w[2] * dt};
    if (gap > 0) {                  // through a gap: the average of the rate before and after it
        for (int i = 0; i < 3; i++) step[i] = 0.5f * (_lastRate[i] + w[i]) * gap;
        _settleLeft += GAP_SHARE * sqrtf(step[0] * step[0] + step[1] * step[1] + step[2] * step[2]);
    }
    for (int i = 0; i < 3; i++) _lastRate[i] = w[i];
    rotate(step);

    float R[3][3];
    matrix(R);
    const float *up = R[2];                     // world up seen from the body
    const float rate = -(w[0] * up[0] + w[1] * up[1] + w[2] * up[2]);
    _turnRate += clampf(dt / 0.3f, 0, 1) * (rate - _turnRate);
    const bool turning = fabsf(_turnRate) > TURNING;

    // --- Speed and forward acceleration
    const bool speedOk = !isnan(speed);
    if (speedOk && _haveSpeed && fabsf(speed - _speedLast) < SPEED_JUMP) {
        const float lag = clampf(dt / 1.0f, 0, 1);
        _speedRate = clampf((speed - _speedLag) / 1.0f, -8, 8);
        _speedLag += lag * (speed - _speedLag);
    } else {
        _speedRate = 0;
        _speedLag = speedOk ? speed : 0;
    }
    _haveSpeed = speedOk;
    _speedLast = speed;

    // --- Accelerometer: take out what the movement adds, the rest is "up"
    float a[3] = {ax, ay, az};
    float trust = 1;
    a[0] -= _speedRate;
    if (moving) {
        a[1] -= w[2] * speed;                   // w x (speed, 0, 0)
        a[2] += w[1] * speed;
    } else if (turning) {
        trust = 0;
    }
    const float n = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    trust *= clampf(1.5f - fabsf(n - GRAVITY) / (0.2f * GRAVITY), 0, 1);      // full to 0.1 g off, none at 0.3 g off

    float fix[3] = {0, 0, 0};
    if (n > 0.1f && trust > 0) {
        _accAge += trust * dt;
        float e[3] = {(a[1] * up[2] - a[2] * up[1]) / n, (a[2] * up[0] - a[0] * up[2]) / n, (a[0] * up[1] - a[1] * up[0]) / n};
        const float size = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
        const float k = trust / accTime * ((size > MAX_PULL && !settling) ? MAX_PULL / size : 1.0f);
        for (int i = 0; i < 3; i++) {
            fix[i] += e[i] * k * dt;
            if (!settling) _bias[i] -= e[i] * k * (accTime / ACC_TIME) * dt / (4 * ACC_TIME);
        }
        if (_settleLeft > 0) _settleLeft -= size * k * dt;      // what the quick correction moved the horizon by
    }

    // --- Magnetometer: a rotation about the vertical only
    _magUsed = false;
    if (mag) {
        const float m = sqrtf(mag[0] * mag[0] + mag[1] * mag[1] + mag[2] * mag[2]);
        const float mx = R[0][0] * mag[0] + R[0][1] * mag[1] + R[0][2] * mag[2];
        const float my = R[1][0] * mag[0] + R[1][1] * mag[1] + R[1][2] * mag[2];
        const bool strengthOk = _magField <= 0 || fabsf(m - _magField) < MAG_TOLERANCE * _magField;
        if (strengthOk && (mx * mx + my * my) > 0.01f * m * m) {
            _magUsed = true;
            const float k = ((turning && !starting) ? MAG_TURNING : 1.0f) / magTime;
            const float e = -atan2f(my, mx) * k;
            for (int i = 0; i < 3; i++) fix[i] += up[i] * e * dt;
            if (!settling && !turning) {       // (a horizon that is still settling gives a wrong heading to learn from)
                const float limit = _rested ? MAG_BIAS_REST : MAG_BIAS_NO_REST;
                const float wanted = clampf(_magBias - e * (magTime / MAG_TIME) * dt / (4 * MAG_TIME), -limit, limit);
                for (int i = 0; i < 3; i++) _bias[i] += up[i] * (wanted - _magBias);
                _magBias = wanted;
            }
        }
    }
    for (int i = 0; i < 3; i++) _bias[i] = clampf(_bias[i], -BIAS_LIMIT, BIAS_LIMIT);
    rotate(fix);
}

bool AttitudeFilter::setHeading(const float *mag) {
    if (!_started || !mag) return false;
    float R[3][3];
    matrix(R);
    const float m = sqrtf(mag[0] * mag[0] + mag[1] * mag[1] + mag[2] * mag[2]);
    const float mx = R[0][0] * mag[0] + R[0][1] * mag[1] + R[0][2] * mag[2];
    const float my = R[1][0] * mag[0] + R[1][1] * mag[1] + R[1][2] * mag[2];
    const bool strengthOk = _magField <= 0 || fabsf(m - _magField) < MAG_TOLERANCE * _magField;
    if (!strengthOk || !((mx * mx + my * my) > 0.01f * m * m)) return false;       // the same tests as update()
    const float e = -atan2f(my, mx);
    const float r[3] = {R[2][0] * e, R[2][1] * e, R[2][2] * e};     // about the vertical only
    rotate(r);
    return true;
}

float AttitudeFilter::roll() const {
    float R[3][3];
    matrix(R);
    return atan2f(R[2][1], R[2][2]) * RAD2DEG;
}

float AttitudeFilter::pitch() const {
    float R[3][3];
    matrix(R);
    return asinf(clampf(R[2][0], -1, 1)) * RAD2DEG;
}

float AttitudeFilter::heading() const {
    float R[3][3];
    matrix(R);
    const float h = -atan2f(R[1][0], R[0][0]) * RAD2DEG;
    return h < 0 ? h + 360.0f : h;
}
