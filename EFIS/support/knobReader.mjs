'use strict';

export const VERSION = '1.0.5';

// A change of more than this many clicks in one update (the page gets about 20 a second) cannot be a hand on the
// knob: it is a bad encoder read (the server re-baselines after 5 far-off reads). It is taken as a new starting
// point, so the item being edited does not jump (a jump once took the QNH to its 28.00 limit, 2026-11-14).
const MAX_CLICKS_PER_UPDATE = 20;
const LONG_PRESS_MS = 1000;
const TOO_LONG_MS = 3000;          // a long press ends here: nothing is synced, and letting go does nothing
const CHANGE_MS = 4000;            // letting go changes the screen (as the round display)
const LONG_HOLD_MS = 6000;         // full brightness (as the round display)
const SYNC_FLASH_PERIOD_MS = 250;   // one on/off cycle of the flash while a long press is held

/**
 * Turns one knob's position and button, as the server sends them, into clicks and presses. Each knob has its own
 * (userInput.mjs: the upper knob; lowerKnob.mjs: the lower one).
 */
export class KnobReader {

    /**
     * @param {string} name The knob's name in the server's log
     */
    constructor(name) {
        this.name = name;
        this.report = null;         // optional function(text): sends a line to the server's log (set by the page)
        this.lastPosition = null;   // null: the next position is the starting point
        this.lastButton = false;
        this.waiting = false;       // the press under way was forgotten: nothing until the button is seen released
        this.pressStart = 0;        // when the button went down
        this.holdStage = 4;         // 0 pressed, 1 past LONG_PRESS_MS, 2 TOO_LONG_MS, 3 CHANGE_MS, 4 LONG_HOLD_MS (or not pressed)
    }

    /**
     * Call when the server has restarted (a new connection) or the knob stopped answering: its position may not
     * continue from the old one, and a press that was under way is forgotten.
     */
    rebase() {
        this.lastPosition = null;
        this.forget();
    }

    /** Forget a press that is under way: letting go of it does nothing. */
    forget() {
        if (this.lastButton) this.waiting = true;
        this.lastButton = false;
        this.holdStage = 4;
    }

    /**
     * @param {number} position The encoder's position
     * @param {boolean|null} button True while the knob is pushed, null when that is not known (no good reading, or no
     *     message, for 0.5 s)
     * @param {number} now Time in ms
     * @returns {object} clicks: turned since the last call, + is clockwise; event: null, or one of
     *     'down'         just pushed
     *     'long'         held LONG_PRESS_MS (still held)
     *     'tooLong'      held TOO_LONG_MS (still held)
     *     'change'       held CHANGE_MS (still held)
     *     'hold'         held LONG_HOLD_MS (still held)
     *     'press'        let go before LONG_PRESS_MS
     *     'longRelease'  let go between LONG_PRESS_MS and TOO_LONG_MS
     *     'holdRelease'  let go after TOO_LONG_MS
     *     'forgotten'    not known any more whether it is still held: nothing more comes of this press
     */
    read(position, button, now) {
        const result = { clicks: 0, event: null };

        // No position: the server has just restarted, or the knob is not connected
        if (position === undefined || position === null) {
            this.rebase();
            return result;
        }
        if (this.lastPosition === null) this.lastPosition = position;

        const clicks = position - this.lastPosition;
        if (Math.abs(clicks) > MAX_CLICKS_PER_UPDATE) {
            const text = this.name + " jump ignored: " + this.lastPosition + " -> " + position;
            console.log(text);
            if (this.report) this.report(text);
        } else {
            result.clicks = clicks;
        }
        this.lastPosition = position;

        if (button === undefined || button === null) {
            if (this.lastButton) result.event = 'forgotten';
            this.forget();
            return result;
        }
        if (!button) this.waiting = false;
        button = !!button && !this.waiting;
        if (button !== this.lastButton) {
            this.lastButton = button;
            if (button) {
                this.pressStart = now;
                this.holdStage = 0;
                result.event = 'down';
            } else {
                result.event = ['press', 'longRelease', 'holdRelease', 'holdRelease', 'holdRelease'][this.holdStage];
                this.holdStage = 4;
            }
        } else if (button && this.holdStage === 0 && now - this.pressStart >= LONG_PRESS_MS) {
            this.holdStage = 1;
            result.event = 'long';
        } else if (button && this.holdStage === 1 && now - this.pressStart >= TOO_LONG_MS) {
            this.holdStage = 2;
            result.event = 'tooLong';
        } else if (button && this.holdStage === 2 && now - this.pressStart >= CHANGE_MS) {
            this.holdStage = 3;
            result.event = 'change';
        } else if (button && this.holdStage === 3 && now - this.pressStart >= LONG_HOLD_MS) {
            this.holdStage = 4;
            result.event = 'hold';
        }
        return result;
    }
}

/**
 * The flash of an item's value while a long press is held: the cue to let go, which syncs the item. An item with a
 * showSync() shows the value it will be set to meanwhile.
 */
export class SyncFlash {
    constructor() {
        this.item = null;           // the item flashing, null when none is
    }

    /** Start, if the item can sync now (canSync(), or a sync() if it has no canSync()). */
    start(item) {
        const canSync = (typeof item.canSync === 'function') ? item.canSync() : (typeof item.sync === 'function');
        this.item = canSync ? item : null;
    }

    update(now) {
        if (this.item && this.item.showSync) this.item.showSync(true);
        if (this.item && this.item.syncFlashTarget) {
            this.item.syncFlashTarget.visible = Math.floor(now / (SYNC_FLASH_PERIOD_MS / 2)) % 2 === 0;
        }
    }

    /** Stop the flash. Returns the item that was flashing, or null. */
    stop() {
        const item = this.item;
        this.item = null;
        if (item && item.showSync) item.showSync(false);
        if (item && item.syncFlashTarget) item.syncFlashTarget.visible = true;
        return item;
    }
}
