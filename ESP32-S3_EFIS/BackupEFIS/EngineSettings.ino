/*****************************************************************************
 * EngineSettings.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The engine settings: the menu ENGINE (from Settings.ino) and the pages
 * opened from it, on the ground only: engine speed, oil pressure, oil
 * temperature and the cylinders. The electrical and times pages are still to
 * be built (grey in the menu).
 *
 * They are groups of the settings the displays share (Speeds.ino,
 * SettingsShare.h; EFIS/speeds_can.py has the same layouts), so they can be
 * changed here or on the Pi and each follows the other. Until somebody has set
 * a group its built-in values are used, and never sent. Two-byte numbers are
 * little endian; a pressure is in 0.01 bar and a temperature in 0.5 C, signed,
 * SETTING_OFF for off.
 *    Group 1, engine speed (12 bytes)
 *       0-1   RPM 1 pulses a revolution, in halves (1 to 400: 0.5 to 200)
 *       2-3   RPM 2 the same, 0 for not used
 *       4     show RPM 1 (0), RPM 2 (1) or the higher of the two (2)
 *       5-9   low alarm, low caution, green from, high caution, high alarm,
 *             in 50 RPM (0 to 120: 0 to 6000), 255 for off
 *       10-11 the gauge's bottom and top, in 50 RPM
 *    Group 2, oil pressure (13 bytes)
 *       0-7   low alarm, low caution, high caution, high alarm
 *       8-11  the gauge's bottom and top
 *       12    the sender: VDO 2 bar (0), 5 bar (1), 10 bar (2), custom (3)
 *    Group 3, the cylinders (20 bytes)
 *       0-7   EGT high caution, high alarm, CHT high caution, high alarm
 *       8-11  the thermocouple input of EGT 1 to 4 (1 to 8, 0 for no probe)
 *       12    CHT probes: one a head (0), two a head (1)
 *       13-16 the input of CHT 1 to 4. With one a head: the left, the right,
 *             and two that are not used
 *       17    the CHT probes are type K (0) or J (1)
 *       18-19 lean mode: an EGT has peaked when it has risen this much and
 *             then fallen this much, in 0.5 C
 *       No input has two probes: one given to a probe that another has goes to
 *       it, and the other takes the first one's (setField())
 *    Group 12, oil temperature (15 bytes)
 *       0-3   high caution, high alarm
 *       4-5   too cold for take-off below this, with the RPM above byte 12
 *       6-7   too cold below this once the engine has run for byte 13
 *       8-11  the gauge's bottom and top
 *       12-13 RPM (in 50), minutes
 *       14    the sender: VDO 120 C (0), VDO 150 C (1), custom (2)
 *    Groups 13 and 14, the points of a custom oil pressure and oil temperature
 *    sender (20 bytes): five times the resistance in 0.1 ohm and the pressure
 *    or temperature. They can be in any order; points that make no curve (not
 *    rising or falling all the way) can be saved, but give no reading.
 *
 * Each page is a table of its settings (PAGES), and one set of functions does
 * the knob and the drawing for all of them. The knob is as on the speeds'
 * pages (SpeedsPage.ino): choose, push, turn, push, and SAVE or UNDO. A limit
 * cannot pass the next one; turned past the end it is OFF. A quick turn takes
 * bigger steps on the settings with many. A point has two numbers: a push goes
 * from the resistance to the reading, and the next one asks.
 *****************************************************************************/

#define ENGINE_SPEED_BYTES	12
#define OIL_PRESSURE_BYTES	13
#define OIL_TEMPERATURE_BYTES	15
#define POINTS_BYTES		(4 * CURVE_POINTS)
#define ENGINE_RPM_UNIT		50			// RPM a click, and a count in the group's bytes
#define ENGINE_RPM_TOP		120			// 6000 RPM
#define ENGINE_LIMIT_OFF	255
#define SETTING_OFF			0x7FFF		// a pressure or temperature that is off
#define ENGINE_GAUGE_SPAN	20			// the gauge covers at least 1000 RPM
#define ENGINE_PULSES_TOP	400			// 200 a revolution
#define OILP_LOWEST			7			// 1 psi, in 0.01 bar
#define OILP_HIGHEST		1034		// 150 psi
#define OILP_GAUGE_SPAN		137			// 20 psi
#define OILT_LOWEST			-36			// 0 F, in 0.5 C
#define OILT_HIGHEST		353			// 350 F
#define OILT_GAUGE_SPAN		55			// 50 F
#define TAKEOFF_RPM_LOWEST	10			// 500 RPM
#define RUNNING_MINUTES_TOP	60
#define CYLINDER_BYTES		20
#define EGT_HIGHEST			1964		// 1800 F, in 0.5 C
#define CHT_HIGHEST			631			// 600 F
#define TC_INPUTS			8
#define LEAN_LOWEST			6			// 5 F, in 0.5 C
#define LEAN_HIGHEST		33			// 30 F
#define OHMS_HIGHEST		50000		// 5000 ohm, in 0.1 ohm
#define ENGINE_HALF_WIDTH	165
#define SENSORS_HALF_WIDTH	170
#define PROBES_HALF_WIDTH	185
#define ENGINE_DIFFER_ROWS	10			// the settings two displays differ in, on their page
#define ENGINE_NOT_BUILT_COLOUR	0x606060
#define MARK_INDENT			1			// no coloured mark, but the name in line with those that have one

const char *const SHOW_NAMES[] = { "RPM 1", "RPM 2", "HIGHEST" };
const char *const OILP_SENDER_NAMES[] = { "VDO 2 BAR", "VDO 5 BAR", "VDO 10 BAR", "CUSTOM" };
const char *const OILT_SENDER_NAMES[] = { "VDO 120 C", "VDO 150 C", "CUSTOM" };

const char *const CHT_PROBES_NAMES[] = { "1 PER HEAD", "2 PER HEAD" };
const char *const CHT_TYPE_NAMES[] = { "TYPE K", "TYPE J" };

