'use strict';
// Tests for the Menu with the upper knob, and for Back (support/menuPages.mjs, menuOverlay.mjs, orientationPanel.mjs,
// airspeedLimitsPanel.mjs, userInput.mjs). No browser needed; Pixi is replaced by a stand-in that keeps the tree and the
// touch handlers. From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { registerHooks } from 'node:module';

export const VERSION = '1.0.3';

globalThis.location = { search: '' };
globalThis.window = { addEventListener() {} };
const PIXI = `
export class Container {
    constructor(o = {}) { this.text = o.text; this.style = o.style; this.children = []; this.parent = null; this.taps = [];
        this.position = { set() {} }; this.anchor = { set() {} }; this.visible = true; }
    addChildAt(c, i) { if (c.parent) c.parent.removeChild(c); this.children.splice(i, 0, c); c.parent = this; return c; }
    addChild(c) { return this.addChildAt(c, this.children.length); }
    removeChild(c) { this.children = this.children.filter(x => x !== c); c.parent = null; }
    removeChildren() { const old = this.children; this.children = []; for (const c of old) c.parent = null; return old; }
    destroy() { if (this.parent) this.parent.removeChild(this); }
    on(name, f) { this.taps.push(f); }
}
export class Graphics extends Container { rect() {} roundRect() {} fill() {} stroke() {} circle() {} }
export class Text extends Container {}
export class TextStyle { constructor(o) { Object.assign(this, o); } }
export class CanvasTextMetrics {}`;
registerHooks({ resolve: (name, context, next) => name === './pixi.mjs'
    ? { url: 'data:text/javascript,' + encodeURIComponent(PIXI), shortCircuit: true } : next(name, context) });
const { Container } = await import('data:text/javascript,' + encodeURIComponent(PIXI));
const { UserInput } = await import('../../support/userInput.mjs');
const { menuPages } = await import('../../support/menuPages.mjs');
const { MenuOverlay } = await import('../../support/menuOverlay.mjs');
const { OrientationPanel } = await import('../../support/orientationPanel.mjs');
const { AirspeedLimitsPanel, AIRSPEED_LIMITS } = await import('../../support/airspeedLimitsPanel.mjs');
const { SoftButtons } = await import('../../support/softButtons.mjs');
const { UNITS } = await import('../../support/engineTimesPages.mjs');

const LIMITS = { vso: 35, vs1: 40, vfe: 87, vno: 108, vne: 171 };

