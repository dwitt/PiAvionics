'use strict';

import { rpmScale } from './engineSpeedPages.mjs';
import { oilPScale, oilTScale } from './engineOilPages.mjs';
import { cylinderScales } from './engineCylinderPages.mjs';
import { mapScale } from './engineElectricalPages.mjs';
import { fuelText } from './engineFuelPage.mjs';
import { units, tempUnit, tempFrom, oilPFrom, oilPText, oilPUnit, mapFrom, mapText, mapUnit } from './units.mjs';

export const VERSION = '1.0.6';

/*****************************************************************************
 * What the page shows, in the units chosen (units.mjs), from the server's engine facts (engine_data.py) and the
 * OAT (degrees C, null when not valid). A value is null when it is missing.
 * An oil value past the end of its sender's range is the end of the range, with
 * 'LO' or 'HI' to show in place of the number (oilPOffScale, oilTOffScale).
 * With one CHT probe on each head (chtHeads) cht has the left and the right head's, and then two nulls.
 * The annunciations are in the round display's order (EngineDisplay.ino):
 * alarms, failed senders, cautions.
 * @param {object} facts "engine" from the server (null or undefined: none yet)
 * @param {number} oat
 * @param {object} settings the aircraft settings (engine_speed, oil_pressure, oil_temperature, cylinders, electrical), for the gauges; one that
 *                 is missing: the gauge's built-in scale
 ****************************************************************************/
export function engineView(facts, oat, settings) {
    const { engine_speed: speed, oil_pressure: oilP, oil_temperature: oilT, cylinders, electrical, fuel } = settings || {};
    const scales = { rpmScale: speed ? rpmScale(speed) : null, oilPScale: oilP ? oilPScale(oilP) : null, oilTScale: oilT ? oilTScale(oilT) : null,
                     mapScale: electrical ? mapScale(electrical) : null,
                     cylinderScales: cylinders ? cylinderScales(cylinders) : null,
                     chtHeads: cylinders ? cylinders.cht_probes === 'one_per_head' : false };
    const f = (c) => c == null ? null : tempFrom(c);
    const shown = { tempUnit: '°' + tempUnit(), oilPUnit: oilPUnit().toUpperCase(), mapUnit: units.hpa ? '' : mapUnit().toUpperCase(),    // (no room for HPA)
                    fuel: fuelText(facts, fuel) };
    const none = [null, null, null, null];
    const no = [false, false, false, false];
    if (!facts || !facts.rdac) {
        return {
            rdac: false, map: null, mapLevel: 0, rpm: null, rpmLevel: 0, ...scales, ...shown,
            egt: none, maxEgt: none, cht: none, maxCht: none, egtLevel: [0, 0, 0, 0], chtLevel: [0, 0, 0, 0],
            egtFailed: no, chtFailed: no,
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
    const single = (level, name, wanted) => { if (level == wanted) alerts.push({ text: name, level: wanted }); };
    // a group (EGT or CHT): the name and the cylinders at this level, "CHT 2 3"
    const group = (name, list, wanted) => {
        const cylinders = [];
        list.forEach((level, i) => { if (level == wanted) cylinders.push(i + 1); });
        if (cylinders.length > 0) alerts.push({ text: name + ' ' + cylinders.join(' '), level: wanted });
    };
    const cht = (wanted) => {
        const heads = ['LEFT', 'RIGHT'].filter((name, i) => levels.cht[i] == wanted);
        if (!facts.cht_heads) group('CHT', levels.cht, wanted);
        else if (heads.length > 0) alerts.push({ text: 'CHT ' + (heads.length > 1 ? 'BOTH' : heads[0]), level: wanted });
    };
    single(levels.oil_p, 'OIL PRESS', 2);
    single(levels.oil_t, 'OIL TEMP', 2);
    cht(2);
    group('EGT', levels.egt, 2);
    single(levels.rpm, 'RPM', 2);
    single(levels.volts, 'VOLTS', 2);
    single(levels.amps, 'AMPS', 2);
    single(levels.map, 'MAP', 2);
    if (failed.oil_p) alerts.push({ text: 'OIL P SENDER', level: 1 });
    if (failed.oil_t) alerts.push({ text: 'OIL T SENDER', level: 1 });
    for (let i = 0; i < 4; i++) {
        if (failed.egt[i]) alerts.push({ text: 'EGT ' + (i + 1) + ' PROBE', level: 1 });
        if (failed.cht[i]) alerts.push({ text: 'CHT ' + (facts.cht_heads ? 'LR'[i] : i + 1) + ' PROBE', level: 1 });
    }
    single(levels.oil_p, 'OIL PRESS', 1);
    single(levels.oil_t, 'OIL TEMP', 1);
    cht(1);
    group('EGT', levels.egt, 1);
    single(levels.rpm, 'RPM', 1);
    single(levels.volts, 'VOLTS', 1);
    single(levels.amps, 'AMPS', 1);
    single(levels.map, 'MAP', 1);
    return {
        rdac: true,
        map: facts.map_inhg == null ? null : mapFrom(facts.map_inhg, 1), mapText: facts.map_inhg == null ? null : mapText(facts.map_inhg),
        mapLevel: levels.map, rpm: facts.rpm, rpmLevel: levels.rpm, ...scales, ...shown, chtHeads: !!facts.cht_heads,
        egt: facts.egt_c.map(f), maxEgt: facts.max_egt_c.map(f),
        cht: facts.cht_c.map(f), maxCht: facts.max_cht_c.map(f),
        egtLevel: levels.egt, chtLevel: levels.cht, egtFailed: failed.egt, chtFailed: failed.cht,
        oilP: facts.oil_p_bar == null ? null : oilPFrom(facts.oil_p_bar), oilPText: facts.oil_p_bar == null ? null : oilPText(facts.oil_p_bar),
        oilPLevel: levels.oil_p,
        oilPFailed: failed.oil_p,
        oilT: f(facts.oil_t_c), oilTLevel: levels.oil_t, oilTFailed: failed.oil_t,
        oilPOffScale: offScale('oil_p'), oilTOffScale: offScale('oil_t'),
        volts: facts.volts == null ? null : Math.round(facts.volts * 10) / 10, voltsLevel: levels.volts,
        amps: facts.amps == null ? null : Math.round(facts.amps) + 0, ampsLevel: levels.amps,
        flightMinutes: Math.floor(facts.running_s / 60), oat: oat,
        alerts: alerts,
    };
}
