'use strict';
// Tests for support/engineView.mjs (no browser needed). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { engineView } from '../../support/engineView.mjs';
import { useUnits } from '../../support/units.mjs';

export const VERSION = '1.0.8';
useUnits({ temperature: 'F', oil_pressure: 'psi', manifold_pressure: 'inHg' });       // these tests are in F (units.test.mjs has the others)

// The server's facts (engine_data.py) for a healthy engine, in the server's units (bar, degrees C)
function facts() {
    return {
        rdac: true, rpm: null, map_inhg: null, oil_p_bar: 3.03, oil_t_c: 91.1, volts: 14.0, amps: null,
        egt_c: [699, 717, 710, 688], cht_c: [179, 193, 176, 184],
        max_egt_c: [705, 724, 714, 693], max_cht_c: [183, 195, 177, 186],
        failed: { oil_p: false, oil_t: false, egt: [false, false, false, false], cht: [false, false, false, false] },
        levels: { rpm: 0, oil_p: 0, oil_t: 0, volts: 0, egt: [0, 0, 0, 0], cht: [0, 0, 0, 0] },
        alert_level: 0, data_fault: false, worse_count: 0, inhibit: false, running: true, running_s: 2820,
    };
}

test('units: psi, degrees F, volts to 0.1, flight minutes', () => {
    const v = engineView(facts(), 22);
    assert.equal(v.oilP, 44);
    assert.equal(v.oilT, 196);
    assert.deepEqual(v.egt, [1290, 1323, 1310, 1270]);
    assert.deepEqual(v.cht, [354, 379, 349, 363]);
    assert.equal(v.volts, 14);
    assert.equal(v.flightMinutes, 47);
    assert.equal(v.oat, 22);
    assert.equal(v.rpm, null);
    assert.equal(v.map, null);
    assert.equal(v.amps, null);
    assert.deepEqual(v.alerts, []);
});

test('the alert list is in the round display order: alarms, failed senders, cautions', () => {
    const f = facts();
    f.levels = { rpm: 1, oil_p: 2, oil_t: 1, volts: 1, egt: [0, 0, 0, 2], cht: [0, 1, 1, 2] };
    f.failed.oil_t = true;
    f.failed.cht[0] = true;
    const texts = engineView(f, 22).alerts.map((a) => a.level + ' ' + a.text);
    assert.deepEqual(texts, ['2 OIL PRESS', '2 CHT 4', '2 EGT 4', '1 OIL T SENDER', '1 CHT 1 PROBE',
                             '1 OIL TEMP', '1 CHT 2 3', '1 RPM', '1 VOLTS']);
});

test('an alarm flashes until acknowledged; a group while one of its probes does', () => {
    const f = facts();
    f.levels = { ...f.levels, oil_p: 2, volts: 1, cht: [0, 2, 2, 0], egt: [2, 0, 0, 0] };
    f.acked = { oil_p: true, volts: false, cht: [false, true, false, false], egt: [true, false, false, false] };
    const list = () => engineView(f, 22).alerts.map((a) => a.text + (a.flash ? ' flash' : ''));
    assert.deepEqual(list(), ['OIL PRESS', 'CHT 2 3 flash', 'EGT 1', 'VOLTS']);
    assert.deepEqual(engineView(f, 22).flash.cht, [false, false, true, false]);
    f.acked.cht = [false, true, true, false];
    f.acked.oil_p = false;
    assert.deepEqual(list(), ['OIL PRESS flash', 'CHT 2 3', 'EGT 1', 'VOLTS']);
    assert.deepEqual([engineView(f, 22).flash.oil_p, engineView(f, 22).flash.volts], [true, false]);
});

test('the amps and the manifold pressure: alerts after the volts, levels, the gauge from the settings', () => {
    const f = { ...facts(), map_inhg: 29.24, amps: -0.4 };
    f.levels = { ...f.levels, volts: 1, amps: 2, map: 1 };
    const v = engineView(f, 22);
    assert.deepEqual(v.alerts.map((a) => a.level + ' ' + a.text), ['2 AMPS', '1 VOLTS', '1 MAP']);
    assert.deepEqual([v.mapLevel, v.ampsLevel, v.map, v.mapText], [1, 2, 29.24, '29.2']);
    assert.ok(Object.is(v.amps, 0));
});

