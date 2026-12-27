'use strict';

import { Container, Graphics, TextStyle, Text } from './pixi.mjs';
import { unitsText } from './units.mjs';
import { menuPages, KnobFocus } from './menuPages.mjs';

export const VERSION = '1.1.10';

/*****************************************************************************
 * Speed pages in the Menu: Airspeed Limits (the speeds that colour the speed tape) and V-Speeds (its tags), in
 * knots, kept on the Pi (aircraft_settings.py). One panel for each, made with AIRSPEED_LIMITS or V_SPEEDS. Opened
 * from the Menu on the controller (the Pi's own page). The engine speed settings use the same panel, with their own
 * pages (engineSpeedPages.mjs): there a value can be OFF, or one of a few choices (a tap changes it to the next). So do
 * the oil settings (engineOilPages.mjs), which are shown and typed in other units than they are kept in (a field's
 * from() and to()), and whose points have two numbers a line (the page's columns). And the cylinders'
 * (engineCylinderPages.mjs): a probe that is given another's thermocouple input trades places with it, also when the
 * other is not on the page. And the volts, amps and manifold pressure (engineElectricalPages.mjs), with calibrations: a
 * line with meter() shows the reading until what a meter says is typed there, and a line with tap() takes its value
 * from the reading. A title or the keys can be a function: they depend on the units chosen (units.mjs), and when those
 * change the page starts again. Also the times, units and clock (engineTimesPages.mjs) and the fuel (engineFuelPage.mjs);
 * the clock can be changed in the air (the page's inAir).
 *
 *   edit      the speeds; tap one (or Tab / arrows on a USB keyboard) and type with the keypad or keyboard.
 *             Only on the ground: in the air the speeds are shown but cannot be changed.
 *   confirm   the changes, old -> new, [Save] [Back]
 *   saving    waiting for the server's answer (it checks the speeds and the ground rule again, then saves)
 *   message   saved, or why not
 *   differ    the speeds were changed here and on the round display while they were apart: both sets side by side,
 *             [Use this display's] [Use the round display's] [Back]. The choice is used on all.
 *
 * The upper knob (menuPages.mjs) goes through the lines, Save and Cancel. A push on a line with a few choices, or one that
 * takes a reading, does what a tap does; numbers are typed on the screen. Closing goes back to the menu it was opened from.
 *
 * The same checks as the server (aircraft_settings.py), so the page says what is wrong before Save.
 ****************************************************************************/

// What the two speed pages have in common
const SPEEDS = {
    unit: ' kt',
    askText: 'Save these speeds?',
    checkText: 'Check them against the flight manual.',
    hintText: 'Tap a speed, then type it',
    doneText: 'The speed tape now shows them.',
};

/** Airspeed limits: the "airspeed" group (aircraft_settings.check_airspeed) */
export const AIRSPEED_LIMITS = {
    ...SPEEDS,
    group: 'airspeed',
    title: 'Airspeed Limits (kt)',
    savedTitle: 'Airspeed limits',
    fields: [
        { name: 'vso', label: 'Vso', text: 'Stall, landing' },
        { name: 'vs1', label: 'Vs1', text: 'Stall, clean' },
        { name: 'vfe', label: 'Vfe', text: 'Max flaps extended' },
        { name: 'vno', label: 'Vno', text: 'Max structural cruise' },
        { name: 'vne', label: 'Vne', text: 'Never exceed' },
    ],
    problem: ({ vso, vs1, vfe, vno, vne }) => {
        if (!(vso <= vs1 && vs1 < vno && vno < vne)) return 'Must be Vso <= Vs1 < Vno < Vne';
        if (!(vso < vfe && vfe <= vne)) return 'Must be Vso < Vfe <= Vne';
        return null;
    },
};

/** V-speeds: the "vspeeds" group, the speed tape's tags (aircraft_settings.check_vspeeds) */
export const V_SPEEDS = {
    ...SPEEDS,
    group: 'vspeeds',
    title: 'V-Speeds (kt)',
    savedTitle: 'V-speeds',
    fields: [
        { name: 'vr', label: 'Vr', text: 'Rotation' },
        { name: 'vx', label: 'Vx', text: 'Best angle of climb' },
        { name: 'vy', label: 'Vy', text: 'Best rate of climb' },
        { name: 'vg', label: 'Vg', text: 'Best glide' },
    ],
    problem: () => null,
};

