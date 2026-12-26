'use strict';

import { units, mapUnit, mapFrom, mapTo, mapFineText, unitField } from './units.mjs';

export const VERSION = '1.0.2';

/*****************************************************************************
 * The volts, amps and manifold pressure settings in the Menu, for airspeedLimitsPanel.mjs, the same as the round
 * display's (EngineSettings.ino): the limits, the caution for an alternator that does not charge, and the calibrations.
 * They change one group of settings, "electrical" (aircraft_settings.py), in volts, amps and inches of mercury (the
 * manifold pressure shown in inches or hPa, units.mjs). A limit
 * that is off, and the current sensor's zero or scale that is not set, is null.
 *
 * The calibrations (the panel does them):
 *   - "Meter says" shows the reading; the number typed there is what a meter says, and meter() makes the setting of it.
 *   - a line with tap() takes its value from the reading when it is tapped: the current sensor's zero, and the manifold
 *     pressure's correction from the AIR module's pressure.
 *
 * Also the manifold pressure gauge (mapScale()). No drawing in here, so it can be tested alone.
 ****************************************************************************/
const YELLOW = 0xffff00, RED = 0xff0000;            // as engineDisplay.mjs
const COUNTS_LEAST = 50;        // the current must change the sensor's number this much for its scale (AMPS_COUNTS_LEAST)
const VOLTS_CORRECTION_MAX = 1, MAP_CORRECTION_MAX = 1.5;       // as aircraft_settings.py
const ZERO_MIN = 1500, ZERO_MAX = 2600, SCALE_MIN = 1, SCALE_MAX = 100, GAUGE_SPAN = 10;

const round = (value, places) => Number(value.toFixed(places)) + 0;     // (+ 0: never -0)
const signed = (value, places) => (value > 0 ? '+' : '') + value.toFixed(places);
const has = (engine, name) => !!engine && engine.rdac && engine[name] != null;

const volts = (name, label, mark, more) => ({ name, label, longLabel: 'Volts ' + label.toLowerCase(), mark, off: true, decimals: true,
                                              lowest: 8, highest: 18, step: 0.1, maxDigits: 4, format: (v) => Number(v).toFixed(1), ...more });
const amps = (name, label, mark) => ({ name, label, longLabel: 'Amps ' + label.toLowerCase(), mark, off: true, signed: true,
                                       lowest: -50, highest: 50, step: 1, maxDigits: 2, format: (v) => signed(Number(v), 0) });
const inches = (name, label, more = {}) => unitField(
    { name, label, longLabel: 'MAP ' + label.toLowerCase(), maxDigits: 4, from: mapFrom, to: (p) => mapTo(p, more.kept || 1), ...more }, {
        lowest: () => units.hpa ? Math.ceil(mapFrom(more.least || 0, 2)) : more.least || 0,
        highest: () => units.hpa ? Math.floor(mapFrom(70, 2)) : 70,
        step: () => units.hpa ? 1 : more.kept || 1,
        decimals: () => !units.hpa && !!more.kept,
    });

