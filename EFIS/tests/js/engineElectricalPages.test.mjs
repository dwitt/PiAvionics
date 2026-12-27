'use strict';
// Tests for support/engineElectricalPages.mjs, and for what airspeedLimitsPanel.mjs does with its pages (no browser
// needed: the panel's drawing is left out). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';
import { electricalProblem, mapScale, matchProblem, VOLTS, ALTERNATOR, AMPS, AMPS_SENSOR, MANIFOLD } from '../../support/engineElectricalPages.mjs';

export const VERSION = '1.0.2';

// the built-in settings (aircraft_settings.py)
const E = { volts_low_alarm: 11, volts_low_caution: 12, volts_high_caution: 14.8, volts_high_alarm: 15.5, volts_correction: 0,
            alternator_below: 13, alternator_rpm: 1500, amps_low_alarm: null, amps_low_caution: null, amps_high_caution: null,
            amps_high_alarm: null, amps_zero: null, amps_scale: null, amps_direction: 'normal', map_high_caution: null, map_high_alarm: null,
            map_gauge_bottom: 10, map_gauge_top: 32, map_correction: 0 };
const NOW = { rdac: true, running: false, rpm: 0, volts: 12.13, volts_measured: 12.13, amps: null, amps_raw: 2046.4, map_inhg: 29.23,
              map_measured_inhg: 29.231, outside_inhg: 29.302 };

// the panel without a browser
globalThis.window = { addEventListener: () => {} };
registerHooks({
    resolve: (name, context, next) => name === './pixi.mjs' ? { url: 'data:text/javascript,export class Container{};export class Graphics{};export class TextStyle{};export class Text{};export class CanvasTextMetrics{}', shortCircuit: true } : next(name, context),
});
const { AirspeedLimitsPanel } = await import('../../support/airspeedLimitsPanel.mjs');
function open(page, engine = NOW, settings = E) {
    const sent = [];
    const panel = new AirspeedLimitsPanel({}, (command) => sent.push(command), page);
    panel.render = () => {};
    panel.show(settings);
    panel.sent = sent;
    panel.engine = engine;
    return panel;
}
const type = (panel, keys) => [...keys].forEach((k) => k === '-' ? panel.sign() : panel.digit(k));

test('a limit in volts', () => {
    const p = open(VOLTS);
    assert.deepEqual(p.fields.map((f) => p.lineText(f)), ['15.5', '14.8', '12.0', '11.0', '12.1']);
    assert.equal(p.changes().length, 0);
    p.select(3);
    type(p, '11.3');
    assert.equal(p.problem(), null);
    p.save();
    assert.deepEqual(p.sent[0].aircraft_settings, { group: 'electrical', speeds: { ...E, volts_low_alarm: 11.3 } });
});

test('what a meter says, in volts: the correction is from the reading when it was typed', () => {
    const p = open(VOLTS);
    p.select(4);
    type(p, '12.4');
    p.engine = { ...NOW, volts_measured: 12.6 };
    assert.equal(p.numbers().volts_correction, 0.3);
    assert.equal(p.problem(), null);
    type(p, '0');                       // 12.40
    assert.equal(p.numbers().volts_correction, -0.2);
    for (let i = 0; i < 5; i++) p.deleteDigit();
    assert.equal(p.changes().length, 0);            // the reading again
    type(p, '14');
    assert.equal(p.problem(), 'The meter must be within 1 V of 12.6');
    const q = open(VOLTS, { rdac: false });
    q.select(4);
    assert.equal(q.lineText(q.fields[4]), '--.-');
    type(q, '12');
    assert.equal(q.problem(), 'No volts are read now');
});

test('amps limits below zero', () => {
    const p = open(AMPS);
    p.select(3);
    type(p, '-10');
    assert.equal(p.values.amps_low_alarm, '-10');
    p.sign();
    assert.equal(p.values.amps_low_alarm, '10');
    p.sign();
    p.select(3);
    p.sign();                           // a number that is there: the sign goes, and typing over it keeps what the sign says
    assert.equal(p.values.amps_low_alarm, '10');
    p.sign();
    type(p, '12');
    assert.equal(p.numbers().amps_low_alarm, -12);
    p.select(2);
    type(p, '-20');
    assert.equal(p.problem(), 'Low caution must be above low alarm');
    type(p, '-');
    assert.equal(p.problem(), null);
    p.select(0);
    type(p, '-');
    assert.match(p.problem(), /Amps high alarm must be/);
});

