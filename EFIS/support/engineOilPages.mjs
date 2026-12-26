'use strict';

import { units, tempUnit, tempFrom, tempTo, oilPUnit, oilPFrom, oilPTo, oilPText, unitField, degreesField } from './units.mjs';

export const VERSION = '1.0.2';

/*****************************************************************************
 * The oil settings in the Menu, for airspeedLimitsPanel.mjs, the same pages as the round display's
 * (EngineSettings.ino): the pressure and temperature limits, the cold oil cautions, the senders and the gauges' ends,
 * and the points of a custom sender. They change four groups of settings, kept on the Pi (aircraft_settings.py) in
 * bar and degrees C, and shown and typed here in the units chosen (units.mjs): a field's from() and to() convert it. A limit
 * that is off is null. The checks are the server's (check_oil_pressure and the others), so the page says what is wrong
 * before Save. Also the oil gauges made from the settings (oilPScale(), oilTScale()). No drawing in here, so it can be
 * tested alone.
 ****************************************************************************/
const OHMS_MAX = 5000, POINTS = 5;
const OIL_P_SPAN = 1.37, OIL_T_SPAN = 27.5;                     // 20 psi, 50 F (as aircraft_settings.py)
const GREEN = 0x08a040, YELLOW = 0xffff00, RED = 0xff0000;     // as engineDisplay.mjs

const pressureField = (name, label, more, suffix, least = 0) => unitField({ name, label, from: oilPFrom, to: oilPTo, maxDigits: 4, ...more }, {
    lowest: () => units.bar ? least / 10 : least,
    highest: () => units.bar ? 10.3 : 150,
    step: () => units.bar ? 0.1 : 1,
    decimals: () => units.bar,
    suffix: () => suffix ? ' ' + oilPUnit() : '',
    format: () => units.bar ? (v) => Number(v).toFixed(1) + (suffix ? ' bar' : '') : undefined,
});
const degrees = (name, label, more, suffix) => degreesField({ name, label, step: 1, from: tempFrom, to: tempTo, ...more }, 350, 176, suffix);
// (0 F is the lowest in F: only C goes below zero)
const belowZero = (field) => unitField(field, { signed: () => !units.fahrenheit });
const pressureLimit = (name, label, mark) => pressureField(name, label, { mark, off: true }, false, 1);
const degreesLimit = (name, label, mark, more, suffix) => degrees(name, label, { mark, off: true, ...more }, suffix);

const OIL_P_FIELDS = [
    pressureLimit('high_alarm', 'High alarm', RED),
    pressureLimit('high_caution', 'High caution', YELLOW),
    pressureLimit('low_caution', 'Low caution', YELLOW),
    pressureLimit('low_alarm', 'Low alarm', RED),
];
const OIL_P_SENDER_FIELDS = [
    { name: 'sender', label: 'Sender', choices: { vdo_2: 'VDO 2 bar', vdo_5: 'VDO 5 bar', vdo_10: 'VDO 10 bar', custom: 'Custom' } },
    pressureField('gauge_top', 'Gauge top'),
    pressureField('gauge_bottom', 'Gauge bottom'),
];
const OIL_T_FIELDS = [
    degreesLimit('high_alarm', 'High alarm', RED),
    degreesLimit('high_caution', 'High caution', YELLOW),
];
const COLD_FIELDS = [
    belowZero(degreesLimit('takeoff_below', 'Take-off: below', YELLOW, { longLabel: 'Take-off below' }, true)),
    { name: 'takeoff_rpm', label: 'with RPM above', longLabel: 'Take-off RPM', indent: true, lowest: 500, highest: 6000, step: 50, maxDigits: 4 },
    belowZero(degreesLimit('running_below', 'Running: below', YELLOW, { longLabel: 'Running below' }, true)),
    { name: 'running_minutes', label: 'longer than', longLabel: 'Running time', indent: true, lowest: 1, highest: 60, step: 1, suffix: ' min' },
];
const OIL_T_SENDER_FIELDS = [
    { name: 'sender', label: 'Sender', choices: { vdo_120: 'VDO 120 C', vdo_150: 'VDO 150 C', custom: 'Custom' } },
    belowZero(degrees('gauge_top', 'Gauge top')),
    belowZero(degrees('gauge_bottom', 'Gauge bottom')),
];
// two fields a line: the resistance and the reading
const points = (reading, name) => [1, 2, 3, 4, 5].flatMap((i) => [
    { name: 'ohms_' + i, label: 'Point ' + i, lowest: 0.1, highest: OHMS_MAX, step: 0.1, maxDigits: 6, decimals: true, suffix: ' ohm' },
    reading(name + '_' + i, 'Point ' + i, {}, true),
]);

