'use strict';
// Tests for support/units.mjs, engineTimesPages.mjs and engineFuelPage.mjs, and for the engine pages in the other units
// (no browser needed: the panel's drawing is left out). From the EFIS directory:
//     node --test tests/js
import { test, beforeEach } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';
import { useUnits, tempFrom, tempTo, riseFrom, riseTo, oilPFrom, oilPTo, oilPText, mapFrom, mapTo, mapText, directionText } from '../../support/units.mjs';
import { oilPScale, oilTScale, OIL_PRESSURE, OIL_P_SENDER, OIL_TEMPERATURE, OIL_T_POINTS } from '../../support/engineOilPages.mjs';
import { cylinderScales, CYLINDER_LIMITS, LEAN_MODE } from '../../support/engineCylinderPages.mjs';
import { mapScale, MANIFOLD } from '../../support/engineElectricalPages.mjs';
import { engineView } from '../../support/engineView.mjs';
import { TIMES, ENGINE_HOURS, hoursSetting, UNITS, CLOCK, localTime, hasLocalTime } from '../../support/engineTimesPages.mjs';
import { FUEL, fuelText } from '../../support/engineFuelPage.mjs';

export const VERSION = '1.0.2';

const OTHER = { temperature: 'C', oil_pressure: 'bar', manifold_pressure: 'hPa' };
beforeEach(() => useUnits(OTHER));

// the built-in settings (aircraft_settings.py)
const P = { low_alarm: 0.69, low_caution: 1.38, high_caution: null, high_alarm: null, gauge_bottom: 0, gauge_top: 5.52, sender: 'vdo_5' };
const T = { high_caution: 110, high_alarm: 115.5, takeoff_below: 26.5, running_below: 71, gauge_bottom: 38, gauge_top: 126.5,
            takeoff_rpm: 2500, running_minutes: 10, sender: 'vdo_150' };
const C = { egt_high_caution: null, egt_high_alarm: 760, cht_high_caution: 215.5, cht_high_alarm: 232,
            egt_tc_1: 1, egt_tc_2: 2, egt_tc_3: 3, egt_tc_4: 4, cht_probes: 'two_per_head',
            cht_tc_1: 5, cht_tc_2: 6, cht_tc_3: 7, cht_tc_4: 8, cht_type: 'K', lean_rise: 5, lean_drop: 8.5 };
const E = { volts_low_alarm: 11, volts_low_caution: 12, volts_high_caution: 14.8, volts_high_alarm: 15.5, volts_correction: 0,
            alternator_below: 13, alternator_rpm: 1500, amps_low_alarm: null, amps_low_caution: null, amps_high_caution: null,
            amps_high_alarm: null, amps_zero: null, amps_scale: null, amps_direction: 'normal', map_high_caution: null, map_high_alarm: null,
            map_gauge_bottom: 10, map_gauge_top: 32, map_correction: 0 };
const F = { level_input: null, tank: 16, number_empty: null, number_full: null, flow_pulses: null };
const NOW = { rdac: true, running: false, rpm: 0, map_measured_inhg: 29.231, outside_inhg: 29.302, hours: 86.44, oil_change_in: 13.6,
              fuel_gal: 9.24, fuel_gph: 3.68, fuel_numbers: [2210.4, null] };

globalThis.window = { addEventListener: () => {} };
registerHooks({
    resolve: (name, context, next) => name === './pixi.mjs' ? { url: 'data:text/javascript,export class Container{};export class Graphics{};export class TextStyle{};export class Text{};export class CanvasTextMetrics{}', shortCircuit: true } : next(name, context),
});
const { AirspeedLimitsPanel } = await import('../../support/airspeedLimitsPanel.mjs');
function open(page, settings, engine = NOW) {
    const sent = [];
    const panel = new AirspeedLimitsPanel({}, (command) => sent.push(command), page);
    panel.render = () => {};
    panel.show(settings);
    panel.sent = sent;
    panel.engine = engine;
    return panel;
}
const type = (panel, keys) => [...keys].forEach((k) => k === '-' ? panel.sign() : panel.digit(k));
const lines = (p) => p.fields.map((f) => p.lineText(f));

