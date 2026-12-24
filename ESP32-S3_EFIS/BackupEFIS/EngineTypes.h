/*****************************************************************************
 * EngineTypes.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * Types used in function declarations by the engine pages and the knob. They
 * are in a header, included at the top of BackupEFIS.ino, because the Arduino
 * build writes the functions' declarations near the top of the sketch, before
 * anything declared in the other .ino files.
 *****************************************************************************/
#pragma once
#include <stdint.h>
#include <math.h>

// What the display shows: the EFIS, the engine pages, or on the ground the
// settings (a hold of the knob goes to the next, see UserInput.ino) and the
// pages opened from them
enum DisplayMode { MODE_EFIS = 0, MODE_ENGINE = 1, MODE_COMPASS = 2, MODE_SETTINGS = 3, MODE_INFORMATION = 4,
	MODE_LIMITS = 5, MODE_VSPEEDS = 6, MODE_SCREEN = 7, MODE_ENGINE_MENU = 8, MODE_ENGINE_SPEED = 9, MODE_ENGINE_SENSORS = 10 };

// What the knob's button did this frame (see buttonEvent() in UserInput.ino)
enum ButtonEvent {
	BUTTON_NONE,
	BUTTON_PUSH,			// let go before LONG_PRESS_MS
	BUTTON_LONG_START,		// held LONG_PRESS_MS (still held)
	BUTTON_LONG_RELEASE,	// let go between LONG_PRESS_MS and LONG_HOLD_MS
	BUTTON_HOLD,			// held LONG_HOLD_MS (still held)
	BUTTON_HOLD_RELEASE,	// let go between LONG_HOLD_MS and FULL_HOLD_MS: the next screen
	BUTTON_FULL_HOLD		// held FULL_HOLD_MS (letting go after it does nothing): full brightness
};

#define FAST_CLICKS			6		// this many clicks between two frames is a quick turn (as the Pi EFIS)

// The pages where a setting is changed and then saved (SpeedsPage.ino, EngineSettings.ino)
enum SpeedsStep { SPEEDS_CHOOSING, SPEEDS_CHANGING, SPEEDS_ASKING };
#define SPEEDS_EDIT_MS		10000	// left alone this long: the old value is put back
#define SPEEDS_SAVED_MS		2000	// SAVED is shown this long

// A coloured band on a gauge, in the units shown (psi, degrees F, rpm)
struct GaugeBand {
	float low, high;
	uint32_t colour;		// 0xRRGGBB
};

// A gauge's scale: its ends, its bands and its red line (NAN for none)
struct GaugeScale {
	float low, high;
	const GaugeBand *bands;
	int bandCount;
	float redLine;
	float tickEvery;		// a tick inside the scale line this often (0: none)
	float labelEvery;		// a longer tick with a number this often (0: none)
	float labelDivisor;		// the number shown is the value over this (RPM in thousands)
	float lowRedLine = NAN;	// a second red line, at a low limit
};

// The engine speed settings (EngineSettings.ino). A limit that is off is NAN
struct EngineSpeed {
	float pulses[2];		// a revolution, RPM 1 and RPM 2 (0: not used)
	int show;				// 0 RPM 1, 1 RPM 2, 2 the higher of the two
	float lowAlarm, lowCaution, greenFrom, highCaution, highAlarm;
	float gaugeBottom, gaugeTop;
};

// One engine annunciation (see collectAnnunciations() in EngineDisplay.ino)
struct Annunciation {
	char text[24];
	uint32_t colour;		// 0xRRGGBB
	bool flash;				// an alarm not yet acknowledged
};