/** The first two of the settings that are on and not in order, as "High alarm must be above high caution", or null.
 *  fields: from the highest down */
function outOfOrder(v, fields) {
    let before = null;
    for (const f of [...fields].reverse()) {
        if (v[f.name] == null) continue;
        if (before && v[f.name] <= v[before.name]) return f.label + ' must be above ' + before.label.toLowerCase();
        before = f;
    }
    return null;
}

/** Why the oil pressure settings cannot be used together, or null (each one is already in its range) */
export function oilPressureProblem(v) {
    const problem = outOfOrder(v, OIL_P_FIELDS);
    if (problem) return problem;
    return Math.round((v.gauge_top - v.gauge_bottom) * 100) < Math.round(OIL_P_SPAN * 100) ? 'The gauge must cover ' + (units.bar ? '1.4 bar' : '20 psi') + ' or more' : null;
}

/** The same for the oil temperature: the two cold limits are below the high ones */
export function oilTemperatureProblem(v) {
    const problem = outOfOrder(v, OIL_T_FIELDS);
    if (problem) return problem;
    const high = OIL_T_FIELDS[v.high_caution != null ? 1 : 0];
    for (const [name, label] of [['takeoff_below', 'the take-off limit'], ['running_below', 'the running limit']]) {
        if (v[high.name] != null && v[name] != null && v[name] >= v[high.name]) return high.label + ' must be above ' + label;
    }
    return v.gauge_top - v.gauge_bottom < OIL_T_SPAN ? 'The gauge must cover ' + (units.fahrenheit ? '50 F' : '28 C') + ' or more' : null;
}

/** True if a custom sender's points make a curve: in the order of the resistance the reading rises, or falls, all the
 *  way (engine_data.sender_curve()) */
export function pointsMakeCurve(v, name) {
    const curve = [];
    for (let i = 1; i <= POINTS; i++) curve.push([v['ohms_' + i], v[name + '_' + i]]);
    curve.sort((a, b) => a[0] - b[0]);
    const steps = curve.slice(1).map((p, i) => [p[0] - curve[i][0], p[1] - curve[i][1]]);
    return steps.every((s) => s[0] > 0) && (steps.every((s) => s[1] > 0) || steps.every((s) => s[1] < 0));
}

/** What the sender reads now, as "Reading now:   120 ohm = 45 psi" */
function readingNow(engine, pressure, withOhms) {
    const unit = ' ' + (pressure ? oilPUnit() : tempUnit());
    const value = engine && engine.rdac ? (pressure ? engine.oil_p_bar : engine.oil_t_c) : null;
    const name = pressure ? 'oil_p' : 'oil_t';
    const offScale = engine && engine.off_scale && engine.off_scale[name];
    const text = value == null ? '---' + unit : offScale ? offScale.toUpperCase() : (pressure ? oilPText(value) : tempFrom(value)) + unit;
    if (!withOhms) return 'Reading now:   ' + text;
    const ohms = engine && engine.rdac && engine.oil_ohms ? engine.oil_ohms[name] : null;
    return 'Reading now:   ' + (ohms == null ? '---' : ohms.toFixed(ohms < 100 ? 1 : 0)) + ' ohm  =  ' + text;
}

const common = {
    unit: '',
    askText: 'Save these settings?',
    checkText: 'Check them against the engine manual.',
    hintText: 'Tap a line, then type it',
    extraKeys: ['Off'],
};
// (bar has a decimal)
const pressureKeys = () => units.bar ? ['.', 'Off'] : ['Off'];
const pressure = {
    ...common,
    group: 'oil_pressure',
    savedTitle: 'Oil pressure settings',
    doneText: 'The oil pressure gauge now uses them.',
    differTitle: () => 'Oil Pressure (' + oilPUnit() + ')',
    differFields: [...OIL_P_FIELDS, ...OIL_P_SENDER_FIELDS],
    problem: oilPressureProblem,
    extraKeys: pressureKeys,
};
// (the +/- key only in C, with the keys a page has anyway)
const temperatureKeys = (before, after) => () => units.fahrenheit ? [...before, ...after] : [...before, '+/-', ...after];
const temperature = {
    ...common,
    group: 'oil_temperature',
    savedTitle: 'Oil temperature settings',
    doneText: 'The oil temperature gauge now uses them.',
    differTitle: () => 'Oil Temperature (' + tempUnit() + ')',
    differFields: [...OIL_T_FIELDS, ...COLD_FIELDS, ...OIL_T_SENDER_FIELDS],
    problem: oilTemperatureProblem,
};
const custom = {
    ...common,
    columns: 2,
    checkText: 'Check them against the sender\'s data.',
    hintText: 'Tap a number, then type it',
    extraKeys: ['.'],
    problem: () => null,
};
const NO_CURVE = 'No reading: the points make no curve';

