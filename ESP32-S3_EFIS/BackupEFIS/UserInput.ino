/*****************************************************************************
 * UserInput.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The knob, working as the Pi EFIS's knob (EFIS/support/userInput.mjs), so
 * both displays are used the same way:
 *
 *    - The items the knob sets are in a ring (KNOB_RING). Turning the knob
 *      moves the selection round the ring; the selected item has a thin
 *      (2 pixel) cyan outline.
 *    - A push (acted on when the knob is let go) starts editing the selected
 *      item: a thicker (3 pixel) outline, and turning changes its value.
 *      Another push stops editing; the item stays selected.
 *    - Home: the QNH, selected but not being edited. The display starts
 *      there, and goes back there after HOME_TIMEOUT_MS with no turn or push,
 *      so a turn by mistake only moves the selection: the QNH can only be
 *      changed with a push and a turn.
 *    - Long press: held LONG_PRESS_MS while editing an item that can sync,
 *      its value flashes; let go before TOO_LONG_MS and it syncs (the
 *      altitude bug to the current altitude, the heading bug to the current
 *      heading, ...) and editing carries on. The QNH and the two bugs show
 *      the value they will be set to while they flash.
 *    - Held TOO_LONG_MS: nothing is synced, the old value is back, and letting
 *      go does nothing: the way out (David, 2026-12-30).
 *    - Hold: held CHANGE_SCREEN_MS, RELEASE TO CHANGE
 *      SCREENS shows; letting go then goes to the next screen: the EFIS, the HSI (HsiPage.ino), the engine pages (EngineDisplay.ino) and, on
 *      the ground only, the settings (Settings.ino). (On the Pi EFIS nothing
 *      happens: it has no screens to change.)
 *    - Held on to FULL_HOLD_MS: the message goes, and full brightness, so a
 *      screen left dark can be found again (as the Pi EFIS). The screen stays
 *      the same, and letting go does nothing. On the EFIS the brightness is
 *      then being changed.
 *
 * The HSI has one item, the heading bug, so it needs no push first. Its number is
 * only there while it is being set (knobEditing): the first click only shows it,
 * the next ones change it, and it goes HSI_NUMBER_MS after the last one. A push
 * shows it or takes it away, and a long press syncs it at any time.
 *
 * On every screen a turn chooses the next item, page or line, or changes the
 * one being changed; a push goes into the one chosen, or finishes; and the holds
 * are the same (David, ROUND_DISPLAY_SELECTIONS.md).
 *
 *    - A turn of more than MAX_CLICKS_PER_FRAME clicks between two frames
 *      cannot be a hand on the knob: it is a bad read and is ignored.
 *    - A knob read that fails on the I2C bus says nothing: it counts as no
 *      turn, and the button stays as it was at the last good read, so a bad
 *      read can neither press it nor let it go. Reads that go on failing for
 *      BAD_BUTTON_MS mean the knob is gone: the button then counts as let go,
 *      and that letting go does nothing (counted in the 5 s status line; with
 *      DEBUG every press and let go is printed).
 *
 * With DEBUG, the knob can also be worked from the Mac over the USB serial
 * port (to test it), by lines mixed in with the CAN frames:
 *    !k3   turn 3 clicks clockwise (!k-3 anticlockwise)
 *    !p    press        !r    let go        !m    the next screen
 *****************************************************************************/

#define HOME_TIMEOUT_MS			10000	// back to the QNH, selected, after this long untouched
#define HSI_NUMBER_MS			4000	// on the HSI, the heading bug's number goes after this long untouched (as on the Pi, lowerKnob.mjs)
#define LONG_PRESS_MS			1000	// held this long while editing: the value flashes, let go to sync
#define TOO_LONG_MS				3000	// held this long: nothing is synced, and letting go does nothing
#define CHANGE_SCREEN_MS		4000	// held this long: let go for the next screen
#define FULL_HOLD_MS			6000	// held this long: full brightness (as the Pi EFIS)
#define IN_FLIGHT_KT			30		// above this airspeed or ground speed no settings (the IMU's rule for a compass save)
#define SYNC_FLASH_PERIOD_MS	250		// one on/off cycle of the flash while a long press is held
#define MAX_CLICKS_PER_FRAME	20		// more than this between two frames is a bad read
#define BAD_BUTTON_MS			500		// button reads failing this long: the knob is gone, the button counts as let go

