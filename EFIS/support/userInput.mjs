'use strict';

export const VERSION = '1.1.1';
import { TextStyle, Text } from './pixi.mjs';
import { KnobReader, SyncFlash } from './knobReader.mjs';

// The encoder debug numbers (selected item and encoder position, bottom left of the PFD) are always
// created; DEBUG only says whether they show at start. The Menu's "Encoder Debug" row shows and hides them.
const DEBUG = false;

// The lower knob, beside the HSI (David, 2026-12-20; the QNH has its own knob, qnhKnob.mjs). Three modes:
//   Home:   the first item registered (the heading bug). As the QNH knob: the first turn only highlights it (its
//           editing outline), the turns after it change it, until HOME_HIGHLIGHT_MS after the last one. So a bump
//           does not move it, nor a turn meant for the list after it went home by itself. A push opens the list.
//   List:   turning chooses between the items, a push edits the one chosen. It opens on the second item; the home
//           item is one click back, and a push on it goes home, highlighted.
//   Edit:   turning changes the item, a push finishes and goes home.
// After HOME_TIMEOUT_MS with no turn or press it goes home from the list or an edit.
//
// Long press (home or edit), on an item that can sync: its value flashes, the cue to let go, and letting go runs its
// sync() (heading bug to heading, altitude bug to current altitude, as the G5's push-and-hold). Long hold: held on to
// 3 s, from anywhere, nothing is synced; onLongHold runs (the page sets full brightness) and the item it returns
// (brightness) is edited, so a screen left dark on the bench can be found again.
const HOME_TIMEOUT_MS = 10000;
const HOME_HIGHLIGHT_MS = 4000;

const HOME = 0;
const LIST = 1;
const EDIT = 2;

export class UserInput {

/**
 *     The UserInput class allows the user to select between various elements using
 *     the rotary input and then provide new input to these elements. It allows 
 *     each of the elements to register a call back. 
 * 
 *     @param {PIXI.Appliation} app The current application. This is used to 
 *     allow debugging information to be displayed on the screen. This 
 *     should be removed in production.
 */
    constructor(app) {

        this.reader = new KnobReader("knob");
        this.flash = new SyncFlash();
        this.onLongHold = null;     // optional function(): run on a long hold, returns the item to edit (set by the page)

        this.mode = HOME;
        this.homeLit = false;       // the home item shows its editing outline
        this.lastActivity = 0;      // time of the last turn or press

        // the items, in the order registered (the first is home), and the encoder value each was last given
        this.callbackFunction = new Array();
        this.virtualEncoderValue = new Array();
        this.available = new Array();   // optional function() per item: false leaves it out of the list
        this.currentSelection = 0;      // currently selected callback
        
        // Encoder debug numbers, hidden unless DEBUG or the Menu turns them on
        let displayHeight = app.screen.height;

        this.itemSelectorText = this.createTextObjectAt(90, displayHeight);

        this.encoderText = this.createTextObjectAt(140, displayHeight);

        this.setDebugVisible(DEBUG);

        app.stage.addChild(this.itemSelectorText);
        app.stage.addChild(this.encoderText);

        this.app = app;
    }

    /**
     * createTextObjectAt creates a text object on the screen for debugging 
     *     purposes. This can be removed when the debugging code is removed
     * @param {number} x The x position of the lower right corner of the text box
     * @param {number} y The y position of the lower right corner of the text box
     * @returns A PIXI.Graphics object of the text box.
     */
    createTextObjectAt(x, y) {

        let textStyle = new TextStyle({
            fontFamily: 'Tahoma',
            fontSize: '20px',
            fill: "white",
            fontWeight: "normal"
        });

        let textObject = new Text({
            text: "0",
            style: textStyle,
        });
        textObject.anchor.set(0,1);
        textObject.position.set(x, y);

        return textObject

    }


    /**
     * Call when the server has restarted (a new connection): its encoder position may not continue from the old
     * one. The next position seen becomes the starting point, so the jump does not turn the selected item.
     */
    rebaseEncoder() {
        this.reader.rebase();
        this.flash.stop();
    }