export const OIL_PRESSURE = {
    ...pressure, title: () => 'Oil Pressure (' + oilPUnit() + ')', fields: OIL_P_FIELDS,
    reading: (values, engine) => readingNow(engine, true, false),
};
export const OIL_P_SENDER = {
    ...pressure, title: 'Oil Pressure Sender', fields: OIL_P_SENDER_FIELDS, extraKeys: () => units.bar ? ['.'] : [],
    reading: (values, engine) => readingNow(engine, true, true),
};
export const OIL_TEMPERATURE = {
    ...temperature, title: () => 'Oil Temperature (' + tempUnit() + ')', fields: OIL_T_FIELDS,
    reading: (values, engine) => readingNow(engine, false, false),
};
export const COLD_OIL = {
    ...temperature, title: 'Cold Oil', subtitle: 'Caution, oil too cold for', fields: COLD_FIELDS, extraKeys: temperatureKeys([], ['Off']),
    reading: (values, engine) => readingNow(engine, false, false) +
        '     ' + (engine && engine.rdac && engine.rpm != null ? Math.round(engine.rpm / 10) * 10 : '----') + ' RPM',
};
export const OIL_T_SENDER = {
    ...temperature, title: 'Oil Temperature Sender', fields: OIL_T_SENDER_FIELDS, extraKeys: temperatureKeys([], []),
    reading: (values, engine) => readingNow(engine, false, true),
};
export const OIL_P_POINTS = {
    ...custom, group: 'oil_pressure_points', title: 'Pressure Points', savedTitle: 'Pressure points',
    doneText: 'The custom oil pressure sender uses them.', fields: points(pressureField, 'bar'),
    warning: (v) => pointsMakeCurve(v, 'bar') ? null : NO_CURVE,
    reading: (values, engine) => readingNow(engine, true, true),
};
export const OIL_T_POINTS = {
    ...custom, group: 'oil_temperature_points', title: 'Temperature Points', savedTitle: 'Temperature points',
    doneText: 'The custom oil temperature sender uses them.', extraKeys: temperatureKeys(['.'], []),
    fields: points((...field) => belowZero(degrees(...field)), 'c'),
    warning: (v) => pointsMakeCurve(v, 'c') ? null : NO_CURVE,
    reading: (values, engine) => readingNow(engine, false, true),
};

/** A gauge's bands from low to high; the ones that are off (null ends) are left out */
function bandsOf(low, high, wanted) {
    return wanted.map(([from, to, colour]) => [Math.max(from, low), Math.min(to, high), colour]).filter(([from, to]) => from < to);
}
const shown = (value, from) => value == null ? null : from(value);

/** The oil pressure gauge, in the units shown (as setOilScales() on the round display) */
export function oilPScale(v) {
    const [lowAlarm, lowCaution, highCaution, highAlarm] =
        ['low_alarm', 'low_caution', 'high_caution', 'high_alarm'].map((name) => shown(v[name], oilPFrom));
    const low = oilPFrom(v.gauge_bottom), high = oilPFrom(v.gauge_top), wanted = [];
    if (lowAlarm != null) wanted.push([low, lowAlarm, RED]);
    if (lowCaution != null) wanted.push([lowAlarm ?? low, lowCaution, YELLOW]);
    wanted.push([lowCaution ?? lowAlarm ?? low, highCaution ?? highAlarm ?? high, GREEN]);
    if (highCaution != null) wanted.push([highCaution, highAlarm ?? high, YELLOW]);
    if (highAlarm != null) wanted.push([highAlarm, high, RED]);
    return { low, high, bands: bandsOf(low, high, wanted) };
}

/** The oil temperature gauge, in the units shown. The green starts at the lowest for running, or at the gauge's bottom when
 *  that is off */
export function oilTScale(v) {
    const [green, caution, alarm] = ['running_below', 'high_caution', 'high_alarm'].map((name) => shown(v[name], tempFrom));
    const low = tempFrom(v.gauge_bottom), high = tempFrom(v.gauge_top), wanted = [];
    wanted.push([green ?? low, caution ?? alarm ?? high, GREEN]);
    if (caution != null) wanted.push([caution, alarm ?? high, YELLOW]);
    if (alarm != null) wanted.push([alarm, high, RED]);
    return { low, high, bands: bandsOf(low, high, wanted) };
}
