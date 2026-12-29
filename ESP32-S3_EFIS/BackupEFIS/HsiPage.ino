/*****************************************************************************
 * HsiPage.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The HSI: a compass that fills the display, laid out as the GI 275's HSI
 * page, with the Pi EFIS's symbols and colours (hsi.mjs). The heading is at the
 * top, the aircraft in the middle, and the values stand inside the compass:
 *    upper left    GPS ground speed
 *    upper right   GPS track
 *    lower right   the wind: where it blows from and its speed, with an arrow the
 *                  way it blows, seen from the aircraft (WindEstimate.h)
 *    between the ground speed and the track   the GPS fix
 *    bottom        the warnings and cautions (InstrumentStatus.ino)
 *    under the heading   the heading bug, only while the knob sets it
 * The magenta diamond on the compass is the GPS track, the cyan bug the heading
 * bug.
 *
 * While the Pi EFIS flies a flight plan it sends the active waypoint (NavData.h):
 *    lower left    the waypoint and the distance to it
 *    upper right   the course (DTK) in place of the track
 *    the middle    the course needle, as the Pi's: its middle moves sideways to
 *                  where the course is (two dots: the scale shown at the bottom),
 *                  with a triangle for TO or FROM; and the cyan bearing
 *                  pointer, straight at the waypoint
 * When it stops they all go, and this is a plain heading indicator again.
 *
 * The knob has one item here, the heading bug, so a turn sets it with no push first
 * (UserInput.ino).
 *
 * Without a heading there is no compass, only a red X; with the heading from the
 * gyro alone it is dimmed under the X, and with the IMU aligning it says so.
 *****************************************************************************/

#define HSI_RADIUS			238		// where the ticks start, just inside the edge of the display
#define HSI_MAJOR_TICK		16		// every 10 degrees, white, 3 wide (as the Pi's)
#define HSI_MINOR_TICK		10		// every 5 degrees, a darker grey, 2 wide (as the Pi's)
#define HSI_MINOR_COLOUR	0x999999
#define HSI_LABEL_RADIUS	208		// the middle of the numbers and letters
#define HSI_LABEL_SCALE		0.8f	// of the 18 point fonts they are drawn from
#define HSI_ARROW_HALF_WIDTH	10	// the arrow at the top edge, pointing down at the heading
#define HSI_ARROW_DEPTH		11
#define HSI_BUG_HALF_WIDTH	20
#define HSI_BUG_DEPTH		18
#define HSI_BUG_NOTCH		12		// how deep the V is, and half its opening: the arrow fits in it with a black gap
#define HSI_BOX_TOP			74		// the heading box (HDG_BOX_HEIGHT, HDG_BOX_HALF_WIDTH)
// The four boxes of values stand around the ring, all the same distance from it: any further out and the lower
// two would cover the needles' heads (David)
#define HSI_VALUE_SIDE		50		// from the middle of the display to their inner sides
#define HSI_VALUE_ABOVE		65		// and to the bottom of the upper two and the top of the lower two
#define HSI_VALUE_HEIGHT	45
#define HSI_BOX_EDGE		0x666666	// the grey edges of these and of the heading box, 2 pixels, as the Pi's
#define HSI_BOX_CORNER		8
#define HSI_SCALE_Y			338		// the CDI's scale
#define HSI_FIX_Y			150		// the GPS fix, between the ground speed and the track (David)
#define HSI_WARNINGS_TOP	350		// the first warning, under the CDI's scale; the others go under it (David)
#define HSI_BUG_NUMBER_TOP	110		// the heading bug's number, under the heading box
#define HSI_BUG_NUMBER_HEIGHT	26
#define HSI_BUG_NUMBER_HALF	32
#define HSI_CDI_RADIUS		80		// the ring: the needle's middle is inside this, its head and tail outside
#define HSI_NEEDLE_TIP		190		// its head and its tail end inside the numbers, as the Pi's (David)
#define HSI_NEEDLE_WIDTH	5
#define HSI_BEARING_COLOUR	0x00FFFF	// as the Pi's
#define HSI_CDI_BAR			71		// half the length of the bar, which stays inside the ring as it moves sideways
#define HSI_CDI_DOT			32		// from dot to dot: two are the full scale
#define HSI_DIM				0.38f	// a gyro only heading (as the Pi EFIS)

