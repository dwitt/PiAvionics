'use strict';

export const VERSION = '1.0.22';

import { Container, Graphics, TextStyle, Text } from './pixi.mjs';
import { FAILURE_LOOK } from './failureLook.mjs';
import { ALERTS_SHOWN, MAIN, CYLINDERS as CYLINDERS_PAGE, TIMERS as TIMERS_PAGE } from './enginePages.mjs';

/*****************************************************************************
 * Engine display — the round backup display's engine pages
 * (ESP32-S3_EFIS/BackupEFIS, EngineDisplay.ino) redrawn for the EFIS's
 * second canvas, in place of the HSI (PLAN.md item 26).
 *
 * It draws from the server's engine facts ("engine" in the JSON,
 * engine_data.py), turned into what is shown by engineView.mjs (in the
 * units chosen): dashes for a value that is missing, LO or HI for an oil value
 * past the end of its sender's range, a red X over a failed
 * sender, and the annunciations in the round display's order. An alarm
 * flashes until it is acknowledged (the annunciation filled, and the digits
 * of the value), as on the round display. With ?engine=1, alerts, top or off it shows fixed
 * values instead (ENGINE_TEST_DATA, for looking at the layout).
 *
 * Three pages, as the round display: main, cylinders (with lean mode) and timers. Which one, and what the knob does on
 * them, is enginePages.mjs. The arcs, the annunciations and the page dots are on all of them; a touch on the dots shows
 * the next page, one on the annunciations acknowledges them. The alert list goes over the middle band of the main page.
 *
 * Layout of the main page, top to bottom: MAP and RPM arcs (MAP centred up and down in the top
 * band, on its own, which keeps its pointer clear of RPM's with the engine off), the
 * middle band (EGT and CHT bars on the left, oil pressure and oil
 * temperature on the right, the spare width split into three equal gaps),
 * the bottom row (volts, flight time, amps) under the two panels, then the
 * annunciations (up to four, in two columns when more than two), or the OAT
 * (and the fuel, with a fuel sender fitted) when there are none.
 *
 * Sizes follow the EFIS: stand-alone boxes 26 high with 8 px corners and a
 * grey outline (the HSI's DTK box), labels Tahoma 16, values Tahoma 20, the
 * big readouts Tahoma 28 bold (the HSI's heading box), annunciations Tahoma
 * 19 bold (annunciators.mjs).
 ****************************************************************************/

// ---- colours (the EFIS's tape colours and grey text) ----------------------
const WHITE = 0xffffff;
const CYAN = 0x00ffff;                // what the pilot sets, and lean mode
const GREY_TEXT = 0xbbbbbb;           // the tape labels
const BOX_OUTLINE = 0x666666;         // stand-alone boxes (the HSI's DTK box)
const RULE_COLOUR = 0x46464a;         // the lines between the bands
const GREEN = 0x08a040;               // the GI 275's green, as the round display (darker than the airspeed ribbon's)
const YELLOW = 0xffff00;
const RED = 0xff0000;
const EGT_BAR_COLOUR = GREY_TEXT;
const CHT_BAR_COLOUR = GREEN;
const WARNING_COLOUR = 0xff3b30;      // annunciations (failureLook.mjs)
const CAUTION_COLOUR = 0xffb000;
const COVER_COLOUR = 0x1a1c20;

// ---- layout (CSS pixels) --------------------------------------------------
// Portrait: the lower half of the screen, 576 x 512. Landscape: the right
// half, 512 x 576 (narrower and taller): the same RPM arc, a smaller MAP arc,
// and the extra height spread through the page.
const LAYOUTS = {
    portrait: {
        rpmArcY: 192,           // centre of the RPM arc (its pointer at the top clears the edge by 16)
        valueBoxY: 178,         // centre of the RPM value box (above its arc's centre, clear of the line below)
        mapBoxDrop: 20,         // the MAP box (and its name) this far below its arc's centre, clear of its numbers
        rpmRadius: 158,
        rpmXFromRight: 192,     // the RPM arc's centre this far in from the right edge
        mapRadius: 82,          // MAP is centred across the room left of the RPM arc (mapShift moves it from
                                // there), and up and down in the top band
        mapShift: 0,
        ruleTop: 214,           // lines across, above and below the middle band
        smallBoxTop: 224,       // the EGT and CHT boxes
        barsTop: 260,
        barsBottom: 356,
        cylNumberY: 374,        // centre of the cylinder numbers
        oilPLineY: 280,         // the oil gauges' scale lines
        oilTLineY: 362,
        ruleBottom: 394,
        rowTop: 402,            // the bottom row of boxes
        pillY: 448,             // centre of the first annunciation row (the second is PILL_GAP lower)
        dotsY: 502,             // the page dots
    },
    landscape: {
        rpmArcY: 208,
        valueBoxY: 194,
        mapBoxDrop: 20,
        rpmRadius: 158,
        rpmXFromRight: 180,
        mapRadius: 66,
        mapShift: 0,
        ruleTop: 230,
        smallBoxTop: 240,
        barsTop: 276,
        barsBottom: 388,
        cylNumberY: 406,
        oilPLineY: 300,
        oilTLineY: 394,
        ruleBottom: 426,
        rowTop: 436,
        pillY: 484,
        dotsY: 556,
    },
};
// How each arc is drawn: bands from 3 inside the scale line to bandInner, the
// tick lengths, the numbers' radius and size (RPM's the size of the cylinder
// numbers), the pointer, the red line
const RPM_LOOK = { bandInner: 21, tickLong: 23, tickShort: 14, numberRadius: 38, numberSize: 18,
                   pointerLength: 16, pointerHalf: 9, redWidth: 4 };
const MAP_LOOK = { bandInner: 10, tickLong: 15, tickShort: 9, numberRadius: 27, numberSize: 16,
                   pointerLength: 14, pointerHalf: 8, redWidth: 2 };
