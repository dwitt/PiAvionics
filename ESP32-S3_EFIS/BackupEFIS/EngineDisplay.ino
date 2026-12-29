/*****************************************************************************
 * EngineDisplay.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The engine pages: a backup for the Blaze EMS-2 on the round display, as in
 * ESP32-S3_EFIS/EngineDisplayProposal (the mock-ups there were drawn with
 * these fonts and colours). A hold of the knob switches between the EFIS and
 * these pages (UserInput.ino). Three pages, the knob's turn moving between
 * them (the dots at the bottom show which):
 *
 *    1. Main: a large RPM arc and a small MAP arc at the top (as the GI 275), the hottest EGT and
 *       CHT and a pair of bars for each cylinder (EGT grey, CHT green; the two
 *       scales are set so their red lines are at the same height, one dashed
 *       red line for both), oil pressure and temperature on the right, volts,
 *       flight time and amps in the bottom row, and the engine annunciations.
 *    2. Cylinders: every EGT and CHT as a number and bigger bars, the spreads,
 *       and lean mode (push to start: the peak of each EGT and the order they
 *       peaked in; a long press starts it again, a push ends it).
 *    3. Timers: flight time, engine hours, hours to the next oil change, UTC,
 *       and the highest and lowest values of this flight. A push chooses a
 *       timer to reset (the flight time, the oil change, or this flight's
 *       values), a long press resets it and says so.
 *
 * Alerts: a caution is black digits on amber, an alarm white on red (as the
 * EFIS and the Blaze), flashing until the knob push acknowledges it (ours:
 * the Blaze manual describes no acknowledge). When there are more than the
 * two annunciation lines show, a push on the main page lists them all. A new
 * alert or failed sender goes back to the main page. A failed sender has a red X over its
 * gauge or bar, and with the RDAC lost everything is crossed out with ENGINE
 * DATA (and NO ENGINE DATA in the annunciations).
 *****************************************************************************/

//----------------------------------------------------------------------------
// Layout (pixels; the proposal's mock-ups)
//----------------------------------------------------------------------------
// RPM matters more than MAP: a large RPM arc, and a MAP arc about half its size
// on the left
#define RPM_ARC_Y				156		// centre of the RPM arc and its box
#define RPM_ARC_RADIUS			120
#define RPM_ARC_X				282
// MAP is low and to the left, so that with the engine off (MAP at about 30,
// to the right of its arc) its pointer is below the RPM pointer at 0
#define MAP_BOX_Y				164		// centre of the MAP box
#define MAP_ARC_DROP			4		// the MAP arc's centre is this much below its box's: the box and name are inside the arc
#define MAP_ARC_RADIUS			54
#define MAP_ARC_X				94
#define ARC_START_DEGREES		200.0	// clockwise from 3 o'clock: lower left, over the top, to lower right
#define ARC_END_DEGREES			340.0
#define ARC_BOX_HALF_WIDTH		52		// the value box in the RPM arc
#define ARC_BOX_HALF_HEIGHT		18
#define SMALL_BOX_HALF_WIDTH	36		// the value box in the MAP arc (smaller digits)
#define SMALL_BOX_HALF_HEIGHT	12
#define ENGINE_RULE_TOP			184		// grey lines across, above and below the middle band
#define ENGINE_RULE_BOTTOM		362
#define ENGINE_ROW_TOP			370		// the bottom row of boxes
#define ENGINE_ROW_BOTTOM		402
#define ENGINE_PILL_Y			420		// centre of the first annunciation (the second is 26 lower)
#define ENGINE_PILL_GAP			26
#define ENGINE_PILL_LINES		2		// room for two at the bottom of the circle
#define ENGINE_WIDEST_PILL		"OIL P SENDER"	// the widest annunciation: the count of the hidden ones goes beside it
// The alert list (a push when there are more annunciations than two)
#define ALERT_LIST_TOP			178		// over the middle band, just clear of the MAP box (176) and the bottom row (370)
#define ALERT_LIST_BOTTOM		364
#define ALERT_LIST_ROWS			6		// a column; two columns past that
#define ALERT_LIST_HALF_WIDTH_TWO	204	// two columns: the panel from 36 to 444
#define ALERT_LIST_COLUMN_OFFSET	100	// the columns' centres from the middle
#define ALERT_LIST_MARGIN		16		// one column: this much beside the widest annunciation
#define ALERT_LIST_MS			5000	// open this long
#define ENGINE_DOTS_Y			471		// the page dots

// Cylinder bar scales (degrees F): the bottom of each, and the red line at
// the same height for both
#define CHT_SCALE_LOW_F			100
#define EGT_SCALE_LOW_F			700

#define LONG_PRESS_FLASH_MS		125		// what a long press resets flashes on and off this fast (as the EFIS's sync)

#define ENGINE_RULE_COLOUR		0x46464A
#define EGT_BAR_COLOUR			0xBBBBBB	// the tape grey
#define CHT_BAR_COLOUR			SPEED_GREEN_COLOUR
#define GAUGE_RED_COLOUR		SPEED_RED_COLOUR
#define GAUGE_YELLOW_COLOUR		SPEED_YELLOW_COLOUR

#define TIMER_CHOOSE_TIMEOUT_MS	10000	// choosing a timer stops after this long untouched (the EFIS's home timeout)
#define ENGINE_PAGE_TIMEOUT_MS	30000	// the other pages go back to the main page after this long untouched (not in lean mode)
static bool alertListOpen = false;			// the alert list is showing (drawAlertList())
static uint32_t alertListOpened = 0;		// millis() when it opened

enum EnginePage { PAGE_MAIN, PAGE_CYLINDERS, PAGE_TIMERS, ENGINE_PAGE_COUNT };
static int enginePage = PAGE_MAIN;
static bool timerChoosing = false;		// the timers page: choosing a timer to reset
static int timerChoice = 0;				// TIMER_FLIGHT, ...
enum { TIMER_FLIGHT, TIMER_OIL_CHANGE, TIMER_EXTREMES, TIMER_CHOICES };	// what can be reset (not the engine hours)
#define RESET_MESSAGE_MS		3000	// what was reset is shown for this long
static const char *resetMessage = "";
static uint32_t resetMessageTime = 0;
static bool engineLongPending = false;	// a long press is held: what it resets flashes

//----------------------------------------------------------------------------
// The scales, in the units shown, from the limits in EngineData.ino
//----------------------------------------------------------------------------
// RPM: from the settings (setRpmScale()), ticks every 500, numbered in thousands
static GaugeBand rpmBands[3];
static GaugeScale rpmScale = { 0, 4400, rpmBands, 0, NAN, 500, 1000, 1000 };
// Manifold pressure: from the settings (setMapScale())
static GaugeBand mapBands[1];
static GaugeScale mapScale = { 10, 32, mapBands, 0, NAN };
// The oil gauges: from the settings too (setOilScales())
static GaugeBand oilPBands[5], oilTBands[3];
static GaugeScale oilPScale = { 0, 80, oilPBands, 0, NAN };
static GaugeScale oilTScale = { 100, 260, oilTBands, 0, NAN };

/*****************************************************************************
 * Text helpers (the baseline is the y given, as the library's setCursor)
 *****************************************************************************/
void textAt(const GFXfont *font, int x, int baseline, const char *text, uint16_t colour) {
	canvas->setFont(font);
	canvas->setTextColor(colour);
	canvas->setCursor(x, baseline);
	canvas->print(text);
}

void textRightAt(const GFXfont *font, int right, int baseline, const char *text, uint16_t colour) {
	textAt(font, right - textAdvance(font, text), baseline, text, colour);
}

// Centred across on the ink, on a baseline
void textCentreAt(const GFXfont *font, int centreX, int baseline, const char *text, uint16_t colour) {
	int16_t bx, by;
	uint16_t bw, bh;
	canvas->setFont(font);
	canvas->getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
	textAt(font, centreX - bw / 2 - bx, baseline, text, colour);
}

// Centred both ways on the ink
void textMidAt(const GFXfont *font, int centreX, int centreY, const char *text, uint16_t colour) {
	int16_t bx, by;
	uint16_t bw, bh;
	canvas->setFont(font);
	canvas->getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
	textAt(font, centreX - bw / 2 - bx, centreY - bh / 2 - by, text, colour);
}

// A degree sign (a small circle: the fonts have none), as the EFIS draws it
void degreeAt(int x, int y, uint16_t colour) {
	canvas->drawCircle(x, y, 2, colour);
}

// A box with rounded corners from (x0, y0) to (x1, y1), filled (unless fill
// is -1), with an outline "width" pixels wide (none if outline is -1)
void roundBox(int x0, int y0, int x1, int y1, int radius, int32_t fill, int32_t outline, int width) {
	if (fill >= 0) {
		canvas->fillRoundRect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, radius, rgb565(fill));
	}
	if (outline >= 0) {
		for (int i = 0; i < width; i++) {
			canvas->drawRoundRect(x0 + i, y0 + i, x1 - x0 + 1 - 2 * i, y1 - y0 + 1 - 2 * i, max(radius - i, 0), rgb565(outline));
		}
	}
}