    /**
     *  Processes the encoder position and button inputs and makes calls to 
     *     the appropriate call back functions to indicate if an object is 
     *     selected, not selected, or changable and passes the encoder value
     *     to the changable object
     * @param {number} position The encoders position
     * @param {boolean} button The state of the encoder push button. True is 
     *     depressed. False is released.
     * @param {boolean} ok False when the knob is not answering
     */
    processState(position, button, ok, now = performance.now()) {
        if (this.callbackFunction.length === 0) return;

        if (ok === false) {
            this.rebaseEncoder();
        } else {
            const { clicks, event } = this.reader.read(position, button, now);
            if (event || clicks !== 0) this.lastActivity = now;

            /******************************************************************
             * The push button first                                          *
             ******************************************************************/
            if (event === 'long' && this.mode !== LIST) {
                this.flash.start(this.callbackFunction[this.currentSelection]);
            } else if (event === 'longRelease' && this.flash.item) {
                // released after a long press: sync the item, stay in the same mode
                const item = this.flash.stop();
                item.sync();
                if (this.mode === HOME) this.lightHome();
            } else if (event === 'press' || event === 'longRelease') {
                this.push();
            } else if (event === 'hold') {
                this.flash.stop();
                const index = this.onLongHold ? this.callbackFunction.indexOf(this.onLongHold()) : -1;
                if (index >= 0) this.goTo(index, EDIT);
            }

            /******************************************************************
             * Then the turns                                                 *
             ******************************************************************/
            if (clicks !== 0) {
                if (this.mode === LIST) {
                    this.goTo(this.nextInList(this.currentSelection, clicks), LIST);
                } else if (this.mode === HOME && !this.homeLit) {
                    this.lightHome();       // the first turn only highlights it
                } else {
                    this.virtualEncoderValue[this.currentSelection] += clicks;
                    this.callbackFunction[this.currentSelection].callback(
                        true,   // item is selected
                        true,   // item can be adjusted
                        this.virtualEncoderValue[this.currentSelection]
                    );
                }
                this.showDebug();
            }
            this.flash.update(now);
        }

        // Home: left alone, or on an item that has gone from the list (the QNH, when its own knob answers again)
        const held = ok !== false && button;
        const idle = held ? 0 : now - this.lastActivity;
        if (this.mode === HOME) {
            if (this.homeLit && idle >= HOME_HIGHLIGHT_MS) this.goHome();
        } else if (idle >= HOME_TIMEOUT_MS || !this.isAvailable(this.currentSelection)) {
            this.goHome();
        }
    }

    /** A short push: home opens the list, the list edits the item chosen, an edit finishes. */
    push() {
        if (this.mode === HOME) {
            this.goTo(this.nextInList(0, 1), LIST);
        } else if (this.mode === LIST && this.currentSelection === 0) {
            this.goHome();
            this.lightHome();
        } else if (this.mode === LIST) {
            this.goTo(this.currentSelection, EDIT);
        } else {
            this.goHome();
        }
    }

    isAvailable(index) {
        return !this.available[index] || this.available[index]();
    }

    /**
     * The item a number of clicks from another in the list, going round.
     * @param {number} from The item to start from
     * @param {number} clicks
     */
    nextInList(from, clicks) {
        const list = [];
        for (let i = 0; i < this.callbackFunction.length; i++) {
            if (this.isAvailable(i)) list.push(i);
        }
        const place = list.indexOf(from) + clicks;
        return list[((place % list.length) + list.length) % list.length];
    }

    /** Go home: the home item, with no outline until it is turned. */
    goHome() {
        this.callbackFunction[this.currentSelection].callback(false, false, 0);
        this.currentSelection = 0;
        this.mode = HOME;
        this.homeLit = false;
        this.showDebug();
    }

    /** The home item's editing outline: it is live, a turn changes it. */
    lightHome() {
        if (this.homeLit) return;
        this.homeLit = true;
        this.callbackFunction[0].callback(true, true, this.virtualEncoderValue[0]);
    }

    /**
     * Go to an item in the list, or edit it. An item keeps its virtual encoder value, so it carries on from there
     * when it is edited again.
     * @param {number} index The item, in the order registered
     * @param {number} mode LIST or EDIT
     */
    goTo(index, mode) {
        if (index !== this.currentSelection || this.mode === EDIT || this.homeLit) {
            this.callbackFunction[this.currentSelection].callback(false, false, 0);
        }
        this.homeLit = false;
        this.currentSelection = index;
        this.mode = mode;
        this.callbackFunction[index].callback(true, mode === EDIT, mode === EDIT ? this.virtualEncoderValue[index] : 0);
        this.showDebug();
    }

    /** Edit an item (the QNH knob's long hold goes to the brightness). */
    edit(item) {
        this.flash.stop();
        this.lastActivity = performance.now();
        this.goTo(this.callbackFunction.indexOf(item), EDIT);
    }

    /**
     * Register a callback function. The first one registered is the home item.
     *      The callback must take three parameters
     *      parameter 1 is boolean and indicates if the item is selected (true/false)
     *      parameter 2 is boolean and indicates if the item can be changed (true/false)
     *      parameter 3 is a number and indicates the virtual encoder value
     * 
     * @param {function} callbackFunction That is called when user input needs to 
     *     be directed to the element
     * @param {function} available Optional: returns false while the item is left out of the list
     */

    registerCallback(callbackClass, available = null){
        this.callbackFunction.push(callbackClass);
        this.virtualEncoderValue.push(0);
        this.available.push(available);
    }

    showDebug() {
        if (!this.itemSelectorText.visible) return;
        this.itemSelectorText.text = this.currentSelection.toString();
        this.encoderText.text = this.virtualEncoderValue[this.currentSelection].toString();
    }

    setDebugVisible(visible) {
        if (this.itemSelectorText) this.itemSelectorText.visible = visible;
        if (this.encoderText) this.encoderText.visible = visible;
    }

}