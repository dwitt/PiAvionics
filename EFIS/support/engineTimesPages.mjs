'use strict';

export const VERSION = '1.0.0';

/*****************************************************************************
 * The times, the units and the clock in the Menu, for airspeedLimitsPanel.mjs, the same as the round display's
 * (EngineSettings.ino):
 *   TIMES         from which RPM the engine hours count, and the hours between oil changes: the group "times"
 *   ENGINE_HOURS  the engine hours themselves, typed. No setting but what every display counts (engine_times.py), so it
 *                 is not in the aircraft settings: main hands show() the hours now. The hours to the oil change stay
 *   UNITS         what the engine pages show (units.mjs): the group "units"
 *   CLOCK         the local time's offset from UTC, and daylight saving: the group "clock". Also in the air
 * An oil change is entered on the round display's timers page. No drawing in here, so it can be tested alone.
 ****************************************************************************/
const HOURS_MAX = 6500;         // as engine_times.py

const oneDecimal = (hours) => (Math.floor(hours * 10 + 1e-6) / 10).toFixed(1);
const common = {
    unit: '',
    askText: 'Save these settings?',
    hintText: 'Tap a line, then type it',
    problem: () => null,
};

function hoursNow(engine) {
    if (!engine || engine.hours == null) return 'Engine hours now:   ---';
    const left = engine.oil_change_in;
    return 'Engine hours now:   ' + oneDecimal(engine.hours) + '     Oil change ' +
        (left > 0 ? 'in ' + left.toFixed(1) + ' h' : (-left).toFixed(1) + ' h late');
}

export const TIMES = {
    ...common,
    group: 'times',
    title: 'Times',
    savedTitle: 'Times',
    checkText: 'The oil change is entered on the round display.',
    doneText: 'The engine hours now use them.',
    fields: [
        { name: 'count_above', label: 'Hours count from', longLabel: 'Hours count from', lowest: 0, highest: 2000, step: 50, maxDigits: 4, suffix: ' RPM' },
        { name: 'oil_change_every', label: 'Oil change every', lowest: 5, highest: 100, step: 1, suffix: ' h' },
    ],
    reading: (values, engine) => hoursNow(engine),
};

export const ENGINE_HOURS = {
    ...common,
    group: 'engine_hours',
    title: 'Set Engine Hours',
    savedTitle: 'Engine hours',
    askText: 'Set these engine hours?',
    checkText: 'Every display takes them. The time to the oil change stays.',
    hintText: 'Type the hours, for example 312.4',
    doneText: 'Every display now counts from them.',
    extraKeys: ['.'],
    fields: [{ name: 'hours', label: 'Engine hours', lowest: 0, highest: HOURS_MAX, step: 0.1, maxDigits: 6, decimals: true,
               format: (v) => Number(v).toFixed(1) }],
    reading: (values, engine) => hoursNow(engine),
};
/** The hours now as the page's settings, or null before the server has them */
export const hoursSetting = (engine) => engine && engine.hours != null ? { hours: Number(oneDecimal(engine.hours)) } : null;

export const UNITS = {
    ...common,
    group: 'units',
    title: 'Units',
    savedTitle: 'Units',
    checkText: 'The limits stay the same.',
    hintText: 'Tap a line to change it',
    doneText: 'Both displays now show them.',
    fields: [
        { name: 'temperature', label: 'Engine temp.', choices: { C: 'C', F: 'F' } },
        { name: 'oil_pressure', label: 'Oil pressure', choices: { psi: 'psi', bar: 'bar' } },
        { name: 'manifold_pressure', label: 'Manifold pressure', longLabel: 'Manifold pres.', choices: { inHg: 'in Hg', hPa: 'hPa' } },
    ],
};

/** The local time {hour, minute} from UTC and the group "clock" (or the page's texts), or null */
export function localTime(utc, clock) {
    if (!utc || utc.hour == null || utc.minute == null || !clock) return null;
    const offset = (Number(clock.utc_offset) || 0) * 60 + (clock.daylight_saving === 'on' ? 60 : 0);
    const minutes = (((utc.hour * 60 + utc.minute + offset) % 1440) + 1440) % 1440;
    return { hour: Math.floor(minutes / 60), minute: minutes % 60 };
}
/** True if the local time is not UTC (or nobody has set it) */
export const hasLocalTime = (clock) => !!clock && (clock.utc_offset !== 0 || clock.daylight_saving === 'on');

const two = (n) => String(n).padStart(2, '0');
const timeText = (t) => t ? two(t.hour) + ':' + two(t.minute) : '--:--';
const offsetText = (v) => {
    const half = Math.round(Math.abs(Number(v)) * 2);
    return (v < 0 ? '-' : '+') + Math.floor(half / 2) + ':' + (half % 2 ? '30' : '00');
};
export const CLOCK = {
    ...common,
    group: 'clock',
    inAir: true,
    title: 'Clock',
    savedTitle: 'Clock',
    checkText: 'UTC is still shown too.',
    doneText: 'Both displays now show this local time.',
    extraKeys: ['.', '+/-'],
    fields: [
        { name: 'utc_offset', label: 'Local time is UTC', longLabel: 'UTC offset', lowest: -12, highest: 14, step: 0.5, maxDigits: 4,
          decimals: true, signed: true, format: offsetText },
        { name: 'daylight_saving', label: 'Daylight saving', choices: { off: 'Off', on: 'On' } },
    ],
    reading: (values, engine, utc) => {
        const known = utc && utc.hour != null && utc.minute != null;
        return 'Local ' + timeText(localTime(utc, values)) + '     UTC ' + timeText(known ? utc : null);
    },
};
