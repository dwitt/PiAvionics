/*****************************************************************************
 * InstrumentStatus.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * What the module heartbeats (0x701 IMU, 0x702 AIR, 0x703 GPS) mean for the
 * display, following the Pi EFIS's instrumentStatus.mjs (and
 * EFIS/docs/MODULE_STATUS_PLAN.md):
 *
 *    - ALIGNING: while the IMU is starting (heartbeat state 0, or up for 5 s
 *      or less) and for 3 s after its attitude first arrives, the attitude,
 *      heading and slip are not shown, without red X's: ALIGNING is shown in
 *      amber over the attitude instead (G5 1.3). A start that gives no
 *      attitude for 15 s is a failure and the red X's take over.
 *    - Heading with the magnetometer lost (IMU sensors bit 1 clear): the gyro
 *      only heading stays on the tape, dimmed, under a red X for 5 minutes,
 *      then it is blanked (David's decision 1).
 *    - Annunciations: short warnings (red) and cautions (amber) in a stack at
 *      the bottom of the attitude area, warnings at the top. A new one flashes
 *      for 5 s, then stays steady. ENGINE (red or amber) for an engine alarm
 *      or caution from the engine pages' data (EngineData.ino), and amber for
 *      a failed sender or the RDAC lost.
 *
 * The heartbeat layout (Protocol/can_messages.yaml 0x701): byte 0 module
 * number, 1-3 version, 4 state (0 starting, 1 OK, 2 degraded, 3 failed),
 * 5 sensors mask (1 = good), 6-7 uptime in seconds.
 *****************************************************************************/

#define HEARTBEAT_TIMEOUT_MS		3000	// no heartbeat for this long: the module is missing
#define NO_DATA_TIMEOUT_MS			400		// no CAN frames at all for this long: NO DATA. Shorter than
											// every message's timeout, so a dead bus shows NO DATA alone
											// (about 75 frames a second arrive, so 0.4 s of nothing is
											// never a quiet moment)
#define STARTUP_QUIET_MS			3000	// no annunciations this soon after the display starts
#define DATA_BACK_QUIET_MS			1500	// nor this soon after NO DATA clears (every module's
											// first frame and heartbeat arrive in this time)
#define ALIGN_UPTIME_SECONDS		5		// an IMU up this short is still starting
#define ALIGN_SETTLE_MS				3000	// ALIGNING lasts this long after the attitude arrives
#define ALIGN_GIVE_UP_MS			15000	// a start with no attitude for this long is a failure
#define GYRO_HEADING_BLANK_SECONDS	300		// gyro only heading blanked after this long
#define RESTART_CAUTION_SECONDS		8		// MODULE RESTARTED stays up this long
#define ANNUNCIATION_MAX_LINES		3		// more than this are not shown (warnings come first)
#define FLASH_SECONDS				5		// a new annunciation flashes this long
#define FLASH_CHANGES_PER_SECOND	3		// on/off changes a second while flashing

// The sensor bits in each module's heartbeat
#define IMU_GYRO_ACCEL		0x01
#define IMU_MAGNETOMETER	0x02
#define IMU_CALIBRATION		0x04
#define AIR_PITOT			0x01
#define AIR_AOA				0x02
#define AIR_STATIC			0x04
#define AIR_OAT				0x08
#define GPS_NMEA			0x01

//----------------------------------------------------------------------------
// What the last heartbeat from each module said (index = module number:
// 0 the Pi EFIS, 1 IMU, 2 AIR, 3 GPS)
//----------------------------------------------------------------------------
enum { MODULE_EFIS = 0, MODULE_IMU = 1, MODULE_AIR = 2, MODULE_GPS = 3, MODULE_COUNT = 4 };
struct Module {
	uint32_t heardAt;		// millis() of the last heartbeat, 0 for never
	uint8_t version[3];
	uint8_t state;
	uint8_t sensors;
	uint16_t uptime;		// seconds
	uint32_t restartedAt;	// millis() when its uptime last went backwards, 0 for never
};
static Module modules[MODULE_COUNT] = {};

// The gyro only heading: when the magnetometer was first reported lost (0 = it is not)
static uint32_t gyroOnlySince = 0;

