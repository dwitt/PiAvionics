
/*****************************************************************************
 * IMU Calibration - based on Adafruit AHRS Calibration
 * Works with MotionCal to Calibrate the compass 
 *****************************************************************************/

/*****************************************************************************
 * Boards used
 * Adafruit Feather RP2040
 * Adafruit CAN Bus FeatherWing
 * Adafruit ISM330DHCX + LIS3MDL FeatherWing
 * Adafruit 24LC32 I2C EEPROM
 *****************************************************************************/

#include "src/ModuleInfo/ModuleInfo.h"		// USB product name, startup log and '?' report
#include "src/SensorHealth/SensorHealth.h"	// valid / invalid decision for each sensor
#include "src/Adafruit_LSM6DS/Adafruit_ISM330DHCX.h"	// Only for ISM330DHCX
#include "src/Adafruit_LSM6DS/Adafruit_LSM6DS.h"		// I2C Driver base for Adafruit LSM6DSxx sensors

// Remove the following includes once the the code is running.
//#include <Adafruit_LSM6DS3.h>			// Only for LSM6DS3
//#include <Adafruit_LSM6DS33.h>		// Only for LSM6DS33
//#include <Adafruit_LSM6DS3TRC.h>		// Only for LSM6DS3TRC
//#include <Adafruit_LSM6DSL.h>			// Only for LSM6DSL		
//#include <Adafruit_LSM6DSO32.h>		// Only for LSM6DSO32
//#include <Adafruit_LSM6DSOX.h>    	// Only for LSMDSOX

#include <Adafruit_LIS3MDL.h>		// For Magnetometer
#include "src/Adafruit_MCP2515/src/Adafruit_MCP2515.h"		// For CAN Bus FeatherWing
#include <Adafruit_EEPROM_I2C.h>	// EEPROM to hold calibration data

/*****************************************************************************
 * Include libraries for other functions
 *****************************************************************************/
//----------------------------------------------------------------------------
// Using a customized copy of the sensor calibration library that has been
// modified to detect an Adafruit Feather RP2040 and use an EEPROM with this 
// board
//----------------------------------------------------------------------------
#include <Sensor_Calibration.h>
#include "src/CompassStore/CompassStore.h"	// the two compass calibrations, and which one is used
#include "src/CompassStore/ExtraData.h"		// the extra data a display asks for

//----------------------------------------------------------------------------
// The attitude filter: ours, or (OLD_FILTER) the Adafruit NXP filter used up to
// 1.0.21. The old one takes the turning force for a tilt: in the car test of
// 2026-12-23 it showed up to 23 degrees of bank in a flat circle. Turn it on here
// or with --build-property "compiler.cpp.extra_flags=-DOLD_FILTER"
// ---------------------------------------------------------------------------
//#define OLD_FILTER

#if defined(OLD_FILTER)
#include <Adafruit_AHRS.h>
#else
#include "src/AttitudeFilter/AttitudeFilter.h"
#endif

//----------------------------------------------------------------------------
// Status LED for startup diagnostics and runtime heartbeat
// See Sensors/Libraries/StatusLED/StatusLED.md for full specification
// ---------------------------------------------------------------------------
#include "src/StatusLED/StatusLED.h"
#include "src/SendTimer/SendTimer.h"         // send each CAN message every period +/- 20 ms

/*****************************************************************************
 * Firmware version - increment the patch number on every change
 *****************************************************************************/
#define VERSION "1.0.27"

/*****************************************************************************
 * Extra data: the sensor readings the filter gets (calibrated, and the
 * magnetometer also without any calibration) on the CAN bus, 0x84 to 0x88, to
 * make a compass calibration on the round display or to record a drive or flight
 * and run other filters on it later. Only sent while a display keeps asking for it
 * (0x24, ExtraData.h). The filter and the normal messages are the same either way.
 * Up to 1.0.24 this was a separate build (RAW_DATA).
 *****************************************************************************/

#if defined(OLD_FILTER)
#define FILTER_NAME "-OLD"
#else
#define FILTER_NAME ""
#endif
#define VERSION_NAME VERSION FILTER_NAME

ModuleInfo moduleInfo("IMU_AHRS", VERSION_NAME, __DATE__, __TIME__);

/*****************************************************************************
 * Defines to help with debugging
 *****************************************************************************/
//#define DEBUG					Comment out for production code

/*****************************************************************************
 * Universal POST codes (see Sensors/Libraries/StatusLED/StatusLED.md)
 *****************************************************************************/
#define POST_ISM330DHCX   1    // Primary I2C sensor
#define POST_LIS3MDL      2    // Secondary I2C sensor
#define POST_EEPROM       9    // EEPROM / Calibration
#define POST_CAN          11   // CAN bus

// Config failure POST codes (amber flashes)
#define CONFIG_FAIL_RANGE     1
#define CONFIG_FAIL_DATARATE  2
#define CONFIG_FAIL_MODE      3

/*****************************************************************************
 * Create the objects using the libraries 
 *****************************************************************************/
//----------------------------------------------------------------------------
// The IMU uses the I2C bus
//----------------------------------------------------------------------------

#define ISM330DHCX_I2C_ADDRESS 	0x6A
#define LIS3MDL_I2C_ADDRESS		0x1C

Adafruit_ISM330DHCX ism330dhcx;
Adafruit_LIS3MDL lis3mdl;

//----------------------------------------------------------------------------
// The MCP2515 (CAN Bus) uses SPI
//----------------------------------------------------------------------------

#define CAN_CS_PIN 7
#define CAN_BAUDRATE (250000)

Adafruit_MCP2515 can(CAN_CS_PIN);

//----------------------------------------------------------------------------
// CAN heartbeat (Protocol/can_messages.yaml, 0x701). Sent every second with the
// module version, state and a mask of the sensors that are working.
// Sensors mask: bit 0 ISM330DHCX, bit 1 LIS3MDL, bit 2 calibration loaded.
// All three set = OK; calibration missing = degraded (the AHRS runs uncalibrated).
// While running, bits 0 and 1 follow the health of the sensors (see SensorHealth):
// accel/gyro lost = state 3 (no attitude), magnetometer lost = state 2 (6-axis AHRS).
//----------------------------------------------------------------------------
#define HB_ISM330DHCX   0x01
#define HB_LIS3MDL      0x02
#define HB_CALIBRATION  0x04
#define HB_ALL          (HB_ISM330DHCX | HB_LIS3MDL | HB_CALIBRATION)

static uint8_t hbSensors = 0;
static bool canUp = false;			// heartbeat is only sent once the CAN bus is running

//----------------------------------------------------------------------------
// Sensor health (SensorHealth library). A sensor goes invalid after SENSOR_FAIL_COUNT
// bad samples in a row (0.2 s at 100 Hz), or SENSOR_FAIL_MS of only bad ones if that comes
// first (reads that time out are slow), and valid again after SENSOR_GOOD_COUNT good
// ones. While invalid it is re-initialised every SENSOR_RETRY_MS: a chip that lost
// power (wing pulled and replaced) has lost its configuration and answers with zeros.
//----------------------------------------------------------------------------
#define SENSOR_FAIL_COUNT	20
#define SENSOR_FAIL_MS		200
#define SENSOR_GOOD_COUNT	5
#define SENSOR_RETRY_MS		1000
#define SENSOR_STUCK_COUNT	100		// identical samples in a row = chip locked up
#define LONG_OUTAGE_MS		1000	// after this long without data the AHRS starts over

// The accelerometer and gyro came back after being marked failed (1.0.26, BUG_SCAN.md item 6). Up to LONG_OUTAGE_MS
// the attitude filter carries its attitude through the gap (it assumes the rotation went on at the average of the
// rate before and after) and then lets the accelerometer correct it quickly; after longer it starts over. Either way
// the attitude and accelerations are sent as the invalid marker, and the heartbeat says STARTING, until the filter
// says the horizon has settled: about 2 s, longer while the accelerometer cannot be used (turning with no speed).
// Before, a dropout of up to 1 s carried on with what was left: 20 degrees of bank wrong after 0.9 s in a roll, sent
// as good and corrected at 0.5 deg/s. (OLD_FILTER: as before.)
// The same at every other start of the filter (1.0.27, BUG_SCAN.md item 38): at power-up and after a change of compass.
// Its first attitude comes from the accelerometer alone, which reads wings level in a turn: a restart in a steep turn
// sent a horizon up to 29 degrees wrong for the first seconds (ahrs_sim). The attitude comes about 2 s later for it.
static bool filterSettling = false;

