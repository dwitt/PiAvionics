'use strict';

export const VERSION = '1.0.1';

import { Container, Graphics } from './pixi.mjs';

// The same on the round display. The ball moves as in a real tube: one ball width out is 6.7 degrees and the end of the
// tube 15 (measured from the drawing of a Winter bank indicator, BUG_SCAN.md item 14)
const PIXELS_PER_DEGREE = 3;
export const SLIP_MAX_DEGREES = 15;             // the end of the tube
export const SLIP_BALL_WIDTH_DEGREES = 20 / PIXELS_PER_DEGREE;      // one ball width (20 px)

/**
 * The slip as an angle in degrees: where a ball in a tube would settle, from the sideways and the vertical acceleration.
 * Not smoothed: the IMU does that before it sends them.
 */
export function slipAngle(accY, accZ) {
    const angle = Math.atan(accY / accZ) * 180 / Math.PI;
    return isNaN(angle) ? 0 : angle;            // (0 / 0)
}

/**     
 * Class representing a Slip Ball Indicator.
 */
export class SlipBallIndicator {
    constructor(app) {
        // all co-ordinates about the center of this indicator
        let displayHeight = app.screen.height;
        let displayWidth = app.screen.width;

        let positionFromBottom = 50; // pixels
        this.ballDiameter = 20; // pixels
        const travel = SLIP_MAX_DEGREES * PIXELS_PER_DEGREE;    // pixels the ball can move each way

        let slipBallContainer = new Container();
        this.container = slipBallContainer;     // so the page can hide the ball when it cannot be trusted

        // Construct the inclinometer background

        let slipBallBackgroundGraphics = new Graphics();

        let bgColour = 0x000000; // black
        let bgAlpha = 0.25 // 25%

        // Tube dimensions
        let tubeLeft = -travel - this.ballDiameter/2 - 2;
        let tubeTop = -this.ballDiameter/2 - 2;
        let tubeWidth = 2 * travel + this.ballDiameter + 4;
        let tubeHeight = this.ballDiameter + 4;
        let tubeRadius = this.ballDiameter/2 + 2;

        // Fill the tube background
        slipBallBackgroundGraphics.roundRect(tubeLeft, tubeTop, tubeWidth, tubeHeight, tubeRadius);
        slipBallBackgroundGraphics.fill({ color: bgColour, alpha: bgAlpha });

        // Shadow edge on top (recessed look)
        let tubeEdges = new Graphics();
        tubeEdges.roundRect(tubeLeft, tubeTop, tubeWidth, tubeHeight, tubeRadius);
        tubeEdges.stroke({ width: 2, color: 0x333333 });  // was 1.5

        // Inner highlight along the bottom (light catching lower edge)
        let tubeHighlight = new Graphics();
        tubeHighlight.roundRect(tubeLeft + 1, tubeTop + 1, tubeWidth - 2, tubeHeight - 2, tubeRadius - 1);
        tubeHighlight.stroke({ width: 1, color: 0x444444 });
        


        // Add the tube graphics to the container (outer edge, fill, inner highlight)
        slipBallContainer.addChild(slipBallBackgroundGraphics);
        slipBallContainer.addChild(tubeEdges);
        slipBallContainer.addChild(tubeHighlight);

        // position the container
        slipBallContainer.x = displayWidth / 2;
        slipBallContainer.y = displayHeight - positionFromBottom;

        // Create the slip ball
        this.slipBallGraphics = new Container();
        let radius = this.ballDiameter / 2;

        // Base ball - light grey, no outline (arcs provide the edge)
        let ballBase = new Graphics();
        ballBase.circle(0, 0, radius);
        ballBase.fill({ color: 0xCCCCCC });
        this.slipBallGraphics.addChild(ballBase);

        // Shadow arc on bottom-right (light coming from upper-left)
        let shadowArc = new Graphics();
        shadowArc.arc(0, 0, radius, Math.PI * 0.15, Math.PI * 1.15);
        shadowArc.stroke({ width: 2, color: 0x444444 });
        this.slipBallGraphics.addChild(shadowArc);

        // Highlight arc on top-left
        let highlightArc = new Graphics();
        highlightArc.arc(0, 0, radius, Math.PI * 1.15, Math.PI * 0.15);
        highlightArc.stroke({ width: 1.5, color: 0x999999 });
        this.slipBallGraphics.addChild(highlightArc);

        // Shadow on bottom-right - darker grey, offset
        let ballShadow = new Graphics();
        ballShadow.circle(1, 2, radius - 3);
        ballShadow.fill({ color: 0x999999, alpha: 0.5 });
        this.slipBallGraphics.addChild(ballShadow);

        // Highlight on upper-left - white, smaller and offset
        let ballHighlight = new Graphics();
        ballHighlight.circle(-3, -3, radius * 0.4);
        ballHighlight.fill({ color: 0xFFFFFF, alpha: 0.7 });
        this.slipBallGraphics.addChild(ballHighlight);

        slipBallContainer.addChild(this.slipBallGraphics);

        // Inclinometer bars (added after ball so they render in front)
        let slipBallBarGraphics = new Graphics();
        slipBallBarGraphics.strokeStyle = {
            width: 2,
            color: 0xFFFFFF,
        };

        slipBallBarGraphics.moveTo( -this.ballDiameter/2 - 1, -this.ballDiameter/2 - 1);
        slipBallBarGraphics.lineTo( -this.ballDiameter/2 - 1, +this.ballDiameter/2 + 1);
        slipBallBarGraphics.stroke();

        slipBallBarGraphics.moveTo( this.ballDiameter/2 + 1, -this.ballDiameter/2 - 1);
        slipBallBarGraphics.lineTo( this.ballDiameter/2 + 1, +this.ballDiameter/2 + 1);
        slipBallBarGraphics.stroke();

        slipBallContainer.addChild(slipBallBarGraphics);

        // add the container to the app
        app.stage.addChild(slipBallContainer);

    }

    /**
     * Move the ball
     * @param {number} angle the slip in degrees (slipAngle())
     */
    set angle(angle) {
        this.slipBallGraphics.x = Math.max(-SLIP_MAX_DEGREES, Math.min(SLIP_MAX_DEGREES, angle)) * PIXELS_PER_DEGREE;
    }
}