const MAP_BOX_HALF_HEIGHT = 14;
const ARC_START = 200 * Math.PI / 180;    // clockwise from 3 o'clock: lower left, over the top, to lower right
const ARC_END = 340 * Math.PI / 180;
const BOX_HEIGHT = 26;                // the EFIS's stand-alone box
const BOX_RADIUS = 8;
const CYL_PANEL_WIDTH = 257;          // the EGT and CHT boxes and the bars under them
const OIL_PANEL_WIDTH = 170;
const DOTS_TOUCH = { halfWidth: 110, above: 24 };     // a touch this near the page dots shows the next page
const PILL_GAP = 26;
const PILL_HEIGHT = 23;
const WIDEST_PILL = 'OIL P SENDER';   // sets the columns, and the count of the hidden ones goes beside where it would end
const PILL_COLUMN_GAP = 16;           // between the two columns
const LIST_TITLE = 34;                // the alert list: from its top to the middle of the first line

// ---- scales (the round display's, in the units shown) ---------------------
// RPM's and the oil's come with the values (rpmScale(), engineSpeedPages.mjs, engineOilPages.mjs and mapScale(), engineElectricalPages.mjs); these are for none
const RPM_SCALE = { low: 0, high: 4400, redLine: 4000, tickEvery: 500, labelEvery: 1000, labelDivisor: 1000,
                    bands: [[800, 3800, GREEN], [3800, 4000, YELLOW]] };
const MAP_SCALE = { low: 10, high: 32, redLine: null, tickEvery: 2, labelEvery: 10, labelDivisor: 1, bands: [] };
const OILP_SCALE = { low: 0, high: 80, bands: [[0, 10, RED], [10, 20, YELLOW], [20, 80, GREEN]] };
const OILT_SCALE = { low: 100, high: 260, bands: [[160, 230, GREEN], [230, 240, YELLOW], [240, 260, RED]] };
// degrees F, for ENGINE_TEST_DATA (engineCylinderPages.mjs)
const CYLINDER_SCALES = { egt: { low: 700, red: 1400, alarm: true, caution: null }, cht: { low: 100, red: 450, alarm: true, caution: 420 } };
const CYLINDERS = ['1', '2', '3', '4'], HEADS = ['L', 'R'];

// a value that is missing
const DASHES = '---';

// Tahoma's descent, as a part of the font size: Text is placed by its box,
// and this puts its baseline where it is wanted
const TAHOMA_DESCENT = 0.207;

/*****************************************************************************
 * Fixed values for the mock-up (inHg, rpm, degrees F, psi).
 * level: 0 normal, 1 caution, 2 alarm.
 ****************************************************************************/
export const ENGINE_TEST_DATA = {
    cruise: {
        map: 23.7, rpm: 3060,
        egt: [1290, 1323, 1310, 1270], maxEgt: [1302, 1335, 1318, 1281],
        cht: [355, 380, 348, 364], maxCht: [362, 384, 351, 368],
        egtLevel: [0, 0, 0, 0], chtLevel: [0, 0, 0, 0],
        rpmLevel: 0,
        oilP: 44, oilPLevel: 0, oilT: 196, oilTLevel: 0,
        volts: 14.0, voltsLevel: 0, amps: 6, flightMinutes: 5, oat: 9,
        alerts: [],
    },
    off: {      // engine off: no RPM, MAP at the air pressure (its pointer past the top of its scale), cold
        map: 31.0, rpm: 0, rpmLevel: 0,
        egt: [72, 72, 72, 72], maxEgt: [72, 72, 72, 72],
        cht: [72, 72, 72, 72], maxCht: [72, 72, 72, 72],
        egtLevel: [0, 0, 0, 0], chtLevel: [0, 0, 0, 0],
        oilP: 0, oilPLevel: 0, oilT: -40, oilTLevel: 0, oilTOffScale: 'LO',     // cold oil: below its sender's range
        volts: 12.4, voltsLevel: 0, amps: -3, flightMinutes: 0, oat: 9,
        alerts: [],
    },
    top: {      // the RPM pointer at the top of its arc, closest to the canvas above
        map: 21.5, rpm: 2200, rpmLevel: 0,
        egt: [1210, 1243, 1230, 1190], maxEgt: [1302, 1335, 1318, 1281],
        cht: [345, 368, 340, 352], maxCht: [362, 384, 351, 368],
        egtLevel: [0, 0, 0, 0], chtLevel: [0, 0, 0, 0],
        oilP: 46, oilPLevel: 0, oilT: 192, oilTLevel: 0,
        volts: 14.0, voltsLevel: 0, amps: 6, flightMinutes: 52, oat: 9,
        alerts: [],
    },
    alerts: {
        map: 25.1, rpm: 3850,
        egt: [1290, 1338, 1310, 1270], maxEgt: [1302, 1342, 1318, 1281],
        cht: [355, 434, 348, 364], maxCht: [362, 436, 351, 368],
        egtLevel: [0, 0, 0, 0], chtLevel: [0, 1, 0, 0],
        oilP: 8, oilPLevel: 2, oilT: 233, oilTLevel: 1,
        volts: 11.8, voltsLevel: 1, amps: 5, flightMinutes: 47, oat: 9,
        rpmLevel: 1,
        flash: { oil_p: true },
        alerts: [{ text: 'OIL PRESS', level: 2, flash: true }, { text: 'OIL TEMP', level: 1 },
                 { text: 'CHT 2', level: 1 }, { text: 'RPM', level: 1 }, { text: 'VOLTS', level: 1 }],
    },
};

export class EngineDisplay {