// The ring of items, clockwise round the screen from the QNH at the lower
// right, so a turn clockwise moves the selection clockwise (the pitch offset, in
// the middle, on the way from the left side to the right). The Pi EFIS has the
// same order, with its Menu button where the time is here. The Qualia's
// backlight can only be switched on or off, so it has no brightness item.
const KnobItem KNOB_RING[] = { ITEM_QNH, ITEM_TIME,
#ifdef BOARD_WAVESHARE_2_8C
	ITEM_BRIGHTNESS,
#endif
	ITEM_HEADING_BUG, ITEM_PITCH_OFFSET, ITEM_ALTITUDE_BOX, ITEM_ALTITUDE_BUG };
const int KNOB_RING_SIZE = sizeof(KNOB_RING) / sizeof(KNOB_RING[0]);

// The ring of the screen shown: the HSI's is only the heading bug
int ringSize() {
	return displayMode == MODE_HSI ? 1 : KNOB_RING_SIZE;
}
KnobItem ringItem(int i) {
	return displayMode == MODE_HSI ? ITEM_HEADING_BUG : KNOB_RING[i];
}

// The knob's state
static int ringIndex = 0;					// the selected item's place in the ring
static bool buttonDown = false;
static bool knobDown = false;				// the knob's own button at its last good read
static uint32_t knobButtonRead = 0;			// millis() of that read
static uint32_t pressStart = 0;
static int holdStage = 4;					// 0 pressed, 1 past LONG_PRESS_MS, 2 TOO_LONG_MS, 3 CHANGE_SCREEN_MS, 4 FULL_HOLD_MS
static uint32_t lastActivity = 0;			// millis() of the last turn or push

// From the Mac (DEBUG): clicks waiting to be used, and the button
static int debugClicks = 0;
static bool debugButton = false;

//----------------------------------------------------------------------------
// What each item does with the knob
//----------------------------------------------------------------------------

// Turned while editing: change the value by "clicks" (fast: turned quickly)
void adjustItem(KnobItem item, int clicks, bool fast) {
	switch (item) {
		case ITEM_QNH:
			qnhAdjust(clicks);					// 0.01 inHg a click (Qnh.ino)
			break;
		case ITEM_HEADING_BUG:
			if (!headingBugSet) {
				// the first click: the bug appears at the current heading (it
				// stays unset without one)
				if (canSync(item)) syncItem(item);
				return;
			}
			headingBug = fmodf(headingBug + clicks * (fast ? 2 : 1) + 3600.0f, 360.0f);
			break;
		case ITEM_ALTITUDE_BUG:
			if (!altitudeBugSet) {
				// the first click: the bug appears at the current altitude,
				// rounded to 100 feet (it stays unset without one)
				if (canSync(item)) syncItem(item);
				return;
			}
			altitudeBug = constrain(altitudeBug + clicks * (fast ? 100 : 25), -1000.0f, 12500.0f);
			resetAltitudeAlert();
			break;
		case ITEM_ALTITUDE_BOX:
			// each click to the next of GPS, pressure and density altitude
			altitudeSource = (AltitudeSource)((((int)altitudeSource + clicks) % 3 + 3) % 3);
			break;
		case ITEM_TIME:
			if (clicks % 2 != 0) timeIsLocal = !timeIsLocal;		// each click: UTC or the local time
			break;
		case ITEM_BRIGHTNESS:
			setBrightness(brightness + clicks * BRIGHTNESS_STEP);
			break;
		case ITEM_PITCH_OFFSET:
			setPitchOffset(pitchOffset + clicks * PITCH_OFFSET_STEP);
			break;
		default:
			break;
	}
}

