/*****************************************************************************
 * When each annunciation started flashing: the annunciator strip (annunciators.mjs) and the engine page's
 * annunciations (engineDisplay.mjs) flash a new entry for a few seconds and then show it steady.
 *
 * An entry flashes again when it gets worse (an amber caution that becomes a red alarm with the same text, for
 * example ENGINE or CHT 2), so the change that matters most is not a quiet change of colour (David, 2026-12-05).
 * It does not flash again when it gets better. An engine alarm that was already there when the display started
 * ("steady") does not flash at all, until a new one joins it. An entry that goes away is forgotten, so it flashes if it comes back.
 *
 * No drawing here, so it can be tested with Node (tests/js/flashTimes.test.mjs).
 *****************************************************************************/
'use strict';

export const VERSION = "1.0.1";

export class FlashTimes {
    constructor() {
        this._entries = {};         // text -> {start (ms), rank, steady}
    }

    /** Forget every entry whose text is not in `texts` (the entries present now). */
    keepOnly(texts) {
        const present = new Set(texts);
        for (const text of Object.keys(this._entries)) {
            if (!present.has(text)) delete this._entries[text];
        }
    }

    /**
     * Note an entry shown now and return when its flashing started (ms).
     * @param {string} text The entry's text
     * @param {number} rank How bad it is: higher is worse (a caution 1, an alarm 2)
     * @param {number} now The current time in milliseconds
     * @param {boolean} steady It was there at the start: no flashing
     */
    seen(text, rank, now, steady = false) {
        const entry = this._entries[text];
        if (!entry || rank > entry.rank || (rank === entry.rank && entry.steady && !steady)) {
            this._entries[text] = { start: steady ? -Infinity : now, rank: rank, steady: steady };
        } else if (rank < entry.rank) {
            entry.rank = rank;      // better: no new flash, but a later worsening flashes again
        }
        return this._entries[text].start;
    }
}