const VOLTS_FIELDS = [
    volts('volts_high_alarm', 'High alarm', RED),
    volts('volts_high_caution', 'High caution', YELLOW),
    volts('volts_low_caution', 'Low caution', YELLOW),
    volts('volts_low_alarm', 'Low alarm', RED),
];
const VOLTS_METER = {
    name: 'volts_correction', label: 'Meter says', longLabel: 'Volts correction', decimals: true, maxDigits: 5,
    format: (v) => signed(Number(v), 1) + ' V',
    live: (correction, engine) => has(engine, 'volts_measured') ? (engine.volts_measured + correction).toFixed(1) : '--.-',
    meter: (typed, engine) => round(typed - engine.volts_measured, 1),
    meterProblem: (typed, engine) => !has(engine, 'volts_measured') ? 'No volts are read now'
        : !(Math.abs(round(typed - engine.volts_measured, 1)) <= VOLTS_CORRECTION_MAX) ? 'The meter must be within 1 V of ' + engine.volts_measured.toFixed(1) : null,
};
const ALTERNATOR_FIELDS = [
    volts('alternator_below', 'Volts below', YELLOW, { longLabel: 'Alternator below', format: (v) => Number(v).toFixed(1) + ' V' }),
    { name: 'alternator_rpm', label: 'with RPM above', longLabel: 'Alternator RPM', indent: true, lowest: 500, highest: 6000, step: 50, maxDigits: 4 },
];
const AMPS_FIELDS = [
    amps('amps_high_alarm', 'High alarm', RED),
    amps('amps_high_caution', 'High caution', YELLOW),
    amps('amps_low_caution', 'Low caution', YELLOW),
    amps('amps_low_alarm', 'Low alarm', RED),
];
// how far the current moves the sensor's number from the zero on the page
const counts = (engine, values) => values.amps_zero === 'OFF' || !has(engine, 'amps_raw') ? null : Math.abs(engine.amps_raw - Number(values.amps_zero));
const AMPS_ZERO = {
    name: 'amps_zero', label: 'Set zero', longLabel: 'Amps zero', none: 'Not set', lowest: ZERO_MIN, highest: ZERO_MAX, step: 1,
    tap: (engine) => has(engine, 'amps_raw') ? Math.round(engine.amps_raw) : null,
    note: (engine) => has(engine, 'amps_raw') ? 'Take the sensor off the wire, then tap again' : 'No current sensor',
};
const AMPS_METER = {
    name: 'amps_scale', label: 'Meter says', longLabel: 'Amps scale', none: 'Not set', decimals: true, maxDigits: 5,
    format: (v) => Number(v).toFixed(2) + ' mA',
    live: (scale, engine, values) => {
        const n = counts(engine, values);
        return values.amps_zero === 'OFF' ? 'Zero first' : n === null || scale === null ? '--.-' : (n * scale / 1000).toFixed(1);
    },
    meter: (typed, engine, values) => round(typed * 1000 / counts(engine, values), 2),
    meterProblem: (typed, engine, values) => {
        const n = counts(engine, values);
        if (values.amps_zero === 'OFF') return 'Set the zero first';
        if (n === null) return 'No current sensor';
        if (n < COUNTS_LEAST) return 'Not enough current: switch on a load';
        const scale = typed * 1000 / n;
        return scale >= SCALE_MIN && scale <= SCALE_MAX ? null : 'That does not fit the sensor';
    },
};
const AMPS_DIRECTION = { name: 'amps_direction', label: 'Direction', longLabel: 'Amps direction', choices: { normal: 'Normal', reversed: 'Reversed' } };
const MAP_FIELDS = [
    inches('map_high_alarm', 'High alarm', { mark: RED, off: true, least: 10, kept: 0.5 }),
    inches('map_high_caution', 'High caution', { mark: YELLOW, off: true, least: 10, kept: 0.5 }),
    inches('map_gauge_top', 'Gauge top'),
    inches('map_gauge_bottom', 'Gauge bottom'),
];
const MAP_CORRECTION = unitField({
    name: 'map_correction', label: 'Correction', longLabel: 'MAP correction', signed: true, decimals: true, maxDigits: 4,
    from: (inches) => mapFrom(inches, 1), to: (p) => mapTo(p, 0.01), format: (v) => signed(Number(v), units.hpa ? 1 : 2),
}, {
    lowest: () => mapFrom(-MAP_CORRECTION_MAX, 1),
    highest: () => mapFrom(MAP_CORRECTION_MAX, 1),
    step: () => units.hpa ? 0.1 : 0.01,
});

/** Why the manifold pressure cannot be matched to the outside air now, or null */
export function matchProblem(engine) {
    if (!engine || !engine.rdac) return 'No engine data';
    if (engine.running) return 'Stop the engine first';
    if (engine.map_measured_inhg == null) return 'No manifold pressure';
    if (engine.outside_inhg == null) return 'No AIR module';
    return Math.abs(round(engine.outside_inhg - engine.map_measured_inhg, 2)) > MAP_CORRECTION_MAX ? 'Too far apart: check the sensor' : null;
}
const MATCH_AIR = {         // not a setting: a tap changes the correction
    name: 'match_air', target: 'map_correction', label: 'Match outside air',
    line: (engine) => has(engine, 'outside_inhg') ? mapFineText(engine.outside_inhg) : '--.--',
    tap: (engine) => matchProblem(engine) ? null : mapFrom(round(engine.outside_inhg - engine.map_measured_inhg, 2), 1),
    note: (engine) => matchProblem(engine),
};