// True if a long press can sync this item now
bool canSync(KnobItem item) {
	switch (item) {
		case ITEM_QNH:          return groundQnhFromGps() > 0;	// on the ground with a good GPS fix
		case ITEM_HEADING_BUG:  return valid.heading;
		case ITEM_ALTITUDE_BUG: return valid.altitude;
		case ITEM_PITCH_OFFSET: return true;					// centres the symbol
		default:                return false;
	}
}

// What a long press sets the altitude bug to: the altitude rounded to 100 feet, held to the bug's range
int altitudeToSync() {
	return constrain(lroundf(altitude / 100) * 100, -1000L, 12500L);
}

// The long press, let go: set the item from the aircraft
void syncItem(KnobItem item) {
	switch (item) {
		case ITEM_QNH:
			qnhSync();
			break;
		case ITEM_HEADING_BUG:
			headingBug = (int)lroundf(heading) % 360;
			headingBugSet = true;
			break;
		case ITEM_ALTITUDE_BUG:
			altitudeBug = altitudeToSync();
			altitudeBugSet = true;
			resetAltitudeAlert();
			break;
		case ITEM_PITCH_OFFSET:
			setPitchOffset(0);
			break;
		default:
			break;
	}
}

/*****************************************************************************
 * What the button did this frame, from whether it is down now: a push (let
 * go before LONG_PRESS_MS), the start of a long press (held LONG_PRESS_MS),
 * a long press let go (before TOO_LONG_MS), a press held too long for that
 * (TOO_LONG_MS; let go before CHANGE_SCREEN_MS it does nothing), a hold let go
 * (before FULL_HOLD_MS), or a hold still held at FULL_HOLD_MS (letting go after
 * it does nothing).
 *****************************************************************************/
int buttonEvent(bool pressed, uint32_t now) {
	int event = BUTTON_NONE;
	if (pressed != buttonDown) {
		buttonDown = pressed;
		lastActivity = now;
		if (pressed) {
			// pressed: time it for a long press
			pressStart = now;
			holdStage = 0;
		} else {
			const ButtonEvent released[] = { BUTTON_PUSH, BUTTON_LONG_RELEASE, BUTTON_NONE, BUTTON_HOLD_RELEASE, BUTTON_NONE };
			event = released[holdStage];
		}
	}
	if (pressed && holdStage == 0 && now - pressStart >= LONG_PRESS_MS) {
		holdStage = 1;
		event = BUTTON_LONG_START;
	}
	if (pressed && holdStage == 1 && now - pressStart >= TOO_LONG_MS) {
		holdStage = 2;
		event = BUTTON_TOO_LONG;
	}
	if (pressed && holdStage == 2 && now - pressStart >= CHANGE_SCREEN_MS) {
		holdStage = 3;						// (drawHoldMessage())
	}
	if (pressed && holdStage == 3 && now - pressStart >= FULL_HOLD_MS) {
		holdStage = 4;
		event = BUTTON_FULL_HOLD;
	}
	return event;
}

/*****************************************************************************
 * In flight or on the ground: above IN_FLIGHT_KT by the airspeed or the GPS is
 * in flight, until there is a speed again and it is not above it. So a speed
 * lost in flight changes nothing. No speed since power-up: on the ground. In
 * flight the settings, and the pages opened from them, are left. Called once
 * a frame, before the knob.
 *****************************************************************************/
void updateInFlight() {
	if ((valid.airspeed && airspeed > IN_FLIGHT_KT) || (valid.gps && groundSpeed > IN_FLIGHT_KT)) {
		inFlight = true;
	} else if (valid.airspeed || valid.gps) {
		inFlight = false;
	}
	if (inFlight && !isFlightScreen(displayMode)) {
		showScreen(lastFlightScreen);
	}
}

/*****************************************************************************
 * Show a screen. The EFIS, the HSI and the engine pages are remembered for the next
 * power-up, the settings and the pages opened from them never.
 *****************************************************************************/
