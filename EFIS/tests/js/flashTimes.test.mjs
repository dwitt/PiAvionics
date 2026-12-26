'use strict';
// Tests for support/flashTimes.mjs (no browser needed). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { FlashTimes } from '../../support/flashTimes.mjs';

export const VERSION = '1.0.1';

test('a new entry starts flashing when first seen, and keeps that time', () => {
    const times = new FlashTimes();
    assert.equal(times.seen('ENGINE', 1, 1000), 1000);
    assert.equal(times.seen('ENGINE', 1, 9000), 1000);
});

test('a caution that becomes an alarm flashes again; getting better does not', () => {
    const times = new FlashTimes();
    times.seen('ENGINE', 1, 1000);
    assert.equal(times.seen('ENGINE', 2, 20000), 20000);     // amber to red: flashes again
    assert.equal(times.seen('ENGINE', 1, 30000), 20000);     // red to amber: no new flash
    assert.equal(times.seen('ENGINE', 2, 40000), 40000);     // red again: flashes again
});

test('an alarm from the start is steady until a new one joins it', () => {
    const times = new FlashTimes();
    assert.equal(times.seen('ENGINE', 2, 1000, true), -Infinity);
    assert.equal(times.seen('ENGINE', 2, 9000), 9000);          // a new alarm: ENGINE flashes
    assert.equal(times.seen('ENGINE', 2, 20000, true), 9000);   // the new one gone again: nothing new
});

test('an entry that went away is forgotten, so it flashes when it comes back', () => {
    const times = new FlashTimes();
    times.seen('ENGINE', 1, 1000);
    times.seen('HDG', 2, 1000);
    times.keepOnly(['HDG']);
    assert.equal(times.seen('HDG', 2, 5000), 1000);
    assert.equal(times.seen('ENGINE', 1, 5000), 5000);
});