static WindEstimate wind;

// Every frame, whatever is shown, so that the wind is there when the HSI is chosen
void updateWind() {
	static uint32_t last = 0;
	const uint32_t now = millis();
	wind.update(valid.gps && valid.trueAirspeed && valid.heading && !headingStatus.flag,
		groundSpeed, track, trueAirspeed, heading, turnRate, (now - last) / 1000.0f);
	last = now;
}

//----------------------------------------------------------------------------
// Drawing with smooth edges: the compass turns all the time, and plain lines
// and letters would shimmer. It is thousands of pixels a frame, so the sums for
// each pixel are in whole numbers: 65536ths of a pixel (FIXED_ONE)
//----------------------------------------------------------------------------
#define FIXED_ONE		65536

// Mix a colour into a pixel: cover 0 (none of it) to 32 (all)
static inline void blendPixel(uint16_t &pixel, uint16_t colour, int cover) {
	if (cover <= 0) return;
	if (cover >= 32) {
		pixel = colour;
		return;
	}
	const int r = pixel >> 11, g = (pixel >> 5) & 0x3F, b = pixel & 0x1F;
	pixel = (r + (((colour >> 11) - r) * cover) / 32) << 11
		| (g + ((((colour >> 5) & 0x3F) - g) * cover) / 32) << 5
		| (b + (((colour & 0x1F) - b) * cover) / 32);
}

// A circle, "width" thick
void drawSmoothCircle(float x0, float y0, float radius, float width, uint16_t colour) {
	const float outer = radius + width / 2 + 0.5f, inner = max(0.0f, radius - width / 2 - 0.5f);
	const int top = max(0, (int)ceilf(y0 - outer)), bottom = min(SCREEN_SIZE - 1, (int)floorf(y0 + outer));
	for (int y = top; y <= bottom; y++) {
		uint16_t *row = canvas->getFramebuffer() + y * SCREEN_SIZE;
		const float up = (y - y0) * (y - y0);
		const float from = up < inner * inner ? sqrtf(inner * inner - up) : 0, to = sqrtf(max(0.0f, outer * outer - up));
		auto dots = [&](int left, int right) {
			for (int x = max(0, left); x <= min(SCREEN_SIZE - 1, right); x++) {
				const float distance = fabsf(sqrtf((x - x0) * (x - x0) + up) - radius);
				blendPixel(row[x], colour, min(1.0f, width / 2 + 0.5f - distance) * 32);
			}
		};
		const int leftEnd = floorf(x0 - from);
		dots(ceilf(x0 - to), leftEnd);
		dots(max(leftEnd + 1, (int)ceilf(x0 + from)), floorf(x0 + to));
	}
}

// A straight line with square ends
void drawSmoothLine(float x0, float y0, float x1, float y1, float width, uint16_t colour) {
	const float length = hypotf(x1 - x0, y1 - y0);
	if (length == 0) return;
	const float ux = (x1 - x0) / length, uy = (y1 - y0) / length;
	const float margin = width / 2 + 1;
	const int left = max(0, (int)floorf(min(x0, x1) - margin)), right = min(SCREEN_SIZE - 1, (int)ceilf(max(x0, x1) + margin));
	const int top = max(0, (int)floorf(min(y0, y1) - margin)), bottom = min(SCREEN_SIZE - 1, (int)ceilf(max(y0, y1) + margin));
	const int stepAlong = ux * FIXED_ONE, stepAcross = -uy * FIXED_ONE;
	const int halfWidth = (width / 2 + 0.5f) * FIXED_ONE, fixedLength = length * FIXED_ONE;
	for (int y = top; y <= bottom; y++) {
		uint16_t *row = canvas->getFramebuffer() + y * SCREEN_SIZE;
		int along = ((left - x0) * ux + (y - y0) * uy) * FIXED_ONE, across = ((y - y0) * ux - (left - x0) * uy) * FIXED_ONE;
		for (int x = left; x <= right; x++, along += stepAlong, across += stepAcross) {
			const int side = halfWidth - abs(across);
			const int end = min(along, fixedLength - along) + FIXED_ONE / 2;
			if (side <= 0 || end <= 0) continue;
			blendPixel(row[x], colour, ((min(side, FIXED_ONE) >> 11) * (min(end, FIXED_ONE) >> 11)) >> 5);
		}
	}
}

