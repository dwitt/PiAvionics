'use strict';

export const VERSION = '1.0.0';

/*****************************************************************************
 * The fuel senders in the Menu, for airspeedLimitsPanel.mjs, the same as the round display's (EngineSettings.ino): the
 * group "fuel" (aircraft_settings.py), in US gallons. A sender that is not fitted, and a number that is not set, is
 * null. "Set full" and "Set empty" take the level sender's number as it is now when they are tapped. Also the fuel's
 * text on the engine page (fuelText()). No drawing in here, so it can be tested alone.
 ****************************************************************************/
const NUMBER_MAX = 3887, NUMBER_SPAN = 100;     // as aircraft_settings.py

const numberNow = (engine, values) => {
    const input = values.level_input === 'OFF' ? null : Number(values.level_input);
    const number = input && engine && engine.rdac && engine.fuel_numbers ? engine.fuel_numbers[input - 1] : null;
    return number == null ? null : Math.round(number);
};
const take = (name, label, first) => ({
    name, label: 'Set ' + label, longLabel: 'Sender ' + label, none: 'Not set', lowest: 0, highest: NUMBER_MAX, step: 1,
    tap: numberNow,
    note: (engine, values) => numberNow(engine, values) === null ? 'No fuel level sender' : first + ' the tank, then tap again',
});

const FIELDS = [
    { name: 'level_input', label: 'Level sender', off: true, lowest: 1, highest: 2, step: 1, maxDigits: 1, prefix: 'Input ' },
    { name: 'tank', label: 'Tank', decimals: true, lowest: 1, highest: 100, step: 0.1, maxDigits: 5, format: (v) => Number(v).toFixed(1) + ' gal' },
    take('number_full', 'full', 'Fill'),
    take('number_empty', 'empty', 'Drain'),
    { name: 'flow_pulses', label: 'Flow, pulses/gal', longLabel: 'Flow pulses', off: true, lowest: 1000, highest: 100000, step: 10, maxDigits: 6 },
];

/** Why the settings cannot be used together, or null (each one is already in its range) */
export function fuelProblem(v) {
    return v.number_empty != null && v.number_full != null && Math.abs(v.number_full - v.number_empty) < NUMBER_SPAN
        ? 'Empty and full are too close' : null;
}

const amount = (value) => value == null ? '---' : value.toFixed(1);
/** The fuel on the engine page, or null when no sender is fitted */
export function fuelText(engine, settings) {
    if (!settings || (settings.level_input == null && settings.flow_pulses == null)) return null;
    const texts = [];
    if (settings.level_input != null) texts.push('FUEL ' + amount(engine && engine.fuel_gal) + ' GAL');
    if (settings.flow_pulses != null) texts.push(amount(engine && engine.fuel_gph) + ' GAL/H');
    return texts.join('      ');
}

export const FUEL = {
    group: 'fuel',
    unit: '',
    title: 'Fuel (US gal)',
    savedTitle: 'Fuel settings',
    askText: 'Save these settings?',
    checkText: 'Check the level with a dipstick.',
    hintText: 'Tap a line, then type it',
    doneText: 'The engine page now uses them.',
    extraKeys: ['.', 'Off'],
    fields: FIELDS,
    problem: fuelProblem,
    reading: (values, engine) => 'Reading now:   ' + amount(engine && engine.fuel_gal) + ' gal     ' + amount(engine && engine.fuel_gph) + ' gal/h',
};