void showScreen(DisplayMode screen) {
	if (displayMode == MODE_COMPASS) leaveCompassPage();
	displayMode = screen;
	if (screen == MODE_LIMITS || screen == MODE_VSPEEDS) enterSpeedsPage();
	if (screen == MODE_SCREEN) enterScreenPage();
	if (onSettingPage()) enterEnginePage();
	if (screen == MODE_SET_HOURS) enterSetHours();
	if (isFlightScreen(screen)) {
		lastFlightScreen = screen;
		preferences.putUChar("displayMode", (uint8_t)screen);
	}
	// the EFIS starts again at home, the engine at its main page
	ringIndex = 0;
	knobItem = ringItem(ringIndex);
	knobEditing = false;
	syncPending = false;
	engineAlertArrived();
#ifdef DEBUG
	const char *const names[] = { "EFIS", "engine", "compass", "settings", "information", "airspeed limits", "V-speeds", "screen settings",
		"engine settings", "engine speed", "engine sensors", "oil pressure", "oil pressure sender", "oil pressure points",
		"oil temperature", "cold oil", "oil temperature sender", "oil temperature points",
		"cylinders", "cylinder limits", "EGT probes", "CHT probes", "lean mode",
		"volts, amps and MAP menu", "volts", "alternator", "volts meter", "amps", "amps sensor", "amps meter", "manifold pressure", "MAP match",
		"times", "set engine hours", "units", "clock", "fuel", "HSI" };
	Serial.printf("%.1f s: screen %s\n", millis() / 1000.0, names[screen]);
#endif
}

// The hold, let go: the next screen
void nextScreen() {
	if (displayMode == MODE_EFIS) {
		showScreen(MODE_HSI);
	} else if (displayMode == MODE_HSI) {
		showScreen(MODE_ENGINE);
	} else if (displayMode == MODE_ENGINE && !inFlight) {
		showScreen(MODE_SETTINGS);
	} else {
		showScreen(MODE_EFIS);
	}
}

// Held long enough to change screens, and not yet let go: say so
void drawHoldMessage() {
	if (!buttonDown || holdStage != 3) {
		return;
	}
	const int halfWidth = 122, top = 270, height = 60;
	canvas->fillRoundRect(CENTRE_X - halfWidth, top, 2 * halfWidth, height, BUG_BOX_RADIUS, rgb565(OUTLINE_COLOUR));
	drawChoiceBox(CENTRE_X - halfWidth, top, 2 * halfWidth, height, true, false);
	textMidAt(&FreeSans12pt7b, CENTRE_X, top + 18, "RELEASE TO", rgb565(LINE_COLOUR));
	textMidAt(&FreeSans12pt7b, CENTRE_X, top + 42, "CHANGE SCREENS", rgb565(LINE_COLOUR));
}

// The full hold: full brightness, on the same screen
void fullBrightness() {
	setBrightness(100);
#ifdef BOARD_WAVESHARE_2_8C
	if (displayMode == MODE_EFIS) {
		for (int i = 0; i < KNOB_RING_SIZE; i++) {
			if (KNOB_RING[i] == ITEM_BRIGHTNESS) {
				ringIndex = i;
				knobItem = ITEM_BRIGHTNESS;
				knobEditing = true;
				break;
			}
		}
	}
#endif
#ifdef DEBUG
	Serial.printf("%.1f s: full brightness\n", millis() / 1000.0);
#endif
}

/*****************************************************************************
 * Read the knob and act on it. Called once a frame.
 *****************************************************************************/