// The compass's numbers and letters, each drawn once into a small picture with an
// empty border of a pixel
static HsiLabel hsiLabels[12];			// every 30 degrees

void prepareHsiLabels() {
	const char *const texts[12] = { "N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33" };
	for (int i = 0; i < 12; i++) {
		const GFXfont *font = i % 3 == 0 ? &FreeSansBold18pt7b : &FreeSans18pt7b;
		int16_t bx, by;
		uint16_t bw, bh;
		canvas->setFont(font);
		canvas->getTextBounds(texts[i], 0, 0, &bx, &by, &bw, &bh);
		HsiLabel &label = hsiLabels[i];
		label.width = bw + 2;
		label.height = bh + 2;
		label.dots = (uint8_t *)calloc(label.width * label.height, 1);
		if (label.dots == NULL) continue;
		forEachTextDot(texts[i], 1 - bx, 1 - by, font, [&](int x, int y) {
			if (x >= 0 && y >= 0 && x < label.width && y < label.height) label.dots[y * label.width + x] = 1;
		});
	}
}

// One of them, turned, with its middle at (cx, cy): for each pixel, what is there in the picture
void drawTurnedLabel(const HsiLabel &label, float cx, float cy, float s, float c, uint16_t colour) {
	if (label.dots == NULL) return;
	const int reach = ceilf(hypotf(label.width, label.height) / 2 * HSI_LABEL_SCALE);
	const int left = max(0, (int)cx - reach), right = min(SCREEN_SIZE - 1, (int)cx + reach);
	const int top = max(0, (int)cy - reach), bottom = min(SCREEN_SIZE - 1, (int)cy + reach);
	const int stepX = c / HSI_LABEL_SCALE * FIXED_ONE, stepY = -s / HSI_LABEL_SCALE * FIXED_ONE;
	const unsigned lastX = (label.width - 1) * FIXED_ONE, lastY = (label.height - 1) * FIXED_ONE;
	for (int y = top; y <= bottom; y++) {
		uint16_t *row = canvas->getFramebuffer() + y * SCREEN_SIZE;
		const float dx = (left - cx) / HSI_LABEL_SCALE, dy = (y - cy) / HSI_LABEL_SCALE;
		int px = (dx * c + dy * s + (label.width - 1) / 2.0f) * FIXED_ONE, py = (dy * c - dx * s + (label.height - 1) / 2.0f) * FIXED_ONE;
		for (int x = left; x <= right; x++, px += stepX, py += stepY) {
			if ((unsigned)px >= lastX || (unsigned)py >= lastY) continue;		// outside the picture (below 0 is a large unsigned number)
			const uint8_t *dot = label.dots + (py >> 16) * label.width + (px >> 16), *below = dot + label.width;
			const int fx = (px >> 11) & 31, fy = (py >> 11) & 31;				// 32nds of a dot
			blendPixel(row[x], colour, ((dot[0] * (32 - fx) + dot[1] * fx) * (32 - fy) + (below[0] * (32 - fx) + below[1] * fx) * fy) >> 5);
		}
	}
}

