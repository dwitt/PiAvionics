/*****************************************************************************
 * BackupEFIS - Round backup EFIS on a 2.1" 480 x 480 display
 *
 * The layout follows the round 3 1/8" style of instrument (attitude in the
 * middle, airspeed tape on the left, altitude tape on the right, heading along
 * the bottom). The data will come from the CAN bus, the same messages the Pi
 * EFIS uses (see CAN Reference/Can Docs.md). For now the data is simulated.
 *
 * Step 1 (this version): the attitude indicator only
 *    - sky and ground, graded as on the Pi EFIS (lighter at the horizon)
 *    - white horizon line and pitch ladder with labels
 *    - bank arc that turns with the horizon, fixed yellow roll pointer
 *    - slip/skid trapezoid under the roll pointer
 *    - yellow aircraft symbol
 *
 * How it draws: every frame is drawn into an off screen canvas (in PSRAM) and
 * then copied to the display in one go, so the display never shows a half
 * drawn frame.
 *****************************************************************************/

/*****************************************************************************
 * Boards used
 * Adafruit Qualia ESP32-S3 for TTL RGB-666 Displays
 * 2.1" 480 x 480 round TTL TFT display (TL021WVC02)
 *
 * Arduino core: esp32:esp32 3.3.x (board: Adafruit Qualia ESP32-S3 RGB666)
 * The 4.0 alpha core does not work with the GFX library.
 *****************************************************************************/

#include <Arduino_GFX_Library.h>	// "GFX Library for Arduino" by moononournation
#include "FreeSansBold12pt7b.h"	// font for the pitch ladder labels

#define VERSION "1.0.3"

/*****************************************************************************
 * Defines to help with debugging
 *****************************************************************************/
#define DEBUG					// Comment out for production code
#define SIMULATE				// Comment out when the data comes from CAN

/*****************************************************************************
 * Create the display objects
 *****************************************************************************/
//----------------------------------------------------------------------------
// The display's setup registers are written over a 3 wire SPI bus that runs
// through the I2C I/O expander on the Qualia board (address 0x3F). The
// expander also switches the backlight.
//----------------------------------------------------------------------------
Arduino_XCA9554SWSPI *expander = new Arduino_XCA9554SWSPI(
	PCA_TFT_RESET, PCA_TFT_CS, PCA_TFT_SCK, PCA_TFT_MOSI, &Wire, 0x3F);

//----------------------------------------------------------------------------
// The picture goes to the display over the parallel RGB bus. The timing
// values are the ones Adafruit uses for this display.
//
// Bounce buffer: the display is fed all the time from the frame buffer in
// PSRAM. When the drawing code is also busy with PSRAM, the feed can fall
// behind and the picture jumps sideways (the left edge shows on the right).
// With a bounce buffer the feed comes from a small buffer in the fast
// internal RAM instead, which is refilled from PSRAM a few rows at a time.
//----------------------------------------------------------------------------
#define BOUNCE_BUFFER_ROWS	10		// rows of the display in each half of the bounce buffer

Arduino_ESP32RGBPanel *rgbpanel = new Arduino_ESP32RGBPanel(
	TFT_DE, TFT_VSYNC, TFT_HSYNC, TFT_PCLK,
	TFT_R1, TFT_R2, TFT_R3, TFT_R4, TFT_R5,
	TFT_G0, TFT_G1, TFT_G2, TFT_G3, TFT_G4, TFT_G5,
	TFT_B1, TFT_B2, TFT_B3, TFT_B4, TFT_B5,
	1 /* hsync_polarity */, 50 /* hsync_front_porch */, 2 /* hsync_pulse_width */, 44 /* hsync_back_porch */,
	1 /* vsync_polarity */, 16 /* vsync_front_porch */, 2 /* vsync_pulse_width */, 18 /* vsync_back_porch */,
	0 /* pclk_active_neg */, GFX_NOT_DEFINED /* prefer_speed */, false /* useBigEndian */,
	0 /* de_idle_high */, 0 /* pclk_idle_high */, 480 * BOUNCE_BUFFER_ROWS /* bounce_buffer_size_px */);

