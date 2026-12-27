'use strict';

import { rpmScale } from './engineSpeedPages.mjs';
import { oilPScale, oilTScale } from './engineOilPages.mjs';
import { cylinderScales } from './engineCylinderPages.mjs';
import { mapScale } from './engineElectricalPages.mjs';
import { fuelText } from './engineFuelPage.mjs';
import { localTime } from './engineTimesPages.mjs';
import { units, tempUnit, tempFrom, riseFrom, oilPFrom, oilPText, oilPUnit, mapFrom, mapText, mapUnit } from './units.mjs';

export const VERSION = '1.0.9';

/*****************************************************************************
 * What the page shows, in the units chosen (units.mjs), from the server's engine facts (engine_data.py) and the
 * OAT (degrees C, null when not valid). A value is null when it is missing.
 * An oil value past the end of its sender's range is the end of the range, with
 * 'LO' or 'HI' to show in place of the number (oilPOffScale, oilTOffScale).
 * With one CHT probe on each head (chtHeads) cht has the left and the right head's, and then two nulls.
 * The annunciations are in the round display's order (EngineDisplay.ino):
 * alarms, failed senders, cautions. An alarm not acknowledged yet
 * flashes: its annunciation (flash) and its digits (flash.rpm and so on; egt and cht: one for each probe).
 * @param {object} facts "engine" from the server (null or undefined: none yet)
 * @param {number} oat
 * @param {object} settings the aircraft settings (engine_speed, oil_pressure, oil_temperature, cylinders, electrical), for the gauges; one that
 *                 is missing: the gauge's built-in scale
 * @param {object} utc {hour, minute}, null when not known, for the Timers page
 ****************************************************************************/
export function engineView(facts, oat, settings, utc = null) {
    const { engine_speed: speed, oil_pressure: oilP, oil_temperature: oilT, cylinders, electrical, fuel, clock } = settings || {};
    const scales = { rpmScale: speed ? rpmScale(speed) : null, oilPScale: oilP ? oilPScale(oilP) : null, oilTScale: oilT ? oilTScale(oilT) : null,
                     mapScale: electrical ? mapScale(electrical) : null,
                     cylinderScales: cylinders ? cylinderScales(cylinders) : null,
                     chtHeads: cylinders ? cylinders.cht_probes === 'one_per_head' : false };
    const f = (c) => c == null ? null : tempFrom(c);
    const shown = { tempUnit: '°' + tempUnit(), oilPUnit: oilPUnit().toUpperCase(), mapUnit: units.hpa ? '' : mapUnit().toUpperCase(),    // (no room for HPA)
                    fuel: fuelText(facts, fuel), timers: timers(facts, utc, clock), flight: thisFlight(facts) };
    const none = [null, null, null, null];
    const no = [false, false, false, false];
    if (!facts || !facts.rdac) {
        return {
            rdac: false, map: null, mapLevel: 0, rpm: null, rpmLevel: 0, ...scales, ...shown,
            egt: none, maxEgt: none, cht: none, maxCht: none, egtLevel: [0, 0, 0, 0], chtLevel: [0, 0, 0, 0],
            egtFailed: no, chtFailed: no, egtOff: no, chtOff: no, flash: {}, egtSpread: null, chtSpread: null,
            oilP: null, oilPLevel: 0, oilPFailed: false, oilT: null, oilTLevel: 0, oilTFailed: false,
            oilPOffScale: null, oilTOffScale: null,
            volts: null, voltsLevel: 0, amps: null, ampsLevel: 0,
            flightMinutes: facts ? Math.floor(facts.running_s / 60) : 0, oat: oat,
            alerts: [{ text: 'NO ENGINE DATA', level: 2 }],
        };
    }
    const levels = facts.levels, failed = facts.failed;
    const offScale = (name) => facts.off_scale && facts.off_scale[name] ? facts.off_scale[name].toUpperCase() : null;
    const alerts = [];
    const acked = facts.acked || {};
    const flash = {};           // an alarm, and not acknowledged
    for (const [key, level] of Object.entries(levels)) {
        flash[key] = Array.isArray(level) ? level.map((x, i) => x == 2 && !(acked[key] && acked[key][i])) : level == 2 && !acked[key];
    }
    const add = (text, level, flashing) => alerts.push(level == 2 && flashing ? { text: text, level: level, flash: true } : { text: text, level: level });
    const single = (key, name, wanted) => { if (levels[key] == wanted) add(name, wanted, flash[key]); };
    // a group (EGT or CHT): the name and the cylinders at this level, "CHT 2 3"
    const group = (key, name, wanted) => {
        const probes = levels[key].flatMap((level, i) => level == wanted ? [i] : []);
        if (probes.length == 0) return;
        let which = probes.map((i) => i + 1).join(' ');
        if (key == 'cht' && facts.cht_heads) which = probes.length > 1 ? 'BOTH' : ['LEFT', 'RIGHT'][probes[0]];
        add(name + ' ' + which, wanted, probes.some((i) => flash[key][i]));
    };
    single('oil_p', 'OIL PRESS', 2);
    single('oil_t', 'OIL TEMP', 2);
    group('cht', 'CHT', 2);
    group('egt', 'EGT', 2);
    single('rpm', 'RPM', 2);
    single('volts', 'VOLTS', 2);
    single('amps', 'AMPS', 2);
    single('map', 'MAP', 2);
    if (failed.oil_p) alerts.push({ text: 'OIL P SENDER', level: 1 });
    if (failed.oil_t) alerts.push({ text: 'OIL T SENDER', level: 1 });
    for (let i = 0; i < 4; i++) {
        if (failed.egt[i]) alerts.push({ text: 'EGT ' + (i + 1) + ' PROBE', level: 1 });
        if (failed.cht[i]) alerts.push({ text: 'CHT ' + (facts.cht_heads ? 'LR'[i] : i + 1) + ' PROBE', level: 1 });
    }
    single('oil_p', 'OIL PRESS', 1);
    single('oil_t', 'OIL TEMP', 1);
    group('cht', 'CHT', 1);
    group('egt', 'EGT', 1);
    single('rpm', 'RPM', 1);
    single('volts', 'VOLTS', 1);
    single('amps', 'AMPS', 1);
    single('map', 'MAP', 1);
    return {
        rdac: true,
        map: facts.map_inhg == null ? null : mapFrom(facts.map_inhg, 1), mapText: facts.map_inhg == null ? null : mapText(facts.map_inhg),
        mapLevel: levels.map, rpm: facts.rpm, rpmLevel: levels.rpm, ...scales, ...shown, chtHeads: !!facts.cht_heads,
        egt: facts.egt_c.map(f), maxEgt: facts.max_egt_c.map(f),
        cht: facts.cht_c.map(f), maxCht: facts.max_cht_c.map(f),
        egtLevel: levels.egt, chtLevel: levels.cht, egtFailed: failed.egt, chtFailed: failed.cht,
        egtOff: facts.egt_off || no, chtOff: facts.cht_off || no, egtSpread: spread(facts.egt_c), chtSpread: spread(facts.cht_c),
        oilP: facts.oil_p_bar == null ? null : oilPFrom(facts.oil_p_bar), oilPText: facts.oil_p_bar == null ? null : oilPText(facts.oil_p_bar),
        oilPLevel: levels.oil_p,
        oilPFailed: failed.oil_p,
        oilT: f(facts.oil_t_c), oilTLevel: levels.oil_t, oilTFailed: failed.oil_t,
        oilPOffScale: offScale('oil_p'), oilTOffScale: offScale('oil_t'),
        volts: facts.volts == null ? null : Math.round(facts.volts * 10) / 10, voltsLevel: levels.volts,
        amps: facts.amps == null ? null : Math.round(facts.amps) + 0, ampsLevel: levels.amps,
        flightMinutes: Math.floor(facts.running_s / 60), oat: oat,
        alerts: alerts, flash: flash,
    };
}

