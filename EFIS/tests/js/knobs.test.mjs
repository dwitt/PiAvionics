'use strict';
// Tests for the two knobs: support/qnhKnob.mjs (top) and support/userInput.mjs (lower). No browser needed; Pixi is
// replaced by a stand-in (userInput only uses it for its debug numbers). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';

export const VERSION = '1.1.3';

globalThis.location = { search: '' };
registerHooks({
    resolve(specifier, context, next) {
        if (specifier !== './pixi.mjs') return next(specifier, context);
        return { url: 'data:text/javascript,' + encodeURIComponent(
            'export class Container {} export class Graphics {} export class CanvasTextMetrics {} export class TextStyle {} export class Text { anchor = { set() {} }; position = { set() {} }; }'), shortCircuit: true };
    }
});
const { QnhKnob } = await import('../../support/qnhKnob.mjs');
const { Brightness } = await import('../../support/brightness.mjs');
const { UserInput } = await import('../../support/userInput.mjs');

// An item as the page's: the value follows the turns while it is being edited, and it starts from where it was
class Item {
    constructor(name, sync = true) {
        this.name = name; this.value = 0; this.state = '-'; this.synced = 0; this.canSyncNow = sync;
        this.syncFlashTarget = { visible: true };
    }
    canSync() { return this.canSyncNow; }
    sync() { this.synced++; return true; }
    callback(selected, changable, value) {
        const editing = selected && changable;
        if (editing && this.state !== 'edit') this.last = value;
        this.state = editing ? 'edit' : selected ? 'selected' : '-';
        if (editing) { this.value += value - this.last; this.last = value; }
    }
}

// Drives a knob: turn(), push(ms), wait(ms), in 50 ms updates as the page gets them
class Hand {
    constructor(knob) { this.knob = knob; this.position = 500; this.button = false; this.ok = true; this.now = 1000; this.step(); }
    step(ms = 50) { this.now += ms; this.knob.processState(this.position, this.button, this.ok, this.now); }
    wait(ms) { for (let t = 0; t < ms; t += 50) this.step(); }
    turn(clicks) { for (let i = 0; i < Math.abs(clicks); i++) { this.position += Math.sign(clicks); this.step(); } }
    push(ms = 200) { this.button = true; this.wait(ms); this.button = false; this.step(); }
}

function lower() {
    const app = { screen: { height: 100 }, stage: { addChild() {} } };
    const input = new UserInput(app);
    const items = Object.fromEntries(['hdg', 'alt', 'source', 'bright', 'pitch', 'qnh'].map((n) => [n, new Item(n)]));
    const own = { qnhFailed: false };
    for (const n of ['hdg', 'alt', 'source', 'bright', 'pitch']) input.registerCallback(items[n]);
    input.registerCallback(items.qnh, () => own.qnhFailed);
    input.onLongHold = () => items.bright;
    return { input, items, own, hand: new Hand(input) };
}

test('QNH knob: the first turn only highlights, the next ones change it, and it goes out again', () => {
    const qnh = new Item('qnh'), hand = new Hand(new QnhKnob(qnh));
    assert.equal(qnh.state, '-');
    hand.turn(1);
    assert.deepEqual([qnh.state, qnh.value], ['edit', 0]);
    hand.turn(3);
    assert.equal(qnh.value, 3);
    hand.wait(4100);
    assert.equal(qnh.state, '-');
    hand.turn(-1);
    assert.equal(qnh.value, 3);
    hand.turn(-2);
    assert.equal(qnh.value, 1);
});

test('QNH knob: a push does nothing; a long press syncs only when it can; past 3 s it does not, and 6 s is full brightness', () => {
    const qnh = new Item('qnh'), knob = new QnhKnob(qnh), hand = new Hand(knob);
    let held = 0;
    knob.onLongHold = () => { held++; };
    hand.push();
    assert.deepEqual([qnh.state, qnh.value, qnh.synced], ['-', 0, 0]);
    hand.push(1500);
    assert.equal(qnh.synced, 1);
    qnh.canSyncNow = false;
    hand.push(1500);
    assert.equal(qnh.synced, 1);
    qnh.canSyncNow = true;
    hand.push(3500);
    assert.deepEqual([qnh.synced, held, qnh.syncFlashTarget.visible], [1, 0, true]);
    hand.push(6500);
    assert.deepEqual([qnh.synced, held, qnh.syncFlashTarget.visible], [1, 1, true]);
});

