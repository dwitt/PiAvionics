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
 * A turn chooses a line, and a push changes it to its next choice, at once and
 * kept in the flash.
 *****************************************************************************/

#define SCREEN_PAGE_HALF_WIDTH	165
#define SCREEN_PAGE_SPACING		46

enum ScreenRow { SCREEN_TAGS, SCREEN_RATE_MARKS, SCREEN_SLIP, SCREEN_TURNED_OVER, SCREEN_BACK, SCREEN_ROWS };
static int screenRow = 0;

// At start up (after preferences.begin)
void loadScreenSettings() {
	vspeedTagsShown = preferences.getBool("vspeedTags", true);
	rateMarksShown = preferences.getBool("rateMarks", true);
	slipCue = preferences.getUChar("slipCue", SLIP_BOTH);
	if (slipCue > SLIP_TRAPEZOID) slipCue = SLIP_BOTH;
	turnDisplayOver(preferences.getBool("turnedOver", true));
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
	} else {
		showScreen(MODE_SETTINGS);
		return;
	}
#ifdef DEBUG
	Serial.printf("%.1f s: screen settings: tags %d, rate marks %d, slip %d, turned over %d\n", millis() / 1000.0,
		vspeedTagsShown, rateMarksShown, slipCue, displayTurnedOver);
#endif
}

void drawScreenPage() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	drawPageBackground("SCREEN");
	const char *const names[] = { "V-SPEED TAGS", "STANDARD RATE", "SLIP", "VERTICAL FLIP" };
	const char *const slips[] = { "BOTH", "BALL", "TRAPEZOID" };
	const char *const values[] = { vspeedTagsShown ? "ON" : "OFF", rateMarksShown ? "ON" : "OFF", slips[slipCue], displayTurnedOver ? "ON" : "OFF" };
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
		"ON FOR THE BEZEL, KNOB AT THE LOWER RIGHT", "" };
	textMidAt(&FreeSans7pt7b, CENTRE_X, 390, hints[screenRow], grey);
}
