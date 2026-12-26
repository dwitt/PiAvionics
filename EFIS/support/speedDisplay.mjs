'use strict';

export const VERSION = '1.0.5';

// GPS readouts: magenta lightened so the small digits are easy to read (pure magenta 0xFF00FF was too dark;
// the HSI waypoint text uses the same shade)
const GPS_TEXT_COLOUR = 0xFF6AFF;

import { DisplayRectangle } from './displayRectangle.mjs';

/**     
 * Class representing the speed display: one box shows GS, another TAS (the knob no longer switches them).
 * 
 * 
 */


 export const GS = 0;
 export const TAS = 1;

export class SpeedDisplay extends DisplayRectangle {
    /**
     * @param {number} displayItem GS or TAS, the speed this box shows (GS if left out)
     */
    constructor(app, x, y, width, height, radius, displayItem = GS) {
        super(
            app,
            x, y,
            width, height,
            radius,
            true,           // radius at top
            false,          // not aligned from the right
            true            // has legend
        );


        this.groundSpeedValue = 0;
        this.trueAirSpeedValue = 0;
        this.displayItem = displayItem;

        // Set by the page: false shows --- instead of the value (the source cannot be trusted)
        this.validity = { gs: true, tas: true };

        // Set initial text values
        this.valueText.text = "0";
        this.unitText.text = "kt";
        this.legendText.text = (this.displayItem == TAS) ? "TAS" : "GS";

        this.applySourceColour();

        // Add the display objects to the container
        this.container.addChild(this.regularRectangle);
        this.container.addChild(this.valueText);
        this.container.addChild(this.unitText);
        this.container.addChild(this.legendText);

        app.stage.addChild(this.container);
    }
    
    callback(selected, changable, value) {
        super.callback(selected, changable, value);
        
        // Process the encoder value provided
        if (selected && changable) {
            this.displayItem = Math.abs(value % 2);

            if (this.displayItem == GS) {
                this.legendText.text = "GS";
            }
            else if (this.displayItem == TAS) {
                this.legendText.text = "TAS";
            }
            this.applySourceColour();
        }
    }

    /** Colour by source: GS comes from the GPS, magenta (GPS and nav data); TAS from the air data, white
     *  (measured). Was chartreuse for both. */
    applySourceColour() {
        const colour = (this.displayItem == GS) ? GPS_TEXT_COLOUR : 0xFFFFFF;
        this.valueText.style.fill = colour;
        this.unitText.style.fill = colour;
        this.legendText.style.fill = colour;
    }

    update() {
        if (this.displayItem == GS) {
            if (!this.validity.gs) {
                this.valueText.text = "---";
            }
            else if (this.groundSpeedValue !== undefined && this.groundSpeedValue !== null) {
                this.valueText.text = String(Math.round(this.groundSpeedValue));
            }
        }
        else if (this.displayItem == TAS) {
            if (!this.validity.tas) {
                this.valueText.text = "---";
            }
            else {
                this.valueText.text = String(Math.round(this.trueAirSpeedValue));
            }
        }
    }

    set groundSpeed(newValue) {
        this.groundSpeedValue = newValue;
    }

    /** True airspeed in knots, worked out by the AIR module */
    set trueAirSpeed(newValue) {
        this.trueAirSpeedValue = newValue;
    }
}