const MAX_KT = 256;             // as aircraft_settings.MAX_KT (one byte on CAN)
const AIRBORNE_KT = 30;         // as aircraft_settings.AIRBORNE_KT: editing stops above this airspeed or ground speed
const MAX_DIGITS = 3;
const DIFFER_LINES = 10;        // a group with more shows only the ones that differ, this many
const LIVE = 'LIVE';            // the value of a line that shows the reading, until something is typed there
const MIN_LINES = 4;            // the keypad is at least as high as this many lines
// a page's title or keys: some depend on the units
const partOf = (part) => typeof part === 'function' ? part() : part;
const SAVE_WAIT_MS = 4000;      // give up waiting for the server's answer after this long

const CYAN = 0x00ffff;
const AMBER = 0xffb000;
const GREY = 0xbbbbbb;
const DIM = 0x666666;

export class AirspeedLimitsPanel {

    /*************************************************************************
     * @param {object} app - PixiJS Application (the primary canvas)
     * @param {function} sendCommand - sends a command object to the server
     * @param {object} page - AIRSPEED_LIMITS or V_SPEEDS, or a page of engineSpeedPages.mjs, engineOilPages.mjs, engineCylinderPages.mjs or
     *                        engineElectricalPages.mjs
     *************************************************************************/
    constructor(app, sendCommand, page) {
        this.app = app;
        this.page = page;
        this.fields = page.fields || [];    // the lines
        this.kept = page.keeps || page.fields;                  // the ones it can change (a trade changes another page's)
        this.groupFields = page.differFields || page.fields;    // all of the group's (this page may have only some)
        this.sendCommand = sendCommand;
        this.state = 'idle';
        this.saved = null;          // the limits when the page was opened
        this.values = {};           // what is being typed, as strings
        this.selected = 0;          // the field the keypad types into
        this.fresh = true;          // the next digit replaces the field (it was just selected)
        this.airborne = false;
        this.sharing = null;        // {other, theirs} while the other display's speeds differ, or null
        this.requestId = null;
        this.saveStartedAt = 0;
        this.answer = null;         // the server's answer to the save
        this.message = null;
        this.clock = null;
        this.unitsShown = null;     // the units (units.mjs) its numbers are in
        this.engine = null;         // the engine's facts, for the page's line of what is read now
        this.readingText = null;
        this.nowTexts = [];         // the texts of the lines that show a reading: {text, read}
        this.note = null;           // what the chosen line's note says now
        this.minus = false;         // the +/- key made the line's number negative, and it is not typed over yet
        this.heard = null;          // the engine's facts when a meter's number was typed
        this.before = {};           // the values when the line was chosen (a trade starts from them)
        this.overlay = new Container();
        this.focus = new KnobFocus();   // the upper knob: the lines ('line0' ...) and the buttons
        window.addEventListener('keydown', (e) => this.onKey(e));
    }

    /**
     * Open the page (from the Menu).
     * @param {object} limits The speeds in use, by name (vso ... or vr ...)
     */
    show(limits) {
        if (this.state !== 'idle' || !limits) return;
        this.saved = Object.fromEntries(this.groupFields.map(f => [f.name, limits[f.name]]));
        this.values = Object.fromEntries(this.kept.map(f => [f.name, f.meter ? LIVE : limits[f.name] === null ? 'OFF' : String(this.toShown(f, limits[f.name]))]));
        if (this.page.fieldsFor) this.fields = this.page.fieldsFor(this.values);
        this.before = { ...this.values };
        this.unitsShown = unitsText();
        this.selected = 0;
        this.fresh = true;
        this.focus.key = null;
        this.state = this.sharing ? 'differ' : 'edit';
        menuPages.enter(this);
        this.render();
    }

    /**
     * Called every frame.
     * @param {number|null} airspeed Knots, null when not valid
     * @param {number|null} groundSpeed Knots, null when not valid
     * @param {object|null} saveAnswer dataObject.aircraft_save: {id, ok, reason}
     * @param {object|null} limits The speeds in use, by name
     * @param {object|null} sharing dataObject.aircraft_sharing for these speeds: {other, theirs} when they differ
     * @param {object|null} engine dataObject.engine, for the page of the RPM sensors
     * @param {object|null} clock {hour, minute} UTC, for the page of the clock
     */
    update(airspeed, groundSpeed, saveAnswer, limits, sharing, engine, clock) {
        const differ = JSON.stringify(sharing || null) !== JSON.stringify(this.sharing);
        this.sharing = sharing || null;
        this.engine = engine;
        this.clock = clock;
        if (this.state === 'idle') return;
        const chosen = this.fields[this.selected];
        const note = this.state === 'edit' && chosen.note ? chosen.note(engine, this.values) : null;
        if (note !== this.note) {
            this.note = note;
            if (this.state === 'edit') this.render();
        }
        if (this.state === 'edit' && this.readingText) this.readingText.text = this.page.reading(this.values, engine, clock);
        if (this.state === 'edit') for (const { text, read } of this.nowTexts) text.text = read();
        const airborne = !this.page.inAir && [airspeed, groundSpeed].some(s => typeof s === 'number' && s > AIRBORNE_KT);
        if (airborne !== this.airborne) {
            this.airborne = airborne;
            if (this.state === 'edit' || this.state === 'confirm' || this.state === 'differ') this.render();
        }
        // The two displays' speeds differ, or no longer do; or new ones came while the page was open
        if (['edit', 'confirm', 'differ'].includes(this.state) && limits) {
            const changed = this.groupFields.some(f => limits[f.name] !== this.saved[f.name]);
            if (differ || changed || unitsText() !== this.unitsShown) {
                this.state = 'idle';
                this.show(limits);
            }
        }
        if (this.state === 'saving') {
            if (saveAnswer && saveAnswer.id === this.requestId) {
                this.showMessage(saveAnswer.ok, saveAnswer.reason);
            } else if (Date.now() - this.saveStartedAt > SAVE_WAIT_MS) {
                this.showMessage(false, 'No response from the server');
            }
        }
    }