//----------------------------------------------------------------------------
// The compass and what is on it
//----------------------------------------------------------------------------
// A colour at "part" of its brightness
uint16_t dimmed(uint32_t colour, float part) {
	return rgb565((uint32_t)((colour >> 16) * part) << 16 | (uint32_t)(((colour >> 8) & 0xFF) * part) << 8 | (uint32_t)((colour & 0xFF) * part));
}

void drawCompassRose(float brightness) {
	const uint16_t white = dimmed(LINE_COLOUR, brightness), grey = dimmed(TAPE_TICK_COLOUR, brightness), minor = dimmed(HSI_MINOR_COLOUR, brightness);
	for (int degrees = 0; degrees < 360; degrees += 5) {
		const float a = (degrees - heading) * DEG_TO_RAD, s = sinf(a), c = cosf(a);
		const bool major = degrees % 10 == 0;
		const float inner = HSI_RADIUS - (major ? HSI_MAJOR_TICK : HSI_MINOR_TICK);
		drawSmoothLine(CENTRE_X + inner * s, CENTRE_Y - inner * c, CENTRE_X + HSI_RADIUS * s, CENTRE_Y - HSI_RADIUS * c,
			major ? 3 : 2, major ? white : minor);
		if (degrees % 30 == 0) {
			drawTurnedLabel(hsiLabels[degrees / 30], CENTRE_X + HSI_LABEL_RADIUS * s, CENTRE_Y - HSI_LABEL_RADIUS * c, s, c,
				degrees % 90 == 0 ? white : grey);
		}
	}
}

// A point on something that is drawn at the top of the compass and turned to "offset" degrees from the heading: x to the
// right, r from the middle of the display
struct TurnedFrame {
	float s, c;
	TurnedFrame(float offset) : s(sinf(offset * DEG_TO_RAD)), c(cosf(offset * DEG_TO_RAD)) {}
	int x(float px, float r) const { return lroundf(CENTRE_X + px * c + r * s); }
	int y(float px, float r) const { return lroundf(CENTRE_Y + px * s - r * c); }
};

// The heading bug, at the edge of the display with its V open outwards, so that the arrow fits in it when they are
// aligned (as on the Pi's HSI): black, then the cyan smaller. The V is clear, the compass shows through it
void drawHsiBug(float brightness) {
	const TurnedFrame f(headingBug - heading);
	auto triangle = [&](float x0, float r0, float x1, float r1, float x2, float r2, uint16_t colour) {
		canvas->fillTriangle(f.x(x0, r0), f.y(x0, r0), f.x(x1, r1), f.y(x1, r1), f.x(x2, r2), f.y(x2, r2), colour);
	};
	auto shape = [&](float in, uint16_t colour) {
		const float outer = HSI_RADIUS, inner = HSI_RADIUS - HSI_BUG_DEPTH + in, tip = HSI_RADIUS - HSI_BUG_NOTCH;
		for (int side = -1; side <= 1; side += 2) {
			// the half on this side of the V, as a fan from its inner corner
			const float corner = side * (HSI_BUG_HALF_WIDTH - in), notch = side * HSI_BUG_NOTCH;
			triangle(corner, inner, corner, outer, notch, outer, colour);
			triangle(corner, inner, notch, outer, 0, tip, colour);
			triangle(corner, inner, 0, tip, 0, inner, colour);
		}
	};
	shape(0, rgb565(OUTLINE_COLOUR));
	shape(BUG_BORDER, dimmed(SETTING_COLOUR, brightness));
}

// The arrow at the top edge of the display: the heading is under its point
void drawHsiArrow() {
	const int half = HSI_ARROW_HALF_WIDTH, tip = CENTRE_Y - HSI_RADIUS - 2 + HSI_ARROW_DEPTH;
	canvas->fillTriangle(CENTRE_X - half - 2, 0, CENTRE_X + half + 2, 0, CENTRE_X, tip + 2, rgb565(OUTLINE_COLOUR));
	canvas->fillTriangle(CENTRE_X - half, 0, CENTRE_X + half, 0, CENTRE_X, tip, rgb565(LINE_COLOUR));
}