test('the current sensor: zero, then a meter', () => {
    const p = open(AMPS_SENSOR);
    assert.deepEqual(p.fields.map((f) => p.lineText(f)), ['Not set', 'Zero first', 'Normal']);
    p.select(1);
    type(p, '6.4');
    assert.equal(p.problem(), 'Set the zero first');
    const q = open(AMPS_SENSOR);
    q.tap(0);
    assert.equal(q.numbers().amps_zero, 2046);
    assert.equal(q.problem(), null);
    q.select(1);
    assert.equal(q.lineText(q.fields[1]), '--.-');
    type(q, '6.4');
    assert.equal(q.problem(), 'Not enough current: switch on a load');
    q.engine = { ...NOW, amps_raw: 1636 };          // either way round
    type(q, '0');
    assert.equal(q.problem(), null);
    assert.equal(q.numbers().amps_scale, 15.61);
    type(q, '0');
    q.tap(2);
    assert.equal(q.numbers().amps_direction, 'reversed');
    const r = open(AMPS_SENSOR, { ...NOW, amps_raw: null });
    r.tap(0);
    assert.equal(r.changes().length, 0);
    assert.equal(r.fields[0].note(r.engine), 'No current sensor');
});

test('the manifold pressure matched to the outside air', () => {
    const p = open(MANIFOLD);
    assert.equal(p.lineText(p.fields[4]), '29.30');
    p.tap(4);
    assert.equal(p.numbers().map_correction, 0.07);
    assert.deepEqual(p.changes().map((f) => f.longLabel), ['MAP correction']);
    assert.equal(p.problem(), null);
    assert.match(MANIFOLD.reading(p.values, NOW), /29\.30 in/);
    p.select(5);
    type(p, '-0.12');
    assert.equal(p.numbers().map_correction, -0.12);
    for (const [change, why] of [[{ running: true }, 'Stop the engine first'], [{ outside_inhg: null }, 'No AIR module'], [{ outside_inhg: 27 }, 'Too far apart: check the sensor'], [{ rdac: false }, 'No engine data']]) {
        const q = open(MANIFOLD, { ...NOW, ...change });
        q.tap(4);
        assert.equal(q.changes().length, 0);
        assert.equal(matchProblem(q.engine), why);
    }
});

test('what cannot be saved', () => {
    assert.equal(electricalProblem(E), null);
    assert.equal(electricalProblem({ ...E, volts_low_caution: null, volts_low_alarm: 15 }), 'High caution must be above low alarm');
    assert.equal(electricalProblem({ ...E, alternator_below: 14.8 }), 'It must be below the high limits, 14.8');
    assert.equal(electricalProblem({ ...E, map_high_alarm: 30, map_high_caution: 30 }), 'High alarm must be above high caution');
    assert.equal(electricalProblem({ ...E, map_gauge_top: 19 }), 'The gauge must cover 10 in or more');
    const p = open(ALTERNATOR);
    p.off();
    assert.equal(p.numbers().alternator_below, null);
});

test('the manifold pressure gauge', () => {
    assert.deepEqual(mapScale(E), { low: 10, high: 32, redLine: null, tickEvery: 2, labelEvery: 10, labelDivisor: 1, bands: [] });
    const s = mapScale({ ...E, map_high_caution: 30, map_high_alarm: 40, map_gauge_top: 60 });
    assert.deepEqual([s.redLine, s.tickEvery, s.bands.map((b) => b.slice(0, 2))], [40, 5, [[30, 40]]]);
});

test('the note of the chosen line follows the reading', () => {
    const p = open(AMPS_SENSOR, { rdac: false });
    let drawn = 0;
    p.render = () => drawn++;
    const update = (engine) => p.update(0, 0, null, E, null, engine);
    update({ ...NOW, amps_raw: null });
    assert.equal(p.note, 'No current sensor');
    update(NOW);
    assert.match(p.note, /^Take the sensor off/);
    update(NOW);
    assert.equal(drawn, 2);
});

test('the meter line keeps the reading it was typed against, and shows the number as it was typed', () => {
    const p = open(VOLTS);
    p.select(4);
    type(p, '12.4');
    p.engine = { ...NOW, volts_measured: 12.6 };
    p.select(3);
    type(p, '11.3');                    // another line: the correction stays
    assert.equal(p.numbers().volts_correction, 0.3);
    assert.equal(p.lineText(p.fields[4]), '12.4');
    const a = open(AMPS_SENSOR, { ...NOW, amps_raw: 2100 }, { ...E, amps_zero: 2046, amps_scale: 90 });
    const meter = a.fields.findIndex((f) => f.meter);
    a.select(meter);
    type(a, '5.2');
    a.select(0);
    assert.equal(a.lineText(a.fields[meter]), '5.2');
});
