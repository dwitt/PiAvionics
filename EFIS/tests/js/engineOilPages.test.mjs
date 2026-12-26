'use strict';
// Tests for support/engineOilPages.mjs (no browser needed). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { oilPressureProblem, oilTemperatureProblem, pointsMakeCurve, oilPScale, oilTScale,
         OIL_P_SENDER, COLD_OIL, OIL_T_SENDER, OIL_T_POINTS, OIL_TEMPERATURE } from '../../support/engineOilPages.mjs';
import { useUnits, oilPFrom, oilPTo, tempFrom, tempTo } from '../../support/units.mjs';

export const VERSION = '1.0.2';
useUnits({ temperature: 'F', oil_pressure: 'psi', manifold_pressure: 'inHg' });       // these tests are in F (units.test.mjs has the others)

// the built-in settings (aircraft_settings.py)
const P = { low_alarm: 0.69, low_caution: 1.38, high_caution: null, high_alarm: null, gauge_bottom: 0, gauge_top: 5.52, sender: 'vdo_5' };
const T = { high_caution: 110, high_alarm: 115.5, takeoff_below: 26.5, running_below: 71, gauge_bottom: 38, gauge_top: 126.5,
            takeoff_rpm: 2500, running_minutes: 10, sender: 'vdo_150' };
const POINTS = { ohms_1: 481.5, c_1: 40, ohms_2: 221.2, c_2: 60, ohms_3: 112.1, c_3: 80, ohms_4: 36.5, c_4: 120, ohms_5: 18.6, c_5: 150 };
const GREEN = 0x08a040, YELLOW = 0xffff00, RED = 0xff0000;

test('every whole psi and degree F comes back the same from the kept value', () => {
    for (let v = 0; v <= 150; v++) assert.equal(oilPFrom(oilPTo(v)), v);
    for (let v = 0; v <= 350; v++) assert.equal(tempFrom(tempTo(v)), v);
    assert.equal(oilPTo(10), P.low_alarm);
    assert.equal(oilPTo(80), P.gauge_top);
    assert.deepEqual([230, 240, 80, 160, 100, 260].map(tempTo), [110, 115.5, 26.5, 71, 38, 126.5]);
});

test('the built-in settings give the gauges as they were', () => {
    assert.deepEqual(oilPScale(P), { low: 0, high: 80, bands: [[0, 10, RED], [10, 20, YELLOW], [20, 80, GREEN]] });
    assert.deepEqual(oilTScale(T), { low: 100, high: 260, bands: [[160, 230, GREEN], [230, 240, YELLOW], [240, 260, RED]] });
});

test('gauges with limits that are off, high pressure limits, and limits past the ends', () => {
    assert.deepEqual(oilPScale({ ...P, low_alarm: null, low_caution: null }).bands, [[0, 80, GREEN]]);
    assert.deepEqual(oilPScale({ ...P, low_caution: null, high_caution: oilPTo(60), high_alarm: oilPTo(70) }).bands,
        [[0, 10, RED], [10, 60, GREEN], [60, 70, YELLOW], [70, 80, RED]]);
    assert.deepEqual(oilPScale({ ...P, high_alarm: oilPTo(90) }).bands, [[0, 10, RED], [10, 20, YELLOW], [20, 80, GREEN]]);
    assert.deepEqual(oilTScale({ ...T, running_below: null, high_caution: null }).bands, [[100, 240, GREEN], [240, 260, RED]]);
    assert.deepEqual(oilTScale({ ...T, high_caution: null, high_alarm: null }).bands, [[160, 260, GREEN]]);
});

