'use strict';
// Tests for the first click and the sync of the altitude and heading bugs (selectedAltitudeDisplay.mjs,
// headingIndicator.mjs; no browser needed: the drawing is left out). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';

export const VERSION = '1.0.0';

globalThis.location = { search: '' };
registerHooks({
    resolve: (name, context, next) => name === './pixi.mjs' ? { url: 'data:text/javascript,' + ['Container', 'Graphics', 'TextStyle', 'Text', 'CanvasTextMetrics'].map((c) => 'export class ' + c + '{}').join(';'), shortCircuit: true } : next(name, context),
});
const { SelectedAltitudeDisplay } = await import('../../support/selectedAltitudeDisplay.mjs');
const { HeadingIndicator } = await import('../../support/headingIndicator.mjs');
const { DisplayRectangle } = await import('../../support/displayRectangle.mjs');
DisplayRectangle.prototype.callback = () => {};

function altitudeBug(altitude, valid) {
    const d = Object.create(SelectedAltitudeDisplay.prototype);
    Object.assign(d, { target: null, lastEncoderValue: 0, validity: { altitude: valid }, ribbon: { currentValue: altitude, showBugSelected() {} },
                       showTarget() {}, drawAboveBoxAbove() {}, drawBelowBoxAbove() {} });
    return d;
}
function headingBug(heading, valid) {
    const d = Object.create(HeadingIndicator.prototype);
    Object.assign(d, { _value: heading, _bugValue: null, headingValid: valid, changable: true, selected: false, changeableFirstPass: false,
                       _lastEncoderValue: 0, _bugIncrement: 1, showBug() {} });
    return d;
}

test('the first click of the altitude bug: the altitude rounded to 100 ft, held to its range', () => {
    for (const [altitude, bug] of [[2449, 2400], [14020, 12500], [-1400, -1000]]) {
        const d = altitudeBug(altitude, true);
        d.callback(true, true, 1);
        assert.equal(d.target, bug);
    }
});

test('without a good altitude the first click does nothing, and a bug that is set still moves', () => {
    const d = altitudeBug(2400, false);
    d.callback(true, true, 1);
    assert.equal(d.target, null);
    assert.equal(d.sync(), false);
    d.target = 3000;
    d.callback(true, true, 2);
    assert.equal(d.target, 3025);
});

test('the heading bug the same', () => {
    let d = headingBug(359.7, true);
    d.callback(false, true, 1);
    assert.equal(d._bugValue, 0);           // (shown as 360)
    d = headingBug(90, false);
    d.callback(false, true, 1);
    assert.equal(d._bugValue, null);
    d._bugValue = 90;
    d.callback(false, true, 2);
    assert.equal(d._bugValue, 91);
});
