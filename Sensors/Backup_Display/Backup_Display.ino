/*
  Backup_Display.ino - Backup display: flight, GPS and system pages
  Hardware: Adafruit Feather RP2040 + Adafruit I2C/SPI LCD backpack (MCP23008)
            + Newhaven NHD-0420DL-FL-GBW 20x4 character LCD
            + Adafruit CAN FeatherWing (MCP2515, CS 7) and the seesaw encoder
  Core:     Earle Philhower "Raspberry Pi Pico/RP2040" (board: Adafruit Feather RP2040)
  Library:  Adafruit LiquidCrystal

  The flight page, fed from the CAN bus (or simulated, but only by the !M 1 command below):
      IAS 105|HHH|ALT 4520
      VS +500|HHH|HDG  270
      OAT 12C|_o_|   G 1.0       (the o is the slip ball, the _ a line under it)
      PG>1   IAGE   29.92?       (the > is the marker of the selected field, see the encoder)
  HHH is the mini horizon, 3 x 2 character cells (15 x 16 pixels, drawn as 17 x 17 with the gaps between the cells counted).
  The GPS page (fed by the GPS module) has the same layout, with a GPS satellite icon (five custom characters, 3 x 2 cells) where the horizon is:
      GS 105 [icon]PS ALT 4500
       14:32Z[icon]  TRK  262     (Z: UTC, L: local time; the marker goes before it)
      N43.6532   W079.3832
      PG>2  3D 9sat HD1.1
  Custom characters: slot 6 is a vertical line on the right pixel column of the cell and slot 7 one on the left pixel column.
  They go in columns 7 and 11 of rows 0 to 2, close to the horizon and the slip track on each side. The other 6 are handed out as needed (see slotAcquire): a
  horizon cell that is all sky is the built-in blank, all ground the built-in solid block, and only a cell the line crosses
  gets a custom character (at most 4). The slip ball is 5 x 5 pixels and can straddle two cells, so it takes up to 2
  slots. The cells of the slip track that have no ball show the built-in _, level with the line drawn in the ball's glyphs.

  Encoder (Adafruit seesaw rotary encoder with push button, I2C 0x36 or 0x37), same idea as the EFIS:
      Adjusting (the start state): PG is selected and a turn changes the page. The marker next to the label is the built-in
          right arrow. (On the Flight page, push to select, turn to QNH, push to adjust it, 0.01 inHg per click.)
      Push: toggles between adjusting and selecting; on the Engine and Cylinders pages, while an engine alarm is flashing, it acknowledges the alarm instead, on
          every display (0x4A8 block, AlarmAck.h). One acknowledged on another display stops flashing here.
      Selecting: a turn moves the marker to the next field (clockwise: QNH, then PG, then back to QNH). The marker flashes
          between the arrow and a blank, in the column between the label and the value.
  There is no timeout.

  Pages (PG, bottom left of every page; adjusting it changes the page): 1 Flight, 2 GPS, 3 Engine, 4 Cylinders, 5 System, 6 Versions.
  The fields on each page, in clockwise order from the lower right:
      Flight:  QNH (lower right, only on pages that show altitude), PG
      GPS:     PG, the time (UTC or local, kept in the flash)
      Engine:  PG
      Cylinders: PG
      System:  PG, BL (backlight on/off, upper left)
      Versions: PG (the module versions from the heartbeats: I IMU, A AIR, G GPS, E EFIS, D this display)
  Brightness and contrast cannot be set from software with this backpack: the backlight is on/off and the contrast is a pot.

  QNH (EFIS/docs/QNH_PLAN.md): the value is shared with the other devices over CAN. This display sends on 0x2D, and adopts a
  valid frame from any ID in 0x2C to 0x33. A change from the knob is sent at once (at most one frame per 20 ms). A set value
  is sent again after 1000 ms +/- 20 ms without a QNH frame on the bus. For the first 2 s after power-up nothing is sent
  unless the knob is turned, to give the others time to speak. With nothing heard the QNH is 29.92 followed by ? (not set,
  and never sent). A ! after the value means the AIR module (0x2B) reports a different QNH for more than 2 s.

  Speeds (PLAN.md item 28, Protocol/can_messages.yaml 0x460 to 0x467): the Pi EFIS sends the airspeed limits (0x460) and
  the V-speeds (0x461), one byte each in knots. This display keeps the last sensible set of each in its flash (the EEPROM
  sector), written only when a set differs from the one kept, and answers the EFIS's request (0x462) on 0x466 / 0x467 with
  each set it has received. It does not show them yet. Until a set is received it holds none and answers nothing.

  Engine settings (SETTINGS.md, Protocol/can_messages.yaml 0x480 to 0x497): the limits, the pulses per revolution, the probes'
  thermocouple inputs and type, the oil senders, the volts correction, the current sensor, the units and the local time's offset are those of the Pi EFIS and the round displays
  (SettingsFollow.h). Nothing is set here. The last copy of each group is kept in the flash; until one has come, the same
  built-in values as the others have are used.

  Watchdog: the chip restarts if either core stops for WATCHDOG_MS. Core 0 feeds the watchdog, but only while core 1 is
  still looping, and an I2C transaction that gets no answer gives up after 25 ms instead of waiting for ever. A restart
  takes about 2 s; the QNH is taken again from the bus.

  Two cores: core 0 only receives CAN (setup/loop), core 1 does everything on I2C, the LCD and the encoder
  (setup1/loop1). The LCD writes are slow (tens of ms) and would let the MCP2515's two receive buffers overflow.

  A value that is missing or stale shows as dashes. Valid ages follow Protocol/CAN_PROTOCOL.md.
  If the CAN chip (MCP2515) does not answer at the start, every value is dashes and NO CAN shows on the bottom line of
  each page but the Engine page (no room there), in place of the status letters on the Flight page. Until 1.7.47 the
  display then showed simulated data, with the status letters all OK.
  Status letters I A G E (IMU, AIR, GPS, EFIS): the letter when the module's heartbeat says OK, a lower case letter when it
  says degraded or starting. When no heartbeat has come for 3 s, or it says failed, the lower case letter flashes against a
  dash: quickly for the first 5 s as the warning, then slowly for as long as the fault lasts. The letter still says which
  module.

  USB serial test commands (115200), only in a build with FAULT_INJECT 1: a ! and then the letter, for example !M1.
  The P R S A U commands act on the simulation:
      !B <0|1>  backlight off / on
      !M <0|1>  0 = real CAN data (the default, always), 1 = simulated data
      !P <deg>  hold the pitch (positive = nose up)      !R <deg>  hold the roll (positive turns the horizon clockwise, as on the EFIS)
      !C <khz>  I2C clock in kHz (default 400)
      !A        back to the moving simulation
      !H        hang core 1 on purpose, to test the watchdog
      !U <ms>   horizon update period in ms (default 100, 0 = as fast as the display allows)
      !S <hz>   sweep the roll +/-45 degrees and the pitch +/-10 degrees at this many cycles per second (0 = off)
  Each turn or push of the encoder prints the mode, selected field, QNH and page. Once a second the serial port shows how many
  horizon updates were made and the mean time of one, the CAN frames per second, the QNH state and the encoder reads that failed.

  Encoder reads: the seesaw library's own reads do not say when a read failed and return whatever was in memory, which
  can be a turn of thousands of clicks (in QNH adjust: the QNH clamped to 28.00 or 31.00 and sent to every device) or
  a push nobody made. So the encoder is read with our own checked reads (KnobSeesaw, as the round display): a failed
  read is no turn and leaves the button as it was at the last good read, and more than ENCODER_MAX_CLICKS in one read
  is thrown away.
*/

#include <Wire.h>
#include <Adafruit_LiquidCrystal.h>
#include <Adafruit_seesaw.h>
#include <EEPROM.h>
#include "src/Adafruit_MCP2515/src/Adafruit_MCP2515.h"   // patched copy, see Sensors/Libraries/README.md
#include "EngineData.h"

#define VERSION "1.7.57"

#define FAULT_INJECT 1    // test commands on USB serial (above). Set it to 0 for flight: then nothing on USB can start the simulation

const uint8_t LCD_COLS = 20;
const uint8_t LCD_ROWS = 4;

// Watchdog and I2C timeout
const uint32_t WATCHDOG_MS = 2000;
const uint32_t I2C_TIMEOUT_MS = 25;
volatile bool core1Ready = false;                    // set at the end of setup1, for the heartbeat
volatile uint32_t core1Beat = 0;                     // millis() at the last pass of loop1

// CAN
const uint8_t CAN_CS_PIN = 7;
const long CAN_BAUDRATE = 250000;
const uint16_t ID_AIR_DATA = 0x28, ID_OAT = 0x2A, ID_AHRS_ORIENT = 0x48, ID_AHRS_ACCEL = 0x49;
const uint16_t ID_TIME_SYNC = 0x66, ID_GPS_POSITION = 0x63, ID_GPS_SPEED_TRACK = 0x64, ID_GPS_STATUS = 0x65;
const uint16_t ID_HEARTBEAT_FIRST = 0x700;           // 0x700 EFIS, 0x701 IMU, 0x702 AIR, 0x703 GPS
// MGL RDAC XF at CAN address 32: ID = 0x200 + message type (Protocol/mgl_can_messages.yaml). It has no heartbeat.
const uint16_t ID_RDAC_TC_1_4 = 0x202, ID_RDAC_TC_5_8 = 0x203, ID_RDAC_ANALOG = 0x205, ID_RDAC_SUPPLY = 0x207, ID_RDAC_RPM_MAP = 0x208;
const uint16_t ID_HEARTBEAT_BACKUP = 0x704;          // this display
const uint16_t ID_SPEEDS_LIMITS = 0x460, ID_SPEEDS_VSPEEDS = 0x461, ID_SPEEDS_REQUEST = 0x462;   // from the EFIS
const uint16_t ID_SPEEDS_LIMITS_ANSWER = 0x466, ID_SPEEDS_VSPEEDS_ANSWER = 0x467;               // this display's answers
// The speeds record kept in the flash (the EEPROM sector, see speedsLoad): a mark, each set with a flag saying it was
// received, and a checksum
const uint8_t LIMITS_COUNT = 5, VSPEEDS_COUNT = 4;
const uint8_t SPEEDS_WANT_LIMITS = 0x01, SPEEDS_WANT_VSPEEDS = 0x02;    // the request's bits
const uint32_t SPEEDS_ANSWER_JITTER_MS = 50;
const uint16_t SPEEDS_MARK = 0x5350;                                    // "SP"
struct SpeedsRecord {
  uint16_t mark;
  uint8_t haveLimits, haveVSpeeds;
  uint8_t limits[LIMITS_COUNT];       // Vso, Vs1, Vfe, Vno, Vne (kt)
  uint8_t vspeeds[VSPEEDS_COUNT];     // Vr, Vx, Vy, Vg (kt)
  uint8_t checksum;
};
const uint32_t HEARTBEAT_PERIOD_MS = 1000;
const int16_t MARKER_INT16 = 0x7FFF;
const int32_t MARKER_INT32 = 0x7FFFFFFF;
const uint32_t MAX_AGE_AIR_MS = 500;                 // "treated as lost after", Protocol/CAN_PROTOCOL.md
const uint32_t MAX_AGE_ATTITUDE_MS = 500;
const uint32_t MAX_AGE_ACCEL_MS = 500;
const uint32_t MAX_AGE_OAT_MS = 1500;
const uint32_t MAX_AGE_GPS_MS = 3500;               // the GPS frames, the status and the time sync come once a second
const uint32_t MAX_AGE_HEARTBEAT_MS = 3000;
const uint32_t MAX_AGE_RDAC_FAST_MS = 1000;          // 0x208 (every 200 ms): older than this and the RDAC is lost, all engine values fail
const uint32_t MAX_AGE_RDAC_MS = 1500;               // the other RDAC frames (every 500 ms); Protocol/engine_conversions.yaml timeouts

