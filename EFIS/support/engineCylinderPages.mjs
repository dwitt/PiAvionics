'use strict';

import { fFrom, fTo } from './engineOilPages.mjs';

export const VERSION = '1.0.0';

/*****************************************************************************
 * The cylinder settings in the Menu, for airspeedLimitsPanel.mjs, the same pages as the round display's
 * (EngineSettings.ino): the EGT and CHT limits, which of the RDAC's thermocouple inputs each probe is on, whether there
 * is one CHT probe for each cylinder or one for each head, the type of the CHT probes, and lean mode. They change one
 * group of settings, "cylinders" (aircraft_settings.py), kept on the Pi in degrees C and shown and typed here in
 * degrees F. A limit that is off, and a probe that is not fitted, is null.
 *
 * No input has two probes: when one is given an input that another has, the two trade places (the panel does it, for
 * the fields with trades). The CHT and the EGT probes share the inputs, so a page keeps all of them (keeps) and says
 * with listed() which to show for Save.
 *
 * Also the scales of the cylinder bars (cylinderScales()). No drawing in here, so it can be tested alone.
 ****************************************************************************/
const YELLOW = 0xffff00, RED = 0xff0000;            // as engineDisplay.mjs
const EGT_F_MAX = 1800, CHT_F_MAX = 600;
const NAMES = ['1  Back left', '2  Front left', '3  Back right', '4  Front right'];

const limit = (name, label, mark, highest) => ({ name, label, mark, off: true, lowest: 0, highest, step: 1, maxDigits: 4, from: fFrom, to: fTo });
const LIMIT_FIELDS = [
    limit('egt_high_alarm', 'EGT high alarm', RED, EGT_F_MAX),
    limit('egt_high_caution', 'EGT high caution', YELLOW, EGT_F_MAX),
    limit('cht_high_alarm', 'CHT high alarm', RED, CHT_F_MAX),
    limit('cht_high_caution', 'CHT high caution', YELLOW, CHT_F_MAX),
];

/** What the probe on an input reads now, "355 F" */
function probeNow(engine, input, typeJ) {
    if (input === null) return '';
    const readings = engine && engine.rdac ? (typeJ ? engine.tc_j_c : engine.tc_c) : null;
    return (readings && readings[input - 1] != null ? fFrom(readings[input - 1]) : '---') + ' F';
}

const probe = (name, label, longLabel) => ({
    name, label, longLabel, off: true, trades: true, lowest: 1, highest: 8, step: 1, prefix: 'TC ',
    now: (input, values, engine) => probeNow(engine, input, name.startsWith('cht') && values.cht_type === 'J'),
});
const EGT_FIELDS = NAMES.map((label, i) => probe('egt_tc_' + (i + 1), label, 'EGT ' + (i + 1)));
const CHT_FIELDS = NAMES.map((label, i) => probe('cht_tc_' + (i + 1), label, 'CHT ' + (i + 1)));
// with one CHT probe on each head
const HEAD_FIELDS = [probe('cht_tc_1', 'Left  (1, 2)', 'CHT left'), probe('cht_tc_2', 'Right  (3, 4)', 'CHT right')];
const CHT_KIND_FIELDS = [
    { name: 'cht_probes', label: 'Probes', longLabel: 'CHT probes', choices: { two_per_head: '2 per head', one_per_head: '1 per head' } },
    { name: 'cht_type', label: 'Probe type', longLabel: 'CHT', choices: { K: 'Type K', J: 'Type J' } },
];
const rise = (name, label) => ({ name, label, lowest: 5, highest: 30, step: 1, suffix: ' F', from: (c) => Math.round(c * 1.8),
                                 to: (f) => Math.round(f / 0.9) / 2 });
const LEAN_FIELDS = [rise('lean_rise', 'EGT rises at least'), rise('lean_drop', 'then drops')];

const chtFields = (values) => values.cht_probes === 'one_per_head' ? HEAD_FIELDS : CHT_FIELDS;

/** Why the cylinder settings cannot be used together, or null (each one is already in its range) */
export function cylindersProblem(v) {
    for (const name of ['egt', 'cht']) {
        const caution = v[name + '_high_caution'], alarm = v[name + '_high_alarm'];
        if (caution != null && alarm != null && caution >= alarm) return name.toUpperCase() + ' high alarm must be above high caution';
    }
    return null;
}

/** The hottest of the values (EGT or CHT, null for none) as its place, -1 without any */
function hottest(values) {
    let best = -1;
    values.forEach((value, i) => { if (value != null && (best < 0 || value > values[best])) best = i; });
    return best;
}

function hottestNow(engine) {
    const text = (name, values, names) => {
        const i = engine && engine.rdac ? hottest(values) : -1;
        return name + ' ' + (i < 0 ? '---' : names[i] + '  ' + fFrom(values[i]));
    };
    return 'Hottest now:   ' + text('EGT', engine && engine.egt_c, '1234') + '     ' +
        text('CHT', engine && engine.cht_c, engine && engine.cht_heads ? 'LR' : '1234');
}

const common = {
    group: 'cylinders',
    unit: '',
    savedTitle: 'Cylinder settings',
    askText: 'Save these settings?',
    checkText: 'Check them against the engine manual.',
    hintText: 'Tap a line, then type it',
    doneText: 'The engine page now uses them.',
    extraKeys: ['Off'],
    differTitle: 'Cylinders',
    differFields: [...LIMIT_FIELDS, ...EGT_FIELDS, ...CHT_KIND_FIELDS, ...CHT_FIELDS, ...LEAN_FIELDS],
    problem: cylindersProblem,
};
const probes = {
    ...common,
    keeps: [...EGT_FIELDS, ...CHT_KIND_FIELDS, ...CHT_FIELDS],
    listed: (values) => [...EGT_FIELDS, ...CHT_KIND_FIELDS, ...chtFields(values)],
    checkText: 'Warm each probe to check them.',
    reading: () => 'Warm a probe to see which line moves',
};

export const CYLINDER_LIMITS = { ...common, title: 'Cylinder Limits (F)', fields: LIMIT_FIELDS, reading: (values, engine) => hottestNow(engine) };
export const EGT_PROBES = { ...probes, title: 'EGT Probes', fields: EGT_FIELDS };
export const CHT_PROBES = { ...probes, title: 'CHT Probes', fieldsFor: (values) => [...CHT_KIND_FIELDS, ...chtFields(values)] };
export const LEAN_MODE = { ...common, title: 'Lean Mode', subtitle: 'An EGT has peaked when it', fields: LEAN_FIELDS, extraKeys: [] };

/** The scales of the bars in degrees F, as barScale() on the round display: from low to the red line, which is at the
 *  high alarm, or with that off (alarm false) at the built-in one. caution: null when off */
export function cylinderScales(v) {
    const scale = (name, builtIn, low) => {
        const alarm = v[name + '_high_alarm'], caution = v[name + '_high_caution'];
        const red = alarm != null ? fFrom(alarm) : caution == null ? builtIn : Math.max(builtIn, fFrom(caution));
        return { low: Math.min(low, red - 100), red, alarm: alarm != null, caution: caution == null ? null : fFrom(caution) };
    };
    return { egt: scale('egt', 1400, 700), cht: scale('cht', 450, 100) };
}
