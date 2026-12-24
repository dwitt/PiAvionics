/*****************************************************************************
 * CompassCal.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The compass calibration page: shows which ways the IMU has been turned
 * while its magnetometer is recorded, so nothing is missed. The page is opened
 * from the settings screen (Settings.ino), on the ground only. The IMU sends the
 * readings (0x87, 20 a second) while this display keeps asking for them
 * (askForExtraData()). They have no calibration at all, so a new one is never
 * made on top of an old one, whichever the IMU uses meanwhile.
 * The sums are in MagBall.h.
 *
 * The ball is every direction the Earth's field can come from, as seen by the
 * IMU, in 122 patches (hexagons, and the 12 pentagons a ball needs): dark until the IMU has been turned that way, then
 * green. The white dots are the readings themselves, kept a little apart
 * and up to 20 a patch: they lie on the surface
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
 * DONE_PERCENT of the patches and a fit that is not poor. The recording
 * (CAN_LOGGER) has every reading, whatever page is shown.
 *
 * The turn test (TurnTest.h), after DONE. The screen asks
 * for the IMU to be set down and left still while it counts down, then for a
 * turn of about 90 degrees, four times, back to where it started. It then shows
 * the compass's error as it is NOW and with the ball's correction (NEW).
 *
 * A push opens a menu (a turn chooses, a push does it): the turn test; after
 * it, SAVE, which sends the calibration to the IMU (CompassLink.h), to be stored
 * in the slot not in use and used from then on; which of its two slots the IMU is
 * to use, or none; START AGAIN; and EXIT, back to the settings. CAL at the top of
 * the ball says which it uses now.
 *
 * The knob on the ball: a turn turns it to see the other side (it comes back
 * after a few seconds). A press of 1 to 3 s does nothing, so a hold let go too
 * soon never loses anything. Readings count only while this page is shown.
 *****************************************************************************/

#define BALL_RADIUS				138
#define BALL_CENTRE_Y			236
#define COMPASS_TIMEOUT_MS		1000	// no reading for this long: say so
#define COMPASS_FIT_MS			1000	// the fits are worked out this often
#define DONE_PERCENT			(MAG_ENOUGH * 100 / MAG_PATCHES)
#define DISTURBED_MESSAGE_MS	1000	// METAL NEARBY stays this long after the last such reading
#define FIT_GOOD_PERCENT		3.0f
#define FIT_POOR_PERCENT		5.0f
#define LEFT_OUT_FAIR_PERCENT	2.5f	// this many readings left out is only a fair fit, however well the rest fit
#define LEFT_OUT_POOR_PERCENT	8.0f	// and this many a poor one: the place is bad
#define VIEW_TURN_PER_CLICK		15.0f	// degrees
#define VIEW_TURN_TIMEOUT_MS	5000
#define RESTART_MESSAGE_MS		2000
#define TARGET_MS				4000	// the patch pointed to is chosen again this often

#define PATCH_EMPTY_COLOUR		0x34383F
#define PATCH_DONE_COLOUR		0x08A040
#define TURN_RULE_COLOUR		0x46464A

static MagBall *magBall = NULL;				// in PSRAM (about 41 KB)
static uint32_t timeMagReading = 0;			// when the last reading arrived
static uint32_t magFitTime = 0;
static MagVector viewRight = { 0, 1, 0 }, viewUp = { 1, 0, 0 }, viewOut = { 0, 0, -1 };	// the screen's directions, on the ball
static float viewTurn = 0;					// degrees, from the knob
static uint32_t viewTurnTime = 0;
static uint32_t disturbedTime = 0;			// when a reading was last left out
static TurnTest turnTest;
static CompassLink compassLink;				// to the IMU
static uint32_t timeGyroReading = 0;
static uint32_t restartTime = 0;			// when it was started again
static int targetPatch = -1;
static uint32_t targetTime = 0;

