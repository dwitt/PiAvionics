/*****************************************************************************
 * CanInput.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The flight data from the CAN bus: handleCanFrame() decodes one CAN frame
 * into the display's variables (pitch, roll, airspeed, ...). The formats are
 * those of CAN Reference/Can Docs.md, decoded the same way as the Pi EFIS
 * server (aio_server.py) and the Backup_Display.
 *
 * The frames come from the ESP32's own CAN controller (TWAI) through an
 * Adafruit CAN Pal transceiver (TJA1051T/3) on the Qualia's A1 (GPIO16, to
 * the CAN Pal's TX) and A0 (GPIO17, to its RX), or the Waveshare board's
 * UART header (TXD GPIO43, RXD GPIO44), at 250 kbit/s like the rest
 * of the bus. readCanFrames() (once a frame of the display) gives each one
 * to handleCanFrame().
 *
 * Built with SERIAL_CAN_BRIDGE instead (no transceiver), the frames come from
 * the Mac over the USB serial port: can_bridge.sh on the Mac runs candump on
 * the Pi EFIS and sends every frame of the Pi's bus here as one line of
 * text, in candump's own format:
 *    028#0000590100000000
 * (the ID in hex, a #, then the data bytes in hex).
 *
 * Each value also has a time it last arrived good. updateValidity() (once a
 * frame) uses those times to fill in "valid" (see BackupEFIS.ino), following
 * the Pi EFIS's rules (EFIS/docs/MODULE_STATUS_PLAN.md):
 *    - a value sent as 0x7FFF (the "no value" marker) fails at once
 *    - a value whose message stops arriving fails after the message's
 *      timeout (David's decision 8): 0.5 s for attitude, slip and air data,
 *      1.5 s for OAT and static pressure, 3.5 s for the GPS
 *    - every value is failed from start up until it first arrives
 * The value itself is left at its last good number (it is not drawn while
 * failed).
 *****************************************************************************/

//----------------------------------------------------------------------------
// The CAN message IDs (CAN Reference/Can Docs.md)
//----------------------------------------------------------------------------
const uint16_t ID_AIR_DATA = 0x28;			// airspeed (kt), altitude (ft), vertical speed (ft/min)
const uint16_t ID_OAT = 0x2A;				// outside air temperature (C x 10)
const uint16_t ID_STATIC_PRESSURE = 0x2B;	// static pressure (hPa x 10), ...
const uint16_t ID_QNH_FIRST = 0x2C;			// the shared QNH, from any device, 0x2C to 0x33
const uint16_t ID_QNH_LAST = 0x33;
const uint16_t ID_AHRS_ORIENT = 0x48;		// heading, pitch, roll, turn rate (degrees x 10)
const uint16_t ID_AHRS_ACCEL = 0x49;		// acceleration X, Y, Z (m/s^2 x 100)
const uint16_t ID_GPS_SPEED_TRACK = 0x64;	// ground speed (kt), GPS altitude (ft), true and magnetic track (degrees)
const uint16_t ID_GPS_STATUS = 0x65;		// fix quality, fix 3D, satellites, HDOP, VDOP
const uint16_t ID_TIME_SYNC = 0x66;			// year, month, day, hour, minute, second (UTC)
const uint16_t ID_RAW_GYRO = 0x84;			// gyro X, Y, Z (deg/s x 100) and the time, only while asked for (askForExtraData())
const uint16_t ID_RAW_ACCEL = 0x85;			// accelerometer X, Y, Z (0.002 m/s^2), the same
const uint16_t ID_RAW_MAG = 0x86;			// magnetometer X, Y, Z (uT x 100), the same
const uint16_t ID_CLEAN_MAG = 0x87;			// the same with no calibration at all
const uint16_t ID_COMPASS_COMMAND = 0x24;	// to the IMU, from the compass page of a round display
const uint16_t ID_COMPASS_ANSWER = 0x88;	// which compass calibration the IMU uses, and its answers
const uint16_t ID_HEARTBEAT_EFIS = 0x700;	// heartbeats: 0x700 the Pi EFIS, 0x701 IMU, 0x702 AIR, 0x703 GPS
const uint16_t ID_HEARTBEAT_GPS = 0x703;