/** Why the settings cannot be used together, or null (each one is already in its range) */
export function electricalProblem(v) {
    for (const fields of [VOLTS_FIELDS, AMPS_FIELDS, MAP_FIELDS.slice(0, 2)]) {     // (from the highest down)
        const on = fields.filter((f) => v[f.name] != null);
        for (let i = 1; i < on.length; i++) {
            if (v[on[i].name] >= v[on[i - 1].name]) return on[i - 1].label + ' must be above ' + on[i].label.toLowerCase();
        }
    }
    const high = v.volts_high_caution ?? v.volts_high_alarm;
    if (high != null && v.alternator_below != null && v.alternator_below >= high) return 'It must be below the high limits, ' + high.toFixed(1);
    return v.map_gauge_top - v.map_gauge_bottom < GAUGE_SPAN ? 'The gauge must cover ' + (units.hpa ? '339 hPa' : '10 in') + ' or more' : null;
}

const voltsNow = (engine) => (has(engine, 'volts') ? engine.volts.toFixed(1) : '--.-') + ' V';
const common = {
    group: 'electrical',
    unit: '',
    savedTitle: 'Settings',
    askText: 'Save these settings?',
    checkText: 'Check them once more.',
    hintText: 'Tap a line, then type it',
    doneText: 'The engine page now uses them.',
    extraKeys: ['Off'],
    differTitle: 'Volts, Amps, MAP',
    differFields: [...VOLTS_FIELDS, VOLTS_METER, ...ALTERNATOR_FIELDS, ...AMPS_FIELDS, AMPS_ZERO, AMPS_METER, AMPS_DIRECTION, ...MAP_FIELDS, MAP_CORRECTION],
    problem: electricalProblem,
};

export const VOLTS = {
    ...common, title: 'Volts', fields: [...VOLTS_FIELDS, VOLTS_METER], extraKeys: ['.', 'Off'],
    reading: (values, engine) => 'Reading now:   ' + voltsNow(engine),
};
export const ALTERNATOR = {
    ...common, title: 'Alternator', subtitle: 'Caution, not charging', fields: ALTERNATOR_FIELDS, extraKeys: ['.', 'Off'],
    reading: (values, engine) => 'Reading now:   ' + voltsNow(engine) + '     ' + (has(engine, 'rpm') ? Math.round(engine.rpm / 10) * 10 : '----') + ' RPM',
};
export const AMPS = {
    ...common, title: 'Amps', fields: AMPS_FIELDS, extraKeys: ['+/-', 'Off'],
    reading: (values, engine) => 'Reading now:   ' + (has(engine, 'amps') ? signed(Math.round(engine.amps) + 0, 0) : '---') +
        ' A     Low limits count with the engine off too',
};
export const AMPS_SENSOR = {
    ...common, title: 'Amps Sensor', fields: [AMPS_ZERO, AMPS_METER, AMPS_DIRECTION], extraKeys: ['.'],
    checkText: 'Direction: reversed if charging reads minus.',
    reading: (values, engine) => 'Sensor number now:   ' + (has(engine, 'amps_raw') ? Math.round(engine.amps_raw) : 'no sensor'),
};
export const MANIFOLD = {
    ...common, title: () => 'Manifold Pressure (' + (units.hpa ? 'hPa' : 'in Hg') + ')', fields: [...MAP_FIELDS, MATCH_AIR, MAP_CORRECTION], extraKeys: ['.', '+/-', 'Off'],
    keeps: [...MAP_FIELDS, MAP_CORRECTION],
    reading: (values, engine) => 'Reading now:   ' + (has(engine, 'map_measured_inhg')
        ? mapFineText(engine.map_measured_inhg + mapTo(Number(values.map_correction) || 0, 0.01)) : '--.--') + ' ' + mapUnit(),
};

/** The manifold pressure gauge (as setMapScale() on the round display) */
export function mapScale(v) {
    const [low, high, alarm, caution] = [v.map_gauge_bottom, v.map_gauge_top, v.map_high_alarm, v.map_high_caution]
        .map((inches) => inches == null ? null : mapFrom(inches));
    const from = Math.max(caution ?? high, low), to = Math.min(alarm ?? high, high);
    return { low, high, redLine: alarm != null && alarm >= low && alarm <= high ? alarm : null, tickEvery: units.hpa ? 100 : high - low > 40 ? 5 : 2,
             labelEvery: units.hpa ? 500 : 10, labelDivisor: 1, bands: from < to ? [[from, to, YELLOW]] : [] };
}
