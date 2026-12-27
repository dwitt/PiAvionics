'use strict';

export const VERSION = '1.0.0';

import { Graphics } from './pixi.mjs';
import { EDITING_FILL } from './displayRectangle.mjs';

/*****************************************************************************
 * The pages of the Menu that are open, and the upper knob in them (David, 2026-12-27).
 *
 * MenuPages (one for the page, menuPages): a page says enter() when it opens and back() when it closes, and back() shows the
 * page it was opened from again: Back and Cancel go one level up. While a page is open userInput.mjs gives it the upper
 * knob: a turn moves the highlight (knobTurn), a push does what a touch there does (knobPush). A page has these two; a menu
 * also has cover() and uncover(), to step aside for the page opened from it.
 *
 * KnobFocus (one in each page): the things the knob can go to, in order, and the highlight on the one it is on.
 ****************************************************************************/
class MenuPages {
    constructor() {
        this.path = [];             // the open pages, the one showing last
        this.highlight = true;      // false on a viewer: it has no knob
    }

    get showing() { return this.path[this.path.length - 1] || null; }

    enter(page) {
        if (this.path.includes(page)) return;
        if (this.showing && this.showing.cover) this.showing.cover();
        this.path.push(page);
    }

    back(page) {
        const index = this.path.indexOf(page);
        if (index < 0) return;
        const wasShowing = this.showing === page;
        this.path.splice(index, 1);
        if (wasShowing && this.showing && this.showing.uncover) this.showing.uncover();
    }
}
export const menuPages = new MenuPages();

export class KnobFocus {
    constructor() {
        this.stops = [];
        this.key = null;            // the stop it is on
        this.mark = null;           // the highlight
    }

    /** Before the page is drawn (again) */
    begin() {
        this.stops = [];
        this.mark = null;
    }

    /**
     * @param {string} key Its name on this page
     * @param {function} push What a push does
     * @param {Container|null} row What is highlighted: its background is its first child (null: the page shows it itself)
     */
    add(key, push, row = null, width = 0, height = 0) {
        this.stops.push({ key, push, row, width, height });
    }

    /** After the page is drawn: highlight the stop it was on, or another if that one has gone */
    end(otherwise = null) {
        const has = (key) => this.stops.some(s => s.key === key);
        if (!has(this.key)) this.key = has(otherwise) ? otherwise : this.stops.length > 0 ? this.stops[0].key : null;
        this.show();
    }

    get stop() { return this.stops.find(s => s.key === this.key) || null; }

    go(key) {
        this.key = key;
        this.show();
    }

    turn(clicks) {
        const count = this.stops.length;
        if (count === 0) return;
        const place = this.stops.indexOf(this.stop) + clicks;
        this.go(this.stops[((place % count) + count) % count].key);
    }

    push() {
        if (this.stop) this.stop.push();
    }

    show() {
        if (this.mark) this.mark.destroy();
        this.mark = null;
        const stop = this.stop;
        if (!menuPages.highlight || !stop || !stop.row) return;
        this.mark = new Graphics();
        this.mark.roundRect(0, 0, stop.width, stop.height, 4);
        this.mark.fill({ color: EDITING_FILL });
        this.mark.stroke({ color: 0x00ffff, width: 3, alignment: 1 });
        stop.row.addChildAt(this.mark, 1);
    }
}
