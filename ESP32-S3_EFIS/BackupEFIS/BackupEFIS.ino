/*****************************************************************************
 * BackupEFIS - Round backup EFIS on a 2.1" 480 x 480 display
 *
 * The layout follows the round 3 1/8" style of instrument (attitude in the
 * middle, airspeed tape on the left, altitude tape on the right, heading along
 * the bottom). The data comes from the CAN bus (CanInput.ino: the ESP32's own
 * CAN controller and an Adafruit CAN Pal), the same messages the Pi EFIS uses
 * (see CAN Reference/Can Docs.md), or is simulated (SIMULATE).
 *
 * Step 4 (this version): the heading tape along the bottom with the heading
 * box (drawHeadingTape()) and the slip ball below it (drawSlipBall())
 *
 * Step 3: the altitude tape on the right (drawAltitudeTape()),
 * its pointer box with rolling digits (drawAltitudePointerBox()), the
 * vertical speed box under it (drawVerticalSpeedBox()) and the QNH box
 * (drawQnhBox())
 *
 * Step 2: the airspeed tape (see drawAirspeedTape()), with rolling digits in
 * the pointer box (see drawSpeedPointerBox())
 *
 * Step 1: the attitude indicator
 *    - sky and ground, graded as on the Pi EFIS (lighter at the horizon)
 *    - white horizon line and pitch ladder with labels
 *    - bank arc that turns with the horizon, fixed yellow roll pointer
 *    - slip/skid trapezoid under the roll pointer
 *    - yellow aircraft symbol (two L shaped wings and a dot, as the Pi EFIS)
 *
 * Engine pages (1.0.90): a hold of the knob (4 s) switches between the EFIS
 * and a backup for the Blaze EMS-2 engine monitor, from the RDAC frames on
 * the same CAN bus (EngineData.ino, EngineDisplay.ino; the design is in
 * ESP32-S3_EFIS/EngineDisplayProposal). The EFIS alone is kept at the git tag
 * backupefis-efis-only.
 *
 * HSI (1.0.161): the compass, the heading bug, the GPS track and the wind
 * (HsiPage.ino), the screen after the EFIS.
 *
 * Compass calibration page (1.0.127): a ball that fills in as the IMU is
 * turned every way (CompassCal.ino, MagBall.h).
 *
 * Settings screen (1.0.133), on the ground only: the compass calibration, raw
 * data recording and an information page (Settings.ino). The choices behind
 * the screens and the knob are in ESP32-S3_EFIS/ROUND_DISPLAY_SELECTIONS.md.
 *
 * How it draws (triple buffering, 1.0.122): there are three picture buffers
 * in PSRAM, used in turn. The display shows one; a finished frame can wait in
 * the second for the display's next refresh while the next frame is already
 * being drawn into the third. The display never shows a half drawn frame and
 * nothing has to be copied. (With two buffers the drawing had to wait for the
 * display to switch, so a frame took a whole number of refreshes: a frame
 * just over two refreshes took three, and 20 frames a second fell to 14.)
 *****************************************************************************/

/*****************************************************************************
 * Boards used
 * Adafruit Qualia ESP32-S3 for TTL RGB-666 Displays
 * 2.1" 480 x 480 round TTL TFT display (TL021WVC02), or the 2.8" one
 *   (TL028WVC01, PANEL_2_8_INCH below): the same pixels, only bigger
 *
 * or (BOARD_WAVESHARE_2_8C below) the Waveshare ESP32-S3-LCD-2.8C, a 2.8"
 *   480 x 480 round display with the ESP32-S3 on its back (WaveshareBoard.ino)
 *
 * Arduino core: esp32:esp32 3.3.x (board: Adafruit Qualia ESP32-S3 RGB666)
 * Build with Tools > USB Mode: "Hardware CDC and JTAG" (and USB CDC On Boot:
 * Enabled). With the default TinyUSB mode the uploads often got stuck in the
 * bootloader and needed the BOOT and RESET buttons. With arduino-cli:
 *    --fqbn esp32:esp32:adafruit_qualia_s3_rgb666:USBMode=hwcdc,CDCOnBoot=cdc
 * The Waveshare board: the plain ESP32-S3 board with its 16 MB flash and
 * octal PSRAM, through its native USB-C port:
 *    --fqbn esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,USBMode=hwcdc,CDCOnBoot=cdc
 * The 4.0 alpha core does not work with the GFX library.
 *****************************************************************************/

#include <Arduino_GFX_Library.h>	// "GFX Library for Arduino" by moononournation
#include <esp_lcd_panel_rgb.h>		// Espressif RGB display driver (part of the ESP32 core)
#include <esp_lcd_panel_ops.h>
#include <esp_cache.h>				// to write the drawing out of the CPU cache to PSRAM
#include <esp32s3/rom/cache.h>		// to read the next rows for the display into the cache early (fillBounceBuffer())
#include "FreeSansBold12pt7b.h"	// font for the pitch ladder and tape labels
#include "FreeSansBold18pt7b.h"	// font for the airspeed in the pointer box
#include "FreeSans12pt7b.h"		// regular (not bold) fonts for the tape labels
#include "FreeSans18pt7b.h"
#include "FreeSans14pt7b.h"		// heading tape labels (made for this sketch, see the file)
#include "FreeSans7pt7b.h"			// small labels in the information strip (made for this sketch, see the file)
#include <Adafruit_seesaw.h>
#include <driver/twai.h>			// the ESP32's CAN controller (CanInput.ino)
#include <Preferences.h>				// settings kept in the ESP32's flash (the pitch offset)
#include "MagBall.h"				// the sums for the compass calibration page (CompassCal.ino)
#include "TurnTest.h"				// and for its turn test
#include "CompassLink.h"			// sends the calibration to the IMU
#include "SettingsShare.h"			// keeps the aircraft settings the same on every display (Speeds.ino)
#include "EngineTimes.h"			// and the engine hours (EngineData.ino)
#include "AlarmAck.h"				// and an alarm that was acknowledged (EngineData.ino)
#include "LiveValues.h"				// and the pitch offset and the bugs (Speeds.ino)
#include "WindEstimate.h"			// the wind (HsiPage.ino)
#include "NavData.h"				// the Pi EFIS's active waypoint (HsiPage.ino)
#include "EngineTypes.h"			// types for the engine pages (EngineData.ino, EngineDisplay.ino)		// the rotary encoder (Adafruit seesaw encoder on the STEMMA QT port)

#define VERSION "1.0.180"

/*****************************************************************************
 * The board: the Waveshare ESP32-S3-LCD-2.8C with this on, the Qualia
 * without it
 *****************************************************************************/
#define BOARD_WAVESHARE_2_8C	// the Waveshare ESP32-S3-LCD-2.8C (WaveshareBoard.ino)

/*****************************************************************************
 * The Qualia's display: the 2.1" (TL021WVC02) unless this is on. Both are
 * 480 x 480 with the same timing; only their set up commands differ.
 *****************************************************************************/
#define PANEL_2_8_INCH			// the 2.8" round display (TL028WVC01)

/*****************************************************************************
 * The display turned over: the knob goes through the bezel at the lower
 * right, which puts the display's own top at the bottom. When turned over the
 * picture is turned 180 degrees with no extra work for the drawing: the
 * display itself sends the columns out right to left, and the rows go to it
 * bottom first (fillBounceBuffer()). The display's own setting for the
 * rows (MADCTL, 0x36) does nothing on these panels. The driver only lets the
 * sketch fill the bounce buffer when it has no picture buffers of its own,
 * so the sketch makes the three buffers itself. VERTICAL FLIP on the screen
 * page of the settings switches it (ScreenPage.ino, turnDisplayOver()).
 *****************************************************************************/

#ifdef BOARD_WAVESHARE_2_8C
// (its set up commands are in WaveshareBoard.ino)
#elif defined(PANEL_2_8_INCH)
#define PANEL_INIT_OPERATIONS	TL028WVC01_init_operations
#else
#define PANEL_INIT_OPERATIONS	TL021WVC02_init_operations
#endif

/*****************************************************************************
 * Defines to help with debugging
 *****************************************************************************/
#define DEBUG					// Comment out for production code
// #define SIMULATE				// Comment out when the data comes from CAN
//#define SERIAL_CAN_BRIDGE		// Instead of the CAN transceiver: the CAN frames come from the Mac over the
								// USB serial port (can_bridge.sh, without SIMULATE; see CanInput.ino)
//#define STATIC_TEST			// With SIMULATE: hold everything still at round values (to check the bugs)
//#define STRIP_WIDEST_TEST		// Show the information strip's fields at their widest (to check the spacing)
//#define MEMORY_SPEED_TEST		// One-off timing of memory writes and the sky at start up (to plan the frame rate work)
//#define SKY_CHECK_TEST		// At start up, draw the sky and ground at fixed attitudes: a checksum of each picture and the time (to check a faster drawSkyAndGround() draws the same pixels)
//#define GSL_5_DIGIT_TEST		// Hold the GPS altitude at 12500 feet (to see the GSL box with 5 digits)
//#define HSI_BLOCKS_TEST		// An amber border around what each block of values on the HSI covers (to decide where they go)

//#define CAN_LOGGER			// Record every CAN frame on the microSD card (the Waveshare board only, without SIMULATE; CanLogger.ino)

//#define AIRCRAFT_BUILD		// Uncomment for the build that goes in the aircraft (see below)

/*****************************************************************************
 * Never a simulation or a test in the aircraft (PLAN.md item 27). Any switch
 * above makes a bench build: it shows BENCH and the version at the top of
 * the screen in both modes, so it cannot be mistaken for the aircraft build.
 * With AIRCRAFT_BUILD the compile stops if any of them is on.
 *****************************************************************************/
#if defined(DEBUG) || defined(SIMULATE) || defined(SERIAL_CAN_BRIDGE) || defined(STATIC_TEST) || \
	defined(STRIP_WIDEST_TEST) || defined(MEMORY_SPEED_TEST) || defined(GSL_5_DIGIT_TEST) || defined(SKY_CHECK_TEST) || \
	defined(HSI_BLOCKS_TEST) || defined(CAN_LOGGER)
#define BENCH_BUILD
#endif
#if defined(CAN_LOGGER) && (!defined(BOARD_WAVESHARE_2_8C) || defined(SIMULATE) || defined(SERIAL_CAN_BRIDGE))
#error "CAN_LOGGER: only for the Waveshare board, without SIMULATE and SERIAL_CAN_BRIDGE"
#endif
#if defined(AIRCRAFT_BUILD) && defined(BENCH_BUILD)
#error "AIRCRAFT_BUILD: comment out DEBUG, SIMULATE, SERIAL_CAN_BRIDGE, CAN_LOGGER and every _TEST switch"
#endif
//----------------------------------------------------------------------------
// Sent by turnDisplayOver(): the columns backwards, or the usual way (SDIR,
// 0xC7, in command bank 0)
//----------------------------------------------------------------------------
static const uint8_t upside_down_operations[] = {
	BEGIN_WRITE,
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x10,	// command bank 0
	WRITE_C8_D8, 0xC7, 0x04,							// columns right to left
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x00,	// back to the normal commands
	END_WRITE,
};
static const uint8_t right_way_up_operations[] = {
	BEGIN_WRITE,
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x10,
	WRITE_C8_D8, 0xC7, 0x00,							// columns left to right
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x00,
	END_WRITE,
};

#define BENCH_MARK_TOP			6		// the BENCH box at the top of the screen
#define BENCH_MARK_HEIGHT		17
#define BENCH_MARK_TOP_HSI		110		// on the HSI: under the heading box (David)

/*****************************************************************************
 * Create the display objects
 *****************************************************************************/
//----------------------------------------------------------------------------
// The display's setup registers are written over a 3 wire SPI bus that runs
// through the I2C I/O expander on the Qualia board (address 0x3F). The
// expander also switches the backlight.
//----------------------------------------------------------------------------
#ifndef BOARD_WAVESHARE_2_8C
Arduino_XCA9554SWSPI *expander = new Arduino_XCA9554SWSPI(
	PCA_TFT_RESET, PCA_TFT_CS, PCA_TFT_SCK, PCA_TFT_MOSI, &Wire, 0x3F);
#endif

//----------------------------------------------------------------------------
// The picture goes to the display over the parallel RGB bus. The display is
// set up with Espressif's RGB driver directly (not the GFX library's panel
// class) because the library only allows one picture buffer.
//
// Timing: the values Adafruit uses for this display. With a 12 MHz pixel
// clock the display is refreshed about 40 times a second:
//    (480 + 50 + 2 + 44) x (480 + 16 + 2 + 18) = 297,216 clocks per refresh
//
// Bounce buffer: the display is fed all the time from the picture buffer in
// PSRAM. When the drawing code is also busy with PSRAM, the feed can fall
// behind and the picture jumps sideways (the left edge shows on the right).
// With a bounce buffer the feed comes from a small buffer in the fast
// internal RAM instead, which is refilled from PSRAM a few rows at a time.
//----------------------------------------------------------------------------
// The Waveshare board: its own pins and Waveshare's porches; the same 12 MHz
// (about 43 refreshes a second; Waveshare's demo uses 30 MHz, which would
// take more of the PSRAM's time from the drawing)
#define PIXEL_CLOCK_HZ		12000000
#define BOUNCE_BUFFER_ROWS	10		// rows of the display in each half of the bounce buffer

static esp_lcd_panel_handle_t panel = NULL;

//----------------------------------------------------------------------------
// Triple buffering: three picture buffers (450 KB each, in PSRAM), and a
// canvas for each one so the GFX drawing functions draw straight into it.
// drawIndex is the buffer being drawn into; the display shows, or is about
// to show, the other two (see swapBuffers()).
//----------------------------------------------------------------------------
#define FRAME_BUFFERS		3
static uint16_t *frameBuffers[FRAME_BUFFERS];

// A GFX canvas that draws into a buffer it is given (one of the display's
// picture buffers) instead of making its own
class BufferCanvas : public Arduino_Canvas {
public:
	BufferCanvas(uint16_t *buffer) : Arduino_Canvas(480, 480, nullptr) {
		_framebuffer = buffer;
	}
};
static BufferCanvas *canvases[FRAME_BUFFERS];
static int drawIndex = 0;

// The canvas being drawn into this frame (one of the three above). All the
// drawing functions use this.
static Arduino_Canvas *canvas = NULL;

// Given by the display driver (from an interrupt) each time it has finished
// reading a whole picture buffer (once a refresh), and a count of those
// refreshes, so swapBuffers() knows when a buffer is free to draw into again
static SemaphoreHandle_t bufferFreeSemaphore = NULL;
static volatile uint32_t refreshCount = 0;
static uint32_t shownAfter[FRAME_BUFFERS];	// refreshCount when each buffer was handed to the display

// The buffer last handed to the display (swapBuffers()), and the one being
// sent to it this refresh (fillBounceBuffer()), and which way up
static uint16_t * volatile handedBuffer = NULL;
static uint16_t *sendingBuffer = NULL;
static void *bounceHalves[2] = {};				// the two halves of the bounce buffer
static volatile uint32_t feedSlips = 0;			// times the driver changed to giving the wrong half, or back
static volatile bool displayTurnedOver = true;		// (turnDisplayOver())

/*****************************************************************************
 * Display geometry
 * All positions are in pixels. (0,0) is the top left corner of the display,
 * x increases to the right and y increases downwards (as on the Pi EFIS).
 *****************************************************************************/
#define SCREEN_SIZE			480
#define CENTRE_X			240		// centre of the round display
#define CENTRE_Y			240
#define SCREEN_RADIUS		240		// the visible circle

// The gap between the tip of each pointer box's notch and what it points at:
// the airspeed box's tip and the edge of the display on the left, the
// altitude box's tip and the edge on the right (the same for both), and the
// heading box's tip and the top of the heading band.
#define POINTER_EDGE_GAP	12		// the heading box
#define SIDE_POINTER_EDGE_GAP	10	// the airspeed and altitude boxes (moved 2 pixels out)

//----------------------------------------------------------------------------
// Attitude indicator
//----------------------------------------------------------------------------
// The number of degrees of pitch from the top to the bottom of the display.
// Used to calculate PITCH_RATIO below (pixels per degree of pitch).
#define PITCH_DEGREES		55.0
#define PITCH_RATIO			(SCREEN_SIZE / PITCH_DEGREES)	// about 8.7 pixels per degree

// The bank arc, its tick marks and the roll pointer
// The arc is close to the top of the display, with long marks reaching out
// towards the edge and large triangles (sizes measured from the GI 275
// photo: its 30 and 60 degree marks run from about 200 to 231 pixels out)
#define BANK_ARC_RADIUS		200		// radius of the bank arc
#define MAJOR_TICK_LENGTH	30		// 30 and 60 degree marks
#define MINOR_TICK_LENGTH	14		// 10, 20 and 45 degree marks
#define ZERO_TRIANGLE_SIZE	22		// white triangle at zero bank, outside the arc

// Standard rate turn marks (the GI 275's "Standard Rate Turn Bank Angle
// Pointers", drawn as the Pi EFIS draws them): green triangles outside the
// arc, their points on it, at the bank angle that gives a standard rate turn
// (3 degrees a second) at the current true airspeed:
//    tan(bank) = TAS (m/s) x rate (radians a second) / g
// They turn with the arc, so the fixed pointer lines up with one at standard
// rate. Not shown below STANDARD_RATE_MIN_TAS (on the ground).
#define STANDARD_RATE_HEIGHT	14		// triangle height (outwards from the arc)
#define STANDARD_RATE_HALF		7		// half its width
#define STANDARD_RATE_MIN_TAS	30.0	// knots
#define ROLL_POINTER_SIZE	24		// fixed yellow triangle, inside the arc

// Where the bank arc swings down beside the tapes it is not drawn, so it
// never runs through the tape labels. The areas are the full height below
// TAPE_AREA_TOP, left of LEFT_TAPE_AREA and right of RIGHT_TAPE_AREA.
#define TAPE_AREA_TOP		108

// Behind both tapes the sky and ground are darkened to 75% (as the GI 275),
// so the tape markings stand out. Each band runs from the edge of the
// display in to an arc of TAPE_BAND_INNER_RADIUS, and is cut off straight
// at the top and bottom.
#define TAPE_BAND_TOP			108
#define TAPE_BAND_BOTTOM		(QNH_BOX_TOP - 1)	// down to the bottom row of boxes
#define TAPE_BAND_INNER_RADIUS	165
// The bands are also cut off by a vertical line, so they do not end in a
// sharp point where the arc meets the top and bottom. The same distance in
// from the edge on both sides: the left band stops at this x, the right band
// starts at SCREEN_SIZE - TAPE_BAND_CUT_X. To start with it is the right
// edge of the airspeed pointer box (x = 113).
#define TAPE_BAND_CUT_X			113
#define LEFT_TAPE_AREA		125
#define RIGHT_TAPE_AREA		(SCREEN_SIZE - LEFT_TAPE_AREA)

// The pitch ladder is clipped to this rectangle: marks and labels that reach
// its edge are cut off there (like a window), not left out. The top is 130
// pixels above the centre line, the bottom 2 pixels above the bottom row of
// boxes (heading bug, OAT, UTC, QNH). The sides are 2 pixels inside the tape
// bands' vertical cuts.
#define PITCH_CLIP_TOP		(CENTRE_Y - 130)			// 110
#define PITCH_CLIP_BOTTOM	(QNH_BOX_TOP - 2)			// 349

// The rows below the bottom boxes, down to the heading tape, are darkened
// like the tape bands (with the heading band, in the sky pass)
#define STRIP_TOP			(QNH_BOX_TOP + QNH_BOX_HEIGHT)	// 379

// The bottom row: the heading bug box (left), the OAT box just right of it,
// the UTC box just left of the QNH box, and the QNH box (right). The OAT and
// UTC boxes are black with rounded corners and a grey outline, as the bug
// boxes, their values right justified.
#define BOTTOM_BOX_GAP		6		// from one box's outline to the next: 5 empty pixels between every pair in the bottom row
#define OAT_BOX_WIDTH		62
#define UTC_BOX_WIDTH		79
#define INFO_LABEL_GAP		3		// between a label (GS, GSL) and its value
#define INFO_UNIT_GAP		3		// between a value and a unit
#define TRACK_MIN_SPEED		10.0	// knots: below this the GPS track is not shown (as the Pi EFIS's HSI)
#define PITCH_CLIP_LEFT		(TAPE_BAND_CUT_X + 2)
#define PITCH_CLIP_RIGHT	(SCREEN_SIZE - 1 - TAPE_BAND_CUT_X - 2)

// Half lengths of the pitch ladder marks
#define PITCH_10_HALF		45		// every 10 degrees, labelled
#define PITCH_5_HALF		22		// every 5 degrees in between
#define PITCH_2_5_HALF		11		// 2.5 and 7.5 degrees, only near the horizon
#define PITCH_LABEL_GAP		6		// gap between a 10 degree mark and its label
#define PITCH_LABEL_OUTLINE	2		// width of the black outline round the pitch labels

// How the sky and ground are shaded. Choose one of the three styles:
//    SKY_STYLE_EFIS:   graded over 40 degrees from the horizon (as on the Pi EFIS)
//    SKY_STYLE_GARMIN: graded over 10 degrees only, then the far colour (as
//                      the figures in the Garmin GI 275 Pilot's Guide)
//    SKY_STYLE_FLAT:   one sky colour and one ground colour, no shading
//                      (the horizon colours). Fastest: whole runs of pixels
//                      are filled at once.
#define SKY_STYLE_EFIS		1
#define SKY_STYLE_GARMIN	2
#define SKY_STYLE_FLAT		3

#define SKY_STYLE			SKY_STYLE_GARMIN

// The sky and ground are graded over this many degrees of pitch from the
// horizon, beyond that they are the far colour
#if SKY_STYLE == SKY_STYLE_GARMIN
#define GRADIENT_DEGREES	10.0
#else
#define GRADIENT_DEGREES	40.0
#endif

// The slip, the same on the Pi EFIS. The ball moves as in a real tube: one ball
// width out is 6.7 degrees and the end of the tube 15 (measured from the drawing
// of a Winter bank indicator, BUG_SCAN.md item 14). The trapezoid under the roll
// pointer moves one trapezoid width for one ball width, to the same end.
#define SLIP_PIXELS_PER_DEGREE	3		// of the ball
#define SLIP_MAX_DEGREES		15.0	// the end of the tube

// The aircraft symbol (as the Pi EFIS, and the GI 275's other symbol): two
// yellow L shapes, each a wing with a short leg down at its inner end, and a
// yellow dot in the middle, all with a black edge and round ends. Distances
// are from the centre of the display.
#define AIRCRAFT_WING_INNER	30		// inner end of each wing (where the leg goes down)
#define AIRCRAFT_WING_OUTER	100		// outer end of each wing
#define AIRCRAFT_LEG		20		// how far the legs go down
#define AIRCRAFT_LINE_HALF	2		// yellow lines are 2 x 2 + 1 = 5 pixels wide
#define AIRCRAFT_EDGE		2		// black edge round the yellow
#define AIRCRAFT_DOT		4		// radius of the yellow dot

// Pitch attitude offset (as the Pi EFIS's pitchOffset.mjs, G5 2.1.7): the
// knob moves the aircraft symbol up or down, as on a mechanical attitude
// indicator. The horizon and the pitch ladder do not move. Kept in the
// ESP32's flash, written PITCH_OFFSET_SAVE_MS after the last change. The Pi
// EFIS keeps it too, and it can be changed on either (LiveValues.h).
#define PITCH_OFFSET_STEP		0.5		// degrees a click
#define PITCH_OFFSET_MAX		5.0		// degrees either way
#define PITCH_OFFSET_SAVE_MS	2000

//----------------------------------------------------------------------------
// Airspeed tape, on the left, hugging the edge of the display (as the GI 275).
// The colour strip runs round the inside of the edge of the circle. The tick
// marks are horizontal lines that start at the edge of the circle (over the
// strip) and stick out past the strip, so they follow the curve as well.
// The labels follow the curve the same way. The pointer box with the
// indicated airspeed is across the middle, its notch reaching into the strip.
// The sizes were measured from the photo of the GI 275 (EFIS.png).
//----------------------------------------------------------------------------
#define SPEED_TAPE_TOP		(BUG_BOX2_TOP + BUG_BOX_HEIGHT + 3)	// top of the tape window, below the selected airspeed box
#define SPEED_TAPE_BOTTOM	(QNH_BOX_TOP - 2)					// bottom of the tape window, just above the bottom boxes
#define SPEED_PIXELS_PER_KNOT	3.8		// about 60 knots from top to bottom
#define SPEED_TAPE_MIN		20		// the tape starts at 20 knots (as the GI 275)

#define SPEED_STRIP_WIDTH	14		// colour strip, inwards from the edge of the circle
#define SPEED_MINOR_PAST	5		// a 5 knot tick sticks out this far past the strip
#define SPEED_MAJOR_PAST	16		// a 10 knot tick sticks out this far past the strip
#define SPEED_LABEL_PAST	22		// labels (every 20 knots) start this far past the strip

// V-speed tags (as the GI 275): a cyan letter in a flag with a cyan edge,
// over the colour strip, its point touching the edge of the circle at the
// speed (pointing left, out of the display). The inside of the flag is see through (the
// tape is darkened to half behind it), so a tick or number under a tag can
// still be read, and the tags are drawn last, over the pointer box, so a
// V-speed is never hidden behind it. 15 pixels high, so the tags for Vx and
// Vy (4 knots, 15 pixels apart) just touch. The speeds below are the built-in
// ones (the Pi EFIS's defaults, aircraft_settings.py, David's Sonex); the
// ones set by a person are kept in the flash (Speeds.ino).
#define VSPEED_TAG_HEIGHT	15
#define VSPEED_TAG_POINT	5		// length of the point
#define VSPEED_TAG_WIDTH	19		// from the point (at the edge of the circle) to the flag's right side
struct VSpeed { char letter; int knots; };
VSpeed vspeeds[] = {		// in rising order of speed (Speeds.ino keeps them so)
	{ 'R', 52 },		// rotation
	{ 'G', 61 },		// best glide
	{ 'X', 70 },		// best angle of climb
	{ 'Y', 74 },		// best rate of climb
};
const int VSPEED_COUNT = sizeof(vspeeds) / sizeof(vspeeds[0]);
#define SPEED_LABEL_EVERY	20		// knots between labels

#define SPEED_BOX_LEFT		(SIDE_POINTER_EDGE_GAP + SPEED_BOX_NOTCH)	// pointer box, left edge (the notch points left from here)
#define SPEED_BOX_RIGHT		113		// pointer box, right edge
#define SPEED_BOX_HALF		18		// pointer box, half height
#define SPEED_BOX_NOTCH		10		// how far the notch sticks out to the left

// The rolling digits. The last digit is in a taller window on the right of
// the pointer box, so the digits above and below it show as it rolls (as the
// GI 275). The other digits roll only when the last digit goes from 9 to 0.
#define SPEED_ROLL_LEFT		83		// left edge of the taller window
// The digits are 25 pixels high. With 3 pixels between them and the window
// 28 pixels each side of the centre, exactly two whole digits show when the
// wheel is half way between two digits. (The altitude box's taller window is
// made the same height, so the two boxes match.)
#define SPEED_ROLL_HALF		28		// half height of the taller window
#define SPEED_DIGIT_PITCH	28		// distance between digits on the roll
#define SPEED_DIGIT_WIDTH	21		// width of one digit (FreeSansBold18pt)

//----------------------------------------------------------------------------
// Altitude tape, on the right, hugging the edge of the display (the mirror
// of the airspeed tape, without a colour strip). Tick marks are horizontal
// lines from the edge of the circle inwards: a minor tick every 50 feet, a
// major tick every 100 feet and a label every 200 feet (as the GI 275).
// The tape shows about 500 feet from top to bottom.
//----------------------------------------------------------------------------
#define ALT_TAPE_TOP		SPEED_TAPE_TOP		// top of the tape window, below the selected altitude box
#define ALT_TAPE_BOTTOM		SPEED_TAPE_BOTTOM	// bottom of the tape window, just above the QNH box
#define ALT_PIXELS_PER_FOOT	0.45
#define ALT_MINOR_TICK		12		// every 50 feet, inwards from the edge of the circle
#define ALT_MAJOR_TICK		24		// every 100 feet
#define ALT_LABEL_GAP		6		// gap between the end of a major tick and its label
#define ALT_LABEL_EVERY		200		// feet between labels

// The altitude pointer box, across the middle, its notch pointing right at
// the tick marks. The thousands are in large digits, the hundreds in a
// smaller digit and the last two digits roll in 20 foot steps (00, 20, 40,
// 60, 80) in a window on the right (as the GI 275).
#define ALT_BOX_LEFT		360		// left edge of the box
#define ALT_BOX_RIGHT		(SCREEN_SIZE - SIDE_POINTER_EDGE_GAP - ALT_BOX_NOTCH)	// right edge (the notch points right from here)
#define ALT_BOX_HALF		18		// half height of the box
#define ALT_BOX_NOTCH		10		// how far the notch sticks out to the right
#define ALT_ROLL_LEFT		428		// left edge of the window for the last two digits
// The taller window is the same height as the airspeed box's, so the two
// boxes match. The small digits are 17 pixels high and 22 apart, so it shows
// the current step whole with most of the steps above and below.
#define ALT_ROLL_HALF		SPEED_ROLL_HALF
#define ALT_STEP_PITCH		22		// distance between the steps on the roll
#define ALT_BIG_PITCH		28		// distance between the large digits on their wheels
#define ALT_BIG_WIDTH		19		// width of a large digit (FreeSansBold18pt)
#define ALT_SMALL_WIDTH		13		// width of a small digit (FreeSansBold12pt)

// The vertical speed box, under the altitude pointer box: thousands of feet
// per minute with an up or down arrow, e.g. an up arrow and 0.6 for a climb
// of 600 feet per minute (as the GI 275)
#define VS_BOX_RIGHT		(ALT_ROLL_LEFT - 2)	// 1 pixel clear of the altitude box's taller window
#define VS_BOX_LEFT			(VS_BOX_RIGHT - 70)	// 70 pixels wide: an arrow and 0.00
#define VS_BOX_TOP			(CENTRE_Y + ALT_BOX_HALF + 3)
#define VS_BOX_HEIGHT		26
#define VS_ZERO_BAND		10		// within this many feet per minute it shows 0.00 and no arrow

