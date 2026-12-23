/*****************************************************************************
 * MagBall.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The sums behind the compass calibration page (CompassCal.ino): which
 * directions the magnetometer has been turned through, and how well its
 * readings fit an ellipsoid. No Arduino code here, so the same file is
 * can be tested on the Mac.
 *
 * A magnetometer turned every way in a steady field gives readings that lie
 * on a ball, moved off centre by magnetism that turns with it (hard iron) and
 * squashed by soft iron. The ball is divided into MAG_PATCHES equal patches;
 * each needs PATCH_NEEDED readings. Every reading kept goes into the sums for
 * two fits, a sphere (needs less of the ball) and an ellipsoid (once half of
 * it is covered). Patches are counted from the fitted centre, so a sensor
 * that is a long way off centre still fills them properly.
 *
 * Readings are in uT in the sensor's axes: X forward, Y left, Z up.
 *****************************************************************************/
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#define MAG_PATCHES			100
#define PATCH_NEEDED		3		// readings for a patch to count as covered
#define PATCH_MAX			20		// no more are kept from one patch: sitting still must not outweigh the rest
#define MAG_POINTS_MAX		(MAG_PATCHES * PATCH_MAX)
#define MAG_MIN_STEP		1.0f	// uT: a reading closer than this to the last one kept is the same place
#define PATCH_CORNERS		12		// the outline of a patch, for drawing it
#define SPHERE_MIN_SPREAD	0.20f	// how much of a ball the readings must span for each fit (see spread())
#define ELLIPSOID_MIN_SPREAD 0.40f
#define ELLIPSOID_MIN_PATCHES (MAG_PATCHES / 2)
#define FIELD_MIN			20.0f	// uT: a fit must be about the size of the Earth's field (25 to 65).
#define FIELD_MAX			90.0f	//   Sitting still, the noise alone looks like a tiny ball
#define FIT_SCALE			0.02	// readings are divided by 50 uT in the sums, so they stay near 1

struct MagVector { float x, y, z; };