const uint32_t ALARM_FLASH_MS = 250;                 // an alarm blanks its value for this long, then shows it for this long
const int GPS_TRACK_MIN_SPEED_KT = 2;                // the module holds the track at 0 below this ground speed
const uint32_t STATUS_WARNING_MS = 5000;             // a module that has just failed flashes quickly for this long...
const uint32_t STATUS_WARNING_FLASH_MS = 500;        // (letter, then dash, each for this long)
const uint32_t STATUS_FLASH_MS = 1500;               // ...then slowly
const float STANDARD_GRAVITY = 9.80665f;
const uint32_t I2C_CLOCK_HZ = 400000;   // 100 kHz made one horizon update take 150 ms, 400 kHz takes 35 ms

// encoder
const uint8_t ENCODER_I2C_ADDRESSES[] = { 0x36, 0x37 };   // 0x37: a knob with its A0 pad bridged
const uint8_t SEESAW_SWITCH_PIN = 24;
const int ENCODER_SIGN = -1;          // a clockwise turn gives a negative count on this encoder
const unsigned long ENCODER_POLL_MS = 10;
const int ENCODER_MAX_CLICKS = 20;    // more than this in one read cannot be a hand on the knob: a bad read, thrown away
const unsigned long MARKER_FLASH_MS = 500;

// fields, in clockwise order around the display
enum Field : uint8_t { FIELD_QNH, FIELD_PAGE, FIELD_BACKLIGHT, FIELD_TIME, FIELD_COUNT };
struct Position { uint8_t col, row; };
const Position MARKER_POS[FIELD_COUNT] = { { 13, 3 }, { 2, 3 }, { 2, 0 }, { 0, 1 } };   // the column between the label and the value (the time has no label: before it)
const Field FLIGHT_FIELDS[] = { FIELD_QNH, FIELD_PAGE };           // clockwise from the lower right
const Field GPS_FIELDS[] = { FIELD_PAGE, FIELD_TIME };
const Field ENGINE_FIELDS[] = { FIELD_PAGE };
const Field CYLINDERS_FIELDS[] = { FIELD_PAGE };
const Field SYSTEM_FIELDS[] = { FIELD_PAGE, FIELD_BACKLIGHT };
const Field VERSIONS_FIELDS[] = { FIELD_PAGE };
const uint8_t PAGE_FLIGHT = 1, PAGE_GPS = 2, PAGE_ENGINE = 3, PAGE_CYLINDERS = 4, PAGE_SYSTEM = 5, PAGE_VERSIONS = 6;
const char MARKER_CHAR = 0x7E;                       // the built-in right arrow
const uint8_t BAR_LEFT_SLOT = 6, BAR_RIGHT_SLOT = 7; // custom characters: the lines on each side of the horizon (columns 7 and 11, rows 0 to 2)
const uint8_t SLIP_COL = 8, SLIP_ROW = 2;            // the slip track: 3 cells under the horizon
const int SLIP_SIGN = 1;                             // -1 if the ball moves the wrong way (depends on how the IMU is mounted)
const float SLIP_DEGREES_PER_STEP = 20 / 3.0f / 5;    // one ball width (5 steps) out is 6.7 degrees, as on the other displays; 6 steps either side of centre
const int SLIP_BALL_PX = 5;                          // the ball is 5 x 5 pixels
const int SLIP_POSITIONS = 13;                       // its left pixel can be at 0 to 12 of the 17 pixels of the track (gaps included)
const int QNH_MIN = 2800;                            // inHg x 100
const int QNH_MAX = 3100;
const int PAGE_COUNT = 6;

// mini horizon
const uint8_t HZ_COL = 8;            // top left cell: in the middle of the screen, rows 0 and 1
const uint8_t HZ_ROW = 0;
const uint8_t HZ_CELLS_WIDE = 3;
const uint8_t HZ_CELLS_HIGH = 2;
const int HZ_GAP_PX = 1;             // the blank space between characters, counted as part of the picture but never drawn
const int HZ_WIDTH_PX = HZ_CELLS_WIDE * 5 + (HZ_CELLS_WIDE - 1) * HZ_GAP_PX;
const int HZ_HEIGHT_PX = HZ_CELLS_HIGH * 8 + (HZ_CELLS_HIGH - 1) * HZ_GAP_PX;
const float HZ_PX_PER_DEG = 0.5f;    // pitch scale: the full height shows about +/- 16 degrees
const float HZ_MAX_ROLL_DEG = 60.0f;

Adafruit_LiquidCrystal lcd(0);       // I2C address 0x20 + 0 (A0-A2 not jumpered)
Adafruit_MCP2515 can(CAN_CS_PIN);
// The seesaw library's getEncoderDelta() and digitalRead() ignore a failed I2C read and return whatever was in their
// buffer. These two reads say whether they worked (the same class as in the round display, BackupEFIS.ino).
class KnobSeesaw : public Adafruit_seesaw {
public:
  KnobSeesaw(TwoWire *bus = NULL) : Adafruit_seesaw(bus) {}

