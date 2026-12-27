/*****************************************************************************
 * EngineData.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The engine data for the engine pages (EngineDisplay.ino): a backup for the
 * MGL Blaze EMS-2, from the same MGL RDAC XF frames on the CAN bus (address
 * 32, IDs 0x201 to 0x209, Protocol/mgl_can_messages.yaml).
 *
 *    - handleRdacFrame() keeps the raw values of each frame (called from
 *      handleCanFrame() in CanInput.ino), and updateEngine() (once a frame,
 *      in both display modes) turns them into numbers, with the same
 *      conversions, timeouts and limits as the Backup_Display
 *      (Sensors/Backup_Display, which follows Protocol/engine_conversions.yaml).
 *      The numbers are kept in degrees C, bar and volts as in that table; the
 *      pages show degrees F and psi.
 *    - A value is missing when its frame is late (1.5 s, 1 s for 0x208), and
 *      everything is missing when 0x208 is late (the RDAC is lost: it has no
 *      heartbeat). An open or shorted oil sender, or a thermocouple reading
 *      that cannot be real, is a failed sender.
 *    - RPM 1 is the alternator stator and RPM 2 the ring gear. Their pulses a
 *      revolution, which of them is shown, and the RPM limits are settings
 *      (engineSpeed, EngineSettings.ino). The manifold pressure sensor's scale
 *      is from its data sheet, with a small correction that is a setting. The
 *      current sensor's zero and scale are settings too (electrical): until
 *      both are set, or with no sensor connected, amps shows dashes, which is
 *      not a failure.
 *    - Alarms and cautions as the Backup_Display and the Blaze: none in the
 *      first 10 s after power-up, an alarm flashes until the knob push
 *      acknowledges it, here or on another display (AlarmAck.h), a value that leaves the alarm and comes back is a new
 *      alarm. They work as warning lights (David, 2026-12-26): they count with
 *      the engine stopped too, and an alarm that is already there when the 10 s
 *      end counts as acknowledged, so it is steady red. Only the cautions for
 *      cold oil and for the alternator need the engine turning.
 *    - Timers: flight time (the engine running since power-up), engine hours
 *      and the hours to the next oil change (both kept in flash, but not in a
 *      SIMULATE build), and the highest and lowest values of this flight.
 *    - The EGT and CHT probes can be on any of the RDAC's thermocouple inputs
 *      1 to 8, or not fitted, with one CHT for each cylinder or one for each
 *      head (cylinders, EngineSettings.ino): then cht[0] is the left head and
 *      cht[1] the right.
 *    - Lean mode (the cylinders page): the peak of each EGT as the mixture is
 *      leaned, and the order they peaked in.
 *
 * With SIMULATE the values are simulated (simulateEngine()), and with DEBUG
 * lines from the Mac choose what is simulated (see engineDebugCommand()).
 *****************************************************************************/

//----------------------------------------------------------------------------
// The RDAC XF frames used (address 32: ID = 0x200 + message type)
//----------------------------------------------------------------------------
const uint16_t ID_RDAC_TC_1_4 = 0x202;		// thermocouples 1 to 4, deg C before the cold junction
const uint16_t ID_RDAC_TC_5_8 = 0x203;		// thermocouples 5 to 8
const uint16_t ID_RDAC_ANALOG = 0x205;		// oil temperature, oil pressure (raw)
const uint16_t ID_RDAC_FUEL_FLOW = 0x201;	// the fuel flow sender's pulses in the last 4 s
const uint16_t ID_RDAC_FUEL = 0x206;		// fuel pressure, coolant, fuel level 1 and 2 (raw)
const uint16_t ID_RDAC_SUPPLY = 0x207;		// cold junction (deg C), supply volts (raw)
const uint16_t ID_RDAC_RPM_MAP = 0x208;		// rpm, MAP (raw), current (raw); every 200 ms

#define RDAC_LOST_MS			1000	// 0x208 older than this: the RDAC is lost, every engine value is missing
#define RDAC_FRAME_TIMEOUT_MS	1500	// the other frames (every 500 ms)

//----------------------------------------------------------------------------
// Conversions: keep in step with Protocol/engine_conversions.yaml (and the
// Backup_Display, which has the same code)
//----------------------------------------------------------------------------
#define RDAC_ADC_FULL_SCALE		3908	// an open input reads this
#define OILP_PULLUP_OHM			1000
#define OILT_PULLUP_OHM			1500
#define OILP_FAILED_OHM			250		// more than the oil pressure sender can read: a bad connection
#define RDAC_SUPPLY_COUNTS_PER_VOLT	57.3758
// The RDAC's MAP sensor, a Freescale MPX4250A: output / supply = 0.004 kPa - 0.04, read as 0 to 4095 of the supply
#define MAP_INHG_PER_COUNT		0.0180282
#define MAP_INHG_AT_0			2.95300
#define MAP_RAW_LOWEST			82		// less is a sensor that is not connected (it cannot read under 15 kPa),
#define AMPS_RAW_LOWEST			200		// (the current sensor gives 0.5 to 4.5 V)
#define SENSOR_RAW_OPEN			(RDAC_ADC_FULL_SCALE - 20)	// and this or more is an open input
#define SMOOTH_RAW				0.2		// for the calibrations: how much of each new reading counts (one every 200 ms)
#define SMOOTH_RAW_JUMP			20		// a bigger change is taken at once
#define HPA_PER_INHG			33.8639
#define RDAC_FLOW_TIMEOUT_MS	9000	// 0x201 comes every 4 s
#define FLOW_COUNT_S			4
#define SMOOTH_FUEL				0.1		// the fuel moves in the tank: how much of each new reading counts (one every 500 ms)
#define FUEL_RAW_JUMP			200		// a bigger change is taken at once
#define TC_LOWEST_C				-50		// a thermocouple outside these is a failed probe
#define TC_HIGHEST_C			1100

//----------------------------------------------------------------------------
// Limits, in bar and degrees C as in Protocol/engine_conversions.yaml
// (thresholds), the same as the Backup_Display. NAN is a limit that is off.
// They are all settings (EngineSettings.ino).
//----------------------------------------------------------------------------
#define ENGINE_INHIBIT_MS		10000	// no caution or alarm for 10 s after power-up (the Blaze rule)
#define SENDER_FAILED_MS		1000	// a sender failed this long has failed (longer than the RDAC's 500 ms between
										// frames, so one that has not arrived yet is not a failure)
#define SENDER_GOOD_MS			10000	// and good this long is working again (so a loose one is not a new failure
										// every time it comes and goes)