    // ------------------------------------------------------------------ checks
    /** A value as it is shown */
    shown(f, value) {
        if (value === null || value === 'OFF') return f.none || 'OFF';
        if (f.format && Number.isFinite(Number(value))) return f.format(value);
        return f.choices ? f.choices[value] : (f.prefix || '') + String(value) + (f.suffix || '');
    }

    /** What a line's probe reads now */
    nowText(f) {
        return f.now(this.values[f.name] === 'OFF' ? null : Number(this.values[f.name]), this.values, this.engine);
    }

    /** What a line shows at its right: the value, or a reading */
    lineText(f) {
        if (f.line) return f.line(this.engine);
        const value = this.values[f.name];
        if (f.meter && value !== LIVE && value !== 'OFF') return value;     // (as typed: the setting it makes is not worked out yet)
        return value === LIVE ? f.live(this.saved[f.name], this.engine, this.values) : this.shown(f, value);
    }

    /** A kept value in the units it is shown in. 350 F, 600 F and a rise of 30 F are just over the highest whole C of
     *  their fields: they are shown as the highest, and stay as they are kept unless they are changed (numbers()) */
    toShown(f, value) {
        return f.from && value !== null ? Math.min(f.from(value), f.highest) : value;
    }

    /** The page's speeds as the numbers to keep (null for one that is off), or null if one is empty. One that was not
     *  changed stays exactly as it is kept */
    numbers() {
        const n = {};
        for (const f of this.kept) {
            if (this.values[f.name] === '') return null;
            if (f.meter) {
                n[f.name] = this.values[f.name] === LIVE ? this.saved[f.name] : f.meter(Number(this.values[f.name]), this.heard, this.values);
                continue;
            }
            const typed = this.values[f.name] === 'OFF' ? null : f.choices ? this.values[f.name] : Number(this.values[f.name]);
            n[f.name] = typed === this.toShown(f, this.saved[f.name]) ? this.saved[f.name] : f.to && typed !== null ? f.to(typed) : typed;
        }
        return n;
    }

    /** Why the speeds cannot be saved, or null (aircraft_settings.check_airspeed) */
    problem() {
        for (const f of this.kept) {
            const name = f.longLabel || f.label;
            if (this.values[f.name] === '') return name + ' is empty';
            const v = Number(this.values[f.name]);
            if (f.choices || this.values[f.name] === 'OFF' || this.values[f.name] === LIVE) continue;
            if (f.meter) {
                const wrong = f.meterProblem(v, this.heard, this.values);
                if (wrong) return wrong;
                continue;
            }
            if (f.step) {
                if (!(v >= f.lowest && v <= f.highest)) return name + ' must be ' + f.lowest + ' to ' + f.highest;
                if (Math.abs(v / f.step - Math.round(v / f.step)) > 1e-6) return name + ' must be in steps of ' + f.step;
            } else if (!(v > 0 && v < MAX_KT)) return name + ' must be 1 to ' + (MAX_KT - 1) + ' kt';
        }
        return this.page.problem({ ...this.saved, ...this.numbers() });
    }

    changes() {
        const n = this.numbers();
        if (!n) return [];
        return (this.page.listed ? this.page.listed(this.values) : this.kept).filter(f => n[f.name] !== this.saved[f.name]);
    }

    // ------------------------------------------------------------------ actions
    select(index) {
        this.selected = (index + this.fields.length) % this.fields.length;
        this.toLine();
        this.before = { ...this.values };
        this.fresh = true;
        this.minus = false;
        this.render();
    }

