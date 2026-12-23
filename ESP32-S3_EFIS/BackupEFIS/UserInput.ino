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
 *      its value flashes; let go before LONG_HOLD_MS and it syncs (the
 *      altitude bug to the current altitude, the heading bug to the current
 *      heading, ...) and editing carries on.
 *    - Long hold: held LONG_HOLD_MS, nothing is synced, and the display
 *      goes from the EFIS to the engine pages (EngineDisplay.ino) and back,
 *      with the compass calibration page (CompassCal.ino) after the engine
 *      while the IMU sends its magnetometer readings (a test build). Both
 *      have their own use of the turn and push. (On the Pi EFIS the
 *      hold goes to the brightness; this display's backlight can only be
 *      switched on or off, so it has no brightness item.)
 *    - A turn of more than MAX_CLICKS_PER_FRAME clicks between two frames
 *      cannot be a hand on the knob: it is a bad read and is ignored.
 *    - A knob read that fails on the I2C bus counts as no turn and not
 *      pressed (counted in the 5 s status line; with DEBUG every press and
 *      let go is printed).
 *
 * With DEBUG, the knob can also be worked from the Mac over the USB serial
 * port (to test it), by lines mixed in with the CAN frames:
 *    !k3   turn 3 clicks clockwise (!k-3 anticlockwise)
 *    !p    press        !r    let go        !m    switch EFIS / engine / compass
 *****************************************************************************/

#define HOME_TIMEOUT_MS			10000	// back to the QNH, selected, after this long untouched
#define LONG_PRESS_MS			1000	// held this long while editing: the value flashes, let go to sync
#define LONG_HOLD_MS			3000	// held this long: nothing is synced
#define SYNC_FLASH_PERIOD_MS	250		// one on/off cycle of the flash while a long press is held
#define MAX_CLICKS_PER_FRAME	20		// more than this between two frames is a bad read
#define FAST_CLICKS				6		// this many clicks between two frames is a quick turn (as the Pi EFIS)

// The ring of items, in the Pi EFIS's order (it also has the brightness
// after the QNH)
const KnobItem KNOB_RING[] = { ITEM_QNH, ITEM_HEADING_BUG, ITEM_ALTITUDE_BOX, ITEM_ALTITUDE_BUG, ITEM_PITCH_OFFSET };
const int KNOB_RING_SIZE = sizeof(KNOB_RING) / sizeof(KNOB_RING[0]);

// The knob's state
static int ringIndex = 0;					// the selected item's place in the ring
static bool buttonDown = false;
static uint32_t pressStart = 0;
static int holdStage = 2;					// 0 pressed, 1 past LONG_PRESS_MS, 2 past LONG_HOLD_MS (or done)
static bool ignoreRelease = false;			// this press was a long hold: letting go does nothing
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
				// the first click: the bug appears at the current heading
				headingBug = (int)lroundf(heading) % 360;
				headingBugSet = true;
				return;
			}
			headingBug = fmodf(headingBug + clicks * (fast ? 2 : 1) + 3600.0f, 360.0f);
			break;
		case ITEM_ALTITUDE_BUG:
			if (!altitudeBugSet) {
				// the first click: the bug appears at the current altitude,
				// rounded to 100 feet
				altitudeBug = lroundf(altitude / 100) * 100;
				altitudeBugSet = true;
				resetAltitudeAlert();
				return;
			}
			altitudeBug = constrain(altitudeBug + clicks * (fast ? 100 : 25), -1000.0f, 12500.0f);
			resetAltitudeAlert();
			break;
		case ITEM_ALTITUDE_BOX:
			// each click to the next of GPS, pressure and density altitude
			altitudeSource = (AltitudeSource)((((int)altitudeSource + clicks) % 3 + 3) % 3);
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
			altitudeBug = constrain(lroundf(altitude / 100) * 100, -1000L, 12500L);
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
 * a long press let go (before LONG_HOLD_MS), or a hold (LONG_HOLD_MS; letting
 * go after it does nothing).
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
			ignoreRelease = false;
		} else if (ignoreRelease) {
			ignoreRelease = false;			// let go after a hold
		} else {
			event = (holdStage >= 1) ? BUTTON_LONG_RELEASE : BUTTON_PUSH;
		}
	}
	if (pressed && holdStage == 0 && now - pressStart >= LONG_PRESS_MS) {
		holdStage = 1;
		event = BUTTON_LONG_START;
	}
	if (pressed && holdStage == 1 && now - pressStart >= LONG_HOLD_MS) {
		holdStage = 2;
		ignoreRelease = true;
		event = BUTTON_HOLD;
	}
	return event;
}