function page() {
    menuPages.path = [];
    const app = { screen: { width: 576, height: 512 }, stage: new Container() }, sent = [];
    const send = (c) => sent.push(c);
    const speeds = new AirspeedLimitsPanel(app, send, AIRSPEED_LIMITS), units = new AirspeedLimitsPanel(app, send, UNITS);
    const orientation = new OrientationPanel(app, send);
    let tags = false;
    const row = (label, action) => ({ label, getValue: () => '', action });
    const aircraft = new MenuOverlay(app, [], [row('Speeds', () => speeds.show(LIMITS)),
        row('Units', () => units.show({ temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' })), row('Not used', () => {})], 'Aircraft');
    const display = new MenuOverlay(app, [{ label: 'Tags', getState: () => tags, setState: (v) => { tags = v; } }],
        [row('Orientation', () => orientation.show())], 'Display');
    const menu = new MenuOverlay(app, [], [row('Aircraft', () => aircraft.show()), row('Display', () => display.show())], 'Menu', 'Close');
    const input = new UserInput(app);
    const qnh = { edits: 0, state: '', callback(selected, changable) { this.state = changable ? 'edit' : selected ? 'selected' : '-'; } };
    const button = new SoftButtons(app, { addContainer: () => menu.toggle() });
    input.menu = menuPages;
    input.registerCallback(qnh);
    input.registerCallback(button);
    const hand = { position: 5, now: 1000,
        step(pushed = false) { this.now += 50; input.processState(this.position, pushed, true, this.now); },
        turn(n) { this.position += n; this.step(); }, push() { this.step(true); this.step(); },
        wait(ms) { for (let t = 0; t < ms; t += 50) this.step(); } };
    hand.step();
    const at = () => menuPages.showing && menuPages.showing.focus.key;
    // what is on the screen besides the instruments: one page at a time
    const shown = () => [menu, aircraft, display, speeds, units, orientation].filter(p => p.overlay.parent).length;
    return { app, sent, speeds, units, orientation, aircraft, display, menu, input, qnh, button, hand, at, shown, tags: () => tags };
}

test('the Menu button is chosen from the QNH with a click, and a push opens the menu', () => {
    const p = page();
    p.hand.turn(-1);
    assert.deepEqual([p.qnh.state, p.button._selected.visible, menuPages.showing], ['-', true, null]);
    p.hand.push();
    assert.equal(menuPages.showing, p.menu);
    p.hand.wait(11000);                         // it stays open, and the QNH is not touched
    assert.deepEqual([menuPages.showing, p.at()], [p.menu, 'action0']);
    p.hand.turn(-1);
    assert.equal(p.at(), 'close');
    p.hand.push();
    assert.deepEqual([menuPages.showing, p.shown(), p.button._selected.visible], [null, 0, true]);
    p.hand.wait(10200);
    assert.equal(p.qnh.state, 'selected');
});

test('Back goes one level up, with the highlight where it was; one page shows at a time', () => {
    const p = page();
    p.hand.turn(-1); p.hand.push(); p.hand.turn(1); p.hand.push();
    assert.deepEqual([menuPages.showing, p.shown(), p.at()], [p.display, 1, 'toggle0']);
    p.hand.push();
    assert.equal(p.tags(), true);
    p.hand.turn(1); p.hand.push();
    assert.deepEqual([menuPages.showing, p.shown()], [p.orientation, 1]);
    p.hand.turn(1); p.hand.push();
    assert.equal(p.orientation.state, 'confirm');
    p.hand.turn(1); p.hand.push();              // Cancel: back to the choice
    assert.equal(p.orientation.state, 'choose');
    p.hand.turn(-1); p.hand.push();
    assert.deepEqual([menuPages.showing, p.shown(), p.at()], [p.display, 1, 'action0']);
    p.hand.turn(1); p.hand.push();
    assert.deepEqual([menuPages.showing, p.at(), p.shown()], [p.menu, 'action1', 1]);
    p.hand.turn(1); p.hand.push();
    assert.deepEqual([menuPages.showing, p.shown()], [null, 0]);
});

test('a row that opens nothing leaves its menu open', () => {
    const p = page();
    p.menu.show(); p.hand.push(); p.hand.turn(2); p.hand.push();
    assert.deepEqual([menuPages.showing, p.at(), p.shown()], [p.aircraft, 'action2', 1]);
});

test('settings: the knob chooses the line, the digits are touched; Save only when it can; saved goes back to the menu', () => {
    const p = page();
    p.menu.show(); p.hand.push(); p.hand.push();
    assert.deepEqual([menuPages.showing, p.at(), p.shown()], [p.speeds, 'line0', 1]);
    p.hand.turn(-1);
    assert.equal(p.at(), 'Cancel');             // (nothing changed: no Save)
    p.hand.turn(-1);
    assert.deepEqual([p.at(), p.speeds.selected], ['line4', 4]);
    p.hand.push();                              // a number: a push changes nothing
    assert.equal(p.speeds.values.vne, '171');
    for (const d of '165') p.speeds.digit(d);
    p.hand.turn(1);
    assert.deepEqual([p.at(), p.speeds.values.vne], ['Save', '165']);
    p.speeds.deleteDigit();                     // the keypad still works on the line
    assert.equal(p.at(), 'line4');
    p.speeds.digit('6');
    p.hand.turn(1); p.hand.push();
    assert.deepEqual([p.speeds.state, p.at(), p.sent.length], ['confirm', 'Save', 0]);
    p.hand.turn(1); p.hand.push();
    assert.deepEqual([p.speeds.state, p.at()], ['edit', 'Save']);
    p.hand.push(); p.hand.push();
    assert.equal(p.speeds.state, 'saving');
    p.hand.push(); p.hand.turn(1);              // nothing to do meanwhile
    assert.equal(p.sent.length, 1);
    p.speeds.update(0, 0, { id: p.speeds.requestId, ok: true }, LIMITS, null, null, null);
    p.hand.push();
    assert.deepEqual([menuPages.showing, p.shown(), p.at()], [p.aircraft, 1, 'action0']);
});

test('settings: a push steps a line with choices; in the air only Back; not matching starts on Back', () => {
    const p = page();
    p.menu.show(); p.hand.push(); p.hand.turn(1); p.hand.push();
    p.hand.push();
    assert.deepEqual([p.units.values.temperature, p.at()], ['F', 'line0']);
    p.units.update(80, 80, null, null, null, null, null);
    assert.equal(p.at(), 'Back');
    p.hand.turn(3); p.hand.push();
    assert.equal(menuPages.showing, p.aircraft);
    p.speeds.sharing = { other: 'ROUND DISPLAY 1', theirs: LIMITS };
    p.speeds.show(LIMITS);
    assert.deepEqual([p.speeds.state, p.at(), p.speeds.focus.stops.length], ['differ', 'Back', 3]);
});

test('an item being changed is left when the menu is opened by a touch; a turn then does not change it', () => {
    const p = page();
    p.hand.push();
    assert.equal(p.qnh.state, 'edit');
    p.menu.show();
    p.hand.turn(1);
    assert.deepEqual([p.qnh.state, p.at()], ['selected', 'action1']);
});

test('the trial of an orientation starts on Revert, over whatever is open', () => {
    const p = page();
    p.menu.show();
    p.orientation.update({ trial: 'landscape', trial_seconds_left: 9 });
    assert.deepEqual([menuPages.showing, p.at(), p.shown()], [p.orientation, 'Revert', 1]);
    p.hand.push();
    assert.deepEqual(p.sent, [{ orientation_revert: true }]);
    p.orientation.update({ trial: null });
    assert.equal(menuPages.showing, p.menu);
});

test('every menu fits the screen (the Engine menu was taller than the 512 pixels); more than 6 rows go in two columns', () => {
    for (const height of [400, 512, 576]) for (let rows = 1; rows <= 12; rows++) {
        const app = { screen: { width: 576, height }, stage: new Container() };
        const menu = new MenuOverlay(app, [], Array.from({ length: rows }, () => ({ label: '', getValue: () => '', action() {} })));
        assert.ok(menu.boxHeight <= height - 12, rows + ' rows on ' + height);
        const wide = menu.focus.stops.slice(0, -1).map(s => s.width);
        assert.ok(wide.every(w => rows > 6 ? w < 270 : w > 300));
        assert.deepEqual(menu.focus.stops.map(s => s.key), [...wide.map((w, i) => 'action' + i), 'close']);
    }
});

test('the page of two sets that do not match fits the screen, also with more than its 10 lines', () => {
    const p = page(), names = Array.from({ length: 14 }, (_, i) => 'v' + i);
    const fields = names.map(name => ({ name, label: name }));
    const panel = new AirspeedLimitsPanel(p.app, () => {}, { ...AIRSPEED_LIMITS, fields });
    panel.sharing = { other: 'ROUND DISPLAY 1', theirs: Object.fromEntries(names.map(n => [n, 2])) };
    panel.show(Object.fromEntries(names.map(n => [n, 1])));
    assert.ok(panel.differContent(556).height <= 500);
});
