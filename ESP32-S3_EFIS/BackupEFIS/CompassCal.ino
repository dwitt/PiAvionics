/*****************************************************************************
 * CompassCal.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The compass calibration page: shows which ways the IMU has been turned
 * while its magnetometer is recorded, so nothing is missed. The readings come
 * from an IMU_AHRS built with RAW_DATA (0x86, 20 a second); the page can only
 * be reached (a hold of the knob, after the engine pages) while they arrive.
 * The sums are in MagBall.h.
 *
 * The ball is every direction the Earth's field can come from, as seen by the
 * IMU, in 100 patches: dark until the IMU has been turned that way, then
 * green. The white dots are the readings themselves: they lie on the surface
 * of the ball when the sensor is good and nothing magnetic is near. The ball
 * turns with the IMU, so the middle (the cyan ring) is always the direction
 * it reads now. The arrow points to the nearest patch still to do (yellow
 * outline), and the words under the ball say which side of the IMU to point
 * at the ground to get there. (In the northern hemisphere the field points
 * steeply down, about 20 degrees from straight down here, so pointing a side
 * down and turning it round covers the patches about there.)
 *
 * A reading made near something magnetic is not counted once half the ball is
 * covered. The page says METAL NEARBY only when the field is far off for a
 * moment. At 100% the ball is complete and nothing changes it any more.
 *
 * FIT is how far the readings are from a true ellipsoid; a poor one means
 * something magnetic is near, or moving against the IMU. DONE needs
 * DONE_PERCENT of the patches and a fit that is not poor. The page only
 * guides and measures: nothing in the IMU is changed. The recording
 * (CAN_LOGGER) has every reading, whatever page is shown.
 *
 * The knob: a turn turns the ball to see the other side (it comes back after
 * a few seconds); a long press, let go, starts again from nothing; the hold
 * goes back to the EFIS. Readings count only while this page is shown.
 *****************************************************************************/

#define BALL_RADIUS				138
#define BALL_CENTRE_Y			236
#define COMPASS_TIMEOUT_MS		1000	// no reading for this long: say so
#define COMPASS_FIT_MS			1000	// the fits are worked out this often
#define DONE_PERCENT			(MAG_ENOUGH * 100 / MAG_PATCHES)
#define DISTURBED_MESSAGE_MS	1000	// METAL NEARBY stays this long after the last such reading
#define FIT_GOOD_PERCENT		3.0f
#define FIT_POOR_PERCENT		5.0f
#define LEFT_OUT_FAIR_PERCENT	3.0f	// this many readings left out is only a fair fit, however well the rest fit
#define LEFT_OUT_POOR_PERCENT	10.0f	// and this many a poor one: the place is bad
#define VIEW_TURN_PER_CLICK		15.0f	// degrees
#define VIEW_TURN_TIMEOUT_MS	5000
#define RESTART_MESSAGE_MS		2000
#define TARGET_MS				4000	// the patch pointed to is chosen again this often

#define PATCH_EMPTY_COLOUR		0x34383F
#define PATCH_DONE_COLOUR		0x08A040

static MagBall *magBall = NULL;				// in PSRAM (29 KB)
static uint32_t timeMagReading = 0;			// when the last reading arrived
static uint32_t magFitTime = 0;
static MagVector viewRight = { 0, 1, 0 }, viewUp = { 1, 0, 0 }, viewOut = { 0, 0, -1 };	// the screen's directions, on the ball
static float viewTurn = 0;					// degrees, from the knob
static uint32_t viewTurnTime = 0;
static uint32_t disturbedTime = 0;			// when a reading was last left out
static uint32_t restartTime = 0;			// when it was started again
static int targetPatch = -1;
static uint32_t targetTime = 0;

void compassSetup() {
	magBall = (MagBall *)ps_malloc(sizeof(MagBall));
	if (magBall == NULL) {
		Serial.println("Compass page: no memory");
		return;
	}
	magBall->begin();
}

