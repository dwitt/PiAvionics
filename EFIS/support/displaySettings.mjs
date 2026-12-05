/*****************************************************************************
 * Display settings: the Menu's display rows (Lower Display, Slip Cue, V-Speed Tags, Std Rate Marks) and the
 * Maintenance rows (Frame Rate, PFD Antialias, HSI Antialias, 30 fps Cap).
 *
 * The Pi's own page (the controller) keeps them on the Pi: the kiosk browser's storage is in /run (RAM) and is lost
 * at every restart, so the server keeps them in display_settings.json (display_settings.py). The page reads them
 * with fetchSaved() before it makes its canvases (antialias can only be chosen then) and sends each change; the
 * server writes the file a few seconds after the last change.
 * A viewer page (an iPad, the Mac) keeps its own choices in its browser's storage, with the same keys as before,
 * so a viewer never changes the Pi's screen.
 * The CDI scale is kept by the server too, but the page already sends it and reads it from controller_state.
 *
 * No drawing here, so it can be tested with Node (tests/js/displaySettings.test.mjs).
 *****************************************************************************/
'use strict';

export const VERSION = "1.0.0";

export const DEFAULTS = {
    lower_display: 'hsi',           // the second canvas: 'hsi' or 'engine'
    slip_cue: 'both',               // 'both', 'ball' or 'trapezoid'
    vspeed_tags: true,
    std_rate_marks: true,
    frame_rate_shown: false,
    pfd_antialias: true,
    hsi_antialias: false,
    fps_cap_30: true,
};

// The browser storage keys a viewer uses (the keys every page used before 0.8.51)
export const STORAGE_KEYS = {
    lower_display: 'efis.lowerDisplay',
    slip_cue: 'efis.slipCue',
    vspeed_tags: 'efis.vspeedTags',
    std_rate_marks: 'efis.stdRateMarks',
    frame_rate_shown: 'efis.frameRateShown',
    pfd_antialias: 'efis.pfdAntialias',
    hsi_antialias: 'efis.hsiAntialias',
    fps_cap_30: 'efis.fpsCap30',
};

const CHOICES = {
    lower_display: ['hsi', 'engine'],
    slip_cue: ['both', 'ball', 'trapezoid'],
};

function usable(name, value) {
    if (typeof DEFAULTS[name] === 'boolean') return typeof value === 'boolean';
    return CHOICES[name].includes(value);
}

// The server's saved settings, or null if they cannot be had within timeoutMs (the page then uses the defaults)
export async function fetchSaved(url = '/display_settings', timeoutMs = 2000, fetchFunction = fetch) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), timeoutMs);
    try {
        const response = await fetchFunction(url, { signal: controller.signal, cache: 'no-store' });
        if (!response.ok) return null;
        const saved = await response.json();
        return (saved && typeof saved === 'object') ? saved : null;
    } catch (error) {
        return null;
    } finally {
        clearTimeout(timer);
    }
}

export class DisplaySettings {
    // saved: the server's settings (controller) or null; send: sends a command to the server (controller) or null;
    // storage: the browser's localStorage (viewer) or null
    constructor({ saved = null, send = null, storage = null } = {}) {
        this._send = send;
        this._storage = storage;
        this._values = {};
        for (const name of Object.keys(DEFAULTS)) {
            let value = saved ? saved[name] : this._stored(name);
            this._values[name] = usable(name, value) ? value : DEFAULTS[name];
        }
    }

    _stored(name) {
        if (!this._storage) return undefined;
        let text = null;
        try { text = this._storage.getItem(STORAGE_KEYS[name]); } catch (error) { return undefined; }
        if (text === null) return undefined;
        if (typeof DEFAULTS[name] === 'boolean') return text === 'on';
        return text;
    }

    get(name) {
        return this._values[name];
    }

    set(name, value) {
        if (!usable(name, value) || this._values[name] === value) return;
        this._values[name] = value;
        if (this._send) {
            this._send({ display_setting: { name: name, value: value } });
        } else if (this._storage) {
            const text = typeof value === 'boolean' ? (value ? 'on' : 'off') : value;
            try { this._storage.setItem(STORAGE_KEYS[name], text); } catch (error) { /* storage blocked: not kept */ }
        }
    }
}
