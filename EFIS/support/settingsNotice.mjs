'use strict';

import { Container, Graphics, TextStyle, Text } from './pixi.mjs';

export const VERSION = '1.0.5';

/*****************************************************************************
 * New aircraft speeds or engine settings came from another display (the round one): a black box with a thin cyan border says so for a few
 * seconds, on the ground. The server says when (dataObject.aircraft_sharing.notice, speeds_can.py). The same words and
 * looks as on the round display.
 ****************************************************************************/
const NAMES = { airspeed: 'AIRSPEED LIMITS', vspeeds: 'V-SPEEDS', engine_speed: 'ENGINE SPEED',
                oil_pressure: 'OIL PRESSURE', oil_temperature: 'OIL TEMPERATURE',
                oil_pressure_points: 'PRESSURE POINTS', oil_temperature_points: 'TEMPERATURE POINTS',
                cylinders: 'CYLINDERS', electrical: 'VOLTS, AMPS, MAP',
                times: 'TIMES', units: 'UNITS', fuel: 'FUEL', clock: 'CLOCK' };
const CYAN = 0x00ffff;

export class SettingsNotice {

    /*************************************************************************
     * @param {object} app - PixiJS Application (the primary canvas)
     * @param {number} x - the middle of the box
     * @param {number} y
     *************************************************************************/
    constructor(app, x, y) {
        this.shownId = null;
        this.container = new Container();
        this.container.position.set(x, y);
        this.container.visible = false;
        this.background = new Graphics();
        this.container.addChild(this.background);
        const style = () => new TextStyle({ fontFamily: 'Tahoma', fontSize: 20, fill: 0xffffff });
        this.lines = [-13, 13].map((dy) => {
            const line = new Text({ text: '', style: style() });
            line.anchor.set(0.5, 0.5);
            line.y = dy;
            this.container.addChild(line);
            return line;
        });
        app.stage.addChild(this.container);
    }

    /**
     * Call every frame.
     * @param {object|null} notice {id, group, from}, or null for none
     * @param {boolean} airborne Not shown in the air
     */
    update(notice, airborne) {
        this.container.visible = !!notice && !airborne;
        if (!notice || notice.id === this.shownId) return;
        this.shownId = notice.id;
        this.lines[0].text = NAMES[notice.group] || 'SETTINGS';
        this.lines[1].text = 'UPDATED FROM ' + notice.from;
        const width = Math.max(...this.lines.map((line) => line.width)) + 32;
        this.background.clear();
        this.background.roundRect(-width / 2, -32, width, 64, 5);
        this.background.fill({ color: 0x000000 });
        this.background.stroke({ color: CYAN, width: 2 });
    }
}
