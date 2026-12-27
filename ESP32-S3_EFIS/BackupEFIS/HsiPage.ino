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
 *    bottom        the GPS fix, and the heading bug
 * The magenta diamond on the compass is the GPS track, the cyan bug the heading
 * bug. There is no course needle yet: the flight plan is not on the CAN bus
 * (PLAN.md 29). Its place is upper right (the course) and lower left (the
 * waypoint).
 *
 * The knob has one item here, the heading bug, so it is always the one chosen: a
 * push starts and stops changing it, as on the EFIS (UserInput.ino).
 *
 * Without a heading there is no compass, only a red X; with the heading from the
 * gyro alone it is dimmed under the X, and with the IMU aligning it says so.
 *****************************************************************************/

#define HSI_RADIUS			238		// where the ticks start, just inside the edge of the display
#define HSI_MAJOR_TICK		14		// every 10 degrees
#define HSI_MINOR_TICK		8		// every 5 degrees
#define HSI_LABEL_RADIUS	208		// the middle of the numbers and letters
#define HSI_LABEL_SCALE		0.8f	// of the 18 point fonts they are drawn from
#define HSI_BUG_HALF_WIDTH	18
#define HSI_BUG_DEPTH		14
#define HSI_BUG_NOTCH		9		// how deep the V is, and half its opening
#define HSI_BOX_TOP			60		// the heading box (HDG_BOX_HEIGHT, HDG_BOX_HALF_WIDTH)
#define HSI_VALUE_OFFSET	113		// the values' middles, left and right of the middle of the display
#define HSI_UPPER_Y			150
#define HSI_LOWER_Y			322
#define HSI_FIX_Y			358
#define HSI_BUG_BOX_TOP		371
#define HSI_BUG_BOX_HALF	42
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
// and letters would shimmer
//----------------------------------------------------------------------------
// Mix a colour into a pixel: cover 0 (none of it) to 1
static inline void blendPixel(uint16_t *frame, int x, int y, uint16_t colour, float cover) {
	if (cover <= 0 || x < 0 || y < 0 || x >= SCREEN_SIZE || y >= SCREEN_SIZE) return;
	uint16_t &pixel = frame[y * SCREEN_SIZE + x];
	const int a = cover >= 1 ? 32 : (int)(cover * 32);
	const int r = pixel >> 11, g = (pixel >> 5) & 0x3F, b = pixel & 0x1F;
	pixel = (r + (((colour >> 11) - r) * a) / 32) << 11
		| (g + ((((colour >> 5) & 0x3F) - g) * a) / 32) << 5
		| (b + (((colour & 0x1F) - b) * a) / 32);
}

// A straight line with square ends
void drawSmoothLine(float x0, float y0, float x1, float y1, float width, uint16_t colour) {
	const float length = hypotf(x1 - x0, y1 - y0);
	if (length == 0) return;
	const float ux = (x1 - x0) / length, uy = (y1 - y0) / length;
	const float margin = width / 2 + 1;
	uint16_t *frame = canvas->getFramebuffer();
	for (int y = floorf(min(y0, y1) - margin); y <= ceilf(max(y0, y1) + margin); y++) {
		for (int x = floorf(min(x0, x1) - margin); x <= ceilf(max(x0, x1) + margin); x++) {
			const float along = (x - x0) * ux + (y - y0) * uy, across = fabsf((y - y0) * ux - (x - x0) * uy);
			const float side = constrain(width / 2 + 0.5f - across, 0.0f, 1.0f);
			const float end = constrain(min(along, length - along) + 0.5f, 0.0f, 1.0f);
			blendPixel(frame, x, y, colour, side * end);
		}
	}
}

// The compass's numbers and letters, each drawn once into a small picture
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
		label.width = bw;
		label.height = bh;
		label.dots = (uint8_t *)calloc(bw * bh, 1);
		if (label.dots == NULL) continue;
		forEachTextDot(texts[i], -bx, -by, font, [&](int x, int y) {
			if (x >= 0 && y >= 0 && x < label.width && y < label.height) label.dots[y * label.width + x] = 1;
		});
	}
}

