# Settings table

Version 1.0.19, 2026-12-24. **All groups agreed with David 2026-12-22.** Step 1 of the plan in SETTINGS.md: every setting worth considering, for David to mark up.

Read from: Blaze EMS-2 manual 1.23 (chapters 3, 4 and 8), Garmin AXIS installation manual rev. 5 (sections 5.2, 5.4, 5.5, 5.9 and appendix E), Garmin G5 installation manual rev. 12 (8.2 to 8.4) and pilot's guide rev. N (1.5, 2.1.7). Not the whole manuals.

**How to mark up:** by row number, e.g. "drop 12, 13 is 90 psi". "Ours now" is what the code uses today. Ranges are proposals.

- **Keep** = suggested for the first version. **Later** = useful, not first. **Drop** = suggested to leave out.
- All rows are shared between the devices unless marked *local*, and can be changed on the ground only unless marked *any time*.

## A. Engine speed

**Agreed, all eight Keep (David, 2026-12-22): build everything in the group now rather than come back for it.**

| # | Setting | Ours now | Range | Blaze | Garmin | Suggest |
|---|---|---|---|---|---|---|
| 1 | RPM 1 pulses per rev | 6 (stator) | 0.5 to 200, step 0.5 | yes | by sensor type | Keep |
| 2 | RPM 2 pulses per rev | not used (Hall sensor, tooth count unknown) | 0 (off) to 200 | yes | yes | Keep |
| 3 | Which RPM is shown | RPM 1 | RPM 1, RPM 2, highest valid | no | highest of the two | Keep |
| 4 | High caution | 3800 | 0 to 6000, step 50, or off | yes | yes | Keep |
| 5 | High alarm | 4000 | same | yes | yes | Keep |
| 6 | Low caution, low alarm | none (off) | same | yes | yes | Keep |
| 7 | Green band starts | 800 | same | no | yes | Keep |
| 8 | Gauge minimum, maximum | 0, 4400 | 0 to 6000 | yes | yes | Keep |

## B. Oil

**Agreed, all Keep (David, 2026-12-22). Built 2026-12-24** (steps of 1 psi and 1 F; the two cold cautions are on from the start).