const int16_t NO_VALUE = 0x7FFF;			// the "no value" marker
const int32_t NO_VALUE_32 = 0x7FFFFFFF;

// Turn rate from the AHRS, degrees a second (not shown yet)
static float turnRate = 0.0;

// The active waypoint of the Pi EFIS's flight plan
static NavData navData;

//----------------------------------------------------------------------------
// How long each message may be missing before its values fail (milliseconds)
//----------------------------------------------------------------------------
#define AHRS_TIMEOUT_MS			500		// 0x48, 0x49
#define AIR_DATA_TIMEOUT_MS		500		// 0x28
#define OAT_TIMEOUT_MS			1500	// 0x2A
#define STATIC_TIMEOUT_MS		1500	// 0x2B
#define GPS_TIMEOUT_MS			3500	// 0x64 (the GPS stops sending it without a fix)

// When each value last arrived good (millis()), 0 for never or a marker
static uint32_t timeAttitude = 0, timeHeading = 0, timeSlip = 0;
static uint32_t timeAirspeed = 0, timeAltitude = 0, timeVerticalSpeed = 0;
static uint32_t timeOat = 0, timeTrueAirspeed = 0, timeStaticPressure = 0, timeGps = 0, timeUtc = 0;
// When a frame of each kind last arrived at all (with or without markers),
// for the annunciations (InstrumentStatus.ino), and any frame at all
static uint32_t frameTimeAirData = 0, frameTimeAttitude = 0, frameTimeOat = 0;
static uint32_t lastFrameTime = 0;			// a QNH frame has arrived (the QNH is a setting: it never fails once known)

// The time to store for a value: the frame's value if it is good, 0 if it is
// the marker (so it fails at once). millis() is never stored as 0.
uint32_t stampFor(bool good) {
	return good ? max(millis(), (unsigned long)1) : 0;
}

// True if a value arrived good within the last timeout milliseconds
bool fresh(uint32_t time, uint32_t timeout) {
	return time != 0 && millis() - time <= timeout;
}

// The GPS says how good its fix is (0x65), with or without one
bool gpsStatusFresh() {
	return fresh(timeGpsStatus, GPS_TIMEOUT_MS);
}

/*****************************************************************************
 * The clock counts on from the last GPS time (0x66) with this display's own
 * timer, so it keeps running without the GPS (as the Pi EFIS). There is no
 * time until the first one after power-up. Called once a frame.
 *****************************************************************************/
static time_t utcAtLastFrame = 0;			// the time in the last 0x66, seconds since 1970 (it came in at timeUtc)

void clockHeard(const uint8_t *b) {
	// Bytes: year - 2000, month, day, hour, minute, second
	if (b[1] < 1 || b[1] > 12 || b[2] < 1 || b[2] > 31 || b[3] > 23 || b[4] > 59 || b[5] > 60) {
		return;								// not a time
	}
	struct tm t = {};
	t.tm_year = 100 + b[0];
	t.tm_mon = b[1] - 1;
	t.tm_mday = b[2];
	t.tm_hour = b[3];
	t.tm_min = b[4];
	t.tm_sec = b[5];
	utcAtLastFrame = mktime(&t);			// (no time zone is set on this board: UTC)
	timeUtc = stampFor(true);
}

void countClock() {
	if (timeUtc == 0) {
		return;
	}
	time_t now = utcAtLastFrame + (millis() - timeUtc) / 1000;
	struct tm t;
	gmtime_r(&now, &t);
	utcDateBytes[0] = t.tm_year - 100;
	utcDateBytes[1] = t.tm_mon + 1;
	utcDateBytes[2] = t.tm_mday;
	utcDateBytes[3] = t.tm_hour;
	utcHour = t.tm_hour;
	utcMinute = t.tm_min;
}

/*****************************************************************************
 * Work out which values can be trusted (fills in "valid"). Called once a
 * frame, before drawing. Simulated data is always valid.
 *****************************************************************************/