#define ENGINE_FLASH_MS			250		// an alarm not yet acknowledged blanks its digits this long, then shows them this long
// Dead bands: a caution or alarm clears only once the value is this far back
// inside its limit (the Blaze has plain limits; this is ours)
const float RPM_DEAD_BAND = 20;
const float OILP_DEAD_BAND_BAR = 1 / 14.5038;	// 1 psi
const float TEMP_DEAD_BAND_C = 2 / 1.8;			// 2 F (oil, CHT and EGT)
const float VOLTS_DEAD_BAND = 0.1;
const float AMPS_DEAD_BAND = 1;
const float MAP_DEAD_BAND = 0.2;				// inHg
// LO is below the end of the sender's range and HI above it: a limit at the end counts
const float OFF_SCALE_BEYOND = 0.01;

// The engine is running (for the timers, this flight's lowest values and the
// cold oil caution): RPM at or above this, or until the RPM is
// calibrated, oil pressure at or above ENGINE_RUNNING_OILP_BAR
#define ENGINE_RUNNING_RPM		500
#define ENGINE_RUNNING_OILP_BAR	0.35	// 5 psi
#define LOWEST_AFTER_MS			30000	// the lowest oil pressure and volts of this flight: from this long after the start,
#define LOWEST_WAIT_S			5		// and only if the engine still runs this much later (to check at the first real run)

//----------------------------------------------------------------------------
// The raw values from the frames, and when each frame last arrived
//----------------------------------------------------------------------------
static int16_t rdacTc[8];
static int16_t rdacColdJunction = 0;
static uint16_t rdacSupplyRaw = 0, rdacOilTRaw = 0, rdacOilPRaw = 0;
static uint16_t rdacRpmRaw[2] = {}, rdacMapRaw = 0, rdacCurrentRaw = 0;
static uint16_t rdacFuelRaw[2] = {}, rdacFlowCount = 0;
static float rdacFuelSmooth[2] = {};
static uint32_t timeFuel = 0, timeFlow = 0;
static float rdacMapSmooth = 0, rdacCurrentSmooth = 0;		// (SMOOTH_RAW)
static uint32_t timeTc14 = 0, timeTc58 = 0, timeAnalog = 0, timeSupply = 0, timeRpmMap = 0;

//----------------------------------------------------------------------------
// The engine values the pages show
//----------------------------------------------------------------------------
struct Engine {
	bool rdac;					// the RDAC is heard (0x208 on time)
	bool hasRpm, hasMap, hasOilP, hasOilT, hasVolts, hasAmps;	// a number to show
	bool hasEgt[4], hasCht[4];
	bool failOilP, failOilT;	// the sender is open or shorted (a red X)
	int8_t oilPOffScale, oilTOffScale;	// past the end of the sender's range: -1 LO, 1 HI (the value is the end), 0 not
	bool failEgt[4], failCht[4];	// the probe is missing or reads nonsense (a red X)
	float rpm;					// revolutions a minute
	float map;					// inches of mercury
	float oilP;					// bar
	float oilT;					// degrees C
	float volts, amps;
	float egt[4], cht[4];		// degrees C
	bool running;				// for the times, the lowest values and the cold oil caution
	bool hasFuel, hasFlow;
	float fuel, flow;			// US gallons, and gallons an hour
};
static Engine engine = {};

// The alarm channels (as the Backup_Display): one each, and one for each
// cylinder's EGT and CHT
enum AlarmChannel { ALARM_RPM, ALARM_OILP, ALARM_OILT, ALARM_VOLTS, ALARM_AMPS, ALARM_MAP, ALARM_EGT, ALARM_CHT = ALARM_EGT + 4, ALARM_CHANNELS = ALARM_CHT + 4 };
static int alarmNow[ALARM_CHANNELS];		// 0 normal, 1 caution, 2 alarm
static bool alarmAcked[ALARM_CHANNELS];

// The senders that can fail, and whether each has failed (SENDER_FAILED_MS)
enum SenderChannel { SENDER_OILP, SENDER_OILT, SENDER_EGT, SENDER_CHT = SENDER_EGT + 4, SENDER_CHANNELS = SENDER_CHT + 4 };
static bool senderFailed[SENDER_CHANNELS];

// The highest and lowest values this flight (since power-up or the last reset)
struct Extremes {
	float maxRpm, minOilP, maxOilT, minVolts;
	float maxEgt[4], maxCht[4];
	bool any;					// something has been recorded
};
static Extremes extremes;

// Lean mode: an EGT has peaked when it has risen at least cylinders.leanRise
// since lean mode started and then fallen cylinders.leanDrop below its highest
struct Lean {
	bool active;
	uint32_t started;
	float start[4], peak[4];	// degrees C
	bool peaked[4];
	int order[4];				// 1 = the first to peak
	int peakedCount;
};
static Lean lean = {};

#ifdef SIMULATE
// What is simulated (engineDebugCommand(), "!e0" to "!e7")
enum EngineScenario { SIM_CRUISE, SIM_ALERTS, SIM_FAILED_PROBE, SIM_DATA_LOST, SIM_MANY_ALARMS, SIM_MANY_CAUTIONS, SIM_TWO_COLUMNS,
	SIM_COLD_START };
static EngineScenario engineScenario = SIM_CRUISE;
#endif

// The engine hours and oil change, as last saved: 4 bytes seconds, 2 the oil
// change, 1 the set number. Before 1.0.150 they were two numbers of hours
void loadEngineTimers() {
	uint8_t b[7];
	if (preferences.isKey("engTimes") && preferences.getBytes("engTimes", b, sizeof(b)) == sizeof(b)) {
		engineTimes.load((uint16_t)int16At(b, 0) | (uint32_t)(uint16_t)int16At(b, 2) << 16, b[6], (uint16_t)int16At(b, 4));
	} else {
		uint32_t seconds = max(lroundf(preferences.getFloat("engineHours", 0.0) * 3600), 0L);
		float changed = preferences.getFloat("oilChangeDue", 25.0) - 25.0;		// (it was 25 hours before it was due)
		engineTimes.load(seconds, 0, constrain(lroundf(changed * 10), 0L, (long)(seconds / 360)));
	}
	resetExtremes();
}

// With SIMULATE the timers count on the page but nothing is written to flash,
// so a simulation never changes the real engine hours or oil change (and
// does not wear the flash): after a restart they are the saved ones again.
void saveEngineHours() {
#ifdef SIMULATE
	engineTimes.save = false;
#else
	static uint32_t failedAt = 0;
	if (!saveDue(failedAt)) return;
	const uint32_t s = engineTimes.seconds;
	const uint8_t b[7] = { (uint8_t)(s & 0xFF), (uint8_t)(s >> 8 & 0xFF), (uint8_t)(s >> 16 & 0xFF), (uint8_t)(s >> 24),
		(uint8_t)(engineTimes.oilChangedAt & 0xFF), (uint8_t)(engineTimes.oilChangedAt >> 8), engineTimes.setNumber };
	engineTimes.save = !saveBytes("engTimes", b, sizeof(b), failedAt);
#endif
}