Arduino_RGB_Display *display = new Arduino_RGB_Display(
	480 /* width */, 480 /* height */, rgbpanel, 0 /* rotation */, true /* auto_flush */,
	expander, GFX_NOT_DEFINED /* RST */, TL021WVC02_init_operations, sizeof(TL021WVC02_init_operations));

//----------------------------------------------------------------------------
// Everything is drawn into this canvas, then the canvas is copied to the
// display with canvas->flush(). The canvas is 480 x 480 x 2 bytes (450 KB),
// which is placed in PSRAM.
//----------------------------------------------------------------------------
Arduino_Canvas *canvas = new Arduino_Canvas(480, 480, display);

/*****************************************************************************
 * Display geometry
 * All positions are in pixels. (0,0) is the top left corner of the display,
 * x increases to the right and y increases downwards (as on the Pi EFIS).
 *****************************************************************************/
#define SCREEN_SIZE			480
#define CENTRE_X			240		// centre of the round display
#define CENTRE_Y			240
#define SCREEN_RADIUS		240		// the visible circle

//----------------------------------------------------------------------------
// Attitude indicator
//----------------------------------------------------------------------------
// The number of degrees of pitch from the top to the bottom of the display.
// Used to calculate PITCH_RATIO below (pixels per degree of pitch).
#define PITCH_DEGREES		55.0
#define PITCH_RATIO			(SCREEN_SIZE / PITCH_DEGREES)	// about 8.7 pixels per degree

// The bank arc, its tick marks and the roll pointer
#define BANK_ARC_RADIUS		180		// radius of the bank arc
#define MAJOR_TICK_LENGTH	30		// 30 and 60 degree marks (radius / 6 on the Pi EFIS)
#define MINOR_TICK_LENGTH	15		// 10, 20 and 45 degree marks (radius / 12)
#define ZERO_TRIANGLE_SIZE	20		// white triangle at zero bank, outside the arc
#define ROLL_POINTER_SIZE	25		// fixed yellow triangle, inside the arc

// The pitch ladder is only drawn inside this circle so that it clears the
// bank arc and the roll pointer (as PITCH_MASK_INSET on the Pi EFIS)
#define PITCH_MASK_INSET	30
#define PITCH_MASK_RADIUS	(BANK_ARC_RADIUS - PITCH_MASK_INSET)

// Half lengths of the pitch ladder marks
#define PITCH_10_HALF		45		// every 10 degrees, labelled
#define PITCH_5_HALF		22		// every 5 degrees in between
#define PITCH_2_5_HALF		11		// 2.5 and 7.5 degrees, only near the horizon
#define PITCH_LABEL_GAP		6		// gap between a 10 degree mark and its label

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

// Slip/skid trapezoid, under the roll pointer
#define SLIP_PIXELS_PER_G	120		// sideways movement of the trapezoid per g
#define SLIP_MAX_PIXELS		40		// limit of the sideways movement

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

/*****************************************************************************
 * Define locally global variables
 *****************************************************************************/
//----------------------------------------------------------------------------
// The flight data shown on the display. These will be filled from the CAN
// messages; for now they are simulated (see simulateData()).
// The signs follow the CAN messages and the Pi EFIS:
//    pitch: degrees, positive is nose up
//    roll:  degrees, a positive value turns the picture clockwise on the
//           screen, the same way the Pi EFIS does with the same CAN value
//    slip:  sideways acceleration in g, moves the trapezoid
//----------------------------------------------------------------------------
static float pitch = 0.0;
static float roll = 0.0;
static float slip = 0.0;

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
static uint32_t flushMicros = 0;		// time spent copying the canvas to the display

/*****************************************************************************
 * Setup Code
 *****************************************************************************/