// The ALIGNING state (as instrumentStatus.mjs _updateAligning)
static uint32_t alignStart = 0;			// 0 = not aligning
static uint32_t alignSettleEnd = 0;		// 0 = the attitude has not arrived yet
static bool alignGaveUp = false;

//----------------------------------------------------------------------------
// The annunciations, warnings first, in the order they are stacked
//----------------------------------------------------------------------------
enum AnnunciationId {
	ANN_NO_DATA, ANN_NO_AIR_DATA, ANN_PITOT, ANN_STATIC, ANN_NO_IMU, ANN_ATT_FAIL, ANN_ENGINE,	// warnings
	ANN_ENGINE_CAUTION, ANN_OAT, ANN_AOA, ANN_HDG_GYRO, ANN_IMU_NO_CAL, ANN_GPS_NO_DATA, ANN_MODULE_RESTARTED,
	ANN_SAME_NUMBER, ANN_SETTINGS_DIFFER,	// cautions
	ANN_COUNT
};
const char *const ANNUNCIATION_TEXT[ANN_COUNT] = {
	"NO DATA", "NO AIR DATA", "PITOT", "STATIC", "NO IMU", "ATT FAIL", "ENGINE",
	"ENGINE", "OAT", "AOA", "HDG GYRO", "IMU NO CAL", "GPS NO DATA", "MODULE RESTARTED",
	"SAME DISPLAY NO.", "SETTINGS DIFFER"
};
#define FIRST_CAUTION	ANN_ENGINE_CAUTION
static bool annunciationOn[ANN_COUNT] = {};
static uint32_t annunciationSince[ANN_COUNT] = {};	// when it came on, for the flashing

/*****************************************************************************
 * A heartbeat has arrived (called by handleCanFrame)
 *****************************************************************************/
void heartbeatHeard(int number, const uint8_t *b) {
	if (number < 0 || number >= MODULE_COUNT || b[0] != number) {
		return;
	}
	Module &m = modules[number];
	uint16_t uptime = (uint16_t)int16At(b, 6);
	if (m.heardAt != 0 && uptime < m.uptime) {
		m.restartedAt = stampFor(true);			// the module restarted
	}
	m.heardAt = stampFor(true);
	memcpy(m.version, b + 1, 3);
	m.state = b[4];
	m.sensors = b[5];
	m.uptime = uptime;

	// The gyro only heading's clock: from the first heartbeat that says the
	// magnetometer is lost, until one says it is back
	if (number == MODULE_IMU) {
		if (m.sensors & IMU_MAGNETOMETER) {
			gyroOnlySince = 0;
		} else if (gyroOnlySince == 0) {
			gyroOnlySince = stampFor(true);
		}
	}
}

// A module whose heartbeat has arrived in the last HEARTBEAT_TIMEOUT_MS
bool modulePresent(int number) {
	return fresh(modules[number].heardAt, HEARTBEAT_TIMEOUT_MS);
}
// A module that is not present (but not in the first few seconds after the
// display starts, before any heartbeat could have arrived)
bool moduleMissing(int number) {
	return !modulePresent(number) && millis() > HEARTBEAT_TIMEOUT_MS;
}

/*****************************************************************************
 * Work out ALIGNING, the heading's look and the annunciations. Called once a
 * frame after updateValidity(); it can take away the attitude, heading and
 * slip while the IMU is aligning.
 *****************************************************************************/