// Once a frame: keep the times, and send them and an acknowledged alarm to the other displays
void timesService() {
	if (engineTimes.save) saveEngineHours();
	uint8_t b[8];
	if (alarmAck.due(millis(), b)) canSend(alarmAck.id(), b);
	if (engineTimes.due(millis(), b)) canSend(engineTimes.id(), b);
}

void resetExtremes() {
	extremes.any = false;
	extremes.maxRpm = 0;
	extremes.minOilP = 99;
	extremes.maxOilT = -99;
	extremes.minVolts = 99;
	resetCylinderExtremes();
}
void resetCylinderExtremes() {
	for (int i = 0; i < 4; i++) {
		extremes.maxEgt[i] = -99;
		extremes.maxCht[i] = -99;
	}
}

/*****************************************************************************
 * Keep the raw values of an RDAC frame (called by handleCanFrame()). Frames
 * this display does not use are ignored.
 *****************************************************************************/
void handleRdacFrame(uint16_t id, const uint8_t *b) {
	uint32_t now = stampFor(true);
	if (id == ID_RDAC_TC_1_4 || id == ID_RDAC_TC_5_8) {
		int first = (id == ID_RDAC_TC_1_4) ? 0 : 4;
		for (int i = 0; i < 4; i++) {
			rdacTc[first + i] = int16At(b, 2 * i);
		}
		(id == ID_RDAC_TC_1_4 ? timeTc14 : timeTc58) = now;
	} else if (id == ID_RDAC_ANALOG) {
		rdacOilTRaw = (uint16_t)int16At(b, 0);
		rdacOilPRaw = (uint16_t)int16At(b, 2);
		timeAnalog = now;
	} else if (id == ID_RDAC_FUEL) {
		for (int i = 0; i < 2; i++) {
			rdacFuelRaw[i] = (uint16_t)int16At(b, 4 + 2 * i);
			if (timeFuel == 0) rdacFuelSmooth[i] = rdacFuelRaw[i];		// the first: as it is
			else smoothRaw(&rdacFuelSmooth[i], rdacFuelRaw[i], SMOOTH_FUEL, FUEL_RAW_JUMP);
		}
		timeFuel = now;
	} else if (id == ID_RDAC_FUEL_FLOW) {
		rdacFlowCount = (uint16_t)int16At(b, 0);
		timeFlow = now;
	} else if (id == ID_RDAC_SUPPLY) {
		rdacColdJunction = int16At(b, 0);
		rdacSupplyRaw = (uint16_t)int16At(b, 2);
		timeSupply = now;
	} else if (id == ID_RDAC_RPM_MAP) {
		rdacRpmRaw[0] = (uint16_t)int16At(b, 0);
		rdacRpmRaw[1] = (uint16_t)int16At(b, 2);
		rdacMapRaw = (uint16_t)int16At(b, 4);
		rdacCurrentRaw = (uint16_t)int16At(b, 6);
		smoothRaw(&rdacMapSmooth, rdacMapRaw, SMOOTH_RAW, SMOOTH_RAW_JUMP);
		smoothRaw(&rdacCurrentSmooth, rdacCurrentRaw, SMOOTH_RAW, SMOOTH_RAW_JUMP);
		timeRpmMap = now;
	}
}

void smoothRaw(float *smooth, float raw, float part, float jump) {
	*smooth = fabsf(raw - *smooth) > jump ? raw : *smooth + (raw - *smooth) * part;
}

//----------------------------------------------------------------------------
// The sender conversions (Protocol/engine_conversions.yaml)
//----------------------------------------------------------------------------
// Sender resistance from the raw divider reading, -1 when the input is open
// or shorted
float senderOhms(int raw, float pullupOhm) {
	if (raw <= 0 || raw >= RDAC_ADC_FULL_SCALE - 20) return -1;
	return pullupOhm * raw / (RDAC_ADC_FULL_SCALE - raw);
}

// An oil sender past the end of its range is not failed (David, 2026-12-05:
// a cold start must not show red X's): its value is the end of the range and
// offScale says LO (-1) or HI (1); its limits are checked with that value, as
// the Pi EFIS (EFIS/engine_data.py). NAN (a failed sender, the red X) only
// when open or shorted, or for oil pressure past what the sender can read.

// A custom sender: the reading at a resistance, between its points (usePoints(),
// EngineSettings.ino). Past the end points it is LO or HI, except a pressure
// that has come down to 0. A temperature is worked out on 1/T against the
// logarithm of the resistance, which is nearly a straight line for a
// thermistor.
float curveReading(const CurvePoint *c, int points, float ohms, bool temperature, int8_t *offScale) {
	const int last = points - 1;
	if (ohms < c[0].ohms || ohms > c[last].ohms) {
		const int end = ohms < c[0].ohms ? 0 : last;
		const bool top = c[end].value > c[last - end].value;
		*offScale = top ? 1 : !temperature && c[end].value == 0 ? 0 : -1;
		return c[end].value;
	}
	int i = 1;
	while (i < last && ohms > c[i].ohms) i++;
	if (temperature) {
		const float t0 = 1 / (c[i - 1].value + 273.15f), t1 = 1 / (c[i].value + 273.15f);
		return 1 / (t0 + (t1 - t0) * logf(ohms / c[i - 1].ohms) / logf(c[i].ohms / c[i - 1].ohms)) - 273.15f;
	}
	return c[i - 1].value + (c[i].value - c[i - 1].value) * (ohms - c[i - 1].ohms) / (c[i].ohms - c[i - 1].ohms);
}

// The VDO pressure senders, 2, 5 and 10 bar: R = a p^2 + b p + c (VDO's curve
// tables I, III and IV). A little past the range still reads, beyond it is HI;
// past OILP_FAILED_OHM (the end stop is about 190 to 200 ohm) it is a bad
// connection.
struct PressureCurve { float a, b, c, top; };
const PressureCurve OILP_CURVES[] = {
	{ -3.1515, 93.686, 9.6307, 2.12 },
	{ -0.3682, 36.465, 10.648, 5.3 },
	{ -0.4108, 21.475, 10.241, 10.6 },
};
float oilPressureBar(float ohms, int8_t *offScale) {
	*offScale = 0;
	if (ohms < 0) return NAN;
	if (oilPressure.sender == OILP_CUSTOM) return oilPCurve.good ? curveReading(oilPCurve.points, CURVE_POINTS, ohms, false, offScale) : NAN;
	if (ohms > OILP_FAILED_OHM) return NAN;
	const PressureCurve &k = OILP_CURVES[oilPressure.sender];
	const float a = k.a, b = k.b, c = k.c, top = k.top;
	if (ohms <= c) return 0;
	const float disc = b * b - 4 * a * (c - ohms);
	const float p = disc < 0 ? top + 1 : (-b + sqrtf(disc)) / (2 * a);
	if (p > top) {
		*offScale = 1;
		return top;
	}
	return p;
}

