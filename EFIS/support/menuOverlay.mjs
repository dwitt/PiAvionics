'use strict';

export const VERSION = '1.0.5';

import { Container, Graphics, TextStyle, Text } from './pixi.mjs';
import { menuPages, KnobFocus } from './menuPages.mjs';

const ONE_COLUMN = 6;           // more action rows than this go in two columns, down the left one first

/*****************************************************************************
 * Simple toggle menu overlay for the EFIS display.
 * Shows a list of on/off toggles over a dimmed background. By touch or with the upper knob (menuPages.mjs). The last row,
 * or a touch beside the box, goes back to the menu it was opened from.
 ****************************************************************************/
export class MenuOverlay {

    /*************************************************************************
     * @param {object} app - PixiJS Application
     * @param {Array} toggleDefs - Array of {label, getState(), setState(val)}
     * @param {Array} actionDefs - Optional array of {label, getValue(), action()}: rows that show
     *     a value and run an action when pressed (one that opens a page takes this menu's place until it closes;
     *     else the menu stays up and the row shows the new value, e.g. a setting that steps)
     * @param {string} title - Title shown at the top of the box
     * @param {string} closeText - The last row
     *************************************************************************/
    constructor(app, toggleDefs, actionDefs = [], title = 'Menu', closeText = 'Back') {
        this.app = app;
        this.toggleDefs = toggleDefs;
        this.actionDefs = actionDefs;
        this.visible = false;
        this.closeText = closeText;
        this.focus = new KnobFocus();
        this.stateTexts = [];
        this.actionTexts = [];

        const screenW = app.screen.width;
        const screenH = app.screen.height;

        const columns = actionDefs.length > ONE_COLUMN ? 2 : 1;
        const perColumn = Math.ceil(actionDefs.length / columns);
        const boxWidth = Math.min(columns > 1 ? 540 : 400, screenW - 20);   // keeps a margin on a narrow canvas
        const padding = 10;
        const rowCount = toggleDefs.length + perColumn + 2; // title + toggles + actions + close
        const rowHeight = Math.min(50, Math.floor((screenH - 12 - 2 * padding) / rowCount));    // (12: a margin top and bottom)
        const boxHeight = this.boxHeight = rowCount * rowHeight + 2 * padding;
        const boxX = (screenW - boxWidth) / 2;
        const boxY = (screenH - boxHeight) / 2;

        // --- Root container (added/removed from stage on show/hide) ---
        this.overlay = new Container();

        // --- Dimmed background (full canvas, catches taps to dismiss) ---
        const bg = new Graphics();
        bg.fillStyle = { color: 0x000000, alpha: 0.85 };
        bg.rect(0, 0, screenW, screenH);
        bg.fill();
        bg.eventMode = 'static';
        bg.cursor = 'pointer';
        bg.on('pointerdown', (e) => {
            e.stopPropagation();
            this.hide();
        });
        this.overlay.addChild(bg);

        // --- Menu box container ---
        const menuBox = new Container();
        menuBox.position.set(boxX, boxY);
        this.overlay.addChild(menuBox);

        // Box background
        const boxBg = new Graphics();
        boxBg.fillStyle = { color: 0x222222, alpha: 0.95 };
        boxBg.strokeStyle = { color: 0x666666, width: 2, alpha: 1.0, alignment: 1 };
        boxBg.roundRect(0, 0, boxWidth, boxHeight, 8);
        boxBg.fill();
        boxBg.stroke();
        // Block taps from reaching the dismiss background
        boxBg.eventMode = 'static';
        boxBg.on('pointerdown', (e) => { e.stopPropagation(); });
        menuBox.addChild(boxBg);

        // --- Title row ---
        const titleStyle = new TextStyle({
            fontFamily: 'Tahoma',
            fontSize: 22,
            fill: 0xffffff,
            fontWeight: 'bold',
        });
        const titleText = new Text({ text: title, style: titleStyle });
        titleText.anchor.set(0.5, 0.5);
        titleText.position.set(boxWidth / 2, padding + rowHeight / 2);
        menuBox.addChild(titleText);

        // --- Toggle rows ---
        const rowInset = 10;
        const rowWidth = boxWidth - 2 * rowInset;

        for (let i = 0; i < toggleDefs.length; i++) {
            const def = toggleDefs[i];
            const rowY = padding + (i + 1) * rowHeight;

            const row = this.createToggleRow(
                def, rowInset, rowY, rowWidth, rowHeight - 6, i
            );
            menuBox.addChild(row);
        }

        // --- Action rows (after the toggles) ---
        const columnGap = 8;
        const columnWidth = (rowWidth - (columns - 1) * columnGap) / columns;
        for (let i = 0; i < actionDefs.length; i++) {
            const rowY = padding + (toggleDefs.length + 1 + i % perColumn) * rowHeight;
            const rowX = rowInset + Math.floor(i / perColumn) * (columnWidth + columnGap);
            menuBox.addChild(this.createActionRow(
                actionDefs[i], rowX, rowY, columnWidth, rowHeight - 6, i));
        }

        // --- Close row ---
        const closeY = padding + (toggleDefs.length + perColumn + 1) * rowHeight;
        const closeRow = this.createCloseRow(
            rowInset, closeY, rowWidth, rowHeight - 6
        );
        menuBox.addChild(closeRow);
    }