// The menu. Its rows are worked out when it opens and when something changes.
#define MENU_TIMEOUT_MS			30000	// untouched for this long: closed
enum CompassMenuRow { ROW_SAVE, ROW_TURN_TEST, ROW_SLOT_1, ROW_SLOT_2, ROW_USE_NONE, ROW_START_AGAIN, ROW_BACK, ROW_EXIT };
#define MENU_ROWS_MAX			8
#define MENU_ROW_SPACING		38
#define MENU_HALF_WIDTH			156
static bool menuOpen = false;
static CompassMenuRow menuRow[MENU_ROWS_MAX];
static int menuRows = 0, menuSelected = 0;
static uint32_t menuTime = 0;
static CalChoice savedSlot = CAL_OFF;		// where this ball's calibration was saved, if it was

// Asking the IMU for the extra data (Sensors/Libraries/CompassStore/ExtraData.h)
#define EXTRA_COMPASS			0x01	// 0x86, 0x87 and 0x88
#define EXTRA_MOTION			0x02	// 0x84 and 0x85
#define EXTRA_ASK_MS			1000	// the IMU stops 3 s after it was last asked

// Another round display has its compass page open. The IMU can only listen to
// one, so this page waits until the other's is closed.
#define OTHER_DISPLAY_MS		3000
static uint32_t compassOtherAt = 0;			// when the other one was last heard asking
static bool compassWaiting = false;

// A 0x24 frame from another display (byte 4 of command 4: its page is open)
void compassOtherDisplay(const uint8_t *b) {
	if (b[0] == 4 && b[4] == 1) {
		compassOtherAt = stampFor(true);
	}
}

// Whether to wait: decided when the page opens, so the one that was first carries on
void compassCheckOther() {
	static bool wasOpen = false;
	const bool open = displayMode == MODE_COMPASS;
	if (!open || !fresh(compassOtherAt, OTHER_DISPLAY_MS)) {
		compassWaiting = false;
	} else if (!wasOpen) {
		compassWaiting = true;
	}
	wasOpen = open;
}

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

// True while the IMU sends everything a recording of the raw data needs
bool rawDataArriving() {
	return compassReadingsArriving() && fresh(timeGyroReading, COMPASS_TIMEOUT_MS);
}

/*****************************************************************************
 * Keep asking the IMU for the extra data, for as long as it is wanted: the
 * compass readings while this page is shown, the gyro and accelerometer too in
 * the turn test, and both while the raw data is recorded (Settings.ino).
 * Called once a frame.
 *****************************************************************************/
void askForExtraData() {
	static uint8_t asked = 0;
	static uint32_t askedTime = 0;
	compassCheckOther();
	uint8_t groups = 0;
	const bool page = displayMode == MODE_COMPASS && !compassWaiting;
	if (page) {
		groups |= EXTRA_COMPASS;
		if (turnTest.state != TURN_OFF) groups |= EXTRA_MOTION;
	}
	if (recordMode == RECORD_RAW) {
		groups |= EXTRA_COMPASS | EXTRA_MOTION;
	}
	bool more = (groups & ~asked) != 0;
	if (groups != 0 && (more || millis() - askedTime >= EXTRA_ASK_MS)) {
		const uint8_t frame[8] = { 4, groups, LINK_KEY & 0xFF, LINK_KEY >> 8, page, 0, 0, 0 };	// COMPASS_KEEP_SENDING
		canSend(ID_COMPASS_COMMAND, frame);
		askedTime = millis();
	}
	asked = groups;
}

// A 0x86 frame: the reading as the IMU uses it now, X, Y, Z in 0.01 uT
void compassNowReading(const uint8_t *b) {
	if (turnTest.state != TURN_OFF && int16At(b, 0) != NO_VALUE) {
		turnTest.magNow({ int16At(b, 0) * 0.01f, int16At(b, 2) * 0.01f, int16At(b, 4) * 0.01f });
	}
}