  // The turn since the last read. False if the read failed.
  bool readDelta(int32_t &delta) {
    uint8_t buf[4];
    if (!read(SEESAW_ENCODER_BASE, SEESAW_ENCODER_DELTA, buf, 4)) return false;
    delta = (int32_t)(((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | buf[3]);
    return true;
  }

  // Whether the button on 'pin' is pressed (it pulls the pin low). False if the read failed.
  bool readPressed(uint8_t pin, bool &pressed) {
    uint8_t buf[4];
    if (!read(SEESAW_GPIO_BASE, SEESAW_GPIO_BULK, buf, 4)) return false;
    const uint32_t pins = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | buf[3];
    pressed = (pins & (1ul << pin)) == 0;
    return true;
  }
};

KnobSeesaw encoder;
bool encoderFound = false;
volatile uint32_t encoderBadReads = 0;      // encoder reads that failed or gave too many clicks, for the serial report

Field selectedField = FIELD_PAGE;           // a turn at power-up changes the page; push, then turn, to reach the QNH
bool adjusting = true;
int page = PAGE_FLIGHT;
bool backlightOn = true;
volatile bool timeIsLocal = false;           // the time shown: UTC, or the local time. Core 1 changes it, core 0 keeps it in the flash

// --- Data shared between the cores ------------------------------------------------------------------------------------
// Core 0 writes, core 1 reads. Each signal is a value, whether the sender marked it valid, and the time it arrived.
struct Signal {
  volatile int32_t value = 0;
  volatile bool valid = false;
  volatile uint32_t time = 0;       // millis() when it last arrived; 0 = never
};
Signal sigAirspeed, sigAltitude, sigVerticalSpeed;   // kt, ft, ft/min
Signal sigHeading, sigPitch, sigRoll;                // deg x 10
Signal sigOat;                                       // deg C x 10
Signal sigAccelY, sigAccelZ;                         // m/s2 x 100
Signal sigGpsLat, sigGpsLon;                         // deg x 1e6
Signal sigGpsSpeed, sigGpsAlt, sigGpsTrack;          // kt, ft, deg (magnetic)
Signal sigGpsTime;                                   // UTC, seconds since midnight
Signal sigGpsFixType, sigGpsSats, sigGpsHdop;        // fix type 1 none / 2 2D / 3 3D, satellites, HDOP x 100
Signal sigTc[8];                                     // RDAC thermocouples 1 to 8, deg C before the cold junction is added (1 to 4 EGT, 5 to 8 CHT)
Signal sigRdacColdJunction, sigRdacSupply;           // deg C; volts x 57.3758 (raw)
Signal sigRdacOilT, sigRdacOilP;                     // raw ADC counts
Signal sigRdacRpm, sigRdacRpm2, sigRdacCurrent;      // 0x208: raw rpm1 and rpm2 (pulses), raw current ADC counts. sigRdacRpm also times the RDAC itself
struct Heartbeat {
  volatile uint8_t state = 0;
  volatile uint8_t version[3] = { 0, 0, 0 };         // major, minor, patch
  volatile uint32_t time = 0;
};
Heartbeat heartbeats[4];                             // indexed by the node number: 0 EFIS, 1 IMU, 2 AIR, 3 GPS
volatile uint32_t canFrames = 0;                     // frames received, for the once-a-second report
bool canUp = false;
volatile bool canTried = false;      // setup() has tried to start the CAN chip (it first waits up to 3 s for USB serial)
volatile int qnhValue = 2992;                        // inHg x 100; core 0 writes, core 1 reads (see QNH below)
volatile bool qnhIsSet = false;                      // false: 29.92 "not set", never sent
volatile bool qnhMismatch = false;

// What the page shows: a value and whether it may be shown. With the engine's (EngineData.h)
struct View : EngineValues {
  bool hasAirspeed = false, hasAltitude = false, hasVerticalSpeed = false, hasHeading = false;
  bool hasAttitude = false, hasOat = false, hasG = false, hasSlip = false;
  int airspeed = 0, altitude = 0, verticalSpeed = 0, heading = 0, oat = 0;
  float pitch = 0, roll = 0, g = 1, slip = 0;           // degrees; g; degrees
  bool hasPosition = false, hasGpsSpeed = false, hasGpsTrack = false, hasGpsAlt = false, hasTime = false, hasFixStatus = false;
  double lat = 0, lon = 0;
  int gpsSpeed = 0, gpsTrack = 0, gpsAlt = 0, hour = 0, minute = 0, fixType = 1, sats = 0, hdop100 = 0;
};

// Core 0 can store a time a moment later than the 'now' core 1 read, so the age can be negative: use a signed difference
bool ageWithin(uint32_t time, uint32_t maxAgeMs, uint32_t now) {
  return time != 0 && (int32_t)(now - time) <= (int32_t)maxAgeMs;
}

bool fresh(const Signal &sig, uint32_t maxAgeMs, uint32_t now) {
  return sig.valid && ageWithin(sig.time, maxAgeMs, now);
}

// Headings and tracks are shown as 001 to 360, as on the other displays
int northIs360(int degrees) { return degrees == 0 ? 360 : degrees; }

// --- The engine --------------------------------------------------------------------------------------------------------
EngineSettings engineSet;                            // in use on core 1 (engineSettingsTake)
EngineAlarms alarms;

void engineViewFromCan(View &v, uint32_t now) {
  RdacRaw raw;
  raw.heard = ageWithin(sigRdacRpm.time, MAX_AGE_RDAC_FAST_MS, now);
  raw.tcOk[0] = fresh(sigTc[0], MAX_AGE_RDAC_MS, now);
  raw.tcOk[1] = fresh(sigTc[4], MAX_AGE_RDAC_MS, now);
  raw.analogOk = fresh(sigRdacOilT, MAX_AGE_RDAC_MS, now);
  raw.supplyOk = fresh(sigRdacColdJunction, MAX_AGE_RDAC_MS, now);
  for (int i = 0; i < 8; i++) raw.tc[i] = sigTc[i].value;
  raw.coldJunction = sigRdacColdJunction.value;
  raw.oilT = sigRdacOilT.value;
  raw.oilP = sigRdacOilP.value;
  raw.supply = sigRdacSupply.value;
  raw.rpm[0] = sigRdacRpm.value;
  raw.rpm[1] = sigRdacRpm2.value;
  raw.current = sigRdacCurrent.value;
  engineFromRdac(v, raw, engineSet);
}

void viewFromCan(View &v, uint32_t now) {
  v.hasAirspeed = fresh(sigAirspeed, MAX_AGE_AIR_MS, now);
  v.airspeed = sigAirspeed.value;
  v.hasAltitude = fresh(sigAltitude, MAX_AGE_AIR_MS, now);
  v.altitude = sigAltitude.value;
  v.hasVerticalSpeed = fresh(sigVerticalSpeed, MAX_AGE_AIR_MS, now);
  v.verticalSpeed = sigVerticalSpeed.value;       // as the AIR module sends it: it holds the value steady itself
  v.hasHeading = fresh(sigHeading, MAX_AGE_ATTITUDE_MS, now);
  v.heading = ((sigHeading.value + 5) / 10) % 360;
  v.hasAttitude = fresh(sigPitch, MAX_AGE_ATTITUDE_MS, now) && fresh(sigRoll, MAX_AGE_ATTITUDE_MS, now);
  v.pitch = sigPitch.value / 10.0f;
  v.roll = sigRoll.value / 10.0f;
  v.hasOat = fresh(sigOat, MAX_AGE_OAT_MS, now);
  v.oat = lroundf(sigOat.value / 10.0f);
  v.hasG = fresh(sigAccelZ, MAX_AGE_ACCEL_MS, now);
  v.g = sigAccelZ.value / 100.0f / STANDARD_GRAVITY;
  // The slip: the angle of the sideways acceleration to the vertical one, as on the other displays (the IMU has smoothed them)
  const float y = sigAccelY.value, z = sigAccelZ.value;
  v.hasSlip = fresh(sigAccelY, MAX_AGE_ACCEL_MS, now) && v.hasG;
  v.slip = (y == 0 && z == 0) ? 0 : atanf(y / z) * 180.0f / (float)M_PI;

  v.hasPosition = fresh(sigGpsLat, MAX_AGE_GPS_MS, now) && fresh(sigGpsLon, MAX_AGE_GPS_MS, now);
  v.lat = sigGpsLat.value / 1e6;
  v.lon = sigGpsLon.value / 1e6;
  v.hasGpsSpeed = fresh(sigGpsSpeed, MAX_AGE_GPS_MS, now);
  v.gpsSpeed = sigGpsSpeed.value;
  v.hasGpsTrack = fresh(sigGpsTrack, MAX_AGE_GPS_MS, now) && v.hasGpsSpeed && v.gpsSpeed >= GPS_TRACK_MIN_SPEED_KT;
  v.gpsTrack = sigGpsTrack.value;
  v.hasGpsAlt = fresh(sigGpsAlt, MAX_AGE_GPS_MS, now);
  v.gpsAlt = sigGpsAlt.value;
  // The clock counts on from the last GPS time with this display's own timer, so it keeps running without the GPS (as the
  // other displays). There is none until the first one after power-up
  const uint32_t timeHeard = sigGpsTime.time;
  v.hasTime = timeHeard != 0;
  const uint32_t minutes = (sigGpsTime.value + (int32_t)(now - timeHeard) / 1000) / 60 % 1440;
  v.hour = minutes / 60;
  v.minute = minutes % 60;
  v.hasFixStatus = fresh(sigGpsFixType, MAX_AGE_GPS_MS, now);
  v.fixType = sigGpsFixType.value;
  v.sats = sigGpsSats.value;
  v.hdop100 = sigGpsHdop.value;
  engineViewFromCan(v, now);
}

// --- Simulation (!M 1) ------------------------------------------------------------------------------------------------
bool simulate = false;               // only ever set by the !M 1 command

// The CAN chip did not answer at the start: nothing can be shown, and each page says NO CAN
bool noCan() { return canTried && !canUp && !simulate; }
bool holdPitch = false, holdRoll = false;
float heldPitch = 0, heldRoll = 0;
unsigned long horizonPeriodMs = 100;
float sweepHz = 0;

void viewFromSimulation(View &v, uint32_t now) {
  const float t = now / 1000.0f;
  v.hasAirspeed = v.hasAltitude = v.hasVerticalSpeed = v.hasHeading = v.hasAttitude = v.hasOat = v.hasG = true;
  v.hasPosition = v.hasGpsSpeed = v.hasGpsTrack = v.hasGpsAlt = v.hasTime = v.hasFixStatus = true;
  v.lat = 43.6532;
  v.lon = -79.3832;
  v.gpsSpeed = v.airspeed;
  v.gpsTrack = v.heading;
  v.gpsAlt = v.altitude - 20;
  v.hour = 14;
  v.minute = 32;
  v.fixType = 3;
  v.sats = 9;
  v.hdop100 = 110;
  v.airspeed = 105 + (int)(8 * sin(t * 0.5f));
  v.altitude = 4520 + (int)(150 * sin(t * 0.1f));
  v.verticalSpeed = (int)(500 * cos(t * 0.1f));
  v.heading = ((int)(t * 6) + 270) % 360;
  v.oat = 12;
  v.rdac = v.hasRpm = v.hasOilP = v.hasOilT = v.hasVolts = v.hasAmps = true;
  v.rpm = 2450 + (int)(50 * sin(t * 0.5f));
  v.oilP = 3.4f + 0.2f * sin(t * 0.3f);
  v.oilT = 95;
  v.volts = 13.9f;
  v.amps = -3.5f;
  for (int i = 0; i < 4; i++) {
    v.hasEgt[i] = true;
    v.hasCht[i] = !engineSet.heads || i < 2;
    v.egt[i] = 690 + 10 * i + (int)(8 * sin(t * 0.4f + i));
    v.cht[i] = 170 + 4 * i + (int)(3 * sin(t * 0.3f + i));
  }
  v.g = 1.0f + 0.1f * sin(t * 0.7f);
  v.hasSlip = true;
  v.slip = 7.0f * sin(t * 0.6f);
  v.pitch = holdPitch ? heldPitch : 8.0f * sin(t * 0.4f);
  v.roll = holdRoll ? heldRoll : 35.0f * sin(t * 0.25f);
  if (sweepHz > 0) {
    const float phase = 2.0f * (float)M_PI * sweepHz * t;
    v.roll = 45.0f * sin(phase);
    v.pitch = 10.0f * sin(phase * 0.5f);
  }
}

// Write a fixed-width string at col,row (pads/truncates, avoids clear() flicker)
void printAt(uint8_t col, uint8_t row, const char *s, uint8_t width) {
  char buf[LCD_COLS + 1];
  snprintf(buf, sizeof(buf), "%-*.*s", width, width, s);
  lcd.setCursor(col, row);
  lcd.print(buf);
}

// --- Custom character slots ---------------------------------------------------------------------------------------------
// The display has 8 custom characters. Slots 6 and 7 are the lines on each side of the horizon. The other 6 are handed out as needed to the horizon cells (owners 0 to
// 5) and to the cells of the slip track (owners 6 to 8). The CGRAM is written only when a glyph changes.
const int CHAR_BLANK = 0x20, CHAR_SOLID = 0xFF;      // the built-in blank and solid block
const int NO_OWNER = -1, RESERVED = -2;
const int OWNER_SLIP = 6;                            // the slip track cells are owners 6, 7 and 8
const int OWNER_GPS_ICON = 9;                       // the GPS icon on the GPS page is owners 9 to 13
int slotOwner[8] = { NO_OWNER, NO_OWNER, NO_OWNER, NO_OWNER, NO_OWNER, NO_OWNER, NO_OWNER, NO_OWNER };
uint8_t slotData[8][8];

void slotsInit() {
  memset(slotData, 0xFF, sizeof(slotData));          // no real glyph has a row of 0xFF, so the first write always happens
  slotOwner[BAR_LEFT_SLOT] = RESERVED;               // the two lines are loaded once and never handed out
  slotOwner[BAR_RIGHT_SLOT] = RESERVED;
}

int slotAcquire(int owner) {
  for (int slot = 0; slot < 8; slot++) if (slotOwner[slot] == owner) return slot;
  for (int slot = 0; slot < 8; slot++) {
    if (slotOwner[slot] == NO_OWNER) { slotOwner[slot] = owner; return slot; }
  }
  return -1;                                         // none free
}

void slotRelease(int owner) {
  for (int slot = 0; slot < 8; slot++) if (slotOwner[slot] == owner) slotOwner[slot] = NO_OWNER;
}

void slotWrite(int slot, const uint8_t *glyph) {
  if (memcmp(slotData[slot], glyph, 8) == 0) return;
  lcd.createChar(slot, (uint8_t *)glyph);
  memcpy(slotData[slot], glyph, 8);
}

// Put a character in a screen position if it is not already there
void putChar(uint8_t col, uint8_t row, int code, int *shownCode) {
  if (*shownCode == code) return;
  lcd.setCursor(col, row);
  lcd.write((uint8_t)code);
  *shownCode = code;
}

// --- The mini horizon -------------------------------------------------------------------------------------------------------
const int HZ_CELLS = HZ_CELLS_WIDE * HZ_CELLS_HIGH;
int hzShown[HZ_CELLS] = { -1, -1, -1, -1, -1, -1 };  // the character on the screen for each cell; -1 = unknown

// Put the horizon on the screen again at the next update (after the screen was cleared)
void horizonDraw() {
  for (int i = 0; i < HZ_CELLS; i++) hzShown[i] = -1;
}

// Draw the horizon. Ground is filled, sky is blank. A cell that is all sky or all ground uses the built-in blank or solid
// block; only a cell the line crosses takes a custom character.
// pitchDeg: positive = nose up (the horizon moves down). rollDeg: positive turns the horizon clockwise (the right end drops), the same as the EFIS page does with the bus value.
void horizonUpdate(float pitchDeg, float rollDeg) {
  rollDeg = constrain(rollDeg, -HZ_MAX_ROLL_DEG, HZ_MAX_ROLL_DEG);
  const float slope = -tanf(rollDeg * (float)M_PI / 180.0f);   // screen y points down: a clockwise turn lowers the right end
  const float cx = (HZ_WIDTH_PX - 1) / 2.0f;
  const float cy = (HZ_HEIGHT_PX - 1) / 2.0f + pitchDeg * HZ_PX_PER_DEG;

  uint8_t glyph[HZ_CELLS][8];
  int ground[HZ_CELLS];                              // ground pixels in the cell, of 40
  for (int cell = 0; cell < HZ_CELLS; cell++) {
    const int cellX = (cell % HZ_CELLS_WIDE) * (5 + HZ_GAP_PX);
    const int cellY = (cell / HZ_CELLS_WIDE) * (8 + HZ_GAP_PX);
    ground[cell] = 0;
    for (uint8_t row = 0; row < 8; row++) {
      uint8_t bits = 0;
      for (uint8_t col = 0; col < 5; col++) {
        const float horizonY = cy - slope * ((cellX + col) - cx);
        if ((cellY + row) > horizonY) { bits |= 1 << (4 - col); ground[cell]++; }
      }
      glyph[cell][row] = bits;
    }
  }

  for (int cell = 0; cell < HZ_CELLS; cell++) if (ground[cell] == 0 || ground[cell] == 40) slotRelease(cell);   // free slots first
  for (int cell = 0; cell < HZ_CELLS; cell++) {
    int code;
    if (ground[cell] == 0) {
      code = CHAR_BLANK;
    } else if (ground[cell] == 40) {
      code = CHAR_SOLID;
    } else {
      const int slot = slotAcquire(cell);
      if (slot >= 0) { slotWrite(slot, glyph[cell]); code = slot; }
      else code = ground[cell] > 20 ? CHAR_SOLID : CHAR_BLANK;     // no slot free: the nearer of the two
    }
    putChar(HZ_COL + cell % HZ_CELLS_WIDE, HZ_ROW + cell / HZ_CELLS_WIDE, code, &hzShown[cell]);
  }
}

// Test commands from USB: a ! and then a letter, so that stray characters do nothing (as on the other modules)
#if FAULT_INJECT
void serialCommands() {
  static bool bangSeen = false;
  while (Serial.available()) {
    char cmd = toupper(Serial.read());
    if (cmd == '!') { bangSeen = true; continue; }
    if (!bangSeen) continue;
    bangSeen = false;
    if (cmd == 'P') { heldPitch = Serial.parseFloat(); holdPitch = true; }
    else if (cmd == 'R') { heldRoll = Serial.parseFloat(); holdRoll = true; }
    else if (cmd == 'U') { horizonPeriodMs = max(0L, Serial.parseInt()); }
    else if (cmd == 'S') { sweepHz = max(0.0f, Serial.parseFloat()); holdPitch = holdRoll = false; }
    else if (cmd == 'C') { const long khz = Serial.parseInt(); if (khz > 0) Wire.setClock(1000L * khz); }
    else if (cmd == 'B') { backlightOn = Serial.parseInt() != 0; lcd.setBacklight(backlightOn ? HIGH : LOW); }
    else if (cmd == 'M') { simulate = Serial.parseInt() != 0; }
    else if (cmd == 'A') { holdPitch = holdRoll = false; sweepHz = 0; horizonPeriodMs = 100; }
    else if (cmd == 'H') { Serial.println("Hanging core 1"); while (1) {} }
  }
}
#else
void serialCommands() {}
#endif

// --- The slip ball ---------------------------------------------------------------------------------------------------------
// The track is the 3 cells under the horizon, 17 pixels wide with the gaps between the cells counted (the gaps are never
// drawn). The ball is 5 x 5 pixels with its left pixel at 'position' (0 to 12), so it can straddle two cells. A line runs under
// it on row 6, level with the built-in _ that the cells without the ball show.
int slipShown[3] = { -1, -1, -1 };                   // the character on the screen for each cell of the track; -1 = unknown

void slipForget() { for (int i = 0; i < 3; i++) slipShown[i] = -1; }

void slipDraw(int position) {
  const uint8_t ballRows[5] = { 0b01110, 0b11111, 0b11111, 0b11111, 0b01110 };
  uint8_t glyph[3][8] = {};
  bool hasBall[3] = { false, false, false };
  for (int i = 0; i < SLIP_BALL_PX; i++) {                         // each row of the ball
    for (int j = 0; j < SLIP_BALL_PX; j++) {                       // each pixel of the row
      const int x = position + j;
      const int cell = x / (5 + HZ_GAP_PX), column = x % (5 + HZ_GAP_PX);
      if (column > 4 || !(ballRows[i] & (1 << (4 - j)))) continue;   // the gap, or a pixel the ball does not have
      glyph[cell][i] |= 1 << (4 - column);
      hasBall[cell] = true;
    }
  }
  for (int cell = 0; cell < 3; cell++) if (!hasBall[cell]) slotRelease(OWNER_SLIP + cell);
  for (int cell = 0; cell < 3; cell++) {
    int code = '_';
    if (hasBall[cell]) {
      glyph[cell][6] = 0b11111;                                    // the line
      const int slot = slotAcquire(OWNER_SLIP + cell);
      if (slot >= 0) { slotWrite(slot, glyph[cell]); code = slot; }
    }
    putChar(SLIP_COL + cell, SLIP_ROW, code, &slipShown[cell]);
  }
}

// The lines on each side of the horizon: the right pixel column of the cell for the left one, the left pixel column for the right
// one, so that both are one pixel (the gap between characters) from the horizon
void markerCreate() {
  uint8_t left[8] = { 0b00001, 0b00001, 0b00001, 0b00001, 0b00001, 0b00001, 0b00001, 0b00001 };
  uint8_t right[8] = { 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000, 0b10000 };
  lcd.createChar(BAR_LEFT_SLOT, left);
  lcd.createChar(BAR_RIGHT_SLOT, right);
}

// Find the encoder on either I2C bus (the STEMMA QT connector is Wire1 on the Feather RP2040)
bool encoderBegin() {
  TwoWire *buses[] = { &Wire, &Wire1 };
  const char *names[] = { "Wire", "Wire1" };
  for (uint8_t i = 0; i < 2; i++) {
    if (i == 1) { Wire1.begin(); Wire1.setClock(I2C_CLOCK_HZ); }
    for (uint8_t address : ENCODER_I2C_ADDRESSES) {
      encoder = KnobSeesaw(buses[i]);
      if (encoder.begin(address)) {
        encoder.pinMode(SEESAW_SWITCH_PIN, INPUT_PULLUP);
        int32_t before;
        encoder.readDelta(before);     // discard turns made before now
        Serial.printf("Encoder found on %s at 0x%02X, seesaw version %lu\n", names[i], address, encoder.getVersion() >> 16);
        return true;
      }
    }
  }
  Serial.println("Encoder not found on Wire or Wire1");
  return false;
}

const Field *pageFields(int forPage, int &count) {
  if (forPage == PAGE_SYSTEM) { count = sizeof(SYSTEM_FIELDS) / sizeof(SYSTEM_FIELDS[0]); return SYSTEM_FIELDS; }
  if (forPage == PAGE_CYLINDERS) { count = sizeof(CYLINDERS_FIELDS) / sizeof(CYLINDERS_FIELDS[0]); return CYLINDERS_FIELDS; }
  if (forPage == PAGE_ENGINE) { count = sizeof(ENGINE_FIELDS) / sizeof(ENGINE_FIELDS[0]); return ENGINE_FIELDS; }
  if (forPage == PAGE_VERSIONS) { count = sizeof(VERSIONS_FIELDS) / sizeof(VERSIONS_FIELDS[0]); return VERSIONS_FIELDS; }
  if (forPage == PAGE_GPS) { count = sizeof(GPS_FIELDS) / sizeof(GPS_FIELDS[0]); return GPS_FIELDS; }
  count = sizeof(FLIGHT_FIELDS) / sizeof(FLIGHT_FIELDS[0]);
  return FLIGHT_FIELDS;
}

// Apply a turn of 'clicks' (positive = clockwise) to the selected field, or move the selection
void encoderTurned(int clicks) {
  if (adjusting) {
    if (selectedField == FIELD_QNH) {
      rp2040.fifo.push_nb((uint32_t)clicks);   // core 0 owns the QNH
    } else if (selectedField == FIELD_PAGE) {
      page = ((page - 1 + clicks) % PAGE_COUNT + PAGE_COUNT) % PAGE_COUNT + 1;
    } else if (selectedField == FIELD_BACKLIGHT) {
      if (clicks % 2 != 0) backlightOn = !backlightOn;   // each click in either direction changes the state
      lcd.setBacklight(backlightOn ? HIGH : LOW);
    } else if (selectedField == FIELD_TIME) {
      if (clicks % 2 != 0) timeIsLocal = !timeIsLocal;
    }
  } else {
    int count;
    const Field *fields = pageFields(page, count);
    int index = 0;
    for (int i = 0; i < count; i++) if (fields[i] == selectedField) index = i;
    index = ((index + clicks) % count + count) % count;
    selectedField = fields[index];
  }
  Serial.printf("%s field=%d qnh=%d.%02d page=%d backlight=%d\n", adjusting ? "adjust" : "select", selectedField, qnhValue / 100,
                qnhValue % 100, page, backlightOn);
}


// --- An alarm acknowledged, between the cores (AlarmAck.h) ---------------------------------------------------------------
AlarmAck alarmAck(1);                                // device 1; owned by core 0
auto_init_mutex(ackMutex);
uint16_t ackToSend = 0, ackHeard = 0;                // from core 1 to core 0, and from core 0 to core 1, with the mutex

uint16_t ackPass(uint16_t &box, uint16_t add) {      // add some, or take what is there (add 0)
  mutex_enter_blocking(&ackMutex);
  const uint16_t was = box;
  box = add ? was | add : 0;
  mutex_exit(&ackMutex);
  return was;
}
void ackPressed(uint16_t channels) { if (channels) ackPass(ackToSend, channels); }      // core 1

// Call every pass of loop() on core 0
void ackService(uint32_t now) {
  uint8_t b[8];
  alarmAck.press(ackPass(ackToSend, 0));
  if (!alarmAck.due(now, b) || !canUp) return;
  can.beginPacket(alarmAck.id());
  can.write(b, 8);
  can.endPacket();
}

void encoderPoll() {
  static unsigned long lastPoll = 0;
  static bool wasPressed = false;
  const unsigned long now = millis();
  if (!encoderFound || now - lastPoll < ENCODER_POLL_MS) return;
  lastPoll = now;

  // A read that failed is no turn, and more than ENCODER_MAX_CLICKS in one read is not a hand on the knob (see the top)
  int32_t delta = 0;
  if (!encoder.readDelta(delta)) { delta = 0; encoderBadReads++; }
  else if (abs(delta) > ENCODER_MAX_CLICKS) { delta = 0; encoderBadReads++; }
  if (delta != 0) encoderTurned(ENCODER_SIGN * delta);

  bool pressed = wasPressed;                 // a read that failed leaves the button as it was at the last good read
  if (!encoder.readPressed(SEESAW_SWITCH_PIN, pressed)) { pressed = wasPressed; encoderBadReads++; }
  if (wasPressed && !pressed) {              // toggled on release, as on the EFIS
    if ((page == PAGE_ENGINE || page == PAGE_CYLINDERS) && alarms.unacknowledged()) {   // a flashing alarm: the push acknowledges it instead
      ackPressed(alarms.acknowledge());
      Serial.println("alarm acknowledged");
    } else {
      adjusting = !adjusting;
      Serial.println(adjusting ? "adjusting" : "selecting");
    }
  }
  wasPressed = pressed;
}

// --- QNH, owned by core 0 ---------------------------------------------------------------------------------------------
const uint16_t ID_STATIC_PRESSURE = 0x2B;            // AIR report of the QNH it uses, bytes 5-6 (inHg x 100) and 7 (flags)
const uint16_t ID_QNH_FIRST = 0x2C, ID_QNH_LAST = 0x33, ID_QNH_SEND = 0x2D;
const uint32_t QNH_LISTEN_MS = 2000;
const uint32_t QNH_SILENCE_MS = 1000;
const uint32_t QNH_SILENCE_JITTER_MS = 20;           // plus or minus, drawn once for each silent period
const uint32_t QNH_MIN_SEND_GAP_MS = 20;             // never more than 50 frames a second
const uint32_t QNH_HOLD_MS = 500;                    // a frame from before a change made here cannot undo it for this long
const uint32_t QNH_MISMATCH_AFTER_MS = 2000;
const uint32_t QNH_AIR_REPORT_MAX_AGE_MS = 1500;
const uint8_t AIR_FLAG_QNH_NOT_SET = 0x01;
const float INHG_X100_TO_HPA = 1.0f / 2.95299875f;

static bool qnhPending = false;                      // a changed value waiting to go out
static bool qnhHeld = false;                         // changed here within QNH_HOLD_MS...
static int qnhBefore = 0;                            // ...from this value...
static uint32_t qnhChangedAt = 0;                    // ...last at
static bool qnhEverSent = false;
static uint32_t qnhLastSend = 0, qnhLastActivity = 0, qnhSilenceDelay = QNH_SILENCE_MS;   // activity = QNH frame heard or sent
static int airQnh = -1;                              // -1 = the AIR module sent the invalid marker
static bool airNotSet = false;
static uint32_t airReportTime = 0, mismatchSince = 0;

uint32_t qnhDrawSilenceDelay() {
  return QNH_SILENCE_MS - QNH_SILENCE_JITTER_MS + rp2040.hwrand32() % (2 * QNH_SILENCE_JITTER_MS + 1);
}

// The receiver checks of the plan: 28.00 to 31.00 inHg, and the hPa field agrees with the inHg field to within 1 hPa
bool qnhFrameValid(int hpa, int x4) {
  if (x4 < QNH_MIN * 4 || x4 > QNH_MAX * 4) return false;
  return fabsf(x4 * 0.25f * INHG_X100_TO_HPA - hpa) <= 1.0f;
}

void qnhHeard(const uint8_t *b, uint32_t now) {
  const int hpa = int16At(b, 0), x4 = int16At(b, 2);
  if (!qnhFrameValid(hpa, x4)) return;
  if (qnhHeld && now - qnhChangedAt >= QNH_HOLD_MS) qnhHeld = false;
  if (qnhHeld && x4 / 4 == qnhBefore && qnhBefore != qnhValue) {
    qnhPending = true;                               // sent before our change: say ours again
    return;
  }
  qnhHeld = false;
  qnhValue = x4 / 4;
  qnhIsSet = true;
  qnhPending = false;                                // whatever was waiting is older than this frame
  qnhLastActivity = now;
  qnhSilenceDelay = qnhDrawSilenceDelay();
}

void qnhAirReport(const uint8_t *b, uint32_t now) {
  const int16_t inUse = int16At(b, 5);
  airQnh = (inUse == MARKER_INT16) ? -1 : inUse;
  airNotSet = (b[7] & AIR_FLAG_QNH_NOT_SET) != 0;
  airReportTime = now;
}

void qnhSend(uint32_t now) {
  if (canUp) {
    const int16_t hpa = lroundf(qnhValue * INHG_X100_TO_HPA);
    const int16_t x4 = qnhValue * 4;
    const uint8_t frame[8] = { (uint8_t)(hpa & 0xFF), (uint8_t)(hpa >> 8), (uint8_t)(x4 & 0xFF), (uint8_t)(x4 >> 8), 0, 0, 0, 0 };
    can.beginPacket(ID_QNH_SEND);
    can.write(frame, 8);
    can.endPacket();
  }
  qnhPending = false;
  qnhEverSent = true;
  qnhLastSend = now;
  qnhLastActivity = now;
  qnhSilenceDelay = qnhDrawSilenceDelay();
}

// Call every pass of loop() on core 0
void qnhService(uint32_t now) {
  // turns of the knob from core 1, in clicks
  while (rp2040.fifo.available()) {
    const int clicks = (int32_t)rp2040.fifo.pop();
    const int next = constrain(qnhValue + clicks, QNH_MIN, QNH_MAX);
    if (next != qnhValue) {
      // several clicks within QNH_HOLD_MS of each other are one change
      if (!qnhHeld || now - qnhChangedAt >= QNH_HOLD_MS) qnhBefore = qnhValue;
      qnhHeld = true;
      qnhChangedAt = now;
      qnhValue = next;
      qnhIsSet = true;
      qnhPending = true;
    }
  }

  const bool guardOk = !qnhEverSent || now - qnhLastSend >= QNH_MIN_SEND_GAP_MS;
  const bool silent = qnhIsSet && now >= QNH_LISTEN_MS && now - qnhLastActivity >= qnhSilenceDelay;
  if (guardOk && (qnhPending || silent)) qnhSend(now);

  // mismatch with the AIR module's report
  const bool airKnown = airReportTime != 0 && (int32_t)(now - airReportTime) <= (int32_t)QNH_AIR_REPORT_MAX_AGE_MS
                        && (airQnh >= 0 || airNotSet);
  const bool differs = qnhIsSet && airKnown && (airNotSet || airQnh != qnhValue);
  if (!differs) {
    mismatchSince = 0;
    qnhMismatch = false;
  } else {
    if (mismatchSince == 0) mismatchSince = now;
    qnhMismatch = now - mismatchSince > QNH_MISMATCH_AFTER_MS;
  }
}

// --- Speeds from the EFIS, owned by core 0 ----------------------------------------------------------------------------

SpeedsRecord speeds = {};
uint8_t speedsWanted = 0;             // the sets the EFIS asked for, not answered yet
uint32_t speedsAnswerAt = 0;

uint8_t speedsChecksum(const SpeedsRecord &r) {
  const uint8_t *b = (const uint8_t *)&r;
  uint8_t sum = 0xA5;
  for (size_t i = 0; i < offsetof(SpeedsRecord, checksum); i++) sum = (uint8_t)((sum << 1) | (sum >> 7)) ^ b[i];
  return sum;
}

// The EFIS's checks (EFIS/aircraft_settings.py): every speed 1 to 255; Vso <= Vs1 < Vno < Vne and Vso < Vfe <= Vne
bool limitsGood(const uint8_t *b) {
  for (uint8_t i = 0; i < LIMITS_COUNT; i++) if (b[i] == 0) return false;
  return b[0] <= b[1] && b[1] < b[3] && b[3] < b[4] && b[0] < b[2] && b[2] <= b[4];
}

bool vspeedsGood(const uint8_t *b) {
  for (uint8_t i = 0; i < VSPEEDS_COUNT; i++) if (b[i] == 0) return false;
  return true;
}

// At start up: the record from the flash, or nothing if it is missing or damaged
void speedsLoad() {
  EEPROM.begin(256);
  SpeedsRecord r;
  EEPROM.get(0, r);
  if (r.mark == SPEEDS_MARK && r.checksum == speedsChecksum(r)) {
    if (r.haveLimits && !limitsGood(r.limits)) r.haveLimits = 0;
    if (r.haveVSpeeds && !vspeedsGood(r.vspeeds)) r.haveVSpeeds = 0;
    speeds = r;
  } else {
    speeds = {};
    speeds.mark = SPEEDS_MARK;
  }
  Serial.printf("Speeds: limits %s, V-speeds %s\n", speeds.haveLimits ? "kept" : "none", speeds.haveVSpeeds ? "kept" : "none");
}

// Write the record (a flash sector: core 1 pauses for a moment). Only when a set has changed.
void speedsSave() {
  speeds.checksum = speedsChecksum(speeds);
  EEPROM.put(0, speeds);
  EEPROM.commit();
}

void speedsHeard(uint16_t id, const uint8_t *b, uint32_t now) {
  if (id == ID_SPEEDS_LIMITS) {
    if (!limitsGood(b) || (speeds.haveLimits && memcmp(speeds.limits, b, LIMITS_COUNT) == 0)) return;
    memcpy(speeds.limits, b, LIMITS_COUNT);
    speeds.haveLimits = 1;
    speedsSave();
    Serial.printf("Speeds: limits from the EFIS saved: Vso %u Vs1 %u Vfe %u Vno %u Vne %u\n", b[0], b[1], b[2], b[3], b[4]);
  } else if (id == ID_SPEEDS_VSPEEDS) {
    if (!vspeedsGood(b) || (speeds.haveVSpeeds && memcmp(speeds.vspeeds, b, VSPEEDS_COUNT) == 0)) return;
    memcpy(speeds.vspeeds, b, VSPEEDS_COUNT);
    speeds.haveVSpeeds = 1;
    speedsSave();
    Serial.printf("Speeds: V-speeds from the EFIS saved: Vr %u Vx %u Vy %u Vg %u\n", b[0], b[1], b[2], b[3]);
  } else if (id == ID_SPEEDS_REQUEST) {
    const uint8_t held = (speeds.haveLimits ? SPEEDS_WANT_LIMITS : 0) | (speeds.haveVSpeeds ? SPEEDS_WANT_VSPEEDS : 0);
    const uint8_t wanted = b[0] & held;
    if (wanted != 0 && speedsWanted == 0) speedsAnswerAt = now + random(SPEEDS_ANSWER_JITTER_MS + 1);
    speedsWanted |= wanted;
  }
}

// Call every pass of loop() on core 0: send the answers that are due
void speedsService(uint32_t now) {
  if (speedsWanted == 0 || (int32_t)(now - speedsAnswerAt) < 0) return;
  if (canUp) {
    if (speedsWanted & SPEEDS_WANT_LIMITS) {
      uint8_t frame[8] = {};
      memcpy(frame, speeds.limits, LIMITS_COUNT);
      can.beginPacket(ID_SPEEDS_LIMITS_ANSWER);
      can.write(frame, 8);
      can.endPacket();
    }
    if (speedsWanted & SPEEDS_WANT_VSPEEDS) {
      uint8_t frame[8] = {};
      memcpy(frame, speeds.vspeeds, VSPEEDS_COUNT);
      can.beginPacket(ID_SPEEDS_VSPEEDS_ANSWER);
      can.write(frame, 8);
      can.endPacket();
    }
  }
  speedsWanted = 0;
}

// --- The engine settings of the other displays, owned by core 0 ---------------------------------------------------------
// Kept in the flash after the speeds: a mark, the groups (SettingsFollow::pack) and a checksum
const int ENGINE_RECORD_AT = 64;
const uint16_t ENGINE_RECORD_MARK = 0x4531;          // "1E"
const uint8_t ENGINE_RECORD_MOST = 160;
const uint32_t ENGINE_SAVE_DELAY_MS = 2000;          // after the last new group: they come together, and are one write
auto_init_mutex(engineSettingsMutex);
EngineSettings engineSettingsNew;                    // from core 0 to core 1, with the mutex
bool engineSettingsWaiting = false;

void settingsSend(uint16_t id, const uint8_t *b) {
  if (!canUp) return;
  can.beginPacket(id);
  can.write(b, 8);
  can.endPacket();
}
SettingsFollow follow(settingsSend);

// Hand the settings to core 1
void engineSettingsUse() {
  const EngineSettings s = engineSettingsFrom(follow);
  mutex_enter_blocking(&engineSettingsMutex);
  engineSettingsNew = s;
  engineSettingsWaiting = true;
  mutex_exit(&engineSettingsMutex);
}

// Core 1, at the start of a pass
void engineSettingsTake() {
  mutex_enter_blocking(&engineSettingsMutex);
  if (engineSettingsWaiting) engineSet = engineSettingsNew;
  engineSettingsWaiting = false;
  mutex_exit(&engineSettingsMutex);
}

void engineSettingsPrint() {
  Serial.print("Engine settings:");
  for (int i = 0; i < follow.count; i++) {
    if (follow.groups[i].has) Serial.printf(" group %u version %u", follow.groups[i].number, follow.groups[i].version);
    else Serial.printf(" group %u built in", follow.groups[i].number);
  }
  Serial.println();
}

// At start up, after speedsLoad() has opened the flash
void engineSettingsLoad() {
  addEngineGroups(follow);
  uint8_t b[ENGINE_RECORD_MOST];
  const int length = 2 + follow.packedLength();
  for (int i = 0; i < length + 2; i++) b[i] = EEPROM.read(ENGINE_RECORD_AT + i);
  if (uint16At(b, 0) == ENGINE_RECORD_MARK && uint16At(b, length) == settingsChecksum(b, length)) follow.unpack(b + 2);
  engineSettingsUse();
  engineSettingsPrint();
}

// Call every pass of loop() on core 0
void engineSettingsService(uint32_t now) {
  static bool unsaved = false;
  static uint32_t changedAt = 0;
  follow.service(now);
  if (follow.changed) {
    follow.changed = false;
    engineSettingsUse();
    unsaved = true;
    changedAt = now;
  }
  if (!unsaved || follow.asking() || now - changedAt < ENGINE_SAVE_DELAY_MS) return;
  unsaved = false;
  uint8_t b[ENGINE_RECORD_MOST];
  const int length = 2 + follow.packedLength();
  b[0] = ENGINE_RECORD_MARK & 0xFF;
  b[1] = ENGINE_RECORD_MARK >> 8;
  follow.pack(b + 2);
  const uint16_t checksum = settingsChecksum(b, length);
  b[length] = checksum & 0xFF;
  b[length + 1] = checksum >> 8;
  for (int i = 0; i < length + 2; i++) EEPROM.write(ENGINE_RECORD_AT + i, b[i]);
  EEPROM.commit();                                   // (a flash sector: core 1 pauses for a moment)
  Serial.print("Saved. ");
  engineSettingsPrint();
}

// The time shown, UTC or local, kept in the flash after the engine settings: 'L' is local, anything else UTC
const int TIME_CHOICE_AT = 224;
const uint32_t TIME_SAVE_DELAY_MS = 2000;            // after the last change

void timeChoiceLoad() { timeIsLocal = EEPROM.read(TIME_CHOICE_AT) == 'L'; }

// Call every pass of loop() on core 0
void timeChoiceService(uint32_t now) {
  static uint32_t sameSince = 0;
  const bool local = timeIsLocal;
  if (local == (EEPROM.read(TIME_CHOICE_AT) == 'L')) { sameSince = now; return; }
  if (now - sameSince < TIME_SAVE_DELAY_MS) return;
  EEPROM.write(TIME_CHOICE_AT, local ? 'L' : 'Z');
  EEPROM.commit();                                   // (a flash sector: core 1 pauses for a moment)
  Serial.printf("Saved. The time shown: %s\n", local ? "local" : "UTC");
}

// --- Core 0: CAN receive ----------------------------------------------------------------------------------------------

void storeSignal(Signal &sig, int32_t value, bool valid, uint32_t now) {
  sig.value = value;
  sig.valid = valid;
  sig.time = now;
}

int16_t int16At(const uint8_t *b, int i) { return (int16_t)(b[i] | (b[i + 1] << 8)); }
uint16_t uint16At(const uint8_t *b, int i) { return (uint16_t)(b[i] | (b[i + 1] << 8)); }

void canHandleFrame(uint16_t id, const uint8_t *b, uint32_t now) {
  if (id == ID_AIR_DATA) {
    const int16_t airspeed = int16At(b, 0);
    const int32_t altitude = (int32_t)((uint32_t)b[2] | ((uint32_t)b[3] << 8) | ((uint32_t)b[4] << 16) | ((uint32_t)b[5] << 24));
    const int16_t verticalSpeed = int16At(b, 6);
    storeSignal(sigAirspeed, airspeed, airspeed != MARKER_INT16, now);
    storeSignal(sigAltitude, altitude, altitude != MARKER_INT32, now);
    storeSignal(sigVerticalSpeed, verticalSpeed, verticalSpeed != MARKER_INT16, now);
  } else if (id == ID_OAT) {
    const int16_t oat = int16At(b, 0);
    storeSignal(sigOat, oat, oat != MARKER_INT16, now);
  } else if (id == ID_AHRS_ORIENT) {
    const int16_t heading = int16At(b, 0), pitch = int16At(b, 2), roll = int16At(b, 4);
    storeSignal(sigHeading, heading, heading != MARKER_INT16, now);
    storeSignal(sigPitch, pitch, pitch != MARKER_INT16, now);
    storeSignal(sigRoll, roll, roll != MARKER_INT16, now);
  } else if (id == ID_AHRS_ACCEL) {
    const int16_t accelY = int16At(b, 2), accelZ = int16At(b, 4);
    storeSignal(sigAccelY, accelY, accelY != MARKER_INT16, now);
    storeSignal(sigAccelZ, accelZ, accelZ != MARKER_INT16, now);
  } else if (id == ID_GPS_POSITION) {
    storeSignal(sigGpsLat, (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24)), true, now);
    storeSignal(sigGpsLon, (int32_t)((uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24)), true, now);
  } else if (id == ID_GPS_SPEED_TRACK) {
    storeSignal(sigGpsSpeed, int16At(b, 0), true, now);
    storeSignal(sigGpsAlt, int16At(b, 2), true, now);
    storeSignal(sigGpsTrack, int16At(b, 6), true, now);          // the magnetic track
  } else if (id == ID_GPS_STATUS) {
    storeSignal(sigGpsFixType, b[1], true, now);
    storeSignal(sigGpsSats, b[2], true, now);
    storeSignal(sigGpsHdop, int16At(b, 4), true, now);
  } else if (id == ID_TIME_SYNC) {
    // Bytes: year, month, day, hour, minute, second. The clock counts on from here (viewFromCan)
    if (b[3] < 24 && b[4] < 60) storeSignal(sigGpsTime, b[3] * 3600L + b[4] * 60 + b[5], true, now);
  } else if (id == ID_STATIC_PRESSURE) {
    qnhAirReport(b, now);
  } else if (id >= ID_QNH_FIRST && id <= ID_QNH_LAST) {
    qnhHeard(b, now);
  } else if (id >= ID_SPEEDS_LIMITS && id <= ID_SPEEDS_REQUEST) {
    speedsHeard(id, b, now);
  } else if (id >= ID_SETTINGS_FIRST && id <= ID_SETTINGS_LAST) {
    follow.heard(id, b, now);
  } else if (id >= ID_ACK && id <= ID_ACK_LAST) {
    const uint16_t channels = AlarmAck::heard(b);
    if (channels && id != alarmAck.id()) ackPass(ackHeard, channels);
  } else if (id == ID_RDAC_TC_1_4 || id == ID_RDAC_TC_5_8) {
    const int first = (id == ID_RDAC_TC_1_4) ? 0 : 4;
    for (int i = 0; i < 4; i++) storeSignal(sigTc[first + i], int16At(b, 2 * i), true, now);
  } else if (id == ID_RDAC_ANALOG) {
    storeSignal(sigRdacOilT, uint16At(b, 0), true, now);
    storeSignal(sigRdacOilP, uint16At(b, 2), true, now);
  } else if (id == ID_RDAC_SUPPLY) {
    storeSignal(sigRdacColdJunction, int16At(b, 0), true, now);
    storeSignal(sigRdacSupply, uint16At(b, 2), true, now);
  } else if (id == ID_RDAC_RPM_MAP) {
    storeSignal(sigRdacRpm2, uint16At(b, 2), true, now);
    storeSignal(sigRdacRpm, uint16At(b, 0), true, now);
    storeSignal(sigRdacCurrent, uint16At(b, 6), true, now);
  } else if (id >= ID_HEARTBEAT_FIRST && id < ID_HEARTBEAT_FIRST + 4) {
    Heartbeat &hb = heartbeats[id - ID_HEARTBEAT_FIRST];
    hb.state = b[4];
    hb.version[0] = b[1];
    hb.version[1] = b[2];
    hb.version[2] = b[3];
    hb.time = now;
  }
}

void canPoll() {
  while (can.parsePacket()) {
    uint8_t b[8] = {};
    int length = 0;
    while (length < 8 && can.available()) b[length++] = can.read();
    while (can.available()) can.read();
    // Only the bus's own frames: 11 bit IDs with all their data (Protocol/can_messages.yaml: 8 bytes, the RDAC's supply
    // frame 4). The missing bytes of a short one would count as 0, a good 0 knots or 0 feet.
    if (can.packetRtr() || can.packetExtended()) continue;
    if (length < (can.packetId() == ID_RDAC_SUPPLY ? 4 : 8)) continue;
    canHandleFrame((uint16_t)can.packetId(), b, millis());
    canFrames = canFrames + 1;
  }
}

// The heartbeat (0x704, layout of Protocol/can_messages.yaml 0x701): module 4, version, state, sensors, uptime.
// State 0 until core 1 is up, then 1, or 2 if the encoder was not found. Sensors: bit 0 LCD, bit 1 encoder.
void heartbeatService(uint32_t now) {
  static uint32_t lastSend = 0;
  static bool sent = false;
  if (!canUp || (sent && now - lastSend < HEARTBEAT_PERIOD_MS)) return;
  unsigned major = 0, minor = 0, patch = 0;
  sscanf(VERSION, "%u.%u.%u", &major, &minor, &patch);
  const uint32_t uptime = min(now / 1000, (uint32_t)65535);
  const uint8_t state = !core1Ready ? 0 : (encoderFound ? 1 : 2);
  const uint8_t sensors = core1Ready ? (1 | (encoderFound ? 2 : 0)) : 0;
  const uint8_t frame[8] = { 4, (uint8_t)major, (uint8_t)minor, (uint8_t)patch, state, sensors,
                             (uint8_t)(uptime & 0xFF), (uint8_t)(uptime >> 8) };
  can.beginPacket(ID_HEARTBEAT_BACKUP);
  can.write(frame, 8);
  can.endPacket();
  lastSend = now;
  sent = true;
}

void setup() {
  Serial.begin(115200);
  unsigned long t0 = millis();
  while (!Serial && millis() - t0 < 3000) {}   // wait briefly for USB serial
  Serial.print("Backup_Display ");
  Serial.println(VERSION);
  if (rp2040.getResetReason() == RP2040::WDT_RESET) Serial.println("Restarted by the watchdog");

  speedsLoad();
  engineSettingsLoad();
  timeChoiceLoad();
  canUp = can.begin(CAN_BAUDRATE);
  Serial.println(canUp ? "CAN bus OK" : "CAN bus (MCP2515) NOT FOUND: no data, NO CAN on the display (M 1 for simulated data)");
  canTried = true;
}

void loop() {
  static bool watching = false;
  const uint32_t now = millis();
  if (!watching) {                             // start once both cores are running, so setup1 is not timed
    core1Beat = now;
    rp2040.wdt_begin(WATCHDOG_MS);
    watching = true;
  }
  if (canUp) canPoll();
  qnhService(now);
  speedsService(now);
  engineSettingsService(now);
  timeChoiceService(now);
  ackService(now);
  heartbeatService(now);
  if (now - core1Beat < WATCHDOG_MS / 2) rp2040.wdt_reset();   // not fed when core 1 has stopped
}

// --- Core 1: LCD, encoder, serial commands ----------------------------------------------------------------------------

// The four status letters, one for each module, in the order I A G E
const char STATUS_LETTERS[4] = { 'I', 'A', 'G', 'E' };
const uint8_t STATUS_NODE[4] = { 1, 2, 3, 0 };
const uint8_t STATUS_COL = 6;

// Build the four status characters. A failed module alternates its letter and a dash, quickly at first.
void statusText(char *out, uint32_t now) {
  static bool wasFailed[4] = { false, false, false, false };
  static uint32_t failedSince[4] = { 0, 0, 0, 0 };
  for (uint8_t i = 0; i < 4; i++) {
    const Heartbeat &hb = heartbeats[STATUS_NODE[i]];
    const bool failed = !ageWithin(hb.time, MAX_AGE_HEARTBEAT_MS, now) || hb.state == 3;
    if (failed && !wasFailed[i]) failedSince[i] = now;
    wasFailed[i] = failed;
    if (simulate) {
      out[i] = STATUS_LETTERS[i];
    } else if (failed) {
      const uint32_t half = (now - failedSince[i] < STATUS_WARNING_MS) ? STATUS_WARNING_FLASH_MS : STATUS_FLASH_MS;
      out[i] = ((now / half) % 2 == 0) ? tolower(STATUS_LETTERS[i]) : '-';
    } else {
      out[i] = (hb.state == 1) ? STATUS_LETTERS[i] : tolower(STATUS_LETTERS[i]);
    }
  }
  out[4] = 0;
}

void setup1() {
  Wire.begin();
  Wire.setTimeout(I2C_TIMEOUT_MS, true);
  if (!lcd.begin(LCD_COLS, LCD_ROWS)) {
    Serial.println("LCD backpack not found - check wiring/address");
    while (1) delay(100);
  }
  Wire.setClock(I2C_CLOCK_HZ);
  lcd.setBacklight(HIGH);
  lcd.clear();
  slotsInit();
  markerCreate();
  encoderFound = encoderBegin();
  core1Ready = true;
}

// The marker for a field: blank when it is not selected, the arrow when adjusting, flashing between the arrow and a
// blank when selecting
char markerChar(Field f, uint32_t now) {
  if (f != selectedField) return ' ';
  if (adjusting) return MARKER_CHAR;
  return ((now / MARKER_FLASH_MS) % 2 == 0) ? MARKER_CHAR : ' ';
}

void putMarker(char *buf, Field f, uint32_t now) { buf[MARKER_POS[f].col] = markerChar(f, now); }

volatile uint32_t canRate = 0;                       // CAN frames in the last second, for the System page

void drawFlightText(const View &v, uint32_t now) {
  char buf[LCD_COLS + 1], a[8], b[8];
  // Rows 0 and 1 leave columns 8 to 10 for the horizon and row 2 leaves them for the slip ball
  if (v.hasAirspeed) snprintf(a, sizeof(a), "%3d", v.airspeed); else snprintf(a, sizeof(a), "---");
  if (v.hasAltitude) snprintf(b, sizeof(b), "%5d", v.altitude); else snprintf(b, sizeof(b), "-----");
  snprintf(buf, sizeof(buf), "IAS %-3s%c", a, (char)BAR_LEFT_SLOT);
  printAt(0, 0, buf, 8);
  snprintf(buf, sizeof(buf), "%cALT%s", (char)BAR_RIGHT_SLOT, b);
  printAt(11, 0, buf, 9);

  if (v.hasVerticalSpeed) snprintf(a, sizeof(a), "%+5d", v.verticalSpeed); else snprintf(a, sizeof(a), "-----");
  if (v.hasHeading) snprintf(b, sizeof(b), "%03d", northIs360(v.heading)); else snprintf(b, sizeof(b), "---");
  snprintf(buf, sizeof(buf), "VS%s%c", a, (char)BAR_LEFT_SLOT);
  printAt(0, 1, buf, 8);
  snprintf(buf, sizeof(buf), "%cHDG  %s", (char)BAR_RIGHT_SLOT, b);
  printAt(11, 1, buf, 9);

  if (v.hasOat) snprintf(a, sizeof(a), "%3d", v.oat); else snprintf(a, sizeof(a), " --");   // (OAT-10C: no space)
  if (v.hasG) snprintf(b, sizeof(b), "%4.1f", v.g); else snprintf(b, sizeof(b), " ---");
  snprintf(buf, sizeof(buf), "OAT%sC%c", a, (char)BAR_LEFT_SLOT);
  printAt(0, 2, buf, 8);
  snprintf(buf, sizeof(buf), "%c   G%s", (char)BAR_RIGHT_SLOT, b);
  printAt(11, 2, buf, 9);

  // Slip ball
  if (v.hasSlip) {
    slipDraw(constrain(SLIP_POSITIONS / 2 + lroundf(constrain(SLIP_SIGN * v.slip / SLIP_DEGREES_PER_STEP, -6, 6)), 0, SLIP_POSITIONS - 1));
  } else {
    printAt(SLIP_COL, SLIP_ROW, "---", 3);
    slipForget();                              // draw the ball again when the data returns
  }

  // Row 3: PG, the module status letters and the QNH (no label). The marker column is just before each value.
  char status[5];
  statusText(status, now);
  const int qnhNow = qnhValue;
  const char qnhFlag = !qnhIsSet ? '?' : (qnhMismatch ? '!' : ' ');
  if (noCan()) {
    snprintf(buf, sizeof(buf), "PG %d  NO CAN  %d.%02d%c", page, qnhNow / 100, qnhNow % 100, qnhFlag);
  } else {
    snprintf(buf, sizeof(buf), "PG %d   %c%c%c%c   %d.%02d%c", page, status[0], status[1], status[2], status[3], qnhNow / 100,
             qnhNow % 100, qnhFlag);
  }
  putMarker(buf, FIELD_PAGE, now);
  putMarker(buf, FIELD_QNH, now);
  printAt(0, 3, buf, 20);
}

// A GPS satellite icon in columns 7 to 9 of rows 0 and 1, five custom characters, with the P and S after the G in TM:
//   row 0: TL TM(G) P S     row 1: BL BM BR   (P and S are custom characters the same height as the G)
void drawGpsIcon() {
  static const uint8_t glyph[5][8] = {
    { 0x18, 0x1C, 0x0E, 0x07, 0x03, 0x00, 0x00, 0x00 },   // TL
    { 0x0E, 0x10, 0x13, 0x11, 0x0E, 0x00, 0x14, 0x0E },   // TM: a G in the top five rows above the satellite body
    { 0x00, 0x0A, 0x0A, 0x09, 0x04, 0x02, 0x01, 0x00 },   // BL
    { 0x0E, 0x15, 0x10, 0x00, 0x10, 0x00, 0x10, 0x00 },   // BM
    { 0x00, 0x00, 0x00, 0x18, 0x1C, 0x0E, 0x07, 0x03 },   // BR
  };
  int code[5];
  for (int i = 0; i < 5; i++) {
    const int slot = slotAcquire(OWNER_GPS_ICON + i);
    if (slot >= 0) slotWrite(slot, glyph[i]);
    code[i] = slot >= 0 ? slot : ' ';                     // blank if no slot is free
  }
  // The P and S take the two edge line slots, which the Flight page needs but this page does not (markerCreate puts the lines back)
  static const uint8_t letterP[8] = { 0x1E, 0x11, 0x1E, 0x10, 0x10, 0x00, 0x00, 0x00 };
  static const uint8_t letterS[8] = { 0x0F, 0x10, 0x0E, 0x01, 0x1E, 0x00, 0x00, 0x00 };
  slotWrite(BAR_LEFT_SLOT, letterP);
  slotWrite(BAR_RIGHT_SLOT, letterS);
  lcd.setCursor(7, 0);
  lcd.write((uint8_t)code[0]);
  lcd.write((uint8_t)code[1]);
  lcd.write((uint8_t)BAR_LEFT_SLOT);
  lcd.write((uint8_t)BAR_RIGHT_SLOT);
  lcd.setCursor(7, 1);
  lcd.write((uint8_t)code[2]);
  lcd.write((uint8_t)code[3]);
  lcd.write((uint8_t)code[4]);
}

void drawGpsText(const View &v, uint32_t now) {
  char buf[LCD_COLS + 1], a[12], b[12], c[12];
  // Same grid as the Flight page: GPS takes the place of the horizon in columns 8 to 11
  if (v.hasGpsSpeed) snprintf(a, sizeof(a), "%3d", v.gpsSpeed); else snprintf(a, sizeof(a), "---");
  if (v.hasGpsAlt) snprintf(b, sizeof(b), "%5d", v.gpsAlt); else snprintf(b, sizeof(b), "-----");
  snprintf(buf, sizeof(buf), "GS %3s", a);
  printAt(0, 0, buf, 7);
  snprintf(buf, sizeof(buf), " ALT%s", b);
  printAt(11, 0, buf, 9);

  const char zone = timeIsLocal ? 'L' : 'Z';
  const int minutes = (v.hour * 60 + v.minute + (timeIsLocal ? engineSet.localOffset : 0) + 1440) % 1440;
  if (v.hasTime) snprintf(a, sizeof(a), "%02d:%02d%c", minutes / 60, minutes % 60, zone); else snprintf(a, sizeof(a), "--:--%c", zone);
  if (v.hasGpsTrack) snprintf(b, sizeof(b), "%03d", northIs360(v.gpsTrack)); else snprintf(b, sizeof(b), "---");
  snprintf(buf, sizeof(buf), " %-6s", a);
  putMarker(buf, FIELD_TIME, now);
  printAt(0, 1, buf, 7);
  drawGpsIcon();
  snprintf(buf, sizeof(buf), "  TRK  %s", b);
  printAt(10, 1, buf, 10);

  if (v.hasPosition) {
    snprintf(a, sizeof(a), "%c%07.4f", v.lat >= 0 ? 'N' : 'S', fabs(v.lat));
    snprintf(b, sizeof(b), "%c%08.4f", v.lon >= 0 ? 'E' : 'W', fabs(v.lon));
  } else {
    snprintf(a, sizeof(a), "--.----");
    snprintf(b, sizeof(b), "---.----");
  }
  snprintf(buf, sizeof(buf), "%-8s   %9s", a, b);
  printAt(0, 2, buf, 20);

  if (noCan()) {
    snprintf(buf, sizeof(buf), "PG %d  NO CAN", page);
  } else if (!v.hasFixStatus) {
    snprintf(buf, sizeof(buf), "PG %d  NOFIX", page);
  } else if (v.fixType < 2) {
    snprintf(buf, sizeof(buf), "PG %d  NOFIX %dsat", page, v.sats);
  } else if (v.hdop100 >= 1000) {                                  // no decimal, or the row is too long
    snprintf(buf, sizeof(buf), "PG %d  %dD %dsat HD%d", page, v.fixType, v.sats, v.hdop100 / 100);
  } else {
    snprintf(buf, sizeof(buf), "PG %d  %dD %dsat HD%d.%d", page, v.fixType, v.sats, v.hdop100 / 100, (v.hdop100 % 100) / 10);
  }
  putMarker(buf, FIELD_PAGE, now);
  printAt(0, 3, buf, 20);
}

// A number in a field of the given width, or dashes when it is missing
void numberOrDashes(char *out, size_t size, bool has, const char *format, float value, uint8_t width) {
  char num[12];
  if (has) snprintf(num, sizeof(num), format, value);
  else memset(num, '-', width), num[width] = 0;
  snprintf(out, size, "%*s", width, num);
}

// Highest of the four values that are present: its cylinder number (1 to 4) or 0 when none is
int highestOf(const bool has[4], const float value[4]) {
  int best = 0;
  for (int i = 0; i < 4; i++) if (has[i] && (best == 0 || value[i] > value[best - 1])) best = i + 1;
  return best;
}

// The engine values are in bar and degrees C; the pages show the units chosen on the other displays
float pressureShown(float bar) { return engineSet.bar ? bar : bar * 14.5038f; }
float tempShown(float c) { return engineSet.fahrenheit ? c * 1.8f + 32.0f : c; }

// The alarms (EngineData.h). A push on the Engine page acknowledges those that are flashing: they stay on, steady. One of these
// channels is in alarm, not acknowledged, and blanked now
bool channelsFlashing(int first, int count, uint32_t now) {
  return (now / ALARM_FLASH_MS) % 2 == 1 && alarms.unacknowledged(first, count);
}

// On USB serial when one changes: each channel's level (AlarmChannel's order), f while it is flashing
void alarmsPrint() {
  static char printed[2 * ALARM_CHANNELS + 1] = "";
  char text[sizeof(printed)];
  int n = 0;
  for (int i = 0; i < ALARM_CHANNELS; i++) {
    text[n++] = '0' + alarms.level[i];
    if (alarms.unacknowledged(i, 1)) text[n++] = 'f';
  }
  text[n] = 0;
  if (strcmp(text, printed) == 0) return;
  strcpy(printed, text);
  Serial.print("Alarms: RPM oilP oilT volts amps EGT1-4 CHT1-4 ");
  Serial.println(text);
}

// The mark that goes after a label: ! for a caution or an alarm
char alarmMark(int level) { return level > 0 ? '!' : ' '; }

// An alarm that has not been acknowledged blanks its value half of the time (a group: when any of its channels is flashing)
void flashIfAlarm(char *value, int first, int count, uint32_t now) {
  if (channelsFlashing(first, count, now)) memset(value, ' ', strlen(value));
}

// A sender past the end of its range: LO or HI in place of the number
void offScaleText(char *value, bool has, int offScale) {
  if (has && offScale != 0) strcpy(value, offScale < 0 ? " LO" : " HI");
}

void drawEngineText(const View &v, uint32_t now) {
  char buf[LCD_COLS + 1], rpm[8], oilP[8], oilT[8], egt[8], cht[8], volts[8], amps[8];
  const int e = highestOf(v.hasEgt, v.egt);
  const int c = highestOf(v.hasCht, v.cht);
  const char chtName = c == 0 ? '-' : engineSet.heads ? (c == 1 ? 'L' : 'R') : '0' + c;      // one probe on each head: left, right

  numberOrDashes(rpm, sizeof(rpm), v.hasRpm, "%.0f", v.rpm, 4);
  numberOrDashes(oilP, sizeof(oilP), v.hasOilP, engineSet.bar && v.oilP < 9.95f ? "%.1f" : "%.0f", pressureShown(v.oilP), 3);
  numberOrDashes(oilT, sizeof(oilT), v.hasOilT, "%.0f", tempShown(v.oilT), 3);
  offScaleText(oilP, v.hasOilP, v.oilPOffScale);
  offScaleText(oilT, v.hasOilT, v.oilTOffScale);
  numberOrDashes(egt, sizeof(egt), e > 0, "%.0f", e > 0 ? tempShown(v.egt[e - 1]) : 0, 4);
  numberOrDashes(cht, sizeof(cht), c > 0, "%.0f", c > 0 ? tempShown(v.cht[c - 1]) : 0, 4);
  flashIfAlarm(rpm, ALARM_RPM, 1, now);
  flashIfAlarm(oilP, ALARM_OILP, 1, now);
  flashIfAlarm(oilT, ALARM_OILT, 1, now);
  flashIfAlarm(egt, ALARM_EGT, 4, now);
  flashIfAlarm(cht, ALARM_CHT, 4, now);

  snprintf(buf, sizeof(buf), "OilP%c%s %s%8s", alarmMark(alarms.level[ALARM_OILP]), oilP, engineSet.bar ? "bar" : "psi", "EMS");
  printAt(0, 0, buf, 20);

  snprintf(buf, sizeof(buf), "OilT%c%s %c EGT%c%c%s", alarmMark(alarms.level[ALARM_OILT]), oilT, engineSet.fahrenheit ? 'F' : 'C',
           e > 0 ? '0' + e : '-', alarmMark(alarms.worst(ALARM_EGT, 4)), egt);
  printAt(0, 1, buf, 20);

  snprintf(buf, sizeof(buf), "RPM%c%s   CHT%c%c%s", alarmMark(alarms.level[ALARM_RPM]), rpm, chtName, alarmMark(alarms.worst(ALARM_CHT, 4)), cht);
  printAt(0, 2, buf, 20);

  numberOrDashes(volts, sizeof(volts), v.hasVolts, "%.1f", v.volts, 4);
  flashIfAlarm(volts, ALARM_VOLTS, 1, now);
  numberOrDashes(amps, sizeof(amps), v.hasAmps, "%+.1f", v.amps, 5);
  flashIfAlarm(amps, ALARM_AMPS, 1, now);
  snprintf(buf, sizeof(buf), "PG %d  %c%sV %c%sA", page, alarmMark(alarms.level[ALARM_VOLTS]), volts, alarmMark(alarms.level[ALARM_AMPS]), amps);
  putMarker(buf, FIELD_PAGE, now);
  printAt(0, 3, buf, 20);
}

// Four values in columns, right justified in 4 characters, or dashes for a missing one
void cylinderRow(char *buf, size_t size, char label, const bool has[4], const float value[4], int firstChannel, uint32_t now) {
  char col[4][8];
  for (int i = 0; i < 4; i++) {
    numberOrDashes(col[i], sizeof(col[i]), has[i], "%.0f", tempShown(value[i]), 4);
    if (alarms.level[firstChannel + i] > 0 && col[i][0] == ' ') col[i][0] = '!';        // a 3 digit value has a blank to hold the mark
    if (channelsFlashing(firstChannel + i, 1, now)) memset(col[i] + (col[i][0] == '!' ? 1 : 0), ' ', strlen(col[i]) - (col[i][0] == '!' ? 1 : 0));
  }
  if (firstChannel == ALARM_CHT && engineSet.heads) snprintf(buf, size, "%c L%s     R%s", label, col[0], col[1]);     // one on each head
  else snprintf(buf, size, "%c%s %s %s %s", label, col[0], col[1], col[2], col[3]);
}

void drawCylindersText(const View &v, uint32_t now) {
  char buf[LCD_COLS + 1];
  printAt(0, 0, "CYL 1    2    3    4", 20);
  cylinderRow(buf, sizeof(buf), 'E', v.hasEgt, v.egt, ALARM_EGT, now);
  printAt(0, 1, buf, 20);
  cylinderRow(buf, sizeof(buf), 'C', v.hasCht, v.cht, ALARM_CHT, now);
  printAt(0, 2, buf, 20);
  snprintf(buf, sizeof(buf), "PG %d%s", page, noCan() ? "  NO CAN" : "");
  putMarker(buf, FIELD_PAGE, now);
  printAt(0, 3, buf, 20);
}

// "OK", "DG" degraded, "ST" starting, "FL" failed, "--" no heartbeat for 3 s
const char *moduleStateText(uint8_t node, uint32_t now) {
  const Heartbeat &hb = heartbeats[node];
  if (!ageWithin(hb.time, MAX_AGE_HEARTBEAT_MS, now)) return "--";
  switch (hb.state) {
    case 0: return "ST";
    case 1: return "OK";
    case 2: return "DG";
    default: return "FL";
  }
}

void drawSystemText(uint32_t now) {
  char buf[LCD_COLS + 1];
  snprintf(buf, sizeof(buf), "BL %-3s%14s", backlightOn ? "ON" : "OFF", "v" VERSION);
  putMarker(buf, FIELD_BACKLIGHT, now);
  printAt(0, 0, buf, 20);

  snprintf(buf, sizeof(buf), "I:%s A:%s G:%s E:%s", moduleStateText(1, now), moduleStateText(2, now), moduleStateText(3, now),
           moduleStateText(0, now));
  printAt(0, 1, buf, 20);

  const unsigned long s = now / 1000;
  snprintf(buf, sizeof(buf), "CAN%3lu/s UP %lu:%02lu:%02lu", (unsigned long)canRate, s / 3600, (s / 60) % 60, s % 60);
  printAt(0, 2, buf, 20);

  snprintf(buf, sizeof(buf), "PG %d%s", page, noCan() ? "  NO CAN" : "");
  putMarker(buf, FIELD_PAGE, now);
  printAt(0, 3, buf, 20);
}

// "1.0.18", or "--" when the module has sent no heartbeat for 3 s
void moduleVersionText(char *out, size_t size, uint8_t node, uint32_t now) {
  const Heartbeat &hb = heartbeats[node];
  if (!ageWithin(hb.time, MAX_AGE_HEARTBEAT_MS, now)) snprintf(out, size, "--");
  else snprintf(out, size, "%u.%u.%u", hb.version[0], hb.version[1], hb.version[2]);
}

void drawVersionsText(uint32_t now) {
  char buf[LCD_COLS + 1];
  char imu[12], air[12], gps[12], efis[12];
  moduleVersionText(imu, sizeof(imu), 1, now);
  moduleVersionText(air, sizeof(air), 2, now);
  moduleVersionText(gps, sizeof(gps), 3, now);
  moduleVersionText(efis, sizeof(efis), 0, now);
  snprintf(buf, sizeof(buf), "I %-8sA %s", imu, air);
  printAt(0, 0, buf, 20);
  snprintf(buf, sizeof(buf), "G %-8sE %s", gps, efis);
  printAt(0, 1, buf, 20);
  printAt(0, 2, "D " VERSION, 20);
  snprintf(buf, sizeof(buf), "PG %d%s", page, noCan() ? "  NO CAN" : "");
  putMarker(buf, FIELD_PAGE, now);
  printAt(0, 3, buf, 20);
}

void loop1() {
  enum HorizonState : uint8_t { HZ_UNKNOWN, HZ_SHOWN, HZ_NO_DATA };
  static unsigned long lastText = 0, lastHorizon = 0, lastReport = 0;
  static unsigned long updates = 0, updateMicros = 0, lastFrames = 0;
  static HorizonState horizonState = HZ_UNKNOWN;
  static int drawnPage = 0;
  const unsigned long now = millis();
  core1Beat = now;
  serialCommands();
  encoderPoll();

  engineSettingsTake();
  View v;
  if (simulate) viewFromSimulation(v, now);
  else viewFromCan(v, now);
  alarms.update(v, engineSet, now);
  alarms.acknowledge(ackPass(ackHeard, 0));    // (on another display)

  alarmsPrint();

  if (page != drawnPage) {                     // a new page: start from a clean screen
    lcd.clear();
    drawnPage = page;
    horizonState = HZ_UNKNOWN;
    slipForget();
    // free every slot that was handed out (horizon, slip ball, GPS icon): the GPS icon needs five of the six, and the
    // horizon and ball kept theirs when leaving the Flight page, so the icon came out with blank cells (1.7.43)
    for (int slot = 0; slot < 8; slot++) if (slotOwner[slot] != RESERVED) slotOwner[slot] = NO_OWNER;
    markerCreate();                            // the GPS page borrows the two edge line slots; put the lines back and forget what was there
    memset(slotData[BAR_LEFT_SLOT], 0xFF, 8);
    memset(slotData[BAR_RIGHT_SLOT], 0xFF, 8);
  }

  if (page == PAGE_FLIGHT && now - lastHorizon >= horizonPeriodMs) {
    lastHorizon = now;
    if (v.hasAttitude) {
      if (horizonState != HZ_SHOWN) { horizonDraw(); horizonState = HZ_SHOWN; }
      const unsigned long start = micros();
      horizonUpdate(v.pitch, v.roll);
      updateMicros += micros() - start;
      updates++;
    } else if (horizonState != HZ_NO_DATA) {
      printAt(HZ_COL, HZ_ROW, "ATT", HZ_CELLS_WIDE);
      printAt(HZ_COL, HZ_ROW + 1, "---", HZ_CELLS_WIDE);
      horizonState = HZ_NO_DATA;
    }
  }

  if (now - lastReport >= 1000) {
    const uint32_t frames = canFrames;
    canRate = frames - lastFrames;
    Serial.printf("%lu horizon updates/s, %lu us each, CAN %lu frames/s, QNH %d set=%d mismatch=%d, %lu bad encoder reads\n", updates,
                  updates ? updateMicros / updates : 0, (unsigned long)canRate, (int)qnhValue, (int)qnhIsSet, (int)qnhMismatch,
                  (unsigned long)encoderBadReads);
    lastFrames = frames;
    updates = updateMicros = 0;
    lastReport = now;
  }

  if (now - lastText < 100) return;            // the text rows refresh at 10 Hz
  lastText = now;
  if (page == PAGE_VERSIONS) drawVersionsText(now);
  else if (page == PAGE_CYLINDERS) drawCylindersText(v, now);
  else if (page == PAGE_ENGINE) drawEngineText(v, now);
  else if (page == PAGE_SYSTEM) drawSystemText(now);
  else if (page == PAGE_GPS) drawGpsText(v, now);
  else drawFlightText(v, now);
}