    /*************************************************************************
     * Constructor
     * @param {object} app Pixijs application (the second canvas)
     * @param {number} x Left of the display
     * @param {number} y Top of the display
     * @param {number} width
     * @param {number} height
     ************************************************************************/
    constructor(app, x, y, width, height) {
        this.app = app;
        this.width = width;
        this.height = height;
        this.container = new Container();
        this.container.position.set(x, y);
        // it covers the HSI's canvas, so a touch must not reach the HSI or its Route button under it
        this.container.eventMode = 'static';
        this.onTouchDots = null;    // optional functions, set by the page
        this.onTouchAlerts = null;
        this.container.on('pointertap', (event) => {
            const at = this.container.toLocal(event.global);
            const L = this.layout;
            const onAlerts = this._list ? at.y > L.ruleTop && at.y < L.ruleBottom
                                        : this._alertsThere && at.y > L.pillY - 20 && at.y < L.dotsY - DOTS_TOUCH.above;
            if (onAlerts) {
                if (this.onTouchAlerts) this.onTouchAlerts();
            } else if (this.onTouchDots && Math.abs(at.x - width / 2) <= DOTS_TOUCH.halfWidth && at.y >= L.dotsY - DOTS_TOUCH.above) {
                this.onTouchDots();
            }
        });
        app.stage.addChild(this.container);
        this._shown = null;         // what was drawn last (to draw again only on a change)
        this._alertsThere = false;  // for a touch: there are annunciations, and the alert list is open
        this._list = false;

        // the panels across the middle band, with three equal gaps
        const gap = (width - CYL_PANEL_WIDTH - OIL_PANEL_WIDTH) / 3;
        this.cylLeft = Math.round(gap);
        this.cylRight = this.cylLeft + CYL_PANEL_WIDTH;
        this.oilLeft = Math.round(this.cylRight + gap);
        this.oilRight = this.oilLeft + OIL_PANEL_WIDTH;
        this.layout = height > width ? LAYOUTS.landscape : LAYOUTS.portrait;
        const L = this.layout;
        this.rpmX = width - L.rpmXFromRight;
        // MAP in the middle of the room left of the RPM arc's lower left end
        this.mapX = Math.round((this.rpmX + L.rpmRadius * Math.cos(ARC_START)) / 2) + L.mapShift;
        // and up and down in the middle of the top band: from the top of its
        // pointer (at the top of the arc) to the bottom of its box
        const mapTop = L.mapRadius + 2 + MAP_LOOK.pointerLength;
        const mapBottom = L.mapBoxDrop + MAP_BOX_HALF_HEIGHT;
        this.mapY = Math.round((L.ruleTop - mapBottom + mapTop) / 2);
    }

    /*************************************************************************
     * Show the values (from engineView(), or ENGINE_TEST_DATA). Call every
     * frame: it draws again only when something shown has changed.
     * @param {object} engine
     * @param {number} now The current time in milliseconds (for the flashing)
     * @param {object} pages EnginePages.view(): the page and what is on it because of the knob
     ************************************************************************/
    update(engine, now = 0, pages = { page: MAIN }) {
        // an alarm flashes until it is acknowledged: its line filled with its digits showing, then neither
        const on = Math.floor(now / 1000 * FAILURE_LOOK.flashChangesPerSecond) % 2 == 0;
        const alerts = engine.alerts.map((alert) => ({ text: alert.text, level: alert.level, flash: !!alert.flash, filled: !!alert.flash && on }));
        this._off = on ? {} : engine.flash || {};       // the values whose digits are blanked now
        this._alertsThere = alerts.length > 0;
        this._list = !!pages.list && pages.page == MAIN;
        // (the RPM, manifold pressure and OAT as they are shown: they change a little with every message)
        const rounded = (value, step) => value == null ? null : Math.round(value / step);
        const key = JSON.stringify({ ...engine, pages: pages, alerts: alerts, rpm: rounded(engine.rpm, 10), oat: rounded(engine.oat, 1),
                                     map: engine.map == null ? null : engine.mapText || engine.map.toFixed(1) });
        if (key === this._shown) return;
        this._shown = key;
        this._draw(engine, alerts, pages);
    }

    _draw(engine, alerts, pages) {
        for (const child of this.container.removeChildren()) child.destroy();
        this.g = new Graphics();
        this.container.addChild(this.g);
        const L = this.layout;

        // black behind everything (it covers the HSI's canvas)
        this.g.rect(0, 0, this.width, this.height).fill({ color: 0x000000 });
        this.g.eventMode = 'static';

        // ---- top band: MAP and RPM ------------------------------------------
        this._arcGauge(this.mapX, this.mapY, L.mapRadius, true, MAP_LOOK, engine.mapScale || MAP_SCALE, engine.map, 'MAP',
                       this._off.map ? '' : engine.map == null ? DASHES : engine.mapText || engine.map.toFixed(1), engine.mapUnit ?? 'IN', engine.mapLevel || 0);
        this._arcGauge(this.rpmX, L.rpmArcY, L.rpmRadius, false, RPM_LOOK, engine.rpmScale || RPM_SCALE, engine.rpm, 'RPM',
                       this._off.rpm ? '' : engine.rpm == null ? DASHES : String(Math.round(engine.rpm / 10) * 10), '', engine.rpmLevel);
        this._rule(L.ruleTop);

        // ---- the page: the middle band and the bottom row --------------------
        this._rule(L.ruleBottom);
        if (pages.page == CYLINDERS_PAGE) {
            this._cylindersPage(engine, pages);
        } else if (pages.page == TIMERS_PAGE) {
            this._timersPage(engine, pages);
            this._bottomRow(engine);
        } else {
            this._mainPage(engine);
            this._bottomRow(engine);
            if (this._list) this._alertList(alerts);
        }

        // ---- annunciations, or what the knob does, or the OAT ----------------
        if (alerts.length > 0) {
            this._annunciations(alerts);
        } else if (pages.hint) {
            this._text(pages.hint.text, 16, pages.hint.active ? CYAN : pages.hint.message ? WHITE : GREY_TEXT, this.width / 2, L.pillY, 0.5, 0.5);
        } else {
            this._text('OAT ' + (engine.oat == null ? DASHES : Math.round(engine.oat)) + '°C' + (engine.fuel ? '      ' + engine.fuel : ''), 18, GREY_TEXT,
                       this.width / 2, L.pillY, 0.5, 0.5);
        }

        // ---- page dots -----------------------------------------------------
        for (let i = 0; i < 3; i++) {
            const dx = this.width / 2 + (i - 1) * 16;
            if (i == pages.page) {
                this.g.circle(dx, L.dotsY, 4).fill({ color: WHITE });
            } else {
                this.g.circle(dx, L.dotsY, 4).stroke({ color: GREY_TEXT, width: 1 });
            }
        }
    }

