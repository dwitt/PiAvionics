'use strict';

export const VERSION = '1.0.3';

import { KnobReader, SyncFlash } from './knobReader.mjs';

const HIGHLIGHT_MS = 4000;      // the QNH stays highlighted (live) this long after the last turn

/**
 * The top knob, beside the PFD: QNH only (David, 2026-12-20). The highlight (the box's editing outline) says the
 * knob is live. Not highlighted, the first turn only highlights the QNH, so a bump cannot change it; the turns
 * after it change it, until HIGHLIGHT_MS after the last one.
 *
 * A push does nothing, except while the QNH is not set since power-up (29.92 flashing): it highlights it as a turn
 * does, which stops the flashing, and a push again accepts the 29.92, as leaving it alone does. A long press sets the QNH from the GPS altitude, on the ground only (QNHDisplay.sync()): the
 * value flashes while it is held, the cue to let go. Held on past 3 s nothing is synced, and at 6 s onLongHold
 * runs (the page sets full brightness).
 */
export class QnhKnob {

    /**
     * @param {QNHDisplay} qnhDisplay The QNH box
     */
    constructor(qnhDisplay) {
        this.qnhDisplay = qnhDisplay;
        this.reader = new KnobReader("QNH knob");
        this.flash = new SyncFlash();
        this.onLongHold = null;     // optional function(), set by the page
        this.live = false;          // highlighted: a turn changes the QNH
        this.value = 0;             // the encoder value given to the QNH box
        this.lastActivity = 0;
    }

    rebaseEncoder() {
        this.reader.rebase();
        this.flash.stop();
    }

    /**
     * @param {number} position The encoder's position
     * @param {boolean} button True while the knob is pushed
     * @param {boolean} ok False when the knob is not answering (the lower knob then has the QNH in its list)
     */
    processState(position, button, ok, now = performance.now()) {
        if (ok === false) {
            this.rebaseEncoder();
            this.setLive(false);
            return;
        }
        const { clicks, event } = this.reader.read(position, button, now);

        if (event === 'long') {
            this.flash.start(this.qnhDisplay);
        } else if (event === 'longRelease') {
            const item = this.flash.stop();
            if (item && item.sync()) {
                this.setLive(true);
                this.lastActivity = now;
            }
        } else if (event === 'press' && this.qnhDisplay.notSet) {
            this.setLive(!this.live);
            this.lastActivity = now;
        } else if (event === 'tooLong' || event === 'forgotten') {
            this.flash.stop();
        } else if (event === 'hold') {
            if (this.onLongHold) this.onLongHold();
        }

        if (clicks !== 0) {
            if (this.live) {
                this.value += clicks;
                this.qnhDisplay.callback(true, true, this.value);
            } else {
                this.setLive(true);     // the first turn only highlights it
            }
            this.lastActivity = now;
        }

        this.flash.update(now);
        if (this.live && now - this.lastActivity >= HIGHLIGHT_MS) this.setLive(false);
    }

    setLive(live) {
        if (live === this.live) return;
        this.live = live;
        this.qnhDisplay.callback(live, live, live ? this.value : 0);
    }
}