// The magnetometer came back after being marked failed (1.0.26, BUG_SCAN.md item 7): the gyro has carried the heading
// alone and it has drifted. The heading is set in one step from the average of the last MAG_SEED_SAMPLES readings (the
// good ones that made it valid again); pitch, roll and the gyro zero are kept. Until that is done the magnetometer
// is not given to the filter and the heartbeat still says it is lost. Before, the heading crept back over 20 s (100 s
// in a turn) with the heartbeat saying OK, and part of the error was learned as gyro drift.
#define MAG_SEED_SAMPLES	5
static bool magSeedPending = false;

// Watchdog: started at the end of setup() (a failed start-up stays halted on purpose, showing its POST code and sending
// its heartbeat, except when the accelerometer/gyro is silent: see ismSilent). loop() feeds it, so the chip restarts if a pass stops for WATCHDOG_MS, for example an I2C transaction
// stuck on a bad wire. I2C transactions give up after I2C_TIMEOUT_MS. A restart costs the attitude: the filter starts over.
#define WATCHDOG_MS		2000
#define I2C_TIMEOUT_MS	25
// While setup() runs the watchdog is on too, with a longer time: the LSM6DS library waits for ever if the chip goes
// silent while it is being reset. imuService() feeds it during the waits.
#define SETUP_WATCHDOG_MS	8000

#define FAULT_INJECT 1		// test commands on USB serial, see "Fault injection" below. They stay in the flight build
							// (decided 2026-10-17, Sensors/FAILURE_DETECTION_PLAN.md)
#if FAULT_INJECT
static bool injectIsmFail = false, injectMagFail = false;
static char strayChars[8] = "";		// the last characters received that were not a command
static bool bangSeen = false;
#endif

static SensorHealth ismHealth(SENSOR_FAIL_COUNT, SENSOR_GOOD_COUNT, SENSOR_STUCK_COUNT, SENSOR_FAIL_MS);
static SensorHealth magHealth(SENSOR_FAIL_COUNT, SENSOR_GOOD_COUNT, SENSOR_STUCK_COUNT, SENSOR_FAIL_MS);
static bool calibrationLoaded = false;
static uint8_t moduleState = MODULE_STATE_STARTING;	// as sent in the heartbeat, also drives the LED
static uint32_t ismOutageMs = 0;	// length of the last accel/gyro outage
// Until the fusion filter has run this many updates (0.1 s at 100 Hz) the attitude and accelerations are sent as the
// invalid marker and the heartbeat says STARTING (1.0.19). Before, the first frames went out before the filter had
// run once: level, heading 000, 0 G (seen on a bench restart 2026-11-15). Reset when the filter is restarted.
#define FILTER_READY_UPDATES 10
static uint16_t filterUpdates = 0;
static bool filterReady() { return filterUpdates >= FILTER_READY_UPDATES && !filterSettling; }
#if defined(OLD_FILTER)
static float magSynthErr = 0;		// average difference real - predicted field, uT (shown in '?')
#endif

// Publish the sensor health in the heartbeat.
static void publishHealth() {
	uint8_t mask = 0;
	if (ismHealth.valid()) mask |= HB_ISM330DHCX;
	if (magHealth.valid() && !magSeedPending) mask |= HB_LIS3MDL;	// (back, and the heading set from it again)
	if (calibrationLoaded) mask |= HB_CALIBRATION;
	uint8_t state = MODULE_STATE_OK;
	if (!ismHealth.valid()) state = MODULE_STATE_FAILED;
	else if (!filterReady()) state = MODULE_STATE_STARTING;	// the filter has not settled: its first updates, or after a dropout
	else if (mask != HB_ALL) state = MODULE_STATE_DEGRADED;
	hbSensors = mask;
	moduleState = state;
	moduleInfo.setHealth(state, mask);
}

// Live sensor and CAN transmit status for the '?' report. A send that nobody acknowledges is
// abandoned after a few ms (patched Adafruit_MCP2515, see Libraries/Adafruit_MCP2515/PATCH_NOTES.md).
static void printHealth(Print &out, const char *name, const SensorHealth &h) {
  out.print(name); out.print(h.valid() ? " OK" : " FAILED");
  out.print(" (lost "); out.print(h.failures);
  out.print("x, re-initialised "); out.print(h.recoveries); out.print("x of "); out.print(h.attempts);
  out.print(" tries, last: "); out.print(h.lastAttempt); out.println(")");
}

static ExtraData extraData;
static uint16_t rawSample = 0;			// sample number, sent with the readings: a gap means a lost sample
static uint32_t rawSendFailures = 0;
static uint32_t rawLongestUpdate = 0;	// longest filter update with its sends, us (since the last '?')

#if !defined(OLD_FILTER)
static void filterReport(Print &out);
#endif

static void compassReport(Print &out);

static void canReport(Print &out) {
  printHealth(out, "ISM330DHCX accel/gyro", ismHealth);
  printHealth(out, "LIS3MDL magnetometer", magHealth);
  out.print("I2C read failures: "); out.println(Adafruit_LSM6DS::readFailures);
  #if FAULT_INJECT
  out.print("Test build: injected ISM fail "); out.print(injectIsmFail); out.print(", mag fail "); out.print(injectMagFail);
  out.print(", stray USB bytes '"); out.print(strayChars); out.println("'");
  #endif
  const uint8_t extra = extraData.groups(millis());
  out.print("Extra data asked for: "); out.print(extra & EXTRA_COMPASS ? "compass " : ""); out.print(extra & EXTRA_MOTION ? "motion " : "");
  out.print(extra ? "" : "none "); out.print("- sample "); out.print(rawSample);
  out.print(", send failures "); out.print(rawSendFailures);
  out.print(", longest update "); out.print(rawLongestUpdate); out.println(" us");
  rawLongestUpdate = 0;
  #if defined(OLD_FILTER)
  out.print("OLD FILTER (Adafruit NXP). Mag prediction error (uT): "); out.println(magSynthErr, 1);
  #else
  filterReport(out);
  #endif
  compassReport(out);
  if (!canUp) { out.println("CAN not running"); return; }
  out.print("CAN tx: ");
  out.print(can.txDown() ? "DOWN (no acknowledge)" : "ok");
  out.print(", timeouts "); out.print(can.txTimeouts());
  out.print(", skipped "); out.print(can.txSuppressed());
  out.print(", TEC "); out.print(can.txErrorCount());
  out.print(", REC "); out.print(can.rxErrorCount());
  out.print(", EFLG 0x"); out.println(can.errorFlags(), HEX);
}

static void sendHeartbeat() {
	if (!canUp || !moduleInfo.heartbeatDue()) return;
	uint8_t frame[8];
	moduleInfo.packHeartbeat(frame);
	can.beginPacket(moduleInfo.heartbeatId());
	can.write(frame, 8);
	can.endPacket();
}

// The accelerometer/gyro did not answer at start-up (1.0.27, BUG_SCAN.md item 37). The module reports the failure and
// blinks its code as before, but asks the chip once a second (SENSOR_RETRY_MS) whether it is there, and restarts itself
// when it is. Before, it stayed halted until the power was switched off and on, so a bad contact during a restart in
// flight cost the attitude for good.
static bool ismSilent = false;

// Does the ISM330DHCX answer with its own identity? (Read here: the library's start waits for ever if it goes silent.)
static bool ismAnswers() {
	Wire.beginTransmission(ISM330DHCX_I2C_ADDRESS);
	Wire.write(LSM6DS_WHOAMI);
	if (Wire.endTransmission(false) != 0) return false;
	if (Wire.requestFrom((uint8_t)ISM330DHCX_I2C_ADDRESS, (uint8_t)1) != 1) return false;
	return Wire.read() == ISM330DHCX_CHIP_ID;
}

// Called from loop() and, through the StatusLED callback, while the LED code waits
// or blinks a failure code, so the heartbeat and the '?' report keep working.
static void imuService() {
	rp2040.wdt_reset();
	moduleInfo.service();
	sendHeartbeat();
	static uint32_t lastTry = 0;
	if (ismSilent && millis() - lastTry >= SENSOR_RETRY_MS) {
		lastTry = millis();
		if (ismAnswers()) rp2040.reboot();
	}
}

//----------------------------------------------------------------------------
// Status LED (Feather RP2040 onboard NeoPixel)
//----------------------------------------------------------------------------

StatusLED led;

