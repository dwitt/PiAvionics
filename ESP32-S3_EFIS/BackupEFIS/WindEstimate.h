/*****************************************************************************
 * WindEstimate.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The wind, worked out as the Pi EFIS does (EFIS/support/windEstimate.mjs,
 * kept the same: EFIS/tests/test_wind_estimate.py compares the two):
 *    wind = ground vector (GPS ground speed along the magnetic track)
 *         - air vector (true airspeed along the magnetic heading)
 * averaged over about 10 s. Directions are magnetic, as the compass.
 *
 * No wind is given with a speed below WIND_MIN_SPEED_KT (on the ground), without
 * a trusted heading, true airspeed and GPS, or until WIND_WARM_UP_S of good
 * samples. In a turn the last wind is held.
 *****************************************************************************/
#pragma once
#include <math.h>

#define WIND_MIN_SPEED_KT		30
#define WIND_HOLD_TURN_DEG_S	2
#define WIND_AVERAGE_S			10.0f
#define WIND_WARM_UP_S			5.0f

class WindEstimate {
public:
	bool known = false;
	float from = 0;				// the magnetic direction it blows from, degrees
	float speed = 0;			// knots

	// Add a sample. dt: seconds since the last one
	void update(bool inputsValid, float groundSpeed, float track, float tas, float heading, float turnRate, float dt) {
		const float rad = M_PI / 180;
		known = false;
		if (!inputsValid || groundSpeed < WIND_MIN_SPEED_KT || tas < WIND_MIN_SPEED_KT) {
			seconds = 0;
			return;
		}
		if (fabsf(turnRate) <= WIND_HOLD_TURN_DEG_S) {
			const float n = groundSpeed * cosf(track * rad) - tas * cosf(heading * rad);
			const float e = groundSpeed * sinf(track * rad) - tas * sinf(heading * rad);
			dt = fminf(fmaxf(dt, 0), 1);
			const float k = seconds == 0 ? 1 : 1 - expf(-dt / WIND_AVERAGE_S);
			north += (n - north) * k;
			east += (e - east) * k;
			seconds += dt;
		}
		if (seconds < WIND_WARM_UP_S) return;
		known = true;
		speed = hypotf(north, east);
		from = fmodf(atan2f(east, north) / rad + 540, 360);		// it blows towards atan2(east, north)
	}

private:
	float north = 0, east = 0;	// the averaged wind, the way it blows (knots)
	float seconds = 0;			// of good samples since the last reset
};
