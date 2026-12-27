'use strict';
import { Container, Graphics, Rectangle, TextStyle, Text } from './pixi.mjs';
import { FAILURE_LOOK } from './failureLook.mjs';
import { WARNING } from './instrumentStatus.mjs';
import { FlashTimes } from './flashTimes.mjs';

export const VERSION = '1.1.3';

const TOUCH_MARGIN = 30;            // a touch this far left or right of a line is on it

/*****************************************************************************
 * The annunciator strip: short red warnings and amber cautions stacked
 * upward from just above the slip/skid ball, warnings at the top of the stack.
 * A new entry flashes for a few seconds and then stays steady; it flashes again
 * when a caution becomes a warning with the same text (flashTimes.mjs).
 * An engine alarm says itself whether it flashes: until it is acknowledged. A touch on a line calls onTouch(text).
 * What to show comes from InstrumentStatus; this class only draws it.
 ****************************************************************************/
export class Annunciators {

    /*************************************************************************
     * @param {object} app - PixiJS Application to draw on
     * @param {number} bottomY - y of the bottom of the lowest line
     * @param {number} maxWidth - widest a line may be (the space between the tapes); the text of
     *     the whole stack shrinks, down to annunciatorMinFontSize, if the widest line is wider
     *************************************************************************/
    constructor(app, bottomY, maxWidth) {
        this.app = app;
        this.bottomY = bottomY;
        this.maxWidth = maxWidth;

        this.container = new Container();
        this.container.x = app.screen.width / 2;
        this.container.y = bottomY;
        app.stage.addChild(this.container);

        this.onTouch = null;        // optional function, set by the page
        this._shown = '';           // text and level of the lines currently drawn, to spot a change
        this._lines = [];           // {text, pill, label, firstSeen}
        this._flashTimes = new FlashTimes();    // when each line started flashing
        this._flashStart = {};                  // text -> that time (ms), for the lines drawn
    }

    /**
     * Draw the current annunciations. Call every frame.
     * @param {Array} annunciations List of {text, level} with warnings first (flash: true or false, not for a few seconds only)
     * @param {number} now The current time in milliseconds
     */
    update(annunciations, now) {
        const items = annunciations.slice(0, FAILURE_LOOK.annunciatorMaxLines);

        // forget entries that went away so they flash again if they come back; a caution that becomes a
        // warning flashes again
        this._flashTimes.keepOnly(annunciations.map((item) => item.text));
        this._flashStart = {};
        for (const item of items) {
            this._flashStart[item.text] = this._flashTimes.seen(item.text, item.level === WARNING ? 2 : 1, now);
        }

        // rebuild the lines only when the list changed
        this._flash = Object.fromEntries(items.map((item) => [item.text, item.flash]));
        const key = items.map((item) => item.level + ':' + item.text).join('|');
        if (key !== this._shown) {
            this._shown = key;
            this._rebuild(items);
        }

        // flashing: a new entry switches on and off for a few seconds, then stays on
        for (const line of this._lines) {
            const age = (now - this._flashStart[line.text]) / 1000;
            const flashing = this._flash[line.text] ?? age < FAILURE_LOOK.flashSeconds;
            const on = !flashing || (Math.floor(age * FAILURE_LOOK.flashChangesPerSecond) % 2 === 0);
            line.label.visible = on;
            line.pill.alpha = on ? 1.0 : 0.3;
        }
    }

    // ------------------------------------------------------------------------
    // --- Drawing                                                          ---
    // ------------------------------------------------------------------------
    _rebuild(items) {
        for (const line of this._lines) {
            line.pill.destroy();
            line.label.destroy();
        }
        this._lines = [];
        this.container.removeChildren();

        // a TextStyle is shared by reference, so each line gets its own
        const labels = items.map((item) => new Text({
            text: item.text,
            style: new TextStyle({
                fontFamily: 'Tahoma',
                fontSize: FAILURE_LOOK.annunciatorFontSize,
                fontWeight: 'bold',
                fill: item.level === WARNING ? FAILURE_LOOK.warningColour
                                             : FAILURE_LOOK.cautionColour,
            }),
        }));

        // shrink the whole stack so that the widest line fits the space between the tapes
        let fontSize = FAILURE_LOOK.annunciatorFontSize;
        const widest = labels.reduce((w, label) => Math.max(w, label.width), 0);
        const room = this.maxWidth - 2 * FAILURE_LOOK.annunciatorPadding;
        if (widest > room) {
            fontSize = Math.max(FAILURE_LOOK.annunciatorMinFontSize,
                                Math.floor(fontSize * room / widest));
            for (const label of labels) label.style.fontSize = fontSize;
        }

        const lineHeight = fontSize + FAILURE_LOOK.annunciatorLineGap;
        const top = -items.length * lineHeight;

        items.forEach((item, index) => {
            const centreY = top + index * lineHeight + lineHeight / 2;

            const label = labels[index];
            label.anchor.set(0.5, 0.5);
            label.position.set(0, centreY);

            const pillWidth = label.width + 2 * FAILURE_LOOK.annunciatorPadding;
            const pill = new Graphics();
            pill.roundRect(-pillWidth / 2, centreY - lineHeight / 2 + 1, pillWidth, lineHeight - 2, 5);
            pill.fill({ color: 0x000000, alpha: FAILURE_LOOK.annunciatorBackAlpha });

            pill.eventMode = 'static';
            pill.hitArea = new Rectangle(-pillWidth / 2 - TOUCH_MARGIN, centreY - lineHeight / 2, pillWidth + 2 * TOUCH_MARGIN, lineHeight);
            pill.on('pointertap', () => { if (this.onTouch) this.onTouch(item.text); });

            this.container.addChild(pill);
            this.container.addChild(label);
            this._lines.push({ text: item.text, pill: pill, label: label });
        });
    }
}
