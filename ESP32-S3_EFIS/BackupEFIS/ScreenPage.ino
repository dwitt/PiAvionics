/*****************************************************************************
 * ScreenPage.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * How this screen looks: a page opened from the settings (Settings.ino), so on
 * the ground only. As the Pi EFIS's rows in its Menu, Display. Each display
 * has its own; they are not shared.
 *    V-SPEED TAGS         on the speed tape, and their list when the airspeed
 *                         has failed
 *    STANDARD RATE MARKS  the green marks on the bank arc
 *    SLIP                 the ball, the trapezoid, or both
 *    VERTICAL FLIP        on: for the bezel, with the knob at the lower right
 *                         (turnDisplayOver(), BackupEFIS.ino)
 *    DISPLAY NUMBER       which of the round displays on the CAN bus this is, 1
 *                         to 4. Each needs its own: it decides which IDs the
 *                         display sends on (SettingsShare.h). A push goes to the
 *                         next number that no other display is using
 * A turn chooses a line, and a push changes it to its next choice, at once and
 * kept in the flash.
 *****************************************************************************/

#define SCREEN_PAGE_HALF_WIDTH	165
#define SCREEN_PAGE_SPACING		46
#define ROUND_HEARD_MS			5000	// each display sends a summary of its settings every second

enum ScreenRow { SCREEN_TAGS, SCREEN_RATE_MARKS, SCREEN_SLIP, SCREEN_TURNED_OVER, SCREEN_NUMBER, SCREEN_BACK, SCREEN_ROWS };
static int screenRow = 0;
static uint32_t roundHeardAt[ROUND_DISPLAYS] = {};	// when each round display was last heard (0: never)

// The number this display sends with, everywhere it shares something
void setDisplayNumber(int number) {
	displayNumber = number;
	const uint8_t device = DEVICE_ROUND + number - 1;
	settingsShare.setDevice(device);
	liveValues.setDevice(device);
	engineTimes.setDevice(device);
	alarmAck.setDevice(device);
	qnhIdSend = ID_QNH_FIRST + device;
	sameNumberAt = 0;
}

// A frame of the shared settings has arrived (called by handleCanFrame). The
// CAN controller does not hear its own, so one with this display's number is
// from another display with the same number.
void roundDisplayHeard(uint16_t id) {
	const int number = (id & DEVICE_MASK) - DEVICE_ROUND + 1;
	if (number < 1 || number > ROUND_DISPLAYS) return;
#ifndef SERIAL_CAN_BRIDGE							// (the bridge does send them back)
	if (number == displayNumber) sameNumberAt = stampFor(true);
#endif
	roundHeardAt[number - 1] = stampFor(true);
}

bool sameNumberHeard() {
	return fresh(sameNumberAt, ROUND_HEARD_MS);
}

// The next number that no other display is using, or this one
int nextFreeNumber() {
	for (int i = 1; i < ROUND_DISPLAYS; i++) {
		const int number = (displayNumber - 1 + i) % ROUND_DISPLAYS + 1;
		if (!fresh(roundHeardAt[number - 1], ROUND_HEARD_MS)) return number;
	}
	return displayNumber;
}

// At start up (after preferences.begin)
void loadScreenSettings() {
	vspeedTagsShown = preferences.getBool("vspeedTags", true);
	rateMarksShown = preferences.getBool("rateMarks", true);
	slipCue = preferences.getUChar("slipCue", SLIP_BOTH);
	if (slipCue > SLIP_TRAPEZOID) slipCue = SLIP_BOTH;
	turnDisplayOver(preferences.getBool("turnedOver", true));
	setDisplayNumber(constrain((int)preferences.getUChar("displayNumber", 1), 1, ROUND_DISPLAYS));
}

void enterScreenPage() {
	screenRow = 0;
}

/*****************************************************************************
 * The knob on this page (from readKnob(), UserInput.ino)
 *****************************************************************************/