    // ------------------------------------------------------------------------
    // Page 1: the EGTs and CHTs as bars, the oil
    // ------------------------------------------------------------------------
    _mainPage(engine) {
        const L = this.layout;
        const hottestEgt = this._hottest(engine.egt);
        const hottestCht = this._hottest(engine.cht);
        const chtNames = engine.chtHeads ? HEADS : CYLINDERS;      // (one CHT probe on each head: its letter)
        const boxWidth = (CYL_PANEL_WIDTH - 5) / 2;
        this._smallBox(this.cylLeft, L.smallBoxTop, this.cylLeft + boxWidth, 'EGT', CYLINDERS[hottestEgt],
                       (this._off.egt || []).some(Boolean) ? '' : hottestEgt < 0 ? DASHES : String(engine.egt[hottestEgt]),
                       hottestEgt < 0 ? 0 : engine.egtLevel[hottestEgt]);
        this._smallBox(this.cylRight - boxWidth, L.smallBoxTop, this.cylRight, 'CHT', chtNames[hottestCht],
                       (this._off.cht || []).some(Boolean) ? '' : hottestCht < 0 ? DASHES : String(engine.cht[hottestCht]),
                       hottestCht < 0 ? 0 : engine.chtLevel[hottestCht]);
        const barsLeft = this.cylLeft + 12, barsRight = this.cylRight - 4;
        const places = this._barPlaces(barsLeft, barsRight, engine.chtHeads);
        this._cylinderBars(engine, barsLeft, barsRight, places, L.barsTop, L.barsBottom);
        if (engine.chtHeads) {          // the EGTs' numbers under their bars, the heads' letters between them
            places.egtX.forEach((x, i) => this._cylinderName(CYLINDERS[i], x + places.egtWidth / 2, i == hottestEgt, engine.egtLevel[i], EGT_BAR_COLOUR));
        }
        chtNames.slice(0, places.chtX.length).forEach((name, i) => {
            const mid = engine.chtHeads ? places.chtX[i] + places.chtWidth / 2 : barsLeft + (barsRight - barsLeft) / 4 * (i + 0.5);
            this._cylinderName(name, mid, i == hottestCht, engine.chtLevel[i], CHT_BAR_COLOUR);
        });
        const ruleX = Math.round((this.cylRight + this.oilLeft) / 2);
        this.g.rect(ruleX, L.smallBoxTop, 1, L.cylNumberY + 12 - L.smallBoxTop).fill({ color: RULE_COLOUR });

        this._stripGauge(this.oilLeft, this.oilRight, L.oilPLineY, engine.oilPScale || OILP_SCALE, engine.oilP, 'OIL P',
                         this._off.oil_p ? '' : engine.oilP == null ? DASHES : engine.oilPOffScale || engine.oilPText || String(Math.round(engine.oilP)), engine.oilPUnit || 'PSI',
                         engine.oilPLevel,
                         engine.oilPFailed);
        this._stripGauge(this.oilLeft, this.oilRight, L.oilTLineY, engine.oilTScale || OILT_SCALE, engine.oilT, 'OIL T',
                         this._off.oil_t ? '' : engine.oilT == null ? DASHES : engine.oilTOffScale || String(Math.round(engine.oilT)), engine.tempUnit || '°F',
                         engine.oilTLevel,
                         engine.oilTFailed);
    }

    // ------------------------------------------------------------------------
    // Page 2: every EGT above its bar and every CHT under it, the spreads, and
    // lean mode. The hottest is black on its bar's colour. In lean mode an EGT
    // that has peaked is the difference from its peak: the first to peak black
    // on white, and once all have, the last outlined.
    // ------------------------------------------------------------------------
    _cylindersPage(engine, pages) {
        const L = this.layout, lean = pages.lean, heads = engine.chtHeads;
        const x0 = 76, x1 = this.width - 32;
        const egtY = L.ruleTop + 21, barsTop = L.ruleTop + 40, barsBottom = L.ruleBottom - 65;
        const numberY = L.ruleBottom - 48, chtY = L.ruleBottom - 19;
        const places = this._barPlaces(x0, x1, heads, 28, 6, 40);
        const middle = (i) => x0 + (x1 - x0) / 4 * (i + 0.5);
        const egtBar = (i) => heads ? places.egtX[i] + places.egtWidth / 2 : middle(i);
        const egtX = (i) => egtBar(i) + (heads ? (i % 2 ? 12 : -12) : 0);        // (a little apart, over their bars)
        const chtX = (i) => heads ? places.chtX[i] + places.chtWidth / 2 : middle(i);
        const off = (list, i) => list && list[i];

        // a value, on a filled or outlined box (null: none)
        const value = (x, y, text, colour, bold, fill, outline = null) => {
            if (fill != null || outline != null) {
                const box = this.g.roundRect(x - 32, y - 13, 64, 26, 4);
                if (fill != null) box.fill({ color: fill });
                if (outline != null) box.stroke({ color: outline, width: 1 });
            }
            this._text(text, 20, colour, x, y, 0.5, 0.5, bold);
        };
        const temperature = (x, y, temp, notFitted, level, blank, hottest, colour) => {
            if (temp == null) value(x, y, notFitted ? 'OFF' : DASHES, notFitted ? GREY_TEXT : WHITE, false, null);
            else if (level > 0) value(x, y, blank ? '' : String(temp), this._levelDigits(level), true, this._levelFill(level));
            else if (hottest) value(x, y, String(temp), 0x000000, true, colour);
            else value(x, y, String(temp), WHITE, false, null);
        };

        this._text('EGT', 16, GREY_TEXT, 16, egtY, 0, 0.5);
        const hottestEgt = this._hottest(engine.egt), hottestCht = this._hottest(engine.cht);
        engine.egt.forEach((temp, i) => {
            const fall = lean ? lean.falls[i] : null;
            if (fall == null) {
                temperature(egtX(i), egtY, temp, off(engine.egtOff, i), engine.egtLevel[i], off(this._off.egt, i), i == hottestEgt && !lean, EGT_BAR_COLOUR);
            } else if (!pages.flashOff) {
                if (i == lean.first) value(egtX(i), egtY, fall, 0x000000, true, WHITE);
                else if (i == lean.last) value(egtX(i), egtY, fall, WHITE, true, null, WHITE);
                else value(egtX(i), egtY, fall, WHITE, false, null);
            }
        });

        this._cylinderBars(engine, x0, x1, places, barsTop, barsBottom);
        CYLINDERS.forEach((name, i) => this._text(name, 18, GREY_TEXT, egtBar(i), numberY, 0.5, 0.5));
        if (heads) ['LEFT', 'RIGHT'].forEach((name, i) => this._text(name, 13, GREY_TEXT, chtX(i), numberY, 0.5, 0.5));

        this._text('CHT', 16, GREY_TEXT, 16, chtY, 0, 0.5);
        places.chtX.forEach((_, i) => temperature(chtX(i), chtY, engine.cht[i], off(engine.chtOff, i), engine.chtLevel[i], off(this._off.cht, i), i == hottestCht, CHT_BAR_COLOUR));

        // the bottom row: the spreads, or how far lean mode is
        const midY = L.rowTop + BOX_HEIGHT / 2, midX = this.width / 2;
        const row = (half, outline) => this.g.roundRect(midX - half, L.rowTop, 2 * half, BOX_HEIGHT, BOX_RADIUS)
            .fill({ color: 0x000000 }).stroke({ color: outline, width: 2 });
        if (!lean) {
            row(160, BOX_OUTLINE);
            this._text('SPREAD', 13, GREY_TEXT, midX - 150, midY, 0, 0.5);
            [['EGT', engine.egtSpread, -70], ['CHT', engine.chtSpread, 50]].forEach(([name, spread, x]) => {
                this._text(name, 13, GREY_TEXT, midX + x, midY, 0, 0.5);
                this._text(spread == null ? DASHES : String(spread), 20, WHITE, midX + x + 96, midY, 1, 0.5);
            });
        } else if (lean.all) {
            row(130, CYAN);
            this._text('LAST PEAK', 13, CYAN, midX - 120, midY, 0, 0.5);
            if (!pages.flashOff) this._text(lean.lastFall, 20, CYAN, midX + 120, midY, 1, 0.5, true);
        } else {
            row(130, CYAN);
            if (!pages.flashOff) this._text(lean.status, 18, CYAN, midX, midY, 0.5, 0.5, true);
        }
    }

