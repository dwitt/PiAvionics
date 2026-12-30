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

// What the display shows: the EFIS, the HSI, the engine pages, or on the ground the
// settings (a hold of the knob goes to the next, see UserInput.ino) and the
// pages opened from them
enum DisplayMode { MODE_EFIS = 0, MODE_ENGINE = 1, MODE_COMPASS = 2, MODE_SETTINGS = 3, MODE_INFORMATION = 4,
	MODE_LIMITS = 5, MODE_VSPEEDS = 6, MODE_SCREEN = 7, MODE_ENGINE_MENU = 8, MODE_ENGINE_SPEED = 9, MODE_ENGINE_SENSORS = 10,
	MODE_OIL_PRESSURE = 11, MODE_OILP_SENDER = 12, MODE_OILP_POINTS = 13,
	MODE_OIL_TEMPERATURE = 14, MODE_COLD_OIL = 15, MODE_OILT_SENDER = 16, MODE_OILT_POINTS = 17,
	MODE_CYLINDERS = 18, MODE_CYLINDER_LIMITS = 19, MODE_EGT_PROBES = 20, MODE_CHT_PROBES = 21, MODE_LEAN = 22,
	MODE_ELECTRICAL = 23, MODE_VOLTS = 24, MODE_ALTERNATOR = 25, MODE_VOLTS_METER = 26, MODE_AMPS = 27, MODE_AMPS_SENSOR = 28,
	MODE_AMPS_METER = 29, MODE_MAP = 30, MODE_MAP_MATCH = 31,
	MODE_TIMES = 32, MODE_SET_HOURS = 33, MODE_UNITS = 34, MODE_CLOCK = 35, MODE_FUEL = 36,
	MODE_HSI = 37 };

// The screens for flight: not left when the aircraft moves, and one of them is shown at power-up
static inline bool isFlightScreen(DisplayMode mode) {
	return mode == MODE_EFIS || mode == MODE_HSI || mode == MODE_ENGINE;
}

// A number or letter on the HSI's compass, drawn once (HsiPage.ino): a byte a dot
struct HsiLabel {
	int16_t width = 0, height = 0;
	uint8_t *dots = NULL;
};

// What the knob's button did this frame (see buttonEvent() in UserInput.ino)
enum ButtonEvent {
	BUTTON_NONE,
	BUTTON_PUSH,			// let go before LONG_PRESS_MS
	BUTTON_LONG_START,		// held LONG_PRESS_MS (still held)
	BUTTON_LONG_RELEASE,	// let go between LONG_PRESS_MS and TOO_LONG_MS
	BUTTON_TOO_LONG,		// held TOO_LONG_MS (still held): what a long press does is not done
	BUTTON_HOLD_RELEASE,	// let go between CHANGE_SCREEN_MS and FULL_HOLD_MS: the next screen
	BUTTON_FULL_HOLD		// held FULL_HOLD_MS (letting go after it does nothing): full brightness
};

#define FAST_CLICKS			6		// this many clicks between two frames is a quick turn (as the Pi EFIS)

// The pages where a setting is changed and then saved (SpeedsPage.ino, EngineSettings.ino)
enum SpeedsStep { SPEEDS_CHOOSING, SPEEDS_CHANGING, SPEEDS_ASKING };
#define SPEEDS_EDIT_MS		10000	// left alone this long: the old value is put back
#define SPEEDS_SAVED_MS		2000	// SAVED is shown this long
#define SAVE_AGAIN_MS		10000	// a write to the flash that failed is tried again after this long

// A coloured band on a gauge, in the units shown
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

// The oil settings (EngineSettings.ino), in bar and degrees C. A limit that is off is NAN
enum { OILP_VDO_2, OILP_VDO_5, OILP_VDO_10, OILP_CUSTOM };	// the oil pressure senders
enum { OILT_VDO_120, OILT_VDO_150, OILT_CUSTOM };			// the oil temperature senders
struct OilPressure {
	float lowAlarm, lowCaution, highCaution, highAlarm;
	float gaugeBottom, gaugeTop;
	int sender;
};
struct OilTemperature {
	float highCaution, highAlarm;
	float takeoffBelow;		// a caution below this with the RPM above takeoffRpm
	float runningBelow;		// and below this when the engine has run longer than runningMinutes
	float gaugeBottom, gaugeTop;
	float takeoffRpm;
	int runningMinutes;
	int sender;
};

// The cylinders' settings (EngineSettings.ino), in degrees C. A limit that is off is NAN
struct Cylinders {
	float egtHighCaution, egtHighAlarm, chtHighCaution, chtHighAlarm;
	uint8_t egtTc[4], chtTc[4];	// the RDAC's thermocouple input of each probe, 1 to 8 (0: not fitted)
	bool heads;				// one CHT probe on each head: chtTc[0] is the left one, chtTc[1] the right
	bool chtTypeJ;
	float leanRise, leanDrop;
};

