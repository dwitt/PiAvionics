'use strict';
// Tests for support/displaySettings.mjs (no browser needed). From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { DisplaySettings, DEFAULTS, STORAGE_KEYS, fetchSaved } from '../../support/displaySettings.mjs';

export const VERSION = '1.0.0';

class FakeStorage {
    constructor(items = {}) { this.items = { ...items }; }
    getItem(key) { return key in this.items ? this.items[key] : null; }
    setItem(key, value) { this.items[key] = String(value); }
}

test('controller: the server\'s saved values, and each change is sent, not stored', () => {
    const sent = [];
    const storage = new FakeStorage();
    const settings = new DisplaySettings({ saved: { ...DEFAULTS, lower_display: 'engine', pfd_antialias: false },
                                           send: (cmd) => sent.push(cmd) });
    assert.equal(settings.get('lower_display'), 'engine');
    assert.equal(settings.get('pfd_antialias'), false);
    settings.set('slip_cue', 'ball');
    assert.equal(settings.get('slip_cue'), 'ball');
    assert.deepEqual(sent, [{ display_setting: { name: 'slip_cue', value: 'ball' } }]);
    settings.set('slip_cue', 'ball');                       // the same value: nothing sent
    settings.set('slip_cue', 'sideways');                   // not a choice: ignored
    assert.equal(sent.length, 1);
    assert.deepEqual(storage.items, {});
});

test('controller without saved values (the fetch failed): the defaults, bad saved values too', () => {
    assert.deepEqual(Object.fromEntries(Object.keys(DEFAULTS).map(n => [n, new DisplaySettings({ saved: null,
        send: () => {} }).get(n)])), DEFAULTS);
    const settings = new DisplaySettings({ saved: { vspeed_tags: 'on', slip_cue: 'sideways' }, send: () => {} });
    assert.equal(settings.get('vspeed_tags'), true);
    assert.equal(settings.get('slip_cue'), 'both');
});

test('viewer: its own browser storage, with the old keys', () => {
    const storage = new FakeStorage({ [STORAGE_KEYS.lower_display]: 'engine', [STORAGE_KEYS.vspeed_tags]: 'off',
                                      [STORAGE_KEYS.slip_cue]: 'nonsense' });
    const settings = new DisplaySettings({ storage });
    assert.equal(settings.get('lower_display'), 'engine');
    assert.equal(settings.get('vspeed_tags'), false);
    assert.equal(settings.get('slip_cue'), 'both');
    assert.equal(settings.get('fps_cap_30'), true);         // not stored: the default
    settings.set('std_rate_marks', false);
    settings.set('lower_display', 'hsi');
    assert.equal(storage.items[STORAGE_KEYS.std_rate_marks], 'off');
    assert.equal(storage.items[STORAGE_KEYS.lower_display], 'hsi');
});

test('fetchSaved gives the settings, or null when the server does not answer', async () => {
    const ok = async () => ({ ok: true, json: async () => ({ lower_display: 'engine' }) });
    assert.deepEqual(await fetchSaved('/display_settings', 100, ok), { lower_display: 'engine' });
    const missing = async () => ({ ok: false, json: async () => ({}) });
    assert.equal(await fetchSaved('/display_settings', 100, missing), null);
    const broken = async () => { throw new Error('connection refused'); };
    assert.equal(await fetchSaved('/display_settings', 100, broken), null);
    const never = (url, options) => new Promise((resolve, reject) => {
        options.signal.addEventListener('abort', () => reject(new Error('aborted')));
    });
    assert.equal(await fetchSaved('/display_settings', 50, never), null);
});