// CAN Message Constants -----------------------------------------------------
#define CAN_EULER_MSG_ID	0x48

// Invalid-data marker (Protocol/can_messages.yaml): a field that cannot be trusted is sent as 0x7FFF, so a
// receiver shows it as failed and never as a number.
#define CAN_MARKER_INT16	0x7FFF
#define CAN_ACC_MSG_ID		0x49
#define CAN_CALIB_MSG_ID	0x23
#define CAN_MAGX_MSG_ID		0x81
#define CAN_MAGY_MSG_ID		0x82
#define CAN_MAGZ_MSG_ID		0x83
// Extra data, only while a display asks for it
#define CAN_RAW_GYRO_MSG_ID		0x84	// X, Y, Z in 0.01 deg/s, then the time of the sample (64 us steps)
#define CAN_RAW_ACCEL_MSG_ID	0x85	// X, Y, Z in 0.002 m/s^2, then the sample number
#define CAN_RAW_MAG_MSG_ID		0x86	// X, Y, Z in 0.01 uT, then the number of the sample it belongs to
#define CAN_CLEAN_MAG_MSG_ID	0x87	// the same reading with no calibration at all, to make a new one from
#define CAN_COMPASS_ANSWER_ID	0x88	// which calibration is used, what is in the slots, and the answer to a command
#define CAN_COMPASS_COMMAND_ID	0x24	// from the round display: a new calibration, which one to use, or keep sending extra data
#define COMPASS_STATUS_PERIOD	1000	// milliseconds
#define RAW_MAG_EVERY			5		// the magnetometer with every 5th sample
#define AIRBORNE_KT				30		// no calibration is stored or chosen above this airspeed or ground speed (as on the EFIS)

// Received: the speed, for the filter to take the turning force out of the accelerometer
#define CAN_AIR_MSG_ID			0x28	// airspeed, whole knots (AIR module, 10 a second)
#define CAN_TAS_MSG_ID			0x2A	// true airspeed, 0.1 knot, bytes 3-4 (AIR module 1.0.42, 5 a second; older ones send 0)
#define CAN_GPS_SPEED_MSG_ID	0x64	// ground speed, whole knots (GPS module, 1 a second, only with a fix)
#define CAN_SPEED_FILTER_ID		0x20	// hardware filter that passes them and 0x24 (and the other even IDs 0x20 to 0x2E and 0x60 to 0x6E)
#define CAN_SPEED_FILTER_MASK	0x7B1
#define AIRSPEED_TIMEOUT_MS		500		// as in Protocol/can_messages.yaml
#define TAS_TIMEOUT_MS			700		// three messages: the indicated airspeed is there to take over
#define GPS_SPEED_TIMEOUT_MS	3500

#define CAN_EULER_PERIOD	100		// milliseconds
#define CAN_ACC_PERIOD		100		// milliseconds
// The accelerations sent (0x49: slip ball, G) are smoothed over this time, a low pass of every sample. Before 1.0.23 one
// sample in ten was sent as it was, and vibration made the slip ball jump (20 to 30 degrees on a straight road).
#define ACC_SEND_SMOOTHING	0.3f	// seconds
#define CAN_MAG_PERIOD		250		// milliseconds

//----------------------------------------------------------------------------
// The Sensor Calibration EEPROM uses the I2C bus for calibration
// The I2C bus is on the Wire interface of the Feather RP2040
//----------------------------------------------------------------------------

#define EEPROM_I2C_ADDRESS	(0X50)

Sensor_Calibration_EEPROM cal(EEPROM_I2C_ADDRESS, &Wire);	// Wire speed set at end of setup

// The two compass calibrations and the choice (CompassStore) are in the same EEPROM, at other addresses
static Adafruit_EEPROM_I2C compassMemory;
static CompassStore<Adafruit_EEPROM_I2C> compassStore(compassMemory);
static float magClean[3];				// the last magnetometer reading with no calibration, uT

static void compassReport(Print &out) {
	const char *names[] = {"none", "slot 1", "slot 2"};
	out.print("Compass calibration in use: "); out.println(names[compassStore.inUse()]);
	for (int number = 1; number <= COMPASS_SLOTS; number++) {
		const CompassSlot &s = compassStore.slot(number);
		out.print("  slot "); out.print(number); out.print(": ");
		if (!s.valid) { out.println("empty"); continue; }
		out.print("no. "); out.print(s.count);
		if (s.fit == COMPASS_FIT_MOTIONCAL) out.print(", MotionCal");
		else if (s.fit != COMPASS_FIT_UNKNOWN) { out.print(", fit "); out.print(s.fit * 0.1f, 1); out.print(" %"); }
		if (s.date[1]) {
			char date[24];
			snprintf(date, sizeof(date), ", 20%02u-%02u-%02u %02u h UTC", s.date[0], s.date[1], s.date[2], s.date[3]);
			out.print(date);
		}
		out.print(":"); for (int i = 0; i < COMPASS_NUMBERS; i++) { out.print(' '); out.print(s.number[i], 4); }
		out.println();
	}
	out.print("  last reading, no calibration (uT):"); for (int i = 0; i < 3; i++) { out.print(' '); out.print(magClean[i], 1); }
	out.println();
}

//----------------------------------------------------------------------------
// Create Adafruit Sensor object pointers
//----------------------------------------------------------------------------
Adafruit_Sensor *accelerometer, *gyroscope;

//----------------------------------------------------------------------------
// Set the frequency to update the SensorFusion filter and to print results
// Create the filter object based on the method to be used for fusing the
// sensor data. Uncomment only one of the filters
//----------------------------------------------------------------------------
#define FILTER_UPDATE_RATE_HZ 100	// 10 millisecond interval
#define PRINT_EVERY_N_UPDATES 10	// 100 milisecond interval

//#define AHRS_DEBUG_OUTPUT			// Enable to print AHRS debug info

#if defined(OLD_FILTER)
Adafruit_NXPSensorFusion filter; 	// slowest
//Adafruit_Madgwick filter;  		// faster than NXP
//Adafruit_Mahony filter;  			// fastest/smalleset
#else
AttitudeFilter filter;
#endif

static void filterStart() {
	filterUpdates = 0;		// markers and STARTING until it has run again and the horizon has settled (see filterSettling)
	#if !defined(OLD_FILTER)
	filterSettling = true;
	#endif
	#if defined(OLD_FILTER)
	filter.begin(FILTER_UPDATE_RATE_HZ);
	#else
	filter.begin();		// accepts any magnetic field strength (setMagField is not used): the compass needs calibrating first
	#endif
}

//----------------------------------------------------------------------------
// Define locally global variables and functions
// ---------------------------------------------------------------------------
sensors_event_t mag_event, gyro_event, accel_event;	// sensor event (data) // THESE CAN BE DELETED
uint32_t timestamp;					// tracking the timing in the main loop

// Timestamps to determine when to send the next CAN message

static SendTimer canEulerTimer(CAN_EULER_PERIOD);   // each wait is the period +/- 20 ms, drawn once per send	
static SendTimer canAccTimer(CAN_ACC_PERIOD);
static long canMagTimeStamp = 0;

// Data to send via CAN
// Declared globally but local to this file 

static int16_t roll = 0;		// degrees * 10
static int16_t pitch = 0;		// degrees * 10
static int16_t yaw = 0;			// degrees * 10
static int16_t turnRateScaled = 0;	// degrees/sec * 10
static int16_t accelX = 0;
static int16_t accelY = 0;
static int16_t accelZ = 0;

#if defined(OLD_FILTER)
static float previousYaw = 0;			// for the turn rate
static unsigned long previousTime = 0;
static bool resyncTurnRate = false;		// the AHRS was restarted: skip the jump in yaw
#else
//----------------------------------------------------------------------------
// Speed from the CAN bus, m/s. NAN = the sender says it has none.
//----------------------------------------------------------------------------
#define KNOT_MS 0.514444f
static float airspeed = NAN, trueAirspeed = NAN, groundSpeed = NAN;
static uint32_t airspeedMs = 0, trueAirspeedMs = 0, groundSpeedMs = 0;		// when they came in

