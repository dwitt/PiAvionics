# BackupEFIS vs Garmin GI 275 — attitude indicator (ADI) features

Written 2026-11-29. Compares the round backup EFIS (`BackupEFIS/BackupEFIS.ino` 1.0.80) with the
*Garmin GI 275 Pilot's Guide* (190-02246-01 Rev. T), sections 1 (controls, operation, settings),
2 (flight instruments, alerting, abnormal operations), 8.6–8.7 (synthetic vision, Misc. Field) and
Appendix A (alerts). Only the ADI page is compared: the GI 275's map, CDI/HSI, engine, traffic,
weather, autopilot and transponder pages are out of scope.

Status key:
- **Same**: the same feature, shown the same way or essentially so.
- **Similar**: the same information, shown differently.
- **Ours only**: we have it, the GI 275 ADI does not.
- **Missing**: the GI 275 has it, we do not (yet).
- **N/A**: needs equipment or data we do not have (autopilot, nav radio, radar altimeter, ...).

## 1. Attitude indicator

| Feature | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| Sky and ground | Blue sky, brown ground, white horizon line | Same, with Garmin style gradient shading | Same |
| Pitch scale | Marks every 2.5° within ±20°, every 5° beyond | 2.5° marks near the horizon, 5° and 10° beyond, labels at 10° steps | Same |
| Roll scale | Ticks at 10°, 20°, 30°, 60°; hollow triangles at 45°; inverted white triangle at zero | Ticks at 10°, 20°, 30°, 45°, 60° (30 and 60 heavier); white zero triangle | Similar (45° is a tick, not a hollow triangle) |
| Roll pointer style | Pilot choice: sky pointer or fixed pointer | Fixed pointer only (yellow, scale turns) | Similar |
| Slip/skid trapezoid | Under the roll pointer | Same (yellow, black edge) | Same |
| Slip ball | — | Shaded ball in a tube under the heading box (as the Pi EFIS) | Ours only |
| Aircraft symbol | Standard or chevron, pilot selectable; white or amber | Yellow L-shaped wings with a centre dot (as the Pi EFIS) | Similar |
| Standard rate turn pointers | "Airplane" pointers on the roll scale at the standard rate bank angle for the TAS (needs OAT) | Green triangles on the roll scale, same calculation from TAS | Similar |
| Unusual attitudes | Red chevrons pointing to the horizon beyond +40/50° and −20/30°; a sky or ground bar always kept at the screen edge; past +30°/−20° pitch or 65° bank, clutter removed (heading, selected altitude, baro, standard rate marks, menus) | Nothing special | **Missing** |
| Synthetic vision (SVT), flight path marker, horizon headings, airport signs, runways, obstacles, traffic | Optional, needs GPS position and terrain database | — | N/A (no terrain database) |
| Pitch offset (aircraft symbol up/down) | Not in the GI 275 guide (the G5 has ±5°) | — (the Pi EFIS has one) | Missing (parked: share it with the Pi over CAN) |

## 2. Airspeed