void updateValidity() {
#ifdef SIMULATE
	valid = { true, true, true, true, true, true, true, true, true, true, true, true };
#else
	valid.attitude = fresh(timeAttitude, AHRS_TIMEOUT_MS);
	valid.heading = fresh(timeHeading, AHRS_TIMEOUT_MS);
	valid.slip = fresh(timeSlip, AHRS_TIMEOUT_MS);
	valid.airspeed = fresh(timeAirspeed, AIR_DATA_TIMEOUT_MS);
	valid.altitude = fresh(timeAltitude, AIR_DATA_TIMEOUT_MS);
	valid.verticalSpeed = fresh(timeVerticalSpeed, AIR_DATA_TIMEOUT_MS);
	valid.oat = fresh(timeOat, OAT_TIMEOUT_MS);
	valid.trueAirspeed = valid.airspeed && fresh(timeTrueAirspeed, OAT_TIMEOUT_MS);
	valid.staticPressure = fresh(timeStaticPressure, STATIC_TIMEOUT_MS);
	valid.gps = fresh(timeGps, GPS_TIMEOUT_MS);
	countClock();
	valid.utc = timeUtc != 0;
	valid.qnh = qnhIsSet;
#endif
}

// Little endian numbers in a frame's data bytes
int16_t int16At(const uint8_t *b, int i) {
	return (int16_t)(b[i] | (b[i + 1] << 8));
}
int32_t int32At(const uint8_t *b, int i) {
	return (int32_t)((uint32_t)b[i] | ((uint32_t)b[i + 1] << 8) | ((uint32_t)b[i + 2] << 16) | ((uint32_t)b[i + 3] << 24));
}

// Is this frame our own, coming back? Only the serial bridge does that. On the real bus a display never hears itself: a
// frame with our number is another round display set to the same number, and counts like any other's (the screen says
// SAME DISPLAY NO.).
bool ownEcho(uint16_t id, uint16_t ownId) {
#ifdef SERIAL_CAN_BRIDGE
	return id == ownId;
#else
	return false;
#endif
}

/*****************************************************************************
 * Decode one CAN frame (8 data bytes) into the display's variables. Frames
 * this display does not use are ignored.
 *****************************************************************************/
