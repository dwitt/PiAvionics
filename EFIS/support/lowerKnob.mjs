'use strict';

export const VERSION = '1.0.3';

import { KnobReader, SyncFlash } from './knobReader.mjs';

const HIGHLIGHT_MS = 4000;      // the heading bug stays highlighted (live) this long after the last turn

/**
 * The lower knob, beside the HSI and the engine page: it works what is shown there (David, 2026-12-27; the upper knob,
 * userInput.mjs, works the flight display). It took over from qnhKnob.mjs, the upper knob when that was the QNH only.
 *
 *   HSI:    the heading bug. The first turn only highlights it, so a bump cannot move it; the turns after it do,
 *           until HIGHLIGHT_MS after the last one. A long press sets it to the present heading: the value flashes while
 *           the knob is held, the cue to let go. A push does nothing.
 *   Engine: its pages (enginePages.mjs).
 *   Both:   held 3 s, a long press does nothing any more; held 4 s, onHoldMessage(true) says that letting go changes between the two (onChangeScreen), as the round
 *           display's hold. Held on to 6 s the message goes and onLongHold runs (the page sets full brightness).
 *
 * While the upper knob is not answering (standIn is set) this one works the flight display's items in its place. The
 * holds of 3, 4 and 6 s stay the same.
 */
export class LowerKnob {

    /**
     * @param {object} headingBug The heading bug (a SharedItem's handle: the upper knob can set it too)
     */
    constructor(headingBug) {
        this.headingBug = headingBug;
        this.reader = new KnobReader("Lower knob");
        this.flash = new SyncFlash();
        this.onLongHold = null;         // optional functions, set by the page
        this.onChangeScreen = null;
        this.onHoldMessage = null;
        this.enginePages = null;        // set by the page: the engine's pages (enginePages.mjs)
        this.engineShown = false;       // set by the page: the engine page is showing, not the HSI
        this.standIn = null;            // set by the page: the upper knob's UserInput while that knob is not answering
        this.changing = false;          // held 4 s: letting go changes the screen
        this.live = false;              // highlighted: a turn moves the heading bug
        this.value = 0;                 // the encoder value given to the heading bug
        this.lastActivity = 0;
    }

    rebaseEncoder() {
        this.reader.rebase();
        this.flash.stop();
        this.setChanging(false);
    }

    /**
     * @param {number} position The encoder's position
     * @param {boolean} button True while the knob is pushed
     * @param {boolean} ok False when the knob is not answering
     */
    processState(position, button, ok, now = performance.now()) {
        let clicks = 0, event = null;
        if (ok === false) {
            this.rebaseEncoder();
        } else {
            ({ clicks, event } = this.reader.read(position, button, now));
        }

        if (event === 'change') {
            this.setChanging(true);
        } else if (event === 'hold' || event === 'forgotten') {
            this.setChanging(false);
        } else if (event === 'holdRelease' && this.changing) {
            this.setChanging(false);
            if (this.onChangeScreen) this.onChangeScreen();
        }

        if (this.standIn) {
            this.flash.stop();
            this.setLive(false);
            if (this.enginePages) this.enginePages.knob(0, 'forgotten', false, now);
            this.standIn.handle(clicks, event, ok !== false && !!button, now);
            return;
        }

        if (event === 'hold') {
            this.flash.stop();
            if (this.onLongHold) this.onLongHold();
        } else if (event === 'tooLong' || event === 'forgotten') {
            this.flash.stop();
        }

        if (ok === false || this.engineShown) {
            this.flash.stop();
            this.setLive(false);
            if (this.enginePages) {
                if (ok === false) this.enginePages.knob(0, 'forgotten', false, now);
                else this.enginePages.knob(clicks, event, !!button, now);
            }
            return;
        }

        if (event === 'long') {
            this.flash.start(this.headingBug);
        } else if (event === 'longRelease') {
            const item = this.flash.stop();
            if (item && item.sync()) {
                this.setLive(true);
                this.lastActivity = now;
            }
        }
        if (clicks !== 0) {
            if (this.live) {
                this.value += clicks;
                this.headingBug.callback(true, true, this.value);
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
        this.headingBug.callback(live, live, live ? this.value : 0);
    }

    setChanging(changing) {
        if (changing === this.changing) return;
        this.changing = changing;
        if (this.onHoldMessage) this.onHoldMessage(changing);
    }
}

/**
 * One item that both knobs can set. Each knob gets its own handle() and has its own encoder value; the item gets one
 * value that follows the turns of both, so it does not jump when the other knob takes over, and it stays highlighted
 * until both have left it.
 */
export class SharedItem {

    /**
     * @param {object} item The item, with callback(), sync() and syncFlashTarget as userInput.mjs uses them
     */
    constructor(item) {
        this.item = item;
        this.value = 0;
        this.handles = [];
    }

    handle() {
        const item = this.item;
        const handle = {
            selected: false, changable: false, last: 0,
            callback: (selected, changable, value) => {
                if (changable) {
                    if (handle.changable) this.value += value - handle.last;
                    handle.last = value;
                }
                handle.selected = selected;
                handle.changable = changable;
                item.callback(this.handles.some((h) => h.selected), this.handles.some((h) => h.changable), this.value);
            },
            canSync: () => (typeof item.canSync === 'function') ? item.canSync() : true,
            sync: () => item.sync(),
            showSync: (on) => { if (item.showSync) item.showSync(on); },
            get syncFlashTarget() { return item.syncFlashTarget; },
        };
        this.handles.push(handle);
        return handle;
    }
}