    // ------------------------------------------------------------------------
    // Page 3: the times on the left, this flight's highest and lowest on the
    // right. The one chosen to reset is outlined in cyan.
    // ------------------------------------------------------------------------
    _timersPage(engine, pages) {
        const g = this.g, L = this.layout;
        const left = 20, leftEnd = Math.round(this.width * 0.44), right = leftEnd + 22, rightEnd = this.width - 20;
        const pitch = Math.floor((L.ruleBottom - L.ruleTop - 10 - BOX_HEIGHT - 5) / 4);
        (engine.timers || []).forEach((timer, i) => {
            const y = L.ruleTop + 10 + i * pitch, chosen = timer.reset != null && timer.reset == pages.chosen;
            g.roundRect(left, y, leftEnd - left, BOX_HEIGHT, BOX_RADIUS).fill({ color: 0x000000 })
                .stroke({ color: chosen ? CYAN : BOX_OUTLINE, width: chosen ? 3 : 2 });
            this._text(timer.name, 16, GREY_TEXT, left + 9, y + BOX_HEIGHT / 2, 0, 0.5);
            // (the oil change is a setting the pilot resets: cyan, amber once it is due)
            const colour = timer.late ? CAUTION_COLOUR : timer.reset == 'oil_change' ? CYAN : WHITE;
            if (!(chosen && pages.flashOff)) this._text(timer.text, 20, colour, leftEnd - 9, y + BOX_HEIGHT / 2, 1, 0.5);
        });

        const chosen = pages.chosen == 'extremes';
        const top = L.ruleTop + 10, bottom = L.ruleTop + 10 + 4 * pitch + BOX_HEIGHT;
        g.roundRect(right, top, rightEnd - right, bottom - top, BOX_RADIUS).stroke({ color: chosen ? CYAN : BOX_OUTLINE, width: chosen ? 3 : 2 });
        this._text('THIS FLIGHT', 13, chosen ? CYAN : GREY_TEXT, right + 10, top + 13, 0, 0.5);
        const rowPitch = (bottom - top - 24) / 6;
        (engine.flight || []).forEach((row, i) => {
            const y = top + 24 + rowPitch * (i + 0.5);
            g.rect(right + 10, Math.round(top + 24 + rowPitch * i), rightEnd - right - 20, 1).fill({ color: RULE_COLOUR });
            this._text(row.name, 16, GREY_TEXT, right + 10, y, 0, 0.5);
            this._text(row.kind, 13, GREY_TEXT, right + 92, y, 0, 0.5);
            if (!(chosen && pages.flashOff)) this._text(row.text, 20, WHITE, rightEnd - 10, y, 1, 0.5);
        });
    }

    // ------------------------------------------------------------------------
    // Text with its baseline (anchorY 1), or its middle (0.5), at y
    // ------------------------------------------------------------------------
    _text(text, size, colour, x, y, anchorX = 0, anchorY = 1, bold = false) {
        const label = new Text({
            text: text,
            style: new TextStyle({ fontFamily: 'Tahoma', fontSize: size, fill: colour,
                                   fontWeight: bold ? 'bold' : 'normal' }),
        });
        label.anchor.set(anchorX, anchorY);
        label.position.set(x, anchorY == 1 ? y + TAHOMA_DESCENT * size : y);
        this.container.addChild(label);
        return label;
    }

    _rule(y) {
        this.g.rect(10, y, this.width - 20, 1).fill({ color: RULE_COLOUR });
    }

    _levelFill(level) {
        return level == 2 ? RED : level == 1 ? CAUTION_COLOUR : 0x000000;
    }

    _levelDigits(level) {
        return level == 1 ? 0x000000 : WHITE;
    }

    // the hottest cylinder, -1 when none has a value
    _hottest(values) {
        let best = -1;
        for (let i = 0; i < values.length; i++) {
            if (values[i] != null && (best < 0 || values[i] > values[best])) best = i;
        }
        return best;
    }