//----------------------------------------------------------------------------
// Heading tape along the bottom (as the GI 275): a dark band with a tick
// every 5 degrees (longer every 10) and labels every 30 degrees (N, 3, 6, E,
// 12, ...). The heading box sits under the middle of the band with its notch
// pointing up into it.
//----------------------------------------------------------------------------
// The band is darkened like the bands behind the other tapes, and comes down
// round the heading box to the box's bottom edge. The labels are lined up
// with the bottom of the band, level with the bottom of the box.
#define HDG_TAPE_TOP		(HDG_BOX_TOP - HDG_BOX_NOTCH - POINTER_EDGE_GAP)	// top of the band
#define HDG_PIXELS_PER_DEGREE	3		// a whole number, so the ticks are evenly spaced (15 pixels every 5 degrees); about 80 degrees either side
// The long ticks (every 10 degrees, and above each label) all stop just above
// the tops of the labels: from the top of the band down to HDG_TICK_LABEL_GAP
// above the labels, which are HDG_LABEL_HEIGHT high (FreeSans 14 point
// letters) and sit HDG_LABEL_GAP above the bottom of the band. The short
// ticks (every 5 degrees) are about half as long.
#define HDG_LABEL_HEIGHT	20
#define HDG_TICK_LABEL_GAP	3
#define HDG_MAJOR_TICK		(HDG_TAPE_BOTTOM - HDG_LABEL_GAP - HDG_LABEL_HEIGHT - HDG_TICK_LABEL_GAP - HDG_TAPE_TOP)
#define HDG_MINOR_TICK		15
#define HDG_LABEL_GAP		3		// gap between the bottom of a label and the bottom of the band
#define TRACK_DIAMOND_HALF_WIDTH	6	// GPS track diamond on the heading tape
#define TRACK_DIAMOND_HALF_HEIGHT	8
#define TRACK_DIAMOND_Y		(HDG_TAPE_TOP + 9)	// centre of the diamond, among the tick marks

#define HDG_BOX_HALF_WIDTH	38		// heading box, half its width
#define HDG_BOX_TOP			402		// top of the heading box
#define HDG_BOX_HEIGHT		32
#define HDG_TAPE_BOTTOM		(HDG_BOX_TOP + HDG_BOX_HEIGHT + 1)	// bottom of the band (not included): level with the bottom of the box
#define HDG_BOX_NOTCH		10		// how far the notch points up into the band (as the side boxes' notches)

//----------------------------------------------------------------------------
// Slip ball under the heading box (as the Pi EFIS: a ball in a tube that is
// darker than what is behind it, with two lines marking the centre)
//----------------------------------------------------------------------------
// Centred in the space between the bottom of the heading box and the bottom
// of the circle
#define BALL_CENTRE_Y		((HDG_BOX_TOP + HDG_BOX_HEIGHT + SCREEN_SIZE) / 2)	// 457
#define BALL_DIAMETER		20
#define BALL_TUBE_HALF		57		// half the tube length: the ball reaches its end at SLIP_MAX_DEGREES
#define BALL_TUBE_HALF_HEIGHT	(BALL_DIAMETER / 2 + 2)		// the tube is 24 pixels high

// The places either side of it: the GPS fix on the right, and the sun (the
// brightness) opposite, which gets a box when it is chosen and turns into a
// dial while it is being changed.
#define GPS_FIX_CENTRE_X		323
#define GPS_FIX_CENTRE_Y		447
#define SUN_CENTRE_X			160
#define SUN_CENTRE_Y			447
#define SUN_BOX_HALF			12		// the box is square, as on the Pi EFIS
#define DIAL_CENTRE_X			157
#define DIAL_CENTRE_Y			433
#define DIAL_RADIUS				25
#define DIAL_ARC_RADIUS			17
#define BRIGHTNESS_STEP			2		// percent a click (as the Pi EFIS)

// The QNH box at the bottom right, in cyan (as the GI 275)
#define QNH_BOX_LEFT		360		// the inner side of the QNH box (the mirror of the heading bug box)
#define QNH_BOX_RIGHT		446
#define QNH_BOX_TOP			(HDG_TAPE_TOP - 1 - QNH_BOX_HEIGHT)	// 351: just above the heading tape
#define QNH_BOX_HEIGHT		28

//----------------------------------------------------------------------------
// Bugs: the pilot's target airspeed, altitude and heading, in cyan (a value
// the pilot sets), as the Pi EFIS and the GI 275.
//
// The airspeed and altitude bugs are rectangles that move straight up and
// down at the edge of the circle, running off the screen on the outside,
// with a V notch cut into the inner side. The tip of the notch is always
// EDGE_BUG_TIP_INSET in from the edge of the circle, so it follows the circle
// while the bug stays rectangular. When the target is off the tape the bug
// parks at that end of the tape.
//----------------------------------------------------------------------------
// The bugs are the height of the short part of the pointer boxes, and their
// V notch is the same size and shape as the boxes' notches. The bug sits
// EDGE_BUG_GAP further out than the box's point, so when the bug is at the
// pointer the box's point sits in the bug's V with that gap all round.
#define EDGE_BUG_HALF_HEIGHT	SPEED_BOX_HALF		// the bug is 37 pixels high (the same as ALT_BOX_HALF)
#define EDGE_BUG_GAP			2					// space between the bug and the pointer box's notch
#define EDGE_BUG_TIP_INSET		(SIDE_POINTER_EDGE_GAP - EDGE_BUG_GAP)	// tip of the V notch, in from the edge of the circle
#define EDGE_BUG_NOTCH			SPEED_BOX_NOTCH		// depth of the notch, and half its opening (the same as ALT_BOX_NOTCH)
#define BUG_BORDER				2					// black border round the bugs, inside their outline

// The heading bug works like the side bugs, turned on its side: a rectangle
// hanging from the top of the heading band, as wide as the side bugs are
// high, with a V notch the size of the heading box's notch cut up into its
// bottom edge. The tip of the V is EDGE_BUG_GAP above the tip of the heading
// box's notch, so at the set heading the box's point sits in the V. (On the
// Pi EFIS the heading box is above the tape, so its bug's V opens upwards.)
#define HDG_BUG_HALF_WIDTH		EDGE_BUG_HALF_HEIGHT	// 37 pixels wide
#define HDG_BUG_NOTCH			HDG_BOX_NOTCH			// depth of the V, and half its opening
#define HDG_BUG_TIP_Y			(HDG_BOX_TOP - HDG_BOX_NOTCH - EDGE_BUG_GAP)	// the tip of the V

// The boxes with the bug values, in the corners (as the GI 275): selected
// airspeed top left, selected altitude top right, heading bug bottom left.
// The top boxes run off the edge of the circle on the outside (their inner
// corners are rounded); the heading bug box is the mirror of the QNH box.
#define BUG_BOX_TOP				80		// the GPS boxes: ground speed top left, GSL top right
#define BUG_BOX2_TOP			(BUG_BOX_TOP + BUG_BOX_HEIGHT - 1)	// the selected airspeed and altitude boxes, under them (one shared outline)
#define BUG_BOX_HEIGHT			26
// (each box is only as wide as its contents need, so the stacked boxes at
// the top do not line up on their inner sides)
#define GS_BOX_INNER			124		// inner edge of the GPS ground speed box (top left)
#define GSL_BOX_INNER			338		// inner edge of the GSL box (top right)
#define TAS_BOX_INNER			112		// inner edge of the true airspeed box (under the GS box)
#define ALT_BUG_BOX_INNER		360		// inner edge of the selected altitude box (under the GSL box): room for 5 digits
#define HDG_BUG_BOX_INNER		108		// inner edge of the heading bug box (bottom left): 3 digits, a degree sign and the symbol, 6 px spare
#define BUG_BOX_RADIUS			6		// rounded inner corners
#define BUG_SYMBOL_GAP			4		// between the value and the small bug symbol

// Where a side bug parks when its target is off the tape: its centre line on
// the edge of the box at that end of the tape (the selected airspeed or
// altitude box at the top, the heading bug or QNH box at the bottom), so half
// of it shows and the other half is under the box
#define BUG_PARK_TOP			(BUG_BOX2_TOP + BUG_BOX_HEIGHT - 1)	// the bottom edge of the selected airspeed and altitude boxes
#define BUG_PARK_BOTTOM			QNH_BOX_TOP							// the top edge of the bottom boxes

/*****************************************************************************
 * Colours
 * Written as 0xRRGGBB (as on the Pi EFIS) and converted to the display's
 * 16 bit (RGB565) colours with rgb565() below.
 *****************************************************************************/
#define SKY_HORIZON_COLOUR		0x2A6AD8	// lighter blue at the horizon
#define SKY_FAR_COLOUR			0x0A2A9C	// darker blue 40 degrees up and beyond
#define GROUND_HORIZON_COLOUR	0x9A5A20	// lighter brown at the horizon
#define GROUND_FAR_COLOUR		0x5A3410	// darker brown 40 degrees down and beyond
#define LINE_COLOUR				0xFFFFFF	// white: horizon, ladder, bank arc
#define POINTER_COLOUR			0xFFFF00	// yellow: roll pointer and aircraft symbol
#define OUTLINE_COLOUR			0x000000	// black outlines

// Airspeed tape colour strip (the usual airspeed indicator colours)
#define SPEED_RED_COLOUR		0xFF0000	// below Vso and above Vne
#define SPEED_WHITE_COLOUR		0xFFFFFF	// flap operating range, Vso to Vfe
#define SPEED_GREEN_COLOUR		0x08A040	// normal operating range, Vs1 to Vno (the GI 275's green)
#define SPEED_YELLOW_COLOUR		0xE0C820	// caution range, Vno to Vne (a little deeper, so white shows on it)
#define POINTER_BOX_COLOUR		0x000000	// black inside of the pointer boxes
#define VS_BOX_COLOUR			0x202020	// dark grey inside of the vertical speed box
#define VS_OUTLINE_COLOUR		0xA0A0A0	// grey outline of the vertical speed box and the bug boxes
#define SETTING_COLOUR			0x20E0D0	// cyan: values the pilot sets (QNH), as the GI 275
#define EDITING_FILL_COLOUR		0x003C48	// very dark teal inside a box being edited (as the Pi EFIS)
#define TREND_COLOUR			0xFF00FF	// magenta trend vectors (as the GI 275)
#define GPS_TEXT_COLOUR			0xFF6AFF	// GPS readouts: magenta lightened so small digits are easy to read (as the Pi EFIS)
#define VNE_EXCEEDED_COLOUR		0xFF0000	// red inside of the airspeed box above Vne
#define VNE_CAUTION_COLOUR		0xFFFF00	// yellow airspeed digits when the trend reaches Vne

//----------------------------------------------------------------------------
// Trend vectors (as the GI 275): a magenta line along a tape from the
// pointer to where the value will be in TREND_SECONDS at its current rate of
// change. The airspeed line is just inside the colour strip, the altitude
// line along the edge of the circle (beside the pointer box's notch).
//----------------------------------------------------------------------------
#define TREND_SECONDS			6.0
#define TREND_WIDTH				3		// pixels
#define AIRSPEED_SMOOTHING		1.0		// seconds: the airspeed is smoothed over about this long, and its rate again
#define AIRSPEED_TREND_MIN		2.0		// knots: shorter trends are not drawn
#define AIRSPEED_TREND_GAP		0.5		// seconds: a longer gap between frames starts the trend again
#define ALTITUDE_TREND_MIN		20.0	// feet: shorter trends are not drawn
#define ALT_TREND_INSET			4		// the altitude trend line ends this far in from the edge of the circle
// Failures (as the Pi EFIS's failureLook.mjs): a red X over a failed
// instrument, its name in a small black box with a red edge, and the
// failed tapes covered in dark grey
#define FAILURE_X_COLOUR		0xCC2219	// the Pi's 0xFF2A1F at 80% over black
#define FAILURE_LABEL_COLOUR	0xFF4A3F
#define FAILURE_X_WIDTH			6
#define TAPE_COVER_COLOUR		0x1A1C20
#define WARNING_COLOUR			0xFF3B30	// red annunciations (as the Pi EFIS)
#define CAUTION_COLOUR			0xFFB000	// amber annunciations and ALIGNING
#define TAPE_TEXT_COLOUR		0xBBBBBB	// grey tape labels (as the Pi EFIS ribbons)
#define TAPE_TICK_COLOUR		0xBBBBBB	// grey tape tick marks (as the Pi EFIS ribbons)
#define BALL_COLOUR				0xE0E0E0	// light grey slip ball, at its brightest (it is shaded as a sphere)
#define STANDARD_RATE_COLOUR	0x00FF00	// green standard rate turn marks (as the Pi EFIS)
#define BALL_OUTLINE_COLOUR		0x333333	// dark edges of the ball and the tube

/*****************************************************************************
 * Aircraft settings
 * The values that belong to the aircraft rather than to the display. These
 * are the built-in ones; the ones set by a person, here or on the Pi EFIS, are
 * kept in the flash (Speeds.ino).
 * The names match the Pi's aircraft_settings.py (EFIS folder).
 *****************************************************************************/
struct AircraftSettings {
	// Airspeed limits in knots (indicated): the colours of the speed tape
	int vso;		// stall, landing configuration: bottom of the white strip, top of the low speed red
	int vs1;		// stall, clean: bottom of the green strip
	int vfe;		// maximum flap extended: top of the white strip
	int vno;		// maximum structural cruising: green to yellow
	int vne;		// never exceed: red above it
};

// The defaults: David's Sonex flight manual (197 / 125 / 100 / 46 / 40 mph
// CAS) converted to knots, the same as DEFAULT_AIRSPEED on the Pi
static AircraftSettings settings = {
	35,		// vso
	40,		// vs1
	87,		// vfe
	108,	// vno
	171		// vne
};

/*****************************************************************************
 * Define locally global variables
 *****************************************************************************/
//----------------------------------------------------------------------------
// The flight data shown on the display, filled from the CAN messages (see
// CanInput.ino), or simulated (SIMULATE, see simulateData()).
// The signs follow the CAN messages and the Pi EFIS:
//    pitch: degrees, positive is nose up
//    roll:  degrees, a positive value turns the picture clockwise on the
//           screen, the same way the Pi EFIS does with the same CAN value
//    slip:  degrees, where a ball in a tube would settle (from the accelerations), moves the ball and the trapezoid
//----------------------------------------------------------------------------
static float pitch = 0.0;
static float roll = 0.0;
static float slip = 0.0;
//    airspeed: indicated airspeed in knots
static float airspeed = 0.0;
//    altitude: feet (pressure altitude corrected with the QNH)
//    verticalSpeed: feet per minute, positive is climbing
//    qnh: altimeter setting in inches of mercury
static float altitude = 0.0;
static float verticalSpeed = 0.0;
static float qnh = 29.92;
//    oat: outside air temperature, degrees C (from the AIR module)
static float oat = 12.0;
//    trueAirspeed: knots (worked out by the AIR module, 0x2A)
static float trueAirspeed = 0.0;
//    staticPressure: hPa (from the AIR module), for the true airspeed
static float staticPressure = 1013.25;
//    groundSpeed: GPS ground speed, knots; gpsAltitude: GPS altitude above
//    sea level (GSL), feet (both from the GPS module)
static float groundSpeed = 0.0;
static float gpsAltitude = 0.0;
//    utcHour, utcMinute: the time, UTC (from the GPS module's time message,
//    counted on from the last one: countClock() in CanInput.ino)
static int utcHour = 0;
static int utcMinute = 0;
//    heading: degrees magnetic, 0 to 359.9
static float heading = 0.0;
//    track: GPS ground track, degrees magnetic (from the GPS module)
static float track = 0.0;
//----------------------------------------------------------------------------
// Which values can be trusted, worked out once a frame by updateValidity()
// (CanInput.ino). A value that cannot be trusted is never drawn as a number:
// the big instruments get a red X, the small boxes dashes (see the drawing
// functions). Everything is untrusted until its data first arrives.
//----------------------------------------------------------------------------
struct Validity {
	bool attitude;			// pitch and roll (0x48)
	bool heading;			// heading (0x48)
	bool slip;				// sideways acceleration (0x49)
	bool airspeed;			// 0x28
	bool altitude;			// 0x28
	bool verticalSpeed;		// 0x28
	bool oat;				// 0x2A
	bool trueAirspeed;		// 0x2A, and the airspeed (0x28)
	bool staticPressure;	// 0x2B
	bool gps;				// ground speed, GPS altitude, track (0x64)
	bool utc;				// the time (0x66): one has arrived since power-up
	bool qnh;				// a QNH has arrived (0x2C to 0x33)
};
static Validity valid = {};

// From the module heartbeats (InstrumentStatus.ino):
//    aligning: the IMU is starting; the attitude, heading and slip are not
//              shown, and ALIGNING is shown instead of red X's
//    headingStatus: show the heading, dim it (gyro only, under a red X),
//              flag it (red X)
static bool aligning = false;
struct HeadingStatus {
	bool show;
	bool dim;
	bool flag;
};
static HeadingStatus headingStatus = { true, false, false };

//    canFrameCount: CAN frames decoded (CanInput.ino), for the debug print
static uint32_t canFrameCount = 0;
//    qnhIsSet: a QNH has been set here or heard on the bus (until then 29.92
//    flashes); qnhMismatch: the AIR module uses a different QNH (see Qnh.ino)
static bool qnhIsSet = false;
static bool qnhMismatch = false;
//    gpsFix3d: 1 none, 2 2D, 3 3D; gpsVdop: vertical dilution (0x65), for
//    setting the QNH from the GPS
static int gpsFix3d = 0;
static float gpsVdop = 99.0;
// The rest of 0x65: fix quality (0 none, 1 GPS, 2 WAAS), satellites used,
// horizontal dilution, and the magnetic declination (degrees, + East)
#define GPS_NO_DECLINATION	0x7F
static int gpsFixQuality = 0, gpsSatellites = 0, gpsDeclination = GPS_NO_DECLINATION;
static float gpsHdop = 99.0;
static uint32_t timeGpsStatus = 0;			// when 0x65 last arrived
static uint8_t utcDateBytes[4] = {};		// year - 2000, month, day, hour (0x66)

//----------------------------------------------------------------------------
// The bugs (the pilot's targets), set with the knob here or on the Pi EFIS
// (liveService() in Speeds.ino)
//----------------------------------------------------------------------------
static float altitudeBug = 0.0;			// feet
static float headingBug = 0.0;			// degrees magnetic
static bool altitudeBugSet = false;		// false until set: dashes in the box, no bug on the tape (as the Pi EFIS)
static bool headingBugSet = false;

//----------------------------------------------------------------------------
// The rotary encoder (an Adafruit seesaw encoder with a push button, I2C
// address 0x36, on the Qualia's STEMMA QT port, the same I2C bus as the
// display's I/O expander). For now it sets the bugs:
//    push: selects the next bug (altitude, heading, then none); the
//          selected bug's box has a cyan outline
//    turn: changes the selected bug (faster when turned quickly)
// The settings are the same as on the Backup_Display, which uses the same
// encoder.
//----------------------------------------------------------------------------
#define ENCODER_I2C_ADDRESS		0x36
#define SEESAW_SWITCH_PIN		24		// the push button, on the seesaw's pin 24
#define ENCODER_SIGN			-1		// a clockwise turn gives a negative count on this encoder
#define I2C_SPEED				400000	// the seesaw's top speed; the display start up uses 1 MHz
#define I2C_TIMEOUT_MS			25		// a missing or stuck encoder cannot hold up the display for longer

// The seesaw library drops whether a read worked: a failed read gives back
// whatever was in its buffer, which can look like a turn or a press. These
// two reads say whether they worked.
class KnobSeesaw : public Adafruit_seesaw {
public:
	KnobSeesaw(TwoWire *bus) : Adafruit_seesaw(bus) {}