// The VDO temperature senders, 120 C and 150 C: ohm and degrees C every 10 C, from
// VDO's curve tables 1 and 2. Below -40 C it is LO, above the top HI.
#define POINTS_IN(table)	(int)(sizeof(table) / sizeof(table[0]))
const CurvePoint OILT_VDO_120_POINTS[] = {
	{ 10.96, 150 }, { 13.75, 140 }, { 17.44, 130 }, { 22.44, 120 }, { 29.12, 110 }, { 38.47, 100 }, { 51.21, 90 },
	{ 70.12, 80 }, { 97.05, 70 }, { 134.03, 60 }, { 197.29, 50 }, { 291.46, 40 }, { 439.29, 30 }, { 676.95, 20 },
	{ 1075.63, 10 }, { 1743.15, 0 }, { 2929.9, -10 }, { 5067.6, -20 }, { 9134.53, -30 }, { 17162.35, -40 } };
const CurvePoint OILT_VDO_150_POINTS[] = {
	{ 15.11, 160 }, { 18.59, 150 }, { 23.0, 140 }, { 28.81, 130 }, { 36.51, 120 },
	{ 47.24, 110 }, { 61.92, 100 }, { 82.96, 90 }, { 112.08, 80 }, { 155.29, 70 }, { 221.17, 60 }, { 322.17, 50 },
	{ 481.53, 40 }, { 739.98, 30 }, { 1168.64, 20 }, { 1905.87, 10 }, { 3240.18, 0 }, { 5720.88, -10 }, { 10540.68, -20 },
	{ 19149.2, -30 }, { 36563.56, -40 } };
float oilTempC(float ohms, int8_t *offScale) {
	*offScale = 0;
	if (ohms < 0) return NAN;
	if (oilTemperature.sender == OILT_CUSTOM) return oilTCurve.good ? curveReading(oilTCurve.points, CURVE_POINTS, ohms, true, offScale) : NAN;
	if (oilTemperature.sender == OILT_VDO_120) return curveReading(OILT_VDO_120_POINTS, POINTS_IN(OILT_VDO_120_POINTS), ohms, true, offScale);
	return curveReading(OILT_VDO_150_POINTS, POINTS_IN(OILT_VDO_150_POINTS), ohms, true, offScale);
}

// The RDAC gives every thermocouple's voltage as degrees C of a type K probe,
// 24.9 mV for 600 C in a straight line (MGL CAN protocol, RDAC XF message 2),
// to which its own temperature (the cold junction) is added. For a type J
// probe the number is turned back into the voltage first: mV every 50 C from
// -50 C (NIST).
#define TC_MV_PER_C				(24.9f / 600)
const float TYPE_J_MV[] = { -2.431, 0, 2.585, 5.269, 8.010, 10.779, 13.555, 16.327, 19.090, 21.848, 24.610, 27.393, 30.216, 33.102,
	36.071, 39.132, 42.281 };
float thermocoupleReading(int raw, int coldJunction, bool typeJ) {
	if (typeJ) {
		const int last = sizeof(TYPE_J_MV) / sizeof(TYPE_J_MV[0]) - 1;
		const float at = (coldJunction + 50) / 50.0f;
		int i = constrain((int)floorf(at), 0, last - 1);
		const float mv = raw * TC_MV_PER_C + TYPE_J_MV[i] + (TYPE_J_MV[i + 1] - TYPE_J_MV[i]) * (at - i);
		if (mv < TYPE_J_MV[0] || mv > TYPE_J_MV[last]) return NAN;
		i = 0;
		while (i < last - 1 && mv > TYPE_J_MV[i + 1]) i++;
		return 50 * (i + (mv - TYPE_J_MV[i]) / (TYPE_J_MV[i + 1] - TYPE_J_MV[i])) - 50;
	}
	const float c = raw + coldJunction;
	return c >= TC_LOWEST_C && c <= TC_HIGHEST_C ? c : NAN;
}

// The probe on an input (1 to 8) in degrees C; NAN when it is late or cannot be real
float thermocoupleC(int input, bool typeJ) {
	if (!fresh(timeSupply, RDAC_FRAME_TIMEOUT_MS) || !fresh(input <= 4 ? timeTc14 : timeTc58, RDAC_FRAME_TIMEOUT_MS)) return NAN;
	return thermocoupleReading(rdacTc[input - 1], rdacColdJunction, typeJ);
}

// No probe is fitted there
bool probeOff(bool cht, int i) {
	return cht ? cylinders.chtTc[i] == 0 || (cylinders.heads && i > 1) : cylinders.egtTc[i] == 0;
}

// Every EGT and CHT from its input
void readProbes(Engine &e) {
	for (int i = 0; i < 4; i++) {
		if (!probeOff(false, i)) {
			e.egt[i] = thermocoupleC(cylinders.egtTc[i], false);
			e.hasEgt[i] = !isnan(e.egt[i]);
			e.failEgt[i] = !e.hasEgt[i];
		}
		if (!probeOff(true, i)) {
			e.cht[i] = thermocoupleC(cylinders.chtTc[i], cylinders.chtTypeJ);
			e.hasCht[i] = !isnan(e.cht[i]);
			e.failCht[i] = !e.hasCht[i];
		}
	}
}

// The volts and the manifold pressure as measured, without their corrections
float voltsMeasured() { return rdacSupplyRaw / RDAC_SUPPLY_COUNTS_PER_VOLT; }
float mapMeasured(float raw) { return raw * MAP_INHG_PER_COUNT + MAP_INHG_AT_0; }

// Volts, amps and manifold pressure
void readElectrical(Engine &e) {
	e.volts = voltsMeasured() + electrical.voltsTrim;
	e.hasMap = rdacMapRaw >= MAP_RAW_LOWEST && rdacMapRaw < SENSOR_RAW_OPEN;
	e.map = mapMeasured(rdacMapRaw) + electrical.mapTrim;
	e.hasAmps = electrical.ampsZero != 0 && electrical.ampsPerCount != 0 && rdacCurrentRaw >= AMPS_RAW_LOWEST && rdacCurrentRaw < SENSOR_RAW_OPEN;
	e.amps = (rdacCurrentRaw - electrical.ampsZero) * electrical.ampsPerCount;
}

