'use strict';

export const VERSION = '1.0.0';

const COVER_AFTER_MS = 500;             // errors lasting this long: the screens are covered
const RELOAD_AFTER_MS = 3000;           // and this long: the page loads itself again
const RELOAD_PERIOD_MS = 30000;         // but not again before this has passed
const LOG_PERIOD_MS = 60000;            // the same error is logged at most this often
const DRAWING_PERIOD_MS = 1000;         // the server is told this often that the page is still drawing

/**
 * Watches the two canvases' tickers, which run the page's own update and the drawing. An error in one used to end it,
 * with the last picture left on the screen. Now it is logged on the Pi, and if it lasts the screens are covered and
 * then the page loads itself again. A page that is stuck, not in error, cannot do this: the server restarts the
 * browser when it no longer hears that the page is drawing.
 */
export class DisplayGuard {

    /**
     * @param {object} actions log(text), drawing(), cover(on), reload(): what the page does; lastReload() and
     *     setLastReload(time): a time kept while the page loads itself again (null when there is none)
     */
    constructor(actions) {
        this.actions = actions;
        this.failing = new Set();       // the tickers whose last frame had an error
        this.failedSince = null;
        this.covered = false;
        this.reloading = false;
        this.lastDrawing = null;
        this.logged = new Map();        // error -> when it was last logged
    }

    /** Run every frame of this ticker through frame() */
    watch(ticker) {
        const update = ticker.update.bind(ticker);
        ticker.update = (time) => this.frame(ticker, () => update(time), Date.now());
    }

    frame(ticker, draw, now) {
        try {
            draw();
            this.failing.delete(ticker);
        } catch (error) {
            this.failing.add(ticker);
            this.log(error, now);
        }

        if (this.failing.size === 0) {
            this.failedSince = null;
        } else if (this.failedSince === null) {
            this.failedSince = now;
        }
        const failedFor = this.failedSince === null ? 0 : now - this.failedSince;
        const cover = this.failedSince !== null && failedFor >= COVER_AFTER_MS;
        if (cover !== this.covered) {
            this.covered = cover;
            this.actions.cover(cover);
        }
        if (failedFor >= RELOAD_AFTER_MS && !this.reloading) {
            const last = this.actions.lastReload();
            if (last === null || now - last >= RELOAD_PERIOD_MS || now < last) {    // (now < last: the clock was set)
                this.reloading = true;
                this.actions.setLastReload(now);
                this.actions.reload();
            }
        }

        if (this.lastDrawing === null || now - this.lastDrawing >= DRAWING_PERIOD_MS || now < this.lastDrawing) {
            this.lastDrawing = now;
            this.actions.drawing();
        }
    }

    log(error, now) {
        // "TypeError: x is undefined (support/hsi.mjs:120:15)": the first place in the page's own files
        const place = /([\w.-]+\.m?js:\d+:\d+)/.exec((error && error.stack) || '');
        const text = 'display error: ' + error + (place ? ' (' + place[1] + ')' : '');
        const last = this.logged.get(text);
        if (last !== undefined && now - last < LOG_PERIOD_MS && now >= last) return;
        this.logged.set(text, now);
        console.error(error);
        this.actions.log(text);
    }
}

/**
 * The cover: a red X and DISPLAY FAILED over each canvas. Plain HTML, apart from the drawing code that has failed.
 * @param {HTMLCanvasElement[]} canvases
 * @returns {function(boolean)} shows or hides it
 */
export function displayCover(canvases) {
    let covers = [];
    return (on) => {
        for (const cover of covers) cover.remove();
        covers = !on ? [] : canvases.map((canvas) => {
            const { left, top, width, height } = canvas.getBoundingClientRect();
            const cover = document.createElement('div');
            cover.style.cssText = `position:fixed; left:${left}px; top:${top}px; width:${width}px; height:${height}px; background:#000`;
            cover.innerHTML =
                `<svg width="${width}" height="${height}" style="display:block">
                    <path d="M8 8 L${width - 8} ${height - 8} M${width - 8} 8 L8 ${height - 8}"
                          stroke="#FF2A1F" stroke-width="10" stroke-linecap="round"/>
                    <rect x="${width / 2 - 150}" y="${height / 2 - 28}" width="300" height="56" fill="#000"/>
                    <text x="${width / 2}" y="${height / 2}" fill="#FF4A3F" font-family="Tahoma" font-size="32"
                          font-weight="bold" text-anchor="middle" dominant-baseline="central">DISPLAY FAILED</text>
                </svg>`;
            document.body.appendChild(cover);
            return cover;
        });
    };
}