	// The turn since the last read. False if the read failed.
	bool readDelta(int32_t &delta) {
		uint8_t buf[4];
		if (!read(SEESAW_ENCODER_BASE, SEESAW_ENCODER_DELTA, buf, 4)) {
			return false;
		}
		delta = (int32_t)(((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | buf[3]);
		return true;
	}

	// Whether the button on "pin" is pressed (it pulls the pin low). False if
	// the read failed.
	bool readPressed(uint8_t pin, bool &pressed) {
		uint8_t buf[4];
		if (!read(SEESAW_GPIO_BASE, SEESAW_GPIO_BULK, buf, 4)) {
			return false;
		}
		uint32_t pins = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | buf[3];
		pressed = (pins & (1ul << pin)) == 0;
		return true;
	}
};

KnobSeesaw encoder(&Wire);
static bool encoderFound = false;
static uint32_t knobBadReads = 0;			// knob reads that failed (no turn, and the button as it was: UserInput.ino)
static bool encoderWasPressed = false;

// Which bug the encoder changes
// The items the knob sets, and what it is doing (see UserInput.ino)
enum KnobItem { ITEM_QNH, ITEM_HEADING_BUG, ITEM_ALTITUDE_BOX, ITEM_ALTITUDE_BUG, ITEM_TIME, ITEM_BRIGHTNESS, ITEM_PITCH_OFFSET };
static KnobItem knobItem = ITEM_QNH;	// the selected item
static bool knobEditing = false;		// true while the knob changes it
static bool syncPending = false;		// a long press is held: the item's value flashes

// The pitch offset, degrees, + moves the aircraft symbol up (see
// PITCH_OFFSET_STEP), and when it last changed (0 = saved)
static float pitchOffset = 0.0;

// What the altitude box at the top right shows (as the Pi EFIS's
// altitudeDisplay.mjs): GPS altitude, pressure altitude or density altitude,
// chosen with the knob
enum AltitudeSource { SOURCE_GPS, SOURCE_PRESSURE, SOURCE_DENSITY };
static AltitudeSource altitudeSource = SOURCE_GPS;
static uint32_t pitchOffsetChanged = 0;

// What the time box shows: UTC, or the local time (localOffset). Chosen with the
// knob and kept in the flash, on each display its own
static bool timeIsLocal = false;
static bool timeIsLocalSaved = false;
static Preferences preferences;

// What the display shows (switched by a hold of the knob, showScreen() in
// UserInput.ino), and which of the EFIS and the engine pages was shown last
// (kept in flash for the next power-up)
static DisplayMode displayMode = MODE_EFIS;
static DisplayMode lastFlightScreen = MODE_EFIS;
static bool inFlight = false;			// see updateInFlight() (UserInput.ino)

// The aircraft settings shared with the other displays (Speeds.ino): the
// groups' numbers (SETTINGS.md 7.2)
const uint8_t GROUP_ENGINE_SPEED = 1, GROUP_OIL_PRESSURE = 2, GROUP_CYLINDERS = 3, GROUP_ELECTRICAL = 4, GROUP_TIMING = 5, GROUP_LIMITS = 6, GROUP_VSPEEDS = 7,
	GROUP_UNITS = 8, GROUP_FUEL = 9, GROUP_CLOCK = 10, GROUP_OIL_TEMPERATURE = 12, GROUP_OILP_POINTS = 13, GROUP_OILT_POINTS = 14;
void canSend(uint16_t id, const uint8_t *data);
static int displayNumber = 1;				// which round display this is, 1 to ROUND_DISPLAYS (ScreenPage.ino)
static uint32_t sameNumberAt = 0;			// another display with this number was heard then (0: never)
static SettingsShare settingsShare(DEVICE_ROUND, canSend);
static AlarmAck alarmAck(DEVICE_ROUND);				// an alarm acknowledged here, for the other displays (EngineData.ino)
static LiveValues liveValues(DEVICE_ROUND);			// the pitch offset and the bugs as the other displays have them (Speeds.ino)
static EngineTimes engineTimes(DEVICE_ROUND, 60);	// the engine hours, oil change and flight time (kept every minute, EngineData.ino)
static Units units;							// what the engine pages show (EngineSettings.ino)
static Fuel fuel;							// the fuel senders in use
static float countAboveRpm = 500;			// the engine hours count from this RPM
static int oilChangeHours = 25;
static int localOffset = 0;					// local time less UTC, in minutes
static EngineSpeed engineSpeed;				// the RPM limits, gauge and sensors in use (EngineSettings.ino)
static OilPressure oilPressure;				// the oil limits, gauges and senders in use
static OilTemperature oilTemperature;
static Cylinders cylinders;					// the EGT and CHT limits and probes in use
static Electrical electrical;				// the volts, amps and manifold pressure limits and calibrations in use
static SenderCurve oilPCurve, oilTCurve;	// the points of custom senders

static int brightness = 100;				// of the backlight, 0 (off) to 100. Always 100 at power-up
// How this screen looks (ScreenPage.ino), kept in flash
enum SlipCue { SLIP_BOTH, SLIP_BALL, SLIP_TRAPEZOID };
static bool vspeedTagsShown = true, rateMarksShown = true;
static uint8_t slipCue = SLIP_BOTH;
// What is recorded (Settings.ino), kept in flash: nothing, the CAN bus on the
// card (CAN_LOGGER), or that with the IMU's raw data
enum RecordMode { RECORD_OFF, RECORD_ON, RECORD_RAW };
static volatile uint8_t recordMode = RECORD_OFF;

//----------------------------------------------------------------------------
// Rates worked out on the display (see updateTrends())
//----------------------------------------------------------------------------
static float airspeedTrend = 0.0;			// knots: the change in TREND_SECONDS at the present rate, 0 while it is too small to draw
static uint32_t lastTrendMicros = 0;		// time of the last frame

//----------------------------------------------------------------------------
// Colour tables for the sky and ground gradients, one entry per pixel of
// distance from the horizon. Entry 0 is the colour at the horizon, the last
// entry is the far colour. Filled in setup().
//
// Dithering: the display colours have only 32 levels of red and blue (64 of
// green), so a smooth gradient would show as wide flat bands. Instead each
// entry holds 16 versions of the colour, one for each pixel of a 4 x 4
// pattern (DITHER_PATTERN). Where the exact colour falls between two display
// colours, some pixels of the pattern get the lower one and some the upper
// one, in proportion, so from a normal viewing distance the eye sees the
// colour in between and the bands disappear.
//----------------------------------------------------------------------------
#define GRADIENT_STEPS	((int)(GRADIENT_DEGREES * PITCH_RATIO) + 1)
#define DITHER_CELLS	16		// 4 x 4 pattern
static uint16_t skyColours[GRADIENT_STEPS][DITHER_CELLS];
static uint16_t groundColours[GRADIENT_STEPS][DITHER_CELLS];

// The same colours darkened to 75%, used inside the bands behind the tapes
// (see TAPE_BAND_INNER_RADIUS). Drawing the bands with these while the sky is
// drawn is much faster than darkening the pixels afterwards.
static uint16_t skyColoursDark[GRADIENT_STEPS][DITHER_CELLS];
static uint16_t groundColoursDark[GRADIENT_STEPS][DITHER_CELLS];

// Declared here because the Arduino build cannot work out the declaration
// of a function that takes a two dimensional table
void fillGradientTable(uint16_t table[][DITHER_CELLS], uint32_t startColour, uint32_t endColour);

// The 4 x 4 ordered dither pattern (a Bayer matrix): the order in which the
// 16 pixels of each 4 x 4 block switch to the upper colour. The order is
// spread out so the switched pixels never bunch together.
static const uint8_t DITHER_PATTERN[4][4] = {
	{  0,  8,  2, 10 },
	{ 12,  4, 14,  6 },
	{  3, 11,  1,  9 },
	{ 15,  7, 13,  5 }
};

//----------------------------------------------------------------------------
// A small canvas for the airspeed pointer box. The box and its digits are
// drawn into it first, so digits that roll past the edge of their window are
// cut off cleanly, then it is copied onto the frame. Pixels left in the
// TRANSPARENT colour are not copied, so the sky shows round the box.
//----------------------------------------------------------------------------
#define SPEED_BOX_CANVAS_X	(SPEED_BOX_LEFT - SPEED_BOX_NOTCH)		// left edge on the screen
#define SPEED_BOX_CANVAS_Y	(CENTRE_Y - SPEED_ROLL_HALF)			// top edge on the screen
#define SPEED_BOX_CANVAS_W	(SPEED_BOX_RIGHT - SPEED_BOX_CANVAS_X + 1)
#define SPEED_BOX_CANVAS_H	(2 * SPEED_ROLL_HALF + 1)
#define TRANSPARENT			0xF81F		// magenta, never used on the display
static Arduino_Canvas *speedBoxCanvas = NULL;

// The same for the altitude pointer box
#define ALT_BOX_CANVAS_X	ALT_BOX_LEFT									// left edge on the screen
#define ALT_BOX_CANVAS_Y	(CENTRE_Y - ALT_ROLL_HALF)						// top edge on the screen
#define ALT_BOX_CANVAS_W	(ALT_BOX_RIGHT + ALT_BOX_NOTCH - ALT_BOX_LEFT + 1)
#define ALT_BOX_CANVAS_H	(2 * ALT_ROLL_HALF + 1)
static Arduino_Canvas *altBoxCanvas = NULL;

//----------------------------------------------------------------------------
// Half width of each row of the round display, so the sky and ground are
// only drawn inside the visible circle. Filled in setup().
//----------------------------------------------------------------------------
static int16_t rowHalfWidth[SCREEN_SIZE];

//----------------------------------------------------------------------------
// Frame rate measurement (DEBUG only)
//----------------------------------------------------------------------------
static uint32_t frameCount = 0;
static uint32_t frameTimeStamp = 0;
static uint32_t skyMicros = 0;			// time spent drawing the sky and ground
static uint32_t waitMicros = 0;			// time spent waiting for the other buffer to be free
static uint32_t speedTapeMicros = 0;	// time spent drawing the airspeed tape
static uint32_t altTapeMicros = 0;		// time spent drawing the altitude tape and its boxes
static uint32_t headingMicros = 0;		// time spent drawing the heading tape and the slip ball
static uint32_t ladderMicros = 0;		// time spent drawing the pitch ladder
static uint32_t lastFrameMicros = 0;	// when the last frame started
static uint32_t longestFrameMicros = 0;	// the longest frame since the last print
static uint32_t lastPrintMicros = 0;	// how long the last print took (to find pauses)

/*****************************************************************************
 * Setup Code
 *****************************************************************************/
void setup() {
	// Room for the CAN frames from the Mac (SERIAL_CAN_BRIDGE): about 75
	// lines of 21 characters a second, read once a frame
	Serial.setRxBufferSize(2048);
	Serial.begin(115200);
	// Never wait to send serial output. With the board's own USB serial
	// (Hardware CDC mode), a print waits for the Mac to collect the text, and
	// when no program on the Mac has the port open that froze the display for
	// 2 seconds at every print. Now the text is just dropped instead.
	Serial.setTxTimeoutMs(0);
	delay(500);
	Serial.println("BackupEFIS " VERSION);

	//------------------------------------------------------------------------
	// Start the display (see setupDisplay() below), then turn the backlight on
	//------------------------------------------------------------------------
	if (!setupDisplay()) {
		Serial.println("Display failed to start");
	}
#ifndef BOARD_WAVESHARE_2_8C
	expander->pinMode(PCA_TFT_BACKLIGHT, OUTPUT);
#endif
	setBrightness(100);

	//------------------------------------------------------------------------
	// Prepare the tables used when drawing every frame
	//------------------------------------------------------------------------
	fillGradientTable(skyColours, SKY_HORIZON_COLOUR, SKY_FAR_COLOUR);
	fillGradientTable(groundColours, GROUND_HORIZON_COLOUR, GROUND_FAR_COLOUR);
	fillGradientTable(skyColoursDark, darkenColour(SKY_HORIZON_COLOUR), darkenColour(SKY_FAR_COLOUR));
	fillGradientTable(groundColoursDark, darkenColour(GROUND_HORIZON_COLOUR), darkenColour(GROUND_FAR_COLOUR));

	for (int y = 0; y < SCREEN_SIZE; y++) {
		float dy = y + 0.5 - CENTRE_Y;
		rowHalfWidth[y] = (int16_t)sqrtf(SCREEN_RADIUS * SCREEN_RADIUS - dy * dy);
	}

	// The small canvas for the airspeed pointer box (it makes its own buffer)
	speedBoxCanvas = new Arduino_Canvas(SPEED_BOX_CANVAS_W, SPEED_BOX_CANVAS_H, nullptr);
	speedBoxCanvas->begin(GFX_SKIP_OUTPUT_BEGIN);
	altBoxCanvas = new Arduino_Canvas(ALT_BOX_CANVAS_W, ALT_BOX_CANVAS_H, nullptr);
	altBoxCanvas->begin(GFX_SKIP_OUTPUT_BEGIN);

	// The pitch offset, as it was last set
	preferences.begin("BackupEFIS", false);
	pitchOffset = constrain(preferences.getFloat("pitchOffset", 0.0), -PITCH_OFFSET_MAX, PITCH_OFFSET_MAX);
	timeIsLocal = timeIsLocalSaved = preferences.getBool("timeLocal", false);
	liveValues.load(lroundf(pitchOffset * 10), preferences.getUChar("pitchNumber", 0));
	// The display mode shown last, and the engine hours (EngineData.ino)
	displayMode = (DisplayMode)preferences.getUChar("displayMode", MODE_EFIS);
	if (!isFlightScreen(displayMode)) displayMode = MODE_EFIS;
	lastFlightScreen = displayMode;
	recordMode = min((int)preferences.getUChar("recordMode", RECORD_OFF), (int)RECORD_RAW);
	loadScreenSettings();		// how the screen looks, and which way up (ScreenPage.ino)
	loadEngineTimers();
	compassSetup();				// the compass calibration page (CompassCal.ino)
	// The aircraft speeds and engine settings saved in the flash, if any (Speeds.ino)
	loadSpeeds();

#ifndef SERIAL_CAN_BRIDGE
	canSetup();					// the CAN controller (CanInput.ino)
#endif
#ifdef CAN_LOGGER
	logSetup();					// record the CAN bus on the card (CanLogger.ino)
#endif

	// The pitch ladder labels, drawn once with their outlines (see
	// preparePitchLabels()), and the shaded slip ball
	preparePitchLabels();
	prepareShadedBall();
	prepareHsiLabels();			// and the HSI's compass labels (HsiPage.ino)

	//------------------------------------------------------------------------
	// The encoder. The display is started, so the I2C bus can slow down to
	// the encoder's speed (the I/O expander is now only used for the
	// backlight), with a timeout so the encoder can never stop the display.
	//------------------------------------------------------------------------
	Wire.setClock(I2C_SPEED);
	Wire.setTimeOut(I2C_TIMEOUT_MS);
	encoderFound = encoder.begin(ENCODER_I2C_ADDRESS);
	if (encoderFound) {
		encoder.pinMode(SEESAW_SWITCH_PIN, INPUT_PULLUP);
		encoder.getEncoderDelta();			// forget turns made before now
		Serial.printf("Encoder found, seesaw version %lu\n", (unsigned long)(encoder.getVersion() >> 16));
	} else {
		Serial.println("Encoder not found");
	}

#ifdef MEMORY_SPEED_TEST
	memorySpeedTest();
#endif
#ifdef SKY_CHECK_TEST
	skyCheckTest();
#endif

	frameTimeStamp = millis();

	// From here on a loop that hangs for 5 s restarts the display, so that it
	// cannot go on showing an old picture (the core resets this watchdog after
	// every loop(); the time is in its settings, CONFIG_ESP_TASK_WDT_TIMEOUT_S)
	enableLoopWDT();
}

/*****************************************************************************
 * Main Loop
 *****************************************************************************/
void loop() {

#ifdef DEBUG
	// Time from the start of the last frame to the start of this one, to
	// find pauses
	uint32_t now = micros();
	if (lastFrameMicros != 0 && now - lastFrameMicros > longestFrameMicros) {
		longestFrameMicros = now - lastFrameMicros;
	}
	lastFrameMicros = now;
#endif

#ifndef SERIAL_CAN_BRIDGE
	readCanFrames();			// the CAN bus (CanInput.ino)
#endif
#if defined(SERIAL_CAN_BRIDGE) || defined(DEBUG)
	readSerialLines();			// with DEBUG, commands from the Mac; with SERIAL_CAN_BRIDGE, its CAN frames
#endif
#ifdef SIMULATE
	simulateData();				// (after the frames, so the simulation wins)
#endif
	updateValidity();
	updateStatus();
	updateTrends();
	updateInFlight();
	readKnob();
	askForExtraData();			// from the IMU, for the compass page and the recording (CompassCal.ino)
	qnhService();
	speedsService();			// the settings shared with the other displays (Speeds.ino)
	liveService();				// the pitch offset and the bugs shared with them (Speeds.ino)
	updateAltitudeAlert();
	savePitchOffset();
	saveTimeChoice();
	timesService();				// the engine hours shared with them (EngineData.ino)
	updateWind();				// for the HSI (HsiPage.ino)
	updateEngine();				// in both modes: the EFIS shows ENGINE for an engine alert

	if (displayMode == MODE_ENGINE) {
		drawEnginePage();			// the engine pages instead (EngineDisplay.ino)
	} else if (displayMode == MODE_HSI) {
		drawHsiPage();				// (HsiPage.ino)
	} else if (displayMode == MODE_COMPASS) {
		drawCompassPage();			// the compass calibration page (CompassCal.ino)
	} else if (displayMode == MODE_SETTINGS) {
		drawSettings();				// (Settings.ino)
	} else if (displayMode == MODE_INFORMATION) {
		drawInformation();
	} else if (displayMode == MODE_LIMITS || displayMode == MODE_VSPEEDS) {
		drawSpeedsPage();			// (SpeedsPage.ino)
	} else if (displayMode == MODE_SCREEN) {
		drawScreenPage();			// (ScreenPage.ino)
	} else if (displayMode == MODE_ENGINE_MENU) {
		drawEngineMenu();			// (EngineSettings.ino)
	} else if (displayMode == MODE_SET_HOURS) {
		drawSetHours();
	} else if (onSettingPage()) {
		drawSettingPage();
	} else {
		drawEfis();
	}
	drawSpeedsNotice();			// new speeds from another display (Speeds.ino)
	drawHoldMessage();			// over everything, on every screen (UserInput.ino)
	drawTopMark();

	// Show the finished picture, and wait until the other buffer is free
	// to draw the next frame into
	uint32_t startMicros = micros();
	swapBuffers();
	waitMicros += micros() - startMicros;

#ifdef DEBUG
	printFrameRate();
#endif
}

/*****************************************************************************
 * Draw the EFIS into the canvas, back to front
 *****************************************************************************/
void drawEfis() {
	uint32_t startMicros = micros();
	if (valid.attitude) {
#if SKY_STYLE == SKY_STYLE_FLAT
		drawFlatSkyAndGround();
		darkenTapeBands();			// the shaded styles draw the bands darker as they go
#else
		drawSkyAndGround();
#endif
	} else {
		// Attitude failed: no sky or ground (never a frozen horizon, as the
		// Pi EFIS and the GI 275), just black
		canvas->fillScreen(rgb565(OUTLINE_COLOUR));
	}
	skyMicros += micros() - startMicros;
	startMicros = micros();
	if (valid.attitude) {
		drawPitchLadder();
	}
	ladderMicros += micros() - startMicros;
	if (valid.attitude) {
		drawBankArc();
		drawRollPointer();
		if (valid.slip && slipCue != SLIP_BALL) {
			drawSlipSkid();
		}
		drawAircraftSymbol();
	} else if (aligning) {
		// The IMU is starting: ALIGNING in amber, without an X (not a failure)
		drawFlagLabel(PITCH_CLIP_LEFT, PITCH_CLIP_TOP, PITCH_CLIP_RIGHT - PITCH_CLIP_LEFT + 1,
			PITCH_CLIP_BOTTOM - PITCH_CLIP_TOP + 1, "ALIGNING", CAUTION_COLOUR);
	} else {
		// A red X over the attitude area, between the tapes (drawn before the
		// tapes and boxes, which go over its ends)
		drawFailureFlag(PITCH_CLIP_LEFT, PITCH_CLIP_TOP, PITCH_CLIP_RIGHT - PITCH_CLIP_LEFT + 1,
			PITCH_CLIP_BOTTOM - PITCH_CLIP_TOP + 1, "ATT");
	}

	startMicros = micros();
	drawAirspeedTape();
	speedTapeMicros += micros() - startMicros;

	startMicros = micros();
	drawAltitudeTape();
	drawVerticalSpeedBox();
	drawQnhBox();
	drawBugBoxes();
	drawFields();
	altTapeMicros += micros() - startMicros;

	startMicros = micros();
	drawHeadingTape();
	if (valid.slip && slipCue != SLIP_TRAPEZOID) {
		drawSlipBall();
	}
	drawGpsFix();
	drawBrightness();
	drawAnnunciations();		// on top of everything
	headingMicros += micros() - startMicros;
}

#ifdef DEBUG
/*****************************************************************************
 * Print the frame rate once every 5 seconds
 *****************************************************************************/
void printFrameRate() {
	frameCount++;
	if (millis() - frameTimeStamp >= 5000) {
		// frames per second, and the average time per frame for the sky and
		// ground and for the swap (mostly waiting for the display), in ms
		// Also the longest frame, and how long the previous print took
		uint32_t printStart = micros();
		char canText[100] = "CAN from the Mac";
#ifndef SERIAL_CAN_BRIDGE
		canStatusText(canText, sizeof(canText));
#endif
		Serial.printf("%.1f frames per second, sky and ground %.1f ms, pitch ladder %.1f ms, airspeed tape %.1f ms, altitude tape %.1f ms, heading %.1f ms, swap and wait %.1f ms, longest frame %.1f ms, last print %.1f ms, %lu feed slips, encoder %s, %lu bad knob reads, %lu CAN frames, %s\n",
			frameCount * 1000.0 / (millis() - frameTimeStamp),
			skyMicros / 1000.0 / frameCount, ladderMicros / 1000.0 / frameCount, speedTapeMicros / 1000.0 / frameCount,
			altTapeMicros / 1000.0 / frameCount, headingMicros / 1000.0 / frameCount,
			waitMicros / 1000.0 / frameCount, longestFrameMicros / 1000.0, lastPrintMicros / 1000.0, (unsigned long)feedSlips,
			encoderFound ? "found" : "not found", (unsigned long)knobBadReads, (unsigned long)canFrameCount, canText);
#ifdef CAN_LOGGER
		logStatusPrint();
#endif
		compassStatusPrint();
		lastPrintMicros = micros() - printStart;
		longestFrameMicros = 0;
		speedTapeMicros = 0;
		altTapeMicros = 0;
		ladderMicros = 0;
		headingMicros = 0;
		frameCount = 0;
		skyMicros = 0;
		waitMicros = 0;
		frameTimeStamp = millis();
	}
}
#endif

/*****************************************************************************
 * Display set up and triple buffering
 *****************************************************************************/
//----------------------------------------------------------------------------
// Called by the display driver (in an interrupt) when it has finished
// reading a whole picture buffer. Lets swapBuffers() carry on.
//----------------------------------------------------------------------------
static bool IRAM_ATTR onBufferFree(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *eventData, void *userData) {
	BaseType_t higherPriorityTaskWoken = pdFALSE;
	refreshCount++;
	xSemaphoreGiveFromISR(bufferFreeSemaphore, &higherPriorityTaskWoken);
	return higherPriorityTaskWoken == pdTRUE;
}

//----------------------------------------------------------------------------
// Called by the display driver (in an interrupt) to fill half of the bounce
// buffer, a few rows at a time, from the picture buffer: the copy the driver
// would make itself, or when turned over with the rows taken from the bottom
// of the picture up.
// A refresh starts at pos_px 0; the buffer handed over last is sent from
// then on (as the driver itself does).
//
// Then, as the driver does, it starts the cache reading the rows needed next
// from PSRAM, in the background while the drawing
// carries on. Without that each copy waited for PSRAM inside the interrupt,
// with the drawing stopped: the EFIS page fell from 26 to 20 frames a second.
//
// Which half: the rows decide, not the driver. The driver counts the halves
// sent and never sets the count back, so one interrupt missed (interrupts
// held up for about a millisecond) left it giving the wrong half from then
// on: the picture 10 rows out, with snow, because each half was filled while
// it was being sent. A refresh always starts from the first half, so the
// first rows belong in the first half, the next in the second, and so on. The
// driver's first two calls, at the start, are for the first and second half.
//----------------------------------------------------------------------------
static bool IRAM_ATTR fillBounceBuffer(esp_lcd_panel_handle_t panel, void *bounceBuffer, int pos_px, int len_bytes, void *userData) {
	if (pos_px == 0) {
		sendingBuffer = handedBuffer;
	}
	bool turned = displayTurnedOver;
	int row = pos_px / SCREEN_SIZE;
	int half = (row / BOUNCE_BUFFER_ROWS) & 1;
	if (bounceHalves[half] == NULL) {
		bounceHalves[half] = bounceBuffer;
	}
	static bool slipped = false;
	if ((bounceHalves[half] != bounceBuffer) != slipped) {
		slipped = !slipped;
		feedSlips = feedSlips + 1;
	}
	uint16_t *out = (uint16_t *)bounceHalves[half];
	int rows = len_bytes / (SCREEN_SIZE * 2);
	for (int i = 0; i < rows; i++) {
		if (sendingBuffer != NULL) {
			memcpy(out + i * SCREEN_SIZE, sendingBuffer + (turned ? SCREEN_SIZE - 1 - (row + i) : row + i) * SCREEN_SIZE, SCREEN_SIZE * 2);
		} else {
			memset(out + i * SCREEN_SIZE, 0, SCREEN_SIZE * 2);	// before the first picture
		}
	}

	// The rows needed next: the ones after these, or the start of the next
	// picture after the last row
	int nextRow = row + rows;
	uint16_t *next = sendingBuffer;
	if (nextRow >= SCREEN_SIZE) {
		nextRow = 0;
		next = handedBuffer;
	}
	if (next != NULL) {
		Cache_Start_DCache_Preload((uint32_t)(next + (turned ? SCREEN_SIZE - nextRow - rows : nextRow) * SCREEN_SIZE), rows * SCREEN_SIZE * 2, 0);
	}
	return false;
}

//----------------------------------------------------------------------------
// Turn the picture over, or back: the columns by the display itself, the rows
// as they are sent (fillBounceBuffer()). Both or neither: one without the
// other is a mirror picture. Returns false if the display could not be told.
//----------------------------------------------------------------------------
bool turnDisplayOver(bool over) {
	const uint8_t *operations = over ? upside_down_operations : right_way_up_operations;
#ifdef BOARD_WAVESHARE_2_8C
	if (!wsSendToPanel(operations, sizeof(upside_down_operations))) {
		Serial.println("Vertical flip: the display could not be told");
		return false;
	}
#else
	expander->batchOperation(operations, sizeof(upside_down_operations));
#endif
	displayTurnedOver = over;
	return true;
}

//----------------------------------------------------------------------------
// Start the display:
//    1. Send the display's own set up commands (the TL021WVC02 or TL028WVC01
//       list from the GFX library, PANEL_INIT_OPERATIONS) through the I/O expander, after a software reset.
//    2. Start the ESP32-S3 RGB output with three picture buffers and the
//       bounce buffer.
//    3. Make a canvas for each picture buffer and clear them to black (the
//       corners outside the circle are never drawn again).
// Returns false if something failed.
//----------------------------------------------------------------------------
bool setupDisplay() {
#ifdef BOARD_WAVESHARE_2_8C
	// 1. Reset the display and send its set up commands (WaveshareBoard.ino)
	if (!wsStartPanel()) {
		return false;
	}
#else
	// 1. The I2C bus to the I/O expander runs at 1 MHz (as in Adafruit's examples)
	Wire.setClock(1000000);
	if (!expander->begin()) {
		return false;
	}
	expander->sendCommand(0x01);		// software reset of the display
	delay(120);
	expander->batchOperation(PANEL_INIT_OPERATIONS, sizeof(PANEL_INIT_OPERATIONS));
#endif

	// 2. The RGB output. The pins are the Qualia's (see pins_arduino.h for
	// the board); the display takes 16 bits per pixel: 5 blue, 6 green, 5 red.
	esp_lcd_rgb_panel_config_t config = {};
	config.clk_src = LCD_CLK_SRC_DEFAULT;
	config.timings.pclk_hz = PIXEL_CLOCK_HZ;
	config.timings.h_res = SCREEN_SIZE;
	config.timings.v_res = SCREEN_SIZE;
#ifdef BOARD_WAVESHARE_2_8C
	config.timings.hsync_pulse_width = 8;				// Waveshare's demo
	config.timings.hsync_back_porch = 10;
	config.timings.hsync_front_porch = 50;
	config.timings.vsync_pulse_width = 2;
	config.timings.vsync_back_porch = 18;
	config.timings.vsync_front_porch = 8;
#else
	config.timings.hsync_pulse_width = 2;
	config.timings.hsync_back_porch = 44;
	config.timings.hsync_front_porch = 50;
	config.timings.vsync_pulse_width = 2;
	config.timings.vsync_back_porch = 18;
	config.timings.vsync_front_porch = 16;
#endif
	config.data_width = 16;
	config.bits_per_pixel = 16;
	config.num_fbs = 0;
	config.flags.no_fb = 1;								// the buffers are the sketch's (fillBounceBuffer())
	config.bounce_buffer_size_px = SCREEN_SIZE * BOUNCE_BUFFER_ROWS;
	config.sram_trans_align = 8;
	config.psram_trans_align = 64;
	config.disp_gpio_num = GPIO_NUM_NC;					// no display enable pin
#ifdef BOARD_WAVESHARE_2_8C
	config.hsync_gpio_num = 38;							// Waveshare's wiki and demo
	config.vsync_gpio_num = 39;
	config.de_gpio_num = 40;
	config.pclk_gpio_num = 41;
	const int dataPins[16] = {
		5, 45, 48, 47, 21,								// blue
		14, 13, 12, 11, 10, 9,							// green
		46, 3, 8, 18, 17 };								// red
#else
	config.hsync_gpio_num = TFT_HSYNC;
	config.vsync_gpio_num = TFT_VSYNC;
	config.de_gpio_num = TFT_DE;
	config.pclk_gpio_num = TFT_PCLK;
	const int dataPins[16] = {
		TFT_B1, TFT_B2, TFT_B3, TFT_B4, TFT_B5,
		TFT_G0, TFT_G1, TFT_G2, TFT_G3, TFT_G4, TFT_G5,
		TFT_R1, TFT_R2, TFT_R3, TFT_R4, TFT_R5 };
#endif
	for (int i = 0; i < 16; i++) {
		config.data_gpio_nums[i] = (gpio_num_t)dataPins[i];
	}

	if (esp_lcd_new_rgb_panel(&config, &panel) != ESP_OK) {
		return false;
	}

	// Ask to be told each time a picture buffer has been fully read
	bufferFreeSemaphore = xSemaphoreCreateBinary();
	esp_lcd_rgb_panel_event_callbacks_t callbacks = {};
	callbacks.on_frame_buf_complete = onBufferFree;
	callbacks.on_bounce_empty = fillBounceBuffer;
	esp_lcd_rgb_panel_register_event_callbacks(panel, &callbacks, NULL);

	esp_lcd_panel_reset(panel);
	esp_lcd_panel_init(panel);

	// 3. A canvas for each picture buffer, all cleared to black
	for (int i = 0; i < FRAME_BUFFERS; i++) {
		frameBuffers[i] = (uint16_t *)heap_caps_aligned_alloc(64, SCREEN_SIZE * SCREEN_SIZE * 2, MALLOC_CAP_SPIRAM);
		if (frameBuffers[i] == NULL) {
			return false;
		}
	}
	for (int i = 0; i < FRAME_BUFFERS; i++) {
		shownAfter[i] = 0;
		canvases[i] = new BufferCanvas(frameBuffers[i]);
		canvases[i]->begin(GFX_SKIP_OUTPUT_BEGIN);
		canvases[i]->fillScreen(rgb565(OUTLINE_COLOUR));	// black outside the circle
		esp_cache_msync(frameBuffers[i], SCREEN_SIZE * SCREEN_SIZE * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
	}

	// Draw into buffer 0 first
	drawIndex = 0;
	handedBuffer = frameBuffers[0];
	canvas = canvases[drawIndex];
	return true;
}

//----------------------------------------------------------------------------
// Hand the buffer that has just been drawn to the display, then move on to
// the next of the three. The display switches to a buffer at the end of a
// refresh (if a newer one is handed over first, it switches to that one). A
// buffer is free to draw into again once the display has finished a refresh
// after the next buffer was handed over: from then on it can only be
// showing that one or a later one. Drawing a frame takes longer than a
// refresh, so this normally does not wait at all.
//----------------------------------------------------------------------------
void swapBuffers() {
	uint16_t *finished = frameBuffers[drawIndex];

	// The drawing may still be partly in the CPU cache: write it out to PSRAM
	// so the display sees all of it
	esp_cache_msync(finished, SCREEN_SIZE * SCREEN_SIZE * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);

	// Hand it over. Because the buffer is one of the driver's own, it is
	// switched to, not copied. The count is read after, so a refresh that
	// ends in between only makes the wait below one refresh longer.
	handedBuffer = finished;							// sent from the next refresh (fillBounceBuffer())
	shownAfter[drawIndex] = refreshCount;

	// The next buffer, once the display has moved past it (it was handed
	// over two frames ago; the one handed over after it must have been
	// reached)
	drawIndex = (drawIndex + 1) % FRAME_BUFFERS;
	int newer = (drawIndex + 1) % FRAME_BUFFERS;
	uint32_t waitStart = millis();
	while (refreshCount == shownAfter[newer] && millis() - waitStart < 100) {
		xSemaphoreTake(bufferFreeSemaphore, pdMS_TO_TICKS(10));
	}
	canvas = canvases[drawIndex];
}

/*****************************************************************************
 * Work out the rates the trend vectors need, once a frame
 *
 * The airspeed rate (acceleration) is not sent on the CAN bus, so it is
 * worked out here, the Pi EFIS's way (airspeedRibbon.mjs updateTrend()): the
 * airspeed is smoothed and then its rate is smoothed again, each over about
 * AIRSPEED_SMOOTHING seconds, so pitot noise does not make it jump. It starts
 * again from no trend without a good airspeed, on the first frame and after a
 * long gap. The altitude trend uses the vertical speed directly.
 *****************************************************************************/
void updateTrends() {
	static bool started = false;
	static float smoothAirspeed = 0, airspeedRate = 0;		// knots, knots per second
	uint32_t now = micros();
	float seconds = (now - lastTrendMicros) / 1000000.0f;
	lastTrendMicros = now;
	if (!valid.airspeed || !started || seconds <= 0 || seconds > AIRSPEED_TREND_GAP) {
		started = valid.airspeed;
		smoothAirspeed = airspeed;
		airspeedRate = 0;
		airspeedTrend = 0;
		return;
	}
	// two low pass filters: each frame moves the smoothed value part of the
	// way towards the latest one
	float weight = seconds / ((float)AIRSPEED_SMOOTHING + seconds);
	float before = smoothAirspeed;
	smoothAirspeed += (airspeed - smoothAirspeed) * weight;
	airspeedRate += ((smoothAirspeed - before) / seconds - airspeedRate) * weight;
	airspeedTrend = airspeedRate * TREND_SECONDS;
	if (fabsf(airspeedTrend) < AIRSPEED_TREND_MIN) {
		airspeedTrend = 0;
	}
}

// (The knob is read by readKnob(), see UserInput.ino)

/*****************************************************************************
 * Altitude alerting (as the Pi EFIS's selectedAltitudeDisplay.mjs, G5
 * 2.1.3.2, GI 275 2.2): the selected altitude's value flashes for 5 s on
 * coming within 1000 ft of the altitude bug, and again within 200 ft (it is
 * captured). After that, leaving the +/-200 ft band turns the value amber and
 * it flashes for 5 s; it stays amber until back within the band (less 20 ft,
 * for the altimeter's noise). A new bug resets it: the stages already passed
 * at the current altitude do not flash.
 *****************************************************************************/
#define ALERT_FAR				1000	// feet: coming within this of the bug, the value flashes
#define ALERT_BAND				200		// feet: within this, flash again (captured); leaving it after, amber
#define ALERT_HYSTERESIS		20		// feet: back inside the band only within ALERT_BAND less this
#define ALERT_FLASH_MS			5000
#define ALERT_FLASH_PERIOD_MS	500		// one on/off cycle of the flash

enum AlertStage { ALERT_UNKNOWN, ALERT_STAGE_FAR, ALERT_STAGE_NEAR, ALERT_CAPTURED, ALERT_DEVIATED };
static AlertStage alertStage = ALERT_UNKNOWN;
static uint32_t alertFlashUntil = 0;		// millis()

// A new bug: start the alerter again
void resetAltitudeAlert() {
	alertStage = ALERT_UNKNOWN;
	alertFlashUntil = 0;
}

// Called once a frame
void updateAltitudeAlert() {
	if (!altitudeBugSet || !valid.altitude) {
		return;
	}
	uint32_t now = millis();
	float away = fabsf(altitude - altitudeBug);
	AlertStage before = alertStage;
	switch (alertStage) {
		case ALERT_UNKNOWN:
			// work out where we are, without flashing
			alertStage = (away <= ALERT_BAND) ? ALERT_CAPTURED : (away <= ALERT_FAR) ? ALERT_STAGE_NEAR : ALERT_STAGE_FAR;
			break;
		case ALERT_STAGE_FAR:
			if (away <= ALERT_FAR) {
				alertStage = (away <= ALERT_BAND) ? ALERT_CAPTURED : ALERT_STAGE_NEAR;
				alertFlashUntil = now + ALERT_FLASH_MS;
			}
			break;
		case ALERT_STAGE_NEAR:
			if (away <= ALERT_BAND) {
				alertStage = ALERT_CAPTURED;
				alertFlashUntil = now + ALERT_FLASH_MS;
			} else if (away > ALERT_FAR) {
				alertStage = ALERT_STAGE_FAR;		// moved away again: the 1000 ft flash comes again
			}
			break;
		case ALERT_CAPTURED:
			if (away > ALERT_BAND) {
				alertStage = ALERT_DEVIATED;
				alertFlashUntil = now + ALERT_FLASH_MS;
			}
			break;
		case ALERT_DEVIATED:
			if (away <= ALERT_BAND - ALERT_HYSTERESIS) {
				alertStage = ALERT_CAPTURED;
				alertFlashUntil = 0;
			}
			break;
	}
#ifdef DEBUG
	if (alertStage != before) {
		Serial.printf("%.1f s: altitude alert stage %d (altitude %.0f, bug %.0f)\n", now / 1000.0, (int)alertStage, altitude, altitudeBug);
	}
#endif
}

// True while the altitude alert has the value in the "off" half of its flash
bool altitudeAlertFlashedOff() {
	uint32_t now = millis();
	return (int32_t)(alertFlashUntil - now) > 0 && (now % ALERT_FLASH_PERIOD_MS) >= ALERT_FLASH_PERIOD_MS / 2;
}

// A good fix, for the simulation
void simulateGpsStatus() {
	gpsFixQuality = 2;
	gpsFix3d = 3;
	gpsSatellites = 11;
	gpsHdop = 0.9;
	gpsVdop = 1.3;
	gpsDeclination = -10;
	timeGpsStatus = stampFor(true);
}

/*****************************************************************************
 * Simulated flight data
 * Slow, smooth movements so the display can be checked without the CAN bus.
 * The periods are different so the combinations keep changing.
 *****************************************************************************/
void simulateData() {
#ifdef STRIP_WIDEST_TEST
	// After the rest of the simulation (below), the information strip's
	// values are set to their widest, so the spacing can be checked
	simulateMotion();
	oat = -15.0;
	utcHour = 23;
	utcMinute = 59;
	groundSpeed = 999.0;
	track = 359.0;
	gpsAltitude = 9999.0;
}

void simulateMotion() {
#endif
#ifdef STATIC_TEST
	// Everything still, at values the bugs can be set to exactly (the bugs
	// start on them): 90 knots, 3500 feet, heading 330
	pitch = 2.0;
	roll = 0.0;
	slip = 0.0;
	airspeed = 90.0;
	altitude = 3500.0;
	verticalSpeed = 0.0;
	qnhIsSet = true;						// the QNH is left to the knob
	oat = 12.0;
	groundSpeed = 90.0;
	gpsAltitude = 3500.0;
	staticPressure = standardPressure(altitude);
	trueAirspeed = simulatedTrueAirspeed();
	simulateGpsStatus();
	utcHour = 14;
	utcMinute = 32;
	heading = 330.0;
	track = 330.0;
	return;
#endif

	float seconds = millis() / 1000.0;

	roll = 25.0 * sinf(2 * PI * seconds / 14.0);	// +/- 25 degrees, every 14 s
	pitch = 6.0 * sinf(2 * PI * seconds / 9.0);		// +/- 6 degrees, every 9 s
	slip = 9.0 * sinf(2 * PI * seconds / 5.0);		// +/- 9 degrees, every 5 s
	// 25 to 175 knots every 2 minutes: passes through all the colours and above
	// Vne, accelerating at up to about 4 knots a second
	airspeed = 100.0 + 75.0 * sinf(2 * PI * seconds / 120.0);

	// Altitude 3050 to 3850 feet every 150 s: up to about 1000 feet per
	// minute. The vertical speed is the rate of change of that altitude.
	const float altitudeSwing = 400.0;		// feet either side of the middle
	const float altitudePeriod = 150.0;		// seconds
	altitude = 3450.0 + altitudeSwing * sinf(2 * PI * seconds / altitudePeriod);
	verticalSpeed = altitudeSwing * (2 * PI / altitudePeriod) * cosf(2 * PI * seconds / altitudePeriod) * 60.0;
	qnhIsSet = true;						// the QNH is left to the knob
	oat = 12.0 + 3.0 * sinf(2 * PI * seconds / 200.0);		// 9 to 15 degrees C, slowly
	groundSpeed = airspeed + 6.0;							// a little tailwind
	gpsAltitude = altitude + 60.0;							// GPS altitude a little above the altimeter
	staticPressure = standardPressure(altitude);			// as the AIR module would measure it
	trueAirspeed = simulatedTrueAirspeed();
	simulateGpsStatus();
#ifdef GSL_5_DIGIT_TEST
	gpsAltitude = 12500.0;
#endif
	long clockMinutes = 14 * 60 + 32 + (long)(seconds / 60);	// the time, starting at 14:32
	utcHour = (clockMinutes / 60) % 24;
	utcMinute = clockMinutes % 60;

	// Heading turns slowly all the way round, 3 degrees a second
	heading = fmodf(300.0 + seconds * 3.0, 360.0);

	// The GPS track drifts a few degrees either side of the heading, as it
	// does with a crosswind
	track = fmodf(heading + 6.0 * sinf(2 * PI * seconds / 45.0) + 360.0, 360.0);
}

/*****************************************************************************
 * Helper functions
 *****************************************************************************/
//----------------------------------------------------------------------------
// Convert a 0xRRGGBB colour to the display's 16 bit RGB565 colour
//----------------------------------------------------------------------------
uint16_t rgb565(uint32_t colour) {
	uint8_t red = (colour >> 16) & 0xFF;
	uint8_t green = (colour >> 8) & 0xFF;
	uint8_t blue = colour & 0xFF;
	return ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3);
}

//----------------------------------------------------------------------------
// Reduce one colour channel (0.0 to 255.0) to the number of levels the
// display has (bits = 5 for red and blue, 6 for green), for one cell of the
// dither pattern. The fraction left over decides whether this cell gets the
// level below or the level above: cell 0 switches up first, cell 15 last.
//----------------------------------------------------------------------------
int ditherChannel(float value, int bits, int cell) {
	int maxLevel = (1 << bits) - 1;
	float scaled = value * maxLevel / 255.0;		// e.g. 0.0 to 31.0
	int level = (int)scaled;						// the level below
	float fraction = scaled - level;				// how far towards the level above
	float threshold = (cell + 0.5) / DITHER_CELLS;
	if (fraction > threshold && level < maxLevel) {
		level++;
	}
	return level;
}

//----------------------------------------------------------------------------
// Fill a gradient table from startColour (at the horizon) to endColour,
// with the 16 dithered versions of every entry (see DITHER_PATTERN).
// The change eases off towards the end so the gradient blends into the far
// colour with no visible edge (the same easing as the Pi EFIS).
//----------------------------------------------------------------------------
void fillGradientTable(uint16_t table[][DITHER_CELLS], uint32_t startColour, uint32_t endColour) {
	for (int i = 0; i < GRADIENT_STEPS; i++) {
		float t = (float)i / (GRADIENT_STEPS - 1);
		float k = 1 - (1 - t) * (1 - t);		// ease out

		// The exact colour at this distance, kept as fractions (not rounded)
		float red = ((startColour >> 16) & 0xFF) + ((float)((endColour >> 16) & 0xFF) - ((startColour >> 16) & 0xFF)) * k;
		float green = ((startColour >> 8) & 0xFF) + ((float)((endColour >> 8) & 0xFF) - ((startColour >> 8) & 0xFF)) * k;
		float blue = (startColour & 0xFF) + ((float)(endColour & 0xFF) - (startColour & 0xFF)) * k;

		// One display colour for each cell of the dither pattern
		for (int cell = 0; cell < DITHER_CELLS; cell++) {
			int r = ditherChannel(red, 5, cell);
			int g = ditherChannel(green, 6, cell);
			int b = ditherChannel(blue, 5, cell);
			table[i][cell] = (r << 11) | (g << 5) | b;
		}
	}
}

//----------------------------------------------------------------------------
// Turn a point that is given relative to the centre of the display with the
// wings level, into a screen position with the current roll.
// (x, y) in: the point with wings level, relative to the centre
// (sx, sy) out: the point on the screen
//----------------------------------------------------------------------------
void rollToScreen(float x, float y, int16_t &sx, int16_t &sy) {
	float angle = roll * DEG_TO_RAD;
	float c = cosf(angle);
	float s = sinf(angle);
	sx = (int16_t)lroundf(CENTRE_X + x * c - y * s);
	sy = (int16_t)lroundf(CENTRE_Y + x * s + y * c);
}

//----------------------------------------------------------------------------
// Draw a line 2 pixels wide (the GFX library only draws 1 pixel lines).
// The second line is drawn one pixel to the side, across the line.
//----------------------------------------------------------------------------
void drawWideLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t colour) {
	canvas->drawLine(x0, y0, x1, y1, colour);
	if (abs(x1 - x0) > abs(y1 - y0)) {
		canvas->drawLine(x0, y0 + 1, x1, y1 + 1, colour);	// mostly across: second line below
	} else {
		canvas->drawLine(x0 + 1, y0, x1 + 1, y1, colour);	// mostly up and down: second line to the right
	}
}

/*****************************************************************************
 * Draw the sky and ground with the white horizon line
 *
 * Every pixel inside the circle is coloured by its distance from the horizon,
 * measured across the horizon (so the gradient turns with the roll). Working
 * along a row the distance changes by the same amount for every pixel, so it
 * is kept in fixed point (1/256 pixel) and just added to, which is fast.
 *****************************************************************************/
//----------------------------------------------------------------------------
// Fill the pixels of one row from x0 up to (not including) x1 with the sky,
// ground or horizon line colour, carrying on along the row: pixel and
// distance are left where the next span starts.
//
// Speed (1.0.123): the span is cut into runs where one kind of colour holds:
// far sky (past the end of the gradient), sky gradient, horizon line, ground
// gradient, far ground. The distance changes by the same step each pixel, so
// where each run ends is worked out before it (skyRunLength()), and the loop
// for each run has no tests at all. (Before, every pixel tested which kind it
// was: 27 ms a frame for the sky and ground.) The pixels are the same.
//
// DARK picks the darkened colour tables (the bands behind the tapes). It is
// fixed when the program is built (a template), so each version of the loop
// is as simple as possible. The pointer and the distance are copied into
// local variables for the loop so the compiler can keep them in registers.
// This is the busiest code in the program (it runs for every pixel of the
// circle every frame), so it is built optimised for speed (O2) rather than
// for size as the rest of the program.
//----------------------------------------------------------------------------
// (The #pragma lines ask for speed for these functions only. The Arduino build
// cannot read the other way of asking, an __attribute__ on the function.)
#pragma GCC push_options
#pragma GCC optimize ("O2")

// The kinds of run, by the distance d (1/256 pixel; whole pixels w = d >> 8):
//    far sky       w <= -(GRADIENT_STEPS - 1)    d < SKY_FAR_END
//    sky gradient  -(GRADIENT_STEPS - 2) .. -2   SKY_FAR_END <= d < -256
//    horizon line  -1, 0                         -256 <= d < 256
//    ground        1 .. GRADIENT_STEPS - 2       256 <= d < GROUND_FAR_START
//    far ground    w >= GRADIENT_STEPS - 1       d >= GROUND_FAR_START
#define SKY_FAR_END			(-(GRADIENT_STEPS - 2) * 256)
#define GROUND_FAR_START	((GRADIENT_STEPS - 1) * 256)
#define NO_LIMIT			INT32_MIN		// a run with no end on that side

// How many pixels from here (at most left) keep low <= d < high
static inline int skyRunLength(int32_t d, int32_t step, int32_t low, int32_t high, int left) {
	int32_t n;
	if (step > 0) {
		if (high == NO_LIMIT) return left;
		n = (high - d + step - 1) / step;			// first k with d + k * step >= high
	} else if (step < 0) {
		if (low == NO_LIMIT) return left;
		n = (d - low) / -step + 1;					// first k with d + k * step < low
	} else {
		return left;
	}
	return n < left ? (int)n : left;
}

template <bool DARK>
inline void fillSkySpan(uint16_t *&pixel, int32_t &distance, int32_t stepPerPixel,
		int x0, int x1, const uint8_t *ditherRow, uint16_t lineColour) {
	uint16_t (*sky)[DITHER_CELLS] = DARK ? skyColoursDark : skyColours;
	uint16_t (*ground)[DITHER_CELLS] = DARK ? groundColoursDark : groundColours;
	const uint16_t *skyFar = sky[GRADIENT_STEPS - 1];
	const uint16_t *groundFar = ground[GRADIENT_STEPS - 1];
	uint16_t *p = pixel;
	int32_t d = distance;
	const int32_t step = stepPerPixel;
	int x = x0;
	while (x < x1) {
		int left = x1 - x, n;
		if (d < SKY_FAR_END) {
			n = skyRunLength(d, step, NO_LIMIT, SKY_FAR_END, left);
			for (int end = x + n; x < end; x++) {
				*p++ = skyFar[ditherRow[x & 3]];
			}
		} else if (d < -256) {
			n = skyRunLength(d, step, SKY_FAR_END, -256, left);
			for (int end = x + n; x < end; x++) {
				*p++ = sky[-(d >> 8)][ditherRow[x & 3]];
				d += step;
			}
			continue;								// d is already moved on
		} else if (d < 256) {
			n = skyRunLength(d, step, -256, 256, left);
			for (int end = x + n; x < end; x++) {
				*p++ = lineColour;
			}
		} else if (d < GROUND_FAR_START) {
			n = skyRunLength(d, step, 256, GROUND_FAR_START, left);
			for (int end = x + n; x < end; x++) {
				*p++ = ground[d >> 8][ditherRow[x & 3]];
				d += step;
			}
			continue;
		} else {
			n = skyRunLength(d, step, GROUND_FAR_START, NO_LIMIT, left);
			for (int end = x + n; x < end; x++) {
				*p++ = groundFar[ditherRow[x & 3]];
			}
		}
		d += step * n;								// the runs of one colour: move d on in one go
	}
	pixel = p;
	distance = d;
}
#pragma GCC pop_options

void drawSkyAndGround() {
	uint16_t *frame = canvas->getFramebuffer();

	float angle = roll * DEG_TO_RAD;
	float c = cosf(angle);
	float s = sinf(angle);

	// How far the horizon is below the centre (wings level), in pixels.
	// Nose up moves the horizon down.
	float horizonOffset = pitch * PITCH_RATIO;

	uint16_t lineColour = rgb565(LINE_COLOUR);
	uint16_t darkLineColour = rgb565(darkenColour(LINE_COLOUR));	// the horizon line in the bands

	// step in distance for one pixel to the right, in 1/256 pixel
	int32_t stepPerPixel = (int32_t)lroundf(-s * 256);

	for (int y = 0; y < SCREEN_SIZE; y++) {
		int halfWidth = rowHalfWidth[y];
		int xStart = CENTRE_X - halfWidth;
		int xEnd = CENTRE_X + halfWidth;
		float dy = y - CENTRE_Y;

		// Distance below the horizon of the first pixel in the row, in 1/256
		// pixel. Positive is ground, negative is sky.
		float dx = xStart - CENTRE_X;
		int32_t distance = (int32_t)lroundf((-dx * s + dy * c - horizonOffset) * 256);

		// the row of the dither pattern for this row of the display
		const uint8_t *ditherRow = DITHER_PATTERN[y & 3];

		uint16_t *pixel = frame + y * SCREEN_SIZE + xStart;

		if (y >= TAPE_BAND_TOP && y <= TAPE_BAND_BOTTOM) {
			// This row crosses the bands behind the tapes: darker colours from
			// the edge of the circle in to the inner arc, on both sides
			int inner = 0;
			if (fabsf(dy) < TAPE_BAND_INNER_RADIUS) {
				inner = (int)sqrtf(TAPE_BAND_INNER_RADIUS * TAPE_BAND_INNER_RADIUS - dy * dy);
			}
			inner = max(inner, CENTRE_X - TAPE_BAND_CUT_X);		// the vertical cut
			fillSkySpan<true>(pixel, distance, stepPerPixel, xStart, CENTRE_X - inner, ditherRow, darkLineColour);
			fillSkySpan<false>(pixel, distance, stepPerPixel, CENTRE_X - inner, CENTRE_X + inner, ditherRow, lineColour);
			fillSkySpan<true>(pixel, distance, stepPerPixel, CENTRE_X + inner, xEnd, ditherRow, darkLineColour);
		} else if (y >= STRIP_TOP && y < HDG_TAPE_BOTTOM) {
			// The information strip and the band behind the heading tape: the
			// whole row darker (the strip's box is drawn over it later)
			fillSkySpan<true>(pixel, distance, stepPerPixel, xStart, xEnd, ditherRow, darkLineColour);
		} else {
			fillSkySpan<false>(pixel, distance, stepPerPixel, xStart, xEnd, ditherRow, lineColour);
		}
	}
}

/*****************************************************************************
 * Draw flat sky and ground with the white horizon line (SKY_STYLE_FLAT)
 *
 * Each row of the circle is split where the horizon crosses it: sky on one
 * side, ground on the other. The two parts are filled as whole runs of
 * pixels, which is much faster than choosing a colour for every pixel.
 * The horizon line is then drawn over the top.
 *****************************************************************************/
void drawFlatSkyAndGround() {
	uint16_t *frame = canvas->getFramebuffer();

	float angle = roll * DEG_TO_RAD;
	float c = cosf(angle);
	float s = sinf(angle);
	float horizonOffset = pitch * PITCH_RATIO;	// nose up moves the horizon down

	uint16_t skyColour = rgb565(SKY_HORIZON_COLOUR);
	uint16_t groundColour = rgb565(GROUND_HORIZON_COLOUR);

	for (int y = 0; y < SCREEN_SIZE; y++) {
		int halfWidth = rowHalfWidth[y];
		int xStart = CENTRE_X - halfWidth;
		int xEnd = CENTRE_X + halfWidth;
		float dy = y - CENTRE_Y;

		// A pixel is ground when its distance below the horizon is positive:
		//    -dx * s + dy * c - horizonOffset > 0
		// Find the x where the distance is zero (where the horizon crosses
		// this row) and which side of it is ground.
		int split;					// first pixel of the right hand part
		bool groundOnLeft;
		if (fabsf(s) < 0.0001) {
			// wings level: the whole row is sky or ground
			split = xEnd;
			groundOnLeft = (dy * c - horizonOffset > 0);
		} else {
			float crossX = CENTRE_X + (dy * c - horizonOffset) / s;
			split = constrain((int)lroundf(crossX), xStart, xEnd);
			groundOnLeft = (s > 0);		// distance falls to the right when s > 0
		}

		uint16_t leftColour = groundOnLeft ? groundColour : skyColour;
		uint16_t rightColour = groundOnLeft ? skyColour : groundColour;

		uint16_t *pixel = frame + y * SCREEN_SIZE + xStart;
		for (int x = xStart; x < split; x++) {
			*pixel++ = leftColour;
		}
		for (int x = split; x < xEnd; x++) {
			*pixel++ = rightColour;
		}
	}

	// The horizon line, 2 pixels wide, cut off at the edge of the circle
	// (so nothing is drawn in the black corners outside the circle)
	if (fabsf(horizonOffset) < SCREEN_RADIUS - 2) {
		float halfLength = sqrtf(SCREEN_RADIUS * SCREEN_RADIUS - horizonOffset * horizonOffset) - 2;
		int16_t x0, y0, x1, y1;
		rollToScreen(-halfLength, horizonOffset, x0, y0);
		rollToScreen(halfLength, horizonOffset, x1, y1);
		drawWideLine(x0, y0, x1, y1, rgb565(LINE_COLOUR));
	}
}

/*****************************************************************************
 * Draw the pitch ladder
 *
 * Marks every 10 degrees with labels on both sides, a shorter mark every 5
 * degrees in between, and short marks at 2.5 and 7.5 degrees between -10 and
 * +10 only (the same as the Pi EFIS). Only marks inside the pitch mask circle
 * are drawn.
 *****************************************************************************/
void drawPitchLadder() {
	uint16_t lineColour = rgb565(LINE_COLOUR);
	float horizonOffset = pitch * PITCH_RATIO;

	canvas->setFont(&FreeSans12pt7b);		// regular (not bold), as the Pi EFIS

	// Work in steps of 2.5 degrees (tenths of a degree avoid rounding errors)
	for (int tenths = -900; tenths <= 900; tenths += 25) {
		if (tenths == 0) {
			continue;					// the horizon line is drawn with the sky
		}
		int absTenths = abs(tenths);

		// half length of this mark, or 0 when there is no mark at this angle
		int halfLength = 0;
		if (absTenths % 100 == 0) {
			halfLength = PITCH_10_HALF;
		} else if (absTenths % 50 == 0) {
			halfLength = PITCH_5_HALF;
		} else if (absTenths < 100) {
			halfLength = PITCH_2_5_HALF;	// 2.5 and 7.5 near the horizon only
		}
		if (halfLength == 0) {
			continue;
		}

		// Height of the mark above the centre with wings level (marks for
		// nose up angles are above the horizon)
		float y = horizonOffset - tenths / 10.0 * PITCH_RATIO;

		// Skip marks that are so far from the centre that no part of them
		// (or of their labels) can be inside the clip rectangle
		if (fabsf(y) > (PITCH_CLIP_BOTTOM - CENTRE_Y) + PITCH_10_HALF + 60) {
			continue;
		}

		int16_t x0, y0, x1, y1;
		rollToScreen(-halfLength, y, x0, y0);
		rollToScreen(halfLength, y, x1, y1);
		drawClippedWideLine(x0, y0, x1, y1, lineColour);

		// Labels on both sides of the 10 degree marks: the pitch angle, so
		// minus below the horizon ("-10"), as the Pi EFIS. The left label
		// ends at the mark, the right label starts at it. The text is not
		// turned with the roll (the GFX library cannot rotate text), it is
		// moved to the turned position.
		if (halfLength == PITCH_10_HALF) {
			int16_t lx, ly;
			rollToScreen(-(halfLength + PITCH_LABEL_GAP), y, lx, ly);
			drawPitchLabel(tenths / 10, lx, ly, -1);
			rollToScreen(halfLength + PITCH_LABEL_GAP, y, lx, ly);
			drawPitchLabel(tenths / 10, lx, ly, 1);
		}
	}
}

/*****************************************************************************
 * Draw the bank arc
 *
 * The arc goes from 60 degrees left to 60 degrees right of the top, with
 * major marks at 30 and 60 degrees, minor marks at 10, 20 and 45 degrees and
 * a white triangle at zero, pointing at the arc from outside. Everything is
 * turned with the roll, so the roll pointer (which does not move) reads the
 * bank angle off the arc.
 *****************************************************************************/
void drawBankArc() {
	uint16_t lineColour = rgb565(LINE_COLOUR);
	int16_t x0, y0, x1, y1;

	// True for a screen point beside one of the tapes (see TAPE_AREA_TOP)
	auto inTapeArea = [](int16_t x, int16_t y) -> bool {
		return y > TAPE_AREA_TOP && (x < LEFT_TAPE_AREA || x > RIGHT_TAPE_AREA);
	};

	// The arc, as short lines every 2 degrees
	for (int degrees = -60; degrees < 60; degrees += 2) {
		float a0 = degrees * DEG_TO_RAD;
		float a1 = (degrees + 2) * DEG_TO_RAD;
		rollToScreen(BANK_ARC_RADIUS * sinf(a0), -BANK_ARC_RADIUS * cosf(a0), x0, y0);
		rollToScreen(BANK_ARC_RADIUS * sinf(a1), -BANK_ARC_RADIUS * cosf(a1), x1, y1);
		if (!inTapeArea(x0, y0) && !inTapeArea(x1, y1)) {
			drawWideLine(x0, y0, x1, y1, lineColour);
		}
	}

	// The tick marks, outwards from the arc
	const int tickAngles[] = { -60, -45, -30, -20, -10, 10, 20, 30, 45, 60 };
	for (int i = 0; i < 10; i++) {
		int degrees = tickAngles[i];
		bool major = (abs(degrees) == 30 || abs(degrees) == 60);
		float length = major ? MAJOR_TICK_LENGTH : MINOR_TICK_LENGTH;
		float a = degrees * DEG_TO_RAD;
		rollToScreen(BANK_ARC_RADIUS * sinf(a), -BANK_ARC_RADIUS * cosf(a), x0, y0);
		rollToScreen((BANK_ARC_RADIUS + length) * sinf(a), -(BANK_ARC_RADIUS + length) * cosf(a), x1, y1);
		if (inTapeArea(x0, y0) || inTapeArea(x1, y1)) {
			continue;
		}
		drawWideLine(x0, y0, x1, y1, lineColour);
		if (major) {
			// major marks are 3 pixels wide on the Pi EFIS
			canvas->drawLine(x0 - 1, y0, x1 - 1, y1, lineColour);
		}
	}

	// The standard rate turn marks (see STANDARD_RATE_HEIGHT)
	float tas = trueAirspeed;
	if (rateMarksShown && valid.trueAirspeed && tas >= STANDARD_RATE_MIN_TAS) {
		const float knotsToMetresPerSecond = 0.514444;
		const float gravity = 9.80665;
		float bank = atanf(tas * knotsToMetresPerSecond * 3.0 * DEG_TO_RAD / gravity);	// radians
		uint16_t green = rgb565(STANDARD_RATE_COLOUR);
		uint16_t black = rgb565(OUTLINE_COLOUR);
		for (int side = -1; side <= 1; side += 2) {
			float a = side * bank;
			float sa = sinf(a), ca = cosf(a);
			// a triangle with its point and base at these distances from the centre
			int16_t px, py, ax, ay, bx, by;
			auto place = [&](float point, float base, float half) {
				rollToScreen(point * sa, -point * ca, px, py);
				rollToScreen(base * sa + half * ca, -base * ca + half * sa, ax, ay);
				rollToScreen(base * sa - half * ca, -base * ca - half * sa, bx, by);
			};
			// the point on the arc, and the base's two corners outside it
			float outer = BANK_ARC_RADIUS + STANDARD_RATE_HEIGHT;
			place(BANK_ARC_RADIUS, outer, STANDARD_RATE_HALF);
			if (!inTapeArea(px, py) && !inTapeArea(ax, ay) && !inTapeArea(bx, by)) {
				// the black one, then the green 1 pixel inside it (as the roll pointer: an outline drawn over a filled
				// triangle does not meet its slanted sides, and leaves a fringe of dots)
				canvas->fillTriangle(px, py, ax, ay, bx, by, black);
				place(BANK_ARC_RADIUS + 2.2f, outer - 1, STANDARD_RATE_HALF - 1.6f);
				canvas->fillTriangle(px, py, ax, ay, bx, by, green);
			}
		}
	}

	// The zero triangle: point on the arc, base outside it
	int16_t tipX, tipY, leftX, leftY, rightX, rightY;
	rollToScreen(0, -BANK_ARC_RADIUS, tipX, tipY);
	rollToScreen(-ZERO_TRIANGLE_SIZE / 2, -BANK_ARC_RADIUS - ZERO_TRIANGLE_SIZE, leftX, leftY);
	rollToScreen(ZERO_TRIANGLE_SIZE / 2, -BANK_ARC_RADIUS - ZERO_TRIANGLE_SIZE, rightX, rightY);
	if (!inTapeArea(tipX, tipY)) {
		canvas->fillTriangle(tipX, tipY, leftX, leftY, rightX, rightY, lineColour);
	}
}

/*****************************************************************************
 * Draw the roll pointer
 * A yellow triangle with a black outline. It does not move: its point
 * touches the arc at the top of the display, inside the arc.
 *****************************************************************************/
void drawRollPointer() {
	int16_t tipY = CENTRE_Y - BANK_ARC_RADIUS;
	int16_t baseY = tipY + ROLL_POINTER_SIZE;
	int16_t half = ROLL_POINTER_SIZE / 2;

	// A black triangle 1 pixel bigger all round, then the yellow on top, so
	// the border shows clearly (as the Pi EFIS)
	canvas->fillTriangle(CENTRE_X, tipY - 2, CENTRE_X - half - 2, baseY + 1, CENTRE_X + half + 2, baseY + 1, rgb565(OUTLINE_COLOUR));
	canvas->fillTriangle(CENTRE_X, tipY, CENTRE_X - half, baseY, CENTRE_X + half, baseY, rgb565(POINTER_COLOUR));
}

/*****************************************************************************
 * Draw the slip/skid trapezoid
 * A yellow trapezoid with a black border just under the roll pointer (as the
 * Pi EFIS). Its sides carry on the lines of the pointer's sides. It moves
 * sideways with the slip.
 *****************************************************************************/
void drawSlipSkid() {
	// The trapezoid has a 2 pixel black border (as the aircraft symbol). Its
	// border starts 1 pixel below the roll pointer's black border (which
	// ends 1 pixel below the pointer) and ends 11 pixels below the pointer.
	const int border = 2;
	const int pointerBottom = CENTRE_Y - BANK_ARC_RADIUS + ROLL_POINTER_SIZE;	// bottom of the yellow pointer
	const int outerTop = pointerBottom + 1 + 2;		// below the pointer's border, with 1 pixel clear
	const int outerBottom = pointerBottom + 11;
	int top = outerTop + border;					// the yellow part
	int bottom = outerBottom - border;

	// The trapezoid continues the roll pointer's sides: the pointer widens
	// by half its base for every row down from its tip, so the trapezoid's
	// half width on any row is what the pointer's would be on that row
	const int tipY = CENTRE_Y - BANK_ARC_RADIUS;
	const float widening = (ROLL_POINTER_SIZE / 2.0) / ROLL_POINTER_SIZE;		// pixels each side per row
	auto halfWidthAt = [&](int y) -> float { return (y - tipY) * widening; };
	const float degreesPerWidth = (float)BALL_DIAMETER / SLIP_PIXELS_PER_DEGREE;
	int x = CENTRE_X + (int)lroundf(constrain(slip, -SLIP_MAX_DEGREES, SLIP_MAX_DEGREES) / degreesPerWidth * 2 * halfWidthAt(bottom));
	// A border "grow" pixels wide measured across a sloping side is a little
	// more than that measured straight across
	const float slopeFactor = sqrtf(1 + widening * widening);

	uint16_t yellow = rgb565(POINTER_COLOUR);
	uint16_t black = rgb565(OUTLINE_COLOUR);

	// Yellow with a black border (as the Pi EFIS): the trapezoid "border"
	// pixels bigger all round in black, then the yellow on top. Each is filled
	// as two triangles.
	auto trapezoid = [&](int grow, uint16_t colour) {
		int t = top - grow, b = bottom + grow;
		int th = (int)lroundf(halfWidthAt(t) + grow * slopeFactor);
		int bh = (int)lroundf(halfWidthAt(b) + grow * slopeFactor);
		canvas->fillTriangle(x - th, t, x + th, t, x + bh, b, colour);
		canvas->fillTriangle(x - th, t, x + bh, b, x - bh, b, colour);
	};
	trapezoid(border, black);
	trapezoid(0, yellow);
}

/*****************************************************************************
 * Draw the aircraft symbol
 * Two yellow L shapes and a yellow dot, outlined in black (as the Pi EFIS).
 * Each L is a horizontal wing from AIRCRAFT_WING_OUTER in to
 * AIRCRAFT_WING_INNER, with a leg down AIRCRAFT_LEG at its inner end. The
 * lines have round ends. Everything is drawn twice: first wider in black (the
 * edge), then in yellow on top.
 *****************************************************************************/
void drawAircraftSymbol() {
	// A straight line, across or up and down, with round ends: a filled
	// rectangle with a filled circle at each end. half is the half width.
	auto roundLine = [](int x0, int y0, int x1, int y1, int half, uint16_t colour) {
		int left = min(x0, x1), right = max(x0, x1);
		int top = min(y0, y1), bottom = max(y0, y1);
		canvas->fillRect(left - half, top - half, right - left + 2 * half + 1, bottom - top + 2 * half + 1, colour);
		canvas->fillCircle(x0, y0, half, colour);
		canvas->fillCircle(x1, y1, half, colour);
	};

	uint16_t yellow = rgb565(POINTER_COLOUR);
	uint16_t black = rgb565(OUTLINE_COLOUR);
	uint16_t cyan = rgb565(SETTING_COLOUR);

	// Moved up or down by the pitch offset
	const int y = CENTRE_Y - (int)lroundf(pitchOffset * PITCH_RATIO);

	// When the knob has the pitch offset: a cyan line tight round the wings
	// and the dot (as the Pi EFIS), 2 pixels when selected, 3 when editing
	int cyanEdge = 0;
	if (knobItem == ITEM_PITCH_OFFSET) {
		cyanEdge = knobEditing ? 3 : 2;
	}

	// First the cyan (if any), then the black edge, then the yellow on top
	for (int pass = 0; pass < 3; pass++) {
		if (pass == 0 && cyanEdge == 0) {
			continue;
		}
		uint16_t colour = (pass == 0) ? cyan : (pass == 1) ? black : yellow;
		int extra = (pass == 0) ? AIRCRAFT_EDGE + cyanEdge : (pass == 1) ? AIRCRAFT_EDGE : 0;
		int half = AIRCRAFT_LINE_HALF + extra;

		for (int side = -1; side <= 1; side += 2) {
			int innerX = CENTRE_X + side * AIRCRAFT_WING_INNER;
			int outerX = CENTRE_X + side * AIRCRAFT_WING_OUTER;
			roundLine(outerX, y, innerX, y, half, colour);					// the wing
			roundLine(innerX, y, innerX, y + AIRCRAFT_LEG, half, colour);	// the leg
		}
		canvas->fillCircle(CENTRE_X, y, AIRCRAFT_DOT + extra, colour);
	}

	//------------------------------------------------------------------------
	// While selected or edited, the offset ("+2.0°") in cyan just below the
	// right wing, right justified at the wing tip, on a darkened background
	// (as the Pi EFIS, which has it right of the wing: here the altitude
	// pointer box is there). While editing, the outline and fill of a box
	// being edited.
	//------------------------------------------------------------------------
	if (cyanEdge > 0 && !valueFlashedOff(ITEM_PITCH_OFFSET)) {
		char text[8];
		if (pitchOffset > 0) {
			snprintf(text, sizeof(text), "+%.1f", pitchOffset);
		} else if (pitchOffset < 0) {
			snprintf(text, sizeof(text), "-%.1f", -pitchOffset);
		} else {
			snprintf(text, sizeof(text), "0.0");
		}
		canvas->setFont(&FreeSans12pt7b);
		int16_t bx, by;
		uint16_t bw, bh;
		canvas->getTextBounds("+5.0", 0, 0, &bx, &by, &bw, &bh);		// the widest, so the box never changes
		const int degreeSpace = 6;
		const int right = CENTRE_X + AIRCRAFT_WING_OUTER + AIRCRAFT_EDGE;
		const int top = y + AIRCRAFT_LINE_HALF + AIRCRAFT_EDGE + 6;
		const int boxLeft = right - bw - degreeSpace - 8;
		for (int row = top; row <= top + bh + 6; row++) {
			darkenRow(row, boxLeft, right);
		}
		if (knobEditing) {
			drawChoiceBox(boxLeft - 3, top - 3, right - boxLeft + 7, bh + 13, true, true);
		}
		int textRight = right - degreeSpace - 3;
		int baseline = top + 3 - by;
		canvas->setTextColor(cyan);
		canvas->setCursor(textRight - textAdvance(&FreeSans12pt7b, text), baseline);
		canvas->print(text);
		canvas->drawCircle(textRight + 4, top + 5, 2, cyan);			// the degree sign
	}
}

/*****************************************************************************
 * Set the pitch offset (rounded to PITCH_OFFSET_STEP, kept within
 * PITCH_OFFSET_MAX); it is saved a moment later (savePitchOffset)
 *****************************************************************************/
void setPitchOffset(float degrees) {
	degrees = constrain(roundf(degrees / PITCH_OFFSET_STEP) * PITCH_OFFSET_STEP, -PITCH_OFFSET_MAX, PITCH_OFFSET_MAX);
	if (degrees != pitchOffset) {
		pitchOffset = degrees;
		pitchOffsetChanged = max(millis(), 1UL);
	}
}

// Called once a frame: write the pitch offset to the flash once it has not
// changed for PITCH_OFFSET_SAVE_MS (so turning the knob does not write it at
// every click)
void savePitchOffset() {
	if (pitchOffsetChanged != 0 && millis() - pitchOffsetChanged >= PITCH_OFFSET_SAVE_MS) {
		preferences.putFloat("pitchOffset", pitchOffset);
		preferences.putUChar("pitchNumber", liveValues.number);
		pitchOffsetChanged = 0;
#ifdef DEBUG
		Serial.printf("%.1f s: pitch offset %.1f saved\n", millis() / 1000.0, pitchOffset);
#endif
	}
}

// Called once a frame: write what the time box shows to the flash, once the
// knob has finished with it
void saveTimeChoice() {
	if (timeIsLocal != timeIsLocalSaved && !(knobEditing && knobItem == ITEM_TIME)) {
		preferences.putBool("timeLocal", timeIsLocal);
		timeIsLocalSaved = timeIsLocal;
	}
}

// The local time, in minutes since midnight
int localMinutes() {
	return ((utcHour * 60 + utcMinute + localOffset) % 1440 + 1440) % 1440;
}

/*****************************************************************************
 * Draw the airspeed tape
 *
 * A moving tape: the tape slides up as the airspeed rises, so the current
 * airspeed is always level with the pointer box in the middle. Only the part
 * of the tape inside the tape window (SPEED_TAPE_TOP to SPEED_TAPE_BOTTOM) is
 * drawn. The tape has no background: the sky and ground show through.
 *
 * Everything on the tape is placed from the edge of the circle on its row
 * (circleLeft() below), which is what makes the tape follow the curve.
 *
 * Draws only inside its own area on the left of the display (x up to
 * SPEED_BOX_RIGHT).
 *****************************************************************************/
void drawAirspeedTape() {
	// Screen y of a speed on the tape: the current airspeed is at the centre,
	// higher speeds are further up
	auto speedToY = [](float knots) -> float {
		return CENTRE_Y - (knots - airspeed) * SPEED_PIXELS_PER_KNOT;
	};
	// The speed on the tape at screen row y (the reverse of speedToY)
	auto yToSpeed = [](int y) -> float {
		return airspeed + (CENTRE_Y - y) / SPEED_PIXELS_PER_KNOT;
	};
	// The first visible pixel of row y at the left edge of the circle
	auto circleLeft = [](int y) -> int {
		return CENTRE_X - rowHalfWidth[y];
	};

	uint16_t white = rgb565(LINE_COLOUR);

	// Failed: the tape covered, a red X over it, and no pointer box
	if (!valid.airspeed) {
		drawFailedTape(true, "IAS");
		if (vspeedTagsShown) drawVSpeedList();				// the V-speeds as a list instead (as the Pi EFIS)
		return;
	}

	//------------------------------------------------------------------------
	// The colour strip, drawn a row at a time: each row is coloured by the
	// speed on the tape at that row, from the edge of the circle inwards.
	// The white flap range only takes the outer half of the strip, so the
	// green still shows beside it where the two overlap (Vs1 to Vfe).
	//------------------------------------------------------------------------
	uint16_t red = rgb565(SPEED_RED_COLOUR);
	uint16_t green = rgb565(SPEED_GREEN_COLOUR);
	uint16_t yellow = rgb565(SPEED_YELLOW_COLOUR);

	for (int y = SPEED_TAPE_TOP; y <= SPEED_TAPE_BOTTOM; y++) {
		float knots = yToSpeed(y);
		if (knots < SPEED_TAPE_MIN) {
			continue;					// below the bottom of the tape: no strip
		}

		// colour of the full width of the strip (0 = nothing)
		uint16_t colour = 0;
		bool hasColour = true;
		if (knots < settings.vso || knots >= settings.vne) {
			colour = red;
		} else if (knots >= settings.vno) {
			colour = yellow;
		} else if (knots >= settings.vs1) {
			colour = green;
		} else {
			hasColour = false;			// between Vso and Vs1 there is only the white
		}

		int left = circleLeft(y);
		if (hasColour) {
			canvas->drawFastHLine(left, y, SPEED_STRIP_WIDTH, colour);
		}
		if (knots >= settings.vso && knots < settings.vfe) {
			canvas->drawFastHLine(left, y, SPEED_STRIP_WIDTH / 2, white);
		}
	}

	//------------------------------------------------------------------------
	// Tick marks every 5 knots, labels every 20 knots. A tick is a horizontal
	// line 2 pixels high from the edge of the circle to past the strip.
	//------------------------------------------------------------------------
	canvas->setFont(&FreeSans12pt7b);
	canvas->setTextColor(rgb565(TAPE_TEXT_COLOUR));

	float lowestShown = yToSpeed(SPEED_TAPE_BOTTOM);
	float highestShown = yToSpeed(SPEED_TAPE_TOP);
	int firstTick = max(SPEED_TAPE_MIN, ((int)floorf(lowestShown / 5) + 1) * 5);
	for (int knots = firstTick; knots <= highestShown; knots += 5) {
		int y = (int)lroundf(speedToY(knots));
		if (y < SPEED_TAPE_TOP || y > SPEED_TAPE_BOTTOM) {
			continue;
		}
		int left = circleLeft(y);
		int stripEnd = left + SPEED_STRIP_WIDTH;
		bool major = (knots % 10 == 0);
		int right = stripEnd + (major ? SPEED_MAJOR_PAST : SPEED_MINOR_PAST);
		// White with a black edge (as the GI 275), so it shows up on the
		// yellow and white parts of the strip and on the sky
		drawEdgeTick(y, right - 1, true);

		if (knots % SPEED_LABEL_EVERY == 0) {
			// Label, centred on the tick vertically, if all of it fits in
			// the tape window
			char label[5];
			snprintf(label, sizeof(label), "%d", knots);
			int16_t boxX, boxY;
			uint16_t boxW, boxH;
			canvas->getTextBounds(label, 0, 0, &boxX, &boxY, &boxW, &boxH);
			int top = y - boxH / 2;
			if (top >= SPEED_TAPE_TOP && top + boxH <= SPEED_TAPE_BOTTOM) {
				canvas->setCursor(stripEnd + SPEED_LABEL_PAST - boxX, top - boxY);
				canvas->print(label);
			}
		}
	}

	//------------------------------------------------------------------------
	// The pointer box with the rolling digits, over the middle of the tape
	//------------------------------------------------------------------------
	//------------------------------------------------------------------------
	// The trend vector, just inside the colour strip, from the pointer to the
	// airspeed TREND_SECONDS ahead, cut off at the ends of the tape window
	//------------------------------------------------------------------------
	if (airspeedTrend != 0 && airspeed >= SPEED_TAPE_MIN) {
		int endY = (int)lroundf(speedToY(airspeed + airspeedTrend));
		int fromY = constrain(min(endY, (int)CENTRE_Y), SPEED_TAPE_TOP, SPEED_TAPE_BOTTOM);
		int toY = constrain(max(endY, (int)CENTRE_Y), SPEED_TAPE_TOP, SPEED_TAPE_BOTTOM);
		uint16_t magenta = rgb565(TREND_COLOUR);
		for (int y = fromY; y <= toY; y++) {
			canvas->drawFastHLine(circleLeft(y) + SPEED_STRIP_WIDTH + 1, y, TREND_WIDTH, magenta);
		}
	}

	drawSpeedPointerBox();

	//------------------------------------------------------------------------
	// The V-speed tags (see VSPEED_TAG_HEIGHT), last so they are over the
	// pointer box, where all of a tag fits in the tape window
	//------------------------------------------------------------------------
	for (int i = 0; vspeedTagsShown && i < VSPEED_COUNT; i++) {
		int y = (int)lroundf(speedToY(vspeeds[i].knots));
		if (y - VSPEED_TAG_HEIGHT / 2 >= SPEED_TAPE_TOP && y + VSPEED_TAG_HEIGHT / 2 <= SPEED_TAPE_BOTTOM) {
			drawVSpeedTag(y, vspeeds[i].letter);
		}
	}
}

/*****************************************************************************
 * Draw the airspeed pointer box with rolling digits
 *
 * The box is black with a white outline and a notch pointing at the strip.
 * Its right hand part is a taller window for the last digit. The digits are
 * on "wheels", like a car's odometer:
 *    - the last digit's wheel turns all the time: at 137.5 knots the 7 has
 *      moved half way down and the 8 is half way in from the top
 *    - the tens wheel only turns while the last digit goes from 9 to 0, and
 *      the hundreds wheel only while the tens also goes from 9 to 0
 * Below the bottom of the tape (20 knots) the box shows dashes instead.
 *
 * Everything is drawn into speedBoxCanvas (coordinates relative to its top
 * left corner), then copied onto the frame.
 *****************************************************************************/
void drawSpeedPointerBox() {
	Arduino_Canvas *box = speedBoxCanvas;
	uint16_t white = rgb565(LINE_COLOUR);

	// Never exceed speed warnings (as the GI 275 and the Pi EFIS): at Vne and
	// above the inside of the box is red (the digits stay white); if the trend
	// vector reaches Vne the digits are yellow
	bool vneExceeded = (airspeed >= settings.vne);
	bool vneAhead = !vneExceeded && (airspeed + airspeedTrend >= settings.vne);
	uint16_t black = rgb565(vneExceeded ? VNE_EXCEEDED_COLOUR : POINTER_BOX_COLOUR);	// the inside of the box
	uint16_t digitColour = rgb565(vneAhead ? VNE_CAUTION_COLOUR : LINE_COLOUR);

	// Positions inside the small canvas
	const int midY = SPEED_ROLL_HALF;								// centre line
	const int left = SPEED_BOX_LEFT - SPEED_BOX_CANVAS_X;			// left edge of the box
	const int right = SPEED_BOX_RIGHT - SPEED_BOX_CANVAS_X;		// right edge
	const int rollLeft = SPEED_ROLL_LEFT - SPEED_BOX_CANVAS_X;		// left edge of the tall window
	const int top = midY - SPEED_BOX_HALF;							// top of the short part
	const int bottom = midY + SPEED_BOX_HALF;						// bottom of the short part
	const int rollTop = 0;											// top of the tall window
	const int rollBottom = 2 * SPEED_ROLL_HALF;						// bottom of the tall window

	//------------------------------------------------------------------------
	// Start clear (TRANSPARENT), then the black inside of the box: the short
	// part, the tall window and the notch
	//------------------------------------------------------------------------
	box->fillScreen(TRANSPARENT);
	box->fillRect(left, top, rollLeft - left, bottom - top + 1, black);
	box->fillRect(rollLeft, rollTop, right - rollLeft + 1, rollBottom - rollTop + 1, black);
	box->fillTriangle(0, midY, left, midY - SPEED_BOX_NOTCH, left, midY + SPEED_BOX_NOTCH, black);

	//------------------------------------------------------------------------
	// The digits
	//------------------------------------------------------------------------
	box->setFont(&FreeSansBold18pt7b);
	box->setTextColor(digitColour);

	// Draw one digit (0 to 9) centred in a column, with its middle at y
	auto drawDigit = [&](int digit, int columnLeft, float y) {
		char text[2] = { (char)('0' + digit), 0 };
		int16_t boxX, boxY;
		uint16_t boxW, boxH;
		box->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
		box->setCursor(columnLeft + (SPEED_DIGIT_WIDTH - boxW) / 2 - boxX, (int)lroundf(y) - boxH / 2 - boxY);
		box->print(text);
	};

	// The columns, from the right: the last digit in the middle of the tall
	// window, the tens and hundreds to its left
	const int unitsLeft = rollLeft + (right - rollLeft - SPEED_DIGIT_WIDTH) / 2 + 1;
	const int tensLeft = rollLeft - 2 - SPEED_DIGIT_WIDTH;
	const int hundredsLeft = tensLeft - SPEED_DIGIT_WIDTH;

	if (airspeed < SPEED_TAPE_MIN) {
		// Dashes: one in each column
		for (int column : { hundredsLeft, tensLeft, unitsLeft }) {
			box->fillRect(column + 4, midY - 2, SPEED_DIGIT_WIDTH - 8, 4, white);
		}
	} else {
		float units = fmodf(airspeed, 10.0);			// 0.0 to 9.99: the last digit and how far it has turned
		int wholeTens = (int)(airspeed / 10);			// e.g. 13 at 137 knots

		// The last digit's wheel. The digit at the centre is the one the
		// wheel has turned to; the wheel moves down as the speed rises, so
		// the next digit up comes in from the top.
		int digit = (int)units;
		float turned = units - digit;					// 0.0 to 0.99
		for (int k = -2; k <= 2; k++) {
			int d = ((digit + k) % 10 + 10) % 10;
			drawDigit(d, unitsLeft, midY + turned * SPEED_DIGIT_PITCH - k * SPEED_DIGIT_PITCH);
		}

		// The tens and hundreds wheels turn only during the last knot before
		// they change (while the last digit goes from 9 to 0)
		float carry = (units >= 9.0) ? units - 9.0 : 0.0;	// 0.0 to 0.99 while turning

		int tens = wholeTens % 10;
		drawDigit(tens, tensLeft, midY + carry * SPEED_DIGIT_PITCH);
		drawDigit((tens + 1) % 10, tensLeft, midY + carry * SPEED_DIGIT_PITCH - SPEED_DIGIT_PITCH);

		int hundreds = wholeTens / 10;
		float hundredsCarry = (tens == 9) ? carry : 0.0;
		if (hundreds > 0) {							// no leading zero
			drawDigit(hundreds % 10, hundredsLeft, midY + hundredsCarry * SPEED_DIGIT_PITCH);
		}
		if (hundredsCarry > 0) {					// the next hundred rolling in from the top
			drawDigit((hundreds + 1) % 10, hundredsLeft, midY + hundredsCarry * SPEED_DIGIT_PITCH - SPEED_DIGIT_PITCH);
		}

		// The tens and hundreds may only show inside the short part of the
		// box: clear what rolled out above and below it
		box->fillRect(left, 0, rollLeft - left, top, TRANSPARENT);
		box->fillRect(left, bottom + 1, rollLeft - left, rollBottom - bottom, TRANSPARENT);
	}

	//------------------------------------------------------------------------
	// The white outline, round the notch, the short part and the tall window
	//------------------------------------------------------------------------
	box->drawLine(0, midY, left, midY - SPEED_BOX_NOTCH, white);		// notch, upper side
	box->drawLine(left, midY - SPEED_BOX_NOTCH, left, top, white);
	box->drawLine(left, top, rollLeft, top, white);
	box->drawLine(rollLeft, top, rollLeft, rollTop, white);
	box->drawLine(rollLeft, rollTop, right, rollTop, white);
	box->drawLine(right, rollTop, right, rollBottom, white);
	box->drawLine(right, rollBottom, rollLeft, rollBottom, white);
	box->drawLine(rollLeft, rollBottom, rollLeft, bottom, white);
	box->drawLine(rollLeft, bottom, left, bottom, white);
	box->drawLine(left, bottom, left, midY + SPEED_BOX_NOTCH, white);
	box->drawLine(left, midY + SPEED_BOX_NOTCH, 0, midY, white);		// notch, lower side

	//------------------------------------------------------------------------
	// Copy the box onto the frame, leaving out the TRANSPARENT pixels
	//------------------------------------------------------------------------
	canvas->draw16bitRGBBitmapWithTranColor(SPEED_BOX_CANVAS_X, SPEED_BOX_CANVAS_Y,
		box->getFramebuffer(), TRANSPARENT, SPEED_BOX_CANVAS_W, SPEED_BOX_CANVAS_H);
}

/*****************************************************************************
 * Draw the altitude tape
 *
 * The mirror of the airspeed tape on the right of the display: a moving
 * tape with the current altitude level with the pointer box in the middle.
 * Tick marks start at the right edge of the circle and point inwards; the
 * labels are to their left. Only the part of the tape inside the tape window
 * (ALT_TAPE_TOP to ALT_TAPE_BOTTOM) is drawn. No background: the sky and
 * ground show through.
 *
 * Draws only inside its own area on the right of the display (x from
 * ALT_BOX_LEFT to the edge).
 *****************************************************************************/
void drawAltitudeTape() {
	// Screen y of an altitude on the tape: the current altitude is at the
	// centre, higher altitudes are further up
	auto altitudeToY = [](float feet) -> float {
		return CENTRE_Y - (feet - altitude) * ALT_PIXELS_PER_FOOT;
	};
	// The altitude on the tape at screen row y (the reverse)
	auto yToAltitude = [](int y) -> float {
		return altitude + (CENTRE_Y - y) / ALT_PIXELS_PER_FOOT;
	};
	// The last visible pixel of row y at the right edge of the circle
	auto circleRight = [](int y) -> int {
		return CENTRE_X + rowHalfWidth[y] - 1;
	};

	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t black = rgb565(OUTLINE_COLOUR);

	// Failed: the tape covered, a red X over it, and no pointer box or bug
	if (!valid.altitude) {
		drawFailedTape(false, "ALT");
		return;
	}

	//------------------------------------------------------------------------
	// Tick marks every 50 feet, labels every 200 feet. Each tick is a white
	// line 2 pixels high with a black edge (as the airspeed tape).
	//------------------------------------------------------------------------
	canvas->setTextColor(rgb565(TAPE_TEXT_COLOUR));		// the fonts are set in drawAltitudeLabel

	float lowestShown = yToAltitude(ALT_TAPE_BOTTOM);
	float highestShown = yToAltitude(ALT_TAPE_TOP);
	int firstTick = ((int)floorf(lowestShown / 50) + 1) * 50;
	for (int feet = firstTick; feet <= highestShown; feet += 50) {
		int y = (int)lroundf(altitudeToY(feet));
		if (y < ALT_TAPE_TOP || y > ALT_TAPE_BOTTOM) {
			continue;
		}
		bool major = (feet % 100 == 0);
		int right = circleRight(y);
		int left = right - (major ? ALT_MAJOR_TICK : ALT_MINOR_TICK);
		drawEdgeTick(y, left, false);

		if (feet % ALT_LABEL_EVERY == 0) {
			drawAltitudeLabel(feet, circleRight(y) - ALT_MAJOR_TICK - ALT_LABEL_GAP, y);
		}
	}

	//------------------------------------------------------------------------
	// The pointer box with the rolling digits, over the middle of the tape
	//------------------------------------------------------------------------
	//------------------------------------------------------------------------
	// The trend vector along the edge of the circle, from the pointer to the
	// altitude TREND_SECONDS ahead at the current vertical speed, cut off at
	// the ends of the tape window
	//------------------------------------------------------------------------
	float trendFeet = verticalSpeed / 60.0 * TREND_SECONDS;
	if (valid.verticalSpeed && fabsf(trendFeet) >= ALTITUDE_TREND_MIN) {
		int endY = (int)lroundf(altitudeToY(altitude + trendFeet));
		int fromY = constrain(min(endY, (int)CENTRE_Y), ALT_TAPE_TOP, ALT_TAPE_BOTTOM);
		int toY = constrain(max(endY, (int)CENTRE_Y), ALT_TAPE_TOP, ALT_TAPE_BOTTOM);
		uint16_t magenta = rgb565(TREND_COLOUR);
		for (int y = fromY; y <= toY; y++) {
			canvas->drawFastHLine(circleRight(y) - ALT_TREND_INSET - TREND_WIDTH + 1, y, TREND_WIDTH, magenta);
		}
	}

	//------------------------------------------------------------------------
	// The altitude bug, half parked under the box at the end of the tape if it
	// is off it (see BUG_PARK_TOP)
	//------------------------------------------------------------------------
	if (altitudeBugSet) {
		int bugY = constrain((int)lroundf(altitudeToY(altitudeBug)), BUG_PARK_TOP, BUG_PARK_BOTTOM);
		drawEdgeBug(bugY, false);
	}

	drawAltitudePointerBox();
}

/*****************************************************************************
 * Draw the altitude pointer box with rolling digits
 *
 * Black with a white outline and a notch pointing right at the tick marks.
 * From the left: the thousands in large digits, the hundreds in a smaller
 * digit, then a slightly taller window with the last two digits. The digits
 * are on wheels like a car's odometer:
 *    - the last two digits turn all the time, in steps of 20 feet: 00, 20,
 *      40, 60, 80 (at 3510 feet the 00 has moved half way down and the 20 is
 *      half way in from the top)
 *    - the hundreds wheel turns only while the last two go from 80 to 00,
 *      and each wheel to its left only while all the wheels to its right are
 *      also going from 9 to 0
 * Below zero there is a minus sign at the left of the box, and the digits are
 * those of the same height above zero (as the Pi EFIS).
 *
 * Everything is drawn into altBoxCanvas (coordinates relative to its top
 * left corner), then copied onto the frame (as the airspeed pointer box).
 *****************************************************************************/
void drawAltitudePointerBox() {
	Arduino_Canvas *box = altBoxCanvas;
	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t black = rgb565(POINTER_BOX_COLOUR);

	// Positions inside the small canvas
	const int midY = ALT_ROLL_HALF;								// centre line
	const int left = ALT_BOX_LEFT - ALT_BOX_CANVAS_X;			// left edge of the box (0)
	const int right = ALT_BOX_RIGHT - ALT_BOX_CANVAS_X;			// right edge, where the notch starts
	const int rollLeft = ALT_ROLL_LEFT - ALT_BOX_CANVAS_X;		// left edge of the taller window
	const int notchTip = right + ALT_BOX_NOTCH;
	const int top = midY - ALT_BOX_HALF;						// top of the box
	const int bottom = midY + ALT_BOX_HALF;						// bottom of the box
	const int rollTop = 0;										// top of the taller window
	const int rollBottom = 2 * ALT_ROLL_HALF;					// bottom of the taller window

	//------------------------------------------------------------------------
	// Start clear (TRANSPARENT), then the black inside: the box, the taller
	// window and the notch
	//------------------------------------------------------------------------
	box->fillScreen(TRANSPARENT);
	box->fillRect(left, top, rollLeft - left, bottom - top + 1, black);
	box->fillRect(rollLeft, rollTop, right - rollLeft + 1, rollBottom - rollTop + 1, black);
	box->fillTriangle(notchTip, midY, right, midY - ALT_BOX_NOTCH, right, midY + ALT_BOX_NOTCH, black);

	box->setTextColor(white);

	// Draw text with its middle at (centreX, y)
	auto drawCentred = [&](const char *text, int centreX, float y) {
		int16_t boxX, boxY;
		uint16_t boxW, boxH;
		box->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
		box->setCursor(centreX - boxW / 2 - boxX, (int)lroundf(y) - boxH / 2 - boxY);
		box->print(text);
	};

	float feet = fabsf(altitude);

	//------------------------------------------------------------------------
	// The last two digits, in 20 foot steps, in the taller window
	//------------------------------------------------------------------------
	float lastTwo = fmodf(feet, 100.0);				// 0.0 to 99.99
	int step = (int)(lastTwo / 20);					// 0 to 4: 00, 20, 40, 60, 80
	float turned = (lastTwo - step * 20) / 20;		// how far the wheel has turned to the next step
	int stepCentreX = rollLeft + (right - rollLeft) / 2 + 1;

	box->setFont(&FreeSansBold12pt7b);
	for (int k = -2; k <= 2; k++) {
		int value = (((step + k) % 5 + 5) % 5) * 20;
		char text[3];
		snprintf(text, sizeof(text), "%02d", value);
		drawCentred(text, stepCentreX, midY + turned * ALT_STEP_PITCH - k * ALT_STEP_PITCH);
	}

	//------------------------------------------------------------------------
	// The hundreds (small) and thousands (large) wheels. A wheel turns
	// only during the last 20 feet before it changes, and only if every wheel
	// to its right is also at its last position.
	//------------------------------------------------------------------------
	float carry = (lastTwo >= 80.0) ? (lastTwo - 80.0) / 20.0 : 0.0;	// 0.0 to 0.99 while turning
	long hundredsCount = (long)(feet / 100);		// e.g. 34 at 3450 feet

	// In the box the small digits are centred on the same line as the large
	// digits (on the tape they are lined up at the bottom instead)
	const float smallCentreY = midY;
	const float bigCentreY = midY;

	// Column positions, from the right
	const int hundredsCentreX = rollLeft - 2 - ALT_SMALL_WIDTH / 2;
	const int thousandsRight = rollLeft - 2 - ALT_SMALL_WIDTH;

	// Hundreds: one small digit
	box->setFont(&FreeSansBold12pt7b);
	int hundreds = hundredsCount % 10;
	char text[2] = { 0, 0 };
	text[0] = '0' + hundreds;
	drawCentred(text, hundredsCentreX, smallCentreY + carry * ALT_STEP_PITCH);
	if (carry > 0) {							// the next hundred rolling in from the top
		text[0] = '0' + (hundreds + 1) % 10;
		drawCentred(text, hundredsCentreX, smallCentreY + carry * ALT_STEP_PITCH - ALT_STEP_PITCH);
	}

	// Thousands: large digits, one wheel per digit, from the right
	box->setFont(&FreeSansBold18pt7b);
	long thousandsCount = hundredsCount / 10;		// e.g. 3 at 3450 feet
	bool lowerAllNine = (hundreds == 9);			// every wheel to the right is at its last position
	for (int column = 0; column < 2; column++) {
		long place = (column == 0) ? 1 : 10;
		int digit = (thousandsCount / place) % 10;
		float wheelCarry = lowerAllNine ? carry : 0.0;
		int centreX = thousandsRight - column * ALT_BIG_WIDTH - ALT_BIG_WIDTH / 2;

		// No leading zeros: a column is blank when it and everything to its
		// left are zero, except for the next digit rolling in
		bool showDigit = (thousandsCount / place) > 0;
		if (showDigit) {
			text[0] = '0' + digit;
			drawCentred(text, centreX, bigCentreY + wheelCarry * ALT_BIG_PITCH);
		}
		if (wheelCarry > 0) {
			text[0] = '0' + (digit + 1) % 10;
			drawCentred(text, centreX, bigCentreY + wheelCarry * ALT_BIG_PITCH - ALT_BIG_PITCH);
		}
		lowerAllNine = lowerAllNine && (digit == 9);
	}

	// Below zero: the minus sign, in the first column
	if (altitude < 0) {
		box->fillRect(thousandsRight - 2 * ALT_BIG_WIDTH + 5, midY - 1, ALT_BIG_WIDTH - 9, 3, white);
	}

	// The hundreds and thousands may only show inside the box: clear what
	// rolled out above and below it
	box->fillRect(left, 0, rollLeft - left, top, TRANSPARENT);
	box->fillRect(left, bottom + 1, rollLeft - left, rollBottom - bottom, TRANSPARENT);

	//------------------------------------------------------------------------
	// The white outline, round the box, the taller window and the notch
	//------------------------------------------------------------------------
	box->drawLine(left, top, rollLeft, top, white);
	box->drawLine(rollLeft, top, rollLeft, rollTop, white);
	box->drawLine(rollLeft, rollTop, right, rollTop, white);
	box->drawLine(right, rollTop, right, midY - ALT_BOX_NOTCH, white);
	box->drawLine(right, midY - ALT_BOX_NOTCH, notchTip, midY, white);		// notch, upper side
	box->drawLine(notchTip, midY, right, midY + ALT_BOX_NOTCH, white);		// notch, lower side
	box->drawLine(right, midY + ALT_BOX_NOTCH, right, rollBottom, white);
	box->drawLine(right, rollBottom, rollLeft, rollBottom, white);
	box->drawLine(rollLeft, rollBottom, rollLeft, bottom, white);
	box->drawLine(rollLeft, bottom, left, bottom, white);
	box->drawLine(left, bottom, left, top, white);

	// Copy the box onto the frame, leaving out the TRANSPARENT pixels
	canvas->draw16bitRGBBitmapWithTranColor(ALT_BOX_CANVAS_X, ALT_BOX_CANVAS_Y,
		box->getFramebuffer(), TRANSPARENT, ALT_BOX_CANVAS_W, ALT_BOX_CANVAS_H);
}

/*****************************************************************************
 * Draw the vertical speed box (under the altitude pointer box)
 *
 * Thousands of feet per minute with two decimals (the GI 275 shows one),
 * and an arrow pointing up for a climb or down for a descent, e.g. an up
 * arrow and 0.62 for 620 feet per minute up. Close to zero it shows the
 * letters V and S (one above the other) and 0.00.
 *****************************************************************************/
void drawVerticalSpeedBox() {
	uint16_t white = rgb565(LINE_COLOUR);
	int top = VS_BOX_TOP;
	int bottom = VS_BOX_TOP + VS_BOX_HEIGHT;
	int midY = (top + bottom) / 2;

	canvas->fillRect(VS_BOX_LEFT, top, VS_BOX_RIGHT - VS_BOX_LEFT, VS_BOX_HEIGHT, rgb565(VS_BOX_COLOUR));
	canvas->drawRect(VS_BOX_LEFT, top, VS_BOX_RIGHT - VS_BOX_LEFT, VS_BOX_HEIGHT, rgb565(VS_OUTLINE_COLOUR));

	//------------------------------------------------------------------------
	// On the left: an arrow (climbing or descending) or the letters V S
	//------------------------------------------------------------------------
	const int arrowX = VS_BOX_LEFT + 9;		// centre of the arrow
	if (!valid.verticalSpeed || fabsf(verticalSpeed) < VS_ZERO_BAND) {
		// V above S in the small built in font
		canvas->setFont(NULL);
		canvas->setTextSize(1);
		canvas->setTextColor(white);
		canvas->setCursor(arrowX - 2, midY - 9);
		canvas->print("V");
		canvas->setCursor(arrowX - 2, midY + 1);
		canvas->print("S");
	} else {
		// A thin arrow: a 2 pixel shaft (columns arrowX - 1 and arrowX) and a
		// head 4 pixels wider on each side, drawn as two halves so it is
		// centred on the shaft
		int direction = (verticalSpeed > 0) ? -1 : 1;	// -1 is up on the screen
		int tipY = midY + direction * 9;
		int tailY = midY - direction * 9;
		int headBaseY = tipY - direction * 6;
		canvas->fillRect(arrowX - 1, min(tipY, tailY), 2, 18, white);					// the shaft
		canvas->fillTriangle(arrowX - 1, tipY, arrowX - 5, headBaseY, arrowX - 1, headBaseY, white);	// left half of the head
		canvas->fillTriangle(arrowX, tipY, arrowX + 4, headBaseY, arrowX, headBaseY, white);			// right half
	}

	//------------------------------------------------------------------------
	// The value: thousands of feet per minute, two decimals (10 feet per
	// minute), right aligned by the font's digit spacing
	//------------------------------------------------------------------------
	float thousands = fabsf(verticalSpeed) / 1000.0;
	if (fabsf(verticalSpeed) < VS_ZERO_BAND) {
		thousands = 0.0;
	}
	char text[8];
	snprintf(text, sizeof(text), "%.2f", thousands);
	if (!valid.verticalSpeed) {
		snprintf(text, sizeof(text), "---");	// failed
	}
	canvas->setFont(&FreeSans12pt7b);			// regular (not bold), as the tape labels
	canvas->setTextColor(white);
	int16_t boxX, boxY;
	uint16_t boxW, boxH;
	canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
	canvas->setCursor(VS_BOX_RIGHT - 4 - textAdvance(&FreeSans12pt7b, text), midY - boxH / 2 - boxY);
	canvas->print(text);
}

/*****************************************************************************
 * Draw the QNH box (bottom right)
 *
 * The altimeter setting in inches of mercury, in cyan (a value the pilot
 * sets), with a small INHG after it, in a black box with a cyan outline (as the
 * GI 275) that runs off the edge of the circle on the right.
 *****************************************************************************/
void drawQnhBox() {
	uint16_t cyan = rgb565(SETTING_COLOUR);
	int midY = QNH_BOX_TOP + QNH_BOX_HEIGHT / 2;

	// The box runs off the edge of the circle like the bug boxes;
	// grey outline, cyan and thicker when the knob has it (as the Pi EFIS)
	drawEdgeBoxFilled(false, QNH_BOX_TOP, QNH_BOX_HEIGHT, QNH_BOX_LEFT, fillColourFor(ITEM_QNH), outlineColourFor(ITEM_QNH), outlineWidthFor(ITEM_QNH));

	// The value then INHG in the small built in font (IN above HG), centred
	// vertically on the value, the two right justified in the part of the box
	// that shows
	// (so the value stays put when its digits change)
	// INHG as IN above HG, in the small built in font: 2 characters wide (12
	// pixels), two lines of 7 pixel capitals with a 1 pixel gap
	const int unitsWidth = 2 * 6;
	const int unitsLineHeight = 7;
	const int unitsLineGap = 1;
	const int unitsGap = 3;
	int right = CENTRE_X + rowHalfWidth[midY] - 1 - 5;	// end of the part that shows, less a margin
	int unitsLeft = right - unitsWidth + 1;

	char text[8];
	snprintf(text, sizeof(text), "%.2f", syncShown(ITEM_QNH) ? groundQnhFromGps() / 100.0 : qnh);
	// Not set since power-up: 29.92 flashing once a second (as the Pi EFIS),
	// until a push to edit it, which also sets it (qnhService()); a long press
	// held: the QNH it will be set to, flashing quickly; amber when the AIR module uses a different QNH
	if ((!qnhIsSet && !qnhEditing() && millis() % 1000 >= 500) || valueFlashedOff(ITEM_QNH)) {
		text[0] = 0;
	}
	if (qnhMismatch) {
		cyan = rgb565(CAUTION_COLOUR);
	}
	canvas->setFont(&FreeSans12pt7b);			// regular (not bold), as the tape labels
	int16_t boxX, boxY;
	uint16_t boxW, boxH;
	canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
	canvas->setTextColor(cyan);
	canvas->setCursor(unitsLeft - unitsGap - textAdvance(&FreeSans12pt7b, text), midY - boxH / 2 - boxY);
	canvas->print(text);

	canvas->setFont(NULL);
	canvas->setTextSize(1);
	int unitsTop = midY - (2 * unitsLineHeight + unitsLineGap) / 2;
	canvas->setCursor(unitsLeft, unitsTop);
	canvas->print("IN");
	canvas->setCursor(unitsLeft, unitsTop + unitsLineHeight + unitsLineGap);
	canvas->print("HG");
}

/*****************************************************************************
 * The heading in a heading box (here and on the HSI): whole degrees with a
 * degree sign, or dashes when it is not known
 *****************************************************************************/
void drawHeadingNumber(int boxTop, bool known, uint16_t colour) {
	if (!known) {
		textMidAt(&FreeSansBold18pt7b, CENTRE_X, boxTop + HDG_BOX_HEIGHT / 2, "---", colour);
		return;
	}
	// Whole degrees, 001 to 360 (a heading of north is shown as 360)
	int whole = (int)lroundf(heading) % 360;
	if (whole == 0) {
		whole = 360;
	}
	char text[4];
	snprintf(text, sizeof(text), "%03d", whole);
	// The digits are placed by the font's digit spacing and centred on the
	// width of "000" (as the Pi EFIS), so they stay in the same places
	// whatever the heading (centring on the digits' own shapes moved them
	// about, a 1 being narrower than an 8)
	canvas->setFont(&FreeSansBold18pt7b);
	int16_t boxX, boxY;
	uint16_t boxW, boxH;
	canvas->getTextBounds("000", 0, 0, &boxX, &boxY, &boxW, &boxH);
	const int digitsWidth = textAdvance(&FreeSansBold18pt7b, "000");
	const int degreeSignSpace = 8;				// room for the small circle after the digits
	int textLeft = CENTRE_X - (digitsWidth + degreeSignSpace) / 2;
	int textTop = boxTop + (HDG_BOX_HEIGHT - boxH) / 2 + 1;
	canvas->setTextColor(colour);
	canvas->setCursor(textLeft, textTop - boxY);
	canvas->print(text);

	// The degree sign (the fonts do not have one): a small circle, 2 pixels
	// thick, level with the top of the digits
	int signX = textLeft + digitsWidth + degreeSignSpace / 2;
	canvas->drawCircle(signX, textTop + 3, 3, colour);
	canvas->drawCircle(signX, textTop + 3, 2, colour);
}

/*****************************************************************************
 * Draw the heading tape and the heading box (along the bottom)
 *
 * A moving tape: the current heading is at the middle of the display, and
 * headings to the right are further right. The band is clipped to the circle
 * on every row. Labels every 30 degrees are the letters N, E, S and W or the
 * heading in tens (3 is 030, 33 is 330), as on a compass card.
 *****************************************************************************/
void drawHeadingTape() {
	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t grey = rgb565(TAPE_TICK_COLOUR);
	uint16_t black = rgb565(POINTER_BOX_COLOUR);
	const int bandTop = HDG_TAPE_TOP;
	const int bandBottom = HDG_TAPE_BOTTOM;

	// The visible part of each row of the band
	auto rowLeft = [](int y) -> int { return CENTRE_X - rowHalfWidth[y]; };
	auto rowRight = [](int y) -> int { return CENTRE_X + rowHalfWidth[y] - 1; };

	// (The darker band itself is drawn with the sky and ground, see
	// drawSkyAndGround.) The ticks and labels are drawn across the whole
	// width of the screen and run off the edge of the circle like a real
	// tape; what lands outside the circle is cleared afterwards (see the end
	// of this function).
	const int visibleLeft = 0;
	const int visibleRight = SCREEN_SIZE - 1;

	// The red X goes between the band's bottom corners, where the circle is
	// narrowest
	const int flagLeft = rowLeft(bandBottom - 1) + 2;
	const int flagRight = rowRight(bandBottom - 1) - 2;

	//------------------------------------------------------------------------
	// Not shown (failed, blanked, or the IMU aligning): the band covered
	// (inside the circle), with a red X across it unless the IMU is aligning,
	// and no ticks, bug, track or heading box
	//------------------------------------------------------------------------
	if (!headingStatus.show) {
		uint16_t cover = rgb565(TAPE_COVER_COLOUR);
		for (int y = bandTop; y < bandBottom; y++) {
			canvas->drawFastHLine(rowLeft(y), y, rowRight(y) - rowLeft(y) + 1, cover);
		}
		if (headingStatus.flag) {
			drawFailureFlag(flagLeft, bandTop, flagRight - flagLeft + 1, bandBottom - bandTop, "HDG");
		}
		return;
	}

	//------------------------------------------------------------------------
	// Ticks every 5 degrees and labels every 30 degrees
	//------------------------------------------------------------------------
	canvas->setFont(&FreeSans14pt7b);		// a little larger than the other tapes' labels
	canvas->setTextColor(rgb565(TAPE_TEXT_COLOUR));

	float halfSpan = (CENTRE_X - visibleLeft) / HDG_PIXELS_PER_DEGREE;	// degrees either side shown
	int first = ((int)floorf((heading - halfSpan) / 5)) * 5;
	for (int degrees = first; degrees <= heading + halfSpan; degrees += 5) {
		int x = (int)lroundf(CENTRE_X + (degrees - heading) * HDG_PIXELS_PER_DEGREE);
		if (x < visibleLeft + 2 || x > visibleRight - 2) {
			continue;
		}
		int compass = ((degrees % 360) + 360) % 360;		// 0 to 355

		if (compass % 30 == 0) {
			// Label: a letter for the cardinal points, otherwise tens
			char label[4];
			switch (compass) {
				case 0:   snprintf(label, sizeof(label), "N"); break;
				case 90:  snprintf(label, sizeof(label), "E"); break;
				case 180: snprintf(label, sizeof(label), "S"); break;
				case 270: snprintf(label, sizeof(label), "W"); break;
				default:  snprintf(label, sizeof(label), "%d", compass / 10); break;
			}
			int16_t boxX, boxY;
			uint16_t boxW, boxH;
			canvas->getTextBounds(label, 0, 0, &boxX, &boxY, &boxW, &boxH);
			if (x + boxW / 2 >= visibleLeft && x - boxW / 2 <= visibleRight) {
				// lined up with the bottom of the band (it may run off the edge)
				canvas->setCursor(x - boxW / 2 - boxX, bandBottom - HDG_LABEL_GAP - boxH - boxY);
				canvas->print(label);
			}
			// and a long tick above it, down to just above the label
			canvas->fillRect(x - 1, bandTop, 2, HDG_MAJOR_TICK, grey);
		} else {
			int length = (compass % 10 == 0) ? HDG_MAJOR_TICK : HDG_MINOR_TICK;
			canvas->fillRect(x - 1, bandTop, 2, length, grey);
		}
	}

	//------------------------------------------------------------------------
	// The heading bug hanging from the top of the band. If it is off the band
	// it parks with the tip of its V notch on the edge of the circle (as the
	// side bugs park with their V tips on the edge of the boxes). (Drawn before
	// the track diamond, which goes on top of it, as the Pi EFIS.)
	//------------------------------------------------------------------------
	float bugOffset = fmodf(headingBug - heading + 540.0, 360.0) - 180.0;	// -180 to 180 degrees
	int bugEdge = rowHalfWidth[HDG_BUG_TIP_Y] - 1;							// furthest the V tip can be from the middle
	int bugX = CENTRE_X + constrain((int)lroundf(bugOffset * HDG_PIXELS_PER_DEGREE), -bugEdge, bugEdge);
	if (headingBugSet) {
		drawHeadingTapeBug(bugX);
	}

	//------------------------------------------------------------------------
	// The GPS track: a magenta diamond with a thin black edge on the tape (as
	// the GI 275 and the Pi EFIS), where the track is relative to the heading
	//------------------------------------------------------------------------
	float trackOffset = fmodf(track - heading + 540.0, 360.0) - 180.0;	// -180 to 180 degrees
	int trackX = (int)lroundf(CENTRE_X + trackOffset * HDG_PIXELS_PER_DEGREE);
	if (trackValid() && trackX - TRACK_DIAMOND_HALF_WIDTH >= visibleLeft && trackX + TRACK_DIAMOND_HALF_WIDTH <= visibleRight) {
		// the black one, then the magenta inside it (as the HSI's: an outline drawn over it leaves a fringe of dots)
		auto diamond = [&](int half, int tall, uint16_t colour) {
			canvas->fillTriangle(trackX, TRACK_DIAMOND_Y - tall, trackX + half, TRACK_DIAMOND_Y, trackX - half, TRACK_DIAMOND_Y, colour);
			canvas->fillTriangle(trackX, TRACK_DIAMOND_Y + tall, trackX + half, TRACK_DIAMOND_Y, trackX - half, TRACK_DIAMOND_Y, colour);
		};
		diamond(TRACK_DIAMOND_HALF_WIDTH, TRACK_DIAMOND_HALF_HEIGHT, black);
		diamond(TRACK_DIAMOND_HALF_WIDTH - 1, TRACK_DIAMOND_HALF_HEIGHT - 2, rgb565(TREND_COLOUR));
	}


	//------------------------------------------------------------------------
	// Clear what ran off the edge of the circle on the band's rows. The sky
	// is only redrawn inside the circle, and the display shows a pixel or two
	// beyond it, so anything left there would stay on the screen.
	//------------------------------------------------------------------------
	for (int y = bandTop; y < bandBottom; y++) {
		int left = rowLeft(y);
		int right = rowRight(y);
		canvas->drawFastHLine(0, y, left, black);
		canvas->drawFastHLine(right + 1, y, SCREEN_SIZE - 1 - right, black);
	}

	//------------------------------------------------------------------------
	// The heading box: black with a white outline, the notch pointing up into
	// the band, and the heading in whole degrees with a degree sign
	//------------------------------------------------------------------------
	const int boxLeft = CENTRE_X - HDG_BOX_HALF_WIDTH;
	const int boxRight = CENTRE_X + HDG_BOX_HALF_WIDTH;
	const int boxTop = HDG_BOX_TOP;
	const int boxBottom = HDG_BOX_TOP + HDG_BOX_HEIGHT;
	const int notchTip = boxTop - HDG_BOX_NOTCH;

	canvas->fillRect(boxLeft, boxTop, boxRight - boxLeft + 1, boxBottom - boxTop + 1, black);
	canvas->fillTriangle(CENTRE_X, notchTip, CENTRE_X - HDG_BOX_NOTCH, boxTop, CENTRE_X + HDG_BOX_NOTCH, boxTop, black);

	canvas->drawLine(boxLeft, boxTop, CENTRE_X - HDG_BOX_NOTCH, boxTop, white);
	canvas->drawLine(CENTRE_X - HDG_BOX_NOTCH, boxTop, CENTRE_X, notchTip, white);
	canvas->drawLine(CENTRE_X, notchTip, CENTRE_X + HDG_BOX_NOTCH, boxTop, white);
	canvas->drawLine(CENTRE_X + HDG_BOX_NOTCH, boxTop, boxRight, boxTop, white);
	canvas->drawLine(boxRight, boxTop, boxRight, boxBottom, white);
	canvas->drawLine(boxRight, boxBottom, boxLeft, boxBottom, white);
	canvas->drawLine(boxLeft, boxBottom, boxLeft, boxTop, white);

	drawHeadingNumber(boxTop, true, white);

	//------------------------------------------------------------------------
	// The gyro only heading (magnetometer lost): the whole band dimmed to
	// about 40% (75% three times, as the Pi EFIS's 38%) but still readable,
	// under a red X
	//------------------------------------------------------------------------
	if (headingStatus.dim) {
		for (int y = bandTop; y < bandBottom; y++) {
			for (int i = 0; i < 3; i++) {
				darkenRow(y, rowLeft(y), rowRight(y));
			}
		}
		// the X, with its label moved to the left so it does not cover the
		// dimmed number in the heading box
		uint16_t red = rgb565(FAILURE_X_COLOUR);
		const int inset = FAILURE_X_WIDTH / 2 + 1;
		drawThickLine(flagLeft + inset, bandTop + inset, flagRight - inset, bandBottom - 1 - inset, FAILURE_X_WIDTH, red);
		drawThickLine(flagRight - inset, bandTop + inset, flagLeft + inset, bandBottom - 1 - inset, FAILURE_X_WIDTH, red);
		const int labelRight = CENTRE_X - HDG_BOX_HALF_WIDTH - 4;	// clear of the heading box
		drawFlagLabel(flagLeft, bandTop, labelRight - flagLeft, bandBottom - bandTop, "HDG", FAILURE_LABEL_COLOUR);
	}
}

/*****************************************************************************
 * Draw the slip ball (under the heading box)
 *
 * As the Pi EFIS: a tube with round ends that darkens whatever is behind it
 * (to 75%), with a dark edge, two white lines marking the centre, and a
 * light grey ball, shaded as a sphere, that moves sideways with the slip. The ball uses the same slip
 * value and scale as the trapezoid under the roll pointer.
 *****************************************************************************/
void drawSlipBall() {
	const int left = CENTRE_X - BALL_TUBE_HALF;
	const int right = CENTRE_X + BALL_TUBE_HALF;
	const int top = BALL_CENTRE_Y - BALL_TUBE_HALF_HEIGHT;
	const int bottom = BALL_CENTRE_Y + BALL_TUBE_HALF_HEIGHT;
	const int endRadius = BALL_TUBE_HALF_HEIGHT;			// the round ends

	//------------------------------------------------------------------------
	// Darken the inside of the tube to 75%: each pixel's red, green and blue
	// are taken down by a quarter (RGB565: 5 bits red, 6 green, 5 blue)
	//------------------------------------------------------------------------
	for (int y = top; y <= bottom; y++) {
		// how far the round ends cut into this row
		int dy = y - BALL_CENTRE_Y;
		int inset = endRadius - (int)sqrtf(max(0, endRadius * endRadius - dy * dy));
		darkenRow(y, left + inset, right - inset);
	}
	uint16_t edge = rgb565(BALL_OUTLINE_COLOUR);
	canvas->drawRoundRect(left, top, right - left + 1, bottom - top + 1, endRadius, edge);

	//------------------------------------------------------------------------
	// The ball, moved sideways by the slip and kept inside the tube
	//------------------------------------------------------------------------
	int travel = BALL_TUBE_HALF - BALL_DIAMETER / 2 - 2;
	int offset = constrain((int)lroundf(slip * SLIP_PIXELS_PER_DEGREE), -travel, travel);
	drawShadedBall(CENTRE_X + offset, BALL_CENTRE_Y, BALL_DIAMETER / 2);

	//------------------------------------------------------------------------
	// The two centre lines, a ball's width apart, white and in front of the
	// ball (as the Pi EFIS)
	//------------------------------------------------------------------------
	int lineOffset = BALL_DIAMETER / 2 + 2;
	canvas->fillRect(CENTRE_X - lineOffset - 1, top + 1, 2, bottom - top - 1, rgb565(LINE_COLOUR));
	canvas->fillRect(CENTRE_X + lineOffset, top + 1, 2, bottom - top - 1, rgb565(LINE_COLOUR));
}

/*****************************************************************************
 * The GPS fix, right of the slip ball, in the Pi EFIS's words: 3D FIX, 2D FIX
 * or NO FIX (also when there is no word from the GPS). 3D FIX is coloured by
 * the horizontal dilution with the Pi EFIS's limits (hsi.mjs _dopColor; its
 * cyan is white here, where cyan means chosen with the knob).
 *****************************************************************************/
// The words and their colour
const char *gpsFixText(uint32_t &colour) {
	colour = WARNING_COLOUR;
	if (!gpsStatusFresh() || gpsFix3d < 2) {
		return "NO FIX";
	}
	if (gpsFix3d == 2) {
		colour = CAUTION_COLOUR;
		return "2D FIX";
	}
	colour = gpsHdop < 1.5 ? STANDARD_RATE_COLOUR : gpsHdop < 3 ? LINE_COLOUR : gpsHdop < 5 ? CAUTION_COLOUR : WARNING_COLOUR;
	return "3D FIX";
}

void drawGpsFix() {
	uint32_t colour;
	const char *text = gpsFixText(colour);
	// A dark edge, to read on the sky and the ground
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			if (dx != 0 || dy != 0) {
				textMidAt(&FreeSans7pt7b, GPS_FIX_CENTRE_X + dx, GPS_FIX_CENTRE_Y + dy, text, rgb565(OUTLINE_COLOUR));
			}
		}
	}
	textMidAt(&FreeSans7pt7b, GPS_FIX_CENTRE_X, GPS_FIX_CENTRE_Y, text, rgb565(colour));
}