// The fuel level sender on its input gives a number
bool fuelSenderHeard() {
	return fuel.input > 0 && engine.rdac && fresh(timeFuel, RDAC_FRAME_TIMEOUT_MS) && rdacFuelRaw[fuel.input - 1] < SENSOR_RAW_OPEN;
}

// The fuel, once its senders are fitted and set: the level in a straight line between the empty and the full number
void readFuel(Engine &e) {
	e.hasFuel = e.rdac && fuelSenderHeard() && fuel.empty != FUEL_NOT_SET && fuel.full != FUEL_NOT_SET;
	if (e.hasFuel) e.fuel = fuel.tank * constrain((rdacFuelSmooth[fuel.input - 1] - fuel.empty) / (fuel.full - fuel.empty), 0.0f, 1.0f);
	e.hasFlow = e.rdac && fuel.pulsesPerGallon > 0 && fresh(timeFlow, RDAC_FLOW_TIMEOUT_MS);
	if (e.hasFlow) e.flow = rdacFlowCount * 3600.0f / FLOW_COUNT_S / fuel.pulsesPerGallon;
}

float barToPsi(float bar) { return bar * 14.5038; }

// The units the pages show (the UNITS page, EngineSettings.ino)
float tempShown(float c) { return units.fahrenheit ? c * 1.8 + 32.0 : c; }
float degreesShown(float c) { return units.fahrenheit ? c * 1.8 : c; }		// a difference
float oilPShown(float bar) { return units.bar ? bar : barToPsi(bar); }
float mapShown(float inches) { return units.hpa ? inches * HPA_PER_INHG : inches; }
const char *tempUnit() { return units.fahrenheit ? "F" : "C"; }
const char *oilPUnit() { return units.bar ? "BAR" : "PSI"; }
const char *mapUnit() { return units.hpa ? "HPA" : "IN"; }
void oilPText(char *text, int size, float bar) { snprintf(text, size, units.bar ? "%.1f" : "%.0f", oilPShown(bar)); }
void mapText(char *text, int size, float inches) { snprintf(text, size, units.hpa ? "%.0f" : "%.1f", mapShown(inches)); }

// The pulses a minute at an RPM input (0 or 1). From 50000 up the RDAC counts
// in tens: 51000 is 60000 (MGL CAN protocol, RDAC XF message 8), so the most
// it can say is 205350.
float rdacPulses(int input) {
	uint16_t raw = rdacRpmRaw[input];
	return raw < 50000 ? raw : 50000 + (raw - 50000) * 10.0f;
}

// The RPM shown: RPM 1, RPM 2 or the higher of the two. NAN when there is none
float shownRpm() {
	float rpm = NAN;
	for (int i = 0; i < 2; i++) {
		if (engineSpeed.pulses[i] <= 0 || (engineSpeed.show != 2 && engineSpeed.show != i)) continue;
		rpm = fmaxf(rpm, rdacPulses(i) / engineSpeed.pulses[i]);		// (of a number and NAN: the number)
	}
	return rpm;
}

/*****************************************************************************
 * The engine values from the raw ones (or simulated)
 *****************************************************************************/
void engineFromFrames() {
	Engine e = {};
	e.rdac = fresh(timeRpmMap, RDAC_LOST_MS);
	if (e.rdac) {
		readProbes(e);
		bool analog = fresh(timeAnalog, RDAC_FRAME_TIMEOUT_MS);
		e.oilT = oilTempC(senderOhms(rdacOilTRaw, OILT_PULLUP_OHM), &e.oilTOffScale);
		e.hasOilT = analog && !isnan(e.oilT);
		e.failOilT = !e.hasOilT;
		e.oilP = oilPressureBar(senderOhms(rdacOilPRaw, OILP_PULLUP_OHM), &e.oilPOffScale);
		e.hasOilP = analog && !isnan(e.oilP);
		e.failOilP = !e.hasOilP;
		e.hasVolts = fresh(timeSupply, RDAC_FRAME_TIMEOUT_MS);
		readElectrical(e);
		e.rpm = shownRpm();
		e.hasRpm = !isnan(e.rpm);
	}
	engine = e;
}

#ifdef SIMULATE
/*****************************************************************************
 * Simulated engine data: a cruise with slow changes, and (from the Mac, see
 * engineDebugCommand()) alerts, a failed probe or the RDAC lost. In lean
 * mode the EGTs rise to a peak and fall, one cylinder after another.
 *****************************************************************************/