void handleCanFrame(uint16_t id, const uint8_t *b) {
	canFrameCount++;
	lastFrameTime = stampFor(true);

	if (id == ID_AIR_DATA) {
		// The altitude is already corrected with the QNH by the AIR module.
		// It is 4 bytes (2 to 5), as aio_server.py reads it ("<hlh").
		int16_t speed = int16At(b, 0);
		int32_t feet = int32At(b, 2);
		int16_t climb = int16At(b, 6);
		frameTimeAirData = stampFor(true);
		if (speed != NO_VALUE) airspeed = speed;
		if (feet != NO_VALUE_32) altitude = feet;
		if (climb != NO_VALUE) verticalSpeed = climb;
		timeAirspeed = stampFor(speed != NO_VALUE);
		timeAltitude = stampFor(feet != NO_VALUE_32);
		timeVerticalSpeed = stampFor(climb != NO_VALUE);

	} else if (id == ID_OAT) {
		int16_t tenths = int16At(b, 0);
		frameTimeOat = stampFor(true);
		if (tenths != NO_VALUE) oat = tenths / 10.0;
		timeOat = stampFor(tenths != NO_VALUE);
		// The true airspeed, x 10. 0 is standing still, or an AIR module from
		// before 1.0.42, which does not send it
		int16_t tas = int16At(b, 3);
		bool good = (tas != NO_VALUE && tas > 0);
		if (good) trueAirspeed = tas / 10.0;
		timeTrueAirspeed = stampFor(good);

	} else if (id == ID_STATIC_PRESSURE) {
		int16_t tenths = int16At(b, 0);
		if (tenths != NO_VALUE) staticPressure = tenths / 10.0;
		timeStaticPressure = stampFor(tenths != NO_VALUE);
		qnhAirReport(b);							// the QNH the AIR module uses (Qnh.ino)

	} else if (id >= ID_QNH_FIRST && id <= ID_QNH_LAST) {
		qnhHeard(id, b);							// see Qnh.ino

	} else if (id == ID_AHRS_ORIENT) {
		// Already in the aircraft's directions (as the Pi EFIS uses them)
		int16_t h = int16At(b, 0), p = int16At(b, 2), r = int16At(b, 4), t = int16At(b, 6);
		frameTimeAttitude = stampFor(true);
		if (h != NO_VALUE) heading = h / 10.0;
		if (p != NO_VALUE) pitch = p / 10.0;
		if (r != NO_VALUE) roll = r / 10.0;
		if (t != NO_VALUE) turnRate = t / 10.0;
		timeAttitude = stampFor(p != NO_VALUE && r != NO_VALUE);
		timeHeading = stampFor(h != NO_VALUE);

	} else if (id == ID_AHRS_ACCEL) {
		// The slip: the angle of the sideways acceleration to the vertical one,
		// as the Pi EFIS (slipAngle() in slipBall.mjs). The vertical is about
		// +981 when sitting level. The IMU has already smoothed them.
		int16_t y = int16At(b, 2), z = int16At(b, 4);
		bool good = (y != NO_VALUE && z != NO_VALUE);
		if (good) slip = (y == 0 && z == 0) ? 0 : atanf((float)y / z) * RAD_TO_DEG;
		timeSlip = stampFor(good);

	} else if (id == ID_GPS_SPEED_TRACK) {
		int16_t speed = int16At(b, 0), feet = int16At(b, 2), magTrack = int16At(b, 6);
		if (speed != NO_VALUE) groundSpeed = speed;
		if (feet != NO_VALUE) gpsAltitude = feet;
		if (magTrack != NO_VALUE) track = magTrack;
		// (the GPS has no markers: without a fix it stops sending this frame)
		timeGps = stampFor(speed != NO_VALUE && feet != NO_VALUE);

	} else if (id == ID_GPS_STATUS) {
		// Bytes: fix quality, fix 3D (1 none, 2 2D, 3 3D), satellites, declination,
		// HDOP x 100, VDOP x 100
		gpsFixQuality = b[0];
		gpsFix3d = b[1];
		gpsSatellites = b[2];
		gpsDeclination = (int8_t)b[3];
		gpsHdop = (uint16_t)int16At(b, 4) / 100.0;
		gpsVdop = (uint16_t)int16At(b, 6) / 100.0;
		timeGpsStatus = stampFor(true);

	} else if (id == ID_TIME_SYNC) {
		clockHeard(b);

	} else if (id == ID_RAW_GYRO) {
		compassGyro(b);							// the turn test on the compass page (CompassCal.ino)

	} else if (id == ID_RAW_ACCEL) {
		compassAccel(b);

	} else if (id == ID_RAW_MAG) {
		compassNowReading(b);

	} else if (id == ID_CLEAN_MAG) {
		compassReading(b);						// the compass calibration page (CompassCal.ino)

	} else if (id == ID_COMPASS_COMMAND) {
		compassOtherDisplay(b);					// another round display's

	} else if (id == ID_COMPASS_ANSWER) {
		compassAnswer(b);

	} else if (id >= ID_HEARTBEAT_EFIS && id <= ID_HEARTBEAT_GPS) {
		heartbeatHeard(id - 0x700, b);			// see InstrumentStatus.ino

	} else if (id >= ID_SETTINGS_SUMMARY && id <= ID_SETTINGS_LAST) {
		roundDisplayHeard(id);					// (ScreenPage.ino)
		settingsShare.heard(id, b, millis());	// the settings the displays share (SettingsShare.h, Speeds.ino)

	} else if (id >= ID_LIVE && id <= ID_LIVE_LAST) {
		if (!ownEcho(id, liveValues.id())) liveHeard(b);	// the pitch offset and the bugs (LiveValues.h, Speeds.ino)

	} else if (id >= ID_TIMES && id <= ID_TIMES_LAST) {
		if (!ownEcho(id, engineTimes.id())) engineTimes.heard(b, millis());	// the engine hours (EngineTimes.h)

	} else if (id >= ID_ACK && id <= ID_ACK_LAST) {
		if (!ownEcho(id, alarmAck.id())) acknowledgeAlarms(AlarmAck::heard(b));	// acknowledged on another display (AlarmAck.h)

	} else if (id >= ID_NAV_WAYPOINT && id <= ID_NAV_BEARING) {
		navData.heard(id, b, millis());			// the active waypoint (NavData.h)

	} else if (id >= 0x201 && id <= 0x209) {
		handleRdacFrame(id, b);					// the engine (MGL RDAC XF), see EngineData.ino
	}
}