void readKnob() {
	uint32_t now = millis();
	if (lastActivity == 0) {
		lastActivity = now;
	}

	// The turns since the last frame and the button, from the encoder and
	// (DEBUG) from the Mac
	int clicks = debugClicks;
	debugClicks = 0;
	bool knobGone = false;
	static bool knobForgotten = false;		// its press was forgotten: not pressed again until it has been let go
	if (encoderFound) {
		// A read that failed counts as no turn, and the button stays as it
		// was at the last good read: a bad bus can never make a press, a
		// hold or a letting go (see the top of this file)
		int32_t delta;
		bool down;
		if (encoder.readDelta(delta)) {
			clicks += ENCODER_SIGN * delta;
		} else {
			knobBadReads++;
		}
		if (encoder.readPressed(SEESAW_SWITCH_PIN, down)) {
			if (!down) knobForgotten = false;
			knobDown = down && !knobForgotten;
			knobButtonRead = now;
		} else {
			knobBadReads++;
			if (knobDown && now - knobButtonRead >= BAD_BUTTON_MS) {
				knobDown = false;			// the knob stopped answering while it was pressed
				knobGone = knobForgotten = true;
			}
		}
	}
	bool pressed = debugButton || knobDown;
#ifdef DEBUG
	// Every press and let go, to find presses nobody made
	static bool wasPressed = false;
	static uint32_t pressedAt = 0;
	if (pressed != wasPressed) {
		if (pressed) {
			pressedAt = now;
			Serial.printf("%.1f s: knob pressed (%lu bad knob reads so far)\n", now / 1000.0, (unsigned long)knobBadReads);
		} else {
			Serial.printf("%.1f s: knob let go after %.1f s\n", now / 1000.0, (now - pressedAt) / 1000.0);
		}
		wasPressed = pressed;
	}
#endif
	if (abs(clicks) > MAX_CLICKS_PER_FRAME) {
		clicks = 0;			// a bad read, not a hand on the knob
	}
	if (clicks != 0) {
		lastActivity = now;
	}
	int event = buttonEvent(pressed, now);
	if (knobGone && (event == BUTTON_PUSH || event == BUTTON_LONG_RELEASE || event == BUTTON_HOLD_RELEASE)) {
		event = BUTTON_NONE;				// nobody let it go: no push, no sync, no change of screen
		syncPending = false;
	}

	// The holds are the same on every screen
	if (event == BUTTON_TOO_LONG) {
		// nothing that waits for the letting go is done, on any screen
		syncPending = engineLongPending = false;
		differHeld = engineDifferHeld = hoursHeld = false;
		return;
	}
	if (event == BUTTON_HOLD_RELEASE) {
		nextScreen();
		return;
	}
	if (event == BUTTON_FULL_HOLD) {
		fullBrightness();
		lastActivity = now;
		return;
	}
	if (pressed && holdStage >= 2) {
		return;							// held: turns do nothing until it is let go
	}

	// The engine pages have their own use of the knob (EngineDisplay.ino)
	if (displayMode == MODE_ENGINE) {
		engineKnob(event, pressed ? 0 : clicks);		// a knock on the knob while it is pressed is not a turn
		if (!pressed) {
			engineKnobIdle(now - lastActivity);
		}
		return;
	}
	// And the compass calibration page (CompassCal.ino)
	if (displayMode == MODE_COMPASS) {
		compassKnob(event, pressed ? 0 : clicks);
		return;
	}
	// The settings, and their information page (Settings.ino)
	if (displayMode == MODE_SETTINGS) {
		settingsKnob(event, pressed ? 0 : clicks);
		return;
	}
	if (displayMode == MODE_INFORMATION) {
		informationKnob(event);
		return;
	}
	if (displayMode == MODE_LIMITS || displayMode == MODE_VSPEEDS) {
		speedsKnob(event, pressed ? 0 : clicks);		// (SpeedsPage.ino)
		return;
	}
	if (displayMode == MODE_SCREEN) {
		screenPageKnob(event, pressed ? 0 : clicks);	// (ScreenPage.ino)
		return;
	}
	if (displayMode == MODE_ENGINE_MENU) {
		engineMenuKnob(event, pressed ? 0 : clicks);	// (EngineSettings.ino)
		return;
	}
	if (displayMode == MODE_SET_HOURS) {
		setHoursKnob(event, pressed ? 0 : clicks);
		return;
	}
	if (onSettingPage()) {
		enginePageKnob(event, pressed ? 0 : clicks);
		return;
	}
	KnobItem item = ringItem(ringIndex);

	//------------------------------------------------------------------------
	// The button
	//------------------------------------------------------------------------
	if (event == BUTTON_LONG_START) {
		if ((knobEditing || displayMode == MODE_HSI) && canSync(item)) {
			knobEditing = true;				// (the HSI: its number shows)
			syncPending = true;				// the value flashes until it is let go
		}
#ifdef DEBUG
		Serial.printf("%.1f s: long press, %s\n", now / 1000.0, syncPending ? "sync on release" : "nothing to sync");
#endif
	} else if (event == BUTTON_LONG_RELEASE && syncPending) {
		// let go after a long press: sync, and carry on editing
		syncPending = false;
		if (canSync(item)) syncItem(item);		// (not from a value lost while it was held)
#ifdef DEBUG
		Serial.printf("%.1f s: synced: altitude bug %.0f, heading bug %.0f\n", now / 1000.0, altitudeBug, headingBug);
#endif
	} else if (event == BUTTON_PUSH || event == BUTTON_LONG_RELEASE) {
		knobEditing = !knobEditing;
	}

	//------------------------------------------------------------------------
	// Turns: move the selection, or change the item being edited
	//------------------------------------------------------------------------
	if (clicks != 0) {
		if (displayMode == MODE_HSI && !knobEditing) {
			knobEditing = true;				// only shows the number, so that a knock on the knob does not move the bug
		} else if (knobEditing) {
			adjustItem(item, clicks, abs(clicks) >= FAST_CLICKS);
		} else {
			ringIndex = ((ringIndex + clicks) % ringSize() + ringSize()) % ringSize();
		}
#ifdef DEBUG
		Serial.printf("%.1f s: item %d %s, altitude bug %.0f, heading bug %.0f\n", now / 1000.0, (int)ringItem(ringIndex),
			knobEditing ? "editing" : "selected", altitudeBug, headingBug);
#endif
	}

	//------------------------------------------------------------------------
	// Home: left alone anywhere but the QNH selected (on the HSI, the heading bug with its number gone), go back there
	//------------------------------------------------------------------------
	bool atHome = (ringIndex == 0 && !knobEditing);
	if (!atHome && !pressed && now - lastActivity >= (displayMode == MODE_HSI ? HSI_NUMBER_MS : HOME_TIMEOUT_MS)) {
		ringIndex = 0;
		knobEditing = false;
		syncPending = false;
	}
	knobItem = ringItem(ringIndex);
}