// A 0x87 frame (from handleCanFrame()): the same with no calibration
void compassReading(const uint8_t *b) {
	int16_t x = int16At(b, 0), y = int16At(b, 2), z = int16At(b, 4);
	if (x == NO_VALUE || y == NO_VALUE || z == NO_VALUE) {
		return;
	}
	timeMagReading = stampFor(true);
	if (turnTest.state != TURN_OFF) {
		turnTest.magClean({ x * 0.01f, y * 0.01f, z * 0.01f });
	} else if (displayMode == MODE_COMPASS && !compassWaiting && magBall != NULL) {
		magBall->add({ x * 0.01f, y * 0.01f, z * 0.01f });
		if (magBall->disturbed) {
			disturbedTime = millis();
		}
	}
}

// A 0x88 frame: which calibration the IMU uses, or its answer to a command
void compassAnswer(const uint8_t *b) {
	compassLink.heard(b, millis());
}

// A 0x84 frame: the gyro, X, Y, Z in 0.01 deg/s, and when it was read
void compassGyro(const uint8_t *b) {
	timeGyroReading = stampFor(true);
	if (turnTest.state == TURN_OFF) {
		return;
	}
	TurnState before = turnTest.state;
	turnTest.gyro({ int16At(b, 0) * 0.01f, int16At(b, 2) * 0.01f, int16At(b, 4) * 0.01f }, (uint16_t)int16At(b, 6));
#ifdef DEBUG
	if (turnTest.state == TURN_RESULT && before != TURN_RESULT) {
		turnTestPrint();
	}
#endif
}

// A 0x85 frame: the accelerometer, X, Y, Z in 0.002 m/s^2
void compassAccel(const uint8_t *b) {
	if (turnTest.state != TURN_OFF) {
		turnTest.accel({ int16At(b, 0) * 0.002f, int16At(b, 2) * 0.002f, int16At(b, 4) * 0.002f });
	}
}

// Covered well enough for a calibration
bool ballPoor() {
	return magBall->fit == FIT_ELLIPSOID && (magBall->fitError > FIT_POOR_PERCENT || magBall->leftOutPercent() > LEFT_OUT_POOR_PERCENT);
}
bool ballDone() {
	return magBall->percent() >= DONE_PERCENT && magBall->fit == FIT_ELLIPSOID && !ballPoor();
}

// The turn test does not carry on while another page is shown
void leaveCompassPage() {
	turnTest.stop();
	menuOpen = false;
	compassLink.state = LINK_IDLE;
}

/*****************************************************************************
 * The knob on this page (from readKnob(), UserInput.ino)
 *****************************************************************************/
void compassKnob(int event, int clicks) {
	if (compassWaiting) {
		if (event == BUTTON_PUSH) showScreen(MODE_SETTINGS);
		return;
	}
	if (menuOpen) {
		menuKnob(event, clicks);
		return;
	}
	if (clicks != 0) {
		viewTurn = fmodf(viewTurn + clicks * VIEW_TURN_PER_CLICK, 360.0f);
		viewTurnTime = millis();
	}
	if (magBall == NULL) {
		return;
	}
	if (event == BUTTON_PUSH) {
		openMenu();
	}
}

// Start the ball again from nothing
void startBallAgain() {
	turnTest.stop();
	magBall->clear();
	targetPatch = -1;
	disturbedTime = 0;
	viewTurn = 0;
	savedSlot = CAL_OFF;
	restartTime = millis();
#ifdef DEBUG
	Serial.printf("%.1f s: compass page started again\n", millis() / 1000.0);
#endif
}

/*****************************************************************************
 * The menu
 *****************************************************************************/
bool newIsSure() {
	return turnTest.steady() && turnTest.goodSpot();
}
bool newIsBetter() {
	return turnTest.spreadNew < turnTest.spreadNow - 1;
}

// The turn test under way, with no result yet
bool turnTestRunning() {
	return turnTest.state != TURN_OFF && turnTest.state != TURN_RESULT;
}

