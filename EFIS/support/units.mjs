'use strict';

export const VERSION = '1.0.1';

/*****************************************************************************
 * The units the engine page and the pages of its settings show: degrees C or F, psi or bar, inches of mercury or hPa
 * (the aircraft settings' group "units", the Menu's Units page). What the server sends and keeps is always in degrees C,
 * bar and inches of mercury. The outside air temperature is not one of them: always C.
 *
 * The same rules as the round display's (EngineSettings.ino, tempShown() and the others in EngineData.ino). No drawing
 * in here, so it can be tested alone.
 ****************************************************************************/
const PSI_PER_BAR = 14.5038, HPA_PER_INHG = 33.8639;
const BUILT_IN = { temperature: 'C', oil_pressure: 'psi', manifold_pressure: 'inHg' };

/** The units in use */
export const units = { fahrenheit: false, bar: false, hpa: false };

/** Use these units (the group "units"; without one the built-in ones) */
export function useUnits(settings) {
    const u = settings || BUILT_IN;
    units.fahrenheit = u.temperature === 'F';
    units.bar = u.oil_pressure === 'bar';
    units.hpa = u.manifold_pressure === 'hPa';
}
/** The units in use as one text, to see a change */
export const unitsText = () => tempUnit() + oilPUnit() + mapUnit();

export const tempUnit = () => units.fahrenheit ? 'F' : 'C';
export const oilPUnit = () => units.bar ? 'bar' : 'psi';
export const mapUnit = () => units.hpa ? 'hPa' : 'in';

const places = (value, n) => Number(value.toFixed(n)) + 0;      // (+ 0: never -0)

// From the kept value to the number shown, and back to the kept steps (0.5 C, 0.01 bar, 0.5, 1 or 0.01 inHg). A number
// shown comes back the same, except a manifold pressure in hPa: it goes to the nearest step
export const tempFrom = (c) => Math.round(units.fahrenheit ? c * 1.8 + 32 : c) + 0;
export const tempTo = (t) => units.fahrenheit ? Math.round((t - 32) / 0.9) / 2 : t;
export const riseFrom = (c) => Math.round(units.fahrenheit ? c * 1.8 : c);      // a difference
export const riseTo = (t) => units.fahrenheit ? Math.round(t / 0.9) / 2 : t;
export const oilPFrom = (bar) => units.bar ? places(Math.round(bar * 10) / 10, 1) : Math.round(bar * PSI_PER_BAR);
export const oilPTo = (p) => Math.round((units.bar ? p : p / PSI_PER_BAR) * 100) / 100;
export const oilPText = (bar) => units.bar ? oilPFrom(bar).toFixed(1) : String(oilPFrom(bar));
/** Inches of mercury as they are shown: hPa with this many decimals, or unchanged */
export const mapFrom = (inches, decimals = 0) => units.hpa ? places(inches * HPA_PER_INHG, decimals) : inches;
export const mapTo = (p, step) => units.hpa ? places(Math.round(p / HPA_PER_INHG / step) * step, 2) : p;
export const mapText = (inches) => units.hpa ? String(mapFrom(inches)) : inches.toFixed(1);
/** With more decimals, for matching it to the outside air */
export const mapFineText = (inches) => units.hpa ? (inches * HPA_PER_INHG).toFixed(1) : inches.toFixed(2);

/** A direction as it is shown, 001 to 360: north is 360 (as the round display and the runway numbers) */
export const directionText = (degrees) => String((((Math.round(degrees) % 360) + 360) % 360) || 360).padStart(3, '0');

/** A field of a settings page with some parts that depend on the units: parts has a function for each */
export function unitField(field, parts) {
    for (const [name, get] of Object.entries(parts)) Object.defineProperty(field, name, { get, enumerable: true });
    return field;
}
/** The parts of a limit in the engine's temperature: from its lowest and highest in F and in C */
export const degreesField = (field, highestF, highestC, suffix) => unitField(field, {
    lowest: () => units.fahrenheit ? 0 : -18,
    highest: () => units.fahrenheit ? highestF : highestC,
    suffix: () => suffix ? ' ' + tempUnit() : '',
});