| Feature | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| Moving tape with rolling digits in a black pointer | Yes, starting at 20 kt | Same | Same |
| Tick marks | Minor every 5 kt, major every 10 kt | Same | Same |
| Labels | Every 10 kt | Every 20 kt (David's choice) | Similar |
| Colour strip | Red, white, green, yellow; red low speed range | Same; white flap range on the outer half | Same |
| Trend vector | Magenta, 6 or 10 s ahead | Magenta, 6 s ahead | Same |
| Trend reaches Vne | Airspeed digits turn yellow | Same | Same |
| Above Vne | White digits on a red background | Same | Same |
| V-speed bugs | Glide, Vx, Vy, Vle, Vr (configured; shown/hidden and adjusted from the menu) | — | **Missing** |
| Selected airspeed bug | Yes (if enabled) | Dropped on purpose (VFR, set RPM, no autopilot) | Missing by choice |
| True airspeed | In the optional Misc. Field | TAS box top left, from IAS, static pressure and OAT | Same |
| Advisory airspeed, Mach, Vmca/Vyse | Certain configurations | — | N/A |

## 3. Altimeter and vertical speed

| Feature | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| Moving tape with rolling digits in a black pointer | Yes | Same (large thousands, small hundreds, rolling last two digits in 20 ft steps) | Same |
| Tick marks | Minor every 50 ft, major every 100 ft | Same | Same |
| Labels | Every 100 ft | Every 200 ft | Similar |
| Selected altitude box and bug | Box above the tape, bug on the tape, parks at the edge | Same (cyan, top right) | Same |
| Setting the selected altitude | Knob, 100 ft steps | Encoder, 100 ft steps (500 ft when turned fast) | Same |
| Sync selected altitude to the current altitude | Touch and hold, or push the knob | — | **Missing** |
| Altitude alerting | Within 1000 ft: flashes 5 s, white box; within 200 ft: flashes 5 s; after capture, outside ±200 ft: yellow, flashes, bug yellow, aural tone | — | **Missing** |
| Minimum altitude bug | Crew set (baro or radar); cyan, white within 100 ft, yellow and "Minimums" aural when reached | — | **Missing** |
| Baro setting | Below the tape; inHg, hPa or mb; set with the knob; push or hold for STD (29.92) | Below the tape, inHg only, received from the bus (shared QNH); cannot be set on this display yet | Similar (setting it: missing) |
| GSL backup altitude | When all static sources fail and GPS is good, the altimeter shows GPS (GSL) altitude in magenta with a GSL annunciation; baro field disabled | Altitude tape gets a red X; the GSL box (top right) keeps showing GPS altitude | **Missing** (partly covered by the GSL box) |
| Altitude trend vector | Magenta, 6 s | Same | Same |
| Vertical speed | Below the altimeter, thousands of ft/min | Same (box under the altitude pointer, arrow and 0.00) | Same |
| Ground line (radar altimeter), metres overlay | Optional | — | N/A |

## 4. Heading and track

| Feature | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| Heading tape | Heading up; letters at cardinal points, labels every 30°, major ticks 10°, minor 5° | Same; heading in a box with a notch | Same |
| Heading bug and setting | Heading datafield; set with the knob | Same (box bottom left, encoder) | Same |
| Sync heading bug to the current heading | Touch and hold, or push the knob | — | **Missing** |
| GPS track | Magenta diamond on the heading scale | Same; hidden below 10 kt (as the Pi EFIS) | Same |
| Digital track readout | Only when it replaces a failed heading | TRK box in the bottom row | Ours only |
| Magnetometer failed | Heading red X; GPS track shown in its place, in magenta, labelled TRK | Gyro-only heading dimmed under a red X for 5 min, then blanked; HDG GYRO caution (Pi EFIS rules) | Similar (different approach) |
| Heading outside accuracy limits | Heading digits yellow | — | N/A (our IMU does not report it) |
| Magnetic variation database, user nav angles, true/magnetic choice | Yes | — (the IMU sends magnetic heading) | N/A |

## 5. Data fields (GI 275 "Misc. Field", optional)

| Field | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| True airspeed | Optional | TAS box | Same |
| Ground speed | Optional | GS box | Same |
| Air temperature | OAT, ISA deviation or TAT | OAT box (°C) | Similar (no ISA deviation) |
| Wind | Direction and speed, several formats | — | **Missing** |
| G meter | Optional | — (the IMU's 0x49 has the accelerations) | **Missing** |
| GPS AGL, radar AGL | Optional | — | N/A (needs terrain data or radar altimeter) |
| GPS altitude | Only as the GSL backup | GSL box | Ours only |
| UTC time | System time, not on the ADI | UTC box | Ours only |

## 6. Failures, alerts and start up

| Feature | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| AHRS failure | Attitude and heading removed, red X; standard rate marks removed | Same (black, red X labelled ATT; HDG X) | Same |
| Air data failure | Red X over the failed instrument | Same (IAS, ALT X; dashes in small boxes) | Same |
| Start up / realign | "AHRS ALIGN, KEEP WINGS LEVEL" over the attitude; heading red X until valid | "ALIGNING" in amber over the attitude; red X until data arrives | Similar (shorter text) |
| Alert levels | Warning (red), caution (yellow), advisory (white) | Warning (red), caution (amber); no advisory level | Similar |
| Where alerts appear | Annunciations by the instrument, a flashing message indicator, a Messages list in the menu that must be acknowledged | Stack of up to 3 short annunciations at the bottom of the attitude area; new ones flash 5 s | Similar |
| Aural alerts | Tones and voice (altitude, minimums, ...) | — (no speaker) | **Missing** |
| Comparator (MISCOMPARE / NO COMPARE) and reversionary sensor annunciations | With redundant sensors | — (one AIR and one IMU module) | N/A |
| Module restart | — | MODULE RESTARTED caution | Ours only |

## 7. System and controls

| Feature | GI 275 | BackupEFIS | Status |
|---|---|---|---|
| Controls | Touchscreen, large and small knob (small one pushes) | One rotary encoder with a push button (test unit; bezel knob planned) | Similar |
| Pages | Primary ADI: ADI page only | ADI only | Same |
| Display brightness | Photocell (automatic), dimming bus, manual offset in the menu | Fixed | **Missing** |
| Backup battery | Optional, 60 min, status and annunciations | — | **Missing** (hardware) |
| Units | Baro, altitude, distance, temperature selectable | Fixed: kt, ft, inHg, °C | Missing (probably not needed) |
| Time format | UTC, 12 or 24 hour local with offset; set from GPS | UTC from the GPS | Similar |
| Crew profiles, databases, Bluetooth, data logging | Yes | — | N/A |
| Reversionary mode (standby takes over when the primary fails) | Automatic or by switch | Always shows the ADI | N/A |
| Sync with other displays | Baro and CDI source (standby sync can be switched off) | Shared QNH received from the bus | Similar (sending: planned) |

## Summary

**Essentially the same:** sky and ground, pitch scale, roll scale and pointer, slip trapezoid,
standard rate marks, airspeed tape (strip, trend, Vne behaviour), altitude tape, selected altitude
and bug, altitude trend, vertical speed, heading tape, heading bug, track diamond, TAS, GS, OAT,
and the red X failure handling.

**Missing features worth considering** (the GI 275 has them and we have the data or could add them):
1. **Altitude alerting**: visual flashing at 1000 ft and 200 ft, yellow on deviation (aural needs a speaker).
2. **Sync bugs to current value**: push/hold to set the altitude bug to the current altitude and
   the heading bug to the current heading.
3. **V-speed bugs** on the airspeed tape (Vx, Vy, best glide).
4. **GSL backup altitude**: when the static source fails, the altitude tape shows GPS altitude in magenta.
5. **Unusual attitude aids**: red chevrons, a sky/ground bar at the edge, declutter.
6. **Baro setting on this display** (with a STD toggle), sent to the bus as the shared QNH.
7. **Wind** and **G meter** data fields (wind needs TAS, heading, GS and track, all on the bus).
8. **Brightness control** (photocell or manual).
9. **Hollow triangles at 45°** on the roll scale (a look detail).

**Missing but not applicable here:** synthetic vision, nav deviation/CDI and glideslope, radar
altimeter, comparators, autopilot, Smart Glide, backup battery (hardware), crew profiles.

**Ours only:** slip ball, UTC box, GSL box, digital TRK box, MODULE RESTARTED caution.
