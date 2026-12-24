/*****************************************************************************
 * EngineSettings.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The engine settings: the menu ENGINE (from Settings.ino), and the pages
 * ENGINE SPEED and SENSORS AND GAUGE, on the ground only. The oil, cylinders,
 * electrical and times pages are still to be built (grey in the menu).
 *
 * The engine speed settings are group 1 of the settings the displays share
 * (Speeds.ino, SettingsShare.h; EFIS/speeds_can.py has the same layout), so
 * they can be changed here or on the Pi and each follows the other:
 *    bytes 0-1   RPM 1 pulses a revolution, in halves (1 to 400: 0.5 to 200)
 *    bytes 2-3   RPM 2 the same, 0 for not used
 *    byte 4      show RPM 1 (0), RPM 2 (1) or the higher of the two (2)
 *    bytes 5-9   low alarm, low caution, green from, high caution, high alarm,
 *                in 50 RPM (0 to 120: 0 to 6000), 255 for off
 *    bytes 10-11 the gauge's bottom and top, in 50 RPM
 * Until somebody has set them the built-in ones are used, and never sent.
 *
 * The knob is as on the speeds' pages (SpeedsPage.ino): choose, push, turn,
 * push, and SAVE or UNDO. A limit cannot pass the next one; turned past the
 * end it is OFF. A quick turn changes the pulses by 5 a click.
 *****************************************************************************/

#define ENGINE_SPEED_BYTES	12
#define ENGINE_RPM_UNIT		50			// RPM a click, and a count in the group's bytes
#define ENGINE_RPM_TOP		120			// 6000 RPM
#define ENGINE_LIMIT_OFF	255
#define ENGINE_GAUGE_SPAN	20			// the gauge covers at least 1000 RPM
#define ENGINE_PULSES_TOP	400			// 200 a revolution
#define ENGINE_HALF_WIDTH	165
#define SENSORS_HALF_WIDTH	170
#define ENGINE_NOT_BUILT_COLOUR	0x606060

// The settings, by their place in the group
enum EngineField { FIELD_PULSES_1, FIELD_PULSES_2, FIELD_SHOW, FIELD_LOW_ALARM, FIELD_LOW_CAUTION, FIELD_GREEN, FIELD_HIGH_CAUTION,
	FIELD_HIGH_ALARM, FIELD_BOTTOM, FIELD_TOP, ENGINE_FIELDS };
const uint8_t FIELD_BYTE[ENGINE_FIELDS] = { 0, 2, 4, 5, 6, 7, 8, 9, 10, 11 };
const char *const FIELD_NAMES[ENGINE_FIELDS] = { "RPM 1 PULSES/REV", "RPM 2 PULSES/REV", "SHOW", "LOW ALARM", "LOW CAUTION", "GREEN FROM",
	"HIGH CAUTION", "HIGH ALARM", "GAUGE BOTTOM", "GAUGE TOP" };
const uint32_t FIELD_MARKS[ENGINE_FIELDS] = { 0, 0, 0, GAUGE_RED_COLOUR, GAUGE_YELLOW_COLOUR, SPEED_GREEN_COLOUR, GAUGE_YELLOW_COLOUR,
	GAUGE_RED_COLOUR, 0, 0 };
const char *const SHOW_NAMES[] = { "RPM 1", "RPM 2", "HIGHEST" };

// The fields of each page, in the order shown
const uint8_t SPEED_PAGE[] = { FIELD_HIGH_ALARM, FIELD_HIGH_CAUTION, FIELD_GREEN, FIELD_LOW_CAUTION, FIELD_LOW_ALARM };
const uint8_t SENSORS_PAGE[] = { FIELD_PULSES_1, FIELD_PULSES_2, FIELD_SHOW, FIELD_TOP, FIELD_BOTTOM };
#define ENGINE_PAGE_FIELDS	5

// The built-in settings (Protocol/engine_conversions.yaml): 6 pulses, RPM 2 off, green from 800, 3800, 4000, gauge 0 to 4400
static uint8_t engineSpeedBytes[ENGINE_SPEED_BYTES] = { 12, 0, 0, 0, 0, ENGINE_LIMIT_OFF, ENGINE_LIMIT_OFF, 16, 76, 80, 0, 88 };

