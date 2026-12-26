'use strict';
// Tests for support/displayGuard.mjs: what the page does when its drawing stops with an error. From the EFIS directory:
//     node --test tests/js
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { DisplayGuard } from '../../support/displayGuard.mjs';

export const VERSION = '1.0.0';

console.error = () => {};
let kept = null;            // the time kept over a reload
class Page {
    constructor() {
        this.did = []; this.failing = false; this.drawn = 0; this.said = 0; this.logs = [];
        this.guard = new DisplayGuard({
            log: (text) => this.logs.push(text), drawing: () => this.said++, cover: (on) => this.did.push([this.now, on ? 'cover' : 'uncover']),
            reload: () => this.did.push([this.now, 'reload']), lastReload: () => kept, setLastReload: (time) => { kept = time; },
        });
        this.tickers = [0, 1].map((n) => ({ update: () => { if (this.failing && n === 0) throw new TypeError('on purpose'); this.drawn++; } }));
        this.tickers.forEach((t) => this.guard.watch(t));
    }
    run(from, to) {
        const clock = Date.now;
        for (this.now = from; this.now < to; this.now += 50) {
            Date.now = () => this.now;
            this.tickers.forEach((t) => t.update(this.now));
        }
        Date.now = clock;
    }
}

test('covered after 0.5 s, loaded again after 3 s, then only every 30 s', () => {
    kept = null;
    let page = new Page();
    page.run(100000, 101000);
    assert.deepEqual([page.did, page.said], [[], 1]);
    page.failing = true;
    page.run(101000, 105000);
    assert.deepEqual(page.did, [[101500, 'cover'], [104000, 'reload']]);
    assert.equal(page.logs.length, 1);
    assert.match(page.logs[0], /^display error: TypeError: on purpose \(displayGuard.test.mjs:\d+:\d+\)$/);
    assert.equal(page.said, 5);             // still drawing, for the server's watch
    page = new Page();                      // loaded again, and the error is still there
    page.failing = true;
    page.run(106000, 140000);
    assert.deepEqual(page.did, [[106500, 'cover'], [134000, 'reload']]);
});

test('an error that goes away: the picture comes back', () => {
    kept = null;
    const page = new Page();
    page.failing = true;
    page.run(100000, 100400);
    page.failing = false;
    page.run(100400, 102000);
    assert.deepEqual(page.did, []);
    page.failing = true;
    page.run(102000, 103000);
    page.failing = false;
    page.run(103000, 104000);
    assert.deepEqual(page.did, [[102500, 'cover'], [103000, 'uncover']]);
});