// A line across between the rules' ends, clipped to the circle
void engineRule(int y) {
	int half = rowHalfWidth[y] - 16;
	canvas->drawFastHLine(CENTRE_X - half, y, 2 * half, rgb565(ENGINE_RULE_COLOUR));
}

// The fill and digit colours for an alert level: normal white on black,
// caution black on amber, alarm white on red (as the EFIS)
uint32_t levelFill(int level) {
	return level == 2 ? VNE_EXCEEDED_COLOUR : level == 1 ? CAUTION_COLOUR : POINTER_BOX_COLOUR;
}
uint32_t levelDigits(int level) {
	return level == 1 ? OUTLINE_COLOUR : LINE_COLOUR;
}
uint32_t levelPointer(int level) {
	return level == 2 ? WARNING_COLOUR : level == 1 ? CAUTION_COLOUR : LINE_COLOUR;
}

// The RPM gauge from the engine speed settings (useEngineSpeed(),
// EngineSettings.ino). A limit that is off has no band and no red line.
void setRpmScale() {
	const EngineSpeed &s = engineSpeed;
	rpmScale.low = s.gaugeBottom;
	rpmScale.high = s.gaugeTop;
	rpmScale.redLine = s.highAlarm;
	rpmScale.lowRedLine = s.lowAlarm;
	rpmScale.bandCount = 0;
	auto band = [&](float low, float high, uint32_t colour) {
		low = max(low, rpmScale.low);
		high = min(high, rpmScale.high);
		if (low < high) rpmBands[rpmScale.bandCount++] = { low, high, colour };
	};
	auto either = [](float a, float b) { return isnan(a) ? b : a; };
	if (!isnan(s.lowCaution)) band(either(s.lowAlarm, s.gaugeBottom), s.lowCaution, GAUGE_YELLOW_COLOUR);
	if (!isnan(s.greenFrom)) band(s.greenFrom, either(s.highCaution, either(s.highAlarm, s.gaugeTop)), SPEED_GREEN_COLOUR);
	if (!isnan(s.highCaution)) band(s.highCaution, either(s.highAlarm, s.gaugeTop), GAUGE_YELLOW_COLOUR);
}

// The manifold pressure gauge: a yellow band from the high caution, and a red line at the high alarm
void setMapScale() {
	const Electrical &s = electrical;
	mapScale.low = mapShown(s.mapBottom);
	mapScale.high = mapShown(s.mapTop);
	mapScale.redLine = mapShown(s.mapHighAlarm);
	const float from = mapShown(max(s.mapHighCaution, s.mapBottom)), to = mapShown(isnan(s.mapHighAlarm) ? s.mapTop : min(s.mapHighAlarm, s.mapTop));
	mapScale.bandCount = !isnan(s.mapHighCaution) && from < to ? 1 : 0;
	mapBands[0] = { from, to, GAUGE_YELLOW_COLOUR };
}

// The oil gauges, in the units shown (whole ones, or 0.1 bar). The green of the oil temperature
// starts at the lowest for running (the manual's 160 F); one with that limit
// off starts at the gauge's bottom.
void setOilScales() {
	auto either = [](float a, float b) { return isnan(a) ? b : a; };
	auto band = [](GaugeScale &scale, GaugeBand *bands, float low, float high, uint32_t colour) {
		low = max(low, scale.low);
		high = min(high, scale.high);
		if (low < high) bands[scale.bandCount++] = { low, high, colour };		// (never with a limit that is off)
	};
	auto pressure = [](float bar) { return isnan(bar) ? NAN : units.bar ? roundf(bar * 10) / 10 : roundf(oilPShown(bar)); };
	auto temperature = [](float c) { return isnan(c) ? NAN : roundf(tempShown(c)); };

	const float lowAlarm = pressure(oilPressure.lowAlarm), lowCaution = pressure(oilPressure.lowCaution);
	const float highCaution = pressure(oilPressure.highCaution), highAlarm = pressure(oilPressure.highAlarm);
	const float bottom = pressure(oilPressure.gaugeBottom), top = pressure(oilPressure.gaugeTop);
	oilPScale.low = bottom;
	oilPScale.high = top;
	oilPScale.bandCount = 0;
	if (!isnan(lowAlarm)) band(oilPScale, oilPBands, bottom, lowAlarm, GAUGE_RED_COLOUR);
	if (!isnan(lowCaution)) band(oilPScale, oilPBands, either(lowAlarm, bottom), lowCaution, GAUGE_YELLOW_COLOUR);
	band(oilPScale, oilPBands, either(lowCaution, either(lowAlarm, bottom)), either(highCaution, either(highAlarm, top)), SPEED_GREEN_COLOUR);
	if (!isnan(highCaution)) band(oilPScale, oilPBands, highCaution, either(highAlarm, top), GAUGE_YELLOW_COLOUR);
	if (!isnan(highAlarm)) band(oilPScale, oilPBands, highAlarm, top, GAUGE_RED_COLOUR);

	const float caution = temperature(oilTemperature.highCaution), alarm = temperature(oilTemperature.highAlarm);
	oilTScale.low = temperature(oilTemperature.gaugeBottom);
	oilTScale.high = temperature(oilTemperature.gaugeTop);
	oilTScale.bandCount = 0;
	band(oilTScale, oilTBands, either(temperature(oilTemperature.runningBelow), oilTScale.low), either(caution, either(alarm, oilTScale.high)), SPEED_GREEN_COLOUR);
	if (!isnan(caution)) band(oilTScale, oilTBands, caution, either(alarm, oilTScale.high), GAUGE_YELLOW_COLOUR);
	if (!isnan(alarm)) band(oilTScale, oilTBands, alarm, oilTScale.high, GAUGE_RED_COLOUR);
}

/*****************************************************************************
 * An arc gauge (MAP, RPM), as the GI 275's top band in the EFIS colours: the
 * scale line, its coloured bands just inside it with the ticks over them, a
 * red line, a pointer outside the line pointing in (as the oil gauges'), the name, and the value in a box like the EFIS's airspeed
 * and altitude boxes. "has" false: dashes and no pointer.
 *****************************************************************************/
float arcAngle(const GaugeScale &scale, float value) {
	value = constrain(value, scale.low, scale.high);
	return ARC_START_DEGREES + (ARC_END_DEGREES - ARC_START_DEGREES) * (value - scale.low) / (scale.high - scale.low);
}

void drawArcGauge(int cx, int boxY, int r, bool small, const GaugeScale &scale, bool has, float value, const char *label,
		const char *text, const char *unit, int level, bool flashedOff) {
	// the small gauge (MAP) has everything about half the size
	const int bandOuter = 3, bandInner = small ? 8 : 15;		// the bands, this far inside the scale line
	const int pointerLength = small ? 12 : 16, pointerHalf = small ? 7 : 9;		// RPM: the size of the oil gauges' pointers
	const int boxHalfWidth = small ? SMALL_BOX_HALF_WIDTH : ARC_BOX_HALF_WIDTH;
	const int boxHalfHeight = small ? SMALL_BOX_HALF_HEIGHT : ARC_BOX_HALF_HEIGHT;
	const int cy = small ? boxY + MAP_ARC_DROP : boxY;		// the arc's centre
	canvas->fillArc(cx, cy, r, r - 1, ARC_START_DEGREES, ARC_END_DEGREES, rgb565(LINE_COLOUR));
	for (int i = 0; i < scale.bandCount; i++) {
		canvas->fillArc(cx, cy, r - bandOuter, r - bandInner, arcAngle(scale, scale.bands[i].low), arcAngle(scale, scale.bands[i].high),
			rgb565(scale.bands[i].colour));
	}
	// ticks inside the scale line, over the bands, the numbered ones longer, their numbers
	// inside them
	if (scale.tickEvery > 0) {
		uint16_t white = rgb565(LINE_COLOUR);
		for (float v = ceilf(scale.low / scale.tickEvery) * scale.tickEvery; v <= scale.high + 0.5; v += scale.tickEvery) {
			bool numbered = scale.labelEvery > 0 && fmodf(v + 0.5, scale.labelEvery) < 1;
			float a = arcAngle(scale, v) * DEG_TO_RAD;
			float c = cosf(a), s = sinf(a);
			int length = numbered ? 17 : 11;
			drawThickLine(cx + (r - 1) * c, cy + (r - 1) * s, cx + (r - length) * c, cy + (r - length) * s, 2, white);
			if (numbered) {
				char number[6];
				snprintf(number, sizeof(number), "%d", (int)lroundf(v / scale.labelDivisor));
				textMidAt(&FreeSans7pt7b, cx + (r - 28) * c, cy + (r - 28) * s, number, rgb565(TAPE_TEXT_COLOUR));
			}
		}
	}
	for (float limit : { scale.lowRedLine, scale.redLine }) {
		if (!(limit >= scale.low && limit <= scale.high)) continue;		// off (NAN), or not on this scale
		float a = arcAngle(scale, limit) * DEG_TO_RAD;
		drawThickLine(cx + (r + 2) * cosf(a), cy + (r + 2) * sinf(a), cx + (r - bandInner - 2) * cosf(a), cy + (r - bandInner - 2) * sinf(a),
			small ? 2 : 4, rgb565(GAUGE_RED_COLOUR));
	}
	if (has) {
		float a = arcAngle(scale, value) * DEG_TO_RAD;
		float c = cosf(a), s = sinf(a);
		// a triangle from the tip to the base (distances from the arc's centre)
		auto triangle = [&](float tip, float base, float half, uint16_t colour) {
			canvas->fillTriangle(lroundf(cx + tip * c), lroundf(cy + tip * s),
				lroundf(cx + base * c - half * s), lroundf(cy + base * s + half * c),
				lroundf(cx + base * c + half * s), lroundf(cy + base * s - half * c), colour);
		};
		// outside the scale line, pointing in at it (as the oil gauges')
		const float tip = r + 2;
		triangle(tip, tip + pointerLength, pointerHalf, rgb565(levelPointer(level)));
	}
	// the name above the box, in the size of the bottom row's digits
	textCentreAt(&FreeSans12pt7b, cx, boxY - boxHalfHeight - (small ? 4 : 7), label, rgb565(TAPE_TEXT_COLOUR));

	roundBox(cx - boxHalfWidth, boxY - boxHalfHeight, cx + boxHalfWidth, boxY + boxHalfHeight, 4, levelFill(level), LINE_COLOUR,
		small ? 1 : 2);
	uint16_t digits = rgb565(levelDigits(level));
	const GFXfont *font = small ? &FreeSans12pt7b : &FreeSansBold18pt7b;
	if (!flashedOff) {
		textMidAt(font, unit[0] ? cx - (small ? 6 : 8) : cx, boxY, text, digits);
	}
	if (unit[0]) {
		textRightAt(&FreeSans7pt7b, cx + boxHalfWidth - 3, boxY + boxHalfHeight - (small ? 4 : 5), unit,
			level ? digits : rgb565(TAPE_TEXT_COLOUR));
	}
}

