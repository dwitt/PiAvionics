'use strict';
// Tests for support/sharedBug.mjs (no browser needed). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { SharedBug } from '../../support/sharedBug.mjs';

export const VERSION = '1.0.0';

function make() {
    const page = { shown: null, sent: [] };
    page.bug = new SharedBug('heading_bug', () => page.shown, value => { page.shown = value; }, command => page.sent.push(command));
    page.data = (value, now) => page.bug.update({ heading_bug: value }, now);
    return page;
}

test('a reloaded page takes the bug from the server and does not send it back', () => {
    const page = make();
    page.data(270, 0);
    page.data(270, 5000);
    assert.equal(page.shown, 270);
    assert.deepEqual(page.sent, []);
});

test('a turn is sent once, and an older value from the server cannot undo it', () => {
    const page = make();
    page.data(270, 0);
    page.shown = 271;
    page.data(270, 5000);
    page.data(270, 5050);
    page.data(271, 5100);
    assert.equal(page.shown, 271);
    assert.deepEqual(page.sent, [{ heading_bug: 271 }]);
    page.data(90, 7000);            // then changed on the round display
    assert.equal(page.shown, 90);
    assert.equal(page.sent.length, 1);
});

test('a server that restarted is told again; one without bugs is left alone', () => {
    const page = make();
    page.shown = 45;
    page.data(null, 0);
    page.data(null, 2000);
    assert.equal(page.sent.length, 1);
    page.data(null, 3100);
    assert.deepEqual(page.sent, [{ heading_bug: 45 }, { heading_bug: 45 }]);
    page.bug.update(undefined, 9000);
    assert.equal(page.sent.length, 2);
});