    /** A tap on a line: choose it. On one with a few choices: the next of them; on one that takes a reading: take it */
    tap(index) {
        const f = this.fields[index];
        if (f.choices) {
            const choices = Object.keys(f.choices);
            this.values[f.name] = choices[(choices.indexOf(this.values[f.name]) + 1) % choices.length];
            if (this.page.fieldsFor) this.fields = this.page.fieldsFor(this.values);
        }
        const reading = f.tap ? f.tap(this.engine, this.values) : null;
        if (reading !== null) this.values[f.target || f.name] = String(reading);
        this.select(index);
    }

    /** The highlight on the chosen line */
    toLine() { this.focus.key = 'line' + this.selected; }

    knobTurn(clicks) {
        this.focus.turn(clicks);
        const line = this.fields.findIndex((f, i) => this.focus.key === 'line' + i);
        if (this.state !== 'edit') return;
        if (line >= 0) this.select(line);
        else this.render();
    }
    knobPush() { this.focus.push(); }

    /** True if the key can be used on the chosen line */
    keyFits(key) {
        const f = this.fields[this.selected];
        if (key === 'Next') return true;
        if (key === 'Off') return !!f.off;
        if (key === '.') return !!f.decimals;
        if (key === '+/-') return !!f.signed;
        if (f.tap) return false;
        if (f.trades) return key >= f.lowest && key <= f.highest;
        return !f.choices;
    }

    /** Give the chosen line's probe this input; the probe that had it gets this one's */
    trade(input) {
        const { name } = this.fields[this.selected];
        this.toLine();
        this.values = { ...this.before };
        const other = this.kept.find(f => f.trades && f.name !== name && this.values[f.name] === input);
        if (other) this.values[other.name] = this.values[name];
        this.values[name] = input;
        this.fresh = true;
        this.render();
    }

    /** The trade the chosen line made, in words, or null */
    tradeText() {
        const chosen = this.fields[this.selected];
        if (!chosen.trades) return null;
        const other = this.page.listed(this.values).find(f => f.trades && f.name !== chosen.name && this.values[f.name] !== this.before[f.name]);
        if (!other) return null;
        return this.shown(chosen, this.values[chosen.name]) + ' is on ' + other.longLabel +
            (this.values[other.name] === 'OFF' ? ', which goes off' : ': they trade places');
    }

    off() {
        if (!this.keyFits('Off')) return;
        this.toLine();
        this.values = { ...this.before, ...(this.fields[this.selected].trades ? {} : this.values) };     // (no trade)
        this.values[this.fields[this.selected].name] = 'OFF';
        this.fresh = true;
        this.render();
    }

    digit(d) {
        if (!this.keyFits(d)) return;
        this.toLine();
        if (this.fields[this.selected].trades) {
            this.trade(d);
            return;
        }
        const { name, maxDigits } = this.fields[this.selected];
        const current = this.fresh ? (this.minus ? '-' : '') : this.values[name];
        if (current.replace('-', '').length >= (maxDigits || MAX_DIGITS) || (d === '.' && current.includes('.'))) return;
        this.values[name] = (current + d).replace(/^(-?)0+(?=\d)/, '$1');
        if (this.fields[this.selected].meter) this.heard = this.engine;     // the reading the meter's number goes with
        this.fresh = this.minus = false;
        this.render();
    }

    /** The +/- key: the sign of the number, or the start of a negative one */
    sign() {
        if (!this.keyFits('+/-')) return;
        this.toLine();
        const name = this.fields[this.selected].name;
        const current = this.values[name] === 'OFF' ? '' : this.values[name];
        if (current === '') this.fresh = false;
        this.values[name] = current.startsWith('-') ? current.slice(1) : '-' + current;
        this.minus = this.fresh && this.values[name].startsWith('-');       // (kept when the number is typed over)
        this.render();
    }

    deleteDigit() {
        if (!this.keyFits('Del')) return;
        this.toLine();
        const name = this.fields[this.selected].name;
        this.values[name] = this.fresh ? '' : this.values[name].slice(0, -1);
        this.fresh = false;
        if (this.values[name] === '' && this.fields[this.selected].meter) {
            this.values[name] = LIVE;
            this.fresh = true;
        }
        this.render();
    }

    canSave() {
        return !this.airborne && this.problem() === null && this.changes().length > 0;
    }

    review() {
        if (!this.canSave()) return;
        this.state = 'confirm';
        this.render();
    }

    save() {
        if (!this.canSave()) return;
        this.requestId = Date.now();
        this.saveStartedAt = Date.now();
        this.sendCommand({ aircraft_settings: { group: this.page.group, speeds: { ...this.saved, ...this.numbers() } }, request_id: this.requestId });
        this.state = 'saving';
        this.render();
    }