/*****************************************************************************
 * A strip gauge (oil pressure, oil temperature): the name, a scale line with
 * its bands under it, a pointer above it, and the value and its unit on the
 * name's line, over the right end of the strip, in large digits (in an amber or red box for a caution or alarm). A failed
 * sender: a red X over the strip and dashes.
 *****************************************************************************/
void drawStripGauge(int x0, int x1, int y, const GaugeScale &scale, bool has, bool failed, float value, const char *label,
		const char *text, const char *unit, bool degree, int level, bool flashedOff) {
	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t grey = rgb565(TAPE_TEXT_COLOUR);
	auto xOf = [&](float v) {
		v = constrain(v, scale.low, scale.high);
		return (int)lroundf(x0 + (x1 - x0) * (v - scale.low) / (scale.high - scale.low));
	};
	// (1.0.93: thicker than the mock-up: a 3 pixel line, 14 pixel bands)
	textAt(&FreeSans12pt7b, x0, y - 24, label, grey);		// the name in the size of the bottom row's digits
	canvas->fillRect(x0, y, x1 - x0 + 1, 3, white);
	for (int i = 0; i < scale.bandCount; i++) {
		int a = xOf(scale.bands[i].low), b = xOf(scale.bands[i].high);
		canvas->fillRect(a, y + 4, b - a + 1, 14, rgb565(scale.bands[i].colour));
	}
	canvas->fillRect(x0, y - 5, 3, 23, white);			// the end ticks
	canvas->fillRect(x1 - 2, y - 5, 3, 23, white);

	// The value and its unit on the name's line, over the right end of the
	// strip: the value right justified, the unit (a degree sign before an F)
	// to its right, always in the same place. In an amber or red box for a
	// caution or alarm.
	const int baseline = y - 24;
	const int unitLeft = x1 - textAdvance(&FreeSans7pt7b, "PSI");
	const int valueRight = unitLeft - 4;
	uint16_t unitColour = grey;
	if (has && !failed && level > 0) {
		roundBox(valueRight - 62, baseline - 30, x1 + 4, baseline + 5, 4, levelFill(level), -1, 0);
		unitColour = rgb565(levelDigits(level));
	}
	if (degree) {
		degreeAt(unitLeft + 2, baseline - 8, unitColour);
	}
	textAt(&FreeSans7pt7b, unitLeft + (degree ? 6 : 0), baseline, unit, unitColour);
	if (failed || !has) {
		textRightAt(&FreeSansBold18pt7b, valueRight, baseline, "---", white);
		if (failed) {
			uint16_t red = rgb565(FAILURE_X_COLOUR);
			drawThickLine(x0, y - 14, x1, y + 20, 4, red);
			drawThickLine(x0, y + 20, x1, y - 14, 4, red);
		}
		return;
	}
	int xv = xOf(value);
	// The pointer's black edge is a larger triangle under it: drawn as an outline over it, the slanted sides did not
	// meet the fill's and left a fringe of dots
	canvas->fillTriangle(xv, y - 1, xv - 9, y - 17, xv + 9, y - 17, rgb565(OUTLINE_COLOUR));
	canvas->fillTriangle(xv, y - 2, xv - 7, y - 16, xv + 7, y - 16, rgb565(levelPointer(level)));
	if (!flashedOff) {
		textRightAt(&FreeSansBold18pt7b, valueRight, baseline, text, rgb565(levelDigits(level)));
	}
}

/*****************************************************************************
 * Where the cylinder bars go between x0 and x1: for each cylinder an EGT bar
 * and a CHT bar. With one CHT probe on each head: for each head a wide CHT bar
 * between the EGT bars of its two cylinders.
 *****************************************************************************/
BarPlaces barPlaces(int x0, int x1, int barWidth, int gap) {
	BarPlaces p;
	p.egtWidth = p.chtWidth = barWidth;
	p.chts = cylinders.heads ? 2 : 4;
	if (cylinders.heads) {
		gap += 2;
		p.chtWidth = barWidth * 3 / 2;
		for (int head = 0; head < 2; head++) {
			p.chtX[head] = x0 + (x1 - x0) / 2.0 * (head + 0.5) - p.chtWidth / 2;
			p.egtX[2 * head] = p.chtX[head] - gap - barWidth;
			p.egtX[2 * head + 1] = p.chtX[head] + p.chtWidth + gap;
		}
		return p;
	}
	const float pair = (x1 - x0) / 4.0;
	for (int i = 0; i < 4; i++) {
		p.egtX[i] = x0 + i * pair + (pair - 2 * barWidth - gap) / 2;
		p.chtX[i] = p.egtX[i] + barWidth + gap;
	}
	return p;
}

// A bars' scale in the units shown, for a high alarm and caution in degrees C: its
// red line is at the alarm, or with that off at the built-in one (above the caution)
BarScale barScale(float alarm, float caution, float builtInF, float lowF) {
	const float builtIn = tempShown((builtInF - 32) / 1.8);
	float red = !isnan(alarm) ? tempShown(alarm) : isnan(caution) ? builtIn : max(builtIn, tempShown(caution));
	return { min(tempShown((lowF - 32) / 1.8), red - degreesShown(100 / 1.8)), red };
}

/*****************************************************************************
 * The cylinder bars: the EGTs (grey) and the CHTs (green), amber over the
 * caution, red over the alarm, with a white mark at the highest of this
 * flight. The EGT scale runs from EGT_SCALE_LOW_F to its red line and the CHT
 * scale from CHT_SCALE_LOW_F to its red line, both red lines at the same
 * height (one dashed red line; with only one of the alarms on, it is only at
 * its bars), and a dashed yellow line at the CHT caution. A failed probe: its
 * bar covered, with a red X. A probe that is not fitted: no bar. In lean mode
 * a cyan mark above each EGT bar at its peak.
 *****************************************************************************/