// One of them, turned, with its middle at (cx, cy): for each pixel, what is there in the picture
void drawTurnedLabel(const HsiLabel &label, float cx, float cy, float s, float c, uint16_t colour) {
	if (label.dots == NULL) return;
	auto dot = [&](int x, int y) -> float {
		return x >= 0 && y >= 0 && x < label.width && y < label.height ? label.dots[y * label.width + x] : 0;
	};
	uint16_t *frame = canvas->getFramebuffer();
	const int reach = ceilf(hypotf(label.width, label.height) / 2 * HSI_LABEL_SCALE) + 1;
	for (int y = (int)cy - reach; y <= (int)cy + reach; y++) {
		for (int x = (int)cx - reach; x <= (int)cx + reach; x++) {
			const float dx = (x - cx) / HSI_LABEL_SCALE, dy = (y - cy) / HSI_LABEL_SCALE;
			const float px = dx * c + dy * s + (label.width - 1) / 2.0f, py = dy * c - dx * s + (label.height - 1) / 2.0f;
			if (px <= -1 || py <= -1 || px >= label.width || py >= label.height) continue;
			const int ix = floorf(px), iy = floorf(py);
			const float fx = px - ix, fy = py - iy;
			blendPixel(frame, x, y, colour, (dot(ix, iy) * (1 - fx) + dot(ix + 1, iy) * fx) * (1 - fy)
				+ (dot(ix, iy + 1) * (1 - fx) + dot(ix + 1, iy + 1) * fx) * fy);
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
	const uint16_t white = dimmed(LINE_COLOUR, brightness), grey = dimmed(TAPE_TICK_COLOUR, brightness);
	for (int degrees = 0; degrees < 360; degrees += 5) {
		const float a = (degrees - heading) * DEG_TO_RAD, s = sinf(a), c = cosf(a);
		const bool major = degrees % 10 == 0;
		const float inner = HSI_RADIUS - (major ? HSI_MAJOR_TICK : HSI_MINOR_TICK);
		drawSmoothLine(CENTRE_X + inner * s, CENTRE_Y - inner * c, CENTRE_X + HSI_RADIUS * s, CENTRE_Y - HSI_RADIUS * c, 2, major ? white : grey);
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

// The heading bug, at the edge of the display with its V open towards the middle; black, then the cyan smaller, as the EFIS's
void drawHsiBug(float brightness) {
	const TurnedFrame f(headingBug - heading);
	auto shape = [&](float in, uint16_t colour) {
		const float half = HSI_BUG_HALF_WIDTH - in, inner = HSI_RADIUS - HSI_BUG_DEPTH + in, tip = inner + HSI_BUG_NOTCH;
		for (int side = -1; side <= 1; side += 2) {
			// the half on this side of the V, as a fan from its outer corner
			const float px[4] = { 0, (float)side * HSI_BUG_NOTCH, side * half, side * half };
			const float r[4] = { tip, inner, inner, HSI_RADIUS };
			const float topR = HSI_RADIUS;
			canvas->fillTriangle(f.x(0, topR), f.y(0, topR), f.x(px[0], r[0]), f.y(px[0], r[0]), f.x(px[1], r[1]), f.y(px[1], r[1]), colour);
			canvas->fillTriangle(f.x(0, topR), f.y(0, topR), f.x(px[1], r[1]), f.y(px[1], r[1]), f.x(px[2], r[2]), f.y(px[2], r[2]), colour);
			canvas->fillTriangle(f.x(0, topR), f.y(0, topR), f.x(px[2], r[2]), f.y(px[2], r[2]), f.x(px[3], r[3]), f.y(px[3], r[3]), colour);
		}
	};
	shape(0, rgb565(OUTLINE_COLOUR));
	shape(BUG_BORDER, dimmed(SETTING_COLOUR, brightness));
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

// A small label over a value, on black (the red X, and later the course needle, pass behind it)
void drawHsiValue(int x, int y, const char *label, const char *value, const char *unit, bool degree) {
	const uint16_t magenta = rgb565(GPS_TEXT_COLOUR);
	const int valueWidth = textAdvance(&FreeSans14pt7b, value);
	const int unitWidth = degree ? 8 : textAdvance(&FreeSans7pt7b, unit) + 3;
	const int left = x - (valueWidth + unitWidth) / 2, baseline = y + 15;
	canvas->fillRect(left - 5, y - 22, valueWidth + unitWidth + 10, 42, rgb565(OUTLINE_COLOUR));
	textMidAt(&FreeSans7pt7b, x, y - 14, label, rgb565(TAPE_TEXT_COLOUR));
	textAt(&FreeSans14pt7b, left, baseline, value, magenta);
	if (degree && value[0] != '-') degreeAt(left + valueWidth + 4, baseline - 17, magenta);
	if (!degree) textAt(&FreeSans7pt7b, left + valueWidth + 3, baseline, unit, magenta);
}

void drawHsiWind(int x, int y) {
	const uint16_t white = rgb565(LINE_COLOUR);
	char text[8];
	canvas->fillRect(x - 43, y - 22, 88, 44, rgb565(OUTLINE_COLOUR));
	const int knots = lroundf(wind.speed);
	const bool blowing = wind.known && knots >= 1;		// the direction of a calm wind means nothing
	directionText(text, sizeof(text), wind.from, blowing);
	const int textLeft = x - 8;
	textAt(&FreeSans12pt7b, textLeft, y - 2, text, white);
	if (blowing) degreeAt(textLeft + textAdvance(&FreeSans12pt7b, text) + 4, y - 16, white);
	if (wind.known) snprintf(text, sizeof(text), "%d", knots);
	else snprintf(text, sizeof(text), "--");
	textAt(&FreeSans12pt7b, textLeft, y + 20, text, white);
	textAt(&FreeSans7pt7b, textLeft + textAdvance(&FreeSans12pt7b, text) + 3, y + 20, "KT", white);
	if (blowing) {
		const float a = (wind.from + 180 - heading) * DEG_TO_RAD, s = sinf(a), c = cosf(a);
		const float ax = x - 27, ay = y;
		drawSmoothLine(ax - 12 * s, ay + 12 * c, ax + 5 * s, ay - 5 * c, 3, white);
		canvas->fillTriangle(lroundf(ax + 14 * s), lroundf(ay - 14 * c), lroundf(ax + 4 * s + 7 * c), lroundf(ay - 4 * c + 7 * s),
			lroundf(ax + 4 * s - 7 * c), lroundf(ay - 4 * c - 7 * s), white);
	}
}

void drawHsiBugBox() {
	const uint16_t cyan = rgb565(SETTING_COLOUR);
	const int left = CENTRE_X - HSI_BUG_BOX_HALF, width = 2 * HSI_BUG_BOX_HALF, y = HSI_BUG_BOX_TOP + BUG_BOX_HEIGHT / 2;
	canvas->fillRoundRect(left, HSI_BUG_BOX_TOP, width, BUG_BOX_HEIGHT, BUG_BOX_RADIUS, fillColourFor(ITEM_HEADING_BUG));
	for (int i = 0; i < outlineWidthFor(ITEM_HEADING_BUG); i++) {
		canvas->drawRoundRect(left + i, HSI_BUG_BOX_TOP + i, width - 2 * i, BUG_BOX_HEIGHT - 2 * i, BUG_BOX_RADIUS - i, outlineColourFor(ITEM_HEADING_BUG));
	}
	char text[4];
	directionText(text, sizeof(text), headingBug, headingBugSet);
	const int textLeft = left + 9, symbolX = left + width - 16;
	if (!valueFlashedOff(ITEM_HEADING_BUG)) {			// (it flashes while a long press is held)
		textAt(&FreeSans12pt7b, textLeft, y + 8, text, cyan);
		if (headingBugSet) degreeAt(textLeft + textAdvance(&FreeSans12pt7b, text) + 3, y - 6, cyan);
	}
	drawDownBug(symbolX, y - 2, y + 4, 6, 3, cyan);
}

/*****************************************************************************
 * Draw the HSI into the canvas, back to front
 *****************************************************************************/
void drawHsiPage() {
	const uint16_t white = rgb565(LINE_COLOUR);
	char text[8];
	canvas->fillScreen(rgb565(OUTLINE_COLOUR));

	const float brightness = headingStatus.dim ? HSI_DIM : 1;
	if (headingStatus.show) {
		drawCompassRose(brightness);
		if (headingBugSet) drawHsiBug(brightness);
		if (trackValid()) drawHsiTrack(brightness);
	}
	if (headingStatus.flag) {
		drawFailureFlag(90, 110, 300, 260, "HDG");
	} else if (!headingStatus.show) {
		drawFlagLabel(90, 110, 300, 260, "ALIGNING", CAUTION_COLOUR);
	} else {
		drawHsiAircraft();
	}

	// The heading, with a white triangle up to the compass
	const int half = HDG_BOX_HALF_WIDTH, bottom = HSI_BOX_TOP + HDG_BOX_HEIGHT;
	canvas->fillTriangle(CENTRE_X, HSI_BOX_TOP - 12, CENTRE_X - 9, HSI_BOX_TOP, CENTRE_X + 9, HSI_BOX_TOP, white);
	canvas->fillRect(CENTRE_X - half, HSI_BOX_TOP, 2 * half + 1, HDG_BOX_HEIGHT + 1, rgb565(POINTER_BOX_COLOUR));
	canvas->drawRect(CENTRE_X - half, HSI_BOX_TOP, 2 * half + 1, bottom - HSI_BOX_TOP + 1, white);
	drawHeadingNumber(HSI_BOX_TOP, headingStatus.show, dimmed(LINE_COLOUR, brightness));

	if (valid.gps) snprintf(text, sizeof(text), "%d", (int)lroundf(groundSpeed));
	else snprintf(text, sizeof(text), "---");
	drawHsiValue(CENTRE_X - HSI_VALUE_OFFSET, HSI_UPPER_Y, "GS", text, "KT", false);
	directionText(text, sizeof(text), track, trackValid());
	drawHsiValue(CENTRE_X + HSI_VALUE_OFFSET, HSI_UPPER_Y, "TRK", text, "", true);
	drawHsiWind(CENTRE_X + HSI_VALUE_OFFSET, HSI_LOWER_Y);

	uint32_t fixColour;
	const char *fix = gpsFixText(fixColour);
	textMidAt(&FreeSans7pt7b, CENTRE_X, HSI_FIX_Y, fix, rgb565(fixColour));
	drawHsiBugBox();
	drawAnnunciations();		// on top of everything
}