void simulateEngine() {
	float s = millis() / 1000.0;
	Engine e = {};
	if (engineScenario == SIM_DATA_LOST) {
		engine = e;				// nothing heard from the RDAC
		return;
	}
	e.rdac = true;
	e.hasRpm = e.hasOilP = e.hasOilT = e.hasVolts = true;
	e.rpm = 3200 + 150 * sinf(2 * PI * s / 40);
	e.map = 24.6 + 1.0 * sinf(2 * PI * s / 40);
	float oilPsi = 42 + 3 * sinf(2 * PI * s / 55);
	float oilTF = 195 + 5 * sinf(2 * PI * s / 70);
	const float egtF[4] = { 1290, 1325, 1310, 1270 };
	const float chtF[4] = { 355, 372, 348, 364 };
	float chtSwing[4] = { 8, 8, 8, 8 };
	float chtAdd[4] = { 0, 0, 0, 0 };
	if (engineScenario == SIM_ALERTS) {
		oilPsi = 8;				// below the alarm (10 psi)
		oilTF = 233;			// over the caution (230 F)
		chtAdd[1] = 59;			// cylinder 2 over the caution (421 F)
		chtSwing[1] = 0;
	}
	if (engineScenario == SIM_MANY_ALARMS) {
		oilPsi = 8;				// below the alarm (10 psi)
		oilTF = 245;			// over the alarm (241 F)
		chtAdd[1] = 90;			// cylinders 2 and 3 over the alarm (450 F)
		chtAdd[2] = 110;
		chtSwing[1] = chtSwing[2] = 0;
	}
	if (engineScenario == SIM_MANY_CAUTIONS) {
		oilPsi = 8;				// below the alarm (10 psi)
		oilTF = 233;			// over the caution (230 F)
	}
	float egtAdd[4] = { 0, 0, 0, 0 };
	if (engineScenario == SIM_TWO_COLUMNS) {
		e.rpm = 4100;			// over the alarm (4000)
		oilTF = 245;			// over the alarm (241 F)
		egtAdd[0] = 130;		// EGT 1 over the alarm (1400 F)
		chtAdd[1] = 90;			// cylinders 2 and 3 over the alarm (450 F)
		chtAdd[2] = 110;
		chtAdd[3] = 70;			// cylinder 4 over the caution (421 F)
		chtSwing[1] = chtSwing[2] = chtSwing[3] = 0;
	}
	// through the RPM inputs: 6 pulses a revolution on RPM 1 and 24 on RPM 2
	rdacRpmRaw[0] = lroundf(e.rpm * 6);
	rdacRpmRaw[1] = e.rpm * 24 < 50000 ? lroundf(e.rpm * 24) : 50000 + lroundf((e.rpm * 24 - 50000) / 10);
	e.rpm = shownRpm();
	e.hasRpm = !isnan(e.rpm);
	// through the sender conversions: the resistance of the VDO 5 bar and 150 C senders. A cold start: about 22 F and past 5.3 bar (HI)
	const float bar = oilPsi / 14.5038;
	const float oilPOhms = engineScenario == SIM_COLD_START ? 210 : -0.3682 * bar * bar + 36.465 * bar + 10.648;
	float oilTOhms = 4400, step = 2200;
	if (engineScenario != SIM_COLD_START) {
		for (oilTOhms = 2200; step > 0.01; step /= 2) {		// (halving: the resistance falls as it warms)
			int8_t end;
			const float f = 32 + 1.8 * (curveReading(OILT_VDO_150_POINTS, POINTS_IN(OILT_VDO_150_POINTS), oilTOhms, true, &end));
			oilTOhms += f > oilTF ? step / 2 : -step / 2;
		}
	}
	rdacOilPRaw = lroundf(RDAC_ADC_FULL_SCALE * oilPOhms / (oilPOhms + OILP_PULLUP_OHM));
	rdacOilTRaw = lroundf(RDAC_ADC_FULL_SCALE * oilTOhms / (oilTOhms + OILT_PULLUP_OHM));
	e.oilP = oilPressureBar(senderOhms(rdacOilPRaw, OILP_PULLUP_OHM), &e.oilPOffScale);
	e.oilT = oilTempC(senderOhms(rdacOilTRaw, OILT_PULLUP_OHM), &e.oilTOffScale);
	e.hasOilP = !isnan(e.oilP);
	e.failOilP = !e.hasOilP;
	e.hasOilT = !isnan(e.oilT);
	e.failOilT = !e.hasOilT;
	// through the thermocouple inputs, type K: the EGTs on 1 to 4 and the CHTs on 5 to 8
	rdacColdJunction = 20;
	timeSupply = timeTc14 = timeTc58 = stampFor(true);
	auto setTc = [&](int input, float c) { rdacTc[input - 1] = lroundf(c) - rdacColdJunction; };
	for (int i = 0; i < 4; i++) {
		float f = egtF[i] + egtAdd[i] + 15 * sinf(2 * PI * s / (30 + 7 * i));
		if (lean.active) {
			// leaning: each EGT rises 60 F to its peak, then falls 4 F a second
			const float peakAt[4] = { 12, 9, 15, 18 };
			float t = (millis() - lean.started) / 1000.0;
			f = egtF[i] + (t < peakAt[i] ? 60 * t / peakAt[i] : max(60 - 4 * (t - peakAt[i]), -40.0f));
		}
		setTc(1 + i, (f - 32) / 1.8);
		setTc(5 + i, (chtF[i] + chtAdd[i] + chtSwing[i] * sinf(2 * PI * s / (45 + 11 * i)) - 32) / 1.8);
	}
	if (engineScenario == SIM_COLD_START) {
		for (int i = 0; i < 4; i++) {
			setTc(1 + i, 10 + i);	// 50 to 55 F: below both scales, so no highest-this-flight marks
			setTc(5 + i, 10 + i);
		}
	}
	if (engineScenario == SIM_FAILED_PROBE || engineScenario == SIM_MANY_CAUTIONS) {
		rdacTc[6] = 0x7FFF;			// CHT 3
	}
	if (engineScenario == SIM_TWO_COLUMNS) {
		e.hasOilP = false;			// the oil pressure sender failed
		e.failOilP = true;
		rdacTc[4] = rdacTc[3] = 0x7FFF;		// CHT 1 and EGT 4 probes failed
	}
	readProbes(e);
	e.volts = 14.1 + 0.1 * sinf(2 * PI * s / 33);
	if (engineScenario == SIM_MANY_ALARMS || engineScenario == SIM_MANY_CAUTIONS || engineScenario == SIM_TWO_COLUMNS) {
		e.volts = 11.8;				// below the caution (12.0 V)
	}
	// through the RDAC's numbers: a current sensor on its 24 A range, 2046 at zero
	e.amps = 6 + 1.0 * sinf(2 * PI * s / 27);
	rdacSupplyRaw = lroundf(e.volts * RDAC_SUPPLY_COUNTS_PER_VOLT);
	rdacMapSmooth = rdacMapRaw = lroundf((e.map - MAP_INHG_AT_0) / MAP_INHG_PER_COUNT);
	rdacCurrentSmooth = rdacCurrentRaw = lroundf(2046 + e.amps / 0.01465);
	readElectrical(e);
	engine = e;
}
#endif

/*****************************************************************************
 * The engine data, alarms, timers and lean mode, once a frame (in both
 * display modes, so the EFIS can show ENGINE when something is wrong)
 *****************************************************************************/
void updateEngine() {
	static uint32_t lastMillis = 0;
	uint32_t now = millis();
	uint32_t dt = lastMillis == 0 ? 0 : now - lastMillis;
	lastMillis = now;

#ifdef SIMULATE
	simulateEngine();
#else
	engineFromFrames();
#endif

	// Running: by RPM once it is known, until then by oil pressure
	if (engine.hasRpm) {
		engine.running = engine.rpm >= ENGINE_RUNNING_RPM;
	} else {
		engine.running = engine.hasOilP && engine.oilP >= ENGINE_RUNNING_OILP_BAR;
	}

	updateEngineAlarms(now);

	// Timers. The engine hours have an RPM of their own, countAboveRpm
	engineTimes.count(dt, engine.hasRpm ? engine.rpm > 0 && engine.rpm >= countAboveRpm : engine.running, engine.running);
	readFuel(engine);

	// This flight's highest and lowest values (oil pressure and volts in lowestValues())
	if (engine.hasRpm) extremes.maxRpm = max(extremes.maxRpm, engine.rpm);
	if (engine.hasOilT) extremes.maxOilT = max(extremes.maxOilT, engine.oilT);
	lowestValues(now);
	for (int i = 0; i < 4; i++) {
		if (engine.hasEgt[i]) extremes.maxEgt[i] = max(extremes.maxEgt[i], engine.egt[i]);
		if (engine.hasCht[i]) extremes.maxCht[i] = max(extremes.maxCht[i], engine.cht[i]);
	}
	extremes.any = extremes.any || engine.rdac;

	updateLean();
}