    /** Keep this display's speeds ('this') or the other's ('theirs'), on all */
    choose(use) {
        if (this.airborne || !this.sharing || !this.sharing.theirs) return;
        this.requestId = Date.now();
        this.saveStartedAt = Date.now();
        this.sendCommand({ aircraft_choose: { group: this.page.group, use: use }, request_id: this.requestId });
        this.state = 'saving';
        this.render();
    }

    back() {
        this.state = 'edit';
        this.focus.key = 'Save';
        this.render();
    }

    showMessage(ok, reason) {
        this.message = { ok: ok, reason: reason };
        this.state = 'message';
        this.render();
    }

    close() {
        this.state = 'idle';
        if (this.overlay.parent) this.overlay.parent.removeChild(this.overlay);
        this.clear();
        menuPages.back(this);
    }

    /** A USB keyboard: digits, Backspace, Tab / arrows / Enter to move, Enter on the last speed to review, Escape */
    onKey(e) {
        if (this.state === 'idle') return;
        const key = e.key;
        if (this.state === 'edit') {
            if (key === 'Escape') this.close();
            else if (this.airborne) return;
            else if (/^[0-9.]$/.test(key)) this.digit(key);
            else if (key === '-' && this.keyFits('+/-')) this.sign();
            else if (key === 'o' && this.keyFits('Off')) this.off();
            else if (key === 'Backspace') this.deleteDigit();
            else if (key === 'ArrowUp' || (key === 'Tab' && e.shiftKey)) this.select(this.selected - 1);
            else if (key === 'ArrowDown' || key === 'Tab') this.select(this.selected + 1);
            else if (key === 'Enter') {
                if (this.selected === this.fields.length - 1) this.review();
                else this.select(this.selected + 1);
            }
            else return;
        } else if (this.state === 'confirm') {
            if (key === 'Enter') this.save();
            else if (key === 'Escape') this.back();
            else return;
        } else if (this.state === 'differ') {
            if (key === 'Escape') this.close();
            else return;
        } else if (this.state === 'message') {
            if (key === 'Enter' || key === 'Escape') this.close();
            else return;
        } else {
            return;
        }
        e.preventDefault();
    }

    // ------------------------------------------------------------------ drawing
    clear() {
        // destroyed after the tap that caused the redraw has finished with them
        const old = this.overlay.removeChildren();
        setTimeout(() => { for (const child of old) child.destroy({ children: true, context: true }); }, 0);
    }

    render() {
        this.clear();
        this.focus.begin();
        if (this.state === 'edit' && this.focus.key === null) this.toLine();
        const w = this.app.screen.width;
        const h = this.app.screen.height;

        // Dimmed background; it swallows taps (a stray touch must not throw the edits away)
        const bg = new Graphics();
        bg.fillStyle = { color: 0x000000, alpha: 0.88 };
        bg.rect(0, 0, w, h);
        bg.fill();
        bg.eventMode = 'static';
        bg.on('pointerdown', (e) => { e.stopPropagation(); });
        this.overlay.addChild(bg);

        const boxWidth = Math.min(600, w - 20);
        const content = (this.state === 'edit') ? this.editContent(boxWidth)
                      : (this.state === 'differ') ? this.differContent(boxWidth) : this.rowsContent(boxWidth);
        const box = content.box;
        const boxHeight = content.height;
        box.position.set((w - boxWidth) / 2, Math.max(5, (h - boxHeight) / 2));

        const boxBg = new Graphics();
        boxBg.fillStyle = { color: 0x222222, alpha: 0.97 };
        boxBg.strokeStyle = { color: DIM, width: 2, alpha: 1.0, alignment: 1 };
        boxBg.roundRect(0, 0, boxWidth, boxHeight, 8);
        boxBg.fill();
        boxBg.stroke();
        box.addChildAt(boxBg, 0);
        this.overlay.addChild(box);

        this.focus.end(this.state === 'edit' ? 'line' + this.selected : this.state === 'differ' ? 'Back' : null);

        this.app.stage.addChild(this.overlay);      // (re)adding brings it to the front
    }

