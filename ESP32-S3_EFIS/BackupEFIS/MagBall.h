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
 * squashed by soft iron. The ball is divided into MAG_PATCHES patches of about
 * the same size, 110 hexagons and 12 pentagons (a ball cannot be covered with
 * hexagons alone); each needs PATCH_NEEDED readings, a little apart. Every reading kept goes into the sums for
 * two fits, a sphere (needs less of the ball) and an ellipsoid (once half of
 * it is covered). Patches are counted from the fitted centre, so a sensor
 * that is a long way off centre still fills them properly. The ellipsoid's
 * sums are kept about a point near the centre (base): its equation breaks
 * down when zero lies on its surface, and readings with no calibration can be
 * that far off.
 *
 * Once there is an ellipsoid, a reading far off it is not kept: the IMU was
 * near something magnetic just then (put down on a desk that read 81 uT
 * instead of 46, one spot took a finished ball's fit from 1.9% to 4.9%). The
 * limit is wide until most of the ball is covered, as the ellipsoid is only a
 * guess on the side not seen yet; then it is narrow, and the readings kept
 * before are checked with it too.
 *
 * Readings are in uT in the sensor's axes: X forward, Y left, Z up.
 *****************************************************************************/
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#define MAG_PATCHES			122
#define PATCH_NEEDED		3		// readings for a patch to count as covered
#define PATCH_MAX			20		// no more are kept from one patch: one place must not outweigh the rest
#define MAG_POINTS_MAX		(MAG_PATCHES * PATCH_MAX)
#define MAG_SPACING			2.5f	// uT: a reading closer than this to any one kept is not kept, so they spread over a patch
#define MAG_MIN_STEP		1.0f	// uT: a reading closer than this to the last one is the same place (for leftOutPercent())
#define PATCH_CORNERS		6		// the most corners a patch has
#define SPHERE_MIN_SPREAD	0.20f	// how much of a ball the readings must span for each fit (see spread())
#define ELLIPSOID_MIN_SPREAD 0.40f
#define ELLIPSOID_MIN_PATCHES (MAG_PATCHES / 2)
#define OFF_LIMIT_EARLY		15.0f	// %: a reading further off the ellipsoid than this is not kept
#define OFF_LIMIT			6.0f	//   the same once MAG_ENOUGH patches are covered (undisturbed readings: 1.4% rms)
#define WARN_ON				15.0f	// %: far enough off, for about half a second, to say so (a room varies by 6 to 9%
#define WARN_OFF			10.0f	//   from place to place, which came and went at random as a warning)
#define MAG_ENOUGH			((MAG_PATCHES * 9 + 9) / 10)
#define FIELD_MIN			20.0f	// uT: a fit must be about the size of the Earth's field (25 to 65).
#define FIELD_MAX			90.0f	//   Sitting still, the noise alone looks like a tiny ball
#define BASE_MOVES			10.0f	// uT: the ellipsoid's sums are made again when the sphere's centre is this far from base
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
	// The patches and their outlines. Call once.
	// The middles come from a 20-sided ball (an icosahedron): its 12 corners
	// (the pentagons), the middles of its 30 edges, and, with each face cut
	// into 4 triangles by those, the middles of the 80 triangles. Then they are
	// pushed apart a little, so the patches are nearly the same size.
	void begin() {
		const float g = 1.6180340f;						// the golden ratio
		int n = 0;
		for (int i = 0; i < 4; i++) {
			float a = i & 1 ? -1 : 1, b = i & 2 ? -g : g;
			patch[n++] = unit({ 0, a, b });
			patch[n++] = unit({ a, b, 0 });
			patch[n++] = unit({ b, 0, a });
		}
		// (corners next to each other are 63 degrees apart, the others 117 or more)
		for (int i = 0; i < 12; i++) for (int j = i + 1; j < 12; j++) {
			if (dot(patch[i], patch[j]) < 0) continue;
			patch[n++] = unit(patch[i] + patch[j]);
			for (int k = j + 1; k < 12; k++) {
				if (dot(patch[i], patch[k]) < 0 || dot(patch[j], patch[k]) < 0) continue;
				MagVector ij = unit(patch[i] + patch[j]), jk = unit(patch[j] + patch[k]), ki = unit(patch[k] + patch[i]);
				patch[n++] = unit(ij + jk + ki);
				patch[n++] = unit(patch[i] + ij + ki);
				patch[n++] = unit(patch[j] + ij + jk);
				patch[n++] = unit(patch[k] + jk + ki);
			}
		}
		for (int step = 0; step < 30; step++) {
			for (int i = 0; i < MAG_PATCHES; i++) {
				MagVector push = { 0, 0, 0 };
				for (int j = 0; j < MAG_PATCHES; j++) {
					if (j == i) continue;
					MagVector away = patch[i] - patch[j];
					float d = length(away);
					push = push + away * (1 / (d * d * d));
				}
				corner[i][0] = push - patch[i] * dot(push, patch[i]);
			}
			for (int i = 0; i < MAG_PATCHES; i++) patch[i] = unit(patch[i] + corner[i][0] * 0.002f);
		}
		for (int i = 0; i < MAG_PATCHES; i++) outline(i);
		clear();
	}

	// The corners of a patch: where it and two others are equally near, and no
	// other is nearer
	void outline(int p) {
		MagVector side = unit(cross(patch[p], fabsf(patch[p].z) < 0.9f ? MagVector{ 0, 0, 1 } : MagVector{ 1, 0, 0 }));
		MagVector up = cross(side, patch[p]);
		float angle[PATCH_CORNERS];
		int n = 0;
		for (int j = 0; j < MAG_PATCHES; j++) for (int k = j + 1; k < MAG_PATCHES; k++) {
			if (j == p || k == p || dot(patch[p], patch[j]) < 0.75f || dot(patch[p], patch[k]) < 0.75f) continue;
			MagVector v = unit(cross(patch[j] - patch[p], patch[k] - patch[p]));
			float near = dot(v, patch[p]);
			if (near < 0) { v = v * -1; near = -near; }
			bool ours = n < PATCH_CORNERS;
			for (int o = 0; o < MAG_PATCHES && ours; o++) if (dot(v, patch[o]) > near + 1e-5f) ours = false;
			if (!ours) continue;
			// in order round the patch
			float a = atan2f(dot(v, up), dot(v, side));
			int at = n++;
			for (; at > 0 && angle[at - 1] > a; at--) {
				angle[at] = angle[at - 1];
				corner[p][at] = corner[p][at - 1];
			}
			angle[at] = a;
			corner[p][at] = unit(patch[p] * 0.07f + v * 0.93f);		// a thin gap between patches
		}
		corners[p] = n;
	}

	void clear() {
		points = 0;
		covered = 0;
		memset(count, 0, sizeof(count));
		memset(sphereSums, 0, sizeof(sphereSums));
		memset(ellipsoidSums, 0, sizeof(ellipsoidSums));
		centre = counted = base = { 0, 0, 0 };
		radius = 50;
		fit = FIT_NONE;
		fitError = NAN;
		now = { 0, 0, -1 };
		disturbed = false;
		smoothOff = 0;
		leftOut = seen = 0;
		memset(seenCount, 0, sizeof(seenCount));
		lastSeen = { 0, 0, 0 };
		lastLeftOut = { 0, 0, 0 };
	}

	// A new reading. Returns true if it was kept.
	bool add(MagVector m) {
		now = unit(m - centre);
		float off = fit == FIT_ELLIPSOID ? fabsf(offBall(m)) : 0;
		smoothOff += (fminf(off, 50) - smoothOff) * 0.15f;
		disturbed = smoothOff > (disturbed ? WARN_OFF : WARN_ON);
		if (covered >= MAG_PATCHES) return false;		// complete: nothing changes it any more
		if (off > offLimit() && fit == FIT_ELLIPSOID) {
			// (after most of the ball is covered it does not matter where the IMU is put down)
			if (covered < MAG_ENOUGH && length(m - lastLeftOut) >= MAG_MIN_STEP) leftOut++;
			lastLeftOut = m;
			return false;
		}
		int p = nearest(now);
		if (length(m - lastSeen) >= MAG_MIN_STEP) {
			lastSeen = m;
			if (seenCount[p] < PATCH_MAX) { seenCount[p]++; seen++; }
		}
		for (int i = 0; i < points; i++) if (length(m - point[i]) < MAG_SPACING) return false;
		if (points >= MAG_POINTS_MAX || count[p] >= PATCH_MAX) return false;
		point[points++] = m;
		if (++count[p] == PATCH_NEEDED) covered++;
		addToSums(m);
		return true;
	}

	// How far a reading is off the ellipsoid, % of its size (+ outside)
	float offBall(MagVector reading) const {
		MagVector m = (reading - centre) * (float)FIT_SCALE;
		float v = shape[0] * m.x * m.x + shape[1] * m.y * m.y + shape[2] * m.z * m.z
			+ 2 * (shape[3] * m.x * m.y + shape[4] * m.x * m.z + shape[5] * m.y * m.z);
		return 100 * (sqrtf(fmaxf(v, 0)) - 1);
	}
	// The readings left out while covering the ball, % of all that were not the
	// same place as the last (kept or not): many means the place is bad,
	// however well the rest fit
	float leftOutPercent() const { return seen > 0 ? 100.0f * leftOut / (seen + leftOut) : 0; }
	float offLimit() const { return covered >= MAG_ENOUGH ? OFF_LIMIT : OFF_LIMIT_EARLY; }

	void addToSums(MagVector m) {
		double x = m.x * FIT_SCALE, y = m.y * FIT_SCALE, z = m.z * FIT_SCALE;
		const double s[5] = { x, y, z, 1, x * x + y * y + z * z };
		for (int i = 0; i < 4; i++) for (int j = 0; j < 5; j++) sphereSums[i][j] += s[i] * s[j];
		addToEllipsoid(m);
	}
	void addToEllipsoid(MagVector m) {
		double x = (m.x - base.x) * FIT_SCALE, y = (m.y - base.y) * FIT_SCALE, z = (m.z - base.z) * FIT_SCALE;
		const double e[10] = { x * x, y * y, z * z, 2 * x * y, 2 * x * z, 2 * y * z, 2 * x, 2 * y, 2 * z, 1 };
		for (int i = 0; i < 9; i++) for (int j = 0; j < 10; j++) ellipsoidSums[i][j] += e[i] * e[j];
	}

	// Work out the fits again. Call about once a second.
	void update() {
		fitAgain();
		if (fit == FIT_ELLIPSOID && covered >= MAG_ENOUGH && dropDisturbed()) fitAgain();
	}

	void fitAgain() {
		MagVector newCentre = centre;
		float spreadNow = spread();
		fit = FIT_NONE;
		fitError = NAN;
		if (points >= 20 && spreadNow > SPHERE_MIN_SPREAD && fitSphere(newCentre)) {
			fit = FIT_SPHERE;
			if (length(newCentre - base) > BASE_MOVES) {
				base = newCentre;
				memset(ellipsoidSums, 0, sizeof(ellipsoidSums));
				for (int i = 0; i < points; i++) addToEllipsoid(point[i]);
			}
		}
		if (covered >= ELLIPSOID_MIN_PATCHES && spreadNow > ELLIPSOID_MIN_SPREAD && fitEllipsoid(newCentre)) {
			fit = FIT_ELLIPSOID;
		}
		// The patches count from the centre: count them again when it moves
		if (fit != FIT_NONE) {
			bool moved = length(newCentre - counted) > 0.5f;
			centre = newCentre;
			if (moved) countPatches();
		}
		if (fit == FIT_ELLIPSOID) {
			float sum = 0;
			for (int i = 0; i < points; i++) {
				float off = offBall(point[i]);
				sum += off * off;
			}
			fitError = sqrtf(sum / points);
		}
	}

	void countPatches() {
		counted = centre;
		memset(count, 0, sizeof(count));
		covered = 0;
		for (int i = 0; i < points; i++) {
			int p = nearest(unit(point[i] - centre));
			if (count[p] < 255 && ++count[p] == PATCH_NEEDED) covered++;
		}
	}

	// Take out the readings kept earlier that are far off the ellipsoid.
	// Returns true if there were any.
	bool dropDisturbed() {
		int kept = 0;
		for (int i = 0; i < points; i++) {
			if (fabsf(offBall(point[i])) <= OFF_LIMIT) point[kept++] = point[i];
		}
		if (kept == points) return false;
		leftOut += (points - kept) * seen / points;		// (each stands for the readings close to it)
		points = kept;
		memset(sphereSums, 0, sizeof(sphereSums));
		memset(ellipsoidSums, 0, sizeof(ellipsoidSums));
		for (int i = 0; i < points; i++) addToSums(point[i]);
		countPatches();
		return true;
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

	// The correction for a reading: this times (reading - centre) lies on a
	// ball of radius 1. The square root of the ellipsoid's matrix, so nothing
	// is turned round (Denman and Beavers' method). Needs FIT_ELLIPSOID.
	void correction(float (&root)[3][3]) const {
		float other[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
		const float q[3][3] = { { shape[0], shape[3], shape[4] }, { shape[3], shape[1], shape[5] }, { shape[4], shape[5], shape[2] } };
		for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) root[i][j] = q[i][j] * (float)(FIT_SCALE * FIT_SCALE);
		// (scaled to be near 1, so it settles in a few steps)
		float size = (root[0][0] + root[1][1] + root[2][2]) / 3;
		for (auto &row : root) for (float &v : row) v /= size;
		for (int step = 0; step < 12; step++) {
			float a[3][3], b[3][3];
			invert(other, a);
			invert(root, b);
			for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
				root[i][j] = (root[i][j] + a[i][j]) / 2;
				other[i][j] = (other[i][j] + b[i][j]) / 2;
			}
		}
		for (auto &row : root) for (float &v : row) v *= sqrtf(size);
	}

	MagVector patch[MAG_PATCHES];					// the middle of each
	MagVector corner[MAG_PATCHES][PATCH_CORNERS];
	uint8_t corners[MAG_PATCHES];					// how many: 6, or 5
	uint8_t count[MAG_PATCHES];
	int covered;									// patches with enough readings
	MagVector point[MAG_POINTS_MAX];				// the readings kept
	int points;
	MagVector centre;								// uT, from the last fit
	float radius;									// uT, the field strength (the ellipsoid's average radius)
	MagFit fit;
	float fitError;									// %, how far the readings are from the ellipsoid (rms); NAN without one
	MagVector now;									// the direction of the last reading
	int leftOut;									// readings left out while covering the ball
	MagVector lastLeftOut;
	int seen;										// good readings that were not the same place as the last, up to PATCH_MAX a patch
	uint8_t seenCount[MAG_PATCHES];
	MagVector lastSeen;
	float smoothOff;								// how far the readings are off the ellipsoid now, %, over about 0.3 s
	bool disturbed;									// they are far off: something magnetic is near

private:
	MagVector counted = { 0, 0, 0 };				// the centre the patches were counted from
	MagVector base = { 0, 0, 0 };					// uT, what the ellipsoid's sums are measured from
	float shape[6];									// the ellipsoid round the centre: xx, yy, zz, xy, xz, yz
	double sphereSums[4][5];						// least squares, with the right hand side last
	double ellipsoidSums[9][10];

	static void invert(const float (&m)[3][3], float (&out)[3][3]) {
		MagVector r0 = { m[0][0], m[0][1], m[0][2] }, r1 = { m[1][0], m[1][1], m[1][2] }, r2 = { m[2][0], m[2][1], m[2][2] };
		MagVector c0 = cross(r1, r2), c1 = cross(r2, r0), c2 = cross(r0, r1);
		float d = 1 / dot(r0, c0);
		out[0][0] = c0.x * d; out[0][1] = c1.x * d; out[0][2] = c2.x * d;
		out[1][0] = c0.y * d; out[1][1] = c1.y * d; out[1][2] = c2.y * d;
		out[2][0] = c0.z * d; out[2][1] = c1.z * d; out[2][2] = c2.z * d;
	}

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
		newCentre = base + MagVector{ (float)(c[0] / FIT_SCALE), (float)(c[1] / FIT_SCALE), (float)(c[2] / FIT_SCALE) };

		for (int i = 0; i < 6; i++) shape[i] = (float)(s[i] / size);
		return true;
	}
};