// The speed for the filter: true airspeed, else indicated airspeed, else GPS, else NAN (the gyro then carries a turn
// alone). The turning force goes with the true airspeed: at 8,000 ft the indicated one is about 12 % less, and a long
// 30 degree turn came out about 3 degrees wrong (1.0.27, BUG_SCAN.md item 17, ahrs_sim).
static float airspeedNow() { return millis() - airspeedMs < AIRSPEED_TIMEOUT_MS ? airspeed : NAN; }
static float trueAirspeedNow() { return millis() - trueAirspeedMs < TAS_TIMEOUT_MS ? trueAirspeed : NAN; }
static float filterAirspeed() { const float t = trueAirspeedNow(); return isnan(t) ? airspeedNow() : t; }
static float groundSpeedNow() { return millis() - groundSpeedMs < GPS_SPEED_TIMEOUT_MS ? groundSpeed : NAN; }
// Without any speed this says no: on the bench there is none
static bool moving() { return airspeedNow() > AIRBORNE_KT * KNOT_MS || groundSpeedNow() > AIRBORNE_KT * KNOT_MS; }

static void sendCompassFrame(const uint8_t *frame) {
	can.beginPacket(CAN_COMPASS_ANSWER_ID);
	can.write(frame, 8);
	can.endPacket();
}
static void sendCompassAnswer(bool status) {
	uint8_t frame[8];
	compassStore.answer(frame, status, extraData.groups(millis()));
	sendCompassFrame(frame);
	for (int number = 1; status && number <= COMPASS_SLOTS; number++) {
		compassStore.about(frame, number);
		sendCompassFrame(frame);
	}
}

// A command from the round display's compass page. When the compass changed, the filter starts over: otherwise the
// heading would creep to the new one for a minute.
static void compassCommand() {
	uint8_t b[8];
	for (int i = 0; i < 8; i++) b[i] = can.read();
	if (extraData.command(b, millis())) return;
	bool changed;
	const bool answer = compassStore.command(b, moving(), changed);
	if (changed) {
		filterStart();
		calibrationLoaded = compassStore.inUse() != COMPASS_OFF;
		publishHealth();
	}
	if (answer) sendCompassAnswer(false);
}

static void receiveSpeed() {
	while (can.parsePacket()) {
		const long id = can.packetId();
		if (id == CAN_COMPASS_COMMAND_ID && !can.packetExtended() && can.available() == 8) { compassCommand(); continue; }
		if (id == CAN_TAS_MSG_ID && !can.packetExtended() && can.available() == 8) {
			uint8_t b[8];
			for (int i = 0; i < 8; i++) b[i] = can.read();
			const int16_t tenths = (int16_t)(b[3] | (b[4] << 8));
			trueAirspeed = (tenths == CAN_MARKER_INT16 || tenths <= 0) ? NAN : tenths * 0.1f * KNOT_MS;	// 0: standing still, or an older AIR module
			trueAirspeedMs = millis();
			continue;
		}
		if ((id != CAN_AIR_MSG_ID && id != CAN_GPS_SPEED_MSG_ID) || can.packetExtended() || can.available() < 2) continue;
		const uint8_t low = can.read(), high = can.read();
		const int16_t knots = (int16_t)(low | (high << 8));
		const float speed = (knots == CAN_MARKER_INT16 || knots < 0) ? NAN : knots * KNOT_MS;
		if (id == CAN_AIR_MSG_ID) { airspeed = speed; airspeedMs = millis(); }
		else { groundSpeed = speed; groundSpeedMs = millis(); }
	}
}

static void filterReport(Print &out) {
	float bias[3];
	filter.bias(bias);
	const float air = airspeedNow(), tas = trueAirspeedNow(), gps = groundSpeedNow(), used = AttitudeFilter::chooseSpeed(filterAirspeed(), gps);
	out.print("AttitudeFilter " ATTITUDE_FILTER_VERSION ": bank "); out.print(-filter.roll(), 1);
	out.print(", pitch "); out.print(filter.pitch(), 1);
	out.print(", heading "); out.print(filter.heading(), 1);
	out.print(", gyro zero (deg/s)");
	for (int i = 0; i < 3; i++) { out.print(' '); out.print(bias[i] * SENSORS_RADS_TO_DPS, 2); }
	if (filterSettling) out.print(", settling (no attitude sent)");
	if (magSeedPending) out.print(", heading from the gyro alone");
	out.println();
	out.print("Speed (kt): airspeed "); if (isnan(air)) out.print("none"); else out.print(air / KNOT_MS, 0);
	out.print(", true "); if (isnan(tas)) out.print("none"); else out.print(tas / KNOT_MS, 1);
	out.print(", GPS "); if (isnan(gps)) out.print("none"); else out.print(gps / KNOT_MS, 0);
	out.print(", using ");
	out.println(isnan(used) ? "none" : (filterAirspeed() >= AttitudeFilter::MIN_AIRSPEED ? (isnan(tas) ? "airspeed" : "true airspeed") : "GPS"));
}
#endif


//----------------------------------------------------------------------------
// Sensor settings
// Note: The accelerometer data range is set to 4G instead of 2G as in
// the Adafruit Calibration routine.
//----------------------------------------------------------------------------
#define ACCEL_RANGE LSM6DS_ACCEL_RANGE_4_G			// +/- 4G
#define GYRO_RANGE LSM6DS_GYRO_RANGE_250_DPS		// 250 degrees/sec
#define MAG_RANGE LIS3MDL_RANGE_4_GAUSS				// 4 Gauss
#define MAG_LSB_PER_GAUSS 6842.0f					// at +/- 4 Gauss

#define ACCEL_DATA_RATE LSM6DS_RATE_104_HZ			// 104 Hz
#define GYRO_DATA_RATE LSM6DS_RATE_104_HZ			// 104 Hz
#define MAG_DATA_RATE LIS3MDL_DATARATE_1000_HZ		// 1000 Hz

#define MAG_POWER_MODE LIS3MDL_MEDIUMMODE			// Medium Power
#define MAG_OPERATION_MODE LIS3MDL_CONTINUOUSMODE	// Continuous

#define LIS3MDL_REG_OUT_X_L_INC	(0x28 | 0x80)		// data registers, address auto-increment

// What failed in the last ismConfigure() / magConfigure(), for the startup log
static const char *configWhy = "";

// Set the sensor ranges and data rates and read every setting back.
// Returns 0 if all is well, otherwise the CONFIG_FAIL_ code (amber flashes).
static uint8_t ismConfigure() {
	ism330dhcx.setAccelRange(ACCEL_RANGE);
	if (ism330dhcx.getAccelRange() != ACCEL_RANGE) { configWhy = "accel range"; return CONFIG_FAIL_RANGE; }
	ism330dhcx.setGyroRange(GYRO_RANGE);
	if (ism330dhcx.getGyroRange() != GYRO_RANGE) { configWhy = "gyro range"; return CONFIG_FAIL_RANGE; }
	ism330dhcx.setAccelDataRate(ACCEL_DATA_RATE);
	if (ism330dhcx.getAccelDataRate() != ACCEL_DATA_RATE) { configWhy = "accel data rate"; return CONFIG_FAIL_DATARATE; }
	ism330dhcx.setGyroDataRate(GYRO_DATA_RATE);
	if (ism330dhcx.getGyroDataRate() != GYRO_DATA_RATE) { configWhy = "gyro data rate"; return CONFIG_FAIL_DATARATE; }
	return 0;
}

static uint8_t magConfigure() {
	lis3mdl.setRange(MAG_RANGE);
	if (lis3mdl.getRange() != MAG_RANGE) { configWhy = "mag range"; return CONFIG_FAIL_RANGE; }
	lis3mdl.setDataRate(MAG_DATA_RATE);
	if (lis3mdl.getDataRate() != MAG_DATA_RATE) { configWhy = "mag data rate"; return CONFIG_FAIL_DATARATE; }
	lis3mdl.setPerformanceMode(MAG_POWER_MODE);
	if (lis3mdl.getPerformanceMode() != MAG_POWER_MODE) { configWhy = "mag power mode"; return CONFIG_FAIL_MODE; }
	lis3mdl.setOperationMode(MAG_OPERATION_MODE);
	if (lis3mdl.getOperationMode() != MAG_OPERATION_MODE) { configWhy = "mag operation mode"; return CONFIG_FAIL_MODE; }
	return 0;
}

// Start the ISM330DHCX from scratch (chip reset, then our settings). Used at start-up and to
// recover a chip that lost power. begin_I2C() replaces the sensor objects, so the pointers
// are fetched again.
static bool ismStart() {
	if (!ism330dhcx.begin_I2C(ISM330DHCX_I2C_ADDRESS, &Wire)) return false;
	accelerometer = ism330dhcx.getAccelerometerSensor();
	gyroscope = ism330dhcx.getGyroSensor();
	return true;
}