inline MagVector operator-(MagVector a, MagVector b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline MagVector operator+(MagVector a, MagVector b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline MagVector operator*(MagVector a, float k) { return { a.x * k, a.y * k, a.z * k }; }
inline float dot(MagVector a, MagVector b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline MagVector cross(MagVector a, MagVector b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline float length(MagVector a) { return sqrtf(dot(a, a)); }
inline MagVector unit(MagVector a) { float n = length(a); return n > 1e-6f ? a * (1 / n) : MagVector{ 0, 0, -1 }; }

enum MagFit { FIT_NONE, FIT_SPHERE, FIT_ELLIPSOID };

class MagBall {
public:
	// The patches: evenly spread directions, and the outline of the area
	// nearest to each. Call once (about 1.5 million sums).
	void begin() {
		for (int i = 0; i < MAG_PATCHES; i++) {
			float z = 1 - (2 * i + 1.0f) / MAG_PATCHES;
			float r = sqrtf(1 - z * z), angle = i * 2.39996323f;	// the golden angle
			patch[i] = { r * cosf(angle), r * sinf(angle), z };
		}
		for (int i = 0; i < MAG_PATCHES; i++) {
			MagVector side = unit(cross(patch[i], fabsf(patch[i].z) < 0.9f ? MagVector{ 0, 0, 1 } : MagVector{ 1, 0, 0 }));
			MagVector up = cross(side, patch[i]);
			for (int c = 0; c < PATCH_CORNERS; c++) {
				float a = c * 2 * (float)M_PI / PATCH_CORNERS;
				MagVector way = side * cosf(a) + up * sinf(a);
				// out from the middle until another patch is nearer
				float low = 0, high = 0.6f;
				for (int step = 0; step < 8; step++) {
					float middle = (low + high) / 2;
					if (nearest(patch[i] * cosf(middle) + way * sinf(middle)) == i) low = middle; else high = middle;
				}
				low *= 0.93f;							// a thin gap between patches
				corner[i][c] = patch[i] * cosf(low) + way * sinf(low);
			}
		}
		clear();
	}

	void clear() {
		points = 0;
		covered = 0;
		memset(count, 0, sizeof(count));
		memset(sphereSums, 0, sizeof(sphereSums));
		memset(ellipsoidSums, 0, sizeof(ellipsoidSums));
		centre = { 0, 0, 0 };
		radius = 50;
		fit = FIT_NONE;
		fitError = NAN;
		now = { 0, 0, -1 };
	}

	// A new reading. Returns true if it was kept.
	bool add(MagVector m) {
		now = unit(m - centre);
		if (points > 0 && length(m - point[points - 1]) < MAG_MIN_STEP) return false;
		int p = nearest(now);
		if (points >= MAG_POINTS_MAX || count[p] >= PATCH_MAX) return false;
		point[points++] = m;
		if (++count[p] == PATCH_NEEDED) covered++;

		double x = m.x * FIT_SCALE, y = m.y * FIT_SCALE, z = m.z * FIT_SCALE;
		const double s[5] = { x, y, z, 1, x * x + y * y + z * z };
		for (int i = 0; i < 4; i++) for (int j = 0; j < 5; j++) sphereSums[i][j] += s[i] * s[j];
		const double e[10] = { x * x, y * y, z * z, 2 * x * y, 2 * x * z, 2 * y * z, 2 * x, 2 * y, 2 * z, 1 };
		for (int i = 0; i < 9; i++) for (int j = 0; j < 10; j++) ellipsoidSums[i][j] += e[i] * e[j];
		return true;
	}

	// Work out the fits again. Call about once a second.
	void update() {
		MagVector newCentre = centre;
		float spreadNow = spread();
		fit = FIT_NONE;
		fitError = NAN;
		if (covered >= ELLIPSOID_MIN_PATCHES && spreadNow > ELLIPSOID_MIN_SPREAD && fitEllipsoid(newCentre)) {
			fit = FIT_ELLIPSOID;
		} else if (points >= 20 && spreadNow > SPHERE_MIN_SPREAD && fitSphere(newCentre)) {
			fit = FIT_SPHERE;
		}
		// The patches count from the centre: count them again when it moves
		if (fit != FIT_NONE && length(newCentre - centre) > 0.5f) {
			centre = newCentre;
			memset(count, 0, sizeof(count));
			covered = 0;
			for (int i = 0; i < points; i++) {
				int p = nearest(unit(point[i] - centre));
				if (count[p] < 255 && ++count[p] == PATCH_NEEDED) covered++;
			}
		}
	}

	int nearest(MagVector direction) const {
		int best = 0;
		float bestDot = -2;
		for (int i = 0; i < MAG_PATCHES; i++) {
			float d = dot(direction, patch[i]);
			if (d > bestDot) { bestDot = d; best = i; }
		}
		return best;
	}

	bool isCovered(int p) const { return count[p] >= PATCH_NEEDED; }
	int percent() const { return covered * 100 / MAG_PATCHES; }

	// The patch still to do that is nearest to a direction, -1 if none
	int nearestGap(MagVector direction) const {
		int best = -1;
		float bestDot = -2;
		for (int i = 0; i < MAG_PATCHES; i++) {
			float d = dot(direction, patch[i]);
			if (!isCovered(i) && d > bestDot) { bestDot = d; best = i; }
		}
		return best;
	}

	// How much of a ball the readings span: 1 all of it, 0 when they lie in a
	// plane (one flat circle says nothing about the third direction)
	float spread() const {
		if (points < 4) return 0;
		double n = sphereSums[3][3], c[3][3];
		for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
			c[i][j] = sphereSums[i][j] / n - sphereSums[i][3] / n * sphereSums[j][3] / n;
		}
		double third = (c[0][0] + c[1][1] + c[2][2]) / 3;
		double d = c[0][0] * (c[1][1] * c[2][2] - c[1][2] * c[2][1]) - c[0][1] * (c[1][0] * c[2][2] - c[1][2] * c[2][0])
			+ c[0][2] * (c[1][0] * c[2][1] - c[1][1] * c[2][0]);
		if (third < 0.05) return 0;					// under 11 uT across: only noise, or hardly turned
		return (float)(d / (third * third * third));
	}

	MagVector patch[MAG_PATCHES];					// the middle of each
	MagVector corner[MAG_PATCHES][PATCH_CORNERS];
	uint8_t count[MAG_PATCHES];
	int covered;									// patches with enough readings
	MagVector point[MAG_POINTS_MAX];				// the readings kept
	int points;
	MagVector centre;								// uT, from the last fit
	float radius;									// uT, the field strength (the ellipsoid's average radius)
	MagFit fit;
	float fitError;									// %, how far the readings are from the ellipsoid (rms); NAN without one
	MagVector now;									// the direction of the last reading

private:
	double sphereSums[4][5];						// least squares, with the right hand side last
	double ellipsoidSums[9][10];

	// Solve N equations (Gauss, with pivoting). False if they do not say enough.
	template <int N> static bool solve(const double (&sums)[N][N + 1], double (&answer)[N]) {
		double a[N][N + 1];
		memcpy(a, sums, sizeof(a));
		for (int i = 0; i < N; i++) {
			int p = i;
			for (int r = i + 1; r < N; r++) if (fabs(a[r][i]) > fabs(a[p][i])) p = r;
			if (fabs(a[p][i]) < 1e-9) return false;
			if (p != i) for (int c = 0; c <= N; c++) { double t = a[i][c]; a[i][c] = a[p][c]; a[p][c] = t; }
			for (int r = 0; r < N; r++) {
				if (r == i) continue;
				double f = a[r][i] / a[i][i];
				for (int c = i; c <= N; c++) a[r][c] -= f * a[i][c];
			}
		}
		for (int i = 0; i < N; i++) answer[i] = a[i][N] / a[i][i];
		return true;
	}

	// Keep a fitted field strength if it could be the Earth's
	bool fieldSize(double strength) {
		if (strength < FIELD_MIN || strength > FIELD_MAX) return false;
		radius = (float)strength;
		return true;
	}

	// |m|^2 = 2 centre.m + k
	bool fitSphere(MagVector &newCentre) {
		double s[4];
		if (!solve(sphereSums, s)) return false;
		double r2 = s[3] + (s[0] * s[0] + s[1] * s[1] + s[2] * s[2]) / 4;
		if (r2 <= 0 || !fieldSize(sqrt(r2) / FIT_SCALE)) return false;
		newCentre = { (float)(s[0] / 2 / FIT_SCALE), (float)(s[1] / 2 / FIT_SCALE), (float)(s[2] / 2 / FIT_SCALE) };
		return true;
	}

	// m'Qm + 2 u.m = 1 (Q symmetric): the centre is -Q^-1 u
	bool fitEllipsoid(MagVector &newCentre) {
		double s[9];
		if (!solve(ellipsoidSums, s)) return false;
		const double q[3][4] = { { s[0], s[3], s[4], -s[6] }, { s[3], s[1], s[5], -s[7] }, { s[4], s[5], s[2], -s[8] } };
		double c[3];
		if (!solve(q, c)) return false;
		double size = 1 - (s[6] * c[0] + s[7] * c[1] + s[8] * c[2]);
		// (at the centre m'Qm + 2 u.m = u.centre, so the ellipsoid is
		// (m - centre)'Q(m - centre) = size, all positive for a real one)
		double det = q[0][0] * (q[1][1] * q[2][2] - q[1][2] * q[2][1]) - q[0][1] * (q[1][0] * q[2][2] - q[1][2] * q[2][0])
			+ q[0][2] * (q[1][0] * q[2][1] - q[1][1] * q[2][0]);
		double minor = q[0][0] * q[1][1] - q[0][1] * q[1][0];
		if (size < 0) { size = -size; det = -det; for (int i = 0; i < 9; i++) s[i] = -s[i]; }
		if (s[0] <= 0 || minor <= 0 || det <= 0) return false;
		if (!fieldSize(sqrt(size) / pow(det, 1.0 / 6) / FIT_SCALE)) return false;
		newCentre = { (float)(c[0] / FIT_SCALE), (float)(c[1] / FIT_SCALE), (float)(c[2] / FIT_SCALE) };

		float sum = 0;
		for (int i = 0; i < points; i++) {
			MagVector m = (point[i] - newCentre) * (float)FIT_SCALE;
			float v = (float)s[0] * m.x * m.x + (float)s[1] * m.y * m.y + (float)s[2] * m.z * m.z
				+ 2 * ((float)s[3] * m.x * m.y + (float)s[4] * m.x * m.z + (float)s[5] * m.y * m.z);
			float off = sqrtf(fmaxf(v / (float)size, 0)) - 1;
			sum += off * off;
		}
		fitError = 100 * sqrtf(sum / points);
		return true;
	}
};