void setup() {
	Serial.begin(115200);
	delay(500);
	Serial.println("BackupEFIS " VERSION);

	//------------------------------------------------------------------------
	// Start the display. The I2C bus to the I/O expander runs at 1 MHz
	// (as in Adafruit's examples). canvas->begin() also starts the display.
	//------------------------------------------------------------------------
	Wire.setClock(1000000);
	if (!canvas->begin()) {
		Serial.println("Display or canvas failed to start");
	}
	expander->pinMode(PCA_TFT_BACKLIGHT, OUTPUT);
	expander->digitalWrite(PCA_TFT_BACKLIGHT, HIGH);
	canvas->fillScreen(rgb565(OUTLINE_COLOUR));	// black outside the circle

	//------------------------------------------------------------------------
	// Prepare the tables used when drawing every frame
	//------------------------------------------------------------------------
	fillGradientTable(skyColours, SKY_HORIZON_COLOUR, SKY_FAR_COLOUR);
	fillGradientTable(groundColours, GROUND_HORIZON_COLOUR, GROUND_FAR_COLOUR);

	for (int y = 0; y < SCREEN_SIZE; y++) {
		float dy = y + 0.5 - CENTRE_Y;
		rowHalfWidth[y] = (int16_t)sqrtf(SCREEN_RADIUS * SCREEN_RADIUS - dy * dy);
	}

	frameTimeStamp = millis();
}

/*****************************************************************************
 * Main Loop
 *****************************************************************************/
void loop() {

#ifdef SIMULATE
	simulateData();
#endif

	// Draw the whole picture into the canvas, back to front
	uint32_t startMicros = micros();
#if SKY_STYLE == SKY_STYLE_FLAT
	drawFlatSkyAndGround();
#else
	drawSkyAndGround();
#endif
	skyMicros += micros() - startMicros;
	drawPitchLadder();
	drawBankArc();
	drawRollPointer();
	drawSlipSkid();
	drawAircraftSymbol();

	// Copy the finished picture to the display
	startMicros = micros();
	canvas->flush();
	flushMicros += micros() - startMicros;

#ifdef DEBUG
	// Print the frame rate once every 5 seconds
	frameCount++;
	if (millis() - frameTimeStamp >= 5000) {
		// frames per second, and the average time per frame for the sky and
		// ground and for the copy to the display, in milliseconds
		Serial.printf("%.1f frames per second, sky and ground %.1f ms, copy to display %.1f ms\n",
			frameCount * 1000.0 / (millis() - frameTimeStamp),
			skyMicros / 1000.0 / frameCount, flushMicros / 1000.0 / frameCount);
		frameCount = 0;
		skyMicros = 0;
		flushMicros = 0;
		frameTimeStamp = millis();
	}
#endif
}

/*****************************************************************************
 * Simulated flight data
 * Slow, smooth movements so the display can be checked without the CAN bus.
 * The periods are different so the combinations keep changing.
 *****************************************************************************/