/*****************************************************************************
 * The brightness, left of the slip ball: a sun. Chosen with the knob it gets
 * the thin cyan box, as on the Pi EFIS; while it is being changed the box turns
 * into a dial, with the sun in the middle and an arc that fills up as it gets
 * brighter. (Only on a board that can dim its backlight.)
 *****************************************************************************/
void setBrightness(int percent) {
	brightness = constrain(percent, 0, 100);
#ifdef BOARD_WAVESHARE_2_8C
	wsSetBacklight(brightness);
#else
	expander->digitalWrite(PCA_TFT_BACKLIGHT, brightness > 0 ? HIGH : LOW);
#endif
}

void drawSun(int x, int y, uint16_t colour) {
	canvas->fillCircle(x, y, 3, colour);
	canvas->drawFastHLine(x - 8, y, 3, colour);
	canvas->drawFastHLine(x + 6, y, 3, colour);
	canvas->drawFastVLine(x, y - 8, 3, colour);
	canvas->drawFastVLine(x, y + 6, 3, colour);
	for (int i = 4; i <= 5; i++) {
		canvas->drawPixel(x - i, y - i, colour);
		canvas->drawPixel(x + i, y - i, colour);
		canvas->drawPixel(x - i, y + i, colour);
		canvas->drawPixel(x + i, y + i, colour);
	}
}

