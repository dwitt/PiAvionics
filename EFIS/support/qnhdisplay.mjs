'use strict';

import { DisplayRectangle } from './displayRectangle.mjs';
import { FAILURE_LOOK } from './failureLook.mjs';

export const VERSION = '1.1.6';

// QNH range limits in inHg × 100 format (2800 = 28.00 inHg, 3100 = 31.00 inHg)
const QNH_MIN_INHG_X_100 = 2800;
const QNH_MAX_INHG_X_100 = 3100;
const NORMAL_COLOUR = 0x00ffff;
const NOT_SET_FLASH_SECONDS = 1;    // the "not set" 29.92 flashes once a second

/**     
 * Class representing the QNH display.
 */

export class QNHDisplay extends DisplayRectangle {
    /**
     * Create a QNHDisplay Object that will display the QNH value and allow it
     *     to be selected and changed by the user
     * @param {PIXI.Application} app The PixiJS application that is the EFIS display
     * @param {number} x The x position of the QNH display in pixels
     * @param {number} y The y position of the QNH display in pixels
     * @param {number} width The width of the QNH display in pixels
     * @param {number} height The height of the QNH display in pixels
     * @param {number} radius The corner radius of the QNH display in pixels
     */
    constructor (app, x, y, width, height, radius) {
        super(
            app,
            x, y,
            width, height,
            radius,
            false,          // radius not at top
            true,           // aligned from the right
            false           // no legend
        );

        // my_value stores QNH in inHg × 100 (e.g., 2992 = 29.92 inHg)
        // This format preserves two decimal places when stored as an integer
        this.my_value = 2992;
        // Track last encoder position to calculate delta for proper clamping behavior
        this.lastEncoderValue = 0;
        // QNH that makes the altitude read the GPS altitude, set by the page each frame while a sync is
        // allowed (on the ground with a good 3D fix), otherwise null. Used by sync().
        this.syncTarget = null;
        this.syncShown = false;     // a sync is held: the box shows syncTarget
        // The 29.92 of power-up (not set) flashes until a knob is on it (touched). Left at 29.92, that is then the
        // QNH the pilot wants: accepted, which the page tells the server.
        this.notSet = false;
        this.touched = false;
        this.accepted = false;
        this.QNHFormat = new Intl.NumberFormat('en-US', {minimumFractionDigits: 2});

        // Set initial text values
        this.valueText.text = this.QNHFormat.format(29.92);
        this.unitText.text = "inHg";

        // Add the display objects to the container
        this.container.addChild(this.regularRectangle);
        this.container.addChild(this.valueText);
        this.container.addChild(this.unitText);
  
        app.stage.addChild(this.container);
    }
    
    /**
     * Long press on the knob while the QNH is being changed (userInput): set the QNH so the altitude matches the GPS altitude,
     * as setting field elevation. Only on the ground: the page leaves syncTarget null otherwise, and then the
     * long press does nothing. The value it will be set to flashes while the knob is held.
     */
    sync() {
        if (!this.canSync()) return false;
        this.value = this.syncTarget;
        return true;
    }

    /** True when a long press can sync (on the ground with a good 3D fix). */
    canSync() {
        return this.syncTarget !== null && this.syncTarget !== undefined;
    }

    /** While a sync is held (knobReader.mjs) the box shows the QNH that letting go sets, then the QNH again. */
    showSync(on) {
        this.syncShown = on;
        this.showValue();
    }

    /** Show the value in the box. */
    showValue() {
        const shown = (this.syncShown && this.canSync()) ? this.syncTarget : this.my_value;
        // Divide by 100 to convert from inHg × 100 to inHg for display (shows 2 decimal places)
        this.valueText.text = this.QNHFormat.format(Math.floor(shown)/100);
    }

    /** The text that flashes while a sync is held (userInput). */
    get syncFlashTarget() {
        return this.valueText;
    }

    callback(selected, changable, value) {
        // Just became changable: no change yet. The encoder value is not carried over from the last time.
        if (changable && !this.changable) this.lastEncoderValue = value;
        if (this.notSet && changable) this.touched = true;
        if (this.notSet && !changable && this.changable) this.accepted = true;
        super.callback(selected, changable, value);
        
        // Process the encoder value provided
        if (selected && changable) {
            // my_value is stored as inHg × 100 (e.g., 2992 = 29.92 inHg)
            // value is an absolute encoder position. Calculate delta from last position
            // and apply to current my_value to maintain proper clamping behavior.
            // This ensures that if we hit a limit, the encoder "sticks" at that limit
            // until rotated the other direction, rather than requiring full rotation back.
            const encoderDelta = value - this.lastEncoderValue;
            const newValue = this.my_value + encoderDelta;
            this.my_value = Math.max(QNH_MIN_INHG_X_100, Math.min(QNH_MAX_INHG_X_100, newValue));
            this.lastEncoderValue = value;
            this.showValue();
        }
    }

    /**
     * Show the state of the shared QNH (QNH_PLAN.md). Not set: the 29.92 flashes once a second until a person touches
     * it or a value arrives from the bus. Mismatch: the AIR module is using a different QNH, so the value is amber.
     * @param {boolean} notSet True while nobody has set the QNH
     * @param {boolean} mismatch True while the AIR module reports a different QNH
     * @param {number} nowSeconds Time in seconds, for the flashing
     */
    setStatus(notSet, mismatch, nowSeconds) {
        const colour = mismatch ? FAILURE_LOOK.cautionColour : NORMAL_COLOUR;
        this.valueText.style.fill = colour;
        this.unitText.style.fill = colour;
        this.notSet = notSet;
        if (!notSet) this.touched = this.accepted = false;
        let visible = !notSet || this.touched || (Math.floor(nowSeconds / (NOT_SET_FLASH_SECONDS / 2)) % 2 === 0);
        this.valueText.alpha = visible ? 1 : 0.15;
    }

    set value(new_value) {
        // new_value is expected to be in inHg × 100 format
        // Clamp value between 2800 (28.00 inHg) and 3100 (31.00 inHg)
        this.my_value = Math.max(QNH_MIN_INHG_X_100, Math.min(QNH_MAX_INHG_X_100, new_value));
        this.showValue();
    }

    get value() {
        // Returns QNH value in inHg × 100 format (e.g., 2992 = 29.92 inHg)
        return this.my_value;
    }
}