void fillMenu() {
	bool known = compassLink.known(millis());
	menuRows = 0;
	if (turnTest.state == TURN_RESULT && known && savedSlot == CAL_OFF) menuRow[menuRows++] = ROW_SAVE;
	if (ballDone()) menuRow[menuRows++] = ROW_TURN_TEST;
	if (known && compassLink.slot[0].valid) menuRow[menuRows++] = ROW_SLOT_1;
	if (known && compassLink.slot[1].valid) menuRow[menuRows++] = ROW_SLOT_2;
	if (known) menuRow[menuRows++] = ROW_USE_NONE;
	if (magBall->points > 0) menuRow[menuRows++] = ROW_START_AGAIN;
	menuRow[menuRows++] = ROW_BACK;
	menuRow[menuRows++] = ROW_EXIT;
}

// The rows come and go with what the IMU says: keep the same one selected
void refreshMenu() {
	CompassMenuRow was = menuRow[menuSelected];
	fillMenu();
	menuSelected = menuRows - 2;						// BACK, if that row has gone
	for (int i = 0; i < menuRows; i++) {
		if (menuRow[i] == was) menuSelected = i;
	}
}

void openMenu() {
	menuOpen = true;
	menuTime = millis();
	if (compassLink.state != LINK_BUSY) {
		compassLink.state = LINK_IDLE;					// no message from the last time
	}
	fillMenu();
	// BACK first, unless there is something to go on with
	menuSelected = menuRows - 2;
	if (!turnTestRunning() && (menuRow[0] == ROW_SAVE || menuRow[0] == ROW_TURN_TEST)) {
		menuSelected = 0;
	}
}

void menuKnob(int event, int clicks) {
	if (clicks != 0 || event != BUTTON_NONE) {
		menuTime = millis();
	}
	if (compassLink.state == LINK_BUSY) {
		return;											// wait for the IMU
	}
	refreshMenu();
	menuSelected = ((menuSelected + clicks) % menuRows + menuRows) % menuRows;		// round, as the EFIS's items
	if (event != BUTTON_PUSH) {
		return;
	}
	switch (menuRow[menuSelected]) {
		case ROW_SAVE:        compassLink.save(*magBall, utcDate()); break;
		case ROW_SLOT_1:      compassLink.choose(CAL_SLOT_1); break;
		case ROW_SLOT_2:      compassLink.choose(CAL_SLOT_2); break;
		case ROW_USE_NONE:    compassLink.choose(CAL_OFF); break;
		case ROW_TURN_TEST:   menuOpen = false; turnTest.begin(*magBall); break;
		case ROW_START_AGAIN: menuOpen = false; startBallAgain(); break;
		case ROW_BACK:        menuOpen = false; if (!turnTestRunning()) turnTest.stop(); break;
		case ROW_EXIT:        showScreen(MODE_SETTINGS); break;
	}
}

// The date and hour to store with a calibration, all 0 without a GPS
const uint8_t *utcDate() {
	static const uint8_t unknown[4] = { 0, 0, 0, 0 };
	return valid.utc ? utcDateBytes : unknown;
}

// Send what is waiting for the IMU, one frame at a time. Called once a frame.
void serviceCompassLink() {
	uint8_t frame[8];
	if (compassLink.next(frame, millis())) {
		canSend(ID_COMPASS_COMMAND, frame);
	}
	static LinkState shown = LINK_IDLE;
	if (compassLink.state != shown) {
		shown = compassLink.state;
		// saved: the turn test is next, to see that it worked
		if (shown == LINK_DONE && compassLink.saving) {
			savedSlot = compassLink.wanted;
			turnTest.stop();
			fillMenu();
			menuSelected = 0;
		}
#ifdef DEBUG
		const char *const names[] = { "idle", "sending", "done", "FAILED" };
		Serial.printf("%.1f s: compass calibration to the IMU: %s (%s %d, problem %d)\n", millis() / 1000.0, names[shown],
			compassLink.saving ? "save" : "use", compassLink.wanted, compassLink.problem);
#endif
	}
}