    // a red X over a failed sender (the EFIS's failure X)
    _cross(x0, y0, x1, y1) {
        const look = { color: FAILURE_LOOK.xColour, width: 3, alpha: FAILURE_LOOK.xAlpha };
        this.g.moveTo(x0, y0).lineTo(x1, y1).stroke(look);
        this.g.moveTo(x0, y1).lineTo(x1, y0).stroke(look);
    }

    // ------------------------------------------------------------------------
    // An arc gauge (MAP, RPM): the scale line, its bands inside it with the
    // ticks over them, a red line, a pointer outside the line pointing in, the
    // name, and the value in a box. The sizes are in look (RPM_LOOK, MAP_LOOK);
    // the small one (MAP) has a smaller box, mapBoxDrop below its centre.
    // ------------------------------------------------------------------------
    _arcGauge(cx, cy, r, small, look, scale, value, name, text, unit, level) {
        const g = this.g;
        const angle = (v) => {
            v = Math.min(Math.max(v, scale.low), scale.high);
            return ARC_START + (ARC_END - ARC_START) * (v - scale.low) / (scale.high - scale.low);
        };
        const at = (radius, a) => [cx + radius * Math.cos(a), cy + radius * Math.sin(a)];
        const arc = (radius, a0, a1, width, colour) => {
            g.moveTo(...at(radius, a0)).arc(cx, cy, radius, a0, a1).stroke({ color: colour, width: width });
        };

        const bandOuter = 3, bandInner = look.bandInner;
        arc(r - 1, ARC_START, ARC_END, 2, WHITE);
        for (const [low, high, colour] of scale.bands) {
            arc(r - (bandOuter + bandInner) / 2, angle(low), angle(high), bandInner - bandOuter, colour);
        }
        if (scale.tickEvery > 0) {
            for (let v = Math.ceil(scale.low / scale.tickEvery) * scale.tickEvery; v <= scale.high; v += scale.tickEvery) {
                const numbered = v % scale.labelEvery == 0;
                const a = angle(v);
                g.moveTo(...at(r - 1, a)).lineTo(...at(r - (numbered ? look.tickLong : look.tickShort), a)).stroke({ color: WHITE, width: 2 });
                if (numbered) {
                    this._text(String(v / scale.labelDivisor), look.numberSize, GREY_TEXT, ...at(r - look.numberRadius, a), 0.5, 0.5);
                }
            }
        }
        for (const limit of [scale.lowRedLine, scale.redLine]) {
            if (limit == null) continue;
            const a = angle(limit);
            g.moveTo(...at(r + 2, a)).lineTo(...at(r - bandInner - 2, a)).stroke({ color: RED, width: look.redWidth });
        }
        // the pointer: outside the scale line, pointing in at it (none without a value)
        if (value != null) {
            const a = angle(value);
            const length = look.pointerLength, half = look.pointerHalf;
            const c = Math.cos(a), s = Math.sin(a);
            const tip = r + 2, base = tip + length;
            g.poly([cx + tip * c, cy + tip * s,
                    cx + base * c - half * s, cy + base * s + half * c,
                    cx + base * c + half * s, cy + base * s - half * c])
                .fill({ color: level == 2 ? RED : level == 1 ? CAUTION_COLOUR : WHITE });
        }

        // the value box, the name above it
        const boxHalfWidth = small ? 40 : 54, boxHalfHeight = small ? MAP_BOX_HALF_HEIGHT : 21;
        const boxY = small ? cy + this.layout.mapBoxDrop : this.layout.valueBoxY;
        g.roundRect(cx - boxHalfWidth, boxY - boxHalfHeight, 2 * boxHalfWidth, 2 * boxHalfHeight, 4)
            .fill({ color: this._levelFill(level) }).stroke({ color: WHITE, width: small ? 1 : 2 });
        this._text(name, 18, GREY_TEXT, cx, boxY - boxHalfHeight - 5, 0.5, 1);
        if (small) {
            this._text(text, 20, this._levelDigits(level), cx - 6, boxY, 0.5, 0.5);
            this._text(unit, 11, level ? this._levelDigits(level) : GREY_TEXT, cx + boxHalfWidth - 3, boxY + boxHalfHeight - 4, 1, 1);
        } else {
            this._text(text, 28, this._levelDigits(level), cx, boxY, 0.5, 0.5, true);
        }
    }

    // ------------------------------------------------------------------------
    // A strip gauge (oil pressure, oil temperature): the name, a scale line
    // with its bands under it, a pointer above it, and the value and its unit
    // on the name's line over the right end (in an amber or red box for a
    // caution or alarm). A failed sender has no pointer and a red X over the
    // scale.
    // ------------------------------------------------------------------------
    _stripGauge(x0, x1, y, scale, value, name, text, unit, level, failed = false) {
        const g = this.g;
        const xOf = (v) => {
            v = Math.min(Math.max(v, scale.low), scale.high);
            return Math.round(x0 + (x1 - x0) * (v - scale.low) / (scale.high - scale.low));
        };
        const baseline = y - 24;
        this._text(name, 18, GREY_TEXT, x0, baseline);
        g.rect(x0, y, x1 - x0 + 1, 3).fill({ color: WHITE });
        for (const [low, high, colour] of scale.bands) {
            g.rect(xOf(low), y + 4, xOf(high) - xOf(low) + 1, 14).fill({ color: colour });
        }
        g.rect(x0, y - 5, 3, 23).fill({ color: WHITE });          // the end ticks
        g.rect(x1 - 2, y - 5, 3, 23).fill({ color: WHITE });

        const unitLabel = this._text(unit, 13, GREY_TEXT, x1, baseline, 1, 1);
        const valueRight = x1 - unitLabel.width - 4;
        if (level > 0) {
            g.roundRect(valueRight - 58, baseline - 28, x1 + 4 - (valueRight - 58), 33, 4).fill({ color: this._levelFill(level) });
            unitLabel.style.fill = this._levelDigits(level);
        }
        this._text(text, 28, this._levelDigits(level), valueRight, baseline, 1, 1, true);

        if (failed) {
            this._cross(x0, y - 5, x1, y + 18);
        } else if (value != null) {
            const xv = xOf(value);
            g.poly([xv, y - 1, xv - 9, y - 17, xv + 9, y - 17])
                .fill({ color: level == 2 ? RED : level == 1 ? CAUTION_COLOUR : WHITE })
                .stroke({ color: 0x000000, width: 1 });
        }
    }