test('every number that can be typed comes back the same', () => {
    for (let c = -18; c <= 982; c++) assert.equal(tempFrom(tempTo(c)), c);
    for (let c = 3; c <= 16; c++) assert.equal(riseFrom(riseTo(c)), c);
    for (let i = 0; i <= 103; i++) assert.equal(oilPFrom(oilPTo(i / 10)), i / 10);
    for (let hpa = 0; hpa <= 2370; hpa++) {         // in steps of 1 inHg a limit goes to the nearest, and stays there
        const kept = mapTo(hpa, 1);
        assert.equal(mapTo(mapFrom(kept), 1), kept);
        assert.ok(Math.abs(mapFrom(kept) - hpa) <= 17.5);
    }
    useUnits({ temperature: 'F', oil_pressure: 'psi', manifold_pressure: 'inHg' });
    for (let f = 0; f <= 1800; f++) assert.equal(tempFrom(tempTo(f)), f);
    for (let f = 5; f <= 30; f++) assert.equal(riseFrom(riseTo(f)), f);
    for (let p = 0; p <= 150; p++) assert.equal(oilPFrom(oilPTo(p)), p);
    assert.equal(mapTo(29.5, 0.5), 29.5);
});

test('without settings from the server: C, psi and inHg', () => {
    useUnits(undefined);
    assert.deepEqual([tempFrom(91.1), oilPText(3.03), mapText(29.24)], [91, '44', '29.2']);
    useUnits(OTHER);
    assert.deepEqual([tempFrom(91.1), oilPText(3.03), mapText(29.24)], [91, '3.0', '990']);
});

test('the gauges in C, bar and hPa', () => {
    const s = oilPScale(P);
    assert.deepEqual([s.low, s.high, s.bands.map((b) => b.slice(0, 2))], [0, 5.5, [[0, 0.7], [0.7, 1.4], [1.4, 5.5]]]);
    const t = oilTScale(T);
    assert.deepEqual([t.low, t.high, t.bands.map((b) => b.slice(0, 2))], [38, 127, [[71, 110], [110, 116], [116, 127]]]);
    assert.deepEqual(cylinderScales(C), { egt: { low: 371, red: 760, alarm: true, caution: null }, cht: { low: 38, red: 232, alarm: true, caution: 216 } });
    const m = mapScale({ ...E, map_high_alarm: 30 });
    assert.deepEqual([m.low, m.high, m.redLine, m.tickEvery, m.labelEvery], [339, 1084, 1016, 100, 500]);
});

test('the pages of limits: titles, ranges and what is kept', () => {
    assert.equal(OIL_PRESSURE.title(), 'Oil Pressure (bar)');
    assert.equal(OIL_TEMPERATURE.title(), 'Oil Temperature (C)');
    assert.equal(CYLINDER_LIMITS.title(), 'Cylinder Limits (C)');
    assert.equal(MANIFOLD.title(), 'Manifold Pressure (hPa)');
    const p = open(OIL_PRESSURE, P);
    const low = p.fields.findIndex((f) => f.name === 'low_alarm');
    assert.equal(p.lineText(p.fields[low]), '0.7');
    p.select(low);
    type(p, '0.9');
    assert.equal(p.problem(), null);
    p.save();
    assert.deepEqual(p.sent[0].aircraft_settings.speeds, { ...P, low_alarm: 0.9 });      // the others exactly as they were
    const t = open(OIL_TEMPERATURE, T);
    t.select(t.fields.findIndex((f) => f.name === 'high_alarm'));
    type(t, '177');
    assert.match(t.problem(), /must be -18 to 176/);
    const q = open(OIL_P_SENDER, P);
    assert.deepEqual(lines(q).slice(1), ['5.5', '0.0']);
    assert.ok(lines(open(LEAN_MODE, C)).every((l) => / C$/.test(l)));
    assert.ok(OIL_T_POINTS.fields.some((f) => f.suffix === ' C'));
});