void updateStatus() {
	uint32_t now = millis();
	bool active[ANN_COUNT] = {};
	bool busQuiet = false;		// nothing on the bus, or the frames have only just come back

#ifdef SIMULATE
	aligning = false;
	headingStatus = { true, false, false };
#else
	//------------------------------------------------------------------------
	// Heading: with the magnetometer lost the number is dimmed under the X,
	// then blanked
	//------------------------------------------------------------------------
	const Module &imu = modules[MODULE_IMU];
	bool imuPresent = modulePresent(MODULE_IMU);
	bool gyroOnly = valid.heading && imuPresent && gyroOnlySince != 0;
	bool blanked = gyroOnly && now - gyroOnlySince >= GYRO_HEADING_BLANK_SECONDS * 1000UL;
	headingStatus.show = valid.heading && !blanked;
	headingStatus.dim = gyroOnly && !blanked;
	headingStatus.flag = !valid.heading || gyroOnly;

	//------------------------------------------------------------------------
	// ALIGNING (as instrumentStatus.mjs _updateAligning)
	//------------------------------------------------------------------------
	bool starting = imuPresent && (imu.state == 0 || imu.uptime <= ALIGN_UPTIME_SECONDS);
	if (!starting) {
		alignGaveUp = false;
	}
	if (!imuPresent) {
		alignStart = 0;
		alignSettleEnd = 0;
	} else if (starting && !alignGaveUp) {
		if (alignStart == 0) alignStart = stampFor(true);
		if (imu.state == 0) alignSettleEnd = 0;			// still starting: the settle has not begun
	}
	if (alignStart != 0 && alignSettleEnd == 0 && imu.state != 0 && valid.attitude) {
		alignSettleEnd = max(now + ALIGN_SETTLE_MS, 1UL);	// the attitude has arrived: settle
	}
	if (alignStart != 0) {
		bool settled = alignSettleEnd != 0 && (int32_t)(now - alignSettleEnd) >= 0;
		bool gaveUp = alignSettleEnd == 0 && now - alignStart >= ALIGN_GIVE_UP_MS;
		if ((settled && !starting) || gaveUp) {
			if (gaveUp) alignGaveUp = true;
			alignStart = 0;
			alignSettleEnd = 0;
		}
	}
	aligning = (alignStart != 0);
	if (aligning) {
		// not shown, but not failed either: no red X's
		valid.attitude = false;
		valid.heading = false;
		valid.slip = false;
		headingStatus = { false, false, false };
	}

	//------------------------------------------------------------------------
	// Annunciations
	//------------------------------------------------------------------------
	static uint32_t dataBackAt = 0;			// when the frames started arriving again
	if (!fresh(lastFrameTime, NO_DATA_TIMEOUT_MS)) {
		// Nothing on the bus at all (or the bridge from the Mac stopped):
		// everything has failed, and this says why
		active[ANN_NO_DATA] = true;
		busQuiet = true;
		dataBackAt = 0;
	} else if (dataBackAt == 0 || now - dataBackAt < DATA_BACK_QUIET_MS) {
		// The frames have only just started arriving: wait for the first of
		// each before announcing anything missing
		busQuiet = true;
		if (dataBackAt == 0) dataBackAt = stampFor(true);
	} else {
		// AIR module
		const Module &air = modules[MODULE_AIR];
		if (moduleMissing(MODULE_AIR) || !fresh(frameTimeAirData, AIR_DATA_TIMEOUT_MS)) {
			active[ANN_NO_AIR_DATA] = true;
		} else if (modulePresent(MODULE_AIR)) {
			active[ANN_PITOT] = !(air.sensors & AIR_PITOT);
			active[ANN_STATIC] = !(air.sensors & AIR_STATIC);
			active[ANN_OAT] = !(air.sensors & AIR_OAT) || !fresh(frameTimeOat, OAT_TIMEOUT_MS);
			active[ANN_AOA] = !(air.sensors & AIR_AOA);
		}

		// IMU (nothing while aligning: ALIGNING is shown over the attitude)
		if (aligning) {
		} else if (moduleMissing(MODULE_IMU) || !fresh(frameTimeAttitude, AHRS_TIMEOUT_MS)) {
			active[ANN_NO_IMU] = true;
		} else if (imuPresent) {
			if (!(imu.sensors & IMU_GYRO_ACCEL)) {
				active[ANN_ATT_FAIL] = true;
			} else if (gyroOnlySince != 0) {
				active[ANN_HDG_GYRO] = true;
			}
			active[ANN_IMU_NO_CAL] = !(imu.sensors & IMU_CALIBRATION);
		}

		// GPS (no fix is not announced: the readouts show dashes)
		active[ANN_GPS_NO_DATA] = moduleMissing(MODULE_GPS) ||
			(modulePresent(MODULE_GPS) && !(modules[MODULE_GPS].sensors & GPS_NMEA));

		// A module restarted (its uptime went backwards)
		for (int i = 1; i < MODULE_COUNT; i++) {
			if (modules[i].restartedAt != 0 && now - modules[i].restartedAt < RESTART_CAUTION_SECONDS * 1000UL) {
				active[ANN_MODULE_RESTARTED] = true;
			}
		}
	}

	// Nothing announced in the first seconds, while the first frames arrive
	if (now < STARTUP_QUIET_MS) {
		memset(active, 0, sizeof(active));
	}
#endif

	// An engine alarm or caution (EngineData.ino): ENGINE in red or amber, so
	// the pilot knows to switch to the engine pages (a hold of the knob). Amber
	// too for a failed sender or the RDAC lost (but not with NO DATA, which
	// says it already)
	int engineLevel = engineAlertLevel();
	active[ANN_ENGINE] = (engineLevel == 2);
	active[ANN_ENGINE_CAUTION] = (engineLevel == 1) || (engineLevel == 0 && !busQuiet && engineDataFault());

	// Settings changed on two displays while they were apart: to be chosen in
	// the settings, so only shown on the ground
	active[ANN_SAME_NUMBER] = sameNumberHeard();
	active[ANN_SETTINGS_DIFFER] = anySpeedsDiffer() && !inFlight;

	// Note when each one came on (it flashes for FLASH_SECONDS); one that went
	// away flashes again if it comes back. (ENGINE for an alarm flashes until that is
	// acknowledged, drawAnnunciations())
	for (int i = 0; i < ANN_COUNT; i++) {
		if (active[i] && !annunciationOn[i]) {
			annunciationSince[i] = now;
		}
#ifdef DEBUG
		if (active[i] != annunciationOn[i]) {
			Serial.printf("%.1f s: %s %s\n", now / 1000.0, ANNUNCIATION_TEXT[i], active[i] ? "on" : "off");
		}
#endif
		annunciationOn[i] = active[i];
	}
#ifdef DEBUG
	static bool wasAligning = false;
	if (aligning != wasAligning) {
		Serial.printf("%.1f s: ALIGNING %s\n", now / 1000.0, aligning ? "on" : "off");
		wasAligning = aligning;
	}
#endif
}