test('what cannot be saved', () => {
    assert.equal(oilPressureProblem(P), null);
    assert.equal(oilPressureProblem({ ...P, low_caution: 0.69 }), 'Low caution must be above low alarm');
    assert.equal(oilPressureProblem({ ...P, high_alarm: 1 }), 'High alarm must be above low caution');
    assert.equal(oilPressureProblem({ ...P, gauge_bottom: 4.15 }), null);
    assert.match(oilPressureProblem({ ...P, gauge_bottom: 4.16 }), /20 psi/);
    assert.equal(oilTemperatureProblem(T), null);
    assert.equal(oilTemperatureProblem({ ...T, high_caution: 115.5 }), 'High alarm must be above high caution');
    assert.equal(oilTemperatureProblem({ ...T, takeoff_below: 110 }), 'High caution must be above the take-off limit');
    assert.equal(oilTemperatureProblem({ ...T, high_caution: null, running_below: 116 }), 'High alarm must be above the running limit');
    assert.equal(oilTemperatureProblem({ ...T, high_caution: null, high_alarm: null, running_below: 150 }), null);
    assert.match(oilTemperatureProblem({ ...T, gauge_bottom: 99.5 }), /50 F/);
});

test('points that make a curve, in any order, and ones that do not', () => {
    assert.ok(pointsMakeCurve(POINTS, 'c'));
    assert.ok(pointsMakeCurve({ ...POINTS, ohms_1: 18.6, c_1: 150, ohms_5: 481.5, c_5: 40 }, 'c'));
    assert.ok(!pointsMakeCurve({ ...POINTS, c_3: 130 }, 'c'));
    assert.ok(!pointsMakeCurve({ ...POINTS, c_3: 60 }, 'c'));
    assert.ok(!pointsMakeCurve({ ...POINTS, ohms_2: 481.5 }, 'c'));
    assert.match(OIL_T_POINTS.warning({ ...POINTS, c_3: 130 }), /no curve/);
    assert.equal(OIL_T_POINTS.warning(POINTS), null);
});

test('what the senders read now', () => {
    const engine = { rdac: true, rpm: 3204, oil_p_bar: 3.1, oil_t_c: 91.1, off_scale: { oil_p: null, oil_t: null },
                     oil_ohms: { oil_p: 120.14, oil_t: 79.24 } };
    assert.equal(OIL_P_SENDER.reading({}, engine), 'Reading now:   120 ohm  =  45 psi');
    assert.equal(OIL_T_POINTS.reading({}, engine), 'Reading now:   79.2 ohm  =  196 F');
    assert.equal(COLD_OIL.reading({}, engine), 'Reading now:   196 F     3200 RPM');
    assert.equal(OIL_T_POINTS.reading({}, { ...engine, oil_t_c: 40, off_scale: { oil_t: 'lo' }, oil_ohms: { oil_t: 4400 } }),
        'Reading now:   4400 ohm  =  LO');
    assert.equal(OIL_P_SENDER.reading({}, { rdac: false }), 'Reading now:   --- ohm  =  --- psi');
    assert.equal(OIL_P_SENDER.reading({}, undefined), 'Reading now:   --- ohm  =  --- psi');
});

test('the +/- key: only in C, on the three pages that go below zero', () => {
    const signed = (page) => page.fields.filter((f) => f.signed).map((f) => f.name);
    assert.deepEqual([COLD_OIL.extraKeys(), OIL_T_SENDER.extraKeys(), OIL_T_POINTS.extraKeys()], [['Off'], [], ['.']]);
    assert.deepEqual([signed(COLD_OIL), signed(OIL_T_SENDER), signed(OIL_T_POINTS)], [[], [], []]);
    useUnits({ temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' });
    assert.deepEqual([COLD_OIL.extraKeys(), OIL_T_SENDER.extraKeys(), OIL_T_POINTS.extraKeys()], [['+/-', 'Off'], ['+/-'], ['.', '+/-']]);
    assert.deepEqual([signed(COLD_OIL), signed(OIL_T_SENDER), signed(OIL_T_POINTS)],
        [['takeoff_below', 'running_below'], ['gauge_top', 'gauge_bottom'], ['c_1', 'c_2', 'c_3', 'c_4', 'c_5']]);
    assert.deepEqual(signed(OIL_TEMPERATURE), []);
    useUnits({ temperature: 'F', oil_pressure: 'psi', manifold_pressure: 'inHg' });
});