    /** The edit page: the speeds on the left, the keypad on the right, a status line and Save / Cancel */
    editContent(boxWidth) {
        const box = new Container();
        const padding = 10;
        const inner = boxWidth - 2 * padding;
        const fieldWidth = Math.round(inner * 0.58);
        const keypadX = padding + fieldWidth + 10;
        const keypadWidth = boxWidth - padding - keypadX;
        const titleHeight = 44;
        const rowHeight = 50;
        const top = padding + titleHeight + (this.page.subtitle ? 16 : 0);
        const editable = !this.airborne;
        const columns = this.page.columns || 1;             // the numbers in a line
        const lines = this.fields.length / columns;

        box.addChild(this.makeText(partOf(this.page.title), boxWidth / 2, padding + titleHeight / 2, 22, 0xffffff, true, 0.5));

        if (this.page.subtitle) box.addChild(this.makeText(this.page.subtitle, boxWidth / 2, padding + titleHeight + 4, 15, GREY, false, 0.5));

        this.nowTexts = [];
        // the speeds; with two numbers a line, the line's number before them
        const lineNumber = columns > 1 ? 24 : 0;
        const cellGap = 6;
        const cellWidth = (fieldWidth - lineNumber - (columns - 1) * cellGap) / columns;
        for (let i = 0; columns > 1 && i < lines; i++) {
            box.addChild(this.makeText(String(i + 1), padding + 6, top + i * rowHeight + (rowHeight - 6) / 2, 20, 0xffffff, true, 0));
        }
        this.fields.forEach((f, i) => {
            const row = new Container();
            row.position.set(padding + lineNumber + (i % columns) * (cellWidth + cellGap), top + Math.floor(i / columns) * rowHeight);
            const selected = editable && this.focus.key === 'line' + i;
            const rowBg = new Graphics();
            rowBg.fillStyle = { color: 0x333333, alpha: 0.95 };
            if (selected) rowBg.strokeStyle = { color: CYAN, width: 2, alpha: 1.0, alignment: 1 };
            rowBg.roundRect(0, 0, cellWidth, rowHeight - 6, 4);
            rowBg.fill();
            if (selected) rowBg.stroke();
            row.addChild(rowBg);
            const mid = (rowHeight - 6) / 2;
            if (f.mark) {
                const mark = new Graphics();
                mark.rect(10, mid - 10, 6, 20);
                mark.fill({ color: f.mark });
                row.addChild(mark);
            }
            if (columns === 1) row.addChild(this.makeText(f.label, f.mark || f.indent ? 26 : 12, mid, 20, 0xffffff, true, 0));
            if (f.text) row.addChild(this.makeText(f.text, 62, mid, 15, GREY, false, 0));
            const value = this.values[f.name];
            const right = f.now ? cellWidth - 82 : cellWidth - 12;       // (its reading now after it)
            if (f.now) {
                const text = this.makeText(this.nowText(f), cellWidth - 12, mid, 18, GREY, false, 1);
                this.nowTexts.push({ text, read: () => this.nowText(f) });
                row.addChild(text);
            }
            const shown = (selected && !this.fresh) ? value + '_' : (value === '' ? '---' : this.lineText(f));
            const valueText = this.makeText(shown, right, mid, columns > 1 ? 19 : 22, editable ? CYAN : DIM, true, 1);
            if (f.line || value === LIVE) this.nowTexts.push({ text: valueText, read: () => this.lineText(f) });
            row.addChild(valueText);
            if (editable) {
                row.eventMode = 'static';
                row.cursor = 'pointer';
                row.on('pointerdown', (e) => { e.stopPropagation(); this.tap(i); });
                this.focus.add('line' + i, () => { if (f.choices || f.tap) this.tap(i); });
            }
            box.addChild(row);
        });

        // the keypad
        const keys = ['1', '2', '3', '4', '5', '6', '7', '8', '9', 'Del', '0', 'Next'];
        const gap = 6;
        const keyWidth = (keypadWidth - 2 * gap) / 3;
        const extra = partOf(this.page.extraKeys) || [];
        const keyRows = extra.length > 0 ? 5 : 4;
        const keyHeight = (Math.max(lines, MIN_LINES) * rowHeight - 6 - (keyRows - 1) * gap) / keyRows;
        keys.forEach((k, j) => {
            const x = keypadX + (j % 3) * (keyWidth + gap);
            const y = top + Math.floor(j / 3) * (keyHeight + gap);
            const onTap = (k === 'Del') ? () => this.deleteDigit()
                        : (k === 'Next') ? () => this.select(this.selected + 1)
                        : () => this.digit(k);
            box.addChild(this.makeButton({ text: k, enabled: editable && this.keyFits(k), keypad: true, onTap: onTap, size: k.length > 1 ? 18 : 24 },
                x, y, keyWidth, keyHeight));
        });
        const extraWidth = (keypadWidth - (extra.length - 1) * gap) / extra.length;
        extra.forEach((k, j) => {
            box.addChild(this.makeButton({ text: k, enabled: editable && this.keyFits(k), keypad: true, size: k.length > 1 ? 18 : 24,
                                           onTap: () => k === 'Off' ? this.off() : k === '+/-' ? this.sign() : this.digit(k) },
                keypadX + j * (extraWidth + gap), top + 4 * (keyHeight + gap), extraWidth, keyHeight));
        });

        // status line: why it cannot be saved yet
        let statusY = top + Math.max(lines, MIN_LINES) * rowHeight;
        this.readingText = null;
        if (this.page.reading) {
            this.readingText = this.makeText(this.page.reading(this.values, this.engine, this.clock), boxWidth / 2, statusY + 14, 18, 0xffffff, false, 0.5);
            box.addChild(this.readingText);
            statusY += 26;
        }
        const problem = this.problem();
        const warning = !problem && this.page.warning ? this.page.warning(this.numbers()) : null;     // it can be saved
        const chosen = this.fields[this.selected];
        let status, colour;
        if (this.airborne) { status = 'Editing only on the ground'; colour = AMBER; }
        else if (problem) { status = problem; colour = AMBER; }
        else if (warning) { status = warning; colour = AMBER; }
        else if (chosen.note && chosen.note(this.engine, this.values)) { status = chosen.note(this.engine, this.values); colour = AMBER; }
        else if (this.tradeText()) { status = this.tradeText(); colour = AMBER; }
        else if (this.changes().length === 0) { status = this.page.hintText; colour = GREY; }
        else { status = this.changes().length + ' changed'; colour = GREY; }
        box.addChild(this.makeText(status, boxWidth / 2, statusY + 18, 18, colour, false, 0.5));

        // Save / Cancel
        const buttonsY = statusY + 36;
        const bw = (inner - 10) / 2;
        box.addChild(this.makeButton({ text: 'Save', accent: CYAN, enabled: this.canSave(), onTap: () => this.review() },
            padding, buttonsY, bw, rowHeight - 6));
        box.addChild(this.makeButton({ text: editable ? 'Cancel' : 'Back', onTap: () => this.close() },
            padding + bw + 10, buttonsY, bw, rowHeight - 6));

        return { box: box, height: buttonsY + rowHeight - 6 + padding };
    }

