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

// What the display shows: the EFIS, the engine pages, or on the ground the
// settings (a hold of the knob goes to the next, see UserInput.ino) and the
// pages opened from them
enum DisplayMode { MODE_EFIS = 0, MODE_ENGINE = 1, MODE_COMPASS = 2, MODE_SETTINGS = 3, MODE_INFORMATION = 4,
	MODE_LIMITS = 5, MODE_VSPEEDS = 6, MODE_SCREEN = 7 };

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
};

// One engine annunciation (see collectAnnunciations() in EngineDisplay.ino)
struct Annunciation {
	char text[24];
	uint32_t colour;		// 0xRRGGBB
	bool flash;				// an alarm not yet acknowledged
};