// The lowest oil pressure and volts of this flight, without the start and the
// stop: from LOWEST_AFTER_MS after the engine started running, and a value only
// counts once the engine has run on for another LOWEST_WAIT_S. So the values of
// each second wait their turn, and are forgotten when the engine stops
void lowestValues(uint32_t now) {
	static struct { float oilP, volts; } waiting[LOWEST_WAIT_S + 1];
	static uint32_t runningSince = 0, second = 0;			// runningSince 0: not running
	if (!engine.running) {
		runningSince = 0;
		return;
	}
	if (runningSince == 0) {
		runningSince = stampFor(true);
		for (auto &w : waiting) w = { 99, 99 };
		second = now / 1000;
	}
	while (second != now / 1000) {
		auto &w = waiting[++second % (LOWEST_WAIT_S + 1)];		// the oldest: its turn has come
		extremes.minOilP = min(extremes.minOilP, w.oilP);
		extremes.minVolts = min(extremes.minVolts, w.volts);
		w = { 99, 99 };
	}
	if (now - runningSince < LOWEST_AFTER_MS) return;
	auto &w = waiting[second % (LOWEST_WAIT_S + 1)];
	if (engine.hasOilP) w.oilP = min(w.oilP, engine.oilP);
	if (engine.hasVolts) w.volts = min(w.volts, engine.volts);
}

//----------------------------------------------------------------------------
// Alarms (as the Backup_Display)
//----------------------------------------------------------------------------
// 0 normal, 1 caution, 2 alarm. A missing value never alarms, nor does
// anything in the first 10 s after power-up. Getting worse is at once; a
// level (before) is kept until the value is deadBand back inside its limit,
// so a value sitting on a limit does not flicker, coming back as a new alarm
// (flashing, and a jump to the main page) every time.
int alarmLevel(bool has, float value, float lowAlarm, float lowCaution, float highCaution, float highAlarm,
		float deadBand, int before, uint32_t now) {
	if (!has || now < ENGINE_INHIBIT_MS) return 0;
	// a comparison with NAN is false, so a limit that is off never trips
	auto level = [&](float band) {
		if (value < lowAlarm + band || value > highAlarm - band) return 2;
		if (value < lowCaution + band || value > highCaution - band) return 1;
		return 0;
	};
	return max(level(0), min(before, level(deadBand)));
}

// The oil temperature that is too cold now: for take-off with the RPM up, and
// for running once the engine has run a while. NAN when neither counts. The
// RPM has the dead band too, so it does not come and go at the limit. While the
// RDAC is lost the time goes on.
float coldOilLimit(uint32_t now) {
	static uint32_t runningSince = 0;		// 0: not running
	static bool rpmUp = false;
	if (engine.rdac) {
		if (!engine.running) runningSince = 0;
		else if (runningSince == 0) runningSince = stampFor(true);
	}
	rpmUp = engine.hasRpm && engine.rpm > oilTemperature.takeoffRpm - (rpmUp ? RPM_DEAD_BAND : 0);
	bool longEnough = runningSince != 0 && now - runningSince >= oilTemperature.runningMinutes * 60000UL && now >= runningSince;
	return fmaxf(rpmUp ? oilTemperature.takeoffBelow : NAN, longEnough ? oilTemperature.runningBelow : NAN);	// (of a number and NAN: the number)
}

// The volts that are too few with the engine turning fast enough to charge, the
// alternator not working. NAN when it does not count
float alternatorLimit() {
	static bool rpmUp = false;
	rpmUp = engine.hasRpm && engine.rpm > electrical.alternatorRpm - (rpmUp ? RPM_DEAD_BAND : 0);
	return rpmUp ? electrical.alternatorBelow : NAN;
}

void updateEngineAlarms(uint32_t now) {
	int before[ALARM_CHANNELS];
	memcpy(before, alarmNow, sizeof(before));
	alarmNow[ALARM_RPM] = alarmLevel(engine.hasRpm, engine.rpm, engineSpeed.lowAlarm, engineSpeed.lowCaution, engineSpeed.highCaution, engineSpeed.highAlarm,
		RPM_DEAD_BAND, before[ALARM_RPM], now);
	const OilPressure &p = oilPressure;
	alarmNow[ALARM_OILP] = alarmLevel(engine.hasOilP, engine.oilP + engine.oilPOffScale * OFF_SCALE_BEYOND, p.lowAlarm, p.lowCaution, p.highCaution, p.highAlarm,
		OILP_DEAD_BAND_BAR, before[ALARM_OILP], now);
	alarmNow[ALARM_OILT] = alarmLevel(engine.hasOilT, engine.oilT + engine.oilTOffScale * OFF_SCALE_BEYOND, NAN, coldOilLimit(now), oilTemperature.highCaution, oilTemperature.highAlarm,
		TEMP_DEAD_BAND_C, before[ALARM_OILT], now);
	alarmNow[ALARM_VOLTS] = alarmLevel(engine.hasVolts, engine.volts, electrical.voltsLowAlarm, fmaxf(electrical.voltsLowCaution, alternatorLimit()),
		electrical.voltsHighCaution, electrical.voltsHighAlarm, VOLTS_DEAD_BAND, before[ALARM_VOLTS], now);
	alarmNow[ALARM_AMPS] = alarmLevel(engine.hasAmps, engine.amps, electrical.ampsLowAlarm, electrical.ampsLowCaution,
		electrical.ampsHighCaution, electrical.ampsHighAlarm, AMPS_DEAD_BAND, before[ALARM_AMPS], now);
	alarmNow[ALARM_MAP] = alarmLevel(engine.hasMap, engine.map, NAN, NAN, electrical.mapHighCaution, electrical.mapHighAlarm, MAP_DEAD_BAND, before[ALARM_MAP], now);
	for (int i = 0; i < 4; i++) {
		alarmNow[ALARM_EGT + i] = alarmLevel(engine.hasEgt[i], engine.egt[i], NAN, NAN, cylinders.egtHighCaution, cylinders.egtHighAlarm,
			TEMP_DEAD_BAND_C, before[ALARM_EGT + i], now);
		alarmNow[ALARM_CHT + i] = alarmLevel(engine.hasCht[i], engine.cht[i], NAN, NAN, cylinders.chtHighCaution, cylinders.chtHighAlarm,
			TEMP_DEAD_BAND_C, before[ALARM_CHT + i], now);
	}
	// What is there when the first 10 s end is not new: an alarm counts as acknowledged
	static bool starting = true;
	bool ending = starting && now >= ENGINE_INHIBIT_MS;
	if (ending) starting = false;
	bool worse = false;
	for (int i = 0; i < ALARM_CHANNELS; i++) {
		if (alarmNow[i] < 2) alarmAcked[i] = false;		// gone: if it comes back it is a new alarm
		else if (ending) alarmAcked[i] = true;
		if (alarmNow[i] > before[i] && !ending) worse = true;
	}
	if (updateSenderFailures(now)) worse = true;		// (called every time: it keeps the times)
	if (worse) {
		engineAlertArrived();					// back to the main page (EngineDisplay.ino)
	}
}