void drawBrightness() {
#ifdef BOARD_WAVESHARE_2_8C
	uint16_t cyan = rgb565(SETTING_COLOUR), white = rgb565(LINE_COLOUR);
	bool selected = knobItem == ITEM_BRIGHTNESS;
	if (!selected || !knobEditing) {
		drawChoiceBox(SUN_CENTRE_X - SUN_BOX_HALF, SUN_CENTRE_Y - SUN_BOX_HALF, 2 * SUN_BOX_HALF + 1, 2 * SUN_BOX_HALF + 1, selected, false);
		drawSun(SUN_CENTRE_X, SUN_CENTRE_Y, white);
		return;
	}
	// The dial: open at the bottom, from off at the lower left round to full
	canvas->fillCircle(DIAL_CENTRE_X, DIAL_CENTRE_Y, DIAL_RADIUS, cyan);
	canvas->fillCircle(DIAL_CENTRE_X, DIAL_CENTRE_Y, DIAL_RADIUS - 3, rgb565(EDITING_FILL_COLOUR));
	const int sweep = 270;
	for (int pass = 0; pass < 2; pass++) {
		int end = pass == 0 ? sweep : sweep * brightness / 100;
		for (int a = 0; a <= end; a += 3) {
			float angle = (a - sweep / 2) * DEG_TO_RAD;
			canvas->fillCircle(DIAL_CENTRE_X + lroundf(DIAL_ARC_RADIUS * sinf(angle)), DIAL_CENTRE_Y - lroundf(DIAL_ARC_RADIUS * cosf(angle)),
				pass == 0 ? 1 : 2, pass == 0 ? rgb565(VS_OUTLINE_COLOUR) : white);
			if (pass == 1 && brightness == 0) break;
		}
	}
	drawSun(DIAL_CENTRE_X, DIAL_CENTRE_Y, white);
#endif
}