// The hottest minus the coolest of the ones with a value, null with fewer than two
function spread(celsius) {
    const known = celsius.filter((c) => c != null);
    return known.length < 2 ? null : riseFrom(Math.max(...known) - Math.min(...known));
}

// The Timers page's left side, in the round display's order. reset: the name of the one the knob can reset (TIMER_CHOICES)
function timers(facts, utc, clock) {
    const two = (n) => String(n).padStart(2, '0');
    const time = (t) => t && t.hour != null && t.minute != null ? two(t.hour) + ':' + two(t.minute) : '--:--';
    const minutes = facts ? Math.floor(facts.running_s / 60) : null;
    const left = facts ? facts.oil_change_in : null;
    return [
        { name: 'FLIGHT', text: minutes == null ? '-:--' : Math.floor(minutes / 60) + ':' + two(minutes % 60), reset: 'flight' },
        // (rounded down, as on the settings pages)
        { name: 'ENGINE', text: facts && facts.hours != null ? (Math.floor(facts.hours * 10 + 1e-6) / 10).toFixed(1) : '---' },
        { name: 'OIL CHG', text: left == null ? '---' : left.toFixed(1), reset: 'oil_change', late: left != null && left <= 0 },
        { name: 'UTC', text: time(utc) },
        { name: 'LOCAL', text: time(localTime(utc, clock || {})) },
    ];
}

// And its right side: this flight's highest and lowest
function thisFlight(facts) {
    const f = facts || {};
    const row = (name, kind, value, text) => ({ name, kind, text: value == null ? '---' : text(value) });
    const highest = (values) => (values || []).reduce((best, v, i) => v != null && (best < 0 || v > values[best]) ? i : best, -1);
    const temp = (c) => String(tempFrom(c));
    const e = highest(f.max_egt_c), c = highest(f.max_cht_c);
    return [
        row('RPM', 'MAX', f.max_rpm || null, (v) => String(Math.round(v / 10) * 10)),
        row('OIL P', 'MIN', f.min_oil_p_bar, oilPText),
        row('OIL T', 'MAX', f.max_oil_t_c, temp),
        row('CHT' + (c < 0 ? '' : ' ' + (f.cht_heads ? 'LR'[c] : c + 1)), 'MAX', c < 0 ? null : f.max_cht_c[c], temp),
        row('EGT' + (e < 0 ? '' : ' ' + (e + 1)), 'MAX', e < 0 ? null : f.max_egt_c[e], temp),
        row('VOLTS', 'MIN', f.min_volts, (v) => v.toFixed(1)),
    ];
}