void screenPageKnob(int event, int clicks) {
	if (clicks != 0) {
		screenRow = ((screenRow + clicks) % SCREEN_ROWS + SCREEN_ROWS) % SCREEN_ROWS;
	}
	if (event != BUTTON_PUSH) {
		return;
	}
	if (screenRow == SCREEN_TAGS) {
		vspeedTagsShown = !vspeedTagsShown;
		preferences.putBool("vspeedTags", vspeedTagsShown);
	} else if (screenRow == SCREEN_RATE_MARKS) {
		rateMarksShown = !rateMarksShown;
		preferences.putBool("rateMarks", rateMarksShown);
	} else if (screenRow == SCREEN_SLIP) {
		slipCue = (slipCue + 1) % 3;
		preferences.putUChar("slipCue", slipCue);
	} else if (screenRow == SCREEN_TURNED_OVER) {
		if (turnDisplayOver(!displayTurnedOver)) {
			preferences.putBool("turnedOver", displayTurnedOver);
		}
	} else if (screenRow == SCREEN_NUMBER) {
		if (nextFreeNumber() != displayNumber) {
			setDisplayNumber(nextFreeNumber());
			preferences.putUChar("displayNumber", displayNumber);
		}
	} else {
		showScreen(MODE_SETTINGS);
		return;
	}
#ifdef DEBUG
	Serial.printf("%.1f s: screen settings: tags %d, rate marks %d, slip %d, turned over %d, display number %d\n", millis() / 1000.0,
		vspeedTagsShown, rateMarksShown, slipCue, displayTurnedOver, displayNumber);
#endif
}

void drawScreenPage() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	drawPageBackground("SCREEN");
	const char *const names[] = { "V-SPEED TAGS", "STANDARD RATE", "SLIP", "VERTICAL FLIP", "DISPLAY NUMBER" };
	const char number[2] = { (char)('0' + displayNumber), 0 };
	const char *const slips[] = { "BOTH", "BALL", "TRAPEZOID" };
	const char *const values[] = { vspeedTagsShown ? "ON" : "OFF", rateMarksShown ? "ON" : "OFF", slips[slipCue], displayTurnedOver ? "ON" : "OFF", number };
	const int left = CENTRE_X - SCREEN_PAGE_HALF_WIDTH, top = CENTRE_Y - (SCREEN_ROWS - 1) * SCREEN_PAGE_SPACING / 2;
	for (int i = 0; i < SCREEN_ROWS; i++) {
		int y = top + i * SCREEN_PAGE_SPACING;
		drawChoiceBox(left, y - 20, 2 * SCREEN_PAGE_HALF_WIDTH, 40, i == screenRow, false);
		if (i == SCREEN_BACK) {
			textMidAt(&FreeSans12pt7b, CENTRE_X, y, "BACK", white);
			continue;
		}
		textAt(&FreeSans12pt7b, left + 16, y + 8, names[i], white);
		textAt(&FreeSans12pt7b, CENTRE_X + SCREEN_PAGE_HALF_WIDTH - 16 - textAdvance(&FreeSans12pt7b, values[i]), y + 8, values[i], cyan);
	}
	const char *const hints[] = { "ON THE SPEED TAPE", "THE GREEN TURN MARKS ON THE BANK ARC", "WHICH SLIP MARKS TO SHOW",
		"ON FOR THE BEZEL, KNOB AT THE LOWER RIGHT",
		sameNumberHeard() ? "ANOTHER DISPLAY HAS THIS NUMBER" : nextFreeNumber() == displayNumber ? "ALL THE OTHER NUMBERS ARE IN USE" : "EACH ROUND DISPLAY NEEDS ITS OWN", "" };
	textMidAt(&FreeSans7pt7b, CENTRE_X, 390, hints[screenRow],
		screenRow == SCREEN_NUMBER && sameNumberHeard() ? rgb565(CAUTION_COLOUR) : grey);
}