static bool magStart() {
	return lis3mdl.begin_I2C(LIS3MDL_I2C_ADDRESS, &Wire);
}

// The LIS3MDL library ignores a failed read and converts whatever is in its buffer, so the
// magnetometer is read here instead. Returns false if the read fails. Output in uT.
static bool magRead(float &x, float &y, float &z, int16_t raw[3]) {
	Wire.beginTransmission(LIS3MDL_I2C_ADDRESS);
	Wire.write(LIS3MDL_REG_OUT_X_L_INC);
	if (Wire.endTransmission(false) != 0) return false;
	if (Wire.requestFrom((uint8_t)LIS3MDL_I2C_ADDRESS, (uint8_t)6) != 6) return false;
	uint8_t b[6];
	for (int i = 0; i < 6; i++) b[i] = Wire.read();
	for (int i = 0; i < 3; i++) raw[i] = (int16_t)(b[2 * i] | (b[2 * i + 1] << 8));
	x = raw[0] / MAG_LSB_PER_GAUSS * 100.0f;	// gauss to uT
	y = raw[1] / MAG_LSB_PER_GAUSS * 100.0f;
	z = raw[2] / MAG_LSB_PER_GAUSS * 100.0f;
	return true;
}

//----------------------------------------------------------------------------
// Running without the magnetometer (6-axis). The fusion filter needs a magnetic
// field, so while the real one is missing it is given the field the filter itself
// predicts: its own Earth field vector rotated by its current orientation. That
// field never disagrees with the filter, so roll and pitch still follow gravity and
// the heading follows the gyro alone.
// With R the rotation matrix of the filter quaternion, sensor field = R-transposed *
// Earth field (bench test 2026-10-17: the transposed form missed the real field by
// 1 to 4 uT while the module was rotated, the other by 6 to 13 uT). The first version
// used an Earth field learned from the magnetometer instead of the filter's own, and
// the small difference between the two made the heading drift faster and faster.
// magSynthErr in the '?' report shows how well the prediction matches the real field
// while the magnetometer works.
// (OLD_FILTER only. AttitudeFilter runs without a magnetic field by itself.)
//----------------------------------------------------------------------------
#if defined(OLD_FILTER)
static void quatMatrix(float R[3][3]) {
	float w, x, y, z;
	filter.getQuaternion(&w, &x, &y, &z);
	R[0][0] = 1 - 2 * (y * y + z * z); R[0][1] = 2 * (x * y - z * w);     R[0][2] = 2 * (x * z + y * w);
	R[1][0] = 2 * (x * y + z * w);     R[1][1] = 1 - 2 * (x * x + z * z); R[1][2] = 2 * (y * z - x * w);
	R[2][0] = 2 * (x * z - y * w);     R[2][1] = 2 * (y * z + x * w);     R[2][2] = 1 - 2 * (x * x + y * y);
}

// The field the filter expects in the sensor frame: R-transposed * Earth field
static void magPredicted(float *m) {
	float R[3][3], e[3];
	quatMatrix(R);
	filter.getGeomagneticVector(&e[0], &e[1], &e[2]);
	for (int i = 0; i < 3; i++) m[i] = R[0][i] * e[0] + R[1][i] * e[1] + R[2][i] * e[2];
}

// Magnetometer is working: track how well the prediction matches it.
static void magCheck(const float *m) {
	float pred[3];
	magPredicted(pred);
	float dx = m[0] - pred[0], dy = m[1] - pred[1], dz = m[2] - pred[2];
	magSynthErr += 0.05f * (sqrtf(dx * dx + dy * dy + dz * dz) - magSynthErr);
}
#endif

//----------------------------------------------------------------------------
// Send three readings and a number as one CAN frame. A reading too big for the
// field is sent as the largest value (one below the invalid marker).
//----------------------------------------------------------------------------
static void sendRaw(uint16_t id, float x, float y, float z, float perUnit, uint16_t number) {
	const float v[3] = {x, y, z};
	uint8_t frame[8];
	for (int i = 0; i < 3; i++) {
		int16_t n = (int16_t)lroundf(constrain(v[i] * perUnit, -32766.0f, 32766.0f));
		frame[2 * i] = n & 0xFF;
		frame[2 * i + 1] = (n >> 8) & 0xFF;
	}
	frame[6] = number & 0xFF;
	frame[7] = number >> 8;
	can.beginPacket(id);
	can.write(frame, 8);
	if (!can.endPacket()) rawSendFailures++;
}

//----------------------------------------------------------------------------
// Fault injection for tests (USB serial commands, see ModuleInfo setCommandHook).
// Each command is "!" followed by a letter (a stray byte on the USB port must not trigger one):
//   !G  accel/gyro reads fail (like an unplugged chip) until !g is sent
//   !M  magnetometer reads fail until !m is sent
//   !z  reset the ISM330DHCX chip (like a power loss: it then returns zeros)
//   !x  reset the LIS3MDL chip (it then stops updating its data)
//   !h  hang the main loop (the watchdog should restart the module)
//   !e  print the first 512 bytes of the EEPROM (all the compass calibrations), to keep a copy
// While a read failure is injected the sensor is not re-initialised either.
//----------------------------------------------------------------------------
#if FAULT_INJECT

static void faultCommand(char c) {
	if (c == '!') { bangSeen = true; return; }
	if (!bangSeen) {
		size_t n = strlen(strayChars);
		if (n >= sizeof(strayChars) - 1) { memmove(strayChars, strayChars + 1, n - 1); n--; }
		strayChars[n] = c; strayChars[n + 1] = 0;
		return;
	}
	bangSeen = false;
	switch (c) {
		case 'G': injectIsmFail = true; break;
		case 'g': injectIsmFail = false; break;
		case 'M': injectMagFail = true; break;
		case 'm': injectMagFail = false; break;
		case 'z': ism330dhcx.reset(); break;
		case 'x': lis3mdl.reset(); break;
		case 'h': while (true) {}
		case 'e':
			for (int i = 0; i < 512; i++) {
				if (i % 16 == 0) { rp2040.wdt_reset(); Serial.printf("\nEEPROM %03X:", i); }
				Serial.printf(" %02X", compassMemory.read(i));
			}
			Serial.println();
			break;
	}
}
#endif

/*****************************************************************************
 * Setup Code 
 *
 * Connect to all of the Peripherals
 *****************************************************************************/