// The settings of each page, in the order shown: name, byte, kind, off, lowest, highest (as shown), mark, unit, choices, step, long name
const SettingField SPEED_FIELDS[] = {
	{ "HIGH ALARM", 9, KIND_RPM, OFF_ABOVE, 1, ENGINE_RPM_TOP, GAUGE_RED_COLOUR },
	{ "HIGH CAUTION", 8, KIND_RPM, OFF_ABOVE, 1, ENGINE_RPM_TOP, GAUGE_YELLOW_COLOUR },
	{ "GREEN FROM", 7, KIND_RPM, OFF_BELOW, 0, ENGINE_RPM_TOP, SPEED_GREEN_COLOUR },
	{ "LOW CAUTION", 6, KIND_RPM, OFF_BELOW, 1, ENGINE_RPM_TOP, GAUGE_YELLOW_COLOUR },
	{ "LOW ALARM", 5, KIND_RPM, OFF_BELOW, 1, ENGINE_RPM_TOP, GAUGE_RED_COLOUR },
};
const SettingField SENSOR_FIELDS[] = {
	{ "RPM 1 PULSES/REV", 0, KIND_PULSES, NEVER_OFF, 1, ENGINE_PULSES_TOP },
	{ "RPM 2 PULSES/REV", 2, KIND_PULSES, OFF_BELOW, 1, ENGINE_PULSES_TOP },
	{ "SHOW", 4, KIND_CHOICE, NEVER_OFF, 0, 2, 0, "", SHOW_NAMES },
	{ "GAUGE TOP", 11, KIND_RPM, NEVER_OFF, 0, ENGINE_RPM_TOP },
	{ "GAUGE BOTTOM", 10, KIND_RPM, NEVER_OFF, 0, ENGINE_RPM_TOP },
};
const SettingField OILP_FIELDS[] = {
	{ "HIGH ALARM", 6, KIND_PSI, OFF_ABOVE, 1, 150, GAUGE_RED_COLOUR },
	{ "HIGH CAUTION", 4, KIND_PSI, OFF_ABOVE, 1, 150, GAUGE_YELLOW_COLOUR },
	{ "LOW CAUTION", 2, KIND_PSI, OFF_BELOW, 1, 150, GAUGE_YELLOW_COLOUR },
	{ "LOW ALARM", 0, KIND_PSI, OFF_BELOW, 1, 150, GAUGE_RED_COLOUR },
};
const SettingField OILP_SENDER_FIELDS[] = {
	{ "SENDER", 12, KIND_CHOICE, NEVER_OFF, 0, 3, 0, "", OILP_SENDER_NAMES },
	{ "GAUGE TOP", 10, KIND_PSI, NEVER_OFF, 0, 150 },
	{ "GAUGE BOTTOM", 8, KIND_PSI, NEVER_OFF, 0, 150 },
};
const SettingField OILT_FIELDS[] = {
	{ "HIGH ALARM", 2, KIND_TEMP, OFF_ABOVE, 0, 350, GAUGE_RED_COLOUR },
	{ "HIGH CAUTION", 0, KIND_TEMP, OFF_ABOVE, 0, 350, GAUGE_YELLOW_COLOUR },
};
const SettingField COLD_FIELDS[] = {
	{ "TAKE-OFF BELOW", 4, KIND_TEMP, OFF_BELOW, 0, 350, GAUGE_YELLOW_COLOUR, " F" },
	{ "WITH RPM ABOVE", 12, KIND_RPM, NEVER_OFF, TAKEOFF_RPM_LOWEST, ENGINE_RPM_TOP, MARK_INDENT },
	{ "RUNNING BELOW", 6, KIND_TEMP, OFF_BELOW, 0, 350, GAUGE_YELLOW_COLOUR, " F" },
	{ "LONGER THAN", 13, KIND_MINUTES, NEVER_OFF, 1, RUNNING_MINUTES_TOP, MARK_INDENT, " MIN" },
};
const SettingField OILT_SENDER_FIELDS[] = {
	{ "SENDER", 14, KIND_CHOICE, NEVER_OFF, 0, 2, 0, "", OILT_SENDER_NAMES },
	{ "GAUGE TOP", 10, KIND_TEMP, NEVER_OFF, 0, 350 },
	{ "GAUGE BOTTOM", 8, KIND_TEMP, NEVER_OFF, 0, 350 },
};
const SettingField CYLINDER_LIMIT_FIELDS[] = {
	{ "EGT HIGH ALARM", 2, KIND_TEMP, OFF_ABOVE, 0, 1800, GAUGE_RED_COLOUR, "", NULL, 10 },
	{ "EGT HIGH CAUTION", 0, KIND_TEMP, OFF_ABOVE, 0, 1800, GAUGE_YELLOW_COLOUR, "", NULL, 10 },
	{ "CHT HIGH ALARM", 6, KIND_TEMP, OFF_ABOVE, 0, 600, GAUGE_RED_COLOUR, "", NULL, 5 },
	{ "CHT HIGH CAUTION", 4, KIND_TEMP, OFF_ABOVE, 0, 600, GAUGE_YELLOW_COLOUR, "", NULL, 5 },
};
const SettingField EGT_PROBE_FIELDS[] = {
	{ "1  BACK LEFT", 8, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "EGT 1" },
	{ "2  FRONT LEFT", 9, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "EGT 2" },
	{ "3  BACK RIGHT", 10, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "EGT 3" },
	{ "4  FRONT RIGHT", 11, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "EGT 4" },
};
const SettingField CHT_PROBE_FIELDS[] = {
	{ "PROBES", 12, KIND_CHOICE, NEVER_OFF, 0, 1, 0, "", CHT_PROBES_NAMES, 0, "CHT PROBES" },
	{ "PROBE TYPE", 17, KIND_CHOICE, NEVER_OFF, 0, 1, 0, "", CHT_TYPE_NAMES, 0, "CHT" },
	{ "1  BACK LEFT", 13, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "CHT 1" },
	{ "2  FRONT LEFT", 14, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "CHT 2" },
	{ "3  BACK RIGHT", 15, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "CHT 3" },
	{ "4  FRONT RIGHT", 16, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "CHT 4" },
};
// the same with one CHT probe on each head (pageFields())
const SettingField CHT_HEAD_FIELDS[] = {
	CHT_PROBE_FIELDS[0], CHT_PROBE_FIELDS[1],
	{ "LEFT  (1, 2)", 13, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "CHT LEFT" },
	{ "RIGHT  (3, 4)", 14, KIND_TC, OFF_BELOW, 1, TC_INPUTS, 0, "", NULL, 0, "CHT RIGHT" },
};
const SettingField LEAN_FIELDS[] = {
	{ "EGT RISES AT LEAST", 18, KIND_DEGREES, NEVER_OFF, 5, 30, 0, " F" },
	{ "THEN DROPS", 19, KIND_DEGREES, NEVER_OFF, 5, 30, 0, " F" },
};
const SettingField OILP_POINT_FIELDS[] = {
	{ "POINT 1", 0, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 2, KIND_PSI, NEVER_OFF, 0, 150, 0, " PSI" },
	{ "POINT 2", 4, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 6, KIND_PSI, NEVER_OFF, 0, 150, 0, " PSI" },
	{ "POINT 3", 8, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 10, KIND_PSI, NEVER_OFF, 0, 150, 0, " PSI" },
	{ "POINT 4", 12, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 14, KIND_PSI, NEVER_OFF, 0, 150, 0, " PSI" },
	{ "POINT 5", 16, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 18, KIND_PSI, NEVER_OFF, 0, 150, 0, " PSI" },
};
const SettingField OILT_POINT_FIELDS[] = {
	{ "POINT 1", 0, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 2, KIND_TEMP, NEVER_OFF, 0, 350, 0, " F" },
	{ "POINT 2", 4, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 6, KIND_TEMP, NEVER_OFF, 0, 350, 0, " F" },
	{ "POINT 3", 8, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 10, KIND_TEMP, NEVER_OFF, 0, 350, 0, " F" },
	{ "POINT 4", 12, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 14, KIND_TEMP, NEVER_OFF, 0, 350, 0, " F" },
	{ "POINT 5", 16, KIND_OHMS, NEVER_OFF, 1, OHMS_HIGHEST, 0, " OHM" }, { "", 18, KIND_TEMP, NEVER_OFF, 0, 350, 0, " F" },
};

// The built-in settings (Protocol/engine_conversions.yaml)
static uint8_t engineSpeedBytes[ENGINE_SPEED_BYTES] = { 12, 0, 0, 0, 0, ENGINE_LIMIT_OFF, ENGINE_LIMIT_OFF, 16, 76, 80, 0, 88 };	// 6 pulses, RPM 2 off, green from 800, 3800, 4000, gauge 0 to 4400
#define TWO_BYTES(v)	(uint8_t)((v) & 0xFF), (uint8_t)((v) >> 8)
static uint8_t oilPressureBytes[OIL_PRESSURE_BYTES] = { TWO_BYTES(69), TWO_BYTES(138), TWO_BYTES(SETTING_OFF), TWO_BYTES(SETTING_OFF),	// 10 and 20 psi
	TWO_BYTES(0), TWO_BYTES(552), 1 };											// gauge 0 to 80 psi, VDO 5 bar
static uint8_t oilTemperatureBytes[OIL_TEMPERATURE_BYTES] = { TWO_BYTES(220), TWO_BYTES(231), TWO_BYTES(53), TWO_BYTES(142),	// 230, 240, 80 and 160 F
	TWO_BYTES(76), TWO_BYTES(253), 50, 10, 1 };									// gauge 100 to 260 F, 2500 RPM, 10 minutes, VDO 150 C
static uint8_t cylinderBytes[CYLINDER_BYTES] = { TWO_BYTES(SETTING_OFF), TWO_BYTES(1520), TWO_BYTES(431), TWO_BYTES(464),	// EGT 1400 F, CHT 420 and 450 F
	1, 2, 3, 4, 1, 5, 6, 7, 8, 0, 10, 17 };											// EGT on TC 1 to 4, two CHT a head on TC 5 to 8, type K, 9 and 15 F