/*****************************************************************************
 * Draw an altitude label on the tape (as the GI 275)
 *
 * The thousands in large digits and the hundreds in one small digit, with
 * the last two zeros left off: 4500 feet is a large 4 and a small 5, 10600
 * feet is a large 10 and a small 6. Below 1000 feet only the small digit is
 * shown. The two sizes are lined up at the bottom.
 * right: the right edge of the label; y: the row of the tick it labels (the
 * large digits are centred on it). Not drawn if it does not fit in the tape
 * window.
 *****************************************************************************/
void drawAltitudeLabel(int feet, int right, int y) {
	// The large digits are 25 pixels high: put their bottom (the baseline of
	// both fonts) 12 pixels below the tick so they are centred on it
	const int baseline = y + 12;
	if (baseline - 25 < ALT_TAPE_TOP || baseline > ALT_TAPE_BOTTOM) {
		return;
	}
	int16_t boxX, boxY;
	uint16_t boxW, boxH;
	char text[6];

	// The hundreds digit, small, at the right
	snprintf(text, sizeof(text), "%d", abs(feet) / 100 % 10);
	canvas->setFont(&FreeSans12pt7b);
	canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
	int smallLeft = right - boxW;
	canvas->setCursor(smallLeft - boxX, baseline);
	canvas->print(text);

	// The thousands, large, to the left of it
	int left = smallLeft;
	if (abs(feet) >= 1000) {
		snprintf(text, sizeof(text), "%d", abs(feet) / 1000);
		canvas->setFont(&FreeSans18pt7b);
		canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
		left = smallLeft - 1 - boxW;
		canvas->setCursor(left - boxX, baseline);
		canvas->print(text);
	}

	// Below zero: a minus sign before them
	if (feet < 0) {
		canvas->fillRect(left - 9, y + 3, 7, 2, rgb565(TAPE_TEXT_COLOUR));
	}
}

/*****************************************************************************
 * Darken the bands behind the two tapes to 75% (as the GI 275)
 *
 * Called just after the sky and ground are drawn, so everything on the tapes
 * is drawn on top of the darkened background. Each row of a band goes from
 * the edge of the circle in to the inner arc (TAPE_BAND_INNER_RADIUS), but
 * no further in than the vertical cut (TAPE_BAND_CUT_X).
 *****************************************************************************/
void darkenTapeBands() {
	for (int y = TAPE_BAND_TOP; y <= TAPE_BAND_BOTTOM; y++) {
		int dy = y - CENTRE_Y;
		int outer = rowHalfWidth[y];			// distance from the centre to the edge of the circle
		int inner = 0;							// distance from the centre to the inner arc
		if (abs(dy) < TAPE_BAND_INNER_RADIUS) {
			inner = (int)sqrtf(TAPE_BAND_INNER_RADIUS * TAPE_BAND_INNER_RADIUS - dy * dy);
		}
		inner = max(inner, CENTRE_X - TAPE_BAND_CUT_X);		// the vertical cut
		darkenRow(y, CENTRE_X - outer, CENTRE_X - inner - 1);	// left band
		darkenRow(y, CENTRE_X + inner, CENTRE_X + outer - 1);	// right band
	}
	for (int y = STRIP_TOP; y < HDG_TAPE_BOTTOM; y++) {			// the information strip and the heading band
		darkenRow(y, CENTRE_X - rowHalfWidth[y], CENTRE_X + rowHalfWidth[y] - 1);
	}
}

//----------------------------------------------------------------------------
// A 0xRRGGBB colour darkened to 75% (the darkness of the tape bands)
//----------------------------------------------------------------------------
uint32_t darkenColour(uint32_t colour) {
	uint32_t red = ((colour >> 16) & 0xFF) * 3 / 4;
	uint32_t green = ((colour >> 8) & 0xFF) * 3 / 4;
	uint32_t blue = (colour & 0xFF) * 3 / 4;
	return (red << 16) | (green << 8) | blue;
}

