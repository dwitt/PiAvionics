'use strict';

export const VERSION = '1.2.5';
import { TextStyle, Text } from './pixi.mjs';
import { KnobReader, SyncFlash } from './knobReader.mjs';

// The encoder debug numbers (selected item and encoder position, bottom left of the PFD) are always
// created; DEBUG only says whether they show at start. The Menu's "Encoder Debug" row shows and hides them.
const DEBUG = false;

// The upper knob, beside the flight display: it works everything there (David, 2026-12-27; the lower knob, lowerKnob.mjs,
// works the lower half). The same as the round display's knob (BackupEFIS UserInput.ino). Two modes, and a push always
// goes from one to the other, on the same item:
//   Select: turning chooses the item.
//   Edit:   turning changes the item.
// After REST_TIMEOUT_MS with no turn or press it rests: on the first item registered (the QNH), selected but not edited, so
// a turn by mistake only moves the selection.
//
// Long press (edit mode), on an item that can sync: its value flashes, the cue to let go, and letting go runs its
// sync() (QNH from the GPS altitude, heading bug to heading, altitude bug to current altitude, as the G5's
// push-and-hold) and stays in edit mode. Held on past 3 s nothing is synced. Long hold: held on to 6 s, from anywhere,
// onLongHold runs (the page sets full brightness) and the item it returns (brightness) is edited, so a screen left dark
// on the bench can be found again.
//
// An item with a push() (the Menu button) has nothing to change: a push runs it. While a page of the Menu is open
// (this.menu, menuPages.mjs) the knob works that page: a turn moves its highlight and a push presses what is highlighted.
//
// While this knob is not answering, the lower one works these items in its place: it calls handle() with its own clicks.
const REST_TIMEOUT_MS = 10000;

const SELECT = 0;
const EDIT = 1;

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

        this.reader = new KnobReader("Upper knob");
        this.flash = new SyncFlash();
        this.onLongHold = null;     // optional function(): run on a long hold, returns the item to edit (set by the page)

        this.menu = null;           // set by the page: menuPages

        this.mode = SELECT;
        this.atRest = false;        // on the first item, selected (it goes there at the first processState())
        this.failed = null;         // the knob is not answering (null: not known yet)
        this.lastActivity = 0;      // time of the last turn or press

        // the items, in the order registered (it rests on the first), and the encoder value each was last given
        this.callbackFunction = new Array();
        this.virtualEncoderValue = new Array();
        this.available = new Array();   // optional function() per item: false: it is not in the list now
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
     * @param {boolean} ok False when the knob is not answering (the lower knob then calls handle())
     */
    processState(position, button, ok, now = performance.now()) {
        if (this.callbackFunction.length === 0) return;

        // This knob stopped answering or came back: what was being changed is left, so a turn of the other knob
        // cannot go on changing it
        if ((ok === false) !== this.failed) {
            this.failed = ok === false;
            this.rebaseEncoder();
            this.rest();
        }
        if (this.failed) return;
        const { clicks, event } = this.reader.read(position, button, now);
        this.handle(clicks, event, !!button, now);
    }

    /**
     * Acts on a knob's clicks and presses (KnobReader.read())
     * @param {number} clicks
     * @param {string|null} event
     * @param {boolean} held True while the knob is pushed
     * @param {number} now Time in ms
     */
    handle(clicks, event, held, now) {
        if (event || clicks !== 0) this.lastActivity = now;

        if (this.menu && this.menu.showing) {
            this.flash.stop();
            if (this.mode === EDIT) this.push();        // (left as it is when the menu was opened by a touch)
            if (event === 'hold' && this.onLongHold) this.onLongHold();
            if (clicks !== 0) this.menu.showing.knobTurn(clicks);
            if (event === 'press' || event === 'longRelease') this.menu.showing.knobPush();
            return;
        }

        /******************************************************************
         * The push button first                                          *
         ******************************************************************/
        if (event === 'long' && this.mode === EDIT) {
            this.flash.start(this.callbackFunction[this.currentSelection]);
        } else if (event === 'longRelease' && this.flash.item) {
            // released after a long press: sync the item, stay in the same mode
            this.flash.stop().sync();
        } else if (event === 'press' || event === 'longRelease') {
            this.push();
        } else if (event === 'tooLong' || event === 'forgotten') {
            this.flash.stop();
        } else if (event === 'hold') {
            const index = this.onLongHold ? this.callbackFunction.indexOf(this.onLongHold()) : -1;
            if (index >= 0) this.goTo(index, EDIT);
        }

        /******************************************************************
         * Then the turns                                                 *
         ******************************************************************/
        if (clicks !== 0) {
            if (this.mode === SELECT) {
                this.goTo(this.nextItem(this.currentSelection, clicks), SELECT);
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

        if (!this.isAvailable(this.currentSelection)) {
            this.flash.stop();
            this.rest();
        }
        if (!this.atRest && !held && now - this.lastActivity >= REST_TIMEOUT_MS) this.rest();
    }

    /** A short push: the other mode, on the same item. */
    push() {
        const item = this.callbackFunction[this.currentSelection];
        if (item.push) {
            item.push();
            return;
        }
        this.goTo(this.currentSelection, this.mode === EDIT ? SELECT : EDIT);
    }

    /**
     * The item a number of clicks from another, going round the ones available.
     * @param {number} from The item to start from
     * @param {number} clicks
     */
    nextItem(from, clicks) {
        const list = [...this.callbackFunction.keys()].filter((i) => i === from || this.isAvailable(i));
        const place = list.indexOf(from) + clicks;
        return list[((place % list.length) + list.length) % list.length];
    }

    isAvailable(index) {
        return !this.available[index] || this.available[index]();
    }

    /** Go to rest: the first item, selected. */
    rest() {
        this.goTo(0, SELECT);
        this.atRest = true;
    }

    /**
     * Select an item or edit it. An item keeps its virtual encoder value, so it carries on from there when it is
     * edited again.
     * @param {number} index The item, in the order registered
     * @param {number} mode SELECT or EDIT
     */
    goTo(index, mode) {
        if (index !== this.currentSelection) {
            this.callbackFunction[this.currentSelection].callback(false, false, 0);
        }
        this.atRest = false;
        this.currentSelection = index;
        this.mode = mode;
        this.callbackFunction[index].callback(true, mode === EDIT, mode === EDIT ? this.virtualEncoderValue[index] : 0);
        this.showDebug();
    }

    /** Edit an item (the lower knob's long hold goes to the brightness). */
    edit(item) {
        this.flash.stop();
        this.lastActivity = performance.now();
        this.goTo(this.callbackFunction.indexOf(item), EDIT);
    }

    /**
     * Register a callback function. The knob rests on the first one registered.
     *      The callback must take three parameters
     *      parameter 1 is boolean and indicates if the item is selected (true/false)
     *      parameter 2 is boolean and indicates if the item can be changed (true/false)
     *      parameter 3 is a number and indicates the virtual encoder value
     * 
     * @param {function} callbackFunction That is called when user input needs to 
     *     be directed to the element
     * @param {function} available Optional: returns false while the item is not in the list (not for the first one)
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