static uint8_t oilPPointsBytes[POINTS_BYTES] = { TWO_BYTES(106), TWO_BYTES(0), TWO_BYTES(603), TWO_BYTES(138), TWO_BYTES(1085), TWO_BYTES(276),
	TWO_BYTES(1553), TWO_BYTES(414), TWO_BYTES(1825), TWO_BYTES(496) };			// the VDO 5 bar curve: 0, 20, 40, 60, 72 psi
static uint8_t oilTPointsBytes[POINTS_BYTES] = { TWO_BYTES(4815), TWO_BYTES(80), TWO_BYTES(2212), TWO_BYTES(120), TWO_BYTES(1121), TWO_BYTES(160),
	TWO_BYTES(365), TWO_BYTES(240), TWO_BYTES(186), TWO_BYTES(300) };			// the VDO 150 C curve: 104, 140, 176, 248, 302 F

#define FIELDS(f)	f, (uint8_t)(sizeof(f) / sizeof(f[0]))
// The pages. A page's links to others come before the row of its number (linksAt)
const SettingPage PAGES[] = {
	{ MODE_ENGINE_SPEED, MODE_ENGINE_MENU, GROUP_ENGINE_SPEED, "ENGINE SPEED, RPM", NULL, FIELDS(SPEED_FIELDS), false,
		5, { { "SENSORS AND GAUGE", MODE_ENGINE_SENSORS } }, READ_NOTHING, 112, 390 },
	{ MODE_ENGINE_SENSORS, MODE_ENGINE_SPEED, GROUP_ENGINE_SPEED, "SENSORS AND GAUGE", NULL, FIELDS(SENSOR_FIELDS), false,
		5, {}, READ_RPM, 122, 416 },
	{ MODE_OIL_PRESSURE, MODE_ENGINE_MENU, GROUP_OIL_PRESSURE, "OIL PRESSURE, PSI", NULL, FIELDS(OILP_FIELDS), false,
		4, { { "SENDER AND GAUGE", MODE_OILP_SENDER } }, READ_OILP, 112, 352 },
	{ MODE_OILP_SENDER, MODE_OIL_PRESSURE, GROUP_OIL_PRESSURE, "OIL PRESSURE", NULL, FIELDS(OILP_SENDER_FIELDS), false,
		1, { { "CUSTOM POINTS", MODE_OILP_POINTS } }, READ_OILP_OHMS, 112, 352 },
	{ MODE_OILP_POINTS, MODE_OILP_SENDER, GROUP_OILP_POINTS, "PRESSURE POINTS", NULL, FIELDS(OILP_POINT_FIELDS), true,
		5, {}, READ_OILP_OHMS, 112, 352 },
	{ MODE_OIL_TEMPERATURE, MODE_ENGINE_MENU, GROUP_OIL_TEMPERATURE, "OIL TEMPERATURE, F", NULL, FIELDS(OILT_FIELDS), false,
		2, { { "COLD OIL", MODE_COLD_OIL }, { "SENDER AND GAUGE", MODE_OILT_SENDER } }, READ_OILT, 112, 352 },
	{ MODE_COLD_OIL, MODE_OIL_TEMPERATURE, GROUP_OIL_TEMPERATURE, "COLD OIL", "CAUTION, OIL TOO COLD FOR", FIELDS(COLD_FIELDS), false,
		4, {}, READ_COLD, 150, 352 },
	{ MODE_OILT_SENDER, MODE_OIL_TEMPERATURE, GROUP_OIL_TEMPERATURE, "OIL TEMPERATURE", NULL, FIELDS(OILT_SENDER_FIELDS), false,
		1, { { "CUSTOM POINTS", MODE_OILT_POINTS } }, READ_OILT_OHMS, 112, 352 },
	{ MODE_OILT_POINTS, MODE_OILT_SENDER, GROUP_OILT_POINTS, "TEMPERATURE POINTS", NULL, FIELDS(OILT_POINT_FIELDS), true,
		5, {}, READ_OILT_OHMS, 112, 352 },
	{ MODE_CYLINDERS, MODE_ENGINE_MENU, GROUP_CYLINDERS, "CYLINDERS", NULL, CYLINDER_LIMIT_FIELDS, 0, false,	// (only links)
		0, { { "LIMITS", MODE_CYLINDER_LIMITS }, { "EGT PROBES", MODE_EGT_PROBES }, { "CHT PROBES", MODE_CHT_PROBES }, { "LEAN MODE", MODE_LEAN } },
		READ_NOTHING, 112, 352 },
	{ MODE_CYLINDER_LIMITS, MODE_CYLINDERS, GROUP_CYLINDERS, "CYLINDER LIMITS, F", NULL, FIELDS(CYLINDER_LIMIT_FIELDS), false,
		4, {}, READ_CYLINDERS, 112, 352 },
	{ MODE_EGT_PROBES, MODE_CYLINDERS, GROUP_CYLINDERS, "EGT PROBES", NULL, FIELDS(EGT_PROBE_FIELDS), false,
		4, {}, READ_PROBES, 112, 340 },
	{ MODE_CHT_PROBES, MODE_CYLINDERS, GROUP_CYLINDERS, "CHT PROBES", NULL, FIELDS(CHT_PROBE_FIELDS), false,
		6, {}, READ_PROBES, 112, 392 },
	{ MODE_LEAN, MODE_CYLINDERS, GROUP_CYLINDERS, "LEAN MODE", "AN EGT HAS PEAKED WHEN IT", FIELDS(LEAN_FIELDS), false,
		2, {}, READ_NOTHING, 150, 352 },
};

// The groups (Speeds.ino keeps, sends and announces them)
const SettingGroup SETTING_GROUPS[] = {
	{ GROUP_ENGINE_SPEED, ENGINE_SPEED_BYTES, engineSpeedBytes, engineSpeedGood, useEngineSpeed, "ENGINE SPEED", "grpEngSpeed" },
	{ GROUP_OIL_PRESSURE, OIL_PRESSURE_BYTES, oilPressureBytes, oilPressureGood, useOilPressure, "OIL PRESSURE", "grpOilPress" },
	{ GROUP_OIL_TEMPERATURE, OIL_TEMPERATURE_BYTES, oilTemperatureBytes, oilTemperatureGood, useOilTemperature, "OIL TEMPERATURE", "grpOilTemp" },
	{ GROUP_OILP_POINTS, POINTS_BYTES, oilPPointsBytes, oilPPointsGood, useOilPPoints, "PRESSURE POINTS", "grpOilPPoints" },
	{ GROUP_OILT_POINTS, POINTS_BYTES, oilTPointsBytes, oilTPointsGood, useOilTPoints, "TEMPERATURE POINTS", "grpOilTPoints" },
	{ GROUP_CYLINDERS, CYLINDER_BYTES, cylinderBytes, cylindersGood, useCylinders, "CYLINDERS", "grpCylinders" },
};

static int engineMenuRow = 0;
static int engineStep = SPEEDS_CHOOSING;	// (the steps of SpeedsPage.ino)
static int engineRow = 0;					// the row chosen on the page
static int engineColumn = 0;				// of a point: the resistance (0) or the reading (1) is being changed
static int engineValues[2];					// the setting being changed (fieldAt()), of a point both
static bool engineUndo = false;
static uint32_t engineTime = 0;				// the last turn or push
static uint32_t engineSavedAt = 0;
static int engineDifferRow = 0;
static bool engineDifferHeld = false;

/*****************************************************************************
 * The settings in the groups' bytes. A setting is a whole number as it is
 * shown: half pulses, the choice, 50 RPM, minutes, psi, degrees F, 0.1 ohm or
 * a thermocouple input.
 * One that is off is one less than its lowest or one more than its highest
 * (field.off), so that it is at the end of the knob's turn. A pressure or
 * temperature in whole psi or F comes back the same from its 0.01 bar or 0.5 C.
 *****************************************************************************/