    // ------------------------------------------------------------------------
    // Where the cylinder bars go between x0 and x1: for each cylinder an EGT
    // bar and a CHT bar, or with one CHT probe on each head (heads), for each
    // head a wide CHT bar between the EGT bars of its two cylinders
    // ------------------------------------------------------------------------
    _barPlaces(x0, x1, heads, width = 18, gap = heads ? 6 : 4, headWidth = 27) {
        const places = { egtX: [], chtX: [], egtWidth: width, chtWidth: heads ? headWidth : width };
        const part = (x1 - x0) / (heads ? 2 : 4);
        for (let i = 0; i < (heads ? 2 : 4); i++) {
            if (heads) {
                const x = Math.round(x0 + part * (i + 0.5) - places.chtWidth / 2);
                places.chtX.push(x);
                places.egtX.push(x - gap - width, x + places.chtWidth + gap);
            } else {
                const x = Math.round(x0 + i * part + (part - 2 * width - gap) / 2);
                places.egtX.push(x);
                places.chtX.push(x + width + gap);
            }
        }
        return places;
    }

    // ------------------------------------------------------------------------
    // The cylinder bars: the EGTs (grey) and the CHTs (green), yellow over the
    // caution, red over the alarm, a white mark at this flight's highest (none
    // while it is below the bottom of the scale: a cold engine), both red
    // lines at the same height (one dashed red line; with only one of the
    // alarms on, only at its bars) and a dashed yellow line at the CHT
    // caution. A probe that is not fitted has no value: no bar.
    // ------------------------------------------------------------------------
    _cylinderBars(engine, x0, x1, places, top, bottom) {
        const g = this.g;
        const { egt, cht } = engine.cylinderScales || CYLINDER_SCALES;
        const redY = top + 10;
        const yOf = (f, scale) => {
            const y = bottom - (bottom - redY) * (f - scale.low) / (scale.red - scale.low);
            return Math.round(Math.min(Math.max(y, top), bottom + 1));
        };
        const redDashes = (from, to) => { for (let x = from; x < to; x += 8) g.rect(x, redY, 5, 2).fill({ color: RED }); };
        if (egt.alarm && cht.alarm) redDashes(x0, x1);
        if (cht.caution != null) {
            const cautionY = yOf(cht.caution, cht);
            for (let x = x0 + 4; x < x1; x += 8) g.rect(x, cautionY, 3, 1).fill({ color: YELLOW });
        }
        // the bars (none without a value, a red X for a failed probe), and the highest marks
        const bars = (xs, width, scale, onlyRed, values, highest, levels, failed, colour) => xs.forEach((x, i) => {
            if (onlyRed) redDashes(x - 3, x + width);
            if (failed && failed[i]) {
                this._cross(x, bottom - 36, x + width, bottom);
            } else if (values[i] != null) {
                const y = yOf(values[i], scale);
                g.rect(x, y, width, bottom - y + 1).fill({ color: levels[i] == 2 ? RED : levels[i] == 1 ? YELLOW : colour });
            }
            if (highest[i] != null && highest[i] >= scale.low) g.rect(x, yOf(highest[i], scale) - 3, width, 2).fill({ color: WHITE });
        });
        bars(places.egtX, places.egtWidth, egt, egt.alarm && !cht.alarm, engine.egt, engine.maxEgt, engine.egtLevel, engine.egtFailed, EGT_BAR_COLOUR);
        bars(places.chtX, places.chtWidth, cht, cht.alarm && !egt.alarm, engine.cht, engine.maxCht, engine.chtLevel, engine.chtFailed, CHT_BAR_COLOUR);
        g.rect(x0, bottom + 1, x1 - x0 + 1, 1).fill({ color: WHITE });
    }

    // a cylinder's number (or a head's letter) under the bars; the hottest's black on its bar's colour
    _cylinderName(name, mid, hot, level, colour) {
        const y = this.layout.cylNumberY;
        if (hot) this.g.roundRect(mid - 11, y - 12, 22, 24, 3).fill({ color: level == 2 ? RED : level == 1 ? YELLOW : colour });
        this._text(name, 18, hot ? 0x000000 : GREY_TEXT, mid, y, 0.5, 0.5, hot);
    }

    // ------------------------------------------------------------------------
    // A stand-alone box with a name (and the cylinder number, or the head's letter, in a little box
    // after it) and a value, filled amber or red for a caution or alarm
    // ------------------------------------------------------------------------
    _smallBox(x0, y0, x1, name, cylinder, value, level) {
        const g = this.g;
        const fill = this._levelFill(level);
        g.roundRect(x0, y0, x1 - x0, BOX_HEIGHT, BOX_RADIUS).fill({ color: fill })
            .stroke({ color: level ? fill : BOX_OUTLINE, width: 2 });
        const nameColour = level ? this._levelDigits(level) : GREY_TEXT;
        const midY = y0 + BOX_HEIGHT / 2;
        const label = this._text(name, 16, nameColour, x0 + 6, midY, 0, 0.5);
        if (cylinder) {                 // (undefined: no cylinder has a value)
            const left = x0 + 8 + label.width;
            g.roundRect(left, midY - 8, 13, 16, 2).stroke({ color: nameColour, width: 1 });
            this._text(cylinder, 12, nameColour, left + 6.5, midY, 0.5, 0.5);
        }
        this._text(value, 20, this._levelDigits(level), x1 - 6, midY, 1, 0.5);
    }