void drawCylinderBars(int x0, int x1, int top, int bottom, const BarPlaces &p) {
	const int redY = top + 10;
	const Cylinders &s = cylinders;
	const BarScale egtScale = barScale(s.egtHighAlarm, s.egtHighCaution, 1400, EGT_SCALE_LOW_F);
	const BarScale chtScale = barScale(s.chtHighAlarm, s.chtHighCaution, 450, CHT_SCALE_LOW_F);
	auto yOf = [&](const BarScale &scale, float f) {
		float y = bottom - (bottom - redY) * (f - scale.low) / (scale.red - scale.low);
		return (int)constrain(lroundf(y), top, bottom + 1);
	};
	uint16_t red = rgb565(GAUGE_RED_COLOUR);
	auto redDashes = [&](int from, int to) {
		for (int x = from; x < to; x += 8) canvas->fillRect(x, redY, 5, 2, red);
	};
	const bool egtRed = !isnan(s.egtHighAlarm), chtRed = !isnan(s.chtHighAlarm);
	if (egtRed && chtRed) redDashes(x0, x1);
	if (!isnan(s.chtHighCaution)) {
		int cautionY = yOf(chtScale, tempShown(s.chtHighCaution));
		for (int x = x0 + 4; x < x1; x += 8) {
			canvas->drawFastHLine(x, cautionY, 3, rgb565(GAUGE_YELLOW_COLOUR));
		}
	}
	uint16_t white = rgb565(LINE_COLOUR);
	uint16_t cross = rgb565(FAILURE_X_COLOUR);
	// one bar, or its failure (the highest this flight has no mark when it is
	// below the bottom of the scale, a cold engine; as the Pi EFIS)
	auto bar = [&](const BarScale &scale, int x, int width, bool has, bool failed, float c, float maxC, int level, uint32_t colour) {
		if (has) {
			int y = yOf(scale, tempShown(c));
			canvas->fillRect(x, y, width, bottom - y + 1, rgb565(level == 2 ? GAUGE_RED_COLOUR : level == 1 ? GAUGE_YELLOW_COLOUR : colour));
			if (tempShown(maxC) >= scale.low) canvas->fillRect(x, yOf(scale, tempShown(maxC)) - 3, width, 2, white);
		} else if (failed) {
			canvas->fillRect(x, redY + 2, width, bottom - redY - 1, rgb565(TAPE_COVER_COLOUR));
			drawThickLine(x + 1, redY + 4, x + width - 2, bottom - 1, 3, cross);
			drawThickLine(x + 1, bottom - 1, x + width - 2, redY + 4, 3, cross);
		}
	};
	for (int i = 0; i < 4; i++) {
		if (egtRed && !chtRed) redDashes(p.egtX[i] - 3, p.egtX[i] + p.egtWidth);
		bar(egtScale, p.egtX[i], p.egtWidth, engine.hasEgt[i], engine.failEgt[i], engine.egt[i], extremes.maxEgt[i], alarmNow[ALARM_EGT + i], EGT_BAR_COLOUR);
		if (lean.active && engine.hasEgt[i]) {
			int y = yOf(egtScale, tempShown(lean.peak[i]));
			canvas->fillRect(p.egtX[i] - 3, y - 6, p.egtWidth + 6, 2, rgb565(SETTING_COLOUR));
		}
	}
	for (int i = 0; i < p.chts; i++) {
		if (chtRed && !egtRed) redDashes(p.chtX[i] - 3, p.chtX[i] + p.chtWidth);
		bar(chtScale, p.chtX[i], p.chtWidth, engine.hasCht[i], engine.failCht[i], engine.cht[i], extremes.maxCht[i], alarmNow[ALARM_CHT + i], CHT_BAR_COLOUR);
	}
	canvas->drawFastHLine(x0, bottom + 1, x1 - x0 + 1, white);
}

// The middle of cylinder i's pair of bars
int cylinderCentre(int x0, int x1, int i) {
	return x0 + (x1 - x0) / 4.0 * (i + 0.5);
}

// A cylinder's number, or for a CHT with one on each head the head's letter
const char *cylinderName(bool cht, int i) {
	static const char *const NUMBERS[] = { "1", "2", "3", "4" };
	return cht && cylinders.heads ? (i == 0 ? "L" : "R") : NUMBERS[i];
}

// The hottest cylinder (0 to 3) of EGT (cht false) or CHT, -1 if none has a value
int hottest(bool cht) {
	int best = -1;
	for (int i = 0; i < 4; i++) {
		bool has = cht ? engine.hasCht[i] : engine.hasEgt[i];
		float v = cht ? engine.cht[i] : engine.egt[i];
		if (has && (best < 0 || v > (cht ? engine.cht[best] : engine.egt[best]))) best = i;
	}
	return best;
}

/*****************************************************************************
 * A small box with a label (and the cylinder number, or the head's letter, in
 * a little box after it) and a value, as the EFIS's bottom row boxes. Filled amber or red for a
 * caution or alarm.
 *****************************************************************************/
void drawSmallBox(int x0, int y0, int x1, int y1, const char *label, const char *cylinder, const char *value, int level, bool flashedOff) {
	uint32_t fill = levelFill(level);
	roundBox(x0, y0, x1, y1, BUG_BOX_RADIUS, fill, level ? fill : VS_OUTLINE_COLOUR, 1);
	uint16_t labelColour = level ? rgb565(levelDigits(level)) : rgb565(TAPE_TEXT_COLOUR);
	int midY = (y0 + y1) / 2;
	// the name in the size of the digits, on their baseline, and the cylinder
	// number in a little box after it
	textAt(&FreeSans12pt7b, x0 + 4, midY + 8, label, labelColour);
	if (cylinder[0]) {
		int left = x0 + 5 + textAdvance(&FreeSans12pt7b, label);
		canvas->drawRoundRect(left, midY - 8, 12, 17, 2, labelColour);
		textMidAt(&FreeSans7pt7b, left + 6, midY, cylinder, labelColour);
	}
	if (!flashedOff) {
		textRightAt(&FreeSans12pt7b, x1 - 4, midY + 8, value, rgb565(levelDigits(level)));
	}
}

/*****************************************************************************
 * The top band, the same on every page: MAP and RPM
 *****************************************************************************/
void drawEngineTop() {
	char text[8];
	if (engine.hasMap) {
		mapText(text, sizeof(text), engine.map);
	} else {
		snprintf(text, sizeof(text), "---");
	}
	drawArcGauge(MAP_ARC_X, MAP_BOX_Y, MAP_ARC_RADIUS, true, mapScale, engine.hasMap, mapShown(engine.map), "MAP", text, units.hpa ? "" : "IN", alarmNow[ALARM_MAP],
		alarmFlashedOff(ALARM_MAP, 1));
	if (engine.hasRpm) {
		snprintf(text, sizeof(text), "%d", (int)lroundf(engine.rpm / 10) * 10);
	} else {
		snprintf(text, sizeof(text), "----");
	}
	drawArcGauge(RPM_ARC_X, RPM_ARC_Y, RPM_ARC_RADIUS, false, rpmScale, engine.hasRpm, engine.rpm, "RPM", text, "", alarmNow[ALARM_RPM],
		alarmFlashedOff(ALARM_RPM, 1));
	engineRule(ENGINE_RULE_TOP);
}

/*****************************************************************************
 * The bottom row: volts (a box off the left edge), flight time, amps (off the
 * right edge), as the EFIS's bottom row
 *****************************************************************************/
void drawEngineBottomRow() {
	const int top = ENGINE_ROW_TOP, bottom = ENGINE_ROW_BOTTOM, height = bottom - top + 1;
	const int baseline = bottom - 8;
	char text[12];
	uint16_t grey = rgb565(TAPE_TEXT_COLOUR);

	int level = alarmNow[ALARM_VOLTS];
	drawEdgeBoxFilled(true, top, height, 150, rgb565(levelFill(level)), rgb565(level ? levelFill(level) : VS_OUTLINE_COLOUR), 1);
	if (engine.hasVolts) {
		snprintf(text, sizeof(text), "%.1f", engine.volts);
	} else {
		snprintf(text, sizeof(text), "--.-");
	}
	if (!alarmFlashedOff(ALARM_VOLTS, 1)) {
		textRightAt(&FreeSans12pt7b, 130, baseline, text, rgb565(levelDigits(level)));
	}
	textAt(&FreeSans7pt7b, 133, bottom - 12, "V", level ? rgb565(levelDigits(level)) : grey);

	roundBox(158, top, 322, bottom, BUG_BOX_RADIUS, POINTER_BOX_COLOUR, VS_OUTLINE_COLOUR, 1);
	textAt(&FreeSans7pt7b, 164, bottom - 12, "FLT", grey);
	int minutes = (int)(engineTimes.flightMs / 60000);
	snprintf(text, sizeof(text), "%d:%02d", minutes / 60, minutes % 60);
	textRightAt(&FreeSans12pt7b, 316, baseline, text, rgb565(LINE_COLOUR));

	level = alarmNow[ALARM_AMPS];
	drawEdgeBoxFilled(false, top, height, 330, rgb565(levelFill(level)), rgb565(level ? levelFill(level) : VS_OUTLINE_COLOUR), 1);
	if (engine.hasAmps) {
		snprintf(text, sizeof(text), "%+.0f", engine.amps);
	} else {
		snprintf(text, sizeof(text), "---");
	}
	if (!alarmFlashedOff(ALARM_AMPS, 1)) {
		textRightAt(&FreeSans12pt7b, 400, baseline, text, rgb565(levelDigits(level)));
	}
	textAt(&FreeSans7pt7b, 403, bottom - 12, "A", level ? rgb565(levelDigits(level)) : grey);
}

/*****************************************************************************
 * The engine annunciations: the RDAC lost, alarms, failed senders, cautions,
 * most serious first. An alarm not yet acknowledged flashes. Fills "list"
 * with up to "max" and returns how many there are in all (Annunciation is
 * in EngineTypes.h).
 *****************************************************************************/
#define ANNUNCIATIONS_MAX		24		// more than can ever be at once

