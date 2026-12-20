'use strict';
// Tests for the two knobs: support/qnhKnob.mjs (top) and support/userInput.mjs (lower). No browser needed; Pixi is
// replaced by a stand-in (userInput only uses it for its debug numbers). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';

export const VERSION = '1.0.1';

registerHooks({
    resolve(specifier, context, next) {
        if (specifier !== './pixi.mjs') return next(specifier, context);
        return { url: 'data:text/javascript,' + encodeURIComponent(
            'export class TextStyle {} export class Text { anchor = { set() {} }; position = { set() {} }; }'), shortCircuit: true };
    }
});
const { QnhKnob } = await import('../../support/qnhKnob.mjs');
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

test('QNH knob: a push does nothing; a long press syncs only when it can; a 3 s hold does not sync', () => {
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
    assert.deepEqual([qnh.synced, held, qnh.syncFlashTarget.visible], [1, 1, true]);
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

test('lower knob: the first turn only highlights the heading bug, the next ones move it', () => {
    const { items, hand } = lower();
    hand.turn(1);
    assert.deepEqual([items.hdg.value, items.hdg.state], [0, 'edit']);
    hand.turn(2);
    assert.equal(items.hdg.value, 2);
    hand.wait(4100);
    assert.equal(items.hdg.state, '-');
    hand.turn(-2);
    assert.equal(items.hdg.value, 1);
});

test('lower knob: push, choose, push, turn, push', () => {
    const { items, hand } = lower();
    hand.turn(2);
    hand.push();
    assert.deepEqual([items.hdg.state, items.alt.state], ['-', 'selected']);
    hand.turn(2);
    assert.deepEqual([items.alt.state, items.bright.state], ['-', 'selected']);
    hand.push(); hand.turn(-4);
    assert.deepEqual([items.bright.state, items.bright.value, items.hdg.value], ['edit', -4, 1]);
    hand.push();
    assert.equal(items.bright.state, '-');
    hand.turn(2);
    assert.equal(items.hdg.value, 2);
});

test('lower knob: the list goes round with the heading bug but not the QNH; 10 s goes home', () => {
    const { items, hand } = lower();
    hand.push();
    hand.turn(-1);
    assert.equal(items.hdg.state, 'selected');
    hand.turn(-1);
    assert.equal(items.pitch.state, 'selected');
    hand.turn(2);
    assert.equal(items.alt.state, 'selected');
    hand.push(); hand.turn(1);
    hand.wait(9500);
    assert.equal(items.alt.state, 'edit');
    hand.wait(700);
    assert.equal(items.alt.state, '-');
    hand.turn(2);
    assert.deepEqual([items.alt.value, items.hdg.value], [1, 1]);
});

test('lower knob: the heading bug chosen in the list is live at once', () => {
    const { items, hand } = lower();
    hand.push(); hand.turn(-1); hand.push();
    assert.equal(items.hdg.state, 'edit');
    hand.turn(2);
    assert.equal(items.hdg.value, 2);
    hand.push();
    assert.deepEqual([items.hdg.state, items.alt.state], ['-', 'selected']);
});

test('lower knob: a long press syncs the heading bug or the item edited; a 3 s hold edits the brightness', () => {
    const { items, hand } = lower();
    hand.push(1500);
    assert.deepEqual([items.hdg.synced, items.hdg.state, items.alt.state], [1, 'edit', '-']);
    hand.push(); hand.push(); hand.push(1500);
    assert.deepEqual([items.alt.synced, items.alt.state], [1, 'edit']);
    hand.push(3500);
    assert.deepEqual([items.alt.synced, items.alt.state, items.bright.state], [1, '-', 'edit']);
});

test('lower knob: the QNH is in the list only while its own knob has failed', () => {
    const { items, own, hand } = lower();
    own.qnhFailed = true;
    hand.push(); hand.turn(-2); hand.push(); hand.turn(2);
    assert.deepEqual([items.qnh.state, items.qnh.value], ['edit', 2]);
    own.qnhFailed = false;
    hand.step();
    assert.equal(items.qnh.state, '-');
    hand.turn(2);
    assert.deepEqual([items.qnh.value, items.hdg.value], [2, 1]);
});

test('lower knob: failing goes home and changes nothing', () => {
    const { items, hand } = lower();
    hand.push(); hand.push(); hand.turn(1);
    hand.ok = false; hand.position += 7;
    hand.wait(10500);
    assert.equal(items.alt.state, '-');
    hand.ok = true; hand.step();
    assert.deepEqual([items.alt.value, items.hdg.value], [1, 0]);
});
