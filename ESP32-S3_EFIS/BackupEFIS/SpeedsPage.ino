/*****************************************************************************
 * SpeedsPage.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The airspeed limits and the V-speeds, a page each, opened from the settings
 * (Settings.ino), so on the ground only.
 *
 *    - A turn chooses a speed (a thin cyan outline), a push starts changing it
 *      (thick, with the dark teal fill), a turn changes it by 1 knot a click.
 *      It stops where the speeds would no longer be in order.
 *    - A push when it has changed asks SAVE or UNDO, on SAVE: a push saves it,
 *      a turn and a push puts the old one back. Not changed: nothing is asked
 *      and nothing is saved.
 *    - Left alone for SPEEDS_EDIT_MS while it is changed or asking: the old
 *      speed is put back.
 *    - Changed on two displays while they were apart: the page shows both sets,
 *      and a hold of 1 second chooses the one to keep, for both.
 * (David, 2026-12-24)
 *****************************************************************************/

#define SPEEDS_HALF_WIDTH	170
#define SPEEDS_ROW_SPACING	40

const char *const LIMITS_NAMES[LIMITS_COUNT] = { "Vso", "Vs1", "Vfe", "Vno", "Vne" };
const char *const LIMITS_ABOUT[LIMITS_COUNT] = { "STALL, LANDING", "STALL, CLEAN", "MAX FLAPS EXTENDED", "MAX STRUCTURAL CRUISE",
	"NEVER EXCEED" };
const char *const VSPEEDS_NAMES[VSPEED_COUNT] = { "Vr", "Vx", "Vy", "Vg" };
const char *const VSPEEDS_ABOUT[VSPEED_COUNT] = { "ROTATION", "BEST ANGLE OF CLIMB", "BEST RATE OF CLIMB", "BEST GLIDE" };

static int speedsStep = SPEEDS_CHOOSING;
static int speedsRow = 0;					// the speed chosen; after the last one, BACK
static int speedsValue = 0;					// the speed being changed
static bool speedsUndo = false;				// asking: on UNDO
static uint32_t speedsTime = 0;				// the last turn or push
static uint32_t speedsSavedAt = 0;			// 0: nothing saved on this visit
static int differRow = 0;					// the two sets: 0 this display's, 1 the other's, 2 BACK
static bool differHeld = false;				// held long enough to choose

uint8_t speedsPageGroup() {
	return displayMode == MODE_LIMITS ? GROUP_LIMITS : GROUP_VSPEEDS;
}
int speedsPageCount() {
	return displayMode == MODE_LIMITS ? LIMITS_COUNT : VSPEED_COUNT;
}

// Nothing is being changed any more
void speedsPageCancel() {
	speedsStep = SPEEDS_CHOOSING;
	differHeld = false;
}

void enterSpeedsPage() {
	speedsPageCancel();
	speedsRow = 0;
	differRow = 0;
	speedsSavedAt = 0;
}

// True if the page's speeds are in order with "value" in the chosen row
bool speedFits(int value) {
	uint8_t b[SHARE_MAX_LENGTH];
	speedsInUse(speedsPageGroup(), b);
	b[speedsRow] = value;
	return value >= 1 && value <= 255 && settingsShare.find(speedsPageGroup())->good(b);
}

int speedInRow() {
	uint8_t b[SHARE_MAX_LENGTH];
	speedsInUse(speedsPageGroup(), b);
	return b[speedsRow];
}

void saveSpeed() {
	uint8_t group = speedsPageGroup(), b[SHARE_MAX_LENGTH];
	speedsInUse(group, b);
	b[speedsRow] = speedsValue;
	if (settingsShare.edit(group, b)) {		// (saved in the flash by speedsService())
		useSpeeds(group, b);
		speedsSavedAt = stampFor(true);
	}
}

/*****************************************************************************
 * The knob on these pages (from readKnob(), UserInput.ino)
 *****************************************************************************/
