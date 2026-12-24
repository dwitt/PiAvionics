'use strict';

export const VERSION = '1.0.0';

const HOLD_MS = 1500;       // after a change here, the server's value is not taken for this long (as the QNH)
const TELL_MS = 3000;       // the server has none this long after a change here (it restarted): tell it again

/**
 * Keeps a bug (altitude or heading) the same as the server's, which shares it with the other displays
 * (live_values.py): a change on the knob here goes to the server at once, a change anywhere else is taken from it.
 * After a reload the page gets its bugs back.
 */
export class SharedBug {

    /**
     * @param {string} name 'altitude_bug' or 'heading_bug', as in the server's dataObject.bugs
     * @param {function} read Gives the value shown, null while it is not set
     * @param {function} write Shows a value from the server
     * @param {function} send Sends a command to the server (nothing on a viewer)
     */
    constructor(name, read, write, send) {
        this.name = name;
        this.read = read;
        this.write = write;
        this.send = send;
        this.last = read();
        this.changedAt = -Infinity;
    }

    /**
     * Every time data arrives.
     * @param {object} bugs dataObject.bugs
     * @param {number} now Time in ms
     */
    update(bugs, now) {
        const shown = this.read();
        const theirs = bugs ? bugs[this.name] : undefined;
        if (shown !== this.last || (theirs === null && shown !== null && now - this.changedAt > TELL_MS)) {
            this.last = shown;
            this.changedAt = now;
            this.send({ [this.name]: shown });
        } else if (typeof theirs === 'number' && theirs !== shown && now - this.changedAt > HOLD_MS) {
            this.write(theirs);
            this.last = this.read();
        }
    }
}