int collectAnnunciations(Annunciation *list, int max) {
	int count = 0;
	auto add = [&](const char *text, uint32_t colour, bool flash) {
		if (count < max) {
			strncpy(list[count].text, text, sizeof(list[0].text) - 1);
			list[count].text[sizeof(list[0].text) - 1] = 0;
			list[count].colour = colour;
			list[count].flash = flash;
		}
		count++;
	};
	// A group (EGT or CHT): the name and the cylinders at this level, "CHT 2 3"
	auto addGroup = [&](const char *name, int first, int level, uint32_t colour) {
		char text[24];
		int length = snprintf(text, sizeof(text), "%s", name);
		bool any = false, flash = false;
		for (int i = 0; i < 4; i++) {
			if (alarmNow[first + i] == level) {
				length += snprintf(text + length, sizeof(text) - length, " %d", i + 1);
				any = true;
				flash = flash || (level == 2 && !alarmAcked[first + i]);
			}
		}
		if (any) add(text, colour, flash);
	};
	// with one CHT probe on each head: "CHT LEFT", "CHT RIGHT" or "CHT BOTH"
	auto addCht = [&](int level, uint32_t colour) {
		if (!cylinders.heads) {
			addGroup("CHT", ALARM_CHT, level, colour);
			return;
		}
		bool left = alarmNow[ALARM_CHT] == level, right = alarmNow[ALARM_CHT + 1] == level;
		if (left || right) add(left && right ? "CHT BOTH" : left ? "CHT LEFT" : "CHT RIGHT", colour,
			level == 2 && ((left && !alarmAcked[ALARM_CHT]) || (right && !alarmAcked[ALARM_CHT + 1])));
	};
	auto single = [&](int channel, const char *name, int level, uint32_t colour) {
		if (alarmNow[channel] == level) add(name, colour, level == 2 && !alarmAcked[channel]);
	};

	if (!engine.rdac) {
		add("NO ENGINE DATA", WARNING_COLOUR, false);
	} else {
		single(ALARM_OILP, "OIL PRESS", 2, WARNING_COLOUR);
		single(ALARM_OILT, "OIL TEMP", 2, WARNING_COLOUR);
		addCht(2, WARNING_COLOUR);
		addGroup("EGT", ALARM_EGT, 2, WARNING_COLOUR);
		single(ALARM_RPM, "RPM", 2, WARNING_COLOUR);
		single(ALARM_VOLTS, "VOLTS", 2, WARNING_COLOUR);
		single(ALARM_AMPS, "AMPS", 2, WARNING_COLOUR);
		single(ALARM_MAP, "MAP", 2, WARNING_COLOUR);
		if (engine.failOilP) add("OIL P SENDER", CAUTION_COLOUR, false);
		if (engine.failOilT) add("OIL T SENDER", CAUTION_COLOUR, false);
		for (int i = 0; i < 4; i++) {
			char text[16];
			if (engine.failEgt[i]) { snprintf(text, sizeof(text), "EGT %d PROBE", i + 1); add(text, CAUTION_COLOUR, false); }
			if (engine.failCht[i]) { snprintf(text, sizeof(text), "CHT %s PROBE", cylinderName(true, i)); add(text, CAUTION_COLOUR, false); }
		}
		single(ALARM_OILP, "OIL PRESS", 1, CAUTION_COLOUR);
		single(ALARM_OILT, "OIL TEMP", 1, CAUTION_COLOUR);
		addCht(1, CAUTION_COLOUR);
		addGroup("EGT", ALARM_EGT, 1, CAUTION_COLOUR);
		single(ALARM_RPM, "RPM", 1, CAUTION_COLOUR);
		single(ALARM_VOLTS, "VOLTS", 1, CAUTION_COLOUR);
		single(ALARM_AMPS, "AMPS", 1, CAUTION_COLOUR);
		single(ALARM_MAP, "MAP", 1, CAUTION_COLOUR);
	}
	return count;
}

// One annunciation, centred on (cx, cy): outlined, or filled (the flash)
void drawPill(int cx, int cy, const char *text, uint32_t colour, bool filled) {
	int width = textAdvance(&FreeSansBold12pt7b, text) + 18;
	roundBox(cx - width / 2, cy - 12, cx + width / 2, cy + 12, 6, filled ? colour : POINTER_BOX_COLOUR, colour, 2);
	textMidAt(&FreeSansBold12pt7b, cx, cy, text, rgb565(filled ? LINE_COLOUR : colour));
}

/*****************************************************************************
 * The annunciations under the bottom row: room for two. An alarm not yet
 * acknowledged flashes (filled red, then outlined); the rest are steady.
 * When there are more, "+N" beside the first line (always in the same place,
 * beside where the widest one would end) counts the hidden ones, red if one
 * of them is an alarm, else amber, and flashes while a hidden alarm is not
 * yet acknowledged (a push on the main page then shows them all, see
 * drawAlertList()). Returns how many were drawn (the pages' hints go in the
 * space when there are none).
 *****************************************************************************/
int drawEngineAnnunciations() {
	Annunciation list[ANNUNCIATIONS_MAX];
	int total = min(collectAnnunciations(list, ANNUNCIATIONS_MAX), ANNUNCIATIONS_MAX);
	int shown = min(total, ENGINE_PILL_LINES);
	bool flashOn = (millis() / ENGINE_FLASH_MS) % 2 == 0;
	for (int line = 0; line < shown; line++) {
		drawPill(CENTRE_X, ENGINE_PILL_Y + line * ENGINE_PILL_GAP, list[line].text, list[line].colour, list[line].flash && flashOn);
	}
	bool hiddenAlarm = false, hiddenFlash = false;
	for (int i = shown; i < total; i++) {
		hiddenAlarm = hiddenAlarm || list[i].colour == WARNING_COLOUR;
		hiddenFlash = hiddenFlash || list[i].flash;
	}
	if (total > shown && (!hiddenFlash || flashOn)) {
		char text[8];
		snprintf(text, sizeof(text), "+%d", total - shown);
		int x = CENTRE_X + (textAdvance(&FreeSansBold12pt7b, ENGINE_WIDEST_PILL) + 18) / 2 + 6;
		textAt(&FreeSans12pt7b, x, ENGINE_PILL_Y + 8, text, rgb565(hiddenAlarm ? WARNING_COLOUR : CAUTION_COLOUR));
	}
	return shown;
}

// More annunciations than the two lines show (the push opens the list)
bool annunciationsHidden() {
	Annunciation none[1];
	return collectAnnunciations(none, 0) > ENGINE_PILL_LINES;
}

/*****************************************************************************
 * The alert list: every annunciation, over the middle of the main page,
 * opened by a push when there are more than the two lines show (the push
 * also acknowledges). One column up to six, as wide as the widest one can be;
 * two columns (down, then across) up to twelve; past that the last says
 * "+N MORE". Closed after ALERT_LIST_MS, by a push or a turn (which then does
 * nothing else), or by a new alert.
 *****************************************************************************/
void openAlertList() {
	alertListOpen = true;
	alertListOpened = millis();
#ifdef DEBUG
	Serial.printf("%.1f s: engine alert list opened\n", millis() / 1000.0);
#endif
}

void closeAlertList() {
#ifdef DEBUG
	if (alertListOpen) Serial.printf("%.1f s: engine alert list closed\n", millis() / 1000.0);
#endif
	alertListOpen = false;
}

void drawAlertList() {
	if (!alertListOpen) return;
	if (millis() - alertListOpened >= ALERT_LIST_MS) {
		closeAlertList();
		return;
	}
	Annunciation list[ANNUNCIATIONS_MAX];
	int total = min(collectAnnunciations(list, ANNUNCIATIONS_MAX), ANNUNCIATIONS_MAX);
	const int maxShown = 2 * ALERT_LIST_ROWS;
	if (total > maxShown) {
		// the last place says how many more
		bool alarm = false;
		for (int i = maxShown - 1; i < total; i++) alarm = alarm || list[i].colour == WARNING_COLOUR;
		snprintf(list[maxShown - 1].text, sizeof(list[0].text), "+%d MORE", total - (maxShown - 1));
		list[maxShown - 1].colour = alarm ? WARNING_COLOUR : CAUTION_COLOUR;
		total = maxShown;
	}
	bool twoColumns = total > ALERT_LIST_ROWS;
	int halfWidth = twoColumns ? ALERT_LIST_HALF_WIDTH_TWO
		: (textAdvance(&FreeSansBold12pt7b, ENGINE_WIDEST_PILL) + 18) / 2 + ALERT_LIST_MARGIN;
	roundBox(CENTRE_X - halfWidth, ALERT_LIST_TOP, CENTRE_X + halfWidth, ALERT_LIST_BOTTOM, 8, POINTER_BOX_COLOUR,
		VS_OUTLINE_COLOUR, 2);
	textCentreAt(&FreeSans7pt7b, CENTRE_X, ALERT_LIST_TOP + 15, "ALERTS", rgb565(TAPE_TEXT_COLOUR));
	for (int i = 0; i < total; i++) {
		int column = twoColumns ? i / ALERT_LIST_ROWS : 0, row = twoColumns ? i % ALERT_LIST_ROWS : i;
		int cx = twoColumns ? (column == 0 ? CENTRE_X - ALERT_LIST_COLUMN_OFFSET : CENTRE_X + ALERT_LIST_COLUMN_OFFSET) : CENTRE_X;
		drawPill(cx, ALERT_LIST_TOP + 35 + row * ENGINE_PILL_GAP, list[i].text, list[i].colour, false);
	}
}

