/*****************************************************************************
 * Settings.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The settings screen, and the information page opened from it. On the ground
 * only: a hold of the knob goes from the EFIS to the HSI, the engine pages and
 * then here (UserInput.ino), and above IN_FLIGHT_KT the display leaves it by itself.
 *
 * The knob works as on the EFIS's items: a turn chooses a line (a thin cyan
 * outline), and a push opens it, or changes it to its next choice.
 *    AIRSPEED LIMITS       opens the page of Vso, Vs1, Vfe, Vno and Vne
 *    V-SPEEDS              opens the page of Vr, Vx, Vy and Vg (SpeedsPage.ino).
 *                          DIFFER in amber: not the same as the Pi EFIS's
 *    ENGINE                opens the menu of the engine settings (EngineSettings.ino)
 *    SCREEN                opens the page of how this screen looks (ScreenPage.ino)
 *    CLOCK                 opens the page of the local time (EngineSettings.ino)
 *    COMPASS CALIBRATION   opens the ball (CompassCal.ino)
 *    RECORD                OFF, ON (the CAN bus is recorded on the card) or RAW
 *                          (the same, and this display keeps asking the IMU for
 *                          its raw readings, whatever is shown, so that they are
 *                          recorded too). Kept in flash. RAW is shown at the top
 *                          of the screen while they arrive. Without CAN_LOGGER
 *                          there is no ON: only OFF and RAW.
 *    INFORMATION           the versions, what is on the bus, and the GPS
 *****************************************************************************/

#define SETTINGS_ROW_SPACING	36
#define SETTINGS_HALF_WIDTH		165

const char *const RECORD_NAMES[] = { "OFF", "ON", "RAW" };

enum SettingsRow { SETTINGS_LIMITS, SETTINGS_VSPEEDS, SETTINGS_ENGINE, SETTINGS_SCREEN, SETTINGS_CLOCK, SETTINGS_COMPASS, SETTINGS_RECORD, SETTINGS_INFORMATION, SETTINGS_ROWS };
static int settingsRow = 0;

/*****************************************************************************
 * The knob on this screen (from readKnob(), UserInput.ino)
 *****************************************************************************/
void settingsKnob(int event, int clicks) {
	if (clicks != 0) {
		settingsRow = ((settingsRow + clicks) % SETTINGS_ROWS + SETTINGS_ROWS) % SETTINGS_ROWS;
	}
	if (event == BUTTON_PUSH) {
		if (settingsRow == SETTINGS_LIMITS) {
			showScreen(MODE_LIMITS);
		} else if (settingsRow == SETTINGS_VSPEEDS) {
			showScreen(MODE_VSPEEDS);
		} else if (settingsRow == SETTINGS_ENGINE) {
			showScreen(MODE_ENGINE_MENU);
		} else if (settingsRow == SETTINGS_SCREEN) {
			showScreen(MODE_SCREEN);
		} else if (settingsRow == SETTINGS_CLOCK) {
			showScreen(MODE_CLOCK);
		} else if (settingsRow == SETTINGS_COMPASS) {
			showScreen(MODE_COMPASS);
		} else if (settingsRow == SETTINGS_INFORMATION) {
			showScreen(MODE_INFORMATION);
		} else {
			nextRecordMode();
		}
	}
}

// A push on RECORD: the next choice. The recorder follows it (CanLogger.ino)
void nextRecordMode() {
#ifdef CAN_LOGGER
	recordMode = (recordMode + 1) % 3;
#else
	recordMode = recordMode == RECORD_OFF ? RECORD_RAW : RECORD_OFF;
#endif
	preferences.putUChar("recordMode", recordMode);
#ifdef DEBUG
	Serial.printf("%.1f s: record %s\n", millis() / 1000.0, RECORD_NAMES[recordMode]);
#endif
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
	const int top = 110;
	const char *const names[SETTINGS_ROWS] = { "AIRSPEED LIMITS", "V-SPEEDS", "ENGINE", "SCREEN", "CLOCK", "COMPASS CALIBRATION", "RECORD", "INFORMATION" };
	for (int i = 0; i < SETTINGS_ROWS; i++) {
		int y = top + i * SETTINGS_ROW_SPACING;
		drawChoiceBox(CENTRE_X - SETTINGS_HALF_WIDTH, y - 18, 2 * SETTINGS_HALF_WIDTH, 36, i == settingsRow, false);
		textAt(&FreeSans12pt7b, CENTRE_X - SETTINGS_HALF_WIDTH + 14, y + 8, names[i], white);
		if (i == SETTINGS_RECORD) {
			const char *value = RECORD_NAMES[recordMode];
			textAt(&FreeSans12pt7b, CENTRE_X + SETTINGS_HALF_WIDTH - 14 - textAdvance(&FreeSans12pt7b, value), y + 8, value, cyan);
		}
		if ((i == SETTINGS_LIMITS && speedsDiffer(GROUP_LIMITS)) || (i == SETTINGS_VSPEEDS && speedsDiffer(GROUP_VSPEEDS)) ||
				(i == SETTINGS_ENGINE && engineSettingsDiffer()) || (i == SETTINGS_CLOCK && speedsDiffer(GROUP_CLOCK))) {
			textAt(&FreeSans12pt7b, CENTRE_X + SETTINGS_HALF_WIDTH - 14 - textAdvance(&FreeSans12pt7b, "DIFFER"), y + 8, "DIFFER", rgb565(CAUTION_COLOUR));
		}
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 402, "HOLD THE KNOB 3 S FOR THE EFIS", grey);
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