int psiFrom(int v) { return lroundf(v * 0.145038f); }
int psiTo(int psi) { return lroundf(psi / 0.145038f); }
int degreesFFrom(int v) { return lroundf(v * 0.9f + 32); }
int degreesFTo(int f) { return lroundf((f - 32) / 0.9f); }

int offValue(const SettingField &f) {
	return f.off == OFF_BELOW ? f.lowest - 1 : f.highest + 1;
}
bool fieldOff(const SettingField &f, int value) {
	return f.off != NEVER_OFF && value == offValue(f);
}

int fieldAt(const uint8_t *b, const SettingField &f) {
	int i = f.byte;
	int two = int16At(b, i);
	switch (f.kind) {
		case KIND_PULSES: return (uint16_t)two;						// (0, one less than the lowest, is off)
		case KIND_OHMS: return (uint16_t)two;
		case KIND_PSI: return two == SETTING_OFF ? offValue(f) : psiFrom(two);
		case KIND_TEMP: return two == SETTING_OFF ? offValue(f) : degreesFFrom(two);
		case KIND_DEGREES: return lroundf(b[i] * 0.9f);
		case KIND_RPM: return b[i] == ENGINE_LIMIT_OFF ? offValue(f) : b[i];
		default: return b[i];
	}
}

// The other probe that has this thermocouple input: its byte, or -1
int inputUsedBy(const uint8_t *b, int input, int byte) {
	for (int i = 8; i <= 16; i++) {
		if (i != 12 && i != byte && input != 0 && b[i] == input) return i;
	}
	return -1;
}

void setField(uint8_t *b, const SettingField &f, int value) {
	int i = f.byte;
	bool off = fieldOff(f, value);
	int two = value;
	switch (f.kind) {
		case KIND_PSI: two = off ? SETTING_OFF : psiTo(value); break;
		case KIND_TEMP: two = off ? SETTING_OFF : degreesFTo(value); break;
		case KIND_PULSES: case KIND_OHMS: break;
		case KIND_DEGREES:
			b[i] = lroundf(value / 0.9f);
			return;
		case KIND_TC: {
			int other = inputUsedBy(b, value, i);		// (they trade places)
			if (other >= 0) b[other] = b[i];
			b[i] = value;
			return;
		}
		default:
			b[i] = off ? ENGINE_LIMIT_OFF : value;
			return;
	}
	b[i] = two & 0xFF;
	b[i + 1] = two >> 8;
}

void fieldText(char *text, int size, const SettingField &f, int value) {
	const char *unit = f.unit ? f.unit : "";
	if (fieldOff(f, value)) {
		snprintf(text, size, "OFF");
	} else if (f.kind == KIND_CHOICE) {
		snprintf(text, size, "%s", f.choices[value]);
	} else if (f.kind == KIND_PULSES) {
		snprintf(text, size, value % 2 ? "%d.5" : "%d", value / 2);
	} else if (f.kind == KIND_TC) {
		snprintf(text, size, "TC %d", value);
	} else if (f.kind == KIND_OHMS) {
		if (value % 10) snprintf(text, size, "%d.%d%s", value / 10, value % 10, unit);
		else snprintf(text, size, "%d%s", value / 10, unit);
	} else {
		snprintf(text, size, "%d%s", f.kind == KIND_RPM ? value * ENGINE_RPM_UNIT : value, unit);
	}
}

/*****************************************************************************
 * The checks (as aircraft_settings.py)
 *****************************************************************************/
// The limits that are on are in order, each above the one before; the green
// may start at the low caution
bool engineSpeedGood(const uint8_t *b) {
	int pulses1 = (uint16_t)int16At(b, 0), pulses2 = (uint16_t)int16At(b, 2);
	if (pulses1 < 1 || pulses1 > ENGINE_PULSES_TOP || pulses2 > ENGINE_PULSES_TOP) return false;
	if (b[4] > 2 || (b[4] == 1 && pulses2 == 0)) return false;		// (RPM 2 cannot be shown when it is not used)
	int before = -1;
	for (int i = 5; i <= 9; i++) {
		int value = b[i];
		if (value == ENGINE_LIMIT_OFF) continue;
		if (value > ENGINE_RPM_TOP || (value == 0 && i != 7)) return false;
		if (i == 7 ? value < before : value <= before) return false;
		before = value;
	}
	return b[11] <= ENGINE_RPM_TOP && b[10] + ENGINE_GAUGE_SPAN <= b[11];
}

bool oilPressureGood(const uint8_t *b) {
	int before = 0;
	for (int i = 0; i < 8; i += 2) {
		int value = int16At(b, i);
		if (value == SETTING_OFF) continue;
		if (value < OILP_LOWEST || value > OILP_HIGHEST || value <= before) return false;
		before = value;
	}
	int bottom = int16At(b, 8), top = int16At(b, 10);
	return bottom >= 0 && top <= OILP_HIGHEST && bottom + OILP_GAUGE_SPAN <= top && b[12] <= OILP_CUSTOM;
}

// The cold limits are below the high ones
bool oilTemperatureGood(const uint8_t *b) {
	for (int i = 0; i < 12; i += 2) {
		int value = int16At(b, i);
		if (value == SETTING_OFF && i < 8) continue;
		if (value < OILT_LOWEST || value > OILT_HIGHEST) return false;
	}
	int caution = int16At(b, 0), alarm = int16At(b, 2);
	if (alarm != SETTING_OFF && caution != SETTING_OFF && caution >= alarm) return false;
	int high = min(caution, alarm);			// (off is above them all)
	for (int i = 4; i < 8; i += 2) {
		int cold = int16At(b, i);
		if (cold != SETTING_OFF && cold >= high) return false;
	}
	if (int16At(b, 8) + OILT_GAUGE_SPAN > int16At(b, 10)) return false;
	return b[12] >= TAKEOFF_RPM_LOWEST && b[12] <= ENGINE_RPM_TOP && b[13] >= 1 && b[13] <= RUNNING_MINUTES_TOP && b[14] <= OILT_CUSTOM;
}

bool pointsGood(const uint8_t *b, int lowest, int highest) {
	for (int i = 0; i < CURVE_POINTS; i++) {
		int ohms = (uint16_t)int16At(b, 4 * i), value = int16At(b, 4 * i + 2);
		if (ohms < 1 || ohms > OHMS_HIGHEST || value < lowest || value > highest) return false;
	}
	return true;
}
bool cylindersGood(const uint8_t *b) {
	for (int i = 0; i < 8; i += 4) {
		int caution = int16At(b, i), alarm = int16At(b, i + 2), highest = i == 0 ? EGT_HIGHEST : CHT_HIGHEST;
		if (caution != SETTING_OFF && (caution < OILT_LOWEST || caution > highest)) return false;
		if (alarm != SETTING_OFF && (alarm < OILT_LOWEST || alarm > highest)) return false;
		if (alarm != SETTING_OFF && caution != SETTING_OFF && caution >= alarm) return false;
	}
	for (int i = 8; i <= 16; i++) {
		if (i != 12 && (b[i] > TC_INPUTS || inputUsedBy(b, b[i], i) >= 0)) return false;
	}
	return b[12] <= 1 && b[17] <= 1 && b[18] >= LEAN_LOWEST && b[18] <= LEAN_HIGHEST && b[19] >= LEAN_LOWEST && b[19] <= LEAN_HIGHEST;
}

bool oilPPointsGood(const uint8_t *b) { return pointsGood(b, 0, OILP_HIGHEST); }
bool oilTPointsGood(const uint8_t *b) { return pointsGood(b, OILT_LOWEST, OILT_HIGHEST); }

/*****************************************************************************
 * Put a group's bytes in use: the limits and senders (EngineData.ino) and the
 * gauges (EngineDisplay.ino)
 *****************************************************************************/