// The GPS track: the EFIS's magenta diamond
void drawHsiTrack(float brightness) {
	const TurnedFrame f(track - heading);
	auto diamond = [&](int more, uint16_t colour) {
		const int half = TRACK_DIAMOND_HALF_WIDTH + more, tall = TRACK_DIAMOND_HALF_HEIGHT + more;
		const float middle = HSI_RADIUS - 2 - TRACK_DIAMOND_HALF_HEIGHT;
		for (int end = -1; end <= 1; end += 2) {
			canvas->fillTriangle(f.x(0, middle + end * tall), f.y(0, middle + end * tall), f.x(-half, middle), f.y(-half, middle),
				f.x(half, middle), f.y(half, middle), colour);
		}
	};
	diamond(1, rgb565(OUTLINE_COLOUR));
	diamond(0, dimmed(TREND_COLOUR, brightness));
}

// The bearing pointer (hsi.mjs _createBearingPointer):
// its lines run just outside the course needle, so that both show when they are in line
void drawHsiBearing(float brightness) {
	const TurnedFrame f(navData.bearing - heading);
	const uint16_t cyan = dimmed(HSI_BEARING_COLOUR, brightness);
	auto line = [&](float x0, float r0, float x1, float r1) {
		drawSmoothLine(CENTRE_X + x0 * f.c + r0 * f.s, CENTRE_Y + x0 * f.s - r0 * f.c, CENTRE_X + x1 * f.c + r1 * f.s, CENTRE_Y + x1 * f.s - r1 * f.c,
			2, cyan);
	};
	const float x = HSI_NEEDLE_WIDTH / 2.0f + 1, start = HSI_CDI_RADIUS + 5, tail = -HSI_NEEDLE_TIP - 1;
	const float tip = HSI_NEEDLE_TIP + 2, back = HSI_NEEDLE_TIP - 19, half = 14;
	for (int side = -1; side <= 1; side += 2) {
		line(side * x, start, side * x, tip - x * (tip - back) / half);
		line(0, tip, side * half, back);
		line(side * x, -start, side * x, tail);
	}
	line(-x, tail, x, tail);
}

// The course needle, "part" 0: its head and tail, outside the ring; 1: the ring with the CDI, which goes in front of
// the values (hsi.mjs _createCoursePointer)
void drawHsiNeedle(float brightness, int part) {
	const TurnedFrame f(navData.course - heading);
	const uint16_t magenta = dimmed(TREND_COLOUR, brightness), grey = dimmed(TAPE_TICK_COLOUR, brightness);
	auto line = [&](float x, float r0, float r1) {
		drawSmoothLine(CENTRE_X + x * f.c + r0 * f.s, CENTRE_Y + x * f.s - r0 * f.c, CENTRE_X + x * f.c + r1 * f.s, CENTRE_Y + x * f.s - r1 * f.c,
			HSI_NEEDLE_WIDTH, magenta);
	};
	auto arrow = [&](float tip, float base, float half) {
		canvas->fillTriangle(f.x(0, tip), f.y(0, tip), f.x(-half, base), f.y(-half, base), f.x(half, base), f.y(half, base), magenta);
	};
	if (part == 0) {
		line(0, HSI_CDI_RADIUS + 5, HSI_NEEDLE_TIP - 17);
		arrow(HSI_NEEDLE_TIP, HSI_NEEDLE_TIP - 18, 12);
		line(0, -HSI_CDI_RADIUS - 5, -HSI_NEEDLE_TIP);
		return;
	}
	drawSmoothCircle(CENTRE_X, CENTRE_Y, HSI_CDI_RADIUS, 2, grey);
	for (int dot = -2; dot <= 2; dot++) {
		if (dot == 0) continue;							// (the aircraft)
		drawSmoothCircle(CENTRE_X + dot * HSI_CDI_DOT * f.c, CENTRE_Y + dot * HSI_CDI_DOT * f.s, 4.5f, 2, grey);
	}
	const float x = navData.deflection() * 2 * HSI_CDI_DOT, corner = fabsf(x) + HSI_NEEDLE_WIDTH / 2.0f, inside = HSI_CDI_RADIUS - 2;
	const float half = min((float)HSI_CDI_BAR, sqrtf(inside * inside - corner * corner));
	line(x, -half, half);
	if (navData.to) arrow(50, 34, 9);
	else arrow(-50, -34, 9);
}

