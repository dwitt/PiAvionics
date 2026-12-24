'use strict';

export const VERSION = '1.0.0';

/*****************************************************************************
 * The engine speed settings in the Menu, for airspeedLimitsPanel.mjs: the RPM limits (ENGINE_SPEED), and the RPM
 * sensors and the gauge's ends (ENGINE_SENSORS). The two pages change one group of settings, "engine_speed", kept on
 * the Pi (aircraft_settings.py) and shared with the round display, which has the same pages (EngineSettings.ino).
 * A limit that is off is null. The checks are check_engine_speed's, so the page says what is wrong before Save.
 * Also the RPM gauge made from the settings (rpmScale()). No drawing in here, so it can be tested alone.
 ****************************************************************************/
const RPM_STEP = 50, RPM_MAX = 6000, GAUGE_SPAN = 1000, PULSES_MAX = 200;
const GREEN = 0x08a040, YELLOW = 0xffff00, RED = 0xff0000;     // as engineDisplay.mjs

const rpm = (name, label, mark, lowest = RPM_STEP, off = true) =>
    ({ name, label, mark, off, lowest, highest: RPM_MAX, step: RPM_STEP, maxDigits: 4 });
const SPEED_FIELDS = [
    rpm('high_alarm', 'High alarm', RED),
    rpm('high_caution', 'High caution', YELLOW),
    rpm('green_from', 'Green from', GREEN, 0),
    rpm('low_caution', 'Low caution', YELLOW),
    rpm('low_alarm', 'Low alarm', RED),
];
const SENSOR_FIELDS = [
    { name: 'pulses_1', label: 'RPM 1 pulses/rev', lowest: 0.5, highest: PULSES_MAX, step: 0.5, maxDigits: 5, decimals: true },
    { name: 'pulses_2', label: 'RPM 2 pulses/rev', off: true, lowest: 0.5, highest: PULSES_MAX, step: 0.5, maxDigits: 5, decimals: true },
    { name: 'show', label: 'Show', choices: { rpm1: 'RPM 1', rpm2: 'RPM 2', highest: 'Highest' } },
    rpm('gauge_top', 'Gauge top', null, 0, false),
    rpm('gauge_bottom', 'Gauge bottom', null, 0, false),
];

/** Why the settings cannot be used together, or null (each one is already in its range) */
export function engineSpeedProblem(v) {
    if (v.show === 'rpm2' && v.pulses_2 == null) return 'RPM 2 is off, so it cannot be shown';
    let before = null;
    for (const f of [...SPEED_FIELDS].reverse()) {
        if (v[f.name] == null) continue;
        if (before && (v[f.name] < v[before.name] || (v[f.name] === v[before.name] && f.name !== 'green_from'))) {
            return f.label + ' must be above ' + before.label.toLowerCase();
        }
        before = f;
    }
    if (v.gauge_top - v.gauge_bottom < GAUGE_SPAN) return 'The gauge must cover ' + GAUGE_SPAN + ' RPM or more';
    return null;
}

const both = {
    group: 'engine_speed',
    differFields: [...SPEED_FIELDS, ...SENSOR_FIELDS],
    differTitle: 'Engine Speed',
    unit: '',
    askText: 'Save these settings?',
    checkText: 'Check them against the engine manual.',
    hintText: 'Tap a line, then type it',
    doneText: 'The RPM gauge now uses them.',
    problem: engineSpeedProblem,
};

export const ENGINE_SPEED = {
    ...both,
    title: 'Engine Speed (RPM)',
    savedTitle: 'Engine speed settings',
    fields: SPEED_FIELDS,
    extraKeys: ['Off'],
};

export const ENGINE_SENSORS = {
    ...both,
    title: 'Sensors and Gauge',
    savedTitle: 'Engine speed settings',
    fields: SENSOR_FIELDS,
    extraKeys: ['Off', '.'],
    // a line of what each input reads now, with the pulses being typed, so they can be changed until the two agree
    reading: (values, engine) => 'Reading now:   ' + ['pulses_1', 'pulses_2'].map((name, i) => {
        const pulses = Number(values[name]);
        const heard = engine && engine.rdac && engine.rpm_pulses && engine.rpm_pulses[i] != null;
        return 'RPM ' + (i + 1) + '  ' + (values[name] === 'OFF' ? 'OFF' : !heard || !(pulses > 0) ? '----'
            : Math.round(engine.rpm_pulses[i] / pulses / 10) * 10);
    }).join('     '),
};

/** The RPM gauge (as setRpmScale() on the round display). A limit that is off has no band and no red line. */
export function rpmScale(v) {
    const low = v.gauge_bottom, high = v.gauge_top, bands = [];
    const band = (from, to, colour) => {
        from = Math.max(from, low);
        to = Math.min(to, high);
        if (from < to) bands.push([from, to, colour]);
    };
    if (v.low_caution != null) band(v.low_alarm ?? low, v.low_caution, YELLOW);
    if (v.green_from != null) band(v.green_from, v.high_caution ?? v.high_alarm ?? high, GREEN);
    if (v.high_caution != null) band(v.high_caution, v.high_alarm ?? high, YELLOW);
    const onScale = (limit) => limit != null && limit >= low && limit <= high ? limit : null;
    return { low, high, redLine: onScale(v.high_alarm), lowRedLine: onScale(v.low_alarm),
             tickEvery: 500, labelEvery: 1000, labelDivisor: 1000, bands };
}
