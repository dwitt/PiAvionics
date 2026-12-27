'use strict';

import { riseFrom } from './units.mjs';

export const VERSION = '1.0.0';

/*****************************************************************************
 * The engine's three pages: which one is shown, what the lower knob does on them, and lean mode. The same rules as the
 * round display's (engineKnob() and engineKnobIdle() in EngineDisplay.ino, updateLean() in EngineData.ino); change both
 * together. No drawing in here (engineDisplay.mjs has that), so it can be tested alone.
 *
 *   Turn: the next or previous page; on the Timers page while choosing, the next timer.
 *   Push: Cylinders: start or end lean mode. Timers: choose a timer to reset, or stop choosing.
 *   Held 1 s and let go: start lean mode again, or reset the timer chosen (else it is a push).
 *   Left alone: choosing a timer stops after 10 s; the other pages go back to Main after 30 s, but not in lean mode.
 *   A new alert goes back to Main.
 ****************************************************************************/
export const MAIN = 0, CYLINDERS = 1, TIMERS = 2;
const PAGE_COUNT = 3;
const CHOOSE_TIMEOUT_MS = 10000, PAGE_TIMEOUT_MS = 30000;
const FLASH_MS = 125;               // what letting go resets flashes on and off this fast
const RESET_MESSAGE_MS = 3000;

// The timers that can be reset, in the order the knob chooses them: the server's name, and what is said when it is done
export const TIMER_CHOICES = [
    { name: 'flight', done: 'FLIGHT TIME RESET' },
    { name: 'oil_change', done: 'OIL CHANGE RESET' },
    { name: 'extremes', done: 'THIS FLIGHT RESET' },
];

const BUILT_IN_LEAN = { lean_rise: 5, lean_drop: 8.5 };     // degrees C, as aircraft_settings.py

/**
 * Lean mode: an EGT has peaked when it has risen at least lean_rise since lean mode started and then fallen lean_drop
 * below its highest. Everything in degrees C, as the server sends it.
 */
export class Lean {
    constructor() {
        this.active = false;
        this.start();
        this.active = false;
    }

    start() {
        this.active = true;
        this.first = [null, null, null, null];      // from its first good reading
        this.peak = [null, null, null, null];
        this.order = [0, 0, 0, 0];                  // 1: the first to peak, 0: not peaked
        this.count = 0;
    }

    stop() {
        this.active = false;
    }

    /**
     * @param {number[]} egt degrees C, null without a value
     * @param {object} settings the group "cylinders"
     */
    update(egt, settings) {
        if (!this.active || !egt) return;
        const { lean_rise: rise, lean_drop: drop } = settings || BUILT_IN_LEAN;
        egt.forEach((value, i) => {
            if (value == null) return;
            if (this.first[i] == null) this.first[i] = this.peak[i] = value;
            this.peak[i] = Math.max(this.peak[i], value);
            if (!this.order[i] && this.peak[i] - this.first[i] >= rise && this.peak[i] - value >= drop) this.order[i] = ++this.count;
        });
    }
}

const signed = (n) => (n < 0 ? '' : '+') + (n + 0);

export class EnginePages {

    /**
     * @param {function} reset Optional: reset(name) asks the server to reset a timer; false when it could not be sent
     */
    constructor(reset = null) {
        this.reset = reset;
        this.page = MAIN;
        this.lean = new Lean();
        this.choosing = false;          // choosing a timer to reset
        this.choice = 0;                // in TIMER_CHOICES
        this.longPending = false;       // held 1 s: letting go resets
        this.message = '';
        this.messageAt = 0;
        this.lastActivity = 0;
        this._egt = null;
        this._probes = 4;               // the EGT probes there are
        this._worse = null;             // the server's count of new alerts
    }