// Note which senders have failed. True when one newly has. Nothing in the
// first 10 s after power-up, and while the RDAC is lost they stay as they were
// (so the RDAC coming back does not make an old failure a new one).
bool updateSenderFailures(uint32_t now) {
	static uint32_t changing[SENDER_CHANNELS];		// when it stopped agreeing with senderFailed, 0 for it agrees
	bool newFailure = false;
	if (now < ENGINE_INHIBIT_MS) return false;
	for (int i = 0; i < SENDER_CHANNELS; i++) {
		bool failed = (i == SENDER_OILP) ? engine.failOilP : (i == SENDER_OILT) ? engine.failOilT :
			(i < SENDER_CHT) ? engine.failEgt[i - SENDER_EGT] : engine.failCht[i - SENDER_CHT];
		if (!engine.rdac || failed == senderFailed[i]) {
			changing[i] = 0;
		} else if (changing[i] == 0) {
			changing[i] = stampFor(true);
		} else if (now - changing[i] >= (failed ? SENDER_FAILED_MS : SENDER_GOOD_MS)) {
			senderFailed[i] = failed;
			changing[i] = 0;
			newFailure = newFailure || failed;
#ifdef DEBUG
			Serial.printf("%.1f s: engine sender %d %s\n", now / 1000.0, i, failed ? "failed" : "good");
#endif
		}
	}
	return newFailure;
}

bool alarmUnacknowledged() {
	for (int i = 0; i < ALARM_CHANNELS; i++) {
		if (alarmNow[i] == 2 && !alarmAcked[i]) return true;
	}
	return false;
}

// The alarms of these channels (a bit each) that are on stop flashing. Returns
// the ones it was for
static_assert((int)ALARM_CHANNELS == ACK_CHANNELS && (int)ALARM_MAP == ACK_MAP && (int)ALARM_EGT == ACK_EGT && (int)ALARM_CHT == ACK_CHT, "AlarmAck.h has the same order");
uint16_t acknowledgeAlarms(uint16_t channels) {
	uint16_t taken = 0;
	for (int i = 0; i < ALARM_CHANNELS; i++) {
		if (alarmNow[i] == 2 && (channels & (1 << i))) {
			alarmAcked[i] = true;
			taken |= 1 << i;
		}
	}
	return taken;
}

// The knob: all that are on, here and on the other displays
void acknowledgeAlarmsHere() {
	alarmAck.press(acknowledgeAlarms(0xFFFF));
}

// The worst level of a group of channels (the four EGTs or CHTs)
int groupLevel(int first, int count) {
	int level = 0;
	for (int i = first; i < first + count; i++) level = max(level, alarmNow[i]);
	return level;
}

// True while an alarm not yet acknowledged has its digits blanked (in a
// group, when any of its channels is flashing)
bool alarmFlashedOff(int first, int count) {
	if ((millis() / ENGINE_FLASH_MS) % 2 == 0) return false;
	for (int i = first; i < first + count; i++) {
		if (alarmNow[i] == 2 && !alarmAcked[i]) return true;
	}
	return false;
}

// Something is wrong with the engine data, for the EFIS's amber ENGINE: the
// RDAC lost, or a failed sender (not in the first 10 s after power-up)
bool engineDataFault() {
	if (millis() < ENGINE_INHIBIT_MS) return false;
	if (!engine.rdac) return true;
	for (int i = 0; i < SENDER_CHANNELS; i++) {
		if (senderFailed[i]) return true;
	}
	return false;
}

// The worst engine alert, for the EFIS's ENGINE annunciation: 0 none,
// 1 caution, 2 alarm
int engineAlertLevel() {
	return groupLevel(0, ALARM_CHANNELS);
}

//----------------------------------------------------------------------------
// Lean mode
//----------------------------------------------------------------------------
void startLean() {
	lean.active = true;
	lean.started = millis();
	lean.peakedCount = 0;
	for (int i = 0; i < 4; i++) {
		lean.start[i] = lean.peak[i] = NAN;		// (from its first good reading, updateLean())
		lean.peaked[i] = false;
		lean.order[i] = 0;
	}
}

void stopLean() {
	lean.active = false;
}

void updateLean() {
	if (!lean.active) return;
	for (int i = 0; i < 4; i++) {
		if (!engine.hasEgt[i]) continue;
		if (isnan(lean.start[i])) lean.start[i] = lean.peak[i] = engine.egt[i];
		if (engine.egt[i] > lean.peak[i]) {
			lean.peak[i] = engine.egt[i];
		}
		if (!lean.peaked[i] && lean.peak[i] - lean.start[i] >= cylinders.leanRise && lean.peak[i] - engine.egt[i] >= cylinders.leanDrop) {
			lean.peaked[i] = true;
			lean.order[i] = ++lean.peakedCount;
		}
	}
}

#ifdef DEBUG
/*****************************************************************************
 * Engine lines from the Mac (mixed in with the CAN frames, as the knob's):
 *    !e0   simulate a cruise       !e1   alerts (low oil pressure, ...)
 *    !e2   a failed CHT 3 probe    !e3   the RDAC lost
 *    !e4   four alarms and a caution (more than the two annunciation lines)
 *    !e5   an alarm, a failed probe and two cautions
 *    !e6   nine annunciations, every kind (the alert list in two columns)
 *    !e7   a cold start: oil temperature 22 F and oil pressure HI (not failed),
 *          cold cylinders, the highest-this-flight values cleared
 *    !h86.4   set the engine hours, as SET ENGINE HOURS (kept in flash only
 *             in a build without SIMULATE)
 *****************************************************************************/
void engineDebugCommand(const char *line) {
	Serial.printf("%.1f s: engine command %s\n", millis() / 1000.0, line);
	if (line[1] == 'h') {
		engineTimes.setHours(max(lroundf(atof(line + 2) * 10), 0L));
	}
#ifdef SIMULATE
	if (line[1] == 'e') {
		engineScenario = (EngineScenario)constrain(atoi(line + 2), 0, (int)SIM_COLD_START);
		if (engineScenario == SIM_COLD_START) resetExtremes();	// a cold start begins a new flight
	}
#endif
}
#endif