// The aircraft from above, in the middle (hsi.mjs _createAircraftSymbol)
void drawHsiAircraft() {
	const uint16_t white = rgb565(LINE_COLOUR);
	auto four = [&](int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3) {
		canvas->fillTriangle(CENTRE_X + x0, CENTRE_Y + y0, CENTRE_X + x1, CENTRE_Y + y1, CENTRE_X + x2, CENTRE_Y + y2, white);
		canvas->fillTriangle(CENTRE_X + x0, CENTRE_Y + y0, CENTRE_X + x2, CENTRE_Y + y2, CENTRE_X + x3, CENTRE_Y + y3, white);
	};
	canvas->fillTriangle(CENTRE_X, CENTRE_Y - 24, CENTRE_X - 4, CENTRE_Y - 16, CENTRE_X + 4, CENTRE_Y - 16, white);
	canvas->fillRect(CENTRE_X - 4, CENTRE_Y - 16, 9, 31, white);
	four(-4, 14, 4, 14, 2, 20, -2, 20);
	for (int side = -1; side <= 1; side += 2) {
		four(side * 4, -5, side * 22, 5, side * 20, 9, side * 4, 3);			// a wing
		four(side * 3, 12, side * 14, 18, side * 13, 20, side * 3, 17);		// a half of the tail
	}
}

//----------------------------------------------------------------------------
// The values
//----------------------------------------------------------------------------
// A direction as it is shown: 001 to 360
void directionText(char *text, size_t size, float degrees, bool known) {
	int whole = ((int)lroundf(degrees) % 360 + 360) % 360;
	if (known) snprintf(text, size, "%03d", whole == 0 ? 360 : whole);
	else snprintf(text, size, "---");
}

// The black behind a block of values, which covers the compass and the needles, with rounded corners
void clearHsiBlock(int x, int y, int width, int height) {
	const int corner = min(HSI_BOX_CORNER, height / 2);
	canvas->fillRoundRect(x, y, width, height, corner, rgb565(OUTLINE_COLOUR));
#ifdef HSI_BLOCKS_TEST
	canvas->drawRoundRect(x, y, width, height, corner, rgb565(CAUTION_COLOUR));
#endif
}

// One of the four boxes around the ring: side -1 left, 1 right; row -1 upper, 1 lower. Gives its left and top
void drawHsiBox(int side, int row, int width, int &left, int &top) {
	left = side < 0 ? CENTRE_X - HSI_VALUE_SIDE - width + 1 : CENTRE_X + HSI_VALUE_SIDE;
	top = row < 0 ? CENTRE_Y - HSI_VALUE_ABOVE - HSI_VALUE_HEIGHT + 1 : CENTRE_Y + HSI_VALUE_ABOVE;
	clearHsiBlock(left, top, width, HSI_VALUE_HEIGHT);
#ifndef HSI_BLOCKS_TEST
	for (int i = 0; i < 2; i++) {
		canvas->drawRoundRect(left + i, top + i, width - 2 * i, HSI_VALUE_HEIGHT - 2 * i, HSI_BOX_CORNER - i, rgb565(HSI_BOX_EDGE));
	}
#endif
}

