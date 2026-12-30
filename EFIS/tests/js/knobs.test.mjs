'use strict';
// Tests for the two knobs: support/userInput.mjs (upper) and support/lowerKnob.mjs (lower). No browser needed; Pixi is
// replaced by a stand-in (userInput only uses it for its debug numbers). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';

export const VERSION = '1.1.9';

globalThis.location = { search: '' };
registerHooks({
    resolve(specifier, context, next) {
        if (specifier !== './pixi.mjs') return next(specifier, context);
        return { url: 'data:text/javascript,' + encodeURIComponent(
            'export class Container {} export class Graphics {} export class CanvasTextMetrics {} export class TextStyle {} export class Text { anchor = { set() {} }; position = { set() {} }; }'), shortCircuit: true };
    }
});
const { LowerKnob, SharedItem } = await import('../../support/lowerKnob.mjs');
const { Brightness } = await import('../../support/brightness.mjs');
const { UserInput } = await import('../../support/userInput.mjs');

// An item as the page's: the value follows the turns while it is being edited, and it starts from where it was
class Item {
    constructor(name, sync = true) {
        this.name = name; this.value = 0; this.state = '-'; this.synced = 0; this.canSyncNow = sync;
        this.syncFlashTarget = { visible: true };
    }
    canSync() { return this.canSyncNow; }
    showSync(on) { this.syncShown = on; }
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

const ITEMS = ['qnh', 'bright', 'hdg', 'pitch', 'source', 'alt'];       // clockwise, as on the page (without the Menu button)
const app = { screen: { height: 100 }, stage: { addChild() {} } };

function upperWith(...items) {
    const input = new UserInput(app);
    for (const item of items) input.registerCallback(item);
    return input;
}

function upper() {
    const items = Object.fromEntries(ITEMS.map((n) => [n, new Item(n)]));
    const input = upperWith(...ITEMS.map((n) => items[n]));
    input.onLongHold = () => items.bright;
    return { input, items, hand: new Hand(input) };
}

function lower() {
    const hdg = new Item('hdg'), knob = new LowerKnob(hdg), seen = { full: 0, changed: 0, message: false };
    knob.onLongHold = () => { seen.full++; };
    knob.onChangeScreen = () => { seen.changed++; };
    knob.onHoldMessage = (shown) => { seen.message = shown; };
    return { hdg, knob, seen, hand: new Hand(knob) };
}

test('upper knob: it rests on the QNH, selected, and a turn there only moves the selection, in the order registered', () => {
    const { items, hand } = upper();
    assert.equal(items.qnh.state, 'selected');
    for (const name of [...ITEMS.slice(1), 'qnh']) {
        hand.turn(1);
        assert.deepEqual(ITEMS.filter((n) => items[n].state !== '-'), [name]);
        assert.equal(items[name].state, 'selected');
    }
    hand.turn(-1);
    assert.equal(items.alt.state, 'selected');
    assert.ok(ITEMS.every((n) => items[n].value === 0));
});

test('upper knob: a push always goes between selecting and changing the same item; 10 s goes back to the QNH', () => {
    const { items, hand } = upper();
    for (const name of ITEMS) {
        for (let i = 0; i < 2; i++) {
            assert.equal(items[name].state, 'selected', name);
            hand.push();
            assert.equal(items[name].state, 'edit', name);
            hand.turn(1);
            hand.push();
        }
        assert.equal(items[name].value, 2, name);
        hand.turn(1);
    }
    hand.turn(-1); hand.push(); hand.turn(1);
    hand.wait(9500);
    assert.equal(items.alt.state, 'edit');
    hand.wait(700);
    assert.deepEqual([items.alt.state, items.alt.value, items.qnh.state], ['-', 3, 'selected']);
    hand.push();
    hand.wait(10200);
    assert.equal(items.qnh.state, 'selected');
});

test('upper knob: a long press syncs the item being changed; past 3 s nothing; a 6 s hold changes the brightness', () => {
    const { items, hand } = upper();
    hand.push(); hand.push(1500);
    assert.deepEqual([items.qnh.synced, items.qnh.state], [1, 'edit']);
    items.qnh.canSyncNow = false;               // in the air
    hand.push(3500);
    assert.deepEqual([items.qnh.synced, items.qnh.state, items.qnh.syncFlashTarget.visible], [1, 'edit', true]);
    hand.push(6500);
    assert.deepEqual([items.qnh.synced, items.qnh.state, items.bright.state], [1, '-', 'edit']);
});

test('upper knob: an item that is not available is not in the list, and is left when it goes', () => {
    const items = ITEMS.map((n) => new Item(n)), input = new UserInput(app);
    let engine = false;
    items.forEach((item, i) => input.registerCallback(item, i === 1 ? () => engine : null));
    const hand = new Hand(input);
    hand.turn(1);
    assert.deepEqual([items[1].state, items[2].state], ['-', 'selected']);
    hand.turn(-1);
    assert.equal(items[0].state, 'selected');
    engine = true;
    hand.turn(1); hand.push(); hand.turn(2);
    assert.deepEqual([items[1].state, items[1].value], ['edit', 2]);
    engine = false;                             // the HSI is back
    hand.turn(1);
    assert.deepEqual([items[1].state, items[0].state], ['-', 'selected']);
    hand.turn(5);
    assert.deepEqual([items[0].state, items[1].value <= 3], ['selected', true]);
});

test('upper knob: a bad read, a reconnection or a dead knob never changes the QNH', () => {
    const { input, items, hand } = upper();
    hand.push(); hand.turn(2);
    hand.position += 60; hand.step();
    input.rebaseEncoder(); hand.position -= 15; hand.step();
    hand.ok = false; hand.position += 5; hand.step();
    assert.equal(items.qnh.state, 'selected');
    hand.ok = true; hand.position += 5; hand.step();
    hand.position = null; hand.step(); hand.position = 3; hand.step();
    assert.deepEqual([items.qnh.value, items.qnh.state], [2, 'selected']);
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
    return { qnh, flashing, hand: new Hand(upperWith(qnh)) };
}

test('29.92 of power-up: selected it still flashes; a push stops it, and walking away accepts it', async () => {
    const { qnh, flashing, hand } = await box();
    assert.equal(flashing(), true);
    hand.push();
    assert.deepEqual([flashing(), qnh.value, qnh.accepted], [false, 2992, false]);
    hand.wait(10100);
    assert.deepEqual([flashing(), qnh.value, qnh.accepted], [false, 2992, true]);
    qnh.setStatus(false, false, 0.6);       // the server has it
    assert.equal(qnh.accepted, false);
    assert.equal(flashing(), true);         // the server lost it (a restart): it flashes again
});

test('the QNH shows the value it will be set to while a long press is held; held past 3 s it is the old one again', async () => {
    const { qnh, hand } = await box();
    qnh.setStatus(false, false, 0);
    qnh.value = 3010;
    hand.push();
    qnh.syncTarget = 2925;
    hand.button = true;
    hand.wait(1200);
    assert.deepEqual([qnh.valueText.text, qnh.value], ['29.25', 3010]);
    qnh.syncTarget = 2926; hand.step();         // (it follows the GPS altitude)
    assert.equal(qnh.valueText.text, '29.26');
    qnh.syncTarget = null; hand.step();         // no GPS any more
    assert.equal(qnh.valueText.text, '30.10');
    qnh.syncTarget = 2925;
    hand.wait(2200);
    assert.deepEqual([qnh.valueText.text, qnh.value], ['30.10', 3010]);
    hand.button = false; hand.step();
    assert.equal(qnh.value, 3010);
    hand.push(1500);
    assert.deepEqual([qnh.valueText.text, qnh.value], ['29.25', 2925]);
});

test('29.92 of power-up: a push again accepts it', async () => {
    const { qnh, flashing, hand } = await box();
    flashing();
    hand.push(); hand.push();
    assert.deepEqual([qnh.changable, qnh.accepted, qnh.value], [false, true, 2992]);
    qnh.setStatus(false, false, 0);
    hand.push(); hand.turn(3);
    assert.deepEqual([qnh.value, qnh.accepted], [2995, false]);
});

test('lower knob, HSI: the first turn only highlights the heading bug, the next ones move it, and it goes out again', () => {
    const { hdg, hand } = lower();
    assert.equal(hdg.state, '-');
    hand.turn(1);
    assert.deepEqual([hdg.state, hdg.value], ['edit', 0]);
    hand.turn(3);
    assert.equal(hdg.value, 3);
    hand.wait(4100);
    assert.equal(hdg.state, '-');
    hand.push();
    assert.equal(hdg.state, '-');
    hand.push(1500);
    assert.deepEqual([hdg.synced, hdg.state], [1, 'edit']);
});

test('both knobs: the heading bug shows its new value only while a long press is held, not past 3 s', () => {
    const low = lower(), up = upper();
    up.hand.turn(2);
    up.hand.push();
    assert.equal(up.items.hdg.state, 'edit');
    for (const [hdg, hand] of [[low.hdg, low.hand], [up.items.hdg, up.hand]]) {
        hand.button = true;
        hand.wait(900);
        assert.ok(!hdg.syncShown);
        hand.wait(300);
        assert.deepEqual([hdg.syncShown, hdg.synced], [true, 0]);
        hand.button = false; hand.step();
        assert.deepEqual([hdg.syncShown, hdg.synced], [false, 1]);
        hand.button = true;
        hand.wait(3200);
        assert.equal(hdg.syncShown, false);
        hand.button = false; hand.step();
        assert.equal(hdg.synced, 1);
    }
});

test('lower knob: held 3 s, letting go does nothing; held 4 s, it changes the screen; held on to 6 s it is full brightness and does not', () => {
    const { hdg, seen, hand } = lower();
    for (const engine of [false, true]) {
        hand.knob.engineShown = engine;
        Object.assign(seen, { full: 0, changed: 0 });
        hand.button = true;
        hand.wait(3900);
        assert.deepEqual(seen, { full: 0, changed: 0, message: false });
        hand.button = false; hand.step();
        assert.deepEqual(seen, { full: 0, changed: 0, message: false });
        hand.button = true;
        hand.wait(4200);
        assert.deepEqual(seen, { full: 0, changed: 0, message: true });
        hand.button = false; hand.step();
        assert.deepEqual(seen, { full: 0, changed: 1, message: false });
        hand.push(6500);
        assert.deepEqual(seen, { full: 1, changed: 1, message: false });
    }
    assert.equal(hdg.synced, 0);
});

test('lower knob, engine page: turning and pushing leave the heading bug alone', () => {
    const { hdg, hand } = lower();
    hand.turn(2);
    hand.knob.engineShown = true;
    hand.step();
    assert.equal(hdg.state, '-');
    hand.turn(5); hand.push(); hand.push(1500);
    assert.deepEqual([hdg.state, hdg.value, hdg.synced, hdg.syncFlashTarget.visible], ['-', 1, 0, true]);
});

test('upper knob not answering: the lower one works its items, and changes nothing by the change of hands', () => {
    const { input, items, hand: top } = upper();
    const { hdg, knob, seen, hand } = lower();
    const step = () => { top.step(); knob.standIn = top.ok ? null : input; };
    top.push(); top.turn(2);                        // changing the QNH
    top.ok = false; step();
    hand.now = top.now;
    hand.turn(2);
    assert.deepEqual([items.qnh.value, items.qnh.state, items.hdg.state], [2, '-', 'selected']);
    hand.push(); hand.turn(4);
    assert.deepEqual([items.hdg.value, hdg.value], [4, 0]);
    hand.push(1500);
    assert.equal(items.hdg.synced, 1);
    hand.push(3500);
    assert.deepEqual([seen.changed, items.hdg.synced], [0, 1]);
    hand.push(4500);
    assert.equal(seen.changed, 1);
    hand.push(6500);
    assert.deepEqual([items.bright.state, seen.full], ['edit', 0]);
    hand.wait(10100);
    assert.equal(items.qnh.state, 'selected');
    hand.push();
    top.ok = true; step();                          // it answers again
    assert.equal(items.qnh.state, 'selected');
    hand.turn(3);
    assert.deepEqual([items.qnh.value, hdg.value], [2, 2]);
});

test('both knobs not answering: what was being changed is left', () => {
    const { input, items, hand: top } = upper();
    const { knob, hand } = lower();
    top.ok = false; top.step(); knob.standIn = input; hand.now = top.now;
    hand.turn(2); hand.push(); hand.turn(1);
    hand.ok = false; hand.position += 9;
    hand.wait(10200);
    assert.deepEqual([items.hdg.value, items.hdg.state, items.qnh.state], [1, '-', 'selected']);
});

test('the heading bug on both knobs: it follows the turns of either, never jumps, and is highlighted until both leave it', () => {
    const real = new Item('hdg'), shared = new SharedItem(real);
    const top = shared.handle(), low = shared.handle();
    top.callback(true, true, 100); top.callback(true, true, 103);
    assert.equal(real.value, 3);
    low.callback(true, true, -40);                  // the other knob, with its own count
    assert.equal(real.value, 3);
    low.callback(true, true, -42); top.callback(true, true, 104);
    assert.equal(real.value, 2);
    top.callback(false, false, 0);
    assert.deepEqual([real.value, real.state], [2, 'edit']);
    low.callback(true, true, -41); low.callback(false, false, 0);
    assert.deepEqual([real.value, real.state], [3, '-']);
    top.callback(true, true, 104);
    assert.equal(real.value, 3);
});

test('a push that is not heard of for 0.5 s is forgotten: no push, no sync, no change of screen, no full brightness', () => {
    for (const gap of [1000, 3500, 4500, 6500]) {
        for (const lost of ['null', 'dead']) {
            const a = upper(), b = lower();
            let full = 0;
            a.input.onLongHold = () => { full++; return a.items.bright; };
            for (const h of [a.hand, b.hand]) {
                h.button = true;
                h.wait(200);
                if (lost === 'null') h.button = null; else h.ok = false;
                h.wait(gap);
                h.ok = true;
                h.button = true;                // heard of again, and still held
                h.wait(gap);
                h.button = false;
                h.wait(100);
            }
            assert.deepEqual([a.items.qnh.state, a.items.qnh.synced, full], ['selected', 0, 0]);
            assert.deepEqual([b.hdg.state, b.hdg.synced, b.seen], ['-', 0, { full: 0, changed: 0, message: false }]);
            a.hand.push();                      // the next push is a push
            assert.equal(a.items.qnh.state, 'edit');
            b.hand.push(1500);
            assert.equal(b.hdg.synced, 1);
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