/*****************************************************************************
 * Draw the annunciations: up to ANNUNCIATION_MAX_LINES, centred at the bottom
 * of the attitude area just above the bottom row of boxes, the stack growing
 * upwards with the warnings at the top (as the Pi EFIS, decision 4). Each is
 * a line of bold text, red or amber, in a black pill. On the HSI the stack starts
 * under the CDI's scale and grows downwards, so that it never covers a value.
 *****************************************************************************/
void drawAnnunciations() {
	// The ones to show, in stacking order (warnings first)
	int shown[ANNUNCIATION_MAX_LINES];
	int count = 0;
	for (int i = 0; i < ANN_COUNT && count < ANNUNCIATION_MAX_LINES; i++) {
		if (annunciationOn[i]) {
			shown[count++] = i;
		}
	}

	const int lineHeight = 24;
	const int lineGap = 3;
	const int bottom = PITCH_CLIP_BOTTOM - 3;		// the bottom of the lowest pill
	canvas->setFont(&FreeSansBold12pt7b);
	uint32_t now = millis();

	for (int line = 0; line < count; line++) {
		int id = shown[line];
		// flashing: on and off for the first few seconds, the red ENGINE until
		// its alarms are acknowledged (on any display)
		uint32_t age = now - annunciationSince[id];
		bool flashing = id == ANN_ENGINE ? alarmUnacknowledged() : age < FLASH_SECONDS * 1000UL;
		if (flashing && (age * FLASH_CHANGES_PER_SECOND / 1000) % 2 == 1) {
			continue;
		}
		const char *text = ANNUNCIATION_TEXT[id];
		int16_t bx, by;
		uint16_t bw, bh;
		canvas->getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
		int pillWidth = bw + 20;
		int pillTop = displayMode == MODE_HSI ? HSI_WARNINGS_TOP + line * (lineHeight + lineGap)
			: bottom - (count - line) * (lineHeight + lineGap) + lineGap;
		int pillLeft = CENTRE_X - pillWidth / 2;
		canvas->fillRoundRect(pillLeft, pillTop, pillWidth, lineHeight, 6, rgb565(OUTLINE_COLOUR));
		canvas->setTextColor(rgb565(id < FIRST_CAUTION ? WARNING_COLOUR : CAUTION_COLOUR));
		canvas->setCursor(CENTRE_X - bw / 2 - bx, pillTop + (lineHeight - bh) / 2 - by);
		canvas->print(text);
	}
}