test('one CHT probe on each head, and an EGT caution', () => {
    const f = facts();
    f.cht_heads = true;
    f.cht_c = [179, 193, null, null];
    f.levels.cht = [1, 2, 0, 0];
    f.levels.egt = [0, 1, 0, 0];
    f.failed.cht[0] = true;
    const v = engineView(f, 22);
    assert.equal(v.chtHeads, true);
    assert.deepEqual(v.alerts.map((a) => a.level + ' ' + a.text), ['2 CHT RIGHT', '1 CHT L PROBE', '1 CHT LEFT', '1 EGT 2']);
    f.levels.cht = [1, 1, 0, 0];
    assert.equal(engineView(f, 22).alerts[1].text, 'CHT BOTH');
});

test('a failed sender has no value and is marked failed', () => {
    const f = facts();
    f.oil_t_c = null;
    f.failed.oil_t = true;
    f.egt_c[3] = null;
    f.failed.egt[3] = true;
    const v = engineView(f, 22);
    assert.equal(v.oilT, null);
    assert.equal(v.oilTFailed, true);
    assert.equal(v.egt[3], null);
    assert.deepEqual(v.egtFailed, [false, false, false, true]);
});

test('no RDAC, or no engine facts from the server: NO ENGINE DATA and no values', () => {
    for (const f of [{ ...facts(), rdac: false }, undefined, null]) {
        const v = engineView(f, null);
        assert.equal(v.rdac, false);
        assert.deepEqual(v.alerts, [{ text: 'NO ENGINE DATA', level: 2 }]);
        assert.equal(v.oilP, null);
        assert.deepEqual(v.cht, [null, null, null, null]);
    }
});

test('an oil value past its sender\'s range: LO or HI, not failed; an older server without off_scale: none', () => {
    const f = facts();
    f.oil_t_c = 40.0;
    f.oil_p_bar = 5.3;
    f.off_scale = { oil_p: 'hi', oil_t: 'lo' };
    const v = engineView(f, 22);
    assert.equal(v.oilTOffScale, 'LO');
    assert.equal(v.oilPOffScale, 'HI');
    assert.equal(v.oilT, 104);
    assert.equal(v.oilTFailed, false);
    assert.deepEqual(v.alerts, []);
    assert.equal(engineView(facts(), 22).oilTOffScale, null);
    assert.equal(engineView(null, 22).oilPOffScale, null);
});

test('the Timers page and the spreads', () => {
    const f = { ...facts(), hours: 86.49, oil_change_in: -0.4, max_rpm: 3424, min_oil_p_bar: 2.62, max_oil_t_c: null, min_volts: 13.55,
                cht_heads: true, cht_c: [180, 190, null, null], max_cht_c: [183, 195, null, null] };
    const v = engineView(f, 22, { clock: { utc_offset: -5, daylight_saving: 'on' } }, { hour: 2, minute: 5 });
    assert.deepEqual(v.timers.map((t) => t.name + ' ' + t.text), ['FLIGHT 0:47', 'ENGINE 86.4', 'OIL CHG -0.4', 'UTC 02:05', 'LOCAL 22:05']);
    assert.equal(v.timers[2].late, true);
    assert.deepEqual(v.flight.map((r) => [r.name, r.kind, r.text].join(' ')),
                     ['RPM MAX 3420', 'OIL P MIN 38', 'OIL T MAX ---', 'CHT R MAX 383', 'EGT 2 MAX 1335', 'VOLTS MIN 13.6']);
    assert.deepEqual([v.egtSpread, v.chtSpread], [52, 18]);
    const lost = engineView({ ...f, rdac: false }, 22);         // the times stay
    assert.deepEqual([lost.timers[1].text, lost.timers[3].text, lost.egtSpread], ['86.4', '--:--', null]);
    assert.equal(engineView(null, 22).timers[0].text, '-:--');
});