void useEngineSpeed() {
	const uint8_t *b = engineSpeedBytes;
	auto rpm = [&](int i) { return b[i] == ENGINE_LIMIT_OFF ? NAN : b[i] * (float)ENGINE_RPM_UNIT; };
	engineSpeed.pulses[0] = (uint16_t)int16At(b, 0) / 2.0;
	engineSpeed.pulses[1] = (uint16_t)int16At(b, 2) / 2.0;
	engineSpeed.show = b[4];
	engineSpeed.lowAlarm = rpm(5);
	engineSpeed.lowCaution = rpm(6);
	engineSpeed.greenFrom = rpm(7);
	engineSpeed.highCaution = rpm(8);
	engineSpeed.highAlarm = rpm(9);
	engineSpeed.gaugeBottom = rpm(10);
	engineSpeed.gaugeTop = rpm(11);
	setRpmScale();
}

void useOilPressure() {
	const uint8_t *b = oilPressureBytes;
	auto bar = [&](int i) { int v = int16At(b, i); return v == SETTING_OFF ? NAN : v / 100.0f; };
	oilPressure = { bar(0), bar(2), bar(4), bar(6), bar(8), bar(10), b[12] };
	setOilScales();
}

void useOilTemperature() {
	const uint8_t *b = oilTemperatureBytes;
	auto celsius = [&](int i) { int v = int16At(b, i); return v == SETTING_OFF ? NAN : v / 2.0f; };
	oilTemperature = { celsius(0), celsius(2), celsius(4), celsius(6), celsius(8), celsius(10),
		b[12] * (float)ENGINE_RPM_UNIT, b[13], b[14] };
	setOilScales();
}

// With other probes the highest this flight start again
void useCylinders() {
	static uint8_t probes[10];
	const uint8_t *b = cylinderBytes;
	auto celsius = [&](int i) { int v = int16At(b, i); return v == SETTING_OFF ? NAN : v / 2.0f; };
	cylinders = { celsius(0), celsius(2), celsius(4), celsius(6), { b[8], b[9], b[10], b[11] }, { b[13], b[14], b[15], b[16] },
		b[12] == 0, b[17] == 1, b[18] / 2.0f, b[19] / 2.0f };
	if (memcmp(probes, b + 8, sizeof(probes)) != 0) {
		memcpy(probes, b + 8, sizeof(probes));
		resetCylinderExtremes();
	}
}

// The points in the order of their resistance. A curve only if the reading
// then rises, or falls, all the way
void usePoints(const uint8_t *b, float unit, SenderCurve *curve) {
	SenderCurve c;
	for (int i = 0; i < CURVE_POINTS; i++) {
		float ohms = (uint16_t)int16At(b, 4 * i) / 10.0f, value = int16At(b, 4 * i + 2) * unit;
		int j = i;
		for (; j > 0 && c.points[j - 1].ohms > ohms; j--) {
			c.points[j].ohms = c.points[j - 1].ohms;
			c.points[j].value = c.points[j - 1].value;
		}
		c.points[j].ohms = ohms;
		c.points[j].value = value;
	}
	c.good = true;
	bool rises = c.points[1].value > c.points[0].value;
	for (int i = 1; i < CURVE_POINTS; i++) {
		if (c.points[i].ohms == c.points[i - 1].ohms || c.points[i].value == c.points[i - 1].value || (c.points[i].value > c.points[i - 1].value) != rises) c.good = false;
	}
	*curve = c;
}
void useOilPPoints() { usePoints(oilPPointsBytes, 0.01f, &oilPCurve); }
void useOilTPoints() { usePoints(oilTPointsBytes, 0.5f, &oilTCurve); }

// The group with this number, NULL for the speeds' (Speeds.ino)
const SettingGroup *settingGroup(uint8_t number) {
	for (const SettingGroup &g : SETTING_GROUPS) {
		if (g.number == number) return &g;
	}
	return NULL;
}

void useSettings(uint8_t number, const uint8_t *b) {
	const SettingGroup *g = settingGroup(number);
	memcpy(g->bytes, b, g->length);
	g->use();
}

// At start up, before the saved ones are read (loadSpeeds(), Speeds.ino)
void useBuiltInSettings() {
	for (const SettingGroup &g : SETTING_GROUPS) g.use();
}

/*****************************************************************************
 * The pages, found by what the display shows
 *****************************************************************************/
const SettingPage *settingPage(DisplayMode mode) {
	for (const SettingPage &p : PAGES) {
		if (p.mode == mode) return &p;
	}
	return NULL;
}
bool onSettingPage() {
	return settingPage(displayMode) != NULL;
}

int pageLinks(const SettingPage &p) {
	int n = 0;
	while (n < 4 && p.links[n].name != NULL) n++;
	return n;
}
// (the CHT probes have two pages: for one a head, and two)
const SettingField *pageFields(const SettingPage &p) {
	return p.mode == MODE_CHT_PROBES && cylinders.heads ? CHT_HEAD_FIELDS : p.fields;
}
int pageFieldRows(const SettingPage &p) {
	if (p.mode == MODE_CHT_PROBES && cylinders.heads) return sizeof(CHT_HEAD_FIELDS) / sizeof(CHT_HEAD_FIELDS[0]);
	return p.points ? p.fieldCount / 2 : p.fieldCount;
}
// The rows: the settings, the links among them, and BACK
int pageRows(const SettingPage &p) {
	return pageFieldRows(p) + pageLinks(p) + 1;
}
// The link in a row, or NULL
const PageLink *rowLink(const SettingPage &p, int row) {
	int i = row - p.linksAt;
	return i >= 0 && i < pageLinks(p) ? &p.links[i] : NULL;
}
// The setting in a row, of a point the one in a column
const SettingField &rowField(const SettingPage &p, int row, int column) {
	if (row >= p.linksAt) row -= pageLinks(p);
	return pageFields(p)[p.points ? row * 2 + column : max(row, 0)];
}
const char *fieldName(const SettingField &f) {
	return f.longName ? f.longName : f.name;
}
const uint8_t *pageBytes(const SettingPage &p) {
	return settingGroup(p.group)->bytes;
}

// Changed on two displays, on a page or on one reached from it
bool pageDiffers(const SettingPage &p) {
	if (speedsDiffer(p.group)) return true;
	for (int i = 0; i < pageLinks(p); i++) {
		if (pageDiffers(*settingPage(p.links[i].mode))) return true;
	}
	return false;
}
bool engineSettingsDiffer() {
	for (const SettingGroup &g : SETTING_GROUPS) {
		if (speedsDiffer(g.number)) return true;
	}
	return false;
}

// The points are only used, and changed, with the sender on CUSTOM
bool linkOpen(const PageLink &link) {
	if (link.mode == MODE_OILP_POINTS) return oilPressure.sender == OILP_CUSTOM || speedsDiffer(GROUP_OILP_POINTS);
	if (link.mode == MODE_OILT_POINTS) return oilTemperature.sender == OILT_CUSTOM || speedsDiffer(GROUP_OILT_POINTS);
	return true;
}

/*****************************************************************************
 * The menu ENGINE
 *****************************************************************************/
const PageLink ENGINE_MENU[] = {		// (MODE_ENGINE_MENU: not built yet)
	{ "ENGINE SPEED", MODE_ENGINE_SPEED },
	{ "OIL PRESSURE", MODE_OIL_PRESSURE },
	{ "OIL TEMPERATURE", MODE_OIL_TEMPERATURE },
	{ "CYLINDERS", MODE_CYLINDERS },
	{ "VOLTS, AMPS, MAP", MODE_ENGINE_MENU },
	{ "TIMES", MODE_ENGINE_MENU },
	{ "BACK", MODE_SETTINGS },
};
#define ENGINE_MENU_ROWS	7

void engineMenuKnob(int event, int clicks) {
	for (int i = 0; i < abs(clicks); i++) {
		do {
			engineMenuRow = (engineMenuRow + (clicks > 0 ? 1 : ENGINE_MENU_ROWS - 1)) % ENGINE_MENU_ROWS;
		} while (ENGINE_MENU[engineMenuRow].mode == MODE_ENGINE_MENU);
	}
	if (event == BUTTON_PUSH) {
		showScreen(ENGINE_MENU[engineMenuRow].mode);
	}
}