// The data bytes a frame has (Protocol/can_messages.yaml and mgl_can_messages.yaml): 8, but the RDAC's supply frame has
// 4. A shorter one is not read at all: its missing bytes would count as 0, a good 0 knots or 0 feet.
int frameLength(uint16_t id) {
	return id == 0x207 ? 4 : 8;
}

#ifndef SERIAL_CAN_BRIDGE
/*****************************************************************************
 * The CAN controller (TWAI). canSetup() starts it (in setup()); readCanFrames()
 * takes the frames that have arrived, never waiting, and restarts the
 * controller if too many errors took it off the bus (bus off), for example
 * with the bus cable unplugged.
 *****************************************************************************/
#ifdef BOARD_WAVESHARE_2_8C
#define CAN_TX_PIN			43		// TXD on the Waveshare's UART header, to the CAN Pal's TX
#define CAN_RX_PIN			44		// RXD on the UART header, to the CAN Pal's RX (only while the
									// board's UART USB-C port is unplugged: it switches these pins)
#else
#define CAN_TX_PIN			16		// A1 on the Qualia, to the CAN Pal's TX
#define CAN_RX_PIN			17		// A0 on the Qualia, to the CAN Pal's RX
#endif
#define CAN_RX_QUEUE		64		// frames kept between two display frames (about 20 arrive in 50 ms)
#define CAN_TX_QUEUE		8

static bool canStarted = false;
static uint32_t canSendFailures = 0;	// for the debug print

// A simulation only listens: the controller cannot send anything, so its made up QNH never reaches the other displays
// (see also canSend())
#ifdef SIMULATE
#define CAN_MODE			TWAI_MODE_LISTEN_ONLY
#else
#define CAN_MODE			TWAI_MODE_NORMAL
#endif

void canSetup() {
	twai_general_config_t general = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)CAN_TX_PIN, (gpio_num_t)CAN_RX_PIN, CAN_MODE);
	general.rx_queue_len = CAN_RX_QUEUE;
	general.tx_queue_len = CAN_TX_QUEUE;
	twai_timing_config_t timing = TWAI_TIMING_CONFIG_250KBITS();
	twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();

	canStarted = twai_driver_install(&general, &timing, &filter) == ESP_OK && twai_start() == ESP_OK;
	Serial.println(!canStarted ? "CAN failed to start" : CAN_MODE == TWAI_MODE_NORMAL ? "CAN started" : "CAN started, listening only (SIMULATE)");
}

