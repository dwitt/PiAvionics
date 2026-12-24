'use strict';
// Tests for support/engineSpeedPages.mjs (no browser needed). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { engineSpeedProblem, rpmScale, ENGINE_SENSORS } from '../../support/engineSpeedPages.mjs';

export const VERSION = '1.0.0';

const DEFAULTS = { pulses_1: 6, pulses_2: null, show: 'rpm1', low_alarm: null, low_caution: null, green_from: 800,
                   high_caution: 3800, high_alarm: 4000, gauge_bottom: 0, gauge_top: 4400 };
const GREEN = 0x08a040, YELLOW = 0xffff00;

test('the built-in settings give the gauge as it was', () => {
    assert.deepEqual(rpmScale(DEFAULTS), { low: 0, high: 4400, redLine: 4000, lowRedLine: null, tickEvery: 500, labelEvery: 1000,
        labelDivisor: 1000, bands: [[800, 3800, GREEN], [3800, 4000, YELLOW]] });
});

test('limits that are off, low limits, and limits past the ends of the gauge', () => {
    assert.deepEqual(rpmScale({ ...DEFAULTS, high_caution: null }).bands, [[800, 4000, GREEN]]);
    assert.deepEqual(rpmScale({ ...DEFAULTS, high_caution: null, high_alarm: null }).bands, [[800, 4400, GREEN]]);
    const s = rpmScale({ ...DEFAULTS, low_alarm: 600, low_caution: 800, gauge_bottom: 700, gauge_top: 3900 });
    assert.deepEqual(s.bands, [[700, 800, YELLOW], [800, 3800, GREEN], [3800, 3900, YELLOW]]);
    assert.equal(s.redLine, null);
    assert.equal(s.lowRedLine, null);
});

test('what cannot be saved', () => {
    assert.equal(engineSpeedProblem(DEFAULTS), null);
    assert.equal(engineSpeedProblem({ ...DEFAULTS, low_caution: 800 }), null);
    assert.equal(engineSpeedProblem({ ...DEFAULTS, high_caution: 4000 }), 'High alarm must be above high caution');
    assert.equal(engineSpeedProblem({ ...DEFAULTS, low_caution: 900 }), 'Green from must be above low caution');
    assert.match(engineSpeedProblem({ ...DEFAULTS, show: 'rpm2' }), /RPM 2 is off/);
    assert.match(engineSpeedProblem({ ...DEFAULTS, gauge_bottom: 3450 }), /1000 RPM/);
});

test('what the sensors read now, with the pulses being typed', () => {
    const engine = { rdac: true, rpm_pulses: [19200, 76800] };
    assert.equal(ENGINE_SENSORS.reading({ pulses_1: '6', pulses_2: 'OFF' }, engine), 'Reading now:   RPM 1  3200     RPM 2  OFF');
    assert.equal(ENGINE_SENSORS.reading({ pulses_1: '6', pulses_2: '24' }, engine), 'Reading now:   RPM 1  3200     RPM 2  3200');
    assert.equal(ENGINE_SENSORS.reading({ pulses_1: '', pulses_2: '24' }, { rdac: false }), 'Reading now:   RPM 1  ----     RPM 2  ----');
});
