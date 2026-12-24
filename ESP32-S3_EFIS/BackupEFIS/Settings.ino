/*****************************************************************************
 * Settings.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The settings screen, and the information page opened from it. On the ground
 * only: a hold of the knob goes from the EFIS to the engine pages and then
 * here (UserInput.ino), and above IN_FLIGHT_KT the display leaves it by itself.
 *
 * The knob works as on the EFIS's items: a turn chooses a line (a thin cyan
 * outline), a push opens it or starts changing it (a thick outline and the
 * dark teal fill), a turn then changes it, and a push finishes.
 *    AIRSPEED LIMITS       opens the page of Vso, Vs1, Vfe, Vno and Vne
 *    V-SPEEDS              opens the page of Vr, Vx, Vy and Vg (SpeedsPage.ino).
 *                          DIFFER in amber: not the same as the Pi EFIS's
 *    COMPASS CALIBRATION   opens the ball (CompassCal.ino)
 *    RECORD RAW DATA       on: this display keeps asking the IMU for its raw
 *                          readings, whatever is shown, so that the recording
 *                          (CAN_LOGGER) has them. Kept in flash. RAW is shown at
 *                          the top of the screen while they arrive.
 *    INFORMATION           the versions, what is on the bus, and the GPS
 *****************************************************************************/

#define SETTINGS_EDIT_MS		10000	// a line left alone while it is changed: finished
#define SETTINGS_ROW_SPACING	46
#define SETTINGS_HALF_WIDTH		165

enum SettingsRow { SETTINGS_LIMITS, SETTINGS_VSPEEDS, SETTINGS_COMPASS, SETTINGS_RAW_DATA, SETTINGS_INFORMATION, SETTINGS_ROWS };
static int settingsRow = 0;
static bool settingsEditing = false;
static uint32_t settingsTime = 0;			// the last turn or push

/*****************************************************************************
 * The knob on this screen (from readKnob(), UserInput.ino)
 *****************************************************************************/
void settingsKnob(int event, int clicks) {
	if (clicks != 0 || event != BUTTON_NONE) {
		settingsTime = millis();
	}
	if (settingsEditing && millis() - settingsTime >= SETTINGS_EDIT_MS) {
		settingsEditing = false;
	}
	if (clicks != 0) {
		if (settingsEditing) {
			setRecordRawData(clicks % 2 != 0 ? !recordRawData : recordRawData);
		} else {
			settingsRow = ((settingsRow + clicks) % SETTINGS_ROWS + SETTINGS_ROWS) % SETTINGS_ROWS;
		}
	}
	if (event == BUTTON_PUSH) {
		if (settingsRow == SETTINGS_LIMITS) {
			showScreen(MODE_LIMITS);
		} else if (settingsRow == SETTINGS_VSPEEDS) {
			showScreen(MODE_VSPEEDS);
		} else if (settingsRow == SETTINGS_COMPASS) {
			showScreen(MODE_COMPASS);
		} else if (settingsRow == SETTINGS_INFORMATION) {
			showScreen(MODE_INFORMATION);
		} else {
			settingsEditing = !settingsEditing;
		}
	}
}

// The settings are left: nothing is being changed any more
void leaveSettings() {
	settingsEditing = false;
}

void setRecordRawData(bool on) {
	if (on != recordRawData) {
		recordRawData = on;
		preferences.putBool("rawData", on);
#ifdef DEBUG
		Serial.printf("%.1f s: record raw data %s\n", millis() / 1000.0, on ? "on" : "off");
#endif
	}
}

// A black screen with a title
void drawPageBackground(const char *title) {
	for (int y = 0; y < SCREEN_SIZE; y++) {
		canvas->drawFastHLine(CENTRE_X - rowHalfWidth[y], y, 2 * rowHalfWidth[y], rgb565(OUTLINE_COLOUR));
	}
	textMidAt(&FreeSans12pt7b, CENTRE_X, 60, title, rgb565(LINE_COLOUR));
}