// A row that opens a page: its name, and DIFFER when something there does
void drawLinkRow(int y, int half, const PageLink &link, bool selected, bool open) {
	drawChoiceBox(CENTRE_X - half, y - 18, 2 * half, 36, selected, false);
	textAt(&FreeSans12pt7b, CENTRE_X - half + 14, y + 8, link.name, rgb565(open ? LINE_COLOUR : ENGINE_NOT_BUILT_COLOUR));
	const SettingPage *p = settingPage(link.mode);
	if (p != NULL && pageDiffers(*p)) {
		textAt(&FreeSans12pt7b, CENTRE_X + half - 14 - textAdvance(&FreeSans12pt7b, "DIFFER"), y + 8, "DIFFER", rgb565(CAUTION_COLOUR));
	}
}

void drawBackRow(int y, int half, bool selected) {
	drawChoiceBox(CENTRE_X - half, y - 18, 2 * half, 36, selected, false);
	textMidAt(&FreeSans12pt7b, CENTRE_X, y, "BACK", rgb565(LINE_COLOUR));
}

void drawEngineMenu() {
	drawPageBackground("ENGINE");
	for (int i = 0; i < ENGINE_MENU_ROWS; i++) {
		int y = 116 + i * 40;
		if (i == ENGINE_MENU_ROWS - 1) drawBackRow(y, ENGINE_HALF_WIDTH, i == engineMenuRow);
		else drawLinkRow(y, ENGINE_HALF_WIDTH, ENGINE_MENU[i], i == engineMenuRow, ENGINE_MENU[i].mode != MODE_ENGINE_MENU);
	}
}

/*****************************************************************************
 * A page: the knob
 *****************************************************************************/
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

// The group's bytes with the values being changed in them
void bytesWithChange(const SettingPage &p, uint8_t *b) {
	memcpy(b, pageBytes(p), settingGroup(p.group)->length);
	for (int i = 0; i < (p.points ? 2 : 1); i++) setField(b, rowField(p, engineRow, i), engineValues[i]);
}

// True if the settings are good with "value" in the chosen row
bool engineValueFits(const SettingPage &p, int value) {
	const SettingField &f = rowField(p, engineRow, engineColumn);
	if ((value < f.lowest || value > f.highest) && !fieldOff(f, value)) return false;
	uint8_t b[SHARE_MAX_LENGTH];
	bytesWithChange(p, b);
	setField(b, f, value);
	return settingGroup(p.group)->good(b);
}

// One click: to the next value that fits (OFF can be further along), or stay
void stepEngineValue(const SettingPage &p, int step) {
	const SettingField &f = rowField(p, engineRow, engineColumn);
	int value = engineValues[engineColumn];
	if (f.step > 1) {			// (to the next whole step, whatever it is now)
		value = step > 0 ? value / f.step * f.step : (value + f.step - 1) / f.step * f.step;
		step *= f.step;
	}
	while (true) {
		// (a resistance: 0.1 ohm up to 100 ohm, then 1)
		value += f.kind == KIND_OHMS && value + step >= 1000 ? 10 * step : step;
		if (f.step > 1 && value > f.highest && f.off == OFF_ABOVE) {
			if (step < 0) continue;
			value = offValue(f);
		}
		if ((value < f.lowest || value > f.highest) && !fieldOff(f, value)) return;
		if (engineValueFits(p, value)) {
			engineValues[engineColumn] = value;
			return;
		}
	}
}

// The steps a click makes in a quick turn
int quickSteps(const SettingField &f) {
	return f.step > 1 ? 2 : f.kind == KIND_PULSES || f.kind == KIND_OHMS ? 10 : f.kind == KIND_TEMP || f.kind == KIND_PSI ? 5 : 1;
}

void enginePageKnob(int event, int clicks) {
	const SettingPage &p = *settingPage(displayMode);
	const int rows = pageRows(p);
	if (engineRow >= rows) engineRow = rows - 1;		// (the CHT page got shorter from the Pi)

	// Two sets to choose from
	if (speedsDiffer(p.group)) {
		engineStep = SPEEDS_CHOOSING;
		if (clicks != 0) {
			engineDifferRow = ((engineDifferRow + clicks) % 3 + 3) % 3;
		}
		if (event == BUTTON_LONG_START) {
			engineDifferHeld = engineDifferRow != 2;
		} else if (event == BUTTON_LONG_RELEASE && engineDifferHeld) {
			engineDifferHeld = false;
			if (settingsShare.choose(p.group, engineDifferRow == 1, millis())) {
				useSettings(p.group, settingsShare.find(p.group)->data);
				engineSavedAt = stampFor(true);
			}
		} else if (event == BUTTON_PUSH && engineDifferRow == 2) {
			showScreen(p.back);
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
			for (int i = 0; i < abs(clicks); i++) {
				const PageLink *link;
				do {
					engineRow = (engineRow + (clicks > 0 ? 1 : rows - 1)) % rows;
					link = rowLink(p, engineRow);
				} while (link != NULL && !linkOpen(*link));
			}
		} else if (engineStep == SPEEDS_CHANGING) {
			int steps = abs(clicks) >= FAST_CLICKS ? quickSteps(rowField(p, engineRow, engineColumn)) : 1;
			for (int i = 0; i < abs(clicks) * steps; i++) {
				stepEngineValue(p, clicks > 0 ? 1 : -1);
			}
		} else {
			engineUndo = clicks % 2 != 0 ? !engineUndo : engineUndo;
		}
	}
	if (event != BUTTON_PUSH) {
		return;
	}
	if (engineStep == SPEEDS_CHOOSING) {
		const PageLink *link = rowLink(p, engineRow);
		if (engineRow == rows - 1) {
			showScreen(p.back);
		} else if (link != NULL) {
			showScreen(link->mode);
		} else {
			engineColumn = 0;
			for (int i = 0; i < (p.points ? 2 : 1); i++) engineValues[i] = fieldAt(pageBytes(p), rowField(p, engineRow, i));
			engineStep = SPEEDS_CHANGING;
			engineSavedAt = 0;
		}
	} else if (engineStep == SPEEDS_CHANGING) {
		if (p.points && engineColumn == 0) {
			engineColumn = 1;
			return;
		}
		bool changed = false;
		for (int i = 0; i < (p.points ? 2 : 1); i++) {
			if (engineValues[i] != fieldAt(pageBytes(p), rowField(p, engineRow, i))) changed = true;
		}
		engineUndo = false;
		engineStep = changed ? SPEEDS_ASKING : SPEEDS_CHOOSING;
	} else {
		if (!engineUndo) {
			uint8_t b[SHARE_MAX_LENGTH];
			bytesWithChange(p, b);
			if (settingsShare.edit(p.group, b)) {		// (saved in the flash by speedsService())
				useSettings(p.group, b);
				engineSavedAt = stampFor(true);
			}
		}
		engineStep = SPEEDS_CHOOSING;
	}
}

/*****************************************************************************
 * A page: drawing
 *****************************************************************************/
// An oil reading as the engine page shows it, with the sender's resistance if asked
void oilReadingText(char *text, int size, bool pressure, bool withOhms) {
	bool has = engine.rdac && (pressure ? engine.hasOilP : engine.hasOilT);
	int offScale = pressure ? engine.oilPOffScale : engine.oilTOffScale;
	const char *unit = pressure ? "PSI" : "F";
	char value[16];
	if (!has) snprintf(value, sizeof(value), "--- %s", unit);
	else if (offScale) snprintf(value, sizeof(value), "%s", offScale > 0 ? "HI" : "LO");
	else snprintf(value, sizeof(value), "%d %s", (int)lroundf(pressure ? barToPsi(engine.oilP) : cToF(engine.oilT)), unit);
	if (!withOhms) {
		snprintf(text, size, "%s", value);
		return;
	}
	float ohms = pressure ? senderOhms(rdacOilPRaw, OILP_PULLUP_OHM) : senderOhms(rdacOilTRaw, OILT_PULLUP_OHM);
	if (!engine.rdac || ohms < 0) snprintf(text, size, "--- OHM  =  %s", value);
	else snprintf(text, size, ohms < 100 ? "%.1f OHM  =  %s" : "%.0f OHM  =  %s", ohms, value);
}