// The volts, amps and manifold pressure settings (EngineSettings.ino), in volts, amps and inches of mercury. A limit
// that is off is NAN
struct Electrical {
	float voltsLowAlarm, voltsLowCaution, voltsHighCaution, voltsHighAlarm;
	float voltsTrim;		// added to the volts measured
	float alternatorBelow;	// a caution below this with the RPM above alternatorRpm
	float alternatorRpm;
	float ampsLowAlarm, ampsLowCaution, ampsHighCaution, ampsHighAlarm;	// (the low ones only with the engine running)
	int ampsZero;			// the sensor's number at 0 amps (0: not set)
	float ampsPerCount;		// negative with the sensor reversed (0: not set)
	float mapHighCaution, mapHighAlarm;
	float mapBottom, mapTop;	// the gauge
	float mapTrim;			// added to the pressure measured
};

// The units the engine pages show (EngineSettings.ino). The settings are kept, and the engine worked out, in degrees C,
// bar and inches of mercury whatever is shown
struct Units {
	bool fahrenheit, bar, hpa;
};

// The fuel senders (EngineSettings.ino), in US gallons
#define FUEL_NOT_SET	0xFFFF
struct Fuel {
	int input;				// the RDAC's fuel level input, 1 or 2 (0: no sender)
	float tank;
	int empty, full;		// the sender's number with the tank empty and full (FUEL_NOT_SET)
	float pulsesPerGallon;	// of the flow sender (0: none)
};

// Where the cylinder bars are across the page (barPlaces(), EngineDisplay.ino)
struct BarPlaces {
	int egtX[4], chtX[4];	// the left sides
	int egtWidth, chtWidth;
	int chts;				// 4, or 2 with one for each head
};

// A bars' scale in the units shown: its bottom and its red line (barScale(), EngineDisplay.ino)
struct BarScale {
	float low, red;
};

struct Engine;			// (EngineData.ino)

// A custom sender's points, in the order of their resistance
#define CURVE_POINTS	5
struct CurvePoint {
	float ohms, value;
};
struct SenderCurve {
	CurvePoint points[CURVE_POINTS];
	bool good;				// they make a curve: the reading rises or falls all the way
};

// The engine settings' pages (EngineSettings.ino): a setting
enum FieldKind { KIND_PULSES, KIND_CHOICE, KIND_RPM, KIND_MINUTES, KIND_PSI, KIND_TEMP, KIND_OHMS,
	KIND_TC, KIND_DEGREES,	// a thermocouple input, and a difference of temperature
	KIND_VOLTS, KIND_AMPS, KIND_HALF_INHG, KIND_INHG,	// in 0.1 V, 1 A, 0.5 inHg and 1 inHg
	KIND_HALF_HOURS, KIND_GALLONS, KIND_PULSES_GALLON,	// the UTC offset, in 0.1 US gallons, and in 10 pulses a gallon
	KIND_VOLTS_TRIM, KIND_AMPS_ZERO, KIND_FUEL_NUMBER, KIND_AMPS_SCALE, KIND_MAP_TRIM,	// the calibrations
	KIND_MATCH_AIR, KIND_MAP_NOW, KIND_AIR_NOW };	// rows that are no settings: MATCH THEM, and two readings
enum FieldOff { NEVER_OFF, OFF_BELOW, OFF_ABOVE };		// past which end of its values it is off
struct SettingField {
	const char *name;
	uint8_t byte;			// where it is in the group's bytes
	uint8_t kind, off;
	int lowest, highest;	// in the units of its knob clicks
	uint32_t mark;			// the coloured mark before the name (0: none)
	const char *unit;		// shown after the value
	const char *const *choices;
	int step;				// a knob click changes it this much (0: 1)
	const char *longName;	// where the page does not say what it is of (NULL: name)
};
// a row that opens another page
struct PageLink {
	const char *name;
	DisplayMode mode;
};
// what the page shows under READING NOW
enum PageReading { READ_NOTHING, READ_RPM, READ_OILP, READ_OILP_OHMS, READ_OILT, READ_OILT_OHMS, READ_COLD, READ_CYLINDERS, READ_PROBES,
	READ_VOLTS, READ_ALTERNATOR, READ_AMPS, READ_AMPS_SENSOR, READ_MAP, READ_MAP_TRIM,
	READ_TIMES, READ_CLOCK, READ_FUEL };
struct SettingPage {
	DisplayMode mode, back;
	uint8_t group;
	const char *title, *subtitle;
	const SettingField *fields;
	uint8_t fieldCount;
	bool points;			// two settings a row: a resistance and its reading
	uint8_t linksAt;		// the row of the first link
	PageLink links[4];
	uint8_t reading;
	int top, hintY;			// the middle of the first row, and of the hint
};
// a group of settings the displays share
struct SettingGroup {
	uint8_t number, length;
	uint8_t *bytes;			// the ones in use
	bool (*good)(const uint8_t *);
	void (*use)();			// put the bytes in use
	const char *name, *key;	// key: in the flash
};

// One engine annunciation (see collectAnnunciations() in EngineDisplay.ino)
struct Annunciation {
	char text[24];
	uint32_t colour;		// 0xRRGGBB
	bool flash;				// an alarm not yet acknowledged
};