    /** The two displays' speeds, to choose from (as the round display's page) */
    differContent(boxWidth) {
        const box = new Container();
        const padding = 10;
        const theirs = this.sharing && this.sharing.theirs;
        let fields = this.groupFields, more = 0;
        if (fields.length > DIFFER_LINES) {
            if (theirs) fields = fields.filter(f => theirs[f.name] !== this.saved[f.name]);
            more = Math.max(fields.length - DIFFER_LINES, 0);
            fields = fields.slice(0, DIFFER_LINES);
        }
        // (228: the titles and the buttons; 12: a margin top and bottom)
        const lineHeight = Math.min(this.groupFields.length > 6 ? 25 : 32,
            Math.floor((this.app.screen.height - 12 - 228) / (fields.length + (more > 0 ? 1 : 0) + 1)));
        const size = this.groupFields.length > 6 ? 18 : 22;
        const other = (this.sharing && this.sharing.other) || 'OTHER DISPLAY';
        const x1 = boxWidth * 0.50, x2 = boxWidth * 0.80;
        box.addChild(this.makeText(partOf(this.page.differTitle || this.page.title), boxWidth / 2, padding + 18, 22, 0xffffff, true, 0.5));
        box.addChild(this.makeText('Do not match', boxWidth / 2, padding + 48, 22, AMBER, true, 0.5));
        let y = padding + 82;
        box.addChild(this.makeText('PI EFIS', x1, y, 15, GREY, false, 0.5));
        box.addChild(this.makeText(other, x2, y, 15, GREY, false, 0.5));
        fields.forEach((f, i) => {
            y += lineHeight;
            const second = i > 0 && fields[i - 1].label === f.label && !f.trades;     // the second number of a point
            const same = theirs && theirs[f.name] === this.saved[f.name];
            if (!second) box.addChild(this.makeText(f.longLabel || f.label, boxWidth * (size < 22 ? 0.06 : 0.14), y, size - 2, GREY, true, 0));
            box.addChild(this.makeText(this.shown(f, this.toShown(f, this.saved[f.name])), x1, y, size, same ? 0xffffff : AMBER, true, 0.5));
            box.addChild(this.makeText(theirs ? this.shown(f, this.toShown(f, theirs[f.name])) : '---', x2, y, size, same ? 0xffffff : AMBER, true, 0.5));
        });
        if (more > 0) {
            y += lineHeight;
            box.addChild(this.makeText('+' + more + ' more', boxWidth / 2, y, 16, AMBER, false, 0.5));
        }
        y += lineHeight - 6;
        const bw = boxWidth - 2 * padding;
        const enabled = !this.airborne && !!theirs;
        const buttons = [
            { text: "Use the Pi's on all", accent: CYAN, enabled: enabled, onTap: () => this.choose('this') },
            { text: "Use " + other.toLowerCase() + "'s on all", accent: CYAN, enabled: enabled, onTap: () => this.choose('theirs') },
            { text: 'Back', onTap: () => this.close() },
        ];
        for (const b of buttons) {
            box.addChild(this.makeButton(b, padding, y, bw, 40));
            y += 46;
        }
        return { box: box, height: y - 6 + padding };
    }

