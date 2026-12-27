'use strict';

import { Container, Graphics, TextStyle, Text } from './pixi.mjs';

export const VERSION = '1.0.0';

/*****************************************************************************
 * The knob is held long enough to change what is shown, and not let go yet: a black box with a cyan border says so.
 * The same words and looks as on the round display (drawHoldMessage()).
 ****************************************************************************/
const CYAN = 0x00ffff;
const WIDTH = 260;
const HEIGHT = 64;

export class HoldMessage {

    /*************************************************************************
     * @param {object} app - PixiJS Application (the canvas that changes); the box is in the middle
     *************************************************************************/
    constructor(app) {
        this.container = new Container();
        this.container.position.set(app.screen.width / 2, app.screen.height / 2);
        this.container.visible = false;
        const background = new Graphics();
        background.roundRect(-WIDTH / 2, -HEIGHT / 2, WIDTH, HEIGHT, 5);
        background.fill({ color: 0x000000 });
        background.stroke({ color: CYAN, width: 2 });
        this.container.addChild(background);
        ['RELEASE TO', 'CHANGE SCREENS'].forEach((text, i) => {
            const line = new Text({ text, style: new TextStyle({ fontFamily: 'Tahoma', fontSize: 20, fill: 0xffffff }) });
            line.anchor.set(0.5, 0.5);
            line.y = i ? 13 : -13;
            this.container.addChild(line);
        });
        app.stage.addChild(this.container);
    }

    show(shown) {
        this.container.visible = shown;
    }
}