static int engineMenuRow = 0;
static int engineStep = SPEEDS_CHOOSING;	// (the steps of SpeedsPage.ino)
static int engineRow = 0;					// the row chosen on the page
static int engineValue = 0;					// the setting being changed (fieldAt())
static bool engineUndo = false;
static uint32_t engineTime = 0;				// the last turn or push
static uint32_t engineSavedAt = 0;
static int engineDifferRow = 0;
static bool engineDifferHeld = false;

/*****************************************************************************
 * The settings in the group's bytes. A setting is a whole number: half pulses,
 * the choice shown, or 50 RPM. A low limit or the start of the green that is
 * off is -1, a high limit that is off one more than the highest, so that they
 * are at the ends of the knob's turn.
 *****************************************************************************/
int fieldAt(const uint8_t *b, int field) {
	int i = FIELD_BYTE[field];
	if (field == FIELD_PULSES_1 || field == FIELD_PULSES_2) return (uint16_t)int16At(b, i);
	if (b[i] != ENGINE_LIMIT_OFF) return b[i];
	return field == FIELD_HIGH_CAUTION || field == FIELD_HIGH_ALARM ? ENGINE_RPM_TOP + 1 : -1;
}

int fieldLowest(int field) {
	return field == FIELD_LOW_ALARM || field == FIELD_LOW_CAUTION || field == FIELD_GREEN ? -1 : 0;
}
int fieldHighest(int field) {
	if (field == FIELD_PULSES_1 || field == FIELD_PULSES_2) return ENGINE_PULSES_TOP;
	if (field == FIELD_SHOW) return 2;
	return field == FIELD_HIGH_CAUTION || field == FIELD_HIGH_ALARM ? ENGINE_RPM_TOP + 1 : ENGINE_RPM_TOP;
}
bool fieldOff(int field, int value) {
	return field == FIELD_PULSES_2 ? value == 0 : field >= FIELD_LOW_ALARM && (value < 0 || value > ENGINE_RPM_TOP);
}

void setField(uint8_t *b, int field, int value) {
	int i = FIELD_BYTE[field];
	if (field == FIELD_PULSES_1 || field == FIELD_PULSES_2) {
		b[i] = value & 0xFF;
		b[i + 1] = value >> 8;
	} else {
		b[i] = fieldOff(field, value) ? ENGINE_LIMIT_OFF : value;
	}
}

void fieldText(char *text, int size, int field, int value) {
	if (fieldOff(field, value)) {
		snprintf(text, size, "OFF");
	} else if (field == FIELD_SHOW) {
		snprintf(text, size, "%s", SHOW_NAMES[value]);
	} else if (field == FIELD_PULSES_1 || field == FIELD_PULSES_2) {
		snprintf(text, size, value % 2 ? "%d.5" : "%d", value / 2);
	} else {
		snprintf(text, size, "%d", value * ENGINE_RPM_UNIT);
	}
}

// The checks (as aircraft_settings.check_engine_speed). The limits that are
// on are in order, each above the one before; the green may start at the low
// caution.
bool engineSpeedGood(const uint8_t *b) {
	int pulses1 = fieldAt(b, FIELD_PULSES_1), pulses2 = fieldAt(b, FIELD_PULSES_2);
	if (pulses1 < 1 || pulses1 > ENGINE_PULSES_TOP || pulses2 > ENGINE_PULSES_TOP) return false;
	if (b[4] > 2 || (b[4] == 1 && pulses2 == 0)) return false;		// (RPM 2 cannot be shown when it is not used)
	int before = -1;
	for (int field = FIELD_LOW_ALARM; field <= FIELD_HIGH_ALARM; field++) {
		int value = b[FIELD_BYTE[field]];
		if (value == ENGINE_LIMIT_OFF) continue;
		if (value > ENGINE_RPM_TOP || (value == 0 && field != FIELD_GREEN)) return false;
		if (field == FIELD_GREEN ? value < before : value <= before) return false;
		before = value;
	}
	return b[11] <= ENGINE_RPM_TOP && b[10] + ENGINE_GAUGE_SPAN <= b[11];
}