// What is in a slot, for example "23 DEC 2026, FIT 1.2%"
void slotText(const CalSlot &s, char *text, size_t size) {
	static const char *const months[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
	if (s.fit == FIT_MOTIONCAL) {
		snprintf(text, size, "MADE WITH MOTIONCAL");
		return;
	}
	char date[20] = "NO DATE", fit[12] = "";
	if (s.date[1] >= 1 && s.date[1] <= 12) {
		snprintf(date, sizeof(date), "%d %s %d", s.date[2], months[s.date[1] - 1], 2000 + s.date[0]);
	}
	if (s.fit != FIT_UNKNOWN) {
		snprintf(fit, sizeof(fit), ", FIT %.1f%%", s.fit / 10.0);
	}
	snprintf(text, size, "%s%s", date, fit);
}

void drawCompassMenu() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR);
	uint16_t green = rgb565(STANDARD_RATE_COLOUR), amber = rgb565(CAUTION_COLOUR);
	refreshMenu();
	bool known = compassLink.known(millis());
	textMidAt(&FreeSans12pt7b, CENTRE_X, 58, "COMPASS CALIBRATION", white);
	const int top = 226 - (menuRows - 1) * MENU_ROW_SPACING / 2;
	for (int i = 0; i < menuRows; i++) {
		const char *text = "";
		char line[24], about[40] = "";						// the row, and what is in the slot, in small letters under it
		int use = -1;									// the calibration this row is about
		switch (menuRow[i]) {
			case ROW_SAVE: {
				CalChoice to = compassLink.saveSlot();
				const CalSlot &old = compassLink.slot[to - 1];
				snprintf(line, sizeof(line), newIsSure() && newIsBetter() ? "SAVE IN SLOT %d" : "SAVE ANYWAY, SLOT %d", to);
				text = line;
				if (old.valid) {
					strcpy(about, "REPLACES: ");
					slotText(old, about + strlen(about), sizeof(about) - strlen(about));
				} else {
					strcpy(about, "IT IS EMPTY");
				}
				break;
			}
			case ROW_SLOT_1:
			case ROW_SLOT_2:
				use = menuRow[i] == ROW_SLOT_1 ? CAL_SLOT_1 : CAL_SLOT_2;
				snprintf(line, sizeof(line), "USE SLOT %d", use);
				text = line;
				slotText(compassLink.slot[use - 1], about, sizeof(about));
				break;
			case ROW_TURN_TEST:   text = turnTest.state == TURN_OFF ? "TURN TEST" : "TURN TEST AGAIN"; break;
			case ROW_USE_NONE:    text = "USE NONE"; use = CAL_OFF; break;
			case ROW_START_AGAIN: text = "START AGAIN"; break;
			case ROW_BACK:        text = turnTestRunning() ? "BACK TO THE TURN TEST" : "BACK TO THE BALL"; break;
			case ROW_EXIT:        text = "EXIT"; break;
		}
		int y = top + i * MENU_ROW_SPACING;
		textMidAt(&FreeSans12pt7b, CENTRE_X, about[0] ? y - 7 : y, text, white);
		if (about[0]) {
			textMidAt(&FreeSans7pt7b, CENTRE_X, y + 11, about, grey);
		}
		drawChoiceBox(CENTRE_X - MENU_HALF_WIDTH, y - 19, 2 * MENU_HALF_WIDTH, 38, i == menuSelected, false);
		if (use == compassLink.inUse && known) {
			canvas->fillCircle(CENTRE_X - MENU_HALF_WIDTH + 20, y, 6, green);
		}
	}

	const char *small = "THE GREEN DOT IS THE ONE IN USE", *big = "";
	uint16_t bigColour = green;
	if (compassLink.state == LINK_BUSY) {
		small = "";
		big = compassLink.saving ? "SAVING..." : "ASKING THE IMU...";
		bigColour = white;
	} else if (compassLink.state == LINK_DONE) {
		small = compassLink.saving ? "TURN TEST AGAIN TO CHECK IT" : small;
		big = compassLink.saving ? "SAVED AND IN USE" : "CHANGED";
	} else if (compassLink.state == LINK_FAILED) {
		small = compassLink.problem == 0 ? "NO ANSWER FROM THE IMU" : compassLink.problem == 2 ? "THE IMU DID NOT ACCEPT IT"
			: compassLink.problem == 3 ? "THE IMU COULD NOT STORE IT" : compassLink.problem == 4 ? "THE IMU DOES NOT HAVE IT"
			: compassLink.problem == 5 ? "NOT WHILE MOVING" : compassLink.problem == 6 ? "THAT SLOT IS IN USE" : "THE IMU DID NOT GET IT ALL";
		big = "NOT DONE";
		bigColour = amber;
	} else if (!known) {
		small = "NO WORD FROM THE IMU";
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 396, small, grey);
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 420, big, bigColour);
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
	for (int c = 0; c < magBall->corners[p]; c++) {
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
	serviceCompassLink();
	if (menuOpen && millis() - menuTime > MENU_TIMEOUT_MS) {
		menuOpen = false;
	}
	if (menuOpen) {
		drawCompassMenu();
		return;
	}
	if (turnTest.state != TURN_OFF) {
		drawTurnTest();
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
	bool poor = ballPoor();
	bool good = !poor && magBall->fitError <= FIT_GOOD_PERCENT && magBall->leftOutPercent() <= LEFT_OUT_FAIR_PERCENT;
	bool done = ballDone();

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
		for (int i = 1; i < magBall->corners[p] - 1; i++) {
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
			for (int i = 0; i < magBall->corners[targetPatch]; i++) {
				int j = (i + 1) % magBall->corners[targetPatch];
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

	// Which calibration the IMU uses (the ball's readings have none)
	const char *const inUse[] = { "CAL: NONE", "CAL: SLOT 1", "CAL: SLOT 2" };
	textMidAt(&FreeSans7pt7b, CENTRE_X, 31, compassLink.known(millis()) ? inUse[min((int)compassLink.inUse, 2)] : "CAL: --", grey);

	const char *small = "", *big = text;
	uint16_t bigColour = white;
	if (compassWaiting) {
		small = "OPEN ON ANOTHER DISPLAY. PUSH TO EXIT";
		big = "COMPASS IN USE";
		bigColour = rgb565(CAUTION_COLOUR);
	} else if (!arriving) {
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
		small = "PUSH THE KNOB FOR THE TURN TEST";
		big = "DONE";
		bigColour = green;
	} else if (enough && poor) {
		small = "METAL NEARBY? MOVE, PUSH AND";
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

/*****************************************************************************
 * The turn test's screens (the whole frame, already black)
 *****************************************************************************/
// A number with a degree sign, its middle at x
void degreesMidAt(const GFXfont *font, int x, int y, const char *text, uint16_t colour) {
	textMidAt(font, x, y, text, colour);
	int16_t bx, by;
	uint16_t bw, bh;
	canvas->getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
	canvas->drawCircle(x + bw / 2 + 6, y - bh / 2 + 3, 3, colour);
	canvas->drawCircle(x + bw / 2 + 6, y - bh / 2 + 3, 2, colour);
}

void drawTurnTest() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), green = rgb565(PATCH_DONE_COLOUR);
	uint16_t cyan = rgb565(SETTING_COLOUR), yellow = rgb565(POINTER_COLOUR), amber = rgb565(CAUTION_COLOUR);
	char text[40];
	if (turnTest.state == TURN_RESULT) {
		drawTurnResult();
		return;
	}
	bool arriving = compassReadingsArriving() && (fresh(timeGyroReading, COMPASS_TIMEOUT_MS) || turnTest.stops == 0);
	bool measuring = turnTest.state == TURN_MEASURING;
	bool turning = turnTest.state == TURN_TURNING;

	snprintf(text, sizeof(text), "TURN TEST  %d OF %d", min(turnTest.stops + 1, TURN_STOPS), TURN_STOPS);
	textMidAt(&FreeSans12pt7b, CENTRE_X, 52, text, white);

	//------------------------------------------------------------------------
	// A ring seen from above, the start at the top: a green dot at each stop
	// measured, a cyan ring where to stop next, and the nose now in yellow
	//------------------------------------------------------------------------
	const int ring = 128;
	for (int i = 0; i < 3; i++) {
		canvas->drawCircle(CENTRE_X, BALL_CENTRE_Y, ring - i, rgb565(PATCH_EMPTY_COLOUR));
	}
	auto place = [&](float degrees, float r, int &x, int &y) {
		x = CENTRE_X + lroundf(r * sinf(degrees * DEG_TO_RAD));
		y = BALL_CENTRE_Y - lroundf(r * cosf(degrees * DEG_TO_RAD));
	};
	int x, y;
	float way = turnTest.total < 0 || (turnTest.stops == 1 && turnTest.turn < -20) ? -1 : 1;	// right, unless it is being turned left
	for (int i = 0; i < turnTest.stops; i++) {
		place(turnTest.stopAngle[i], ring - 1, x, y);
		canvas->fillCircle(x, y, 9, green);
	}
	if (turnTest.stops > 0) {
		place(turnTest.stops == TURN_STOPS - 1 ? 360 : turnTest.total + 90 * way, ring - 1, x, y);
		for (int r = 13; r <= 15; r++) {
			canvas->drawCircle(x, y, r, cyan);
		}
	}
	float nose = turnTest.total + (turnTest.stops > 0 ? turnTest.turn : 0);
	int tx, ty, lx, ly, rx, ry;
	place(nose, 106, tx, ty);
	place(nose - 11, 80, lx, ly);
	place(nose + 11, 80, rx, ry);
	canvas->fillTriangle(tx, ty, lx, ly, rx, ry, yellow);

	//------------------------------------------------------------------------
	// The middle: the countdown, or how far it has turned. Then what to do.
	//------------------------------------------------------------------------
	const char *small = "", *big;
	uint16_t bigColour = white;
	if (measuring) {
		snprintf(text, sizeof(text), "%d", (int)ceilf(turnTest.secondsLeft()));
		textMidAt(&FreeSansBold18pt7b, CENTRE_X, BALL_CENTRE_Y, text, green);
		small = "MEASURING";
		big = "KEEP IT STILL";
		bigColour = green;
	} else if (turning) {
		snprintf(text, sizeof(text), "%d", (int)lroundf(fabsf(turnTest.turn)));
		degreesMidAt(&FreeSansBold18pt7b, CENTRE_X, BALL_CENTRE_Y, text, yellow);
		float turned = fabsf(turnTest.turn);
		if (turned < TURN_MIN) {
			small = "ABOUT 90 DEGREES, TO THE CYAN RING";
			big = way > 0 ? "TURN IT RIGHT" : "TURN IT LEFT";
		} else if (turned > TURN_MAX) {
			big = "TOO FAR, TURN BACK";
			bigColour = amber;
		} else {
			small = turnTest.stops == TURN_STOPS - 1 ? "BACK TO THE START, THEN" : "AT THE CYAN RING";
			big = "SET IT DOWN";
		}
	} else {
		small = turnTest.problem == PROBLEM_TOO_FAST ? "TURNED TOO FAST. FROM THE START:"
			: turnTest.problem == PROBLEM_LOST ? "READINGS LOST. FROM THE START:"
			: turnTest.problem == PROBLEM_TILTED ? "TOO TILTED. FROM THE START:" : "FLAT, AWAY FROM METAL";
		big = "SET IT DOWN";
	}
	if (!arriving) {
		small = "CHECK THE IMU AND ITS CABLE";
		big = "NO COMPASS DATA";
		bigColour = rgb565(WARNING_COLOUR);
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 408, small, turnTest.problem != PROBLEM_NONE && turnTest.stops == 0 && !measuring ? amber : grey);
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 429, big, bigColour);
}

void drawTurnResult() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), rule = rgb565(TURN_RULE_COLOUR);
	uint16_t bright = rgb565(STANDARD_RATE_COLOUR), amber = rgb565(CAUTION_COLOUR);
	const int left = 150, middle = 240, right = 330;
	char text[48];
	bool sure = newIsSure(), better = newIsBetter();
	bool same = !better && fabsf(turnTest.spreadNew - turnTest.spreadNow) <= 1 && savedSlot != CAL_OFF && compassLink.inUse == savedSlot;	// (just saved)

	textMidAt(&FreeSans12pt7b, CENTRE_X, 52, "COMPASS ERROR", white);
	textMidAt(&FreeSans12pt7b, CENTRE_X - 70, 88, "NOW", grey);
	textMidAt(&FreeSans12pt7b, CENTRE_X + 70, 88, "NEW", grey);
	snprintf(text, sizeof(text), "%.1f", turnTest.spreadNow);
	degreesMidAt(&FreeSansBold18pt7b, CENTRE_X - 70, 124, text, white);
	snprintf(text, sizeof(text), "%.1f", turnTest.spreadNew);
	degreesMidAt(&FreeSansBold18pt7b, CENTRE_X + 70, 124, text, better || same ? bright : amber);

	// Each stop: where it was by the gyro, and the compass's error there
	canvas->drawFastHLine(90, 156, 300, rule);
	textMidAt(&FreeSans7pt7b, left, 172, "TURNED", grey);
	textMidAt(&FreeSans7pt7b, middle, 172, "NOW", grey);
	textMidAt(&FreeSans7pt7b, right, 172, "NEW", grey);
	for (int i = 0; i < TURN_STOPS; i++) {
		int y = 200 + i * 32;
		snprintf(text, sizeof(text), "%d", abs((int)lroundf(turnTest.stopAngle[i])));
		textMidAt(&FreeSans12pt7b, left, y, text, white);
		snprintf(text, sizeof(text), "%+.1f", turnTest.errorNow[i]);
		textMidAt(&FreeSans12pt7b, middle, y, text, white);
		snprintf(text, sizeof(text), "%+.1f", turnTest.errorNew[i]);
		textMidAt(&FreeSans12pt7b, right, y, text, white);
	}
	canvas->drawFastHLine(90, 350, 300, rule);

	const char *verdict = !turnTest.steady() ? "NOT SURE: TURN IT SLOWER" : !turnTest.goodSpot() ? "NOT SURE: UNEVEN SPOT" : better ? "NEW IS BETTER" : same ? "THE NEW ONE IS IN USE" : "NO BETTER";
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 376, verdict, sure && (better || same) ? bright : amber);
	snprintf(text, sizeof(text), "REPEATS TO %.1f   FIELD VARIES %.0f%%", turnTest.repeats, turnTest.spotVaries);
	textMidAt(&FreeSans7pt7b, CENTRE_X, 402, text, grey);
	textMidAt(&FreeSans7pt7b, CENTRE_X, 430, "PUSH: SAVE, OR MORE", grey);
}