// The page dots at the bottom: the page shown filled
void drawPageDots() {
	for (int i = 0; i < ENGINE_PAGE_COUNT; i++) {
		int x = CENTRE_X + (i - (ENGINE_PAGE_COUNT - 1) / 2.0) * 14;
		if (i == enginePage) {
			canvas->fillCircle(x, ENGINE_DOTS_Y, 4, rgb565(LINE_COLOUR));
		} else {
			canvas->drawCircle(x, ENGINE_DOTS_Y, 4, rgb565(TAPE_TEXT_COLOUR));
		}
	}
}

// A hint in small grey letters where the annunciations go
void drawHint(const char *text, uint32_t colour) {
	textCentreAt(&FreeSans7pt7b, CENTRE_X, ENGINE_PILL_Y + 4, text, rgb565(colour));
}

int annunciationCount() {
	Annunciation none[1];
	return collectAnnunciations(none, 0);
}

// With a fuel sender fitted: the fuel, and the OAT, on the line of the OAT
void drawFuelLine() {
	char text[48];
	int length = 0;
	if (valid.oat) length = snprintf(text, sizeof(text), "OAT %d C    ", (int)lroundf(oat));
	else length = snprintf(text, sizeof(text), "OAT --- C    ");
	if (fuel.input > 0) {
		if (engine.hasFuel) length += snprintf(text + length, sizeof(text) - length, "FUEL %.1f GAL    ", engine.fuel);
		else length += snprintf(text + length, sizeof(text) - length, "FUEL --- GAL    ");
	}
	if (fuel.pulsesPerGallon > 0) {
		if (engine.hasFlow) length += snprintf(text + length, sizeof(text) - length, "%.1f GAL/H", engine.flow);
		else length += snprintf(text + length, sizeof(text) - length, "--- GAL/H");
	}
	while (length > 0 && text[length - 1] == ' ') text[--length] = 0;
	textCentreAt(&FreeSans7pt7b, CENTRE_X, ENGINE_PILL_Y + 4, text, rgb565(TAPE_TEXT_COLOUR));
}

/*****************************************************************************
 * Page 1: the main page
 *****************************************************************************/
void drawEngineMain() {
	char text[12];
	// the hottest EGT and CHT
	int e = hottest(false), c = hottest(true);
	if (e >= 0) snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(engine.egt[e])));
	else snprintf(text, sizeof(text), "---");
	drawSmallBox(10, 192, 136, 222, "EGT", e >= 0 ? cylinderName(false, e) : "", text, e >= 0 ? alarmNow[ALARM_EGT + e] : 0, alarmFlashedOff(ALARM_EGT, 4));
	if (c >= 0) snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(engine.cht[c])));
	else snprintf(text, sizeof(text), "---");
	drawSmallBox(141, 192, 267, 222, "CHT", c >= 0 ? cylinderName(true, c) : "", text, c >= 0 ? alarmNow[ALARM_CHT + c] : 0, alarmFlashedOff(ALARM_CHT, 4));

	// (1.0.95: the left column is wider, for the bigger EGT and CHT names)
	const int x0 = 24, x1 = 262;
	const BarPlaces places = barPlaces(x0, x1, 18, 4);
	drawCylinderBars(x0, x1, 232, 326, places);
	// with one CHT on each head: the EGTs' numbers under their bars, the hottest black on their grey
	for (int i = 0; cylinders.heads && i < 4; i++) {
		int mid = places.egtX[i] + places.egtWidth / 2;
		int level = alarmNow[ALARM_EGT + i];
		if (i == e) canvas->fillRoundRect(mid - 10, 334, 21, 23, 3,
			rgb565(level == 2 ? GAUGE_RED_COLOUR : level == 1 ? GAUGE_YELLOW_COLOUR : EGT_BAR_COLOUR));
		textCentreAt(i == e ? &FreeSansBold12pt7b : &FreeSans12pt7b, mid, 353, cylinderName(false, i), rgb565(i == e ? OUTLINE_COLOUR : TAPE_TEXT_COLOUR));
	}
	for (int i = 0; i < places.chts; i++) {
		int mid = cylinders.heads ? places.chtX[i] + places.chtWidth / 2 : cylinderCentre(x0, x1, i);
		const char *number = cylinderName(true, i);
		if (i == c) {
			// the hottest CHT: its number black on its bar's colour
			int level = alarmNow[ALARM_CHT + i];
			canvas->fillRoundRect(mid - 10, 334, 21, 23, 3,
				rgb565(level == 2 ? GAUGE_RED_COLOUR : level == 1 ? GAUGE_YELLOW_COLOUR : CHT_BAR_COLOUR));
			textCentreAt(&FreeSansBold12pt7b, mid, 353, number, rgb565(OUTLINE_COLOUR));
		} else {
			textCentreAt(&FreeSans12pt7b, mid, 353, number, rgb565(TAPE_TEXT_COLOUR));
		}
	}
	canvas->drawFastVLine(274, 192, 163, rgb565(ENGINE_RULE_COLOUR));

	// oil pressure and oil temperature
	// past the end of the sender's range: LO or HI in place of the number
	if (engine.oilPOffScale) snprintf(text, sizeof(text), "%s", engine.oilPOffScale > 0 ? "HI" : "LO");
	else oilPText(text, sizeof(text), engine.oilP);
	drawStripGauge(286, 446, 248, oilPScale, engine.hasOilP, engine.failOilP, oilPShown(engine.oilP), "OIL P", text, oilPUnit(), false,
		alarmNow[ALARM_OILP], alarmFlashedOff(ALARM_OILP, 1));
	if (engine.oilTOffScale) snprintf(text, sizeof(text), "%s", engine.oilTOffScale > 0 ? "HI" : "LO");
	else snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(engine.oilT)));
	drawStripGauge(286, 446, 330, oilTScale, engine.hasOilT, engine.failOilT, tempShown(engine.oilT), "OIL T", text, tempUnit(), true,
		alarmNow[ALARM_OILT], alarmFlashedOff(ALARM_OILT, 1));
	engineRule(ENGINE_RULE_BOTTOM);

	drawEngineBottomRow();
	if (drawEngineAnnunciations() == 0 && (fuel.input > 0 || fuel.pulsesPerGallon > 0)) {
		drawFuelLine();
	} else if (annunciationCount() == 0) {
		// the OAT (degrees C, as the EFIS), with a degree sign before the C
		uint16_t grey = rgb565(TAPE_TEXT_COLOUR);
		if (valid.oat) snprintf(text, sizeof(text), "OAT %d", (int)lroundf(oat));
		else snprintf(text, sizeof(text), "OAT ---");
		int width = textAdvance(&FreeSans7pt7b, text) + 7 + textAdvance(&FreeSans7pt7b, "C");
		int left = CENTRE_X - width / 2;
		textAt(&FreeSans7pt7b, left, ENGINE_PILL_Y + 4, text, grey);
		left += textAdvance(&FreeSans7pt7b, text);
		degreeAt(left + 3, ENGINE_PILL_Y - 5, grey);
		textAt(&FreeSans7pt7b, left + 7, ENGINE_PILL_Y + 4, "C", grey);
	}
	drawAlertList();
}

/*****************************************************************************
 * Page 2: the cylinders (every EGT and CHT, the spreads, lean mode)
 *****************************************************************************/
