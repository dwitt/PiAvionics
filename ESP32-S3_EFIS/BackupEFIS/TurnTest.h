/*****************************************************************************
 * TurnTest.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The sums behind the turn test on the compass page (CompassCal.ino): does
 * the compass turn by as much as the IMU does? No Arduino code here, so it
 * can be tested on the Mac.
 *
 * The IMU is set down, left still, turned about 90 degrees, and so on until it
 * is back where it started: there the compass must read as it did at first, so
 * a turn the gyro lost is found out (repeats). At each stop the compass and the accelerometer
 * are averaged. Between stops the gyro is added up, which gives the real turn
 * to a degree or two, so the turns need not be exactly 90 degrees and the IMU
 * may be picked up on the way. Every angle is about the vertical the
 * accelerometer finds at the stop, so the surface need not be level.
 *
 * The compass's error at each stop is its heading less the gyro's. North
 * itself is not known, so only the differences between the directions count:
 * the result is half the spread of the errors (+/- so many degrees). It is
 * worked out for the compass as the IMU uses it now, and for its readings
 * without any calibration with the ball's correction (new).
 *
 * Readings are in the sensor's axes: X forward, Y left, Z up.
 *****************************************************************************/
#pragma once
#include "MagBall.h"

#define TURN_STOPS			5			// four directions, and the first again
#define STILL_RATE			3.0f		// deg/s: turning faster than this is not still (its zero can be 1 deg/s off)
#define STILL_CHANGE		1.5f		// deg/s: nor is a rate that changes more than this
#define STILL_TIME			1.0f		// s still before the countdown starts
#define MEASURE_TIME		8.0f		// s averaged at each stop
#define TURN_MIN			45.0f		// degrees between stops
#define TURN_MAX			150.0f
#define TURN_TOO_FAST		245.0f		// deg/s: the gyro reads up to about 250 to 285
#define TOO_FAST_TIME		0.40f		// s of that since the last stop before the turn is lost. A brisk turn has
										//   about 0.1 s of it and still adds up; REPEATS_MAX finds one that does not
#define REPEATS_MAX			4.0f		// degrees: back at the start, the compass and the gyro must agree this well
#define TURN_GAP			0.15f		// s: readings missing for longer lose the turn
#define TILT_MAX			30.0f		// degrees from level at a stop
#define SPOT_VARIES			6.0f		// %: the field's strength should be the same at every stop

enum TurnState { TURN_OFF, TURN_SET_DOWN, TURN_MEASURING, TURN_TURNING, TURN_RESULT };
enum TurnProblem { PROBLEM_NONE, PROBLEM_TOO_FAST, PROBLEM_LOST, PROBLEM_TILTED };

// The nose's heading, degrees 0 to 360, with a direction taken as north and
// another as up (both in the sensor's axes)
inline float headingFrom(MagVector north, MagVector up) {
	up = unit(up);
	MagVector flat = north - up * dot(north, up);
	MagVector east = cross(flat, up);
	float h = atan2f(east.x, flat.x) * 57.29578f;
	return h < 0 ? h + 360 : h;
}
// An angle as -180 to 180
inline float halfCircle(float a) { a = fmodf(a, 360); return a > 180 ? a - 360 : a <= -180 ? a + 360 : a; }

class TurnTest {
public:
	void begin(const MagBall &ball) {
		stops = 0;
		centre = ball.centre;
		ball.correction(correct);
		problem = PROBLEM_NONE;
		state = TURN_SET_DOWN;
		total = turn = tooFast = 0;
		haveGyro = false;
		restartStill();
	}
	void stop() { state = TURN_OFF; }

	// Each reading as it arrives. The gyro (deg/s) comes with the time it was
	// read, 64 us steps, so a frame that is lost on the way does no harm.
	void gyro(MagVector rate, uint16_t time) {
		if (state == TURN_OFF || state == TURN_RESULT) return;
		float dt = haveGyro ? (uint16_t)(time - lastTime) * 64e-6f : 0;
		lastTime = time;
		haveGyro = true;

		// Still? The highest and lowest rate since it was put down
		stillFor += dt;
		const float r[3] = { rate.x, rate.y, rate.z };
		bool moved = length(rate) > STILL_RATE;
		for (int i = 0; i < 3; i++) {
			low[i] = fminf(low[i], r[i]);
			high[i] = fmaxf(high[i], r[i]);
			if (high[i] - low[i] > STILL_CHANGE) moved = true;
		}
		if (moved) {
			if (state == TURN_MEASURING) state = stops > 0 ? TURN_TURNING : TURN_SET_DOWN;
			restartStill();
		}

		if (stops > 0 && state != TURN_MEASURING) {
			if (dt > TURN_GAP) return fail(PROBLEM_LOST);
			if (fabsf(rate.x) > TURN_TOO_FAST || fabsf(rate.y) > TURN_TOO_FAST || fabsf(rate.z) > TURN_TOO_FAST) tooFast += dt;
			if (tooFast > TOO_FAST_TIME) return fail(PROBLEM_TOO_FAST);
			// The last stop's nose and up, carried along in the sensor's axes
			MagVector w = (rate - gyroZero) * (dt / 57.29578f);
			reference = carried(reference, w);
			up = carried(up, w);
			turn = halfCircle(headingFrom(reference, up));
		}

		if (state == TURN_MEASURING) {
			gyroSum = gyroSum + rate;
			gyroCount++;
			if (stillFor >= STILL_TIME + MEASURE_TIME) finishStop();
		} else if (stillFor >= STILL_TIME && (stops == 0 || (fabsf(turn) >= TURN_MIN && fabsf(turn) <= TURN_MAX))) {
			state = TURN_MEASURING;
			gyroSum = accelSum = nowSum = cleanSum = { 0, 0, 0 };
			gyroCount = accelCount = nowCount = cleanCount = 0;
		}
	}
	void accel(MagVector a) { if (state == TURN_MEASURING) { accelSum = accelSum + a; accelCount++; } }
	void magNow(MagVector m) { if (state == TURN_MEASURING) { nowSum = nowSum + m; nowCount++; } }			// as the IMU uses it
	void magClean(MagVector m) { if (state == TURN_MEASURING) { cleanSum = cleanSum + m; cleanCount++; } }	// with no calibration