test('a kept limit just over the highest whole C is shown as the highest, and stays as it is kept', () => {
    const topF = (f) => Math.round((f - 32) / 0.9) / 2;
    const cases = [[OIL_TEMPERATURE, T, 'high_alarm', topF(350), '176'], [CYLINDER_LIMITS, C, 'cht_high_alarm', topF(600), '315'],
                   [LEAN_MODE, C, 'lean_drop', Math.round(30 / 0.9) / 2, '16 C']];
    for (const [page, settings, name, kept, shown] of cases) {
        const s = { ...settings, [name]: kept }, p = open(page, s);
        assert.equal(p.lineText(p.fields.find((f) => f.name === name)), shown);
        assert.equal(p.problem(), null);
        assert.equal(p.numbers()[name], kept);
        useUnits({ ...OTHER, temperature: 'F' });
        assert.match(open(page, s).lineText(p.fields.find((f) => f.name === name)), /^(350|600|30 F)$/);
        useUnits(OTHER);
    }
});

test('north is 360', () => {
    assert.deepEqual([0, 0.4, 0.5, 359.4, 359.5, 359.9, 360, 90, -10].map(directionText),
        ['360', '360', '001', '359', '360', '360', '360', '090', '350']);
});

test('the manifold pressure page in hPa', () => {
    const p = open(MANIFOLD, E);
    p.tap(p.fields.findIndex((f) => f.tap));
    assert.equal(p.numbers().map_correction, 0.07);
    assert.equal(p.problem(), null);
    assert.match(MANIFOLD.reading(p.values, NOW), /992\.\d hPa/);
    const q = open(MANIFOLD, E);
    assert.equal(q.changes().length, 0);
    assert.equal(q.problem(), null);
});

test('the engine page in C, bar and hPa', () => {
    const facts = { rdac: true, rpm: 3200, map_inhg: 29.24, oil_p_bar: 3.03, oil_t_c: 91.1, volts: 14.0, amps: null,
        egt_c: [699, 717, 710, 688], cht_c: [179, 193, 176, 184], max_egt_c: [705, 724, 714, 693], max_cht_c: [183, 195, 177, 186],
        failed: { oil_p: false, oil_t: false, egt: [false, false, false, false], cht: [false, false, false, false] },
        levels: { rpm: 0, oil_p: 0, oil_t: 0, volts: 0, egt: [0, 0, 0, 0], cht: [0, 0, 0, 0] }, running: true, running_s: 60, fuel_gal: 9.24, fuel_gph: null };
    const v = engineView(facts, 22, { fuel: { ...F, level_input: 1, flow_pulses: 68000 } });
    assert.deepEqual([v.map, v.mapText, v.mapUnit, v.oilP, v.oilPText, v.oilPUnit, v.oilT, v.tempUnit], [990.2, '990', '', 3, '3.0', 'BAR', 91, '°C']);
    assert.deepEqual(v.egt, [699, 717, 710, 688]);
    assert.equal(v.fuel, 'FUEL 9.2 GAL      --- GAL/H');
    assert.equal(engineView(facts, 22, { fuel: F }).fuel, null);
    assert.equal(engineView(facts, 22).fuel, null);
});

test('new units while a page is open: it starts again in them', () => {
    const p = open(OIL_TEMPERATURE, T);
    type(p, '99');
    useUnits({ ...OTHER, temperature: 'F' });
    p.update(0, 0, null, T, null, NOW);
    assert.equal(p.changes().length, 0);
    assert.ok(lines(p).includes('230'));
});

test('the times, and the engine hours typed', () => {
    const p = open(TIMES, { count_above: 500, oil_change_every: 25 });
    assert.deepEqual(lines(p), ['500 RPM', '25 h']);
    assert.equal(TIMES.reading({}, NOW), 'Engine hours now:   86.4     Oil change in 13.6 h');
    assert.match(TIMES.reading({}, { ...NOW, oil_change_in: -1.44 }), /1\.4 h late$/);
    type(p, '725');
    assert.match(p.problem(), /steps of 50/);
    const h = open(ENGINE_HOURS, hoursSetting(NOW));
    assert.deepEqual(lines(h), ['86.4']);
    h.update(0, 0, null, undefined, undefined, { ...NOW, hours: 86.5 });     // they go on: the page stays
    type(h, '312.4');
    assert.equal(h.values.hours, '312.4');
    assert.equal(h.problem(), null);
    h.save();
    assert.deepEqual(h.sent[0].aircraft_settings, { group: 'engine_hours', speeds: { hours: 312.4 } });
    const q = open(ENGINE_HOURS, hoursSetting(NOW));
    type(q, '6501');
    assert.match(q.problem(), /0 to 6500/);
    assert.equal(hoursSetting(undefined), null);
});