void simulateData() {
	float seconds = millis() / 1000.0;

	roll = 25.0 * sinf(2 * PI * seconds / 14.0);	// +/- 25 degrees, every 14 s
	pitch = 6.0 * sinf(2 * PI * seconds / 9.0);		// +/- 6 degrees, every 9 s
	slip = 0.15 * sinf(2 * PI * seconds / 5.0);		// +/- 0.15 g, every 5 s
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

//----------------------------------------------------------------------------
// Draw text centred on (x, y), white with a black outline (as the Pi EFIS
// pitch labels). The outline is the text drawn in black one pixel around.
//----------------------------------------------------------------------------
void drawOutlinedText(const char *text, int16_t x, int16_t y) {
	int16_t boxX, boxY;
	uint16_t boxW, boxH;
	canvas->getTextBounds(text, 0, 0, &boxX, &boxY, &boxW, &boxH);

	// cursor position that puts the middle of the text on (x, y)
	int16_t cursorX = x - boxW / 2 - boxX;
	int16_t cursorY = y - boxH / 2 - boxY;

	canvas->setTextColor(rgb565(OUTLINE_COLOUR));
	for (int dx = -1; dx <= 1; dx++) {
		for (int dy = -1; dy <= 1; dy++) {
			if (dx != 0 || dy != 0) {
				canvas->setCursor(cursorX + dx, cursorY + dy);
				canvas->print(text);
			}
		}
	}
	canvas->setTextColor(rgb565(LINE_COLOUR));
	canvas->setCursor(cursorX, cursorY);
	canvas->print(text);
}

/*****************************************************************************
 * Draw the sky and ground with the white horizon line
 *
 * Every pixel inside the circle is coloured by its distance from the horizon,
 * measured across the horizon (so the gradient turns with the roll). Working
 * along a row the distance changes by the same amount for every pixel, so it
 * is kept in fixed point (1/256 pixel) and just added to, which is fast.
 *****************************************************************************/
void drawSkyAndGround() {
	uint16_t *frame = canvas->getFramebuffer();

	float angle = roll * DEG_TO_RAD;
	float c = cosf(angle);
	float s = sinf(angle);

	// How far the horizon is below the centre (wings level), in pixels.
	// Nose up moves the horizon down.
	float horizonOffset = pitch * PITCH_RATIO;

	uint16_t lineColour = rgb565(LINE_COLOUR);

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
		for (int x = xStart; x < xEnd; x++) {
			int32_t whole = distance >> 8;		// whole pixels (rounds down)
			int cell = ditherRow[x & 3];		// this pixel's cell in the dither pattern
			if (whole == 0 || whole == -1) {
				*pixel = lineColour;			// the 2 pixel horizon line
			} else if (whole > 0) {
				*pixel = groundColours[whole < GRADIENT_STEPS ? whole : GRADIENT_STEPS - 1][cell];
			} else {
				int up = -whole;
				*pixel = skyColours[up < GRADIENT_STEPS ? up : GRADIENT_STEPS - 1][cell];
			}
			pixel++;
			distance += stepPerPixel;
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

	canvas->setFont(&FreeSansBold12pt7b);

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

		// Skip marks that are not fully inside the mask circle
		float reach = (halfLength == PITCH_10_HALF) ? halfLength + 40 : halfLength;
		if (y * y + reach * reach > PITCH_MASK_RADIUS * PITCH_MASK_RADIUS) {
			continue;
		}

		int16_t x0, y0, x1, y1;
		rollToScreen(-halfLength, y, x0, y0);
		rollToScreen(halfLength, y, x1, y1);
		drawWideLine(x0, y0, x1, y1, lineColour);

		// Labels on both sides of the 10 degree marks. The text is not
		// turned with the roll (the GFX library cannot rotate text), it is
		// moved to the turned position.
		if (halfLength == PITCH_10_HALF) {
			char label[4];
			snprintf(label, sizeof(label), "%d", absTenths / 10);
			int16_t lx, ly;
			rollToScreen(-(halfLength + PITCH_LABEL_GAP + 14), y, lx, ly);
			drawOutlinedText(label, lx, ly);
			rollToScreen(halfLength + PITCH_LABEL_GAP + 14, y, lx, ly);
			drawOutlinedText(label, lx, ly);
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

	// The arc, as short lines every 2 degrees
	for (int degrees = -60; degrees < 60; degrees += 2) {
		float a0 = degrees * DEG_TO_RAD;
		float a1 = (degrees + 2) * DEG_TO_RAD;
		rollToScreen(BANK_ARC_RADIUS * sinf(a0), -BANK_ARC_RADIUS * cosf(a0), x0, y0);
		rollToScreen(BANK_ARC_RADIUS * sinf(a1), -BANK_ARC_RADIUS * cosf(a1), x1, y1);
		drawWideLine(x0, y0, x1, y1, lineColour);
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
		drawWideLine(x0, y0, x1, y1, lineColour);
		if (major) {
			// major marks are 3 pixels wide on the Pi EFIS
			canvas->drawLine(x0 - 1, y0, x1 - 1, y1, lineColour);
		}
	}

	// The zero triangle: point on the arc, base outside it
	int16_t tipX, tipY, leftX, leftY, rightX, rightY;
	rollToScreen(0, -BANK_ARC_RADIUS, tipX, tipY);
	rollToScreen(-ZERO_TRIANGLE_SIZE / 2, -BANK_ARC_RADIUS - ZERO_TRIANGLE_SIZE, leftX, leftY);
	rollToScreen(ZERO_TRIANGLE_SIZE / 2, -BANK_ARC_RADIUS - ZERO_TRIANGLE_SIZE, rightX, rightY);
	canvas->fillTriangle(tipX, tipY, leftX, leftY, rightX, rightY, lineColour);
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

	canvas->fillTriangle(CENTRE_X, tipY, CENTRE_X - half, baseY, CENTRE_X + half, baseY, rgb565(POINTER_COLOUR));
	canvas->drawTriangle(CENTRE_X, tipY, CENTRE_X - half, baseY, CENTRE_X + half, baseY, rgb565(OUTLINE_COLOUR));
}

/*****************************************************************************
 * Draw the slip/skid trapezoid
 * A white trapezoid just under the roll pointer, the same width as the base
 * of the pointer. It moves sideways with the slip (sideways acceleration).
 *****************************************************************************/
void drawSlipSkid() {
	int16_t offset = (int16_t)lroundf(slip * SLIP_PIXELS_PER_G);
	offset = constrain(offset, -SLIP_MAX_PIXELS, SLIP_MAX_PIXELS);

	int16_t top = CENTRE_Y - BANK_ARC_RADIUS + ROLL_POINTER_SIZE + 3;	// 3 pixel gap under the pointer
	int16_t height = 7;
	int16_t topHalf = ROLL_POINTER_SIZE / 2;		// top edge as wide as the pointer base
	int16_t bottomHalf = topHalf + 4;				// bottom edge a little wider
	int16_t x = CENTRE_X + offset;

	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t black = rgb565(OUTLINE_COLOUR);

	// The trapezoid is filled as two triangles, then outlined
	canvas->fillTriangle(x - topHalf, top, x + topHalf, top, x + bottomHalf, top + height, white);
	canvas->fillTriangle(x - topHalf, top, x + bottomHalf, top + height, x - bottomHalf, top + height, white);
	canvas->drawLine(x - topHalf, top, x + topHalf, top, black);
	canvas->drawLine(x + topHalf, top, x + bottomHalf, top + height, black);
	canvas->drawLine(x + bottomHalf, top + height, x - bottomHalf, top + height, black);
	canvas->drawLine(x - bottomHalf, top + height, x - topHalf, top, black);
}

/*****************************************************************************
 * Draw the aircraft symbol
 * A yellow chevron (an upside down V) with its point at the centre of the
 * display, outlined in black. Each wing is a four sided shape, filled as
 * two triangles.
 *****************************************************************************/
void drawAircraftSymbol() {
	uint16_t yellow = rgb565(POINTER_COLOUR);
	uint16_t black = rgb565(OUTLINE_COLOUR);

	// Corners of the right wing, relative to the centre. The left wing is the
	// mirror image.
	const int16_t tipY = 0;			// the point of the chevron
	const int16_t innerY = 12;		// where the underside of the chevron meets in the middle
	const int16_t wingX = 80;		// wing tip, across
	const int16_t wingY = 28;		// wing tip, down
	const int16_t wingInnerX = 52;	// inner corner of the wing tip

	for (int side = -1; side <= 1; side += 2) {
		int16_t ax = CENTRE_X, ay = CENTRE_Y + tipY;
		int16_t bx = CENTRE_X + side * wingX, by = CENTRE_Y + wingY;
		int16_t cx = CENTRE_X + side * wingInnerX, cy = CENTRE_Y + wingY;
		int16_t dx = CENTRE_X, dy = CENTRE_Y + innerY;

		canvas->fillTriangle(ax, ay, bx, by, cx, cy, yellow);
		canvas->fillTriangle(ax, ay, cx, cy, dx, dy, yellow);

		canvas->drawLine(ax, ay, bx, by, black);
		canvas->drawLine(bx, by, cx, cy, black);
		canvas->drawLine(cx, cy, dx, dy, black);
	}
}