//----------------------------------------------------------------------------
// Darken the pixels of row y from x0 to x1 (both included) to 75%: each
// pixel's red, green and blue are taken down by a quarter (RGB565: 5 bits
// red, 6 green, 5 blue)
//----------------------------------------------------------------------------
void darkenRow(int y, int x0, int x1) {
	uint16_t *pixel = canvas->getFramebuffer() + y * SCREEN_SIZE + x0;
	for (int x = x0; x <= x1; x++) {
		uint16_t c = *pixel;
		uint16_t r = (c >> 11) & 0x1F;
		uint16_t g = (c >> 5) & 0x3F;
		uint16_t b = c & 0x1F;
		*pixel++ = ((r * 3 / 4) << 11) | ((g * 3 / 4) << 5) | (b * 3 / 4);
	}
}

/*****************************************************************************
 * Draw a tape tick mark that starts at the edge of the circle
 *
 * A grey line 2 pixels high (rows y - 1 and y) with a black edge one pixel
 * round it (rows y - 2 and y + 1, and one pixel past the inner end), as the
 * GI 275. Each of the 4 rows starts at that row's own edge of the circle:
 * the edge curves, so using the middle row's edge for all of them left
 * pixels outside the circle, where nothing ever clears them (they built up
 * into a dotted line beside the altitude tape).
 * y: the row of the tick; innerEnd: the x of the last white pixel towards
 * the middle of the display; leftSide: true for the airspeed tape (ticks
 * from the left edge), false for the altitude tape (from the right edge).
 *****************************************************************************/
void drawEdgeTick(int y, int innerEnd, bool leftSide) {
	uint16_t white = rgb565(TAPE_TICK_COLOUR);		// the grey of the tape ticks
	uint16_t black = rgb565(OUTLINE_COLOUR);

	for (int row = y - 2; row <= y + 1; row++) {
		bool edgeRow = (row == y - 2 || row == y + 1);		// the black rows above and below
		if (leftSide) {
			int edge = CENTRE_X - rowHalfWidth[row];				// first pixel inside the circle
			if (edgeRow) {
				canvas->drawFastHLine(edge, row, innerEnd + 1 - edge + 1, black);
			} else {
				canvas->drawFastHLine(edge, row, innerEnd - edge + 1, white);
				canvas->drawPixel(innerEnd + 1, row, black);
			}
		} else {
			int edge = CENTRE_X + rowHalfWidth[row] - 1;			// last pixel inside the circle
			if (edgeRow) {
				canvas->drawFastHLine(innerEnd - 1, row, edge - (innerEnd - 1) + 1, black);
			} else {
				canvas->drawFastHLine(innerEnd, row, edge - innerEnd + 1, white);
				canvas->drawPixel(innerEnd - 1, row, black);
			}
		}
	}
}

/*****************************************************************************
 * Clipping for the pitch ladder
 *
 * The GFX library can only stop drawing at the edges of the whole screen, so
 * these functions cut lines and text at the edges of the pitch ladder's clip
 * rectangle (PITCH_CLIP_LEFT, _TOP, _RIGHT, _BOTTOM) themselves.
 *****************************************************************************/
//----------------------------------------------------------------------------
// Cut the line from (x0, y0) to (x1, y1) to the part inside the clip
// rectangle. Returns false if no part of it is inside; otherwise the ends
// are moved in to where the line crosses the edges.
// How it works (the Liang-Barsky method): every point on the line is
// start + t * (end - start), with t from 0 (the start) to 1 (the end). For
// each of the 4 edges, work out the t where the line crosses it. Crossing
// into the rectangle raises the lowest t that is inside (tIn); crossing out
// of it lowers the highest t that is inside (tOut). If tIn ends up above
// tOut, the line misses the rectangle.
//----------------------------------------------------------------------------
bool clipLine(float &x0, float &y0, float &x1, float &y1) {
	float dx = x1 - x0;
	float dy = y1 - y0;
	float tIn = 0.0, tOut = 1.0;

	// For each edge: p is how fast the line moves towards the outside of
	// that edge, q how far the start is inside it
	const float p[4] = { -dx, dx, -dy, dy };
	const float q[4] = { x0 - PITCH_CLIP_LEFT, PITCH_CLIP_RIGHT - x0, y0 - PITCH_CLIP_TOP, PITCH_CLIP_BOTTOM - y0 };
	for (int edge = 0; edge < 4; edge++) {
		if (p[edge] == 0) {
			if (q[edge] < 0) {
				return false;				// parallel to this edge and outside it
			}
		} else {
			float t = q[edge] / p[edge];
			if (p[edge] < 0) {
				tIn = max(tIn, t);			// crossing into the rectangle
			} else {
				tOut = min(tOut, t);		// crossing out of it
			}
		}
	}
	if (tIn > tOut) {
		return false;
	}
	float startX = x0, startY = y0;
	x0 = startX + tIn * dx;
	y0 = startY + tIn * dy;
	x1 = startX + tOut * dx;
	y1 = startY + tOut * dy;
	return true;
}

//----------------------------------------------------------------------------
// A 2 pixel wide line (as drawWideLine), cut to the clip rectangle. Each of
// the two 1 pixel lines is cut on its own.
//----------------------------------------------------------------------------
void drawClippedWideLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t colour) {
	bool across = abs(x1 - x0) > abs(y1 - y0);
	for (int second = 0; second <= 1; second++) {
		float ax = x0, ay = y0, bx = x1, by = y1;
		if (second) {
			if (across) { ay++; by++; } else { ax++; bx++; }	// one pixel below, or to the right
		}
		if (clipLine(ax, ay, bx, by)) {
			canvas->drawLine(lroundf(ax), lroundf(ay), lroundf(bx), lroundf(by), colour);
		}
	}
}

//----------------------------------------------------------------------------
// The pitch ladder labels, drawn once at start up
//
// There are only 18 different labels (-90 to 90 in steps of 10, no 0), so
// each one is drawn once, with its black outline, into a small picture. Every
// frame the pictures are just copied into place (drawPitchLabel()), cut to
// the clip rectangle. Each pixel of a picture is one byte: 0 nothing (the sky
// shows through), 1 the black outline, 2 the white text.
//----------------------------------------------------------------------------
#define PITCH_LABEL_COUNT	18
struct PitchLabelPicture {
	int16_t width, height;			// size of the picture, outline included
	int16_t textWidth, textHeight;	// size of the text alone
	uint8_t *pixels;				// width x height bytes, row by row
};
static PitchLabelPicture pitchLabels[PITCH_LABEL_COUNT];

// Which picture a label uses: -90 to -10 are pictures 0 to 8, 10 to 90 are 9 to 17
int pitchLabelIndex(int degrees) {
	return (degrees < 0) ? degrees / 10 + 9 : degrees / 10 + 8;
}

//----------------------------------------------------------------------------
// Call fn(x, y) for every dot of text, drawn from the font with its cursor
// (start of the baseline) at (x, y). The glyph's dots are stored row by row,
// one bit each, highest bit first, with no gaps between rows.
//----------------------------------------------------------------------------
template <typename DotFunction>
void forEachTextDot(const char *text, int x, int y, const GFXfont *font, DotFunction fn) {
	for (const char *c = text; *c; c++) {
		if (*c < font->first || *c > font->last) {
			continue;
		}
		const GFXglyph *glyph = &font->glyph[*c - font->first];
		const uint8_t *bits = font->bitmap + glyph->bitmapOffset;
		int bit = 0;
		for (int row = 0; row < glyph->height; row++) {
			for (int column = 0; column < glyph->width; column++, bit++) {
				if (bits[bit >> 3] & (0x80 >> (bit & 7))) {
					fn(x + glyph->xOffset + column, y + glyph->yOffset + row);
				}
			}
		}
		x += glyph->xAdvance;
	}
}

//----------------------------------------------------------------------------
// Draw the 18 label pictures (called once from setup())
//----------------------------------------------------------------------------
void preparePitchLabels() {
	const GFXfont *font = &FreeSans12pt7b;
	const int edge = PITCH_LABEL_OUTLINE;
	canvas->setFont(font);

	for (int degrees = -90; degrees <= 90; degrees += 10) {
		if (degrees == 0) {
			continue;
		}
		char text[5];
		snprintf(text, sizeof(text), "%d", degrees);
		int16_t boxX, boxY;
		uint16_t boxW, boxH;
		canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);

		PitchLabelPicture &picture = pitchLabels[pitchLabelIndex(degrees)];
		picture.textWidth = boxW;
		picture.textHeight = boxH;
		picture.width = boxW + 2 * edge;
		picture.height = boxH + 2 * edge;
		picture.pixels = (uint8_t *)calloc(picture.width * picture.height, 1);

		// where the text's cursor goes so the text sits inside the outline
		int cursorX = edge - boxX;
		int cursorY = edge - boxY;

		// The outline: every dot of the text spread out by up to "edge"
		// pixels in every direction, rounded (no square corners)
		forEachTextDot(text, cursorX, cursorY, font, [&](int x, int y) {
			for (int dy = -edge; dy <= edge; dy++) {
				for (int dx = -edge; dx <= edge; dx++) {
					if (dx * dx + dy * dy <= edge * edge + 1) {
						picture.pixels[(y + dy) * picture.width + (x + dx)] = 1;
					}
				}
			}
		});
		// The white text on top
		forEachTextDot(text, cursorX, cursorY, font, [&](int x, int y) {
			picture.pixels[y * picture.width + x] = 2;
		});
	}
}

//----------------------------------------------------------------------------
// Copy a label picture onto the frame, cut to the clip rectangle. The text is
// centred vertically on y. align: -1 the text ends at x, 0 it is centred on
// x, 1 it starts at x.
//----------------------------------------------------------------------------
void drawPitchLabel(int degrees, int x, int y, int align) {
	const PitchLabelPicture &picture = pitchLabels[pitchLabelIndex(degrees)];
	int textLeft = (align < 0) ? x - picture.textWidth : (align == 0) ? x - picture.textWidth / 2 : x;
	int left = textLeft - PITCH_LABEL_OUTLINE;
	int top = y - picture.textHeight / 2 - PITCH_LABEL_OUTLINE;

	uint16_t colours[3] = { 0, rgb565(OUTLINE_COLOUR), rgb565(LINE_COLOUR) };
	uint16_t *frame = canvas->getFramebuffer();
	for (int row = 0; row < picture.height; row++) {
		int py = top + row;
		if (py < PITCH_CLIP_TOP || py > PITCH_CLIP_BOTTOM) {
			continue;
		}
		const uint8_t *source = picture.pixels + row * picture.width;
		for (int column = 0; column < picture.width; column++) {
			uint8_t value = source[column];
			int px = left + column;
			if (value != 0 && px >= PITCH_CLIP_LEFT && px <= PITCH_CLIP_RIGHT) {
				frame[py * SCREEN_SIZE + px] = colours[value];
			}
		}
	}
}

/*****************************************************************************
 * Bugs
 *****************************************************************************/
//----------------------------------------------------------------------------
// Draw a side bug: a cyan rectangle with a V notch cut into one side.
// tipX, y: where the tip of the notch is; the notch opens away from tipX by
// EDGE_BUG_NOTCH pixels. leftSide: true for a bug on the left of the display
// (notch on its right, the rectangle running left), false for the right.
// halfHeight, notch: its size. outerEdge(row): where the rectangle ends on
// the outside on each row (the edge of the circle for the bugs on the
// tapes, a fixed x for the small symbols in the boxes).
//----------------------------------------------------------------------------
template <typename OuterEdge>
void drawSideBug(int tipX, int y, bool leftSide, int halfHeight, int notch, OuterEdge outerEdge, uint16_t colour) {
	// The side the notch is cut into. The bug stops just short of this line
	// (it is where the pointer box would start), so EDGE_BUG_GAP is the true
	// number of empty pixels between the bug and the box.
	int innerSide = leftSide ? tipX + notch : tipX - notch;
	for (int row = y - halfHeight; row <= y + halfHeight; row++) {
		int d = abs(row - y);
		int cut = (d < notch) ? notch - d : 0;					// how deep the notch is on this row
		int outer = outerEdge(row);
		if (leftSide) {
			int right = innerSide - cut - 1;
			if (right >= outer) {
				canvas->drawFastHLine(outer, row, right - outer + 1, colour);
			}
		} else {
			int left = innerSide + cut + 1;
			if (outer >= left) {
				canvas->drawFastHLine(left, row, outer - left + 1, colour);
			}
		}
	}
}

//----------------------------------------------------------------------------
// The airspeed (leftSide true) or altitude (false) bug at row y: the tip of
// its notch EDGE_BUG_TIP_INSET in from the edge of the circle on that row,
// the rectangle running out to the edge of the circle on every row (so
// nothing is drawn outside the circle)
//----------------------------------------------------------------------------
void drawEdgeBug(int y, bool leftSide) {
	int edge = leftSide ? CENTRE_X - rowHalfWidth[y] : CENTRE_X + rowHalfWidth[y] - 1;
	int tipX = leftSide ? edge + EDGE_BUG_TIP_INSET : edge - EDGE_BUG_TIP_INSET;
	auto circleEdge = [leftSide](int row) -> int {
		return leftSide ? CENTRE_X - rowHalfWidth[row] : CENTRE_X + rowHalfWidth[row] - 1;
	};
	// A black border: the whole bug in black, then the cyan BUG_BORDER
	// pixels smaller on the top, bottom and notch sides (the outer end runs
	// off the screen). The border is inside the bug's outline, so the gap to
	// the pointer box stays EDGE_BUG_GAP.
	int inward = leftSide ? 1 : -1;
	drawSideBug(tipX, y, leftSide, EDGE_BUG_HALF_HEIGHT, EDGE_BUG_NOTCH, circleEdge, rgb565(OUTLINE_COLOUR));
	drawSideBug(tipX - inward * BUG_BORDER, y, leftSide, EDGE_BUG_HALF_HEIGHT - BUG_BORDER, EDGE_BUG_NOTCH, circleEdge, rgb565(SETTING_COLOUR));
}

//----------------------------------------------------------------------------
// Draw a downward pointing heading bug shape in one colour: a rectangle from
// top down to bottomEdge (not included), halfWidth either side of x, with a
// V notch cut up into its bottom edge, notch deep and notch either side of x
// wide. Drawn a column at a time.
//----------------------------------------------------------------------------
void drawDownBug(int x, int top, int bottomEdge, int halfWidth, int notch, uint16_t colour) {
	for (int column = -halfWidth; column <= halfWidth; column++) {
		int d = abs(column);
		int cut = (d < notch) ? notch - d : 0;		// how far up the notch reaches in this column
		int bottom = bottomEdge - cut - 1;
		if (bottom >= top) {
			canvas->drawFastVLine(x + column, top, bottom - top + 1, colour);
		}
	}
}

//----------------------------------------------------------------------------
// The heading bug on the tape at x, with a black border: the bug in black,
// then the cyan BUG_BORDER pixels smaller all round, the V included (the
// border is inside the bug's outline, so the gap to the heading box stays
// EDGE_BUG_GAP)
//----------------------------------------------------------------------------
void drawHeadingTapeBug(int x) {
	const int top = HDG_TAPE_TOP;
	const int bottomEdge = HDG_BUG_TIP_Y + HDG_BUG_NOTCH;		// the edge the V is cut into
	drawDownBug(x, top, bottomEdge, HDG_BUG_HALF_WIDTH, HDG_BUG_NOTCH, rgb565(OUTLINE_COLOUR));
	drawDownBug(x, top + BUG_BORDER, bottomEdge - BUG_BORDER, HDG_BUG_HALF_WIDTH - BUG_BORDER, HDG_BUG_NOTCH, rgb565(SETTING_COLOUR));
}

/*****************************************************************************
 * Draw the bug boxes (as the GI 275)
 *
 * Selected airspeed top left, selected altitude top right, heading bug
 * bottom left: black boxes with a grey outline, the value in cyan and a small
 * copy of its bug beside it (as the Pi EFIS's boxes). The top boxes run off
 * the edge of the circle on the outside: each row is cut at the circle, and
 * only the inner corners are rounded.
 *****************************************************************************/
void drawBugBoxes() {
	uint16_t black = rgb565(POINTER_BOX_COLOUR);
	uint16_t grey = rgb565(VS_OUTLINE_COLOUR);
	// The outline of a box: cyan while the encoder has its bug selected
	uint16_t cyan = rgb565(SETTING_COLOUR);
	canvas->setFont(&FreeSans12pt7b);
	canvas->setTextColor(cyan);

	//------------------------------------------------------------------------
	// The top boxes, running off the edge of the circle (see drawEdgeBox())
	//------------------------------------------------------------------------
	// The GPS boxes at the very top: ground speed (left) and GSL (right)
	drawGpsBoxes();

	// The selected airspeed and altitude boxes under them, sharing the GPS
	// boxes' bottom outline (drawn after, so a selected box's cyan shows)
	drawEdgeBox(true, BUG_BOX2_TOP, BUG_BOX_HEIGHT, TAS_BOX_INNER, grey, 1);		// the true airspeed box (not selectable)
	drawEdgeBoxFilled(false, BUG_BOX2_TOP, BUG_BOX_HEIGHT, ALT_BUG_BOX_INNER, fillColourFor(ITEM_ALTITUDE_BUG),
		outlineColourFor(ITEM_ALTITUDE_BUG), outlineWidthFor(ITEM_ALTITUDE_BUG));
	if (knobItem == ITEM_ALTITUDE_BOX) {
		// the altitude box above shares its bottom line with this box: draw its
		// cyan outline again, so all of it shows (as the Pi EFIS draws the box
		// being selected on top)
		drawEdgeBoxOutline(false, BUG_BOX_TOP, BUG_BOX_HEIGHT, GSL_BOX_INNER,
			outlineColourFor(ITEM_ALTITUDE_BOX), outlineWidthFor(ITEM_ALTITUDE_BOX));
	}
	canvas->setFont(&FreeSans12pt7b);
	canvas->setTextColor(cyan);

	// The visible middle of each of those boxes, to centre its contents in
	int midY = BUG_BOX2_TOP + BUG_BOX_HEIGHT / 2;
	int leftVisible = CENTRE_X - rowHalfWidth[midY];
	int rightVisible = CENTRE_X + rowHalfWidth[midY] - 1;

	// Put a value and a symbol of symbolWidth side by side, centred between
	// left and right; returns where the symbol starts
	auto valueAndSymbol = [&](const char *text, int left, int right, int symbolWidth, int y) -> int {
		int16_t boxX, boxY;
		uint16_t boxW, boxH;
		canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
		int groupLeft = left + (right - left - (boxW + BUG_SYMBOL_GAP + symbolWidth)) / 2;
		canvas->setCursor(groupLeft - boxX, y - boxH / 2 - boxY);
		canvas->print(text);
		return groupLeft + boxW + BUG_SYMBOL_GAP;
	};

	// The same, but right justified: the symbol ends at "right" and the value
	// ends BUG_SYMBOL_GAP before it, so the symbol never moves and the value
	// only grows or shrinks on its left. The value is placed by the font's
	// digit spacing (textAdvance), not by the shape of its digits, so a
	// narrow 1 does not move anything either. Returns where the symbol starts.
	// afterText: room left between the value and the gap (for a degree sign)
	auto valueAndSymbolRight = [&](const char *text, int right, int symbolWidth, int y, int afterText) -> int {
		int16_t boxX, boxY;
		uint16_t boxW, boxH;
		canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);
		int symbolLeft = right - symbolWidth + 1;
		int textEnd = symbolLeft - BUG_SYMBOL_GAP - afterText;
		canvas->setCursor(textEnd - textAdvance(&FreeSans12pt7b, text), y - boxH / 2 - boxY);
		canvas->print(text);
		return symbolLeft;
	};

	char text[8];
	// The small side bug symbols: 5 pixels wide and 13 high with a 3 pixel
	// notch (about the size of the Pi EFIS's selected altitude symbol)
	const int symbolHalf = 6;
	const int symbolNotch = 3;
	const int symbolWidth = 5;

	//------------------------------------------------------------------------
	// True airspeed, top left under the GS box, in white (air data, as the Pi
	// EFIS's TAS box): the label TAS at the left (it never moves), the value
	// right justified at the box's inner side. Dashes when the airspeed is
	// below the bottom of the tape.
	//------------------------------------------------------------------------
	{
		uint16_t white = rgb565(LINE_COLOUR);
		const int digitHeight = 17;
		const int baseline = BUG_BOX2_TOP + (BUG_BOX_HEIGHT + digitHeight) / 2;
		if (!valid.trueAirspeed || airspeed < SPEED_TAPE_MIN) {
			snprintf(text, sizeof(text), "---");
		} else {
			snprintf(text, sizeof(text), "%d", (int)lroundf(trueAirspeed));
		}
		canvas->setFont(&FreeSans12pt7b);
		canvas->setTextColor(white);
		canvas->setCursor(TAS_BOX_INNER - 5 - textAdvance(&FreeSans12pt7b, text), baseline);
		canvas->print(text);
		int16_t bx, by;
		uint16_t bw, bh;
		canvas->setFont(&FreeSans7pt7b);
		canvas->getTextBounds("TAS", 0, 0, &bx, &by, &bw, &bh);
		canvas->setCursor(leftVisible + 5, baseline - digitHeight + (digitHeight - bh) / 2 - by);
		canvas->print("TAS");
		canvas->setFont(&FreeSans12pt7b);
		canvas->setTextColor(cyan);
	}
	int symbolLeft;

	// Selected altitude, top right, with a small altitude bug (notch on the left)
	const bool altitudeHeld = syncShown(ITEM_ALTITUDE_BUG);	// a long press is held: the altitude it will be set to
	snprintf(text, sizeof(text), "%d", altitudeHeld ? altitudeToSync() : (int)lroundf(altitudeBug));
	if (!altitudeBugSet && !altitudeHeld) {
		snprintf(text, sizeof(text), "----");		// not set yet
	}
	if (valueFlashedOff(ITEM_ALTITUDE_BUG) || (!altitudeHeld && altitudeAlertFlashedOff())) {
		text[0] = 0;								// a long press is held, or the altitude alert: the value flashes
	}
	// amber when the altitude has left the band round the bug (altitude alerting)
	canvas->setTextColor(alertStage == ALERT_DEVIATED ? rgb565(CAUTION_COLOUR) : cyan);
	symbolLeft = valueAndSymbolRight(text, rightVisible - 5, symbolWidth, midY, 0);	// right justified too
	int symbolRight = symbolLeft + symbolWidth - 1;
	drawSideBug(symbolLeft + symbolNotch, midY, false, symbolHalf, symbolNotch,
		[symbolRight](int) { return symbolRight; }, cyan);

	//------------------------------------------------------------------------
	// Heading bug, bottom left: the mirror of the QNH box, running off the
	// edge of the circle like the top boxes, with a small heading bug
	//------------------------------------------------------------------------
	const int right = HDG_BUG_BOX_INNER;					// the inner side
	drawEdgeBoxFilled(true, QNH_BOX_TOP, QNH_BOX_HEIGHT, right, fillColourFor(ITEM_HEADING_BUG),
		outlineColourFor(ITEM_HEADING_BUG), outlineWidthFor(ITEM_HEADING_BUG));
	const int left = CENTRE_X - rowHalfWidth[QNH_BOX_TOP + QNH_BOX_HEIGHT / 2] + 4;	// the visible part
	const bool headingHeld = syncShown(ITEM_HEADING_BUG);	// a long press is held: the heading it will be set to
	int whole = (int)lroundf(headingHeld ? heading : headingBug) % 360;
	if (whole == 0) {
		whole = 360;
	}
	snprintf(text, sizeof(text), "%03d", whole);
	if (!headingBugSet && !headingHeld) {
		snprintf(text, sizeof(text), "---");		// not set yet
	}
	if (valueFlashedOff(ITEM_HEADING_BUG)) {
		text[0] = 0;								// a long press is held: the value flashes
	}
	// A small heading bug: the side bug symbols turned on their side, 13 pixels
	// wide and 5 high with a 3 pixel notch
	const int headingSymbolHalf = 6;
	const int headingSymbolHeight = 5;
	const int headingSymbolNotch = 3;
	int y = QNH_BOX_TOP + QNH_BOX_HEIGHT / 2;
	// The value with a degree sign after it (a small circle: the fonts do not
	// have one), level with the top of the digits
	const int degreeSpace = 6;
	symbolLeft = valueAndSymbolRight(text, right - 5, 2 * headingSymbolHalf + 1, y, degreeSpace);
	int degreeX = symbolLeft - BUG_SYMBOL_GAP - degreeSpace + 3;
	if ((headingBugSet || headingHeld) && text[0] != 0) {
		canvas->drawCircle(degreeX, y - 6, 2, cyan);
	}
	drawDownBug(symbolLeft + headingSymbolHalf, y - headingSymbolHeight / 2, y + headingSymbolHeight / 2,
		headingSymbolHalf, headingSymbolNotch, cyan);
}

/*****************************************************************************
 * Draw a box that runs off the edge of the circle (as the GI 275's boxes)
 *
 * Black with an outline, from the edge of the circle on each row in to
 * "inner", the side towards the middle of the display, whose corners are
 * rounded. Each row stops at the circle, so nothing is drawn outside it.
 * leftSide: true for a box on the left of the display. width: the outline
 * width (1, or 2 selected and 3 being edited, see drawEdgeBoxOutline).
 *****************************************************************************/
void drawEdgeBox(bool leftSide, int top, int height, int inner, uint16_t outline, int width) {
	drawEdgeBoxFilled(leftSide, top, height, inner, rgb565(POINTER_BOX_COLOUR), outline, width);
}

// The same box filled with another colour (the engine pages' volts box, amber
// or red for a caution or alarm)
void drawEdgeBoxFilled(bool leftSide, int top, int height, int inner, uint16_t black, uint16_t outline, int width) {
	const int bottom = top + height - 1;
	for (int row = top; row <= bottom; row++) {
		int end = edgeBoxInnerSide(leftSide, row, top, bottom, inner, BUG_BOX_RADIUS);
		if (leftSide) {
			int edge = CENTRE_X - rowHalfWidth[row];
			canvas->drawFastHLine(edge, row, end - edge + 1, black);
		} else {
			int edge = CENTRE_X + rowHalfWidth[row] - 1;
			canvas->drawFastHLine(end, row, edge - end + 1, black);
		}
	}
	drawEdgeBoxOutline(leftSide, top, height, inner, outline, width);
}

/*****************************************************************************
 * How far a rounded corner of the given radius cuts into a row "fromCorner"
 * rows from the top (or bottom) of a box, in pixels. The same corner as the
 * library's drawRoundRect() (the boxes in the bottom row): the same midpoint
 * circle steps, so each row of the corner touches the next and an outline
 * drawn with it has no gaps. (A few steps, cheap enough to work out each
 * time.)
 *****************************************************************************/
int cornerInset(int fromCorner, int r) {
	if (fromCorner < 0 || fromCorner >= r) {
		return 0;
	}
	// The midpoint circle of radius r round the corner's centre: each point
	// (x, y) and its mirror (y, x). A point y above the centre is on row
	// r - y, cutting r - x in; the furthest out point on the row counts.
	int inset = r;
	int f = 1 - r, ddFx = 1, ddFy = -2 * r, x = 0, y = r;
	auto mark = [&](int px, int py) {
		if (r - py == fromCorner) inset = min(inset, r - px);
	};
	mark(0, r);
	mark(r, 0);
	while (x < y) {
		if (f >= 0) {
			y--;
			ddFy += 2;
			f += ddFy;
		}
		x++;
		ddFx += 2;
		f += ddFx;
		mark(x, y);
		mark(y, x);
	}
	return inset;
}

// The x of an edge box's inner side on a row, with corners of radius r
int edgeBoxInnerSide(bool leftSide, int row, int top, int bottom, int inner, int r) {
	int inset = cornerInset(min(row - top, bottom - row), r);
	return leftSide ? inner - inset : inner + inset;
}

/*****************************************************************************
 * The outline of an edge box (as the Pi EFIS): width 1 normally; selected
 * (width 2), a second line just inside; being edited (width 3), a third just
 * outside as well.
 *
 * Drawn as the band between two boxes: the outside of the outline, and the
 * box "width" pixels inside it with corners "width" pixels less round (so
 * the two curves are concentric, like a line drawn round the corner). Every
 * pixel in the one and not the other is drawn, so the corners are solid,
 * with no black showing through.
 *****************************************************************************/
void drawEdgeBoxOutline(bool leftSide, int top, int height, int inner, uint16_t outline, int width) {
	const int out = (width >= 3) ? 1 : 0;				// the third line is outside the box
	const int outerTop = top - out;
	const int outerBottom = top + height - 1 + out;
	const int outerInner = leftSide ? inner + out : inner - out;
	const int innerTop = outerTop + width;				// the box inside the outline
	const int innerBottom = outerBottom - width;
	const int innerInner = leftSide ? outerInner - width : outerInner + width;
	const int outerRadius = BUG_BOX_RADIUS + out;
	const int innerRadius = max(outerRadius - width, 0);
	for (int row = outerTop; row <= outerBottom; row++) {
		int outerSide = edgeBoxInnerSide(leftSide, row, outerTop, outerBottom, outerInner, outerRadius);
		bool inside = (row >= innerTop && row <= innerBottom);
		if (leftSide) {
			int from = inside ? edgeBoxInnerSide(leftSide, row, innerTop, innerBottom, innerInner, innerRadius) + 1
				: CENTRE_X - rowHalfWidth[row];			// the top and bottom lines run to the circle
			canvas->drawFastHLine(from, row, outerSide - from + 1, outline);
		} else {
			int to = inside ? edgeBoxInnerSide(leftSide, row, innerTop, innerBottom, innerInner, innerRadius) - 1
				: CENTRE_X + rowHalfWidth[row] - 1;
			canvas->drawFastHLine(outerSide, row, to - outerSide + 1, outline);
		}
	}
}

//----------------------------------------------------------------------------
// The width of text by the font's spacing: the sum of each character's
// advance (how far the cursor moves after it). For the digits of these fonts
// it is the same for every digit, unlike the width of their shapes.
//----------------------------------------------------------------------------
/*****************************************************************************
 * The black box at the top of every screen: for a bench build (BENCH_BUILD)
 * BENCH and the version, and in any build RAW while the IMU's raw data
 * arrives. Nothing otherwise.
 *****************************************************************************/