// What the page's sensors read now. The RPM with the pulses being turned
void drawReadingNow(const SettingPage &p, int y) {
	char text[2][8], line[48];
	if (p.reading == READ_RPM) {
		for (int i = 0; i < 2; i++) {
			float pulses = engineStep != SPEEDS_CHOOSING && engineRow == i ? engineValues[0] / 2.0 : engineSpeed.pulses[i];
			if (pulses <= 0) {
				snprintf(text[i], sizeof(text[i]), "OFF");
			} else if (!engine.rdac) {
				snprintf(text[i], sizeof(text[i]), "----");
			} else {
				snprintf(text[i], sizeof(text[i]), "%d", (int)min(lroundf(rdacPulses(i) / pulses / 10) * 10, 99990L));
			}
		}
		snprintf(line, sizeof(line), "RPM 1  %s    RPM 2  %s", text[0], text[1]);
	} else if (p.reading == READ_CYLINDERS) {
		int length = 0;
		for (bool cht : { false, true }) {
			int i = hottest(cht);
			if (i < 0) length += snprintf(line + length, sizeof(line) - length, cht ? "    CHT  ---" : "EGT  ---");
			else length += snprintf(line + length, sizeof(line) - length, "%s %s  %d", cht ? "    CHT" : "EGT", cylinderName(cht, i), (int)lroundf(cToF(cht ? engine.cht[i] : engine.egt[i])));
		}
	} else {
		oilReadingText(line, sizeof(line), p.reading == READ_OILP || p.reading == READ_OILP_OHMS,
			p.reading == READ_OILP_OHMS || p.reading == READ_OILT_OHMS);
		if (p.reading == READ_COLD) {
			int length = strlen(line);
			if (engine.rdac && engine.hasRpm) snprintf(line + length, sizeof(line) - length, "     %d RPM", (int)lroundf(engine.rpm / 10) * 10);
			else snprintf(line + length, sizeof(line) - length, "     ---- RPM");
		}
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, y, p.reading == READ_CYLINDERS ? "READING NOW, HOTTEST" : "READING NOW", rgb565(TAPE_TEXT_COLOUR));
	textMidAt(&FreeSans12pt7b, CENTRE_X, y + 24, line, rgb565(LINE_COLOUR));
}

// A probe's reading now, "355 F", with the input being turned
void probeText(char *text, int size, const SettingPage &p, int input) {
	float c = input == 0 || !engine.rdac ? NAN : thermocoupleC(input, p.mode == MODE_CHT_PROBES && cylinders.chtTypeJ);
	if (input == 0) snprintf(text, size, "%s", "");
	else if (isnan(c)) snprintf(text, size, "--- F");
	else snprintf(text, size, "%d F", (int)lroundf(cToF(c)));
}

// The probe that a byte of the cylinders' group is the input of
const char *probeName(int byte) {
	if (byte < 12) return EGT_PROBE_FIELDS[byte - 8].longName;
	return cylinders.heads ? CHT_HEAD_FIELDS[byte - 13 + 2].longName : CHT_PROBE_FIELDS[byte - 13 + 2].longName;
}

// What happens to the probe that has the input being chosen, if one that is used has it
bool tradeText(char *text, int size, const SettingPage &p, const SettingField &f, bool asking) {
	const uint8_t *b = pageBytes(p);
	int input = engineValues[0], other = f.kind == KIND_TC ? inputUsedBy(b, input, f.byte) : -1;
	if (other < 0 || (cylinders.heads && other > 14)) return false;
	if (asking) snprintf(text, size, b[f.byte] ? "AND %s FROM TC %d TO TC %d" : "AND %s FROM TC %d TO OFF", probeName(other), input, b[f.byte]);
	else snprintf(text, size, b[f.byte] ? "TC %d IS ON %s: THEY TRADE PLACES" : "TC %d IS ON %s, WHICH GOES OFF", input, probeName(other));
	return true;
}

// The custom sender is chosen, but its points make no curve
bool pointsUnusable(uint8_t group) {
	return (group == GROUP_OILP_POINTS && !oilPCurve.good) || (group == GROUP_OILT_POINTS && !oilTCurve.good);
}