// A small label over a value, in a box (the red X and the needles pass behind it). The box is always wide enough for
// "widest", so that it does not change with the value
void drawHsiValue(int side, int row, const char *label, const char *value, const char *widest, const char *unit, bool degree) {
	const uint16_t magenta = rgb565(GPS_TEXT_COLOUR);
	const int valueWidth = textAdvance(&FreeSans14pt7b, value);
	const int unitWidth = degree ? 8 : textAdvance(&FreeSans7pt7b, unit) + 3;
	const int boxWidth = max(valueWidth, textAdvance(&FreeSans14pt7b, widest)) + unitWidth + 12;
	int boxLeft, top;
	drawHsiBox(side, row, boxWidth, boxLeft, top);
	const int x = boxLeft + boxWidth / 2, left = x - (valueWidth + unitWidth) / 2, baseline = top + 38;
	textMidAt(&FreeSans7pt7b, x, top + 9, label, rgb565(TAPE_TEXT_COLOUR));
	textAt(&FreeSans14pt7b, left, baseline, value, magenta);
	if (degree && value[0] != '-') degreeAt(left + valueWidth + 4, baseline - 17, magenta);
	if (!degree) textAt(&FreeSans7pt7b, left + valueWidth + 3, baseline, unit, magenta);
}

void drawHsiWind(int side, int row) {
	const uint16_t white = rgb565(LINE_COLOUR);
	char text[8];
	int left, top;
	drawHsiBox(side, row, 88, left, top);
	const int x = left + 44, y = top + 22;
	const int knots = lroundf(wind.speed);
	const bool blowing = wind.known && knots >= 1;		// the direction of a calm wind means nothing
	directionText(text, sizeof(text), wind.from, blowing);
	const int textLeft = x - 8;
	textAt(&FreeSans12pt7b, textLeft, y - 2, text, white);
	if (blowing) degreeAt(textLeft + textAdvance(&FreeSans12pt7b, text) + 4, y - 16, white);
	if (wind.known) snprintf(text, sizeof(text), "%d", knots);
	else snprintf(text, sizeof(text), "--");
	textAt(&FreeSans12pt7b, textLeft, y + 18, text, white);
	textAt(&FreeSans7pt7b, textLeft + textAdvance(&FreeSans12pt7b, text) + 3, y + 18, "KT", white);
	if (blowing) {
		const float a = (wind.from + 180 - heading) * DEG_TO_RAD, s = sinf(a), c = cosf(a);
		const float ax = x - 27, ay = y;
		drawSmoothLine(ax - 12 * s, ay + 12 * c, ax + 5 * s, ay - 5 * c, 3, white);
		canvas->fillTriangle(lroundf(ax + 14 * s), lroundf(ay - 14 * c), lroundf(ax + 4 * s + 7 * c), lroundf(ay - 4 * c + 7 * s),
			lroundf(ax + 4 * s - 7 * c), lroundf(ay - 4 * c - 7 * s), white);
	}
}

// The heading bug's number, under the heading, only while the knob sets it (UserInput.ino)
void drawHsiBugNumber() {
	if (!knobEditing) return;
	const uint16_t cyan = rgb565(SETTING_COLOUR);
	const int y = HSI_BUG_NUMBER_TOP + HSI_BUG_NUMBER_HEIGHT / 2;
	clearHsiBlock(CENTRE_X - HSI_BUG_NUMBER_HALF, HSI_BUG_NUMBER_TOP, 2 * HSI_BUG_NUMBER_HALF + 1, HSI_BUG_NUMBER_HEIGHT);
	if (valueFlashedOff(ITEM_HEADING_BUG)) return;		// (it flashes while a long press is held)
	char text[4];
	const bool syncShown = headingSyncShown(), known = headingBugSet || syncShown;	// (the heading it will be set to)
	directionText(text, sizeof(text), syncShown ? heading : headingBug, known);
	const int width = textAdvance(&FreeSans12pt7b, text), left = CENTRE_X - (width + (known ? 8 : 0)) / 2;
	textAt(&FreeSans12pt7b, left, y + 8, text, cyan);
	if (known) degreeAt(left + width + 3, y - 6, cyan);
}