void readCanFrames() {
	if (!canStarted) {
		return;
	}
	twai_message_t message;
#ifdef CAN_LOGGER
	while (logNextFrame(message)) {		// the logger takes them from the controller (CanLogger.ino)
#else
	while (twai_receive(&message, 0) == ESP_OK) {
#endif
		// Only the bus's own frames: 11 bit IDs with all their data
		if (message.extd || message.rtr || message.data_length_code < frameLength(message.identifier)) {
			continue;
		}
		uint8_t data[8] = {};
		memcpy(data, message.data, min((int)message.data_length_code, 8));
		handleCanFrame(message.identifier, data);
	}

	// Back on the bus after a bus off: recover, then start again
	twai_status_info_t status;
	if (twai_get_status_info(&status) == ESP_OK) {
		if (status.state == TWAI_STATE_BUS_OFF) {
			twai_initiate_recovery();
		} else if (status.state == TWAI_STATE_STOPPED) {
			twai_start();
		}
	}
}

#ifdef DEBUG
// The controller's state and error counts, for the debug print
void canStatusText(char *text, size_t size) {
	twai_status_info_t status;
	if (!canStarted || twai_get_status_info(&status) != ESP_OK) {
		snprintf(text, size, "CAN not started");
		return;
	}
	const char *states[] = { "stopped", "running", "bus off", "recovering" };
	snprintf(text, size, "CAN %s, %lu missed, %lu bus errors, %lu send failures",
		status.state <= TWAI_STATE_RECOVERING ? states[status.state] : "?",
		(unsigned long)status.rx_missed_count, (unsigned long)status.bus_error_count,
		(unsigned long)canSendFailures);
}
#endif
#endif

#if defined(SERIAL_CAN_BRIDGE) || defined(DEBUG)
/*****************************************************************************
 * Read the lines the Mac sends over the USB serial port: with DEBUG the
 * commands starting with ! (engine simulation, knob), and with
 * SERIAL_CAN_BRIDGE the frames (see the top of this file). Called once a
 * frame of the display; it takes whatever has arrived and never waits. Lines
 * that are not a whole frame are skipped.
 *****************************************************************************/
int hexDigit(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

void readSerialLines() {
	static char line[40];
	static int length = 0;

	while (Serial.available() > 0) {
		char c = Serial.read();
		if (c != '\n' && c != '\r') {
			if (length < (int)sizeof(line) - 1) {
				line[length++] = c;
			}
			continue;
		}
		// The end of a line: decode it
		line[length] = 0;
		int used = length;
		length = 0;
		if (used == 0) {
			continue;
		}
#ifdef DEBUG
		if (line[0] == '!') {
			if (line[1] == 'e' || line[1] == 'h') {
				engineDebugCommand(line);	// the engine simulation and hours (EngineData.ino)
			} else {
				knobDebugCommand(line);		// the knob, worked from the Mac (UserInput.ino)
			}
			continue;
		}
#endif

#ifdef SERIAL_CAN_BRIDGE
		// The ID, in hex, up to the #
		int i = 0;
		uint16_t id = 0;
		while (i < used && line[i] != '#') {
			int d = hexDigit(line[i++]);
			if (d < 0) {
				break;
			}
			id = (id << 4) | d;
		}
		if (i >= used || line[i] != '#') {
			continue;
		}
		i++;

		// The data bytes, two hex digits each
		uint8_t data[8] = {};
		int count = 0;
		bool good = true;
		while (i + 1 < used && count < 8) {
			int high = hexDigit(line[i]), low = hexDigit(line[i + 1]);
			if (high < 0 || low < 0) {
				good = false;
				break;
			}
			data[count++] = (high << 4) | low;
			i += 2;
		}
		if (good && count >= frameLength(id)) {
			handleCanFrame(id, data);
		}
#endif
	}
}
#endif

/*****************************************************************************
 * Send a CAN frame (8 data bytes), never waiting: if the controller's queue
 * is full the frame is dropped (the senders repeat). With SERIAL_CAN_BRIDGE
 * it goes to the Mac as a line of text, "TX 02F#E4031C2E00000000", and
 * can_bridge.sh sends it on the Pi's bus. A simulation (SIMULATE) sends
 * nothing.
 *****************************************************************************/
void canSend(uint16_t id, const uint8_t *data) {
#ifdef SIMULATE
	return;
#elif defined(SERIAL_CAN_BRIDGE)
	Serial.printf("TX %03X#%02X%02X%02X%02X%02X%02X%02X%02X\n", id,
		data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7]);
#else
	if (!canStarted) {
		return;
	}
	twai_message_t message = {};
	message.identifier = id;
	message.data_length_code = 8;
	memcpy(message.data, data, 8);
	if (twai_transmit(&message, 0) != ESP_OK) {
		canSendFailures++;
	}
#endif
}