#ifdef DEBUG
// The turn test's result, over USB
void turnTestPrint() {
	Serial.printf("%.1f s: turn test: compass error now +/-%.1f, new +/-%.1f degrees, repeats to %.1f, field varies %.1f%%\n",
		millis() / 1000.0, turnTest.spreadNow, turnTest.spreadNew, turnTest.repeats, turnTest.spotVaries);
	for (int i = 0; i < TURN_STOPS; i++) {
		Serial.printf("   turned %.1f: now %+.1f, new %+.1f\n", turnTest.stopAngle[i], turnTest.errorNow[i], turnTest.errorNew[i]);
	}
}

// For the 5 second debug print
void compassStatusPrint() {
	if (magBall != NULL && displayMode == MODE_COMPASS) {
		Serial.printf("Compass %d%% covered, %d readings kept, %.0f%% left out, fit %.1f%%, centre %.1f %.1f %.1f uT, field %.1f uT, %s\n",
			magBall->percent(), magBall->points, magBall->leftOutPercent(), magBall->fitError, magBall->centre.x, magBall->centre.y, magBall->centre.z,
			magBall->radius, compassReadingsArriving() ? "readings arriving" : "NO READINGS");
		if (turnTest.state == TURN_RESULT) {
			turnTestPrint();
		} else if (turnTest.state != TURN_OFF) {
			Serial.printf("Turn test: %d stops measured, turned %.1f since the last\n", turnTest.stops, turnTest.turn);
		}
	}
}
#endif