	float secondsLeft() const { return fmaxf(STILL_TIME + MEASURE_TIME - stillFor, 0); }
	// The angle from the start, + to the right
	float angle() const { return total + (state == TURN_TURNING ? turn : 0); }

	TurnState state = TURN_OFF;
	TurnProblem problem;			// why the last one was started again
	int stops;						// measured so far
	float turn;						// degrees since the last stop, + to the right
	float total;					// degrees from the first stop to the last one
	float stopAngle[TURN_STOPS];	// where each stop is, by the gyro

	// The result
	float errorNow[TURN_STOPS], errorNew[TURN_STOPS];	// degrees, about their middle
	float spreadNow, spreadNew;		// +/- degrees
	float repeats;					// degrees between the compass's first and last stop, after the gyro's turn
	float spotVaries;				// %, how much the field's strength differs between the stops
	bool steady() const { return repeats <= REPEATS_MAX; }
	bool goodSpot() const { return spotVaries <= SPOT_VARIES; }

private:
	MagVector centre;
	float correct[3][3];
	MagVector reference, up, gyroZero;
	MagVector gyroSum, accelSum, nowSum, cleanSum;
	int gyroCount, accelCount, nowCount, cleanCount;
	float headingNow[TURN_STOPS], headingNew[TURN_STOPS], strength[TURN_STOPS];
	float tooFast;					// s since the last stop
	float stillFor, low[3], high[3];
	uint16_t lastTime;
	bool haveGyro;

	void restartStill() {
		stillFor = 0;
		for (int i = 0; i < 3; i++) { low[i] = 1e9f; high[i] = -1e9f; }
	}

	// A direction that stays put while the sensor turns by w (radians)
	static MagVector carried(MagVector v, MagVector w) {
		float a = length(w);
		if (a < 1e-9f) return v;
		MagVector k = w * (-1 / a);
		return v * cosf(a) + cross(k, v) * sinf(a) + k * (dot(k, v) * (1 - cosf(a)));
	}

	void fail(TurnProblem why) {
		stops = 0;
		total = turn = tooFast = 0;
		problem = why;
		state = TURN_SET_DOWN;
		restartStill();
	}

	void finishStop() {
		if (accelCount == 0 || nowCount == 0 || cleanCount == 0) return fail(PROBLEM_LOST);
		MagVector a = unit(accelSum), c = cleanSum * (1.0f / cleanCount) - centre;
		if (a.z < cosf(TILT_MAX / 57.29578f)) return fail(PROBLEM_TILTED);
		MagVector n = { correct[0][0] * c.x + correct[0][1] * c.y + correct[0][2] * c.z,
			correct[1][0] * c.x + correct[1][1] * c.y + correct[1][2] * c.z,
			correct[2][0] * c.x + correct[2][1] * c.y + correct[2][2] * c.z };
		if (stops > 0) total += turn;
		stopAngle[stops] = total;
		headingNow[stops] = headingFrom(nowSum, a);
		headingNew[stops] = headingFrom(n, a);
		strength[stops] = length(n);
		// from here on: the nose at this stop, and the gyro's zero here
		gyroZero = gyroSum * (1.0f / gyroCount);
		up = a;
		reference = unit(MagVector{ 1, 0, 0 } - a * a.x);
		turn = tooFast = 0;
		problem = PROBLEM_NONE;
		restartStill();
		state = ++stops < TURN_STOPS ? TURN_TURNING : TURN_RESULT;
		if (state == TURN_RESULT) result();
	}

	// Half the spread of a compass's errors, and the errors about their middle
	float errors(const float *heading, float *error) {
		float lowest = 0, highest = 0;
		for (int i = 0; i < TURN_STOPS; i++) {
			error[i] = halfCircle((heading[i] - heading[0]) - stopAngle[i]);
			lowest = fminf(lowest, error[i]);
			highest = fmaxf(highest, error[i]);
		}
		for (int i = 0; i < TURN_STOPS; i++) error[i] -= (lowest + highest) / 2;
		return (highest - lowest) / 2;
	}
	void result() {
		spreadNow = errors(headingNow, errorNow);
		spreadNew = errors(headingNew, errorNew);
		repeats = fabsf(errorNow[TURN_STOPS - 1] - errorNow[0]);
		float lowest = strength[0], highest = strength[0];
		for (int i = 1; i < TURN_STOPS; i++) { lowest = fminf(lowest, strength[i]); highest = fmaxf(highest, strength[i]); }
		spotVaries = 100 * (highest - lowest) / ((highest + lowest) / 2);
	}
};