    /** The confirm, saving and message pages: rows of text and buttons, as the orientation panel */
    rowsContent(boxWidth) {
        const rows = [];
        if (this.state === 'confirm') {
            rows.push({ type: 'title', text: this.page.askText });
            const n = this.numbers();
            const many = this.changes().length > 5;
            for (const f of this.changes()) {
                rows.push({ type: 'text', text: (f.longLabel || f.label) + '   ' + this.shown(f, this.toShown(f, this.saved[f.name])) + '  →  ' +
                                this.shown(f, this.toShown(f, n[f.name])) + this.page.unit, color: CYAN, size: 22, height: many ? 32 : undefined });
            }
            rows.push({ type: 'text', text: this.page.checkText });
            rows.push({ type: 'buttons', buttons: [
                { text: 'Save', accent: CYAN, enabled: this.canSave(), onTap: () => this.save() },
                { text: 'Back', onTap: () => this.back() },
            ] });
        } else if (this.state === 'saving') {
            rows.push({ type: 'title', text: 'Saving' });
            rows.push({ type: 'text', text: 'Please wait...' });
        } else {
            const ok = this.message && this.message.ok;
            rows.push({ type: 'title', text: this.page.savedTitle + (ok ? ' saved' : ' not saved') });
            rows.push(ok ? { type: 'text', text: this.page.doneText }
                         : { type: 'text', text: (this.message && this.message.reason) || '', color: AMBER });
            rows.push({ type: 'button', text: 'OK', onTap: () => this.close() });
        }

        const box = new Container();
        const padding = 10;
        let height = padding;
        rows.forEach((row) => {
            const rowHeight = row.height || 50;
            const y = height;
            height += rowHeight;
            if (row.type === 'title') {
                box.addChild(this.makeText(row.text, boxWidth / 2, y + rowHeight / 2, 22, 0xffffff, true, 0.5));
            } else if (row.type === 'text') {
                box.addChild(this.makeText(row.text, boxWidth / 2, y + rowHeight / 2, row.size || 18,
                    row.color || GREY, false, 0.5));
            } else if (row.type === 'buttons') {
                const count = row.buttons.length;
                const bw = (boxWidth - 20 - 10 * (count - 1)) / count;
                row.buttons.forEach((b, j) => box.addChild(this.makeButton(b, 10 + j * (bw + 10), y, bw, rowHeight - 6)));
            } else if (row.type === 'button') {
                box.addChild(this.makeButton(row, 10, y, boxWidth - 20, rowHeight - 6));
            }
        });
        return { box: box, height: height + padding };
    }

    makeText(text, x, y, size, color, bold, anchorX) {
        const t = new Text({
            text: text,
            style: new TextStyle({
                fontFamily: 'Tahoma',
                fontSize: size,
                fill: color,
                fontWeight: bold ? 'bold' : 'normal',
            }),
        });
        t.anchor.set(anchorX, 0.5);
        t.position.set(x, y);
        return t;
    }

    makeButton(b, x, y, width, height) {
        const enabled = b.enabled !== false;
        const button = new Container();
        button.position.set(x, y);

        const bg = new Graphics();
        bg.fillStyle = { color: 0x333333, alpha: 0.95 };
        if (b.accent && enabled) bg.strokeStyle = { color: b.accent, width: 2, alpha: 1.0, alignment: 1 };
        bg.roundRect(0, 0, width, height, 4);
        bg.fill();
        if (b.accent && enabled) bg.stroke();
        button.addChild(bg);

        button.addChild(this.makeText(b.text, width / 2, height / 2, b.size || 20,
            enabled ? 0xffffff : DIM, false, 0.5));

        if (enabled) {
            button.eventMode = 'static';
            button.cursor = 'pointer';
            button.on('pointerdown', (e) => {
                e.stopPropagation();
                b.onTap();
            });
            if (!b.keypad) this.focus.add(b.text, b.onTap, button, width, height);
        }
        return button;
    }
}