// Put the group's bytes in use: the limits (EngineData.ino) and the gauge (EngineDisplay.ino)
void useEngineSpeed(const uint8_t *b) {
	if (b != engineSpeedBytes) memcpy(engineSpeedBytes, b, ENGINE_SPEED_BYTES);
	auto rpm = [&](int field) {
		int value = fieldAt(engineSpeedBytes, field);
		return fieldOff(field, value) ? NAN : value * (float)ENGINE_RPM_UNIT;
	};
	engineSpeed.pulses[0] = fieldAt(engineSpeedBytes, FIELD_PULSES_1) / 2.0;
	engineSpeed.pulses[1] = fieldAt(engineSpeedBytes, FIELD_PULSES_2) / 2.0;
	engineSpeed.show = engineSpeedBytes[4];
	engineSpeed.lowAlarm = rpm(FIELD_LOW_ALARM);
	engineSpeed.lowCaution = rpm(FIELD_LOW_CAUTION);
	engineSpeed.greenFrom = rpm(FIELD_GREEN);
	engineSpeed.highCaution = rpm(FIELD_HIGH_CAUTION);
	engineSpeed.highAlarm = rpm(FIELD_HIGH_ALARM);
	engineSpeed.gaugeBottom = rpm(FIELD_BOTTOM);
	engineSpeed.gaugeTop = rpm(FIELD_TOP);
	setRpmScale();
}

// At start up, before the saved ones are read (loadSpeeds(), Speeds.ino)
void useBuiltInEngineSpeed() {
	useEngineSpeed(engineSpeedBytes);
}

/*****************************************************************************
 * The menu ENGINE
 *****************************************************************************/
enum EngineMenuRow { ENGINE_MENU_SPEED, ENGINE_MENU_OIL, ENGINE_MENU_CYLINDERS, ENGINE_MENU_ELECTRICAL, ENGINE_MENU_TIMES, ENGINE_MENU_BACK,
	ENGINE_MENU_ROWS };

bool engineMenuBuilt(int row) {
	return row == ENGINE_MENU_SPEED || row == ENGINE_MENU_BACK;
}

void engineMenuKnob(int event, int clicks) {
	for (int i = 0; i < abs(clicks); i++) {
		do {
			engineMenuRow = (engineMenuRow + (clicks > 0 ? 1 : ENGINE_MENU_ROWS - 1)) % ENGINE_MENU_ROWS;
		} while (!engineMenuBuilt(engineMenuRow));
	}
	if (event == BUTTON_PUSH) {
		showScreen(engineMenuRow == ENGINE_MENU_SPEED ? MODE_ENGINE_SPEED : MODE_SETTINGS);
	}
}

void drawEngineMenu() {
	drawPageBackground("ENGINE");
	const char *const names[] = { "ENGINE SPEED", "OIL", "CYLINDERS", "VOLTS, AMPS, MAP", "TIMES", "BACK" };
	for (int i = 0; i < ENGINE_MENU_ROWS; i++) {
		int y = 130 + i * 42;
		drawChoiceBox(CENTRE_X - ENGINE_HALF_WIDTH, y - 18, 2 * ENGINE_HALF_WIDTH, 36, i == engineMenuRow, false);
		uint16_t colour = rgb565(engineMenuBuilt(i) ? LINE_COLOUR : ENGINE_NOT_BUILT_COLOUR);
		if (i == ENGINE_MENU_BACK) {
			textMidAt(&FreeSans12pt7b, CENTRE_X, y, names[i], colour);
		} else {
			textAt(&FreeSans12pt7b, CENTRE_X - ENGINE_HALF_WIDTH + 14, y + 8, names[i], colour);
		}
		if (i == ENGINE_MENU_SPEED && speedsDiffer(GROUP_ENGINE_SPEED)) {
			textAt(&FreeSans12pt7b, CENTRE_X + ENGINE_HALF_WIDTH - 14 - textAdvance(&FreeSans12pt7b, "DIFFER"), y + 8, "DIFFER", rgb565(CAUTION_COLOUR));
		}
	}
}

/*****************************************************************************
 * The two pages
 *****************************************************************************/
bool engineOnSensors() {
	return displayMode == MODE_ENGINE_SENSORS;
}
// The rows: the fields, on ENGINE SPEED the way to the other page, and BACK
int enginePageRows() {
	return ENGINE_PAGE_FIELDS + (engineOnSensors() ? 1 : 2);
}
int engineFieldInRow() {
	return engineOnSensors() ? SENSORS_PAGE[engineRow] : SPEED_PAGE[engineRow];
}

// Nothing is being changed any more
void enginePageCancel() {
	engineStep = SPEEDS_CHOOSING;
	engineDifferHeld = false;
}