void speedsKnob(int event, int clicks) {
	uint8_t group = speedsPageGroup();
	int rows = speedsPageCount() + 1;			// and BACK

	// Two sets to choose from
	if (speedsDiffer(group)) {
		speedsStep = SPEEDS_CHOOSING;
		if (clicks != 0) {
			differRow = ((differRow + clicks) % 3 + 3) % 3;
		}
		if (event == BUTTON_LONG_START) {
			differHeld = differRow != 2;
		} else if (event == BUTTON_LONG_RELEASE && differHeld) {
			differHeld = false;
			if (settingsShare.choose(group, differRow == 1, millis())) {
				useSpeeds(group, settingsShare.find(group)->data);
				speedsSavedAt = stampFor(true);
			}
		} else if (event == BUTTON_PUSH && differRow == 2) {
			showScreen(MODE_SETTINGS);
		}
		return;
	}
	differHeld = false;

	if (clicks != 0 || event != BUTTON_NONE) {
		speedsTime = millis();
	}
	if (speedsStep != SPEEDS_CHOOSING && millis() - speedsTime >= SPEEDS_EDIT_MS) {
		speedsStep = SPEEDS_CHOOSING;			// left alone: the old speed stays
	}
	if (clicks != 0) {
		speedsSavedAt = 0;
		if (speedsStep == SPEEDS_CHOOSING) {
			speedsRow = ((speedsRow + clicks) % rows + rows) % rows;
		} else if (speedsStep == SPEEDS_CHANGING) {
			int step = clicks > 0 ? 1 : -1;
			for (int i = 0; i < abs(clicks) && speedFits(speedsValue + step); i++) {
				speedsValue += step;
			}
		} else {
			speedsUndo = clicks % 2 != 0 ? !speedsUndo : speedsUndo;
		}
	}
	if (event != BUTTON_PUSH) {
		return;
	}
	if (speedsStep == SPEEDS_CHOOSING) {
		if (speedsRow == rows - 1) {
			showScreen(MODE_SETTINGS);
			return;
		}
		speedsValue = speedInRow();
		speedsStep = SPEEDS_CHANGING;
		speedsSavedAt = 0;
	} else if (speedsStep == SPEEDS_CHANGING) {
		speedsUndo = false;
		speedsStep = speedsValue != speedInRow() ? SPEEDS_ASKING : SPEEDS_CHOOSING;
	} else {
		if (!speedsUndo) {
			saveSpeed();
		}
		speedsStep = SPEEDS_CHOOSING;
	}
}

/*****************************************************************************
 * Drawing
 *****************************************************************************/