/*****************************************************************************
 * The outline width for an item's box: 1 not selected, 2 selected, 3 being
 * edited (as the Pi EFIS: the same cyan, thicker while editing)
 *****************************************************************************/
int outlineWidthFor(KnobItem item) {
	if (item != knobItem) {
		return 1;
	}
	return knobEditing ? 3 : 2;
}

// The outline colour for an item's box: cyan when selected or edited
uint16_t outlineColourFor(KnobItem item) {
	return rgb565(item == knobItem ? SETTING_COLOUR : VS_OUTLINE_COLOUR);
}

// The fill of an item's box: very dark teal while it is being edited (as the
// Pi EFIS)
uint16_t fillColourFor(KnobItem item) {
	return rgb565(item == knobItem && knobEditing ? EDITING_FILL_COLOUR : POINTER_BOX_COLOUR);
}

// True while an item's value is in the "off" half of the long press flash
bool valueFlashedOff(KnobItem item) {
	return syncPending && item == knobItem && (millis() % SYNC_FLASH_PERIOD_MS) >= SYNC_FLASH_PERIOD_MS / 2;
}

// True while a long press on this item is held: its number is then the value that letting go sets
bool syncShown(KnobItem item) {
	return syncPending && item == knobItem && canSync(item);
}

#ifdef DEBUG
/*****************************************************************************
 * A knob command from the Mac (see the top of this file)
 *****************************************************************************/
void knobDebugCommand(const char *line) {
	Serial.printf("%.1f s: knob command %s\n", millis() / 1000.0, line);
	if (line[1] == 'k') {
		debugClicks += atoi(line + 2);
	} else if (line[1] == 'p') {
		debugButton = true;
	} else if (line[1] == 'r') {
		debugButton = false;
	} else if (line[1] == 'm') {
		nextScreen();
	}
}
#endif