void enterEnginePage() {
	enginePageCancel();
	engineRow = 0;
	engineDifferRow = 0;
	engineSavedAt = 0;
}

// True if the settings are good with "value" in the chosen row
bool engineValueFits(int value) {
	int field = engineFieldInRow();
	if (value < fieldLowest(field) || value > fieldHighest(field)) return false;
	uint8_t b[ENGINE_SPEED_BYTES];
	memcpy(b, engineSpeedBytes, sizeof(b));
	setField(b, field, value);
	return engineSpeedGood(b);
}

// One click: to the next value that fits (OFF can be further along), or stay
void stepEngineValue(int step) {
	int field = engineFieldInRow();
	for (int value = engineValue + step; value >= fieldLowest(field) && value <= fieldHighest(field); value += step) {
		if (engineValueFits(value)) {
			engineValue = value;
			return;
		}
	}
}

void engineSpeedKnob(int event, int clicks) {
	int rows = enginePageRows();

	// Two sets to choose from
	if (speedsDiffer(GROUP_ENGINE_SPEED)) {
		engineStep = SPEEDS_CHOOSING;
		if (clicks != 0) {
			engineDifferRow = ((engineDifferRow + clicks) % 3 + 3) % 3;
		}
		if (event == BUTTON_LONG_START) {
			engineDifferHeld = engineDifferRow != 2;
		} else if (event == BUTTON_LONG_RELEASE && engineDifferHeld) {
			engineDifferHeld = false;
			if (settingsShare.choose(GROUP_ENGINE_SPEED, engineDifferRow == 1, millis())) {
				useEngineSpeed(settingsShare.find(GROUP_ENGINE_SPEED)->data);
				engineSavedAt = stampFor(true);
			}
		} else if (event == BUTTON_PUSH && engineDifferRow == 2) {
			showScreen(MODE_ENGINE_MENU);
		}
		return;
	}
	engineDifferHeld = false;

	if (clicks != 0 || event != BUTTON_NONE) {
		engineTime = millis();
	}
	if (engineStep != SPEEDS_CHOOSING && millis() - engineTime >= SPEEDS_EDIT_MS) {
		engineStep = SPEEDS_CHOOSING;			// left alone: the old setting stays
	}
	if (clicks != 0) {
		engineSavedAt = 0;
		if (engineStep == SPEEDS_CHOOSING) {
			engineRow = ((engineRow + clicks) % rows + rows) % rows;
		} else if (engineStep == SPEEDS_CHANGING) {
			int field = engineFieldInRow();
			bool quick = abs(clicks) >= FAST_CLICKS && (field == FIELD_PULSES_1 || field == FIELD_PULSES_2);
			for (int i = 0; i < abs(clicks) * (quick ? 10 : 1); i++) {
				stepEngineValue(clicks > 0 ? 1 : -1);
			}
		} else {
			engineUndo = clicks % 2 != 0 ? !engineUndo : engineUndo;
		}
	}
	if (event != BUTTON_PUSH) {
		return;
	}
	if (engineStep == SPEEDS_CHOOSING) {
		if (engineRow == rows - 1) {
			showScreen(engineOnSensors() ? MODE_ENGINE_SPEED : MODE_ENGINE_MENU);
			return;
		}
		if (engineRow == ENGINE_PAGE_FIELDS) {
			showScreen(MODE_ENGINE_SENSORS);
			return;
		}
		engineValue = fieldAt(engineSpeedBytes, engineFieldInRow());
		engineStep = SPEEDS_CHANGING;
		engineSavedAt = 0;
	} else if (engineStep == SPEEDS_CHANGING) {
		engineUndo = false;
		engineStep = engineValue != fieldAt(engineSpeedBytes, engineFieldInRow()) ? SPEEDS_ASKING : SPEEDS_CHOOSING;
	} else {
		if (!engineUndo) {
			uint8_t b[ENGINE_SPEED_BYTES];
			memcpy(b, engineSpeedBytes, sizeof(b));
			setField(b, engineFieldInRow(), engineValue);
			if (settingsShare.edit(GROUP_ENGINE_SPEED, b)) {		// (saved in the flash by speedsService())
				useEngineSpeed(b);
				engineSavedAt = stampFor(true);
			}
		}
		engineStep = SPEEDS_CHOOSING;
	}
}