void drawSpeedsPage() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	bool limits = displayMode == MODE_LIMITS;
	uint8_t group = speedsPageGroup();
	if (speedsDiffer(group)) {
		drawSpeedsDiffer();
		return;
	}
	int count = speedsPageCount();
	uint8_t values[SHARE_MAX_LENGTH];
	speedsInUse(group, values);
	char text[40];

	drawPageBackground(limits ? "AIRSPEED LIMITS, KT" : "V-SPEEDS, KT");
	const int left = CENTRE_X - SPEEDS_HALF_WIDTH, top = 222 - count * SPEEDS_ROW_SPACING / 2;
	for (int i = 0; i < count; i++) {
		int y = top + i * SPEEDS_ROW_SPACING;
		bool selected = i == speedsRow && speedsStep != SPEEDS_ASKING;
		drawChoiceBox(left, y - 18, 2 * SPEEDS_HALF_WIDTH, 36, selected, selected && speedsStep == SPEEDS_CHANGING);
		textAt(&FreeSans12pt7b, left + 14, y + 8, limits ? LIMITS_NAMES[i] : VSPEEDS_NAMES[i], white);
		textAt(&FreeSans7pt7b, left + 72, y + 5, limits ? LIMITS_ABOUT[i] : VSPEEDS_ABOUT[i], grey);
		snprintf(text, sizeof(text), "%d", i == speedsRow && speedsStep != SPEEDS_CHOOSING ? speedsValue : values[i]);
		textAt(&FreeSans12pt7b, CENTRE_X + SPEEDS_HALF_WIDTH - 14 - textAdvance(&FreeSans12pt7b, text), y + 8, text, cyan);
	}

	int backY = top + count * SPEEDS_ROW_SPACING;
	if (speedsStep == SPEEDS_ASKING) {
		snprintf(text, sizeof(text), "%s  %d TO %d", limits ? LIMITS_NAMES[speedsRow] : VSPEEDS_NAMES[speedsRow], values[speedsRow], speedsValue);
		textMidAt(&FreeSans12pt7b, CENTRE_X, backY + 6, text, cyan);
		drawChoiceBox(CENTRE_X - 118, backY + 30, 108, 38, !speedsUndo, false);
		drawChoiceBox(CENTRE_X + 10, backY + 30, 108, 38, speedsUndo, false);
		textMidAt(&FreeSans12pt7b, CENTRE_X - 64, backY + 49, "SAVE", white);
		textMidAt(&FreeSans12pt7b, CENTRE_X + 64, backY + 49, "UNDO", white);
		return;
	}
	drawChoiceBox(left, backY - 18, 2 * SPEEDS_HALF_WIDTH, 36, speedsRow == count, false);
	textMidAt(&FreeSans12pt7b, CENTRE_X, backY, "BACK", white);

	if (speedsStep == SPEEDS_CHANGING) {
		int low = values[speedsRow], high = low;
		while (speedFits(low - 1)) low--;
		while (speedFits(high + 1)) high++;
		snprintf(text, sizeof(text), "WAS %d    CAN BE %d TO %d", values[speedsRow], low, high);
		textMidAt(&FreeSans7pt7b, CENTRE_X, 378, text, grey);
		textMidAt(&FreeSans7pt7b, CENTRE_X, 402, "PUSH WHEN DONE", grey);
	} else if (settingsShare.find(group)->save) {
		textMidAt(&FreeSansBold12pt7b, CENTRE_X, 390, "NOT SAVED", rgb565(CAUTION_COLOUR));			// (tried again every SAVE_AGAIN_MS)
	} else if (speedsSavedAt != 0 && millis() - speedsSavedAt < SPEEDS_SAVED_MS) {
		textMidAt(&FreeSansBold12pt7b, CENTRE_X, 390, "SAVED", rgb565(STANDARD_RATE_COLOUR));
	} else if (!settingsShare.find(group)->has) {
		textMidAt(&FreeSans7pt7b, CENTRE_X, 390, "BUILT-IN SPEEDS, NOT SET UP YET", rgb565(CAUTION_COLOUR));
	}
}

// Changed on two displays while they were apart: both sets, to choose from
void drawSpeedsDiffer() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), amber = rgb565(CAUTION_COLOUR);
	bool limits = displayMode == MODE_LIMITS;
	const ShareGroup *g = settingsShare.find(speedsPageGroup());
	char useTheirs[24];
	useTheirsText(useTheirs, sizeof(useTheirs), g->theirDevice);
	drawPageBackground("");
	textMidAt(&FreeSans12pt7b, CENTRE_X, 52, limits ? "AIRSPEED LIMITS" : "V-SPEEDS", white);
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 78, "DO NOT MATCH", amber);
	textMidAt(&FreeSans7pt7b, 250, 108, "THIS DISPLAY", grey);
	textMidAt(&FreeSans7pt7b, 350, 108, deviceName(g->theirDevice), grey);
	for (int i = 0; i < g->length; i++) {
		int y = 132 + i * 28;
		bool same = g->haveTheirData && g->data[i] == g->theirData[i];
		uint16_t colour = same ? white : amber;
		char text[8];
		textAt(&FreeSans12pt7b, 110, y + 8, limits ? LIMITS_NAMES[i] : VSPEEDS_NAMES[i], grey);
		snprintf(text, sizeof(text), "%d", g->data[i]);
		textMidAt(&FreeSans12pt7b, 250, y, text, colour);
		snprintf(text, sizeof(text), "%d", g->theirData[i]);
		textMidAt(&FreeSans12pt7b, 350, y, g->haveTheirData ? text : "---", colour);
	}
	const char *const choices[] = { "USE THIS DISPLAY'S", useTheirs, "BACK" };
	for (int i = 0; i < 3; i++) {
		int y = 294 + i * 37;
		drawChoiceBox(CENTRE_X - 135, y - 17, 270, 34, i == differRow, i == differRow && differHeld);
		textMidAt(&FreeSans12pt7b, CENTRE_X, y, choices[i], white);
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 406, differHeld ? "LET GO TO USE IT ON ALL" : differRow == 2 ? "PUSH" : "HOLD 1 S TO CHOOSE", grey);
}