void drawTopMark() {
	char text[40] = "";
	uint32_t colour = LINE_COLOUR;
#ifdef BENCH_BUILD
	strcpy(text, "BENCH " VERSION);
#ifdef CAN_LOGGER
	// The version for the first 10 seconds, then the recording if it is on
	if (millis() > 10000 && recordMode != RECORD_OFF) {
		colour = logMarkText(text, sizeof(text));
	}
#endif
#endif
	if (rawDataArriving()) {
		strlcat(text, text[0] ? " RAW" : "RAW", sizeof(text));
	}
	if (text[0] == 0) {
		return;
	}
	if (displayMode == MODE_HSI && knobEditing) return;		// (the heading bug's number is there while the knob sets it)
	const int top = displayMode == MODE_HSI ? BENCH_MARK_TOP_HSI : BENCH_MARK_TOP;
	int halfWidth = (textAdvance(&FreeSans7pt7b, text) + 14) / 2;
	canvas->fillRoundRect(CENTRE_X - halfWidth, top, 2 * halfWidth, BENCH_MARK_HEIGHT, 4, rgb565(OUTLINE_COLOUR));
	canvas->drawRoundRect(CENTRE_X - halfWidth, top, 2 * halfWidth, BENCH_MARK_HEIGHT, 4, rgb565(VS_OUTLINE_COLOUR));
	textMidAt(&FreeSans7pt7b, CENTRE_X, top + BENCH_MARK_HEIGHT / 2, text, rgb565(colour));
}

int textAdvance(const GFXfont *font, const char *text) {
	int width = 0;
	for (const char *c = text; *c; c++) {
		if (*c >= font->first && *c <= font->last) {
			width += font->glyph[*c - font->first].xAdvance;
		}
	}
	return width;
}

/*****************************************************************************
 * Draw the OAT, track and time boxes in the bottom row
 *
 * The OAT box sits just right of the heading bug box and the UTC box just
 * left of the QNH box; the track box fills the space between them (BOTTOM_
 * BOX_GAP from each). All the same height, black with rounded corners and a
 * grey outline. Values in white FreeSans 12 point (17 pixel digits, as the
 * other boxes), right justified; the units (C, Z) in FreeSans 7 point,
 * centred vertically on the digits.
 *****************************************************************************/
void drawFields() {
	uint16_t black = rgb565(POINTER_BOX_COLOUR);
	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t outline = rgb565(VS_OUTLINE_COLOUR);
	const GFXfont *valueFont = &FreeSans12pt7b;
	const GFXfont *unitFont = &FreeSans7pt7b;
	const int digitHeight = 17;
	const int baseline = QNH_BOX_TOP + (QNH_BOX_HEIGHT + digitHeight) / 2;
	const int digitTop = baseline - digitHeight;
	char text[8];

	// A unit (C, Z) with its left edge at x, centred vertically on the digits
	auto unitAt = [&](const char *unit, int x) {
		int16_t bx, by;
		uint16_t bw, bh;
		canvas->setFont(unitFont);
		canvas->getTextBounds(unit, 0, 0, &bx, &by, &bw, &bh);
		canvas->setCursor(x, digitTop + (digitHeight - bh) / 2 - by);
		canvas->print(unit);
	};
	canvas->setTextColor(white);

	// The OAT: whole degrees, a degree sign (a small circle) and a C
	int left = HDG_BUG_BOX_INNER + BOTTOM_BOX_GAP;
	canvas->fillRoundRect(left, QNH_BOX_TOP, OAT_BOX_WIDTH, QNH_BOX_HEIGHT, BUG_BOX_RADIUS, black);
	canvas->drawRoundRect(left, QNH_BOX_TOP, OAT_BOX_WIDTH, QNH_BOX_HEIGHT, BUG_BOX_RADIUS, outline);
	int right = left + OAT_BOX_WIDTH - 5;
	int unitLeft = right - textAdvance(unitFont, "C");
	unitAt("C", unitLeft);
	canvas->drawCircle(unitLeft - 4, digitTop + 2, 2, white);
	snprintf(text, sizeof(text), "%d", (int)lroundf(oat));
	if (!valid.oat) {
		snprintf(text, sizeof(text), "---");
	}
	canvas->setFont(valueFont);
	canvas->setCursor(unitLeft - 7 - textAdvance(valueFont, text), baseline);
	canvas->print(text);

	// The GPS track, in the GPS magenta like GS and GSL: the label TRK at the
	// left (it never moves), whole degrees (001 to 360) right justified with a
	// degree sign. Dashes when the GPS has failed or below TRACK_MIN_SPEED.
	const int oatRight = HDG_BUG_BOX_INNER + BOTTOM_BOX_GAP + OAT_BOX_WIDTH - 1;
	const int utcLeft = QNH_BOX_LEFT - BOTTOM_BOX_GAP - UTC_BOX_WIDTH + 1;
	left = oatRight + BOTTOM_BOX_GAP;
	right = utcLeft - BOTTOM_BOX_GAP;
	canvas->fillRoundRect(left, QNH_BOX_TOP, right - left + 1, QNH_BOX_HEIGHT, BUG_BOX_RADIUS, black);
	canvas->drawRoundRect(left, QNH_BOX_TOP, right - left + 1, QNH_BOX_HEIGHT, BUG_BOX_RADIUS, outline);
	uint16_t magenta = rgb565(GPS_TEXT_COLOUR);
	canvas->setTextColor(magenta);
	unitAt("TRK", left + 5);
	const int degreeSpace = 6;
	int valueRight = right - 4 - degreeSpace;
	if (trackValid()) {
		int whole = (int)lroundf(track) % 360;
		if (whole <= 0) {
			whole += 360;
		}
		snprintf(text, sizeof(text), "%03d", whole);
		canvas->drawCircle(valueRight + 3, digitTop + 2, 2, magenta);	// the degree sign
	} else {
		snprintf(text, sizeof(text), "---");
	}
	canvas->setFont(valueFont);
	canvas->setCursor(valueRight - textAdvance(valueFont, text), baseline);
	canvas->print(text);
	canvas->setTextColor(white);

	// The time: hours:minutes and a Z (UTC) or an L (local time), chosen with the
	// knob. The space for the Z is kept with the L, so the digits do not move
	right = QNH_BOX_LEFT - BOTTOM_BOX_GAP;
	left = right - UTC_BOX_WIDTH + 1;
	canvas->fillRoundRect(left, QNH_BOX_TOP, UTC_BOX_WIDTH, QNH_BOX_HEIGHT, BUG_BOX_RADIUS, fillColourFor(ITEM_TIME));
	for (int i = 0; i < outlineWidthFor(ITEM_TIME); i++) {
		canvas->drawRoundRect(left + i, QNH_BOX_TOP + i, UTC_BOX_WIDTH - 2 * i, QNH_BOX_HEIGHT - 2 * i, BUG_BOX_RADIUS - i, outlineColourFor(ITEM_TIME));
	}
	unitLeft = right - 5 - textAdvance(unitFont, "Z") + 1;
	unitAt(timeIsLocal ? "L" : "Z", unitLeft);
	const int minutes = timeIsLocal ? localMinutes() : utcHour * 60 + utcMinute;
	snprintf(text, sizeof(text), "%02d:%02d", minutes / 60, minutes % 60);
	if (!valid.utc) {
		snprintf(text, sizeof(text), "--:--");
	}
	canvas->setFont(valueFont);
	canvas->setCursor(unitLeft - INFO_UNIT_GAP - textAdvance(valueFont, text), baseline);
	canvas->print(text);
}

/*****************************************************************************
 * Draw the GPS boxes at the top: ground speed (left) and GSL (right)
 *
 * They run off the edge of the circle like the bug boxes under them. The
 * value and its label are in the Pi EFIS's GPS magenta: the label at the
 * left of the box (it never moves), the value right justified, "GS 166" and
 * "GSL 3781" (above 9999 feet the GSL label is just G, "G 12500").
 *****************************************************************************/
void drawGpsBoxes() {
	uint16_t magenta = rgb565(GPS_TEXT_COLOUR);
	uint16_t outline = rgb565(VS_OUTLINE_COLOUR);
	const GFXfont *valueFont = &FreeSans12pt7b;
	const GFXfont *labelFont = &FreeSans7pt7b;
	const int digitHeight = 17;
	const int midY = BUG_BOX_TOP + BUG_BOX_HEIGHT / 2;
	const int baseline = BUG_BOX_TOP + (BUG_BOX_HEIGHT + digitHeight) / 2;
	const int digitTop = baseline - digitHeight;
	char text[8];

	drawEdgeBox(true, BUG_BOX_TOP, BUG_BOX_HEIGHT, GS_BOX_INNER, outline, 1);
	drawEdgeBoxFilled(false, BUG_BOX_TOP, BUG_BOX_HEIGHT, GSL_BOX_INNER, fillColourFor(ITEM_ALTITUDE_BOX),
		outlineColourFor(ITEM_ALTITUDE_BOX), outlineWidthFor(ITEM_ALTITUDE_BOX));

	// The label starting at labelLeft (left justified, so it never moves),
	// centred vertically on the digits, and the value ending at valueRight
	// (right justified)
	auto labelledValue = [&](const char *label, int labelLeft, const char *value, int valueRight) {
		canvas->setTextColor(magenta);
		canvas->setFont(valueFont);
		canvas->setCursor(valueRight - textAdvance(valueFont, value), baseline);
		canvas->print(value);
		if (label != NULL) {
			int16_t bx, by;
			uint16_t bw, bh;
			canvas->setFont(labelFont);
			canvas->getTextBounds(label, 0, 0, &bx, &by, &bw, &bh);
			canvas->setCursor(labelLeft, digitTop + (digitHeight - bh) / 2 - by);
			canvas->print(label);
		}
	};

	// Ground speed: the label just inside the edge of the circle, the value at
	// the box's inner side
	snprintf(text, sizeof(text), "%d", (int)lroundf(groundSpeed));
	if (!valid.gps) {
		snprintf(text, sizeof(text), "---");
	}
	labelledValue("GS", CENTRE_X - rowHalfWidth[midY] + 5, text, GS_BOX_INNER - 5);

	// The altitude box: GPS, pressure or density altitude (chosen with the
	// knob, as the Pi EFIS), the label at the box's inner side, the value just
	// inside the edge of the circle. GPS altitude in the GPS magenta, the
	// other two in white (air data). Above 9999 feet the label is just its
	// first letter: a fifth digit would run into it.
	float value = gpsAltitude;
	bool known = valid.gps;
	const char *label = "GPS";
	if (altitudeSource == SOURCE_PRESSURE) {
		value = pressureAltitude();
		known = valid.staticPressure;
		label = "PRE";
	} else if (altitudeSource == SOURCE_DENSITY) {
		value = densityAltitude();
		known = valid.staticPressure && valid.oat;
		label = "DEN";
	}
	snprintf(text, sizeof(text), "%d", (int)lroundf(value));
	if (!known) {
		snprintf(text, sizeof(text), "---");
	}
	char shortLabel[2] = { label[0], 0 };
	if (altitudeSource != SOURCE_GPS) {
		magenta = rgb565(LINE_COLOUR);		// (labelledValue draws in "magenta")
	}
	labelledValue(known && value >= 9999.5 ? shortLabel : label, GSL_BOX_INNER + 5, text, CENTRE_X + rowHalfWidth[midY] - 1 - 5);
}

/*****************************************************************************
 * True airspeed, knots, for the simulation (the real one comes from the AIR
 * module), from the indicated airspeed, the static pressure and the outside
 * air temperature:
 *    TAS = IAS / sqrt(density / sea level density)
 * where the air density is in proportion to pressure / absolute temperature.
 *****************************************************************************/
float simulatedTrueAirspeed() {
	const float seaLevelPressure = 1013.25;		// hPa, standard atmosphere
	const float seaLevelTemperature = 288.15;	// K, standard atmosphere (15 C)
	float densityRatio = (staticPressure / seaLevelPressure) * (seaLevelTemperature / (oat + 273.15));
	return airspeed / sqrtf(densityRatio);
}

/*****************************************************************************
 * The standard atmosphere's pressure (hPa) at an altitude (feet), for the
 * simulation (the real static pressure comes from the AIR module). The QNH
 * is taken as standard.
 *****************************************************************************/
float standardPressure(float feet) {
	return 1013.25 * powf(1 - 6.8756e-6 * feet, 5.2559);
}

/*****************************************************************************
 * The slip ball, shaded so it looks round: each pixel is lit as a point on a
 * sphere, with the light from the upper left (as the Pi EFIS's ball, which
 * has a highlight upper left and a shadow lower right).
 *
 * The shading never changes, so the ball is worked out once at start up
 * (prepareShadedBall) into a small picture, and each frame just copies it
 * into place (drawShadedBall). Working it out every frame cost 1.5 ms.
 *****************************************************************************/
#define BALL_PICTURE_SIZE	(BALL_DIAMETER + 1)		// the ball's picture, square
static uint16_t ballPicture[BALL_PICTURE_SIZE * BALL_PICTURE_SIZE];
static bool ballPixelInside[BALL_PICTURE_SIZE * BALL_PICTURE_SIZE];	// false round the corners

void prepareShadedBall() {
	const int radius = BALL_DIAMETER / 2;
	// The direction of the light: up, to the left and towards the viewer
	const float lx = -0.45, ly = -0.55, lz = 0.70;
	const float lightLength = sqrtf(lx * lx + ly * ly + lz * lz);
	const float brightest = (BALL_COLOUR & 0xFF);			// grey level at full light

	for (int dy = -radius; dy <= radius; dy++) {
		for (int dx = -radius; dx <= radius; dx++) {
			int i = (dy + radius) * BALL_PICTURE_SIZE + (dx + radius);
			float r2 = (float)(dx * dx + dy * dy) / (radius * radius);
			ballPixelInside[i] = (r2 <= 1.0f);
			if (!ballPixelInside[i]) {
				continue;
			}
			// the sphere's surface direction at this pixel
			float nx = dx / (float)radius, ny = dy / (float)radius, nz = sqrtf(1.0f - r2);
			float light = (nx * lx + ny * ly + nz * lz) / lightLength;	// -1 to 1
			if (light < 0) {
				light = 0;
			}
			float shine = powf(light, 12);						// a small bright highlight
			float level = 0.30f + 0.55f * light + 0.35f * shine;	// 0.30 in shadow, up to 1.2 in the highlight
			int grey = constrain((int)(brightest * level), 0, 255);
			// the outermost ring is the ball's thin dark edge
			bool edge = (dx * dx + dy * dy) > (radius - 1) * (radius - 1);
			ballPicture[i] = edge ? rgb565(BALL_OUTLINE_COLOUR) : rgb565((grey << 16) | (grey << 8) | grey);
		}
	}
}

void drawShadedBall(int cx, int cy, int radius) {
	uint16_t *frame = canvas->getFramebuffer();
	for (int row = 0; row < BALL_PICTURE_SIZE; row++) {
		uint16_t *pixel = frame + (cy - radius + row) * SCREEN_SIZE + (cx - radius);
		for (int column = 0; column < BALL_PICTURE_SIZE; column++) {
			int i = row * BALL_PICTURE_SIZE + column;
			if (ballPixelInside[i]) {
				pixel[column] = ballPicture[i];
			}
		}
	}
}

/*****************************************************************************
 * A red X over a failed instrument, with its name in the middle (as the Pi
 * EFIS's FailureFlag): two thick red strokes with round ends from corner to
 * corner of the area, kept just inside it, and the name in bold red in a
 * small black box with a 2 pixel red edge.
 *****************************************************************************/
void drawFailureFlag(int x, int y, int width, int height, const char *label) {
	uint16_t red = rgb565(FAILURE_X_COLOUR);
	const int inset = FAILURE_X_WIDTH / 2 + 1;
	drawThickLine(x + inset, y + inset, x + width - 1 - inset, y + height - 1 - inset, FAILURE_X_WIDTH, red);
	drawThickLine(x + width - 1 - inset, y + inset, x + inset, y + height - 1 - inset, FAILURE_X_WIDTH, red);
	drawFlagLabel(x, y, width, height, label, FAILURE_LABEL_COLOUR);
}

/*****************************************************************************
 * The name in a failure flag, centred in the area: bold text in a small black
 * box with a 2 pixel edge of the same colour (red for a failure, amber for
 * ALIGNING, which has no X)
 *****************************************************************************/
void drawFlagLabel(int x, int y, int width, int height, const char *label, uint32_t colour) {
	canvas->setFont(&FreeSansBold12pt7b);
	int16_t bx, by;
	uint16_t bw, bh;
	canvas->getTextBounds(label, 0, 0, &bx, &by, &bw, &bh);
	const int boxWidth = bw + 14;
	const int boxHeight = bh + 10;
	int boxLeft = x + (width - boxWidth) / 2;
	int boxTop = y + (height - boxHeight) / 2;
	uint16_t edge = rgb565(colour);
	canvas->fillRoundRect(boxLeft, boxTop, boxWidth, boxHeight, 4, rgb565(OUTLINE_COLOUR));
	canvas->drawRoundRect(boxLeft, boxTop, boxWidth, boxHeight, 4, edge);
	canvas->drawRoundRect(boxLeft + 1, boxTop + 1, boxWidth - 2, boxHeight - 2, 3, edge);
	canvas->setTextColor(edge);
	canvas->setCursor(boxLeft + (boxWidth - bw) / 2 - bx, boxTop + (boxHeight - bh) / 2 - by);
	canvas->print(label);
}

/*****************************************************************************
 * A straight line "width" pixels thick with round ends: a long thin
 * rectangle (two triangles) along the line, and a circle at each end
 *****************************************************************************/
void drawThickLine(int x0, int y0, int x1, int y1, int width, uint16_t colour) {
	float dx = x1 - x0, dy = y1 - y0;
	float length = sqrtf(dx * dx + dy * dy);
	if (length < 1) {
		return;
	}
	// half the width, across the line
	float half = width / 2.0;
	int ox = (int)lroundf(-dy / length * half);
	int oy = (int)lroundf(dx / length * half);
	canvas->fillTriangle(x0 + ox, y0 + oy, x1 + ox, y1 + oy, x1 - ox, y1 - oy, colour);
	canvas->fillTriangle(x0 + ox, y0 + oy, x1 - ox, y1 - oy, x0 - ox, y0 - oy, colour);
	canvas->fillCircle(x0, y0, width / 2, colour);
	canvas->fillCircle(x1, y1, width / 2, colour);
}

/*****************************************************************************
 * A failed tape (airspeed on the left, altitude on the right): its band
 * covered in dark grey (as the Pi EFIS), and a red X with the name over the
 * tape window, from the edge of the circle to the band's inner cut
 *****************************************************************************/
void drawFailedTape(bool leftSide, const char *label) {
	uint16_t cover = rgb565(TAPE_COVER_COLOUR);
	const int top = SPEED_TAPE_TOP;			// the two tape windows are the same height
	const int bottom = SPEED_TAPE_BOTTOM;
	for (int y = top; y <= bottom; y++) {
		int inner = tapeBandInner(y);			// the band's inner side on this row
		int edge = rowHalfWidth[y];
		if (leftSide) {
			canvas->drawFastHLine(CENTRE_X - edge, y, edge - inner, cover);
		} else {
			canvas->drawFastHLine(CENTRE_X + inner, y, edge - inner, cover);
		}
	}
	// The X: from the edge of the circle (where it is furthest in, at the top
	// and bottom of the window) to the cut
	int outer = min(rowHalfWidth[top], rowHalfWidth[bottom]) - 2;
	int left, right;
	if (leftSide) {
		left = CENTRE_X - outer;
		right = TAPE_BAND_CUT_X;
	} else {
		left = SCREEN_SIZE - 1 - TAPE_BAND_CUT_X;
		right = CENTRE_X + outer - 1;
	}
	drawFailureFlag(left, top, right - left + 1, bottom - top + 1, label);
}

#ifdef SKY_CHECK_TEST
/*****************************************************************************
 * Draw the sky and ground at fixed attitudes and print a checksum of each
 * picture (FNV-1a over the whole buffer) and the average time of 10 draws.
 * The checksums must not change when drawSkyAndGround() is made faster.
 * Printed a few seconds after start up, so the Mac can catch it.
 *****************************************************************************/
void skyCheckTest() {
	static const float attitudes[][2] = {		// pitch, roll (degrees)
		{ 0, 0 }, { 5, 20 }, { -10, -45 }, { 2.3, -7.7 }, { 0, 90 },
		{ -30, 135 }, { 25, -170 }, { 85, 0 }, { -85, 10 }, { 12, 60 } };
	delay(4000);
	float savedPitch = pitch, savedRoll = roll;
	uint32_t totalMicros = 0;
	for (unsigned a = 0; a < sizeof(attitudes) / sizeof(attitudes[0]); a++) {
		pitch = attitudes[a][0];
		roll = attitudes[a][1];
		uint32_t t = micros();
		for (int n = 0; n < 10; n++) {
			drawSkyAndGround();
		}
		t = micros() - t;
		totalMicros += t;
		const uint16_t *frame = canvas->getFramebuffer();
		uint32_t hash = 2166136261u;
		for (int i = 0; i < SCREEN_SIZE * SCREEN_SIZE; i++) {
			hash = (hash ^ (frame[i] & 0xFF)) * 16777619u;
			hash = (hash ^ (frame[i] >> 8)) * 16777619u;
		}
		Serial.printf("SKY pitch %6.1f roll %6.1f: checksum %08lX, %.2f ms\n", pitch, roll, (unsigned long)hash, t / 10000.0);
	}
	Serial.printf("SKY average %.2f ms\n", totalMicros / 100000.0);
	pitch = savedPitch;
	roll = savedRoll;
}
#endif

#ifdef MEMORY_SPEED_TEST
/*****************************************************************************
 * One-off timings to plan the frame rate work: how fast the frame buffers
 * (in PSRAM) can be written, compared with the chip's own memory, by one core
 * and by both cores at once, and how long the sky and ground take. Printed
 * over USB a few seconds after start up, so the Mac can catch it.
 *****************************************************************************/
static volatile uint32_t testCore0Micros = 0;
static uint16_t *testTarget = nullptr;
static int testPixels = 0;
static SemaphoreHandle_t testStart, testDone;

void testWriter(void *) {
	for (;;) {
		xSemaphoreTake(testStart, portMAX_DELAY);
		uint32_t t = micros();
		for (int i = 0; i < testPixels; i++) testTarget[i] = (uint16_t)i;
		testCore0Micros = micros() - t;
		xSemaphoreGive(testDone);
	}
}

void memorySpeedTest() {
	delay(4000);
	const int pixels = SCREEN_SIZE * SCREEN_SIZE;
	uint16_t *frame = frameBuffers[1];
	uint16_t *strip = (uint16_t *)heap_caps_malloc(SCREEN_SIZE * 20 * 2, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	uint32_t t;

	// 1. memset of a whole frame buffer
	t = micros();
	for (int n = 0; n < 10; n++) memset(frame, n, pixels * 2);
	Serial.printf("TEST memset whole frame (PSRAM): %.1f ms\n", (micros() - t) / 10000.0);

	// 2. one core writing each pixel
	t = micros();
	for (int n = 0; n < 10; n++) for (int i = 0; i < pixels; i++) frame[i] = (uint16_t)(i + n);
	Serial.printf("TEST pixel loop whole frame, 1 core (PSRAM): %.1f ms\n", (micros() - t) / 10000.0);

	// 3. the same into the chip's own memory (a 20 row strip, 24 times)
	t = micros();
	for (int n = 0; n < 10; n++) for (int k = 0; k < 24; k++) for (int i = 0; i < SCREEN_SIZE * 20; i++) strip[i] = (uint16_t)(i + k);
	Serial.printf("TEST pixel loop whole frame, 1 core (internal RAM): %.1f ms\n", (micros() - t) / 10000.0);

	// 4. both cores, each writing half the frame
	testStart = xSemaphoreCreateBinary();
	testDone = xSemaphoreCreateBinary();
	xTaskCreatePinnedToCore(testWriter, "testWriter", 4096, nullptr, 5, nullptr, 0);
	uint32_t total = 0;
	for (int n = 0; n < 10; n++) {
		testTarget = frame + pixels / 2;
		testPixels = pixels / 2;
		t = micros();
		xSemaphoreGive(testStart);
		for (int i = 0; i < pixels / 2; i++) frame[i] = (uint16_t)(i + n);
		xSemaphoreTake(testDone, portMAX_DELAY);
		total += micros() - t;
	}
	Serial.printf("TEST pixel loop whole frame, 2 cores (PSRAM): %.1f ms (core 0 half alone took %.1f ms)\n", total / 10000.0, testCore0Micros / 1000.0);

	// 5. the sky and ground as drawn each frame
	pitch = 5; roll = 20;
	t = micros();
	for (int n = 0; n < 10; n++) drawSkyAndGround();
	Serial.printf("TEST drawSkyAndGround: %.1f ms\n", (micros() - t) / 10000.0);

	heap_caps_free(strip);
}
#endif

/*****************************************************************************
 * The GPS track is shown only when the GPS is working and the aircraft is
 * moving fast enough for the track to mean something (TRACK_MIN_SPEED)
 *****************************************************************************/
bool trackValid() {
	return valid.gps && groundSpeed >= TRACK_MIN_SPEED;
}

/*****************************************************************************
 * How far the inner side of the tape bands is from the middle of the display
 * on row y: the arc of TAPE_BAND_INNER_RADIUS, or the vertical cut at
 * TAPE_BAND_CUT_X where that is further out (as drawSkyAndGround)
 *****************************************************************************/
int tapeBandInner(int y) {
	float dy = y - CENTRE_Y;
	int inner = 0;
	if (fabsf(dy) < TAPE_BAND_INNER_RADIUS) {
		inner = (int)sqrtf(TAPE_BAND_INNER_RADIUS * TAPE_BAND_INNER_RADIUS - dy * dy);
	}
	return max(inner, CENTRE_X - TAPE_BAND_CUT_X);
}

/*****************************************************************************
 * One V-speed tag at row y: a flag over the colour strip with its point at
 * the edge of the circle, pointing left. The inside is see through:
 * whatever is under it is darkened to half (halfDarkenRow), so it can still
 * be made out. A cyan edge and the letter in cyan, bold (drawn twice, a
 * pixel apart: there is no bold small font).
 *****************************************************************************/
void drawVSpeedTag(int y, char letter) {
	uint16_t cyan = rgb565(SETTING_COLOUR);
	const int half = VSPEED_TAG_HEIGHT / 2;
	const int pointX = CENTRE_X - rowHalfWidth[y];			// the edge of the circle on the middle row
	const int bodyLeft = pointX + VSPEED_TAG_POINT;			// where the point starts
	const int right = pointX + VSPEED_TAG_WIDTH;

	// The see through inside, a row at a time: the left side slopes out from
	// the point to the body, never past that row's own edge of the circle
	for (int row = -half; row <= half; row++) {
		int rowLeft = max(pointX + abs(row) * VSPEED_TAG_POINT / half, CENTRE_X - rowHalfWidth[y + row]);
		halfDarkenRow(y + row, rowLeft, right);
	}

	// The cyan edge: the two sides of the point, top, bottom and right
	canvas->drawLine(pointX, y, bodyLeft, y - half, cyan);
	canvas->drawLine(pointX, y, bodyLeft, y + half, cyan);
	canvas->drawFastHLine(bodyLeft, y - half, right - bodyLeft + 1, cyan);
	canvas->drawFastHLine(bodyLeft, y + half, right - bodyLeft + 1, cyan);
	canvas->drawFastVLine(right, y - half, 2 * half + 1, cyan);

	// The letter, centred in the body
	char text[2] = { letter, 0 };
	canvas->setFont(&FreeSans7pt7b);
	int16_t bx, by;
	uint16_t bw, bh;
	canvas->getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
	int textX = bodyLeft + (right - bodyLeft - bw) / 2 - bx;
	int textY = y - bh / 2 - by;
	canvas->setTextColor(cyan);
	canvas->setCursor(textX, textY);
	canvas->print(text);
	canvas->setCursor(textX + 1, textY);
	canvas->print(text);
}

//----------------------------------------------------------------------------
// Darken the pixels of row y from x0 to x1 (both included) to half: each of
// red, green and blue halved, in one shift (the mask stops a bit of one
// colour falling into the next)
//----------------------------------------------------------------------------
void halfDarkenRow(int y, int x0, int x1) {
	x0 = max(x0, 0);
	uint16_t *pixel = canvas->getFramebuffer() + y * SCREEN_SIZE + x0;
	for (int x = x0; x <= x1; x++) {
		*pixel = (*pixel >> 1) & 0x7BEF;
		pixel++;
	}
}

/*****************************************************************************
 * With the airspeed failed the tags cannot be placed: the V-speeds are listed
 * at the foot of the tape instead, highest at the top, in cyan on black (as
 * the Pi EFIS)
 *****************************************************************************/
void drawVSpeedList() {
	const int lineHeight = 13;
	const int bottom = SPEED_TAPE_BOTTOM - 4;
	const int top = bottom - VSPEED_COUNT * lineHeight;
	const int right = TAPE_BAND_CUT_X - 4;
	const int left = right - 44;
	canvas->fillRect(left, top - 3, right - left + 1, bottom - top + 5, rgb565(OUTLINE_COLOUR));
	canvas->setFont(&FreeSans7pt7b);
	canvas->setTextColor(rgb565(SETTING_COLOUR));
	// highest speed first: the table is in rising order
	for (int line = 0; line < VSPEED_COUNT; line++) {
		const VSpeed &v = vspeeds[VSPEED_COUNT - 1 - line];
		char text[12];
		snprintf(text, sizeof(text), "V%c %d", v.letter, v.knots);
		int baseline = top + (line + 1) * lineHeight - 2;
		canvas->setCursor(left + 4, baseline);
		canvas->print(text);
	}
}

/*****************************************************************************
 * Pressure altitude, feet: the altitude the static pressure gives with the
 * standard 29.92 (as the Pi EFIS's altitudeDisplay.mjs)
 *****************************************************************************/
float pressureAltitude() {
	return 145442 * (1 - powf(staticPressure / 1013.25, 0.1902632));
}

/*****************************************************************************
 * Density altitude, feet: the pressure altitude corrected for the outside air
 * temperature's difference from standard (as the Pi EFIS)
 *****************************************************************************/
float densityAltitude() {
	const float lapseRate = 0.0019812;			// K per foot
	const float tempExponent = 0.234960;
	float pa = pressureAltitude();
	float standardK = 288.15 - lapseRate * pa;
	float oatK = oat + 273.15;
	return pa + (standardK / lapseRate) * (1 - powf(standardK / oatK, tempExponent));
}
