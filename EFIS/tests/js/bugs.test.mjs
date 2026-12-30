'use strict';
// Tests for the first click and the sync of the altitude and heading bugs (selectedAltitudeDisplay.mjs,
// headingIndicator.mjs; no browser needed: the drawing is left out). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';

export const VERSION = '1.0.3';

globalThis.location = { search: '' };
registerHooks({
    resolve: (name, context, next) => name === './pixi.mjs' ? { url: 'data:text/javascript,' + ['Container', 'Graphics', 'TextStyle', 'Text', 'CanvasTextMetrics'].map((c) => 'export class ' + c + '{}').join(';'), shortCircuit: true } : next(name, context),
});
const { SelectedAltitudeDisplay } = await import('../../support/selectedAltitudeDisplay.mjs');
const { HeadingIndicator } = await import('../../support/headingIndicator.mjs');
const { RouteOverlay } = await import('../../support/routeOverlay.mjs');
const { EngineDisplay, ENGINE_TEST_DATA } = await import('../../support/engineDisplay.mjs');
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

test('while a sync is held the altitude box shows the altitude to be set, and the target and its alerter stay', () => {
    const d = altitudeBug(2449, true);
    delete d.showTarget;
    Object.assign(d, { valueText: { style: {} }, alertStage: 'near', alertFlashUntil: 5 });
    for (const [target, text] of [[null, '----'], [3000, '3000']]) {
        d.target = target;
        d.showSync(true);
        assert.equal(d.valueText.text, '2400');
        d.updateAlert(null, 0.3);               // (the alert's own flash waits)
        assert.equal(d.valueText.alpha, 1);
        d.validity.altitude = false;            // no altitude: letting go would set nothing
        d.showSync(true);
        assert.equal(d.valueText.text, text);
        d.validity.altitude = true;
        d.showSync(false);                      // held too long
        d.updateAlert(null, 0.3);
        assert.deepEqual([d.valueText.text, d.valueText.alpha], [text, 0]);
        assert.deepEqual([d.target, d.alertStage, d.alertFlashUntil], [target, 'near', 5]);
    }
    d.showSync(false);
    assert.equal(d.sync(), true);
    assert.deepEqual([d.target, d.valueText.text, d.alertStage], [2400, '2400', null]);
});

test('while a sync is held the heading bug box shows the present heading, and then the bug again', () => {
    const d = headingBug(47.6, true);
    delete d.showBug;
    Object.assign(d, { bugText: {}, positionHeadingBugOnRibbon() {} });
    for (const [bug, text] of [[null, '---°'], [200, '200°']]) {
        d._bugValue = bug;
        d.showSync(true);
        assert.equal(d.bugText.text, '048°');
        d._value = 359.7;                       // (it follows the heading)
        d.showSync(true);
        assert.equal(d.bugText.text, '360°');
        d.headingValid = false;                 // no heading: letting go would set nothing
        d.showSync(true);
        assert.equal(d.bugText.text, text);
        d.headingValid = true;
        d.showSync(false);                      // held too long
        assert.equal(d.bugText.text, text);
        assert.equal(d._bugValue, bug);
        d._value = 47.6;
    }
});

test('a heading bug off the tape parks at its edge, on the shorter way round', () => {
    const at = (heading, bug) => {
        const d = Object.create(HeadingIndicator.prototype);
        Object.assign(d, { _value: heading, _bugValue: bug, displayWidth: 576, pixelsPerDegree: 6, headingBugContainer: {} });
        d.positionHeadingBugOnRibbon();
        return d.headingBugContainer.x;
    };
    assert.deepEqual([at(90, 100), at(355, 5), at(5, 355), at(90, 90)], [60, 60, -60, 0]);
    assert.deepEqual([at(90, 200), at(90, 300), at(10, 200), at(350, 180)], [287, -287, -287, -287]);
});

test('the route list is drawn again for another plan of the same length, and the waypoint picked in the old one is let go', () => {
    const plan = (...ids) => ids.map((id) => ({ id, type: 'AIRPORT' }));
    const r = Object.create(RouteOverlay.prototype);
    let drawn = 0;
    Object.assign(r, { visible: true, _routeWaypoints: null, _activeLeg: null, _directToActive: false, _buildPanel() { drawn++; } });
    r.update(plan('CYFD', 'CYHM', 'CYTZ'), 1, false);
    r._selectedIndex = 2;
    r.update(plan('CYFD', 'CYHM', 'CYTZ'), 1, undefined);
    assert.deepEqual([drawn, r._selectedIndex], [1, 2]);
    r.update(plan('CYFD', 'CYXU', 'CYTZ'), 1, false);
    assert.deepEqual([drawn, r._selectedIndex], [2, null]);
    r.update(null, null, false);
    r.update(null, null, false);
    assert.equal(drawn, 3);
});

test('the engine page is drawn again only when something shown changes', () => {
    const d = Object.create(EngineDisplay.prototype);
    let drawn = 0;
    Object.assign(d, { _flashTimes: { keepOnly() {}, seen: () => 0 }, _shown: null, _draw() { drawn++; } });
    const cruise = { ...ENGINE_TEST_DATA.cruise, rpm: 3200, map: 24.5, mapText: '24.5', oat: 9 };
    d.update(cruise);
    for (const change of [{ rpm: 3203.4 }, { map: 24.52 }, { oat: 9.3 }]) d.update({ ...cruise, ...change });
    assert.equal(drawn, 1);
    for (const change of [{ rpm: 3206 }, { map: 24.6, mapText: '24.6' }, { oat: 9.6 }, { rpm: null }]) d.update({ ...cruise, ...change });
    assert.equal(drawn, 5);
});