    // ------------------------------------------------------------------------
    // The bottom row: volts under the cylinders, flight time in the middle,
    // amps under the oil gauges
    // ------------------------------------------------------------------------
    _bottomRow(engine) {
        const g = this.g;
        const rowTop = this.layout.rowTop;
        const midY = rowTop + BOX_HEIGHT / 2;
        const box = (x0, x1, level) => {
            const fill = this._levelFill(level);
            g.roundRect(x0, rowTop, x1 - x0, BOX_HEIGHT, BOX_RADIUS).fill({ color: fill })
                .stroke({ color: level ? fill : BOX_OUTLINE, width: 2 });
        };
        const sideWidth = 110, flightWidth = 150;

        const level = engine.voltsLevel;
        box(this.cylLeft, this.cylLeft + sideWidth, level);
        const unitColour = level ? this._levelDigits(level) : GREY_TEXT;
        const v = this._text('V', 13, unitColour, this.cylLeft + sideWidth - 6, midY + 7, 1, 1);
        this._text(this._off.volts ? '' : engine.volts == null ? DASHES : engine.volts.toFixed(1), 20, this._levelDigits(level), v.x - v.width - 3, midY, 1, 0.5);

        const fx = this.width / 2 - flightWidth / 2;
        box(fx, fx + flightWidth, 0);
        this._text('FLT', 13, GREY_TEXT, fx + 7, midY + 7, 0, 1);
        const hours = Math.floor(engine.flightMinutes / 60), minutes = engine.flightMinutes % 60;
        this._text(hours + ':' + String(minutes).padStart(2, '0'), 20, WHITE, fx + flightWidth - 7, midY, 1, 0.5);

        const ampsLevel = engine.ampsLevel || 0;
        box(this.oilRight - sideWidth, this.oilRight, ampsLevel);
        const a = this._text('A', 13, ampsLevel ? this._levelDigits(ampsLevel) : GREY_TEXT, this.oilRight - 6, midY + 7, 1, 1);
        this._text(this._off.amps ? '' : engine.amps == null ? DASHES : (engine.amps >= 0 ? '+' : '') + engine.amps, 20, this._levelDigits(ampsLevel), a.x - a.width - 3, midY, 1, 0.5);
    }

    // ------------------------------------------------------------------------
    // The annunciations, most serious first, outlined in their colour (filled
    // with black text as an alarm flashes): one or
    // two in a column in the middle, three or four in two columns (down the
    // left column first), and "+N" beside the top right one when there are
    // more (red if one of them is an alarm, flashing if that is not acknowledged)
    // ------------------------------------------------------------------------
    _annunciations(alerts) {
        const columnWidth = this._pillColumn();
        const twoColumns = alerts.length > 2;
        const columnX = twoColumns ? [this.width / 2 - (columnWidth + PILL_COLUMN_GAP) / 2,
                                      this.width / 2 + (columnWidth + PILL_COLUMN_GAP) / 2]
                                   : [this.width / 2];
        alerts.slice(0, ALERTS_SHOWN).forEach((alert, index) => {
            const x = columnX[Math.floor(index / 2)];
            const y = this.layout.pillY + (index % 2) * PILL_GAP;
            this._pill(this.g, alert.text, alert.level, alert.filled, x, y);
        });
        const hidden = alerts.slice(ALERTS_SHOWN);
        const blank = hidden.some((alert) => alert.flash) && !hidden.some((alert) => alert.filled);
        if (hidden.length > 0 && !blank) {
            // beside where the widest would end in the right column, so it is always in the same place
            const level = Math.max(...hidden.map((alert) => alert.level));
            this._text('+' + hidden.length, 18, this._alertColour(level), columnX[1] + columnWidth / 2 + 8, this.layout.pillY, 0, 0.5);
        }
    }

    _alertColour(level) {
        return level == 2 ? WARNING_COLOUR : CAUTION_COLOUR;
    }

    // the width of the widest annunciation
    _pillColumn() {
        const widest = new Text({ text: WIDEST_PILL, style: new TextStyle({ fontFamily: 'Tahoma', fontSize: 19, fontWeight: 'bold' }) });
        const width = widest.width + 20;
        widest.destroy();
        return width;
    }

    // one annunciation with its middle at x, y
    _pill(g, text, level, filled, x, y) {
        const colour = this._alertColour(level);
        const label = this._text(text, 19, filled ? 0x000000 : colour, x, y, 0.5, 0.5, true);
        const pillWidth = label.width + 20;
        const pill = g.roundRect(x - pillWidth / 2, y - PILL_HEIGHT / 2, pillWidth, PILL_HEIGHT, 5);
        if (filled) pill.fill({ color: colour });
        pill.stroke({ color: colour, width: 2 });
    }

    // ------------------------------------------------------------------------
    // The alert list, over the middle band: every annunciation, down one
    // column or two, and "+N MORE" in the last place if that is not enough
    // ------------------------------------------------------------------------
    _alertList(alerts) {
        const L = this.layout, top = L.ruleTop + 5, bottom = L.ruleBottom - 5;
        const rows = Math.floor((bottom - top - LIST_TITLE - PILL_HEIGHT / 2 - 4) / PILL_GAP) + 1;
        const lines = alerts.slice(0, 2 * rows);
        if (alerts.length > lines.length) {
            const rest = alerts.slice(lines.length - 1);
            lines[lines.length - 1] = { text: '+' + rest.length + ' MORE', level: Math.max(...rest.map((alert) => alert.level)) };
        }
        const columnWidth = this._pillColumn(), two = lines.length > rows;
        const halfWidth = (two ? columnWidth + PILL_COLUMN_GAP / 2 : columnWidth / 2) + 14;
        const g = new Graphics();       // (its own, over the page's text)
        this.container.addChild(g);
        g.roundRect(this.width / 2 - halfWidth, top, 2 * halfWidth, bottom - top, 8).fill({ color: 0x000000 }).stroke({ color: WHITE, width: 2 });
        this._text('ALERTS', 13, GREY_TEXT, this.width / 2, top + 13, 0.5, 0.5);
        lines.forEach((alert, i) => {
            const x = this.width / 2 + (two ? (i < rows ? -1 : 1) * (columnWidth + PILL_COLUMN_GAP) / 2 : 0);
            this._pill(g, alert.text, alert.level, false, x, top + LIST_TITLE + (i % rows) * PILL_GAP);
        });
    }
}