// True while the IMU sends its magnetometer readings
bool compassReadingsArriving() {
	return magBall != NULL && fresh(timeMagReading, COMPASS_TIMEOUT_MS);
}

// A 0x86 frame (from handleCanFrame()): X, Y, Z in 0.01 uT
void compassReading(const uint8_t *b) {
	int16_t x = int16At(b, 0), y = int16At(b, 2), z = int16At(b, 4);
	if (x == NO_VALUE || y == NO_VALUE || z == NO_VALUE) {
		return;
	}
	timeMagReading = stampFor(true);
	if (displayMode == MODE_COMPASS && magBall != NULL) {
		magBall->add({ x * 0.01f, y * 0.01f, z * 0.01f });
		if (magBall->disturbed) {
			disturbedTime = millis();
		}
	}
}

/*****************************************************************************
 * The knob on this page (from readKnob(), UserInput.ino)
 *****************************************************************************/
void compassKnob(int event, int clicks) {
	if (clicks != 0) {
		viewTurn = fmodf(viewTurn + clicks * VIEW_TURN_PER_CLICK, 360.0f);
		viewTurnTime = millis();
	}
	if (event == BUTTON_LONG_RELEASE && magBall != NULL) {
		magBall->clear();
		targetPatch = -1;
		disturbedTime = 0;
		viewTurn = 0;
		restartTime = millis();
#ifdef DEBUG
		Serial.printf("%.1f s: compass page started again\n", millis() / 1000.0);
#endif
	}
}

/*****************************************************************************
 * Turn the view so the direction read now is in the middle: the shortest way
 * from the last view, so the ball rolls and never spins, and a little at a
 * time, so noise does not shake it
 *****************************************************************************/
void turnView() {
	viewOut = unit(viewOut + (magBall->now - viewOut) * 0.35f);
	viewRight = unit(viewRight - viewOut * dot(viewRight, viewOut));
	viewUp = cross(viewOut, viewRight);
	if (viewTurn != 0 && millis() - viewTurnTime > VIEW_TURN_TIMEOUT_MS) {
		viewTurn = 0;
	}
}

// The outline of a patch on the screen. Corners round the back are moved to
// the ball's edge.
void patchOutline(int p, MagVector right, MagVector up, MagVector out, int16_t *x, int16_t *y) {
	for (int c = 0; c < PATCH_CORNERS; c++) {
		MagVector v = magBall->corner[p][c];
		float px = dot(v, right), py = dot(v, up);
		if (dot(v, out) < 0) {
			float n = sqrtf(px * px + py * py);
			px /= n;
			py /= n;
		}
		x[c] = CENTRE_X + lroundf(px * BALL_RADIUS);
		y[c] = BALL_CENTRE_Y - lroundf(py * BALL_RADIUS);
	}
}

// The side of the IMU to point down to bring a direction to the field, for
// example "NOSE + LEFT"
void sideText(MagVector d, char *text, size_t size) {
	const float amount[3] = { fabsf(d.x), fabsf(d.y), fabsf(d.z) };
	const char *names[3] = { d.x > 0 ? "NOSE" : "TAIL", d.y > 0 ? "LEFT" : "RIGHT", d.z > 0 ? "TOP" : "BOTTOM" };
	int first = 0;
	for (int i = 1; i < 3; i++) if (amount[i] > amount[first]) first = i;
	int second = (first + 1) % 3, other = (first + 2) % 3;
	if (amount[other] > amount[second]) second = other;
	if (amount[second] > 0.4f) {
		snprintf(text, size, "%s + %s", names[first], names[second]);
	} else {
		snprintf(text, size, "%s", names[first]);
	}
}

/*****************************************************************************
 * Draw the page (the whole frame)
 *****************************************************************************/