test('the units page', () => {
    const p = open(UNITS, { temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' });
    assert.deepEqual(lines(p), ['C', 'psi', 'in Hg']);
    p.tap(0);
    p.save();
    assert.deepEqual(p.sent[0].aircraft_settings.speeds, { temperature: 'F', oil_pressure: 'psi', manifold_pressure: 'inHg' });
});

test('the local time, and the clock set in the air', () => {
    const at = (h, m, o, d = 'off') => localTime({ hour: h, minute: m }, { utc_offset: o, daylight_saving: d });
    assert.deepEqual(at(2, 10, -5), { hour: 21, minute: 10 });
    assert.deepEqual(at(2, 10, -5, 'on'), { hour: 22, minute: 10 });
    assert.deepEqual(at(20, 40, 9.5), { hour: 6, minute: 10 });
    assert.deepEqual(at(0, 0, -3.5), { hour: 20, minute: 30 });
    assert.equal(localTime({ hour: null, minute: null }, { utc_offset: 1 }), null);
    assert.ok(!hasLocalTime({ utc_offset: 0, daylight_saving: 'off' }));
    assert.ok(!hasLocalTime(undefined));
    const settings = { utc_offset: 0, daylight_saving: 'off' };
    const p = open(CLOCK, settings);
    p.update(100, 100, null, settings, null, NOW, { hour: 14, minute: 27 });
    assert.deepEqual(lines(p), ['+0:00', 'Off']);
    type(p, '-3.5');
    assert.deepEqual(lines(p)[0], '-3:30');
    assert.equal(CLOCK.reading(p.values, NOW, { hour: 14, minute: 27 }), 'Local 10:57     UTC 14:27');
    p.tap(1);
    assert.ok(p.canSave());
    assert.equal(p.numbers().utc_offset, -3.5);
    p.select(0);
    type(p, '15');
    assert.match(p.problem(), /-12 to 14/);
    const other = open(UNITS, { temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' });
    other.update(100, 100, null, { temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' }, null, NOW, null);
    other.tap(0);
    assert.ok(!other.canSave());
});

test('the fuel page', () => {
    const p = open(FUEL, F);
    assert.deepEqual(lines(p), ['OFF', '16.0 gal', 'Not set', 'Not set', 'OFF']);
    p.tap(2);
    assert.equal(p.changes().length, 0);            // no input chosen: nothing to take
    assert.equal(FUEL.fields[2].note(NOW, p.values), 'No fuel level sender');
    p.select(0);
    type(p, '1');
    assert.equal(p.lineText(p.fields[0]), 'Input 1');
    p.tap(2);
    assert.equal(p.numbers().number_full, 2210);
    assert.match(FUEL.fields[2].note(NOW, p.values), /^Fill the tank/);
    p.tap(3);
    assert.equal(p.problem(), 'Empty and full are too close');
    p.engine = { ...NOW, fuel_numbers: [301, null] };
    p.tap(3);
    p.select(4);
    type(p, '68000');
    assert.equal(p.problem(), null);
    p.save();
    assert.deepEqual(p.sent[0].aircraft_settings, { group: 'fuel', speeds: { level_input: 1, tank: 16, number_empty: 301, number_full: 2210, flow_pulses: 68000 } });
    assert.equal(fuelText({ ...NOW, fuel_gal: null }, { ...F, level_input: 1 }), 'FUEL --- GAL');
    assert.equal(fuelText(NOW, { ...F, flow_pulses: 68000 }), '3.7 GAL/H');
});