// What each RPM input reads now, with the pulses being turned
void drawReadingNow(int y) {
	char text[2][8], line[40];
	for (int i = 0; i < 2; i++) {
		int field = i == 0 ? FIELD_PULSES_1 : FIELD_PULSES_2;
		bool turning = engineStep != SPEEDS_CHOOSING && engineFieldInRow() == field;
		float pulses = turning ? engineValue / 2.0 : engineSpeed.pulses[i];
		if (pulses <= 0) {
			snprintf(text[i], sizeof(text[i]), "OFF");
		} else if (!engine.rdac) {
			snprintf(text[i], sizeof(text[i]), "----");
		} else {
			snprintf(text[i], sizeof(text[i]), "%d", (int)min(lroundf(rdacPulses(i) / pulses / 10) * 10, 99990L));
		}
	}
	snprintf(line, sizeof(line), "RPM 1  %s    RPM 2  %s", text[0], text[1]);
	textMidAt(&FreeSans7pt7b, CENTRE_X, y, "READING NOW", rgb565(TAPE_TEXT_COLOUR));
	textMidAt(&FreeSans12pt7b, CENTRE_X, y + 24, line, rgb565(LINE_COLOUR));
}

void drawEngineSpeedPage() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	if (speedsDiffer(GROUP_ENGINE_SPEED)) {
		drawEngineDiffer();
		return;
	}
	const bool sensors = engineOnSensors();
	const int half = sensors ? SENSORS_HALF_WIDTH : ENGINE_HALF_WIDTH, top = sensors ? 122 : 112, rows = enginePageRows();
	const uint8_t *fields = sensors ? SENSORS_PAGE : SPEED_PAGE;
	char value[12], was[12], text[48];

	drawPageBackground(sensors ? "SENSORS AND GAUGE" : "ENGINE SPEED, RPM");
	for (int i = 0; i < ENGINE_PAGE_FIELDS; i++) {
		int y = top + i * 40, field = fields[i];
		bool selected = i == engineRow && engineStep != SPEEDS_ASKING;
		drawChoiceBox(CENTRE_X - half, y - 18, 2 * half, 36, selected, selected && engineStep == SPEEDS_CHANGING);
		if (FIELD_MARKS[field]) canvas->fillRect(CENTRE_X - half + 12, y - 9, 6, 18, rgb565(FIELD_MARKS[field]));
		textAt(&FreeSans12pt7b, CENTRE_X - half + (FIELD_MARKS[field] ? 28 : 14), y + 8, FIELD_NAMES[field], white);
		fieldText(value, sizeof(value), field, i == engineRow && engineStep != SPEEDS_CHOOSING ? engineValue : fieldAt(engineSpeedBytes, field));
		textAt(&FreeSans12pt7b, CENTRE_X + half - 14 - textAdvance(&FreeSans12pt7b, value), y + 8, value, cyan);
	}

	int below = top + ENGINE_PAGE_FIELDS * 40;
	if (engineStep == SPEEDS_ASKING) {
		int field = engineFieldInRow();
		fieldText(was, sizeof(was), field, fieldAt(engineSpeedBytes, field));
		fieldText(value, sizeof(value), field, engineValue);
		snprintf(text, sizeof(text), "%s  %s TO %s", FIELD_NAMES[field], was, value);
		textMidAt(&FreeSans12pt7b, CENTRE_X, below + 6, text, cyan);
		drawChoiceBox(CENTRE_X - 118, below + 30, 108, 38, !engineUndo, false);
		drawChoiceBox(CENTRE_X + 10, below + 30, 108, 38, engineUndo, false);
		textMidAt(&FreeSans12pt7b, CENTRE_X - 64, below + 49, "SAVE", white);
		textMidAt(&FreeSans12pt7b, CENTRE_X + 64, below + 49, "UNDO", white);
		return;
	}
	for (int i = ENGINE_PAGE_FIELDS; i < rows; i++) {
		int y = top + i * 40;
		drawChoiceBox(CENTRE_X - half, y - 18, 2 * half, 36, i == engineRow, false);
		if (i == rows - 1) {
			textMidAt(&FreeSans12pt7b, CENTRE_X, y, "BACK", white);
		} else {
			textAt(&FreeSans12pt7b, CENTRE_X - half + 14, y + 8, "SENSORS AND GAUGE", white);
		}
	}
	if (sensors) {
		drawReadingNow(366);
	}

	const int hintY = sensors ? 416 : 390;
	if (engineStep == SPEEDS_CHANGING) {
		// the values it can have, on both sides of the one in use
		int field = engineFieldInRow(), low = INT_MAX, high = INT_MIN;
		bool off = false;
		for (int v = fieldLowest(field); v <= fieldHighest(field); v++) {
			if (!engineValueFits(v)) continue;
			if (fieldOff(field, v)) {
				off = true;
			} else {
				low = min(low, v);
				high = max(high, v);
			}
		}
		char lowest[12], highest[12];
		fieldText(was, sizeof(was), field, fieldAt(engineSpeedBytes, field));
		if (field == FIELD_SHOW) {
			snprintf(text, sizeof(text), engineSpeed.pulses[1] > 0 ? "WAS %s" : "WAS %s    RPM 2 IS OFF", was);
		} else if (low > high) {
			snprintf(text, sizeof(text), "WAS %s    NO ROOM FOR IT", was);
		} else {
			fieldText(lowest, sizeof(lowest), field, low);
			fieldText(highest, sizeof(highest), field, high);
			snprintf(text, sizeof(text), "WAS %s    CAN BE %s TO %s%s", was, lowest, highest, off ? ", OR OFF" : "");
		}
		textMidAt(&FreeSans7pt7b, CENTRE_X, hintY, text, grey);
		if (!sensors) textMidAt(&FreeSans7pt7b, CENTRE_X, 412, "PUSH WHEN DONE", grey);
	} else if (engineSavedAt != 0 && millis() - engineSavedAt < SPEEDS_SAVED_MS) {
		textMidAt(&FreeSansBold12pt7b, CENTRE_X, hintY, "SAVED", rgb565(STANDARD_RATE_COLOUR));
	} else if (!settingsShare.find(GROUP_ENGINE_SPEED)->has) {
		textMidAt(&FreeSans7pt7b, CENTRE_X, hintY, "BUILT-IN SETTINGS", grey);
	}
}