void drawEngineCylinders() {
	const int x0 = 74, x1 = 414;
	const int barTop = 226, barBottom = 302, numberY = 321, chtY = 344;
	char text[24];
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), black = rgb565(OUTLINE_COLOUR);
	int e = hottest(false), c = hottest(true);
	const BarPlaces places = barPlaces(x0, x1, 26, 6);
	int egts = 0;						// the EGT probes there are
	for (int i = 0; i < 4; i++) egts += !probeOff(false, i);
	// (with one CHT on each head the EGTs are over their bars, a little apart)
	auto egtMid = [&](int i) { return cylinders.heads ? places.egtX[i] + places.egtWidth / 2 + (i % 2 ? 8 : -8) : cylinderCentre(x0, x1, i); };
	auto chtMid = [&](int i) { return cylinders.heads ? places.chtX[i] + places.chtWidth / 2 : cylinderCentre(x0, x1, i); };
	bool flashOff = engineLongPending && (millis() / LONG_PRESS_FLASH_MS) % 2 == 1;

	// the EGTs above the bars: the hottest black on the EGT grey; in lean mode
	// the difference from its peak once a cylinder has peaked, the first to
	// peak black on white and (once all have peaked) the last outlined
	textAt(&FreeSans7pt7b, 28, 210, "EGT", grey);
	for (int i = 0; i < 4; i++) {
		int mid = egtMid(i);
		if (!engine.hasEgt[i]) {
			textMidAt(&FreeSans12pt7b, mid, 205, probeOff(false, i) ? "OFF" : "---", probeOff(false, i) ? grey : white);
			continue;
		}
		if (lean.active && lean.peaked[i]) {
			snprintf(text, sizeof(text), "%+d", (int)lroundf(degreesShown(engine.egt[i] - lean.peak[i])));
			if (flashOff) continue;
			if (lean.order[i] == 1) {
				roundBox(mid - 30, 192, mid + 30, 218, 4, LINE_COLOUR, -1, 0);
				textMidAt(&FreeSansBold12pt7b, mid, 205, text, black);
			} else if (lean.peakedCount == egts && lean.order[i] == egts) {
				roundBox(mid - 30, 192, mid + 30, 218, 4, -1, LINE_COLOUR, 1);
				textMidAt(&FreeSansBold12pt7b, mid, 205, text, white);
			} else {
				textMidAt(&FreeSans12pt7b, mid, 205, text, white);
			}
			continue;
		}
		snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(engine.egt[i])));
		int level = alarmNow[ALARM_EGT + i];
		if (level > 0) {
			roundBox(mid - 30, 192, mid + 30, 218, 4, levelFill(level), -1, 0);
			if (!alarmFlashedOff(ALARM_EGT + i, 1)) textMidAt(&FreeSansBold12pt7b, mid, 205, text, rgb565(levelDigits(level)));
		} else if (i == e && !lean.active) {
			roundBox(mid - 30, 192, mid + 30, 218, 4, EGT_BAR_COLOUR, -1, 0);
			textMidAt(&FreeSansBold12pt7b, mid, 205, text, black);
		} else {
			textMidAt(&FreeSans12pt7b, mid, 205, text, white);
		}
	}

	drawCylinderBars(x0, x1, barTop, barBottom, places);
	for (int i = 0; i < 4; i++) {
		int mid = cylinders.heads ? places.egtX[i] + places.egtWidth / 2 : cylinderCentre(x0, x1, i);
		textCentreAt(&FreeSans12pt7b, mid, numberY, cylinderName(false, i), grey);
	}
	if (cylinders.heads) {
		textCentreAt(&FreeSans7pt7b, chtMid(0), numberY - 3, "LEFT", grey);
		textCentreAt(&FreeSans7pt7b, chtMid(1), numberY - 3, "RIGHT", grey);
	}

	// the CHTs below: the hottest black on the CHT green (amber or red for a
	// caution or alarm)
	textAt(&FreeSans7pt7b, 34, chtY + 4, "CHT", grey);
	for (int i = 0; i < places.chts; i++) {
		int mid = chtMid(i);
		if (!engine.hasCht[i]) {
			textMidAt(&FreeSans12pt7b, mid, chtY, probeOff(true, i) ? "OFF" : "---", probeOff(true, i) ? grey : white);
			continue;
		}
		snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(engine.cht[i])));
		int level = alarmNow[ALARM_CHT + i];
		if (level > 0) {
			roundBox(mid - 26, chtY - 12, mid + 26, chtY + 12, 4, levelFill(level), -1, 0);
			if (!alarmFlashedOff(ALARM_CHT + i, 1)) textMidAt(&FreeSansBold12pt7b, mid, chtY, text, rgb565(levelDigits(level)));
		} else if (i == c) {
			roundBox(mid - 26, chtY - 12, mid + 26, chtY + 12, 4, CHT_BAR_COLOUR, -1, 0);
			textMidAt(&FreeSansBold12pt7b, mid, chtY, text, black);
		} else {
			textMidAt(&FreeSans12pt7b, mid, chtY, text, white);
		}
	}

	// the bottom row: the spreads, or the lean status
	const int top = ENGINE_ROW_TOP, bottom = ENGINE_ROW_BOTTOM;
	if (lean.active) {
		uint16_t cyan = rgb565(SETTING_COLOUR);
		roundBox(118, top, 362, bottom, BUG_BOX_RADIUS, POINTER_BOX_COLOUR, SETTING_COLOUR, 2);
		if (egts > 0 && lean.peakedCount >= egts) {
			int last = 0;
			for (int i = 0; i < 4; i++) if (lean.order[i] == lean.peakedCount) last = i;
			snprintf(text, sizeof(text), "%+d", (int)lroundf(degreesShown(engine.egt[last] - lean.peak[last])));
			textAt(&FreeSans7pt7b, 128, bottom - 12, "LAST PEAK", cyan);
			if (!flashOff) textRightAt(&FreeSansBold12pt7b, 352, bottom - 8, text, cyan);
		} else {
			snprintf(text, sizeof(text), "PEAKED %d OF %d", lean.peakedCount, egts);
			if (!flashOff) textMidAt(&FreeSansBold12pt7b, CENTRE_X, (top + bottom) / 2, text, cyan);
		}
	} else {
		roundBox(104, top, 376, bottom, BUG_BOX_RADIUS, POINTER_BOX_COLOUR, VS_OUTLINE_COLOUR, 1);
		int y = bottom - 9;
		textAt(&FreeSans7pt7b, 112, y - 4, "SPREAD", grey);
		// hottest minus coolest of the ones with a value
		auto spread = [&](bool cht) {
			float lo = 1e6, hi = -1e6;
			int n = 0;
			for (int i = 0; i < 4; i++) {
				bool has = cht ? engine.hasCht[i] : engine.hasEgt[i];
				float v = cht ? engine.cht[i] : engine.egt[i];
				if (has) { lo = min(lo, v); hi = max(hi, v); n++; }
			}
			if (n < 2) snprintf(text, sizeof(text), "--");
			else snprintf(text, sizeof(text), "%d", (int)lroundf(degreesShown(hi - lo)));
		};
		textAt(&FreeSans7pt7b, 198, y - 4, "EGT", grey);
		spread(false);
		textRightAt(&FreeSans12pt7b, 262, y, text, white);
		textAt(&FreeSans7pt7b, 290, y - 4, "CHT", grey);
		spread(true);
		textRightAt(&FreeSans12pt7b, 366, y, text, white);
	}
	if (drawEngineAnnunciations() == 0) {
		if (lean.active) drawHint("PUSH: END   HOLD 1 S: START AGAIN", SETTING_COLOUR);
		else drawHint("PUSH: LEAN MODE", TAPE_TEXT_COLOUR);
	}
}

/*****************************************************************************
 * Page 3: the timers, and this flight's highest and lowest values
 *****************************************************************************/
