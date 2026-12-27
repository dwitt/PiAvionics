'use strict';
// Tests for support/engineCylinderPages.mjs, and for what airspeedLimitsPanel.mjs does with its pages (no browser
// needed: the panel's drawing is left out). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';
import { cylindersProblem, cylinderScales, CYLINDER_LIMITS, EGT_PROBES, CHT_PROBES, LEAN_MODE } from '../../support/engineCylinderPages.mjs';
import { useUnits, tempFrom, tempTo } from '../../support/units.mjs';

export const VERSION = '1.0.2';
useUnits({ temperature: 'F', oil_pressure: 'psi', manifold_pressure: 'inHg' });       // these tests are in F (units.test.mjs has the others)

// the built-in settings (aircraft_settings.py)
const C = { egt_high_caution: null, egt_high_alarm: 760, cht_high_caution: 215.5, cht_high_alarm: 232,
            egt_tc_1: 1, egt_tc_2: 2, egt_tc_3: 3, egt_tc_4: 4, cht_probes: 'two_per_head',
            cht_tc_1: 5, cht_tc_2: 6, cht_tc_3: 7, cht_tc_4: 8, cht_type: 'K', lean_rise: 5, lean_drop: 8.5 };

// the panel without a browser
globalThis.window = { addEventListener: () => {} };
registerHooks({
    resolve: (name, context, next) => name === './pixi.mjs' ? { url: 'data:text/javascript,export class Container{};export class Graphics{};export class TextStyle{};export class Text{};export class CanvasTextMetrics{}', shortCircuit: true } : next(name, context),
});
const { AirspeedLimitsPanel } = await import('../../support/airspeedLimitsPanel.mjs');
function open(page, settings = C) {
    const sent = [];
    const panel = new AirspeedLimitsPanel({}, (command) => sent.push(command), page);
    panel.render = () => {};
    panel.show(settings);
    panel.sent = sent;
    return panel;
}

test('every whole degree F of a limit and of lean mode comes back the same', () => {
    for (let v = 0; v <= 1800; v++) assert.equal(tempFrom(tempTo(v)), v);
    assert.deepEqual([1400, 420, 450].map(tempTo), [C.egt_high_alarm, C.cht_high_caution, C.cht_high_alarm]);
    const [rise, drop] = LEAN_MODE.fields;
    for (let v = 5; v <= 30; v++) assert.equal(rise.from(rise.to(v)), v);
    assert.deepEqual([rise.to(9), drop.to(15), rise.to(5), rise.to(30)], [5, 8.5, 3, 16.5]);
});

test('what cannot be saved', () => {
    assert.equal(cylindersProblem(C), null);
    assert.equal(cylindersProblem({ ...C, cht_high_caution: 232 }), 'CHT high alarm must be above high caution');
    assert.equal(cylindersProblem({ ...C, egt_high_caution: 770 }), 'EGT high alarm must be above high caution');
    assert.equal(cylindersProblem({ ...C, egt_high_caution: 770, egt_high_alarm: null }), null);
});

test('the scales of the bars', () => {
    assert.deepEqual(cylinderScales(C), { egt: { low: 700, red: 1400, alarm: true, caution: null }, cht: { low: 100, red: 450, alarm: true, caution: 420 } });
    assert.deepEqual(cylinderScales({ ...C, egt_high_alarm: null, egt_high_caution: tempTo(1500) }).egt, { low: 700, red: 1500, alarm: false, caution: 1500 });
    assert.deepEqual(cylinderScales({ ...C, cht_high_alarm: null, cht_high_caution: null }).cht, { low: 100, red: 450, alarm: false, caution: null });
    assert.equal(cylinderScales({ ...C, egt_high_alarm: tempTo(600) }).egt.low, 500);
});

test('a probe given an input that another has: they trade places, also when the other is on the other page', () => {
    const p = open(EGT_PROBES);
    p.digit('3');
    assert.deepEqual([p.values.egt_tc_1, p.values.egt_tc_3], ['3', '1']);
    assert.equal(p.tradeText(), 'TC 3 is on EGT 3: they trade places');
    p.digit('5');                       // typed again on the same line: only the last one counts
    assert.deepEqual([p.values.egt_tc_1, p.values.egt_tc_3, p.values.cht_tc_1], ['5', '3', '1']);
    assert.equal(p.tradeText(), 'TC 5 is on CHT 1: they trade places');
    assert.deepEqual(p.changes().map((f) => f.longLabel), ['EGT 1', 'CHT 1']);
    p.save();
    assert.deepEqual(p.sent[0].aircraft_settings, { group: 'cylinders', speeds: { ...C, egt_tc_1: 5, cht_tc_1: 1 } });
    const q = open(EGT_PROBES);
    q.digit('3');
    q.off();                            // OFF is not a trade
    assert.deepEqual([q.values.egt_tc_1, q.values.egt_tc_3], ['OFF', '3']);
    q.select(1);
    q.digit('1');                       // free now
    assert.equal(q.tradeText(), null);
    q.select(0);
    q.digit('3');
    assert.equal(q.tradeText(), 'TC 3 is on EGT 3, which goes off');
    assert.equal(q.numbers().egt_tc_3, null);
    for (const key of ['0', '9', 'Del', '.']) assert.ok(!q.keyFits(key), key);
});

test('one CHT probe on each head: two lines, and a trade with one that is not used is not mentioned', () => {
    const p = open(CHT_PROBES);
    assert.equal(p.fields.length, 6);
    p.tap(0);
    assert.deepEqual(p.fields.map((f) => f.longLabel), ['CHT probes', 'CHT', 'CHT left', 'CHT right']);
    p.select(2);
    p.digit('7');                       // CHT 3's
    assert.equal(p.tradeText(), null);
    assert.deepEqual(p.changes().map((f) => f.longLabel), ['CHT probes', 'CHT left']);
    assert.equal(p.numbers().cht_tc_3, 5);
    assert.equal(p.problem(), null);
    p.tap(0);
    assert.equal(p.fields.length, 6);
});

test('what the probes read now', () => {
    const engine = { rdac: true, tc_c: [699, null, 700, 701, 179, 180, 181, 182], tc_j_c: [0, 0, 0, 0, 143, 144, 145, 146],
                     egt_c: [699, null, 700, 701], cht_c: [179, 180, null, null], cht_heads: true };
    const [one, two] = EGT_PROBES.fields;
    assert.equal(one.now(1, C, engine), '1290 F');
    assert.equal(two.now(2, C, engine), '--- F');
    assert.equal(one.now(null, C, engine), '');
    assert.equal(one.now(1, C, undefined), '--- F');
    const cht = CHT_PROBES.fieldsFor(C)[2];
    assert.equal(cht.now(5, C, engine), '354 F');
    assert.equal(cht.now(5, { ...C, cht_type: 'J' }, engine), '289 F');
    assert.equal(CYLINDER_LIMITS.reading({}, engine), 'Hottest now:   EGT 4  1294     CHT R  356');
    assert.equal(CYLINDER_LIMITS.reading({}, undefined), 'Hottest now:   EGT ---     CHT ---');
});