// Changed on two displays while they were apart: both sets, to choose from
void drawEngineDiffer() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), amber = rgb565(CAUTION_COLOUR);
	const ShareGroup *g = settingsShare.find(GROUP_ENGINE_SPEED);
	bool pi = g->theirDevice == DEVICE_PI;
	drawPageBackground("");
	textMidAt(&FreeSans12pt7b, CENTRE_X, 50, "ENGINE SPEED", white);
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 74, "DO NOT MATCH", amber);
	textMidAt(&FreeSans7pt7b, 278, 98, "THIS DISPLAY", grey);
	textMidAt(&FreeSans7pt7b, 374, 98, pi ? "PI EFIS" : "THE OTHER", grey);
	for (int i = 0; i < ENGINE_FIELDS; i++) {
		int y = 116 + i * 17, field = i < ENGINE_PAGE_FIELDS ? SPEED_PAGE[i] : SENSORS_PAGE[i - ENGINE_PAGE_FIELDS];
		int ours = fieldAt(g->data, field), others = fieldAt(g->theirData, field);
		uint16_t colour = g->haveTheirData && ours == others ? white : amber;
		char text[12];
		textAt(&FreeSans7pt7b, 74, y + 5, FIELD_NAMES[field], grey);
		fieldText(text, sizeof(text), field, ours);
		textMidAt(&FreeSans7pt7b, 278, y, text, colour);
		fieldText(text, sizeof(text), field, others);
		textMidAt(&FreeSans7pt7b, 374, y, g->haveTheirData ? text : "---", colour);
	}
	const char *const choices[] = { "USE THIS DISPLAY'S", pi ? "USE THE PI'S" : "USE THE OTHER'S", "BACK" };
	for (int i = 0; i < 3; i++) {
		int y = 304 + i * 36;
		drawChoiceBox(CENTRE_X - 135, y - 17, 270, 34, i == engineDifferRow, i == engineDifferRow && engineDifferHeld);
		textMidAt(&FreeSans12pt7b, CENTRE_X, y, choices[i], white);
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 410, engineDifferHeld ? "LET GO TO USE IT ON BOTH" : engineDifferRow == 2 ? "PUSH" : "HOLD 1 S TO CHOOSE", grey);
}