void drawCompassPage() {
	uint16_t black = rgb565(OUTLINE_COLOUR), white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR);
	uint16_t green = rgb565(PATCH_DONE_COLOUR), yellow = rgb565(POINTER_COLOUR), cyan = rgb565(SETTING_COLOUR);
	for (int y = 0; y < SCREEN_SIZE; y++) {
		canvas->drawFastHLine(CENTRE_X - rowHalfWidth[y], y, 2 * rowHalfWidth[y], black);
	}
	if (magBall == NULL) {
		textMidAt(&FreeSans12pt7b, CENTRE_X, CENTRE_Y, "NO MEMORY", rgb565(WARNING_COLOUR));
		return;
	}
	if (millis() - magFitTime >= COMPASS_FIT_MS) {
		magFitTime = millis();
		magBall->update();
	}
	turnView();

	// The view, with the knob's turn about the upright
	float turn = viewTurn * DEG_TO_RAD;
	MagVector right = viewRight * cosf(turn) + viewOut * sinf(turn);
	MagVector out = viewOut * cosf(turn) - viewRight * sinf(turn);
	MagVector up = viewUp;

	bool arriving = compassReadingsArriving();
	int percent = magBall->percent();
	bool enough = percent >= DONE_PERCENT;
	bool poor = magBall->fit == FIT_ELLIPSOID && (magBall->fitError > FIT_POOR_PERCENT || magBall->leftOutPercent() > LEFT_OUT_POOR_PERCENT);
	bool good = !poor && magBall->fitError <= FIT_GOOD_PERCENT && magBall->leftOutPercent() <= LEFT_OUT_FAIR_PERCENT;
	bool done = enough && magBall->fit == FIT_ELLIPSOID && !poor;

	// The patch to point to: the nearest, kept until it is done or for a while
	if (targetPatch < 0 || magBall->isCovered(targetPatch) || millis() - targetTime > TARGET_MS) {
		targetPatch = magBall->nearestGap(magBall->now);
		targetTime = millis();
	}

	//------------------------------------------------------------------------
	// The ball: the patches on this side, then the readings
	//------------------------------------------------------------------------
	int16_t x[PATCH_CORNERS], y[PATCH_CORNERS];
	for (int p = 0; p < MAG_PATCHES; p++) {
		float facing = dot(magBall->patch[p], out);
		if (facing < -0.15f) {
			continue;
		}
		// darker towards the edge, so it looks round
		uint32_t c = magBall->isCovered(p) ? PATCH_DONE_COLOUR : PATCH_EMPTY_COLOUR;
		float light = 0.5f + 0.5f * max(facing, 0.0f);
		uint16_t colour = rgb565(((uint32_t)((c >> 16) * light) << 16) | ((uint32_t)(((c >> 8) & 0xFF) * light) << 8) | (uint32_t)((c & 0xFF) * light));
		patchOutline(p, right, up, out, x, y);
		for (int i = 1; i < PATCH_CORNERS - 1; i++) {
			canvas->fillTriangle(x[0], y[0], x[i], y[i], x[i + 1], y[i + 1], colour);
		}
	}
	for (int i = 0; i < magBall->points; i++) {
		MagVector v = (magBall->point[i] - magBall->centre) * (1 / magBall->radius);
		if (dot(v, out) > 0) {
			int px = CENTRE_X + lroundf(dot(v, right) * BALL_RADIUS), py = BALL_CENTRE_Y - lroundf(dot(v, up) * BALL_RADIUS);
			if (abs(px - CENTRE_X) < BALL_RADIUS + 30 && abs(py - BALL_CENTRE_Y) < BALL_RADIUS + 30) {
				canvas->fillRect(px, py, 2, 2, white);
			}
		}
	}

	//------------------------------------------------------------------------
	// The patch to do next: its outline, and an arrow outside the ball
	//------------------------------------------------------------------------
	if (targetPatch >= 0 && !done) {
		MagVector t = magBall->patch[targetPatch];
		if (dot(t, out) > 0) {
			patchOutline(targetPatch, right, up, out, x, y);
			for (int i = 0; i < PATCH_CORNERS; i++) {
				int j = (i + 1) % PATCH_CORNERS;
				canvas->drawLine(x[i], y[i], x[j], y[j], yellow);
				canvas->drawLine(x[i] + 1, y[i], x[j] + 1, y[j], yellow);
			}
		}
		float ax = dot(t, right), ay = -dot(t, up), n = sqrtf(ax * ax + ay * ay);
		if (n > 0.15f) {
			ax /= n;
			ay /= n;
			float tip = BALL_RADIUS + 31, base = BALL_RADIUS + 6;
			canvas->fillTriangle(CENTRE_X + ax * tip, BALL_CENTRE_Y + ay * tip,
				CENTRE_X + ax * base - ay * 21, BALL_CENTRE_Y + ay * base + ax * 21,
				CENTRE_X + ax * base + ay * 21, BALL_CENTRE_Y + ay * base - ax * 21, yellow);
		}
	}

	// The direction read now
	MagVector n = magBall->now;
	if (arriving && dot(n, out) > 0) {
		int px = CENTRE_X + lroundf(dot(n, right) * BALL_RADIUS), py = BALL_CENTRE_Y - lroundf(dot(n, up) * BALL_RADIUS);
		for (int r = 9; r <= 11; r++) {
			canvas->drawCircle(px, py, r, cyan);
		}
	}

	//------------------------------------------------------------------------
	// The words: how much is covered, the fit, and what to do
	//------------------------------------------------------------------------
	char text[32];
	snprintf(text, sizeof(text), "%d%%", percent);
	textMidAt(&FreeSansBold18pt7b, CENTRE_X, 52, text, done ? green : white);

	const char *small = "", *big = text;
	uint16_t bigColour = white;
	if (!arriving) {
		small = "CHECK THE IMU AND ITS CABLE";
		big = "NO COMPASS DATA";
		bigColour = rgb565(WARNING_COLOUR);
	} else if (restartTime != 0 && millis() - restartTime < RESTART_MESSAGE_MS) {
		big = "STARTED AGAIN";
		bigColour = cyan;
	} else if (disturbedTime != 0 && millis() - disturbedTime < DISTURBED_MESSAGE_MS) {
		small = done ? "DONE. THIS SPOT IS NOT GOOD" : "NOT COUNTED HERE";
		big = "METAL NEARBY";
		bigColour = rgb565(CAUTION_COLOUR);
	} else if (done) {
		big = "DONE";
		bigColour = green;
	} else if (enough && poor) {
		small = "METAL NEARBY? MOVE AND";
		big = "START AGAIN";
		bigColour = rgb565(CAUTION_COLOUR);
	} else if (targetPatch >= 0) {
		small = "POINT DOWN, THEN TURN";
		sideText(magBall->patch[targetPatch], text, sizeof(text));
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 408, small, grey);
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 429, big, bigColour);

	char fitText[24] = "FIT --";
	uint16_t fitColour = grey;
	if (magBall->fit == FIT_ELLIPSOID) {
		snprintf(fitText, sizeof(fitText), "FIT %.1f%% %s", magBall->fitError,
			poor ? "POOR" : good ? "GOOD" : "FAIR");
		fitColour = rgb565(poor ? CAUTION_COLOUR : good ? STANDARD_RATE_COLOUR : LINE_COLOUR);
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 454, fitText, fitColour);
}

#ifdef DEBUG
// For the 5 second debug print
void compassStatusPrint() {
	if (magBall != NULL && displayMode == MODE_COMPASS) {
		Serial.printf("Compass %d%% covered, %d readings kept, %.0f%% left out, fit %.1f%%, centre %.1f %.1f %.1f uT, field %.1f uT, %s\n",
			magBall->percent(), magBall->points, magBall->leftOutPercent(), magBall->fitError, magBall->centre.x, magBall->centre.y, magBall->centre.z,
			magBall->radius, compassReadingsArriving() ? "readings arriving" : "NO READINGS");
	}
}
#endif