/*****************************************************************************
 * Go to the next of the EFIS, the engine pages and the compass page (the
 * hold), and remember which for the next power-up (never the compass page,
 * which is left out unless the IMU sends what it needs)
 *****************************************************************************/
void switchDisplayMode() {
	leaveCompassPage();
	if (displayMode == MODE_EFIS) {
		displayMode = MODE_ENGINE;
	} else if (displayMode == MODE_ENGINE && compassReadingsArriving()) {
		displayMode = MODE_COMPASS;
	} else {
		displayMode = MODE_EFIS;
	}
	if (displayMode != MODE_COMPASS) {
		preferences.putUChar("displayMode", (uint8_t)displayMode);
	}
	// the EFIS starts again at home, the engine at its main page
	ringIndex = 0;
	knobEditing = false;
	syncPending = false;
	engineAlertArrived();
#ifdef DEBUG
	Serial.printf("%.1f s: display mode %s\n", millis() / 1000.0, displayMode == MODE_ENGINE ? "engine" : displayMode == MODE_COMPASS ? "compass" : "EFIS");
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
	bool pressed = debugButton;
	if (encoderFound) {
		// A read that failed counts as no turn and not pressed, so a bad
		// bus can never make a press or a hold
		int32_t delta;
		bool down;
		if (encoder.readDelta(delta)) {
			clicks += ENCODER_SIGN * delta;
		} else {
			knobBadReads++;
		}
		if (encoder.readPressed(SEESAW_SWITCH_PIN, down)) {
			pressed = pressed || down;
		} else {
			knobBadReads++;
		}
	}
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

	// The hold goes to the next of the EFIS, the engine and the compass page
	if (event == BUTTON_HOLD) {
		if (displayMode == MODE_ENGINE) {
			engineKnob(event, 0);
		}
		switchDisplayMode();
		knobItem = KNOB_RING[ringIndex];
		return;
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
	KnobItem item = KNOB_RING[ringIndex];

	//------------------------------------------------------------------------
	// The button
	//------------------------------------------------------------------------
	if (event == BUTTON_LONG_START) {
		if (knobEditing && canSync(item)) {
			syncPending = true;				// the value flashes until it is let go
		}
#ifdef DEBUG
		Serial.printf("%.1f s: long press, %s\n", now / 1000.0, syncPending ? "sync on release" : "nothing to sync");
#endif
	} else if (event == BUTTON_LONG_RELEASE && syncPending) {
		// let go after a long press: sync, and carry on editing
		syncPending = false;
		syncItem(item);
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
		if (knobEditing) {
			adjustItem(item, clicks, abs(clicks) >= FAST_CLICKS);
		} else {
			ringIndex = ((ringIndex + clicks) % KNOB_RING_SIZE + KNOB_RING_SIZE) % KNOB_RING_SIZE;
		}
#ifdef DEBUG
		Serial.printf("%.1f s: item %d %s, altitude bug %.0f, heading bug %.0f\n", now / 1000.0, (int)KNOB_RING[ringIndex],
			knobEditing ? "editing" : "selected", altitudeBug, headingBug);
#endif
	}

	//------------------------------------------------------------------------
	// Home: left alone anywhere but the QNH selected, go back there
	//------------------------------------------------------------------------
	bool atHome = (ringIndex == 0 && !knobEditing);
	if (!atHome && !pressed && now - lastActivity >= HOME_TIMEOUT_MS) {
		ringIndex = 0;
		knobEditing = false;
		syncPending = false;
	}
	knobItem = KNOB_RING[ringIndex];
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

// True while an item's value is in the "off" half of the long press flash
bool valueFlashedOff(KnobItem item) {
	return syncPending && item == knobItem && (millis() % SYNC_FLASH_PERIOD_MS) >= SYNC_FLASH_PERIOD_MS / 2;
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
		switchDisplayMode();
	}
}
#endif