// The real box, with its drawing replaced: only what the 29.92 of power-up does
async function box() {
    const source = (await import('node:fs')).readFileSync(new URL('../../support/qnhdisplay.mjs', import.meta.url), 'utf8')
        .replace(/import \{ DisplayRectangle.*\n/, `class DisplayRectangle { constructor() { this.container = { addChild() {} };
            this.valueText = { style: {} }; this.unitText = { style: {} }; this.changable = false; }
            callback(selected, changable) { this.changable = changable; } }\n`)
        .replace(/import \{ FAILURE_LOOK.*\n/, 'const FAILURE_LOOK = {};\n');
    const { QNHDisplay } = await import('data:text/javascript,' + encodeURIComponent(source));
    const qnh = new QNHDisplay({ stage: { addChild() {} } });
    const flashing = () => { qnh.setStatus(true, false, 0.6); return qnh.valueText.alpha !== 1; };
    return { qnh, flashing, hand: new Hand(new QnhKnob(qnh)) };
}

test('29.92 of power-up: one click stops the flashing, and walking away accepts it', async () => {
    const { qnh, flashing, hand } = await box();
    assert.equal(flashing(), true);
    hand.turn(1);
    assert.deepEqual([flashing(), qnh.value, qnh.accepted], [false, 2992, false]);
    hand.wait(4100);
    assert.deepEqual([flashing(), qnh.value, qnh.accepted], [false, 2992, true]);
    qnh.setStatus(false, false, 0.6);       // the server has it
    assert.equal(qnh.accepted, false);
    assert.equal(flashing(), true);         // the server lost it (a restart): it flashes again
});

test('29.92 of power-up: a push stops the flashing, a push again accepts it; once set a push does nothing', async () => {
    const { qnh, flashing, hand } = await box();
    flashing();
    hand.push();
    assert.deepEqual([flashing(), qnh.changable, qnh.accepted], [false, true, false]);
    hand.push();
    assert.deepEqual([qnh.changable, qnh.accepted, qnh.value], [false, true, 2992]);
    qnh.setStatus(false, false, 0);
    hand.push();
    assert.equal(qnh.changable, false);
    hand.turn(3);
    assert.deepEqual([qnh.value, qnh.accepted], [2994, false]);
});

test('QNH knob: a bad read, a reconnection or a dead knob never changes the QNH', () => {
    const qnh = new Item('qnh'), knob = new QnhKnob(qnh), hand = new Hand(knob);
    hand.turn(2);
    assert.equal(qnh.value, 1);
    hand.position += 60; hand.step();
    knob.rebaseEncoder(); hand.position -= 15; hand.step();
    hand.ok = false; hand.position += 5; hand.step();
    assert.equal(qnh.state, '-');
    hand.ok = true; hand.position += 5; hand.step();
    hand.position = null; hand.step(); hand.position = 3; hand.step();
    assert.equal(qnh.value, 1);
});

test('lower knob: at rest the first turn only highlights the heading bug, the next ones move it', () => {
    const { items, hand } = lower();
    hand.turn(1);
    assert.deepEqual([items.hdg.value, items.hdg.state], [0, 'edit']);
    hand.turn(2);
    assert.equal(items.hdg.value, 2);
    hand.wait(9000);
    assert.equal(items.hdg.state, 'edit');
    hand.wait(1100);
    assert.equal(items.hdg.state, '-');
    hand.turn(-2);
    assert.equal(items.hdg.value, 1);
});

test('lower knob: a push always goes between selecting and editing the same item', () => {
    const { items, hand } = lower();
    hand.turn(2);
    for (const name of ['hdg', 'alt', 'source', 'bright', 'pitch']) {
        if (name === 'hdg') hand.push();        // it was being edited
        else hand.turn(1);
        for (let i = 0; i < 2; i++) {
            assert.equal(items[name].state, 'selected', name);
            hand.push();
            assert.equal(items[name].state, 'edit', name);
            hand.turn(1);
            hand.push();
        }
        assert.equal(items[name].state, 'selected', name);
        assert.equal(items[name].value, name === 'hdg' ? 3 : 2, name);
    }
    hand.turn(1);
    assert.deepEqual([items.pitch.state, items.hdg.state], ['-', 'selected']);      // round to the first
    hand.turn(-1);
    assert.equal(items.pitch.state, 'selected');
});

test('lower knob: a push at rest selects the heading bug; 10 s rests from either mode', () => {
    const { items, hand } = lower();
    hand.push();
    assert.equal(items.hdg.state, 'selected');
    hand.turn(1);
    hand.wait(10100);
    assert.deepEqual([items.alt.state, items.hdg.state], ['-', '-']);
    hand.push(); hand.turn(1); hand.push(); hand.turn(1);
    hand.wait(10100);
    assert.deepEqual([items.alt.state, items.alt.value], ['-', 1]);
});

test('lower knob: a long press syncs the item edited and stays on it; past 3 s nothing; a 6 s hold edits the brightness', () => {
    const { items, hand } = lower();
    hand.push(1500);
    assert.deepEqual([items.hdg.synced, items.hdg.state], [1, 'edit']);
    hand.push(); hand.turn(1); hand.push(); hand.push(1500);
    assert.deepEqual([items.alt.synced, items.alt.state], [1, 'edit']);
    hand.push(3500);
    assert.deepEqual([items.alt.synced, items.alt.state, items.bright.state], [1, 'edit', '-']);
    hand.push(6500);
    assert.deepEqual([items.alt.synced, items.alt.state, items.bright.state], [1, '-', 'edit']);
    hand.push();
    assert.equal(items.bright.state, 'selected');
});

test('lower knob: the QNH can be selected only while its own knob has failed', () => {
    const { items, own, hand } = lower();
    own.qnhFailed = true;
    hand.push(); hand.turn(-1); hand.push(); hand.turn(2);
    assert.deepEqual([items.qnh.state, items.qnh.value], ['edit', 2]);
    own.qnhFailed = false;
    hand.step();
    assert.equal(items.qnh.state, '-');
    hand.turn(2);
    assert.deepEqual([items.qnh.value, items.hdg.value], [2, 1]);
});

test('lower knob: failing goes to rest and changes nothing', () => {
    const { items, hand } = lower();
    hand.push(); hand.turn(1); hand.push(); hand.turn(1);
    hand.ok = false; hand.position += 7;
    hand.wait(10500);
    assert.equal(items.alt.state, '-');
    hand.ok = true; hand.step();
    assert.deepEqual([items.alt.value, items.hdg.value], [1, 0]);
});

test('a push that is not heard of for 0.5 s is forgotten: no push, no sync, no full brightness, on both knobs', () => {
    for (const gap of [1000, 6500]) {
        for (const lost of ['null', 'dead']) {
            const { input, items, hand } = lower();
            const qnh = new Item('qnh'), top = new QnhKnob(qnh), topHand = new Hand(top);
            qnh.notSet = true;
            let full = 0;
            input.onLongHold = () => { full++; return items.bright; };
            top.onLongHold = () => { full++; };
            for (const h of [hand, topHand]) {
                const state = [items.hdg.state, qnh.state];
                h.button = true;
                h.wait(200);
                if (lost === 'null') h.button = null; else h.ok = false;
                h.wait(gap);
                h.ok = true;
                h.button = true;                // heard of again, and still held
                h.wait(gap);
                h.button = false;
                h.wait(100);
                assert.deepEqual([items.hdg.synced, qnh.synced, full], [0, 0, 0]);
                assert.deepEqual([items.hdg.state, qnh.state], state);
            }
            topHand.push();                     // the next push is a push
            assert.equal(qnh.state, 'edit');
            hand.push(1500);
            assert.equal(items.hdg.synced, 1);
        }
    }
});

test('brightness set from outside while the knob edits it: the knob goes on from there', () => {
    const b = Object.create(Brightness.prototype);
    Object.assign(b, { _brightnessStep: 2, _lowerRangeValue: -100, _brightness: 100, brightnessSlider: { x: 0 },
                       brightnessContainer: { addChild() {}, removeChild() {} } });
    b.callback(true, true, 0);
    for (let i = -1; i >= -60; i--) b.callback(true, true, i);
    assert.equal(b.value, 0);
    b.value = 100;                              // the 6 s hold
    b.callback(true, true, -60);
    assert.equal(b.value, 100);
    b.callback(true, true, -61);
    assert.equal(b.value, 98);
});