    createToggleRow(def, x, y, width, height, index) {
        const row = new Container();
        row.position.set(x, y);

        // Row background
        const rowBg = new Graphics();
        rowBg.fillStyle = { color: 0x333333, alpha: 0.9 };
        rowBg.roundRect(0, 0, width, height, 4);
        rowBg.fill();
        row.addChild(rowBg);

        // Label text (left-aligned)
        const labelStyle = new TextStyle({
            fontFamily: 'Tahoma',
            fontSize: 20,
            fill: 0xbbbbbb,
        });
        const label = new Text({ text: def.label, style: labelStyle });
        label.anchor.set(0, 0.5);
        label.position.set(15, height / 2);
        row.addChild(label);

        // State text (right-aligned)
        const state = def.getState();
        const stateText = new Text({
            text: state ? 'ON' : 'OFF',
            style: new TextStyle({
                fontFamily: 'Tahoma',
                fontSize: 20,
                fill: state ? 0x00ffff : 0x666666,
            }),
        });
        stateText.anchor.set(1, 0.5);
        stateText.position.set(width - 15, height / 2);
        row.addChild(stateText);

        this.stateTexts[index] = { text: stateText, def: def };

        this.onPress(row, 'toggle' + index, width, height, () => {
            const newState = !def.getState();
            def.setState(newState);
            this.updateStateText(index);
        });
        return row;
    }

    createActionRow(def, x, y, width, height, index) {
        const row = new Container();
        row.position.set(x, y);

        const rowBg = new Graphics();
        rowBg.fillStyle = { color: 0x333333, alpha: 0.9 };
        rowBg.roundRect(0, 0, width, height, 4);
        rowBg.fill();
        row.addChild(rowBg);

        const label = new Text({
            text: def.label,
            style: new TextStyle({ fontFamily: 'Tahoma', fontSize: 20, fill: 0xbbbbbb }),
        });
        label.anchor.set(0, 0.5);
        label.position.set(15, height / 2);
        row.addChild(label);

        const valueText = new Text({
            text: def.getValue() + '  >',
            style: new TextStyle({ fontFamily: 'Tahoma', fontSize: 20, fill: 0x00ffff }),
        });
        valueText.anchor.set(1, 0.5);
        valueText.position.set(width - 15, height / 2);
        row.addChild(valueText);
        this.actionTexts[index] = { text: valueText, def: def };

        this.onPress(row, 'action' + index, width, height, () => {
            def.action();
            valueText.text = def.getValue() + '  >';
        });
        return row;
    }

    /** A touch on the row, or a push of the knob with the highlight on it */
    onPress(row, key, width, height, action) {
        row.eventMode = 'static';
        row.cursor = 'pointer';
        row.on('pointerdown', (e) => {
            e.stopPropagation();
            this.focus.go(key);
            action();
        });
        this.focus.add(key, action, row, width, height);
    }

    knobTurn(clicks) { this.focus.turn(clicks); }
    knobPush() { this.focus.push(); }

    createCloseRow(x, y, width, height) {
        const row = new Container();
        row.position.set(x, y);

        const rowBg = new Graphics();
        rowBg.fillStyle = { color: 0x333333, alpha: 0.9 };
        rowBg.roundRect(0, 0, width, height, 4);
        rowBg.fill();
        row.addChild(rowBg);

        const closeStyle = new TextStyle({
            fontFamily: 'Tahoma',
            fontSize: 20,
            fill: 0xbbbbbb,
        });
        const closeText = new Text({ text: this.closeText, style: closeStyle });
        closeText.anchor.set(0.5, 0.5);
        closeText.position.set(width / 2, height / 2);
        row.addChild(closeText);

        this.onPress(row, 'close', width, height, () => this.hide());
        return row;
    }

    updateStateText(index) {
        const entry = this.stateTexts[index];
        const state = entry.def.getState();
        entry.text.text = state ? 'ON' : 'OFF';
        entry.text.style.fill = state ? 0x00ffff : 0x666666;
    }

    show() {
        if (this.visible) return;
        this.focus.end();
        this.focus.go(this.focus.stops[0].key);
        menuPages.enter(this);
        this.uncover();
    }

    /** Back to the menu it was opened from, if any */
    hide() {
        if (!this.visible) return;
        this.cover();
        menuPages.back(this);
    }

    /** Step aside for a page opened from this menu */
    cover() {
        this.app.stage.removeChild(this.overlay);
        this.visible = false;
    }

    /** Shown (again), the highlight where it was */
    uncover() {
        // Refresh all toggle states
        for (let i = 0; i < this.stateTexts.length; i++) {
            this.updateStateText(i);
        }
        for (const entry of this.actionTexts) {
            entry.text.text = entry.def.getValue() + '  >';
        }
        this.app.stage.addChild(this.overlay);
        this.visible = true;
    }

    toggle() {
        if (this.visible) {
            this.hide();
        } else {
            this.show();
        }
    }
}