void setup() {

	/*************************************************************************
	 * Step 1: Status LED — solid red (power on)
	 *************************************************************************/

	led.begin();
	led.startup();

	/*************************************************************************
	 * Step 2: USB Serial - never waits for a host. Startup results are stored
	 * with moduleInfo.log() and printed from loop() when a host connects, or when
	 * '?' is received.
	 *************************************************************************/

	moduleInfo.begin();
	if (rp2040.getResetReason() == RP2040::WDT_RESET) moduleInfo.log("Restarted by the watchdog");

	/*************************************************************************
	 * Step 3: CAN bus — POST code 11
	 * Started before the sensors so a module that halts on a failed sensor can
	 * still send its heartbeat (state 3) and say which sensor failed.
	 *************************************************************************/

	moduleInfo.setModuleNumber(MODULE_NUM_IMU);
	moduleInfo.setReportHook(canReport);
	#if FAULT_INJECT
	moduleInfo.setCommandHook(faultCommand);
	#endif
	moduleInfo.setHealth(MODULE_STATE_STARTING, 0);
	led.setServiceCallback(imuService);		// '?' report and heartbeat during LED waits

	led.initBegin();
	bool can_success = can.begin(CAN_BAUDRATE);
	if (can_success) {
		led.initOK();
		moduleInfo.log("CAN bus OK");
		canUp = true;
		#if !defined(OLD_FILTER)
		if (!can.filter(CAN_SPEED_FILTER_ID, CAN_SPEED_FILTER_MASK)) moduleInfo.log("**WARNING** CAN receive filter not set");
		#endif
	} else {
		led.initFail();
		moduleInfo.fatal("CAN bus FAILED");
		moduleInfo.setHealth(MODULE_STATE_FAILED, hbSensors);
		led.postCode(POST_CAN);  // never returns
	}


	/*************************************************************************
	 * Step 4: Module sensors — init with LED feedback
	 * Standard order: ISM330DHCX (POST 1), LIS3MDL (POST 2), EEPROM (POST 9)
	 *************************************************************************/

	// -----------------------------------------------------------------------
	// ISM330DHCX accel/gyro (I2C Wire, 0x6A) — POST code 1
	// -----------------------------------------------------------------------

	rp2040.wdt_begin(SETUP_WATCHDOG_MS);
	led.initBegin();
	bool ism330dhcx_success = ismStart();
	ismSilent = !ism330dhcx_success;	// see ismSilent: postCode() below then ends with a restart
	if (ism330dhcx_success) {
		led.initOK();
		moduleInfo.log("ISM330DHCX OK");
		hbSensors |= HB_ISM330DHCX;
	} else {
		led.initFail();
		moduleInfo.fatal("ISM330DHCX FAILED");
		moduleInfo.setHealth(MODULE_STATE_FAILED, hbSensors);
		led.postCode(POST_ISM330DHCX);  // never returns (the module restarts when the chip answers)
	}

	// -----------------------------------------------------------------------
	// LIS3MDL magnetometer (I2C Wire, 0x1C) — POST code 2
	// Not fatal: without it the AHRS runs on accelerometer and gyro only and the
	// module reports degraded. It is tried again every few seconds while running.
	// -----------------------------------------------------------------------

	led.initBegin();
	bool lis3mdl_success = magStart();
	if (lis3mdl_success) {
		led.initOK();
		moduleInfo.log("LIS3MDL OK");
		hbSensors |= HB_LIS3MDL;
	} else {
		led.initFail();
		moduleInfo.log("**WARNING** LIS3MDL FAILED - running without the magnetometer");
		magHealth.markInvalid();
	}

	// -----------------------------------------------------------------------
	// EEPROM / Calibration (I2C Wire, 0x50) — POST code 9
	// -----------------------------------------------------------------------

	led.initBegin();
	bool eeprom_success = cal.begin();
	if (eeprom_success) {
		led.initOK();
		moduleInfo.log("EEPROM OK");
	} else {
		led.initFail();
		moduleInfo.fatal("EEPROM FAILED");
		moduleInfo.setHealth(MODULE_STATE_FAILED, hbSensors);
		led.postCode(POST_EEPROM);  // never returns
	}

	const bool old_loaded = cal.loadCalibration();		// MotionCal: compass, gyro and accelerometer
	if (old_loaded) {
		moduleInfo.log("Calibration loaded");
	} else {
		moduleInfo.log("**WARNING** No calibration loaded/found");
	}
	compassMemory.begin(EEPROM_I2C_ADDRESS, &Wire);
	float motionCal[COMPASS_NUMBERS] = {cal.mag_hardiron[0], cal.mag_hardiron[1], cal.mag_hardiron[2],
		cal.mag_softiron[0], cal.mag_softiron[4], cal.mag_softiron[8], cal.mag_softiron[1], cal.mag_softiron[2], cal.mag_softiron[5],
		cal.mag_field};
	compassStore.load(old_loaded ? motionCal : NULL);
	if (compassStore.copied()) moduleInfo.log("Compass calibrations copied to slots 1 and 2");
	calibrationLoaded = compassStore.inUse() != COMPASS_OFF;
	if (calibrationLoaded) hbSensors |= HB_CALIBRATION;
	else moduleInfo.log("**WARNING** The compass runs without a calibration");

	cal.printSavedCalibration();

	/*************************************************************************
	 * Step 6: Go — solid green for 2 seconds
	 *************************************************************************/

	moduleInfo.log("All peripherals connected — GO");

	led.go();

	/*************************************************************************
	 * Step 7: Configure peripherals
	 * Sensor ranges, data rates, and modes with read-back verification.
	 * Config failures show amber POST codes.
	 *************************************************************************/

	static char cfgMsg[100];

	uint8_t cfgFail = ismConfigure();
	if (cfgFail) {
		snprintf(cfgMsg, sizeof(cfgMsg), "Config FAIL: %s", configWhy);
		moduleInfo.fatal(cfgMsg);
		moduleInfo.setHealth(MODULE_STATE_FAILED, hbSensors);
		ismSilent = !ismAnswers();	// it went away just now: restart when it is back. If it answers, the fault is its settings
		led.configFail(cfgFail);  // never returns
	}

	if (magHealth.valid()) {
		cfgFail = magConfigure();
		if (cfgFail) {
			snprintf(cfgMsg, sizeof(cfgMsg), "**WARNING** Config FAIL: %s - running without the magnetometer", configWhy);
			moduleInfo.log(cfgMsg);
			magHealth.markInvalid();
		}
	}

	moduleInfo.log("Sensor configuration OK");
	publishHealth();

	/*************************************************************************
	 * Setup Sensors
	 *************************************************************************/

	#if defined(DEBUG)
	accelerometer->printSensorDetails();
	gyroscope->printSensorDetails();
	lis3mdl.printSensorDetails();
	#endif

	/*************************************************************************
	 * Setup the SensorFusion filter
	 *************************************************************************/

	filterStart();
	timestamp = millis();

	/*************************************************************************
	 * Step 8: Finalize — set I2C speed
	 *************************************************************************/

	Wire.setClock(400000);		// 400 kHz
	Wire.setTimeout(I2C_TIMEOUT_MS, true);
	rp2040.wdt_begin(WATCHDOG_MS);

}

/*****************************************************************************
 * Main Loop *****************************************************************
 *****************************************************************************/