void drawSettings() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	drawPageBackground("SETTINGS");
	const int top = CENTRE_Y - (SETTINGS_ROWS - 1) * SETTINGS_ROW_SPACING / 2;
	const char *const names[SETTINGS_ROWS] = { "AIRSPEED LIMITS", "V-SPEEDS", "COMPASS CALIBRATION", "RECORD RAW DATA", "INFORMATION" };
	for (int i = 0; i < SETTINGS_ROWS; i++) {
		int y = top + i * SETTINGS_ROW_SPACING;
		bool selected = i == settingsRow, editing = selected && settingsEditing;
		drawChoiceBox(CENTRE_X - SETTINGS_HALF_WIDTH, y - 20, 2 * SETTINGS_HALF_WIDTH, 40, selected, editing);
		textAt(&FreeSans12pt7b, CENTRE_X - SETTINGS_HALF_WIDTH + 16, y + 8, names[i], white);
		if (i == SETTINGS_RAW_DATA) {
			const char *value = recordRawData ? "ON" : "OFF";
			textAt(&FreeSans12pt7b, CENTRE_X + SETTINGS_HALF_WIDTH - 16 - textAdvance(&FreeSans12pt7b, value), y + 8, value, cyan);
		}
		if ((i == SETTINGS_LIMITS && speedsDiffer(GROUP_LIMITS)) || (i == SETTINGS_VSPEEDS && speedsDiffer(GROUP_VSPEEDS))) {
			textAt(&FreeSans12pt7b, CENTRE_X + SETTINGS_HALF_WIDTH - 16 - textAdvance(&FreeSans12pt7b, "DIFFER"), y + 8, "DIFFER", rgb565(CAUTION_COLOUR));
		}
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 396, "HOLD THE KNOB 3 S FOR THE EFIS", grey);
}

// The outline of a line that is chosen, or being changed (as the EFIS's boxes)
void drawChoiceBox(int x, int y, int w, int h, bool selected, bool editing) {
	if (!selected) {
		return;
	}
	if (editing) {
		canvas->fillRoundRect(x, y, w, h, BUG_BOX_RADIUS, rgb565(EDITING_FILL_COLOUR));
	}
	for (int i = 0; i < (editing ? 3 : 2); i++) {
		canvas->drawRoundRect(x + i, y + i, w - 2 * i, h - 2 * i, BUG_BOX_RADIUS - i, rgb565(SETTING_COLOUR));
	}
}

/*****************************************************************************
 * The information page. A push goes back to the settings.
 *****************************************************************************/
void informationKnob(int event) {
	if (event == BUTTON_PUSH) {
		showScreen(MODE_SETTINGS);
	}
}

void drawInformation() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), green = rgb565(STANDARD_RATE_COLOUR);
	uint16_t amber = rgb565(CAUTION_COLOUR), red = rgb565(WARNING_COLOUR);
	drawPageBackground("INFORMATION");
	const int left = 88, middle = 250, right = 392, spacing = 25;
	int y = 106;
	char text[24];
	auto line = [&](const char *name, const char *value, const char *state, uint16_t colour) {
		textAt(&FreeSans12pt7b, left, y, name, grey);
		textAt(&FreeSans12pt7b, middle, y, value, state ? white : colour);
		if (state) textAt(&FreeSans12pt7b, right - textAdvance(&FreeSans12pt7b, state), y, state, colour);
		y += spacing;
	};

	// The versions, and how each module says it is
	line("DISPLAY", VERSION, "OK", green);
	const int numbers[] = { MODULE_EFIS, MODULE_IMU, MODULE_AIR, MODULE_GPS };
	const char *const names[] = { "PI EFIS", "IMU", "AIR", "GPS" };
	const char *const states[] = { "START", "OK", "PART", "FAIL" };
	for (int i = 0; i < 4; i++) {
		const Module &m = modules[numbers[i]];
		if (!modulePresent(numbers[i])) {
			line(names[i], "NOT FOUND", NULL, amber);
			continue;
		}
		snprintf(text, sizeof(text), "%d.%d.%d", m.version[0], m.version[1], m.version[2]);
		int state = min((int)m.state, 3);
		line(names[i], text, states[state], state == 1 ? green : state == 3 ? red : amber);
	}
	line("ENGINE", engine.rdac ? "RDAC" : "NOT FOUND", engine.rdac ? "OK" : NULL, engine.rdac ? green : amber);

	// The GPS, as the Pi's box
	y += 8;
	canvas->drawFastHLine(left, y - 21, right - left, rgb565(TURN_RULE_COLOUR));
	uint32_t colour;
	gpsFixText(colour);
	bool heard = gpsStatusFresh(), fixed = heard && gpsFix3d >= 2;
	line("FIX", !fixed ? "NONE" : gpsFix3d == 2 ? "2D" : "3D", heard && gpsFixQuality == 2 ? "WAAS" : NULL, heard && gpsFixQuality == 2 ? green : rgb565(colour));
	auto number = [&](const char *name, const char *format, float value, bool known) {
		snprintf(text, sizeof(text), format, value);
		line(name, known ? text : "---", NULL, white);
	};
	number("SATELLITES", "%.0f", gpsSatellites, heard);
	number("HDOP", "%.1f", gpsHdop, fixed);
	number("VDOP", "%.1f", gpsVdop, fixed);
	snprintf(text, sizeof(text), "%d %s", abs(gpsDeclination), gpsDeclination < 0 ? "W" : "E");
	line("VARIATION", heard && gpsDeclination != GPS_NO_DECLINATION ? text : "---", NULL, white);
	textMidAt(&FreeSans7pt7b, CENTRE_X, 420, "PUSH: BACK TO SETTINGS", grey);
}