// Everything black, a row at a time and only the circle that shows (with a few pixels to spare): fillScreen() goes pixel
// by pixel over the whole square, which was half the time of a frame (21 ms)
void blankHsi() {
	for (int y = 0; y < SCREEN_SIZE; y++) {
		const int half = min(rowHalfWidth[y] + 4, SCREEN_SIZE / 2);
		memset(canvas->getFramebuffer() + y * SCREEN_SIZE + CENTRE_X - half, 0, 2 * half * sizeof(uint16_t));		// (0 is black)
	}
}

/*****************************************************************************
 * Draw the HSI into the canvas, back to front
 *****************************************************************************/
void drawHsiPage() {
	char text[8];
	blankHsi();

	const float brightness = headingStatus.dim ? HSI_DIM : 1;
	const bool navigating = navData.valid(millis());
	if (headingStatus.show) {
		if (navigating) {									// (under the numbers)
			drawHsiBearing(brightness);
			drawHsiNeedle(brightness, 0);
			if (headingStatus.flag) drawHsiNeedle(brightness, 1);	// (under the red X)
		}
		drawCompassRose(brightness);
		if (headingBugSet) drawHsiBug(brightness);
	}
	drawHsiArrow();
	if (headingStatus.show && trackValid()) drawHsiTrack(brightness);
	if (headingStatus.flag) {
		drawFailureFlag(90, 110, 300, 260, "HDG");
	} else if (!headingStatus.show) {
		drawFlagLabel(90, 110, 300, 260, "ALIGNING", CAUTION_COLOUR);
	}

	// The heading
	const int half = HDG_BOX_HALF_WIDTH;
	canvas->fillRect(CENTRE_X - half, HSI_BOX_TOP, 2 * half + 1, HDG_BOX_HEIGHT + 1, rgb565(POINTER_BOX_COLOUR));
	for (int i = 0; i < 2; i++) {
		canvas->drawRect(CENTRE_X - half + i, HSI_BOX_TOP + i, 2 * (half - i) + 1, HDG_BOX_HEIGHT + 1 - 2 * i, rgb565(HSI_BOX_EDGE));
	}
	drawHeadingNumber(HSI_BOX_TOP, headingStatus.show, dimmed(LINE_COLOUR, brightness));

	if (valid.gps) snprintf(text, sizeof(text), "%d", (int)lroundf(groundSpeed));
	else snprintf(text, sizeof(text), "---");
	drawHsiValue(-1, -1, "GS", text, "888", "KT", false);
	if (navigating) {
		directionText(text, sizeof(text), navData.course, true);
		drawHsiValue(1, -1, "DTK", text, "888", "", true);
		snprintf(text, sizeof(text), "%.*f", navData.distance < 99.95f ? 1 : 0, navData.distance);
		drawHsiValue(-1, 1, navData.waypoint, text, "99.9", "NM", false);
		char scale[16];
		snprintf(scale, sizeof(scale), "CDI %.2f NM", navData.fullScale);
		clearHsiBlock(CENTRE_X - 44, HSI_SCALE_Y - 8, 88, 16);
		textMidAt(&FreeSans7pt7b, CENTRE_X, HSI_SCALE_Y, scale, rgb565(TAPE_TEXT_COLOUR));
	} else {
		directionText(text, sizeof(text), track, trackValid());
		drawHsiValue(1, -1, "TRK", text, "888", "", true);
	}
	drawHsiWind(1, 1);
	if (headingStatus.show && !headingStatus.flag) {
		if (navigating) drawHsiNeedle(brightness, 1);
		drawHsiAircraft();
	}

	uint32_t fixColour;
	const char *fix = gpsFixText(fixColour);
	clearHsiBlock(CENTRE_X - 32, HSI_FIX_Y - 8, 64, 15);
	textMidAt(&FreeSans7pt7b, CENTRE_X, HSI_FIX_Y, fix, rgb565(fixColour));
	drawHsiBugNumber();
	drawAnnunciations();		// on top of everything
}