void loop() {

	rp2040.wdt_reset();

	// ------------------------------------------------------------------------
	// Host report: printed when a host connects to USB serial, and whenever '?'
	// is received. Never waits - Serial and Serial.available() are flag checks.
	// ------------------------------------------------------------------------
	imuService();

	// ------------------------------------------------------------------------
	// Define variables
	// ------------------------------------------------------------------------
	// Union for CAN data. Allows loading different data types into various
	// parts of the CAN data transmission
	
	static union DataUnion 
	{
		int16_t integers[4];
		uint8_t bytes[8];
		float	floats[2];

	} canData;					

//	unsigned long newTimeStamp, elapsedTime;

	float gx, gy, gz;

	static uint8_t counter = 0;

	// ------------------------------------------------------------------------
	// Runtime heartbeat — brief green flash every ~2 seconds
	// ------------------------------------------------------------------------
	StatusLEDHealth ledHealth = STATUS_LED_HEALTHY;			// green
	if (canUp && can.txFault()) ledHealth = STATUS_LED_CAN_FAULT;	// red: nobody acknowledges our frames
	else if (moduleState == MODULE_STATE_FAILED) ledHealth = STATUS_LED_FAILED;	// red
	else if (moduleState == MODULE_STATE_DEGRADED) ledHealth = STATUS_LED_SENSOR_FAULT;	// amber
	led.setHealth(ledHealth);
	led.heartbeat();

	#if !defined(OLD_FILTER)
	receiveSpeed();
	#endif

	// ------------------------------------------------------------------------
	// --- Send CAN data
	// ------------------------------------------------------------------------

	// ------------------------------------------------------------------------
	// --- Send yaw, pitch and roll
	// ------------------------------------------------------------------------
	if (canEulerTimer.due()) {
		// Accelerometer/gyro lost: no attitude, heading or turn rate (they used to be held at the last
		// values). A lost magnetometer is different: the gyro-only heading is still sent as a number
		// and the heartbeat says the magnetometer is lost.
		bool motionOk = ismHealth.valid() && filterReady();	// no attitude before the filter has run
		canData.integers[0] = motionOk ? yaw : (int16_t)CAN_MARKER_INT16;
		canData.integers[1] = motionOk ? pitch : (int16_t)CAN_MARKER_INT16;
		canData.integers[2] = motionOk ? roll : (int16_t)CAN_MARKER_INT16;
		canData.integers[3] = motionOk ? turnRateScaled : (int16_t)CAN_MARKER_INT16;
		can.beginPacket(CAN_EULER_MSG_ID);
		can.write(canData.bytes, 8);
		can.endPacket();
		canEulerTimer.sent();
	}

	// ------------------------------------------------------------------------
	// -- Send accelerations. Fill out the buffer with 0
	// ------------------------------------------------------------------------
	if (canAccTimer.due()) {
		bool accelOk = ismHealth.valid() && filterReady();	// accelerometer lost or just started: no accelerations
		canData.integers[0] = accelOk ? accelX : (int16_t)CAN_MARKER_INT16;
		canData.integers[1] = accelOk ? accelY : (int16_t)CAN_MARKER_INT16;
		canData.integers[2] = accelOk ? accelZ : (int16_t)CAN_MARKER_INT16;
		canData.integers[3] = 0;
		can.beginPacket(CAN_ACC_MSG_ID);
		can.write(canData.bytes, 8);
		can.endPacket();
		canAccTimer.sent();
	}

	// ------------------------------------------------------------------------
	// Check if it is time to update the SensorFusion filter.
	// If it is not then start loop again.
	// ------------------------------------------------------------------------
	if ((millis() - timestamp) < (1000 / FILTER_UPDATE_RATE_HZ)) {
		return;
	}

	// ------------------------------------------------------------------------
	// -- Update the time stamps
	// ------------------------------------------------------------------------

	timestamp = millis();					// get the current time

	/**************************************************************************
	 * Read the sensor data, calibrate it, and then fuse it.
	 **************************************************************************/

	// ------------------------------------------------------------------------
	// Read the motion sensors
	// ------------------------------------------------------------------------
	sensors_event_t accel, gyro, mag;	// declare variables to store the data
	uint32_t sampleTime = micros();		// when this sample was read

										// UNITS
	bool ismOk = accelerometer->getEvent(&accel) && gyroscope->getEvent(&gyro);	// m/s^2, rads/s
	#if FAULT_INJECT
	if (injectIsmFail) ismOk = false;
	#endif
	if (ismOk) {
		// A chip that lost power answers with zeros and a locked-up one repeats a sample;
		// a working accelerometer always reads about 1 g and has noise.
		static float lastIsm[6];
		const float nowIsm[6] = {accel.acceleration.x, accel.acceleration.y, accel.acceleration.z,
								 gyro.gyro.x, gyro.gyro.y, gyro.gyro.z};
		bool allZero = nowIsm[0] == 0 && nowIsm[1] == 0 && nowIsm[2] == 0;
		bool stuck = ismHealth.stuck(lastIsm, nowIsm, 6);
		ismOk = !allZero && !stuck;
	}

	memset(&mag, 0, sizeof(mag));
	mag.type = SENSOR_TYPE_MAGNETIC_FIELD;	// tells cal.calibrate() what this is
	int16_t magRaw[3];
	bool magOk = magRead(mag.magnetic.x, mag.magnetic.y, mag.magnetic.z, magRaw);	// uT
	#if FAULT_INJECT
	if (injectMagFail) magOk = false;
	#endif
	if (magOk) {
		static float lastMag[3];
		const float nowMag[3] = {(float)magRaw[0], (float)magRaw[1], (float)magRaw[2]};
		bool allZero = magRaw[0] == 0 && magRaw[1] == 0 && magRaw[2] == 0;
		bool stuck = magHealth.stuck(lastMag, nowMag, 3);
		magOk = !allZero && !stuck;
	}

	// The magnetometer's calibration (here, not with the others below, so that the readings are kept while the
	// accelerometer and gyro are away too: both often drop out and come back together)
	static float magField[3];			// the field given to the filter, uT
	static bool haveMag = false;
	static float magRecent[MAG_SEED_SAMPLES][3];	// the last good readings, calibrated
	static uint8_t magRun = 0, magNext = 0;			// good readings in a row (to MAG_SEED_SAMPLES), and where the next one goes
	if (magOk) {
		magClean[0] = mag.magnetic.x;
		magClean[1] = mag.magnetic.y;
		magClean[2] = mag.magnetic.z;
		for (int i = 0; i < 3; i++) magField[i] = magClean[i];
		compassStore.apply(magField);
		haveMag = true;
		for (int i = 0; i < 3; i++) magRecent[magNext][i] = magField[i];
		magNext = (magNext + 1) % MAG_SEED_SAMPLES;
		if (magRun < MAG_SEED_SAMPLES) magRun++;
	} else {
		magRun = 0;
	}

	// ------------------------------------------------------------------------
	// Sensor health: valid / invalid, heartbeat, and re-initialising a sensor
	// that went away (a wing that was replaced has lost its settings)
	// ------------------------------------------------------------------------
	bool ismChanged = ismHealth.update(ismOk);
	bool magChanged = magHealth.update(magOk);

	if (ismChanged && ismHealth.valid()) {
		ismOutageMs = ismHealth.outageMs();
		if (ismOutageMs > LONG_OUTAGE_MS) {
			filterStart();							// the old attitude is not to be trusted
			#if defined(OLD_FILTER)
			resyncTurnRate = true;
			#endif
		}
		#if !defined(OLD_FILTER)
		filterSettling = true;						// and until the horizon has settled (see filterSettling)
		#endif
	}
	#if !defined(OLD_FILTER)
	if (!magHealth.valid()) magSeedPending = true;	// the gyro carries the heading alone from here
	#endif
	if (ismChanged || magChanged) publishHealth();

	bool retryIsm = ismHealth.retryDue(SENSOR_RETRY_MS);
	bool retryMag = magHealth.retryDue(SENSOR_RETRY_MS);
	#if FAULT_INJECT
	retryIsm = retryIsm && !injectIsmFail;
	retryMag = retryMag && !injectMagFail;
	#endif
	if (retryIsm) {
		ismHealth.lastRetry = millis();
		ismHealth.attempts++;
		if (!ismStart()) ismHealth.lastAttempt = "no answer";
		else if (ismConfigure() != 0) ismHealth.lastAttempt = configWhy;
		else { ismHealth.lastAttempt = "ok"; ismHealth.recoveries++; }
	}
	if (retryMag) {
		magHealth.lastRetry = millis();
		magHealth.attempts++;
		if (!magStart()) magHealth.lastAttempt = "no answer";
		else if (magConfigure() != 0) magHealth.lastAttempt = configWhy;
		else { magHealth.lastAttempt = "ok"; magHealth.recoveries++; }
	}

	// Without accelerometer and gyro there is no attitude: keep the last values and do not let
	// the filter integrate stale data. (One bad sample is skipped the same way.)
	if (!ismOk || !ismHealth.valid()) return;

	#if defined(AHRS_DEBUG_OUTPUT)
	if (Serial) Serial.print("I2C took "); Serial.print(millis()-timestamp); Serial.println(" ms");
	#endif

	// ------------------------------------------------------------------------
	// Apply the calibration to each of the sensors
	// ------------------------------------------------------------------------
	cal.calibrate(accel);
	cal.calibrate(gyro);

	#if defined(OLD_FILTER)
	if (magHealth.valid() && haveMag) {
		if (magOk) magCheck(magField);		// otherwise this cycle's sample was bad: use the last one
	} else {
		magPredicted(magField);				// 6-axis: the field the filter expects
	}
	#endif

	// ------------------------------------------------------------------------
	// NO sensor frame conversion - let filter work in native sensor frame
	// Any necessary corrections will be applied to the OUTPUT Euler angles
	// Sensor frame: X=forward, Y=left, Z=up
	// ------------------------------------------------------------------------
	// accel.acceleration.y = -accel.acceleration.y;
	// accel.acceleration.z = -accel.acceleration.z;

	// gyro.gyro.y = -gyro.gyro.y;
	// gyro.gyro.z = -gyro.gyro.z;

	// mag.magnetic.y = -mag.magnetic.y;
	// mag.magnetic.z = -mag.magnetic.z;

	// ------------------------------------------------------------------------
	// Gyroscope needs to be converted from Rad/s to Degree/s
	// the rest are not unit-important
	// ------------------------------------------------------------------------
	gx = gyro.gyro.x * SENSORS_RADS_TO_DPS;
	gy = gyro.gyro.y * SENSORS_RADS_TO_DPS;
	gz = gyro.gyro.z * SENSORS_RADS_TO_DPS;

	// ------------------------------------------------------------------------
	// Update the SensorFusion filter
	// ------------------------------------------------------------------------
	#if defined(OLD_FILTER)
	filter.update(gx, gy, gz, 
				  accel.acceleration.x, accel.acceleration.y, accel.acceleration.z, 
				  magField[0], magField[1], magField[2]);
	#else
	static uint32_t lastSampleTime = 0;
	const float sampleDt = (sampleTime - lastSampleTime) * 1e-6f;	// measured, not assumed. The filter limits a long gap
	lastSampleTime = sampleTime;
	if (magSeedPending && magHealth.valid() && magRun >= MAG_SEED_SAMPLES) {	// the magnetometer is back: see magSeedPending
		float average[3] = {0, 0, 0};
		for (int k = 0; k < MAG_SEED_SAMPLES; k++) for (int i = 0; i < 3; i++) average[i] += magRecent[k][i] / MAG_SEED_SAMPLES;
		if (filter.setHeading(average)) {		// (not before the filter has started)
			magSeedPending = false;
			publishHealth();
		}
	}
	filter.update(gyro.gyro.x, gyro.gyro.y, gyro.gyro.z,
				  accel.acceleration.x, accel.acceleration.y, accel.acceleration.z,
				  (magHealth.valid() && haveMag && !magSeedPending) ? magField : NULL,	// without it the gyro carries the heading
				  AttitudeFilter::chooseSpeed(filterAirspeed(), groundSpeedNow()), sampleDt);
	if (filterSettling && filter.settled()) {	// the horizon has settled: the attitude is sent (again)
		filterSettling = false;
		publishHealth();
	}
	#endif
	if (filterUpdates < FILTER_READY_UPDATES && ++filterUpdates == FILTER_READY_UPDATES) publishHealth();	// now OK (or DEGRADED)

	#if defined(AHRS_DEBUG_OUTPUT)
	if (Serial) Serial.print("Update took "); Serial.print(millis()-timestamp); Serial.println(" ms");
	#endif

	// ------------------------------------------------------------------------
	// Convert filter output from native sensor frame (NWU) to aircraft
	// standard (NED). The AHRS filter works in the sensor's native frame
	// to avoid sensor fusion conflicts. Corrections are applied here to
	// the OUTPUT Euler angles only.
	// Values are scaled by 10 for integer CAN transmission.
	// ------------------------------------------------------------------------

	#if defined(OLD_FILTER)
	roll = round(-filter.getRoll() * 10.0);           // Negate: NWU→NED roll sign
	pitch = round(-filter.getPitch() * 10.0);          // Negate: NWU→NED pitch sign
	yaw = round((360.0 - filter.getYaw()) * 10.0);    // Invert: NWU CCW→NED CW positive

	// ------------------------------------------------------------------------
	// Calculate turn rate as derivative of NED yaw angle.
	// Using the AHRS-filtered yaw avoids raw gyro noise and bias drift,
	// since the filter corrects gyro errors using the magnetometer.
	// ------------------------------------------------------------------------
	float currentYaw = 360.0 - filter.getYaw();       // NED yaw in degrees
	unsigned long currentTime = millis();
	float dt = (currentTime - previousTime) / 1000.0;  // seconds

	if (resyncTurnRate) {			// AHRS restarted: yaw jumped, so no turn rate for this one
		resyncTurnRate = false;
		turnRateScaled = 0;
		previousYaw = currentYaw;
		previousTime = currentTime;
	} else if (dt > 0.05) {	// Calculate over 50ms window to balance noise vs responsiveness
		float turnRate = currentYaw - previousYaw;

		// Handle 360° wraparound
		if (turnRate > 180.0) turnRate -= 360.0;
		if (turnRate < -180.0) turnRate += 360.0;

		turnRate = turnRate / dt;                       // degrees per second

		// Dead band: zero out small values caused by sensor noise
		if (fabs(turnRate) < 0.5) turnRate = 0.0;

		turnRateScaled = round(turnRate * 10.0);
		previousYaw = currentYaw;
		previousTime = currentTime;
	}
	#else
	roll = round(-filter.roll() * 10.0f);			// the signs of 0x48 have not changed: left wing down +,
	pitch = round(filter.pitch() * 10.0f);			// nose up +, heading clockwise
	yaw = round(filter.heading() * 10.0f);
	// About the vertical, from the gyro with its zero taken off, smoothed over 0.3 s. The same dead band as before.
	const float turnRate = filter.turnRate();
	turnRateScaled = fabsf(turnRate) < 0.5f ? 0 : round(turnRate * 10.0f);
	#endif

	static float accelSmooth[3];
	const float accelNow[3] = {accel.acceleration.x, accel.acceleration.y, accel.acceleration.z};
	for (int i = 0; i < 3; i++) {
		if (filterUpdates <= 1) accelSmooth[i] = accelNow[i];		// just started
		else accelSmooth[i] += (accelNow[i] - accelSmooth[i]) / (ACC_SEND_SMOOTHING * FILTER_UPDATE_RATE_HZ);
	}
	accelX = round(accelSmooth[0] * 100.0f);
	accelY = round(accelSmooth[1] * 100.0f);
	accelZ = round(accelSmooth[2] * 100.0f);

	// ------------------------------------------------------------------------
	// Extra data, if a display asks for it: the readings the filter was just given
	// (the same units and sensor frame: X=forward, Y=left, Z=up). After the update,
	// so they do not delay it. The magnetometer only when this sample had a real one.
	// ------------------------------------------------------------------------
	const uint8_t extra = extraData.groups(millis());
	rawSample++;
	if (extra & EXTRA_MOTION) {
		sendRaw(CAN_RAW_GYRO_MSG_ID, gx, gy, gz, 100.0f, (uint16_t)(sampleTime >> 6));
		sendRaw(CAN_RAW_ACCEL_MSG_ID, accel.acceleration.x, accel.acceleration.y, accel.acceleration.z, 500.0f, rawSample);
	}
	if ((extra & EXTRA_COMPASS) && rawSample % RAW_MAG_EVERY == 0 && magOk && magHealth.valid()) {
		sendRaw(CAN_RAW_MAG_MSG_ID, magField[0], magField[1], magField[2], 100.0f, rawSample);
		sendRaw(CAN_CLEAN_MAG_MSG_ID, magClean[0], magClean[1], magClean[2], 100.0f, rawSample);
	}
	#if !defined(OLD_FILTER)
	static uint32_t compassStatusTime = 0;
	if ((extra & EXTRA_COMPASS) && millis() - compassStatusTime >= COMPASS_STATUS_PERIOD) {
		compassStatusTime = millis();
		sendCompassAnswer(true);
	}
	#endif
	uint32_t rawTook = micros() - sampleTime;
	if (rawTook > rawLongestUpdate) rawLongestUpdate = rawTook;

	#if defined(AHRS_DEBUG_OUTPUT)
	if (Serial) Serial.print("Additional Calculations took "); Serial.print(millis()-timestamp); Serial.println(" ms");
	#endif

	// ------------------------------------------------------------------------
	// Only print the calculated output once in a while
	// ------------------------------------------------------------------------
	if (counter++ <= PRINT_EVERY_N_UPDATES) {
		return;
	}

	counter = 0;	// reset the counter for the next print update

	// ------------------------------------------------------------------------
	// Print RAW data if AHRS_DEBUG_OUTPUT defined
	// ------------------------------------------------------------------------
	#if defined(AHRS_DEBUG_OUTPUT)
	if (Serial) Serial.print("Raw: ");
	if (Serial) Serial.print(accel.acceleration.x, 4); Serial.print(", ");
	if (Serial) Serial.print(accel.acceleration.y, 4); Serial.print(", ");
	if (Serial) Serial.print(accel.acceleration.z, 4); Serial.print(", ");
	if (Serial) Serial.print(gx, 4); Serial.print(", ");
	if (Serial) Serial.print(gy, 4); Serial.print(", ");
	if (Serial) Serial.print(gz, 4); Serial.print(", ");
	if (Serial) Serial.print(mag.magnetic.x, 4); Serial.print(", ");
	if (Serial) Serial.print(mag.magnetic.y, 4); Serial.print(", ");
	if (Serial) Serial.print(mag.magnetic.z, 4); Serial.println("");
	#endif

	// ------------------------------------------------------------------------
	// Print the heading, pitch and roll
	// ------------------------------------------------------------------------
	#if defined(DEBUG)
	if (Serial) Serial.print("Orientation: ");
	if (Serial) Serial.print(yaw);
	if (Serial) Serial.print(", ");
	if (Serial) Serial.print(pitch);
	if (Serial) Serial.print(", ");
	if (Serial) Serial.println(roll);
	#endif

	// ------------------------------------------------------------------------
	// Print the gravitational accelerations
	// ------------------------------------------------------------------------
	
	#if defined(DEBUG)
	if (Serial) Serial.print("Acceleration: ");
	if (Serial) Serial.print(accelX);
	if (Serial) Serial.print(", ");
	if (Serial) Serial.print(accelY);
	if (Serial) Serial.print(", ");
	if (Serial) Serial.println(accelZ);
	#endif

	
	// ------------------------------------------------------------------------
	// Print timing if AHRS_DEBUG_OUTOUT is defined
	// ------------------------------------------------------------------------		
	#if defined(AHRS_DEBUG_OUTPUT)
	Serial.print("Took "); Serial.print(millis()-timestamp); Serial.println(" ms");
	#endif  
}