void drawSettingPage() {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	const SettingPage &p = *settingPage(displayMode);
	if (speedsDiffer(p.group)) {
		drawEngineDiffer(p);
		return;
	}
	const int half = p.mode == MODE_ENGINE_SENSORS ? SENSORS_HALF_WIDTH : p.reading == READ_PROBES ? PROBES_HALF_WIDTH : ENGINE_HALF_WIDTH, rows = pageRows(p);
	const bool changing = engineStep == SPEEDS_CHANGING, asking = engineStep == SPEEDS_ASKING;
	char value[20], was[20], text[64];

	drawPageBackground(p.title);
	if (p.subtitle) textMidAt(&FreeSans7pt7b, CENTRE_X, 92, p.subtitle, grey);
	for (int i = 0; i < rows; i++) {
		int y = p.top + i * 40;
		const PageLink *link = rowLink(p, i);
		if (i == rows - 1 || link != NULL) {
			if (asking) continue;
			if (link != NULL) drawLinkRow(y, half, *link, i == engineRow, linkOpen(*link));
			else drawBackRow(y, half, i == engineRow);
			continue;
		}
		const SettingField &f = rowField(p, i, 0);
		bool selected = i == engineRow && !asking, mine = i == engineRow && engineStep != SPEEDS_CHOOSING;
		drawChoiceBox(CENTRE_X - half, y - 18, 2 * half, 36, selected, selected && changing);
		if (p.points) {
			// the number, the resistance and the reading; the one being changed is underlined
			snprintf(text, sizeof(text), "%d", i + 1);
			textAt(&FreeSans12pt7b, CENTRE_X - half + 14, y + 8, text, white);
			for (int column = 0; column < 2; column++) {
				const SettingField &c = rowField(p, i, column);
				fieldText(value, sizeof(value), c, mine ? engineValues[column] : fieldAt(pageBytes(p), c));
				int right = column == 0 ? CENTRE_X + 24 : CENTRE_X + half - 14, width = textAdvance(&FreeSans12pt7b, value);
				textAt(&FreeSans12pt7b, right - width, y + 8, value, cyan);
				if (mine && changing && column == engineColumn) canvas->fillRect(right - width, y + 12, width, 2, cyan);
			}
			continue;
		}
		if (f.kind == KIND_TC) {
			// the cylinder, its input and what that reads now (with a trade being chosen: both probes as they will be)
			uint8_t b[SHARE_MAX_LENGTH];
			if (engineStep == SPEEDS_CHOOSING) memcpy(b, pageBytes(p), CYLINDER_BYTES);
			else bytesWithChange(p, b);
			int input = fieldAt(b, f);
			textAt(&FreeSans12pt7b, CENTRE_X - half + 14, y + 8, f.name, white);
			fieldText(value, sizeof(value), f, input);
			textAt(&FreeSans12pt7b, CENTRE_X + 88 - textAdvance(&FreeSans12pt7b, value), y + 8, value, cyan);
			probeText(value, sizeof(value), p, input);
			textAt(&FreeSans12pt7b, CENTRE_X + half - 14 - textAdvance(&FreeSans12pt7b, value), y + 8, value, grey);
			continue;
		}
		if (f.mark > MARK_INDENT) canvas->fillRect(CENTRE_X - half + 12, y - 9, 6, 18, rgb565(f.mark));
		textAt(&FreeSans12pt7b, CENTRE_X - half + (f.mark ? 28 : 14), y + 8, f.name, white);
		fieldText(value, sizeof(value), f, mine ? engineValues[0] : fieldAt(pageBytes(p), f));
		textAt(&FreeSans12pt7b, CENTRE_X + half - 14 - textAdvance(&FreeSans12pt7b, value), y + 8, value, cyan);
	}

	const SettingField &f = rowField(p, min(engineRow, rows - 2), engineColumn);
	if (asking) {
		int below = p.top + (rows - 1 - (p.linksAt >= pageFieldRows(p) ? pageLinks(p) : 0)) * 40;
		if (p.points) {
			fieldText(was, sizeof(was), rowField(p, engineRow, 0), engineValues[0]);
			fieldText(value, sizeof(value), rowField(p, engineRow, 1), engineValues[1]);
			snprintf(text, sizeof(text), "%s:  %s  =  %s", rowField(p, engineRow, 0).name, was, value);
		} else {
			fieldText(was, sizeof(was), f, fieldAt(pageBytes(p), f));
			fieldText(value, sizeof(value), f, engineValues[0]);
			snprintf(text, sizeof(text), "%s  %s TO %s", fieldName(f), was, value);
		}
		textMidAt(&FreeSans12pt7b, CENTRE_X, below + 6, text, cyan);
		drawChoiceBox(CENTRE_X - 118, below + 30, 108, 38, !engineUndo, false);
		drawChoiceBox(CENTRE_X + 10, below + 30, 108, 38, engineUndo, false);
		textMidAt(&FreeSans12pt7b, CENTRE_X - 64, below + 49, "SAVE", white);
		textMidAt(&FreeSans12pt7b, CENTRE_X + 64, below + 49, "UNDO", white);
		if (tradeText(text, sizeof(text), p, f, true)) textMidAt(&FreeSans7pt7b, CENTRE_X, below + 84, text, rgb565(CAUTION_COLOUR));
		return;
	}
	if (p.reading == READ_RPM) {
		drawReadingNow(p, 366);
	} else if (p.reading != READ_NOTHING && p.reading != READ_PROBES && !changing) {
		drawReadingNow(p, 388);
	}

	if (changing) {
		// the values it can have, on both sides of the one in use
		int low = INT_MAX, high = INT_MIN;
		bool off = f.off != NEVER_OFF && engineValueFits(p, offValue(f));
		if (p.points) {
			low = f.lowest;			// (any)
			high = f.highest;
		} else {
			for (int v = f.lowest; v <= f.highest; v += max(f.step, 1)) {
				if (!engineValueFits(p, v)) continue;
				low = min(low, v);
				high = max(high, v);
			}
		}
		char lowest[20], highest[20];
		fieldText(was, sizeof(was), f, fieldAt(pageBytes(p), f));
		if (p.mode == MODE_ENGINE_SENSORS && f.kind == KIND_CHOICE) {
			snprintf(text, sizeof(text), engineSpeed.pulses[1] > 0 ? "WAS %s" : "WAS %s    RPM 2 IS OFF", was);
		} else if (f.kind == KIND_CHOICE) {
			snprintf(text, sizeof(text), "WAS %s", was);
		} else if (low > high) {
			snprintf(text, sizeof(text), "WAS %s    NO ROOM FOR IT", was);
		} else {
			fieldText(lowest, sizeof(lowest), f, low);
			fieldText(highest, sizeof(highest), f, high);
			snprintf(text, sizeof(text), "WAS %s    CAN BE %s TO %s%s", was, lowest, highest, off ? ", OR OFF" : "");
		}
		textMidAt(&FreeSans7pt7b, CENTRE_X, p.hintY, text, grey);
		int pushY = p.hintY + 22;
		if (tradeText(text, sizeof(text), p, f, false)) {
			textMidAt(&FreeSans7pt7b, CENTRE_X, pushY, text, rgb565(CAUTION_COLOUR));
			pushY += 22;
		}
		if (p.reading != READ_RPM) {
			textMidAt(&FreeSans7pt7b, CENTRE_X, pushY, p.points && engineColumn == 0 ? "PUSH FOR ITS READING" : "PUSH WHEN DONE", grey);
		}
	} else if (engineSavedAt != 0 && millis() - engineSavedAt < SPEEDS_SAVED_MS) {
		textMidAt(&FreeSansBold12pt7b, CENTRE_X, p.hintY, "SAVED", rgb565(STANDARD_RATE_COLOUR));
	} else if (pointsUnusable(p.group)) {
		textMidAt(&FreeSans7pt7b, CENTRE_X, p.hintY, "NO READING: THE POINTS MAKE NO CURVE", rgb565(CAUTION_COLOUR));
	} else if (!settingsShare.find(p.group)->has) {
		textMidAt(&FreeSans7pt7b, CENTRE_X, p.hintY, "BUILT-IN SETTINGS", grey);
	}
	if (p.reading == READ_PROBES && !changing) textMidAt(&FreeSans7pt7b, CENTRE_X, p.hintY + 24, "WARM A PROBE TO SEE WHICH ROW MOVES", grey);
}

// Changed on two displays while they were apart: both sets, to choose from
void drawEngineDiffer(const SettingPage &page) {
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), amber = rgb565(CAUTION_COLOUR);
	const ShareGroup *g = settingsShare.find(page.group);
	bool pi = g->theirDevice == DEVICE_PI;
	drawPageBackground("");
	textMidAt(&FreeSans12pt7b, CENTRE_X, 50, settingGroup(page.group)->name, white);
	textMidAt(&FreeSansBold12pt7b, CENTRE_X, 74, "DO NOT MATCH", amber);
	textMidAt(&FreeSans7pt7b, 278, 98, "THIS DISPLAY", grey);
	textMidAt(&FreeSans7pt7b, 374, 98, pi ? "PI EFIS" : "THE OTHER", grey);
	int y = 116, count = 0, shown = 0, more = 0;
	for (const SettingPage &p : PAGES) {
		if (p.group == page.group) count += p.fieldCount;
	}
	for (const SettingPage &p : PAGES) {			// (all the pages of the group)
		if (p.group != page.group) continue;
		for (int i = 0; i < p.fieldCount; i++) {
			const SettingField &f = p.fields[i];
			int ours = fieldAt(g->data, f), others = fieldAt(g->theirData, f);
			if (count > ENGINE_DIFFER_ROWS) {		// too many for the page: only the ones that differ
				if (g->haveTheirData && ours == others) continue;
				if (shown == ENGINE_DIFFER_ROWS) {
					more++;
					continue;
				}
			}
			shown++;
			uint16_t colour = g->haveTheirData && ours == others ? white : amber;
			char text[20];
			textAt(&FreeSans7pt7b, 74, y + 5, fieldName(f), grey);
			fieldText(text, sizeof(text), f, ours);
			textMidAt(&FreeSans7pt7b, 278, y, text, colour);
			fieldText(text, sizeof(text), f, others);
			textMidAt(&FreeSans7pt7b, 374, y, g->haveTheirData ? text : "---", colour);
			y += 17;
		}
	}
	if (more > 0) {
		char text[16];
		snprintf(text, sizeof(text), "+%d MORE", more);
		textMidAt(&FreeSans7pt7b, 430, y - 17, text, amber);
	}
	const char *const choices[] = { "USE THIS DISPLAY'S", pi ? "USE THE PI'S" : "USE THE OTHER'S", "BACK" };
	for (int i = 0; i < 3; i++) {
		int y = 304 + i * 36;
		drawChoiceBox(CENTRE_X - 135, y - 17, 270, 34, i == engineDifferRow, i == engineDifferRow && engineDifferHeld);
		textMidAt(&FreeSans12pt7b, CENTRE_X, y, choices[i], white);
	}
	textMidAt(&FreeSans7pt7b, CENTRE_X, 410, engineDifferHeld ? "LET GO TO USE IT ON BOTH" : engineDifferRow == 2 ? "PUSH" : "HOLD 1 S TO CHOOSE", grey);
}