void drawEngineTimers() {
	char text[16];
	uint16_t white = rgb565(LINE_COLOUR), grey = rgb565(TAPE_TEXT_COLOUR), cyan = rgb565(SETTING_COLOUR);
	bool flashOff = engineLongPending && (millis() / LONG_PRESS_FLASH_MS) % 2 == 1;

	// the timers on the left
	int y = 196;
	for (int row = 0; row < 5; row++) {
		const char *name = "";
		uint16_t colour = white;
		switch (row) {
			case 0: {
				int minutes = (int)(engineTimes.flightMs / 60000);
				name = "FLIGHT";
				snprintf(text, sizeof(text), "%d:%02d", minutes / 60, minutes % 60);
				break;
			}
			case 1:
				name = "ENGINE";
				snprintf(text, sizeof(text), "%.1f", floorf(engineTimes.hours() * 10) / 10);		// (rounded down, as on the settings pages)
				break;
			case 2: {
				// hours to the next oil change (a setting the pilot resets: cyan;
				// amber once due)
				float left = engineTimes.hoursToOilChange(oilChangeHours);
				name = "OIL CHG";
				snprintf(text, sizeof(text), "%.1f", left);
				colour = left <= 0 ? rgb565(CAUTION_COLOUR) : cyan;
				break;
			}
			case 4:
				name = "LOCAL";
				if (valid.utc) {
					int local = localMinutes();
					snprintf(text, sizeof(text), "%02d:%02d", local / 60, local % 60);
				} else {
					snprintf(text, sizeof(text), "--:--");
				}
				break;
			case 3:
				name = "UTC";
				if (valid.utc) snprintf(text, sizeof(text), "%02d:%02dZ", utcHour, utcMinute);
				else snprintf(text, sizeof(text), "--:--Z");
				break;
		}
		bool chosen = timerChoosing && ((timerChoice == TIMER_FLIGHT && row == 0) || (timerChoice == TIMER_OIL_CHANGE && row == 2));
		roundBox(38, y, 230, y + 28, BUG_BOX_RADIUS, POINTER_BOX_COLOUR, chosen ? SETTING_COLOUR : VS_OUTLINE_COLOUR, chosen ? 3 : 1);
		textAt(&FreeSans7pt7b, 44, y + 18, name, grey);
		if (!(chosen && flashOff)) textRightAt(&FreeSans12pt7b, 224, y + 22, text, colour);
		y += 33;
	}

	// this flight's highest and lowest on the right
	bool chosen = timerChoosing && timerChoice == TIMER_EXTREMES;
	if (chosen) {
		roundBox(244, 196, 446, 366, BUG_BOX_RADIUS, -1, SETTING_COLOUR, 3);
	}
	textAt(&FreeSans7pt7b, 252, 212, "THIS FLIGHT", chosen ? cyan : grey);
	int e = -1, c = -1;
	for (int i = 0; i < 4; i++) {
		if (extremes.maxEgt[i] > -99 && (e < 0 || extremes.maxEgt[i] > extremes.maxEgt[e])) e = i;
		if (extremes.maxCht[i] > -99 && (c < 0 || extremes.maxCht[i] > extremes.maxCht[c])) c = i;
	}
	y = 216;
	for (int row = 0; row < 6; row++) {
		char name[8];
		const char *kind = "MAX";
		bool has = true;
		switch (row) {
			case 0:
				snprintf(name, sizeof(name), "RPM");
				has = extremes.maxRpm > 0;
				snprintf(text, sizeof(text), "%d", (int)lroundf(extremes.maxRpm / 10) * 10);
				break;
			case 1:
				snprintf(name, sizeof(name), "OIL P");
				kind = "MIN";
				has = extremes.minOilP < 99;
				oilPText(text, sizeof(text), extremes.minOilP);
				break;
			case 2:
				snprintf(name, sizeof(name), "OIL T");
				has = extremes.maxOilT > -99;
				snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(extremes.maxOilT)));
				break;
			case 3:
				snprintf(name, sizeof(name), "CHT %s", c >= 0 ? cylinderName(true, c) : "");
				has = c >= 0;
				if (has) snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(extremes.maxCht[c])));
				break;
			case 4:
				snprintf(name, sizeof(name), e >= 0 ? "EGT %d" : "EGT", e + 1);
				has = e >= 0;
				if (has) snprintf(text, sizeof(text), "%d", (int)lroundf(tempShown(extremes.maxEgt[e])));
				break;
			case 5:
				snprintf(name, sizeof(name), "VOLTS");
				kind = "MIN";
				has = extremes.minVolts < 99;
				snprintf(text, sizeof(text), "%.1f", extremes.minVolts);
				break;
		}
		if (!has) snprintf(text, sizeof(text), "---");
		textAt(&FreeSans7pt7b, 252, y + 18, name, grey);
		textAt(&FreeSans7pt7b, 312, y + 18, kind, grey);
		if (!(chosen && flashOff)) textRightAt(&FreeSans12pt7b, 436, y + 21, text, white);
		canvas->drawFastHLine(252, y + 25, 184, rgb565(ENGINE_RULE_COLOUR));
		y += 24;
	}

	if (drawEngineAnnunciations() == 0) {
		if (resetMessage[0] && millis() - resetMessageTime < RESET_MESSAGE_MS) drawHint(resetMessage, LINE_COLOUR);
		else if (engineLongPending) drawHint("LET GO TO RESET", SETTING_COLOUR);
		else if (timerChoosing) drawHint("TURN: CHOOSE   HOLD 1 S: RESET", SETTING_COLOUR);
		else drawHint("PUSH: RESET A TIMER", TAPE_TEXT_COLOUR);
	}
}

/*****************************************************************************
 * The RDAC lost: everything crossed out (as the Blaze and the EFIS)
 *****************************************************************************/
void drawEngineDataLost() {
	engineRule(ENGINE_RULE_BOTTOM);
	uint16_t cover = rgb565(TAPE_COVER_COLOUR);
	for (int y = ENGINE_RULE_TOP + 4; y <= ENGINE_RULE_BOTTOM - 4; y++) {
		int half = rowHalfWidth[y] - 14;
		canvas->drawFastHLine(CENTRE_X - half, y, 2 * half, cover);
	}
	drawFailureFlag(40, ENGINE_RULE_TOP + 6, 401, ENGINE_RULE_BOTTOM - ENGINE_RULE_TOP - 11, "ENGINE DATA");
	drawEngineBottomRow();
	drawEngineAnnunciations();
}

/*****************************************************************************
 * Draw the engine page shown (the whole frame)
 *****************************************************************************/
void drawEnginePage() {
	// clear the circle (the corners outside it are always black)
	uint16_t black = rgb565(OUTLINE_COLOUR);
	for (int y = 0; y < SCREEN_SIZE; y++) {
		canvas->drawFastHLine(CENTRE_X - rowHalfWidth[y], y, 2 * rowHalfWidth[y], black);
	}
	drawEngineTop();
	if (!engine.rdac) {
		drawEngineDataLost();
	} else if (enginePage == PAGE_CYLINDERS) {
		drawEngineCylinders();
	} else if (enginePage == PAGE_TIMERS) {
		drawEngineTimers();
	} else {
		drawEngineMain();
	}
	drawPageDots();
}

/*****************************************************************************
 * A new caution, alarm or failed sender: back to the main page (in either display mode, so
 * the main page is there when the pilot switches to the engine)
 *****************************************************************************/
void engineAlertArrived() {
	enginePage = PAGE_MAIN;
	closeAlertList();						// the gauges are wanted, not the list
	timerChoosing = false;
	engineLongPending = false;
#ifdef DEBUG
	Serial.printf("%.1f s: engine main page (alert or mode switch)\n", millis() / 1000.0);
#endif
}

/*****************************************************************************
 * The knob on the engine pages (from readKnob(), UserInput.ino):
 *    turn: the next or previous page (on the timers page while choosing, the
 *          next timer)
 *    push: on the main page with more annunciations than two ("+N"), show
 *          them all (the alert list) and acknowledge the alarms; else
 *          acknowledge the alarms, if one is flashing; otherwise the page's
 *          action: start or end lean mode (cylinders), choose a timer to reset
 *          or stop choosing (timers)
 *    long press, let go: start lean mode again, or reset the chosen timer
 *    (the hold, 3 s, switches back to the EFIS: done in readKnob())
 *****************************************************************************/
void engineKnob(int event, int clicks) {
	// The alert list open: a turn or a push only closes it
	if (alertListOpen) {
		if (clicks != 0 || event == BUTTON_PUSH || event == BUTTON_LONG_RELEASE) {
			closeAlertList();
		}
		return;
	}
	if (clicks != 0) {
		if (enginePage == PAGE_TIMERS && timerChoosing) {
			// one step a turn however many clicks arrived together
			timerChoice = (timerChoice + (clicks > 0 ? 1 : TIMER_CHOICES - 1)) % TIMER_CHOICES;
		} else {
			enginePage = ((enginePage + clicks) % ENGINE_PAGE_COUNT + ENGINE_PAGE_COUNT) % ENGINE_PAGE_COUNT;
			timerChoosing = false;
		}
	}
	switch (event) {
		case BUTTON_LONG_START:
			engineLongPending = (enginePage == PAGE_TIMERS && timerChoosing) || (enginePage == PAGE_CYLINDERS && lean.active);
			break;
		case BUTTON_LONG_RELEASE:
			if (engineLongPending) {
				engineLongPending = false;
				if (enginePage == PAGE_CYLINDERS) {
					startLean();
					resetMessage = "";
				} else {
					if (timerChoice == TIMER_FLIGHT) {
						engineTimes.resetFlight();
						resetMessage = "FLIGHT TIME RESET";
					} else if (timerChoice == TIMER_OIL_CHANGE) {
						engineTimes.oilChanged();
						resetMessage = "OIL CHANGE RESET";
					} else {
						resetExtremes();
						resetMessage = "THIS FLIGHT RESET";
					}
					resetMessageTime = millis();
					timerChoosing = false;			// done: the message says what was reset
				}
#ifdef DEBUG
				Serial.printf("%.1f s: engine reset on page %d %s\n", millis() / 1000.0, enginePage + 1, resetMessage);
#endif
				break;
			}
			// (a long press with nothing to reset counts as a push)
		case BUTTON_PUSH:
			if (enginePage == PAGE_MAIN && engine.rdac && annunciationsHidden()) {
				acknowledgeAlarmsHere();			// more than two: show them all, and that is seeing them
				openAlertList();
			} else if (alarmUnacknowledged()) {
				acknowledgeAlarmsHere();
			} else if (enginePage == PAGE_CYLINDERS) {
				if (lean.active) stopLean();
				else startLean();
			} else if (enginePage == PAGE_TIMERS) {
				timerChoosing = !timerChoosing;
				timerChoice = TIMER_FLIGHT;
			}
			break;
		case BUTTON_HOLD:
			engineLongPending = false;
			break;
		default:
			break;
	}
}

// The knob left alone for this long: after the home timeout (as the EFIS) stop
// choosing a timer; after ENGINE_PAGE_TIMEOUT_MS go back to the main page. The
// cylinders page stays while lean mode is on (leaning takes longer than that).
void engineKnobIdle(uint32_t idle) {
	if (idle >= TIMER_CHOOSE_TIMEOUT_MS) {
		timerChoosing = false;
	}
	if (idle >= ENGINE_PAGE_TIMEOUT_MS && enginePage != PAGE_MAIN && !(enginePage == PAGE_CYLINDERS && lean.active)) {
		enginePage = PAGE_MAIN;
#ifdef DEBUG
		Serial.printf("%.1f s: engine page timeout, main page\n", millis() / 1000.0);
#endif
	}
}
