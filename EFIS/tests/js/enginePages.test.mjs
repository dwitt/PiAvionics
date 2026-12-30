'use strict';
// Tests for support/enginePages.mjs: the engine's pages, the lower knob on them, and lean mode. From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { EnginePages, MAIN, CYLINDERS, TIMERS } from '../../support/enginePages.mjs';
import { LowerKnob } from '../../support/lowerKnob.mjs';
import { useUnits } from '../../support/units.mjs';

export const VERSION = '1.0.2';
useUnits({ temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' });
const SETTINGS = { lean_rise: 5, lean_drop: 8.5 };

// The real lower knob, turned and pushed by hand on the engine page
function bench(sent = true) {
    const resets = [];
    const pages = new EnginePages((name) => { resets.push(name); return sent; }, () => { b.acks++; });
    const knob = new LowerKnob({ callback() {}, canSync: () => true, sync: () => true });
    knob.enginePages = pages;
    knob.engineShown = true;
    const b = {
        pages, knob, resets, acks: 0, now: 1000, position: 0, button: false, ok: true,
        facts: { rdac: true, egt_c: [600, 600, 600, 600], egt_off: [false, false, false, false], worse_count: 0 },
        step(ms = 50) {
            b.now += ms;
            knob.processState(b.position, b.button, b.ok, b.now);
            pages.update(b.facts, SETTINGS, b.now);
        },
        wait(ms) { for (let t = 0; t < ms; t += 100) b.step(100); },
        turn(n) { b.position += n; b.step(); },
        push(ms = 100) { b.button = true; b.step(); b.wait(ms); b.button = false; b.step(); },
        egt(...values) { b.facts.egt_c = values; b.step(); },
        get view() { return pages.view(b.now); },
    };
    b.step();
    return b;
}

test('a turn goes round the three pages; left alone 30 s it goes back to the main page', () => {
    const b = bench();
    for (const page of [CYLINDERS, TIMERS, MAIN]) { b.turn(1); assert.equal(b.view.page, page); }
    b.turn(-1);
    assert.equal(b.view.page, TIMERS);
    b.wait(29500);
    assert.equal(b.view.page, TIMERS);
    b.wait(1000);
    assert.equal(b.view.page, MAIN);
});

test('timers: a push chooses, a turn goes to the next, 1 s held resets it; nothing is reset without choosing', () => {
    const b = bench();
    b.turn(2);
    b.push(1500);                           // nothing chosen: a push
    assert.deepEqual([b.view.chosen, b.resets.length], ['flight', 0]);
    b.turn(3);                              // one step however many clicks
    assert.equal(b.view.chosen, 'oil_change');
    b.turn(1);
    assert.equal(b.view.chosen, 'extremes');
    b.turn(1);
    assert.equal(b.view.chosen, 'flight');
    b.turn(-1); b.turn(-1);
    b.button = true; b.step(); b.wait(1200);
    assert.deepEqual([b.view.hint.text, b.resets.length], ['LET GO TO RESET', 0]);
    b.button = false; b.step();
    assert.deepEqual([b.resets, b.view.chosen, b.view.hint.text], [['oil_change'], null, 'OIL CHANGE RESET']);
    b.wait(3100);
    assert.equal(b.view.hint.text, 'PUSH: RESET A TIMER');
});

test('timers: held 3 s, a knob that stops answering, or 10 s alone reset nothing', () => {
    const b = bench();
    b.turn(2); b.push();
    b.push(3300);
    assert.deepEqual([b.resets.length, b.view.flashOff], [0, false]);
    b.push(4300);
    assert.deepEqual([b.resets.length, b.view.flashOff], [0, false]);
    b.button = true; b.step(); b.wait(1200);
    b.ok = false; b.step(); b.ok = true; b.button = false; b.step();
    assert.equal(b.resets.length, 0);
    assert.equal(b.view.chosen, 'flight');
    b.wait(10100);
    assert.equal(b.view.chosen, null);
});

test('timers: a reset that could not be sent says so', () => {
    const b = bench(false);
    b.turn(2); b.push(); b.push(1200);
    assert.equal(b.view.hint.text, 'NOT RESET');
});

test('lean mode: the order they peak in, and how far each is below its peak', () => {
    const b = bench();
    b.turn(1);
    assert.equal(b.view.lean, null);
    b.push();
    assert.equal(b.view.lean.status, 'PEAKED 0 OF 4');
    b.egt(590, 590, 590, 590);              // a fall without a rise first is no peak
    b.egt(620, 604, 620, 620);
    b.egt(620, 595, 612, 611.5);            // 2 rose too little, 3 fell too little
    assert.deepEqual(b.view.lean.falls, [null, null, null, '-8']);
    assert.equal(b.view.lean.first, 3);
    b.egt(611, 630, 611, 640);
    assert.equal(b.view.lean.status, 'PEAKED 3 OF 4');
    assert.equal(b.view.lean.falls[3], '+0');       // hotter than its peak was: that is its peak now
    assert.equal(b.view.lean.last, -1);
    b.egt(600, 610, 600, 600);
    assert.deepEqual([b.view.lean.all, b.view.lean.first, b.view.lean.last, b.view.lean.lastFall], [true, 3, 1, '-20']);
    b.push(1200);                           // start again
    assert.equal(b.view.lean.status, 'PEAKED 0 OF 4');
    b.push();
    assert.equal(b.view.lean, null);
});

test('lean mode: a missing value is no fall, a probe that is off does not count, and the page stays', () => {
    const b = bench();
    b.facts.egt_off = [false, false, false, true];
    b.facts.egt_c = [600, 600, 600, null];
    b.turn(1); b.push();
    b.egt(620, 620, 620, null);
    b.egt(null, 600, 620, null);
    assert.deepEqual([b.view.lean.status, b.view.lean.falls[0]], ['PEAKED 1 OF 3', null]);
    b.wait(40000);
    assert.equal(b.view.page, CYLINDERS);
    b.knob.engineShown = false;             // the HSI: lean mode goes on
    b.egt(600, 600, 600, null);
    assert.equal(b.view.lean.all, true);
});

test('a new alert goes to the main page, but not the alerts there at the start or a server that started again', () => {
    const b = bench();
    b.turn(2); b.push();
    b.facts.worse_count = 1; b.step();
    assert.deepEqual([b.view.page, b.view.chosen, b.view.hint], [MAIN, null, null]);
    b.turn(1);
    b.facts.worse_count = 0; b.step();
    assert.equal(b.view.page, CYLINDERS);
    b.facts.worse_count = 1; b.step();
    assert.equal(b.view.page, MAIN);
    const c = new EnginePages();
    c.turn(1); c.lastActivity = 1;
    c.update({ ...b.facts, worse_count: 5 }, SETTINGS, 2);
    assert.equal(c.page, CYLINDERS);
});

test('a touch on the dots shows the next page; while the lower knob stands in for the upper one it does nothing here', () => {
    const b = bench();
    b.pages.touchDots(b.now);
    assert.equal(b.view.page, CYLINDERS);
    b.knob.standIn = { handle() {} };
    b.turn(1); b.push();
    assert.deepEqual([b.view.page, b.view.lean], [CYLINDERS, null]);
});

test('a push acknowledges a flashing alarm before anything else the page does', () => {
    const b = bench();
    b.turn(1);
    b.facts.unacknowledged = true;
    b.step();
    b.push();
    assert.deepEqual([b.acks, b.view.lean, b.view.list], [1, null, false]);
    b.facts.unacknowledged = false;
    b.step();
    b.push();
    assert.ok(b.view.lean);
    assert.equal(b.acks, 1);
});

test('more alerts than fit: a push on the main page shows them all, a turn or a push only closes that, or 5 s', () => {
    const b = bench();
    b.pages.alertCount = 5;
    b.facts.unacknowledged = true;
    b.step();
    b.push();
    assert.deepEqual([b.acks, b.view.list], [1, true]);
    b.facts.unacknowledged = false;
    b.turn(1);
    assert.deepEqual([b.view.page, b.view.list], [MAIN, false]);
    b.push();                               // nothing flashing: only the list
    assert.deepEqual([b.acks, b.view.list], [1, true]);
    b.push();
    assert.equal(b.view.list, false);
    b.push();
    b.wait(4500);
    assert.equal(b.view.list, true);
    b.wait(1000);
    assert.equal(b.view.list, false);
    b.push();
    b.facts.worse_count++;                  // a new alert closes it
    b.step();
    assert.equal(b.view.list, false);
    b.pages.alertCount = 4;
    b.push();
    assert.equal(b.view.list, false);
});

test('a touch on the annunciations does the same from any page, and no lean mode', () => {
    const b = bench();
    b.turn(1);
    b.pages.alertCount = 2;
    b.pages.touchAlerts(b.now);
    assert.deepEqual([b.acks, b.view.page, b.view.lean], [0, CYLINDERS, null]);
    b.facts.unacknowledged = true;
    b.step();
    b.pages.touchAlerts(b.now);
    assert.deepEqual([b.acks, b.view.page], [1, CYLINDERS]);
    b.pages.alertCount = 7;
    b.pages.touchAlerts(b.now);
    assert.deepEqual([b.acks, b.view.page, b.view.list], [2, MAIN, true]);
    b.pages.touchAlerts(b.now);
    assert.deepEqual([b.acks, b.view.list], [2, false]);
});