    /**
     * What the lower knob did while the engine page is shown.
     * @param {number} clicks
     * @param {string} event From KnobReader.read()
     * @param {boolean} held
     */
    knob(clicks, event, held, now) {
        if (event === 'tooLong' || event === 'hold' || event === 'holdRelease' || event === 'forgotten') this.longPending = false;
        if (event === 'forgotten') return;
        if (clicks !== 0 || event || held) this.lastActivity = now;
        if (clicks !== 0 && !held) {        // (a knock on the knob while it is pressed is not a turn)
            if (this.page === TIMERS && this.choosing) {
                // one step a turn however many clicks arrived together
                this.choice = (this.choice + (clicks > 0 ? 1 : TIMER_CHOICES.length - 1)) % TIMER_CHOICES.length;
            } else {
                this.turn(clicks);
            }
        }
        if (event === 'long') {
            this.longPending = (this.page === TIMERS && this.choosing) || (this.page === CYLINDERS && this.lean.active);
        } else if (event === 'longRelease' && this.longPending) {
            this.longPending = false;
            this._longPress(now);
        } else if (event === 'press' || event === 'longRelease') {
            this._push();
        }
    }

    turn(clicks) {
        this.page = (((this.page + clicks) % PAGE_COUNT) + PAGE_COUNT) % PAGE_COUNT;
        this.choosing = false;
    }

    /** A touch on the page dots (the knob may have failed): the next page */
    touchDots(now) {
        this.lastActivity = now;
        this.longPending = false;
        this.turn(1);
    }

    _push() {
        if (this.page === CYLINDERS) {
            if (this.lean.active) this.lean.stop();
            else this.lean.start();
        } else if (this.page === TIMERS) {
            this.choosing = !this.choosing;
            this.choice = 0;
        }
    }

    _longPress(now) {
        if (this.page === CYLINDERS) {
            this.lean.start();
            return;
        }
        const timer = TIMER_CHOICES[this.choice];
        const sent = this.reset ? this.reset(timer.name) !== false : false;
        this.message = sent ? timer.done : 'NOT RESET';
        this.messageAt = now;
        this.choosing = false;
    }

    /**
     * Every frame, also while the HSI is showing: lean mode goes on, and a new alert goes to the main page.
     * @param {object} facts "engine" from the server
     * @param {object} cylinders the settings group
     */
    update(facts, cylinders, now) {
        if (facts) {
            if (this._worse !== null && facts.worse_count > this._worse) this.toMain();
            this._worse = facts.worse_count ?? this._worse;
            this._egt = facts.rdac ? facts.egt_c : null;
            this._probes = facts.egt_off ? facts.egt_off.filter((off) => !off).length : 4;
            this.lean.update(this._egt, cylinders);
        }
        const idle = now - this.lastActivity;
        if (idle >= CHOOSE_TIMEOUT_MS) this.choosing = false;
        if (idle >= PAGE_TIMEOUT_MS && !(this.page === CYLINDERS && this.lean.active)) this.page = MAIN;
    }

    /** The main page: for a new alert, and when the engine is chosen in place of the HSI */
    toMain() {
        this.page = MAIN;
        this.choosing = false;
        this.longPending = false;
    }

    /** What there is to draw, for EngineDisplay.update() */
    view(now) {
        const lean = this.lean, probes = this._probes;
        const flashOff = this.longPending && Math.floor(now / FLASH_MS) % 2 === 1;
        const shown = { page: this.page, flashOff, lean: null, chosen: null, hint: null };
        if (this.page === CYLINDERS) {
            if (lean.active) {
                // the difference from its peak, for the ones that have peaked
                const falls = lean.order.map((order, i) => order && this._egt && this._egt[i] != null ?
                                                           signed(riseFrom(this._egt[i] - lean.peak[i])) : null);
                const all = probes > 0 && lean.count >= probes;
                const last = all ? lean.order.indexOf(lean.count) : -1;
                shown.lean = { falls, first: lean.order.indexOf(1), last, all, lastFall: all ? falls[last] ?? '---' : null,
                               status: 'PEAKED ' + lean.count + ' OF ' + probes };
                shown.hint = { text: 'PUSH: END   HOLD 1 S: START AGAIN', active: true };
            } else {
                shown.hint = { text: 'PUSH: LEAN MODE' };
            }
        } else if (this.page === TIMERS) {
            if (this.choosing) shown.chosen = TIMER_CHOICES[this.choice].name;
            if (this.message && now - this.messageAt < RESET_MESSAGE_MS) shown.hint = { text: this.message, message: true };
            else if (this.longPending) shown.hint = { text: 'LET GO TO RESET', active: true };
            else if (this.choosing) shown.hint = { text: 'TURN: CHOOSE   HOLD 1 S: RESET', active: true };
            else shown.hint = { text: 'PUSH: RESET A TIMER' };
        }
        return shown;
    }
}