| # | Setting | Ours now | Range | Blaze | Garmin | Suggest |
|---|---|---|---|---|---|---|
| 9 | Oil pressure low alarm | 10 psi | 0 to 150, step 1, or off | yes | yes | Keep |
| 10 | Oil pressure low caution | 20 psi | same | yes | yes | Keep |
| 11 | Oil pressure high caution, high alarm | none | same | yes | yes | Keep (off): our 5 bar sender stops at 72.5 psi |
| 12 | Oil pressure sender | VDO 5 bar | VDO 2, 5, 10 bar, or custom | yes | list or custom | Keep |
| 13 | Oil temperature high caution | 230 F | 0 to 350, step 5, or off | yes | yes | Keep |
| 14 | Oil temperature high alarm | 240 F (241 until 2026-12-24) | same | yes | yes | Keep |
| 15 | Oil temperature low cautions (two, David 2026-12-22) | both on | | one plain low limit | yes, conditional rules | Keep |
| 15a | Too cold for take-off: oil below the limit with RPM above the take-off RPM | 80 F (26.5 C, the manual's minimum; David, 2026-12-24), 2500 RPM | limit and RPM settable, or off | no | yes | Keep |
| 15b | Running cold: oil below the limit after the engine has run this long | 71 C (160 F, manual minimum), 10 min | limit and time settable, or off | no | yes | Keep |
| 16 | Oil temperature sender | VDO 150 C | VDO 120, VDO 150, or custom | yes | list or custom | Keep |
| 17 | Gauge minimum, maximum | 0 to 80 psi, 100 to 260 F | | yes | yes | Keep |

## C. Cylinders

**Agreed, all Keep (David, 2026-12-22): things could change, e.g. only two CHT probes. Built 2026-12-24:** each probe is matched to a thermocouple input, or OFF; two probes that want the same input trade places; the CHT probes are one on each head or one for each cylinder.

| # | Setting | Ours now | Range | Blaze | Garmin | Suggest |
|---|---|---|---|---|---|---|
| 18 | CHT high caution | 420 F | 0 to 600, step 5, or off | yes | yes | Keep |
| 19 | CHT high alarm | 450 F | same | yes | yes | Keep |
| 20 | EGT high caution | none (your decision) | 0 to 1800, step 10, or off | yes | yes | Keep (off) |
| 21 | EGT high alarm | 1400 F | same | yes | yes | Keep |
| 22 | Number of EGT, CHT | 4 and 4 | each probe TC 1 to 8 or OFF; CHT 1 or 2 per head | yes | yes | Keep: David may fit only two CHT probes |
| 23 | Thermocouple type | K | EGT always K (MGL); CHT K or J | yes | yes | Keep |
| 24 | Lean mode: rise, drop | 9 F, 15 F | 5 to 30 F | fixed 15 F drop | 15 F rise, 7.2 F drop | Keep |

## D. Electrical and manifold pressure

**Agreed, all Keep (David, 2026-12-22). Built 2026-12-24,** with a caution for an alternator that does not charge (32a). Amps shows dashes until the zero and the gain are set.

| # | Setting | Ours now | Range | Blaze | Garmin | Suggest |
|---|---|---|---|---|---|---|
| 25 | Volts low alarm, low caution | 11.0, 12.0 | 8 to 18, step 0.1, or off | yes | yes | Keep |
| 26 | Volts high caution, high alarm | 14.8, 15.5 | same | yes | yes | Keep |
| 27 | Volts calibration | 0.0 V correction | +/- 1.0 V against a meter | yes | yes | Keep |
| 28 | Amps limits (four) | none | -50 to 50, step 1, or off | yes | yes | Keep (off) |
| 29 | Amps zero | not set: dashes | "zero now" command, 1500 to 2600 counts | yes | yes | Keep |
| 30 | Amps gain | not set: dashes | adjust against a meter, or reversed | yes | yes | Keep |
| 31 | MAP calibration | data sheet, 0.00 inHg correction | +/- 1.5 inHg: match the AIR module, engine stopped, or by hand | yes | custom curve | Keep |
| 32 | MAP limits, gauge range | none, 10 to 32 inHg | high ones only, 10 to 70, step 0.5, or off; gauge 0 to 70 | yes | yes | Keep |
| 32a | Alternator not charging | caution below 13.0 V above 1500 RPM | 8 to 18 or off; 500 to 6000 RPM | | | Keep |

## E. Times

**Agreed (David, 2026-12-22): 33 to 35 and 37 Keep, 36 tach time dropped. Built 2026-12-24.** The hours go to 6500.0. An oil change is entered on the round display's timers page.

| # | Setting | Ours now | Range | Blaze | Garmin | Suggest |
|---|---|---|---|---|---|---|
| 33 | Set engine hours | USB command only | 0 to 9999.9 | yes, with a code | yes, extra key press | Keep, hold to confirm |
| 34 | Engine hours count above | 500 rpm (or 5 psi without RPM) | 0 to 2000 rpm | yes | yes | Keep |
| 35 | Oil change interval | 25 h | 5 to 100 h | 0 to 999 h countdown | no | Keep |
| 36 | Tach time (hours that run slower at low RPM) | no | | no | yes | Drop (David) |
| 37 | UTC offset for local time, plus a daylight-saving on/off switch set by hand | no | -12 to +14, step 0.5 | yes | not checked | Keep (David); UTC still shown |

## F. Aircraft

**Agreed, all Keep (David, 2026-12-22).**

| # | Setting | Ours now | Range | Blaze | Garmin | Suggest |
|---|---|---|---|---|---|---|
| 38 | Vso, Vs1, Vfe, Vno, Vne | 35, 40, 87, 108, 171 kt | 1 to 255 kt, must be in order | n/a | yes | Keep (shared already) |
| 39 | Vr, Vx, Vy, Vg | 52, 70, 74, 61 kt | 1 to 255 kt | n/a | yes | Keep (shared already) |
| 40 | Units, one switch per kind, shared | F, psi | temperature C or F; oil pressure psi or bar; manifold pressure inHg or hPa | per channel | per kind | Keep. **Defaults C, psi, inHg (David took the suggestion, 2026-12-22)**. **Built 2026-12-24**, for the engine; the outside air stays in C |
| 41 | Fuel level, fuel flow, tank size | none: no senders | | yes | yes | Keep (David): built in, off until a sender is fitted. **Built 2026-12-24**, in US gallons; no low fuel caution |

## G. Local to each screen

**Agreed, all Keep, and all menu commands including the password (David, 2026-12-22).** The password was dropped on 2026-12-24.

| # | Setting | Changed | Suggest |
|---|---|---|---|
| 42 | Brightness | any time | Keep (the Qualia's backlight is only on or off) |
| 43 | EFIS or engine at start-up | any time | Keep, as now: it remembers the last one |
| 44 | Vertical flip for the bezel | on the ground | Built 2026-12-24 (was a build switch) |
| 44a | V-speed tags, standard rate marks, slip cue (ball, trapezoid or both) | on the ground (round), any time (Pi) | Built 2026-12-24 |

**Live values** (any time, shared, not in the menus): QNH, pitch offset, selected altitude, heading bug.

## Menu commands

| # | Command | From | Suggest |
|---|---|---|---|
| 45 | Raw sender readings page | Blaze (ADC values) | Keep: needed for calibrating |
| 46 | SAVE or UNDO after a number is changed | ours | Built for the speeds 2026-12-24; instead of undoing the last change to a group |
| 47 | Reset to defaults, one group at a time | both | Keep, hold to confirm |
| 48 | Information: version, settings versions, who is on the bus | both | Keep |
| 49 | Password | Blaze | Drop (David, 2026-12-24) |

## What the manuals showed

1. **Pitch offset:** Garmin does what David decided. The G5's offset is synchronised between the displays, +/- 5 degrees, changed in flight. The G5 also has a separate pitch and roll calibration in its ground-only configuration mode.
2. **Getting into the setup:** both Garmins need a key held down at power-up. The Blaze opens its menu with a push at any time.
3. **Saving:** the Blaze loses changes if power goes before you leave the menu. Garmin saves each change at once. Suggest Garmin's way.
4. **Who edits:** a G5 connected to a larger Garmin takes its settings from it and hides those pages. We chose any device, any group, which is more flexible.
5. **Restoring a backup:** Garmin's normal import leaves calibration alone; a separate "restore" loads calibration too, and only from the same aircraft. Worth copying for our backup file.
6. **Limits that depend on conditions:** Garmin can limit RPM until the oil is warm. Useful for the AeroVee, but later.

## Found in our own code

1. The limits are typed separately into the round display, the Pi's server and the Pi's engine page. Shared settings fix this.
2. Limits kept in C or bar come back slightly off (240 F becomes 241, 420 becomes 421). **David (2026-12-22): keep C, stored in 0.5 C steps**, which brings any whole-F value back unchanged.
3. The Pi already refuses speed changes above **30 kt** airspeed or ground speed. The setup lock should use the same 30 kt, not the 40 suggested earlier.
4. The round display saves the engine hours every minute since 1.0.150, the Pi every 6 minutes (its SD card), and both when the engine stops.

## Questions for David

1. Any rows to drop, add or change?
2. Setup lock at 30 kt, as the Pi does now? **Yes (David, 2026-12-22).**
3. **Answered (David, 2026-12-22): both cautions, rows 15a and 15b.** Oil temperature low caution (row 15): the AeroVee 2.1 manual gives a minimum of 160 F, and 80 F for take-off. Our sender's curve only covers 104 F and up, so 80 F cannot be shown reliably, and a caution at 160 F would be on through every warm-up. Suggest off: the green band already starts at 160 F.
4. Fuel: is a quantity sender planned? If the round display replaces the Blaze, the fuel quantity needs another indicator. **Not for now (David, 2026-12-22); maybe later to match the Blaze.**
