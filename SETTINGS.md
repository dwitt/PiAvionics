# Settings: storage and sharing checklist

Started 2026-12-20. A working list for settings that can be changed from the round display (Blaze-style menus, Garmin-style layout) and kept in step with the Pi EFIS. Tick a box when it is decided; write the decision under it. Follows on from PLAN.md section J (items 28 and 29).

## 0. Requirements (agreed)

- [ ] Devices on one aircraft share the CAN bus, so their settings must agree.
- [ ] Each device must also work alone: no bus, the other device dead, or on the bench.
- [ ] No storage module (PLAN 28: it would be another single point of failure).
- [ ] Few writes on the Pi's SD card: write only on a real change.
- [ ] Never send built-in defaults on the bus (the rule the speeds already follow).

## 1. What is already shared today

| Item | How | Who edits | Stored |
|---|---|---|---|
| Airspeed limits and V-speeds (0x480-0x497) | sections 5 and 7, built 2026-12-24 | Pi or round display | Pi file, round display flash, Feather flash (follows the Pi, 0x460-0x467) |
| QNH (0x2C-0x33) | sent on change | either knob | each device |
| Pitch offset | shared (since 2026-12-24) | both displays | each device |
| Brightness, page, Menu settings | not shared | each screen | each device |
| Engine speed: pulses per rev, RPM limits, gauge (0x480-0x497) | sections 5 and 7, built 2026-12-24 | Pi or round display | Pi file, round display flash, Feather flash (follows, since 1.7.53) |
| Oil: limits, cold oil cautions, senders, gauges (0x480-0x497) | sections 5 and 7, built 2026-12-24 | Pi or round display | as the engine speed |
| Cylinders: EGT and CHT limits, probes, lean mode (0x480-0x497) | sections 5 and 7, built 2026-12-24 | Pi or round display | as the engine speed |
| Volts, amps, manifold pressure: limits, alternator caution, calibrations (0x480-0x497) | sections 5 and 7, built 2026-12-24 | Pi or round display | as the engine speed |
| The other engine limits | not shared: written in the code of each device | code changes | code (kept in step by hand) |

- [ ] Check this table is right and complete.

## 2. The sharing model

Options:

- **A. No sharing.** Each device has its own settings and edits them itself. Simplest, always stands alone, but the two can disagree (e.g. a different oil temperature redline on each screen) and every change is done twice.
- **B. Share everything.** One set for the aircraft. Always agrees, but screen preferences (brightness, which page shows) would also be forced to match, which nobody wants.
- **C. Share selected things.** Aircraft settings shared, screen preferences local. My suggestion.

- [x] Choose A, B or C.
  - **Decided 2026-12-20 (David): C, share selected things.**
- [x] The rule for what is shared.
  - **Decided 2026-12-20 (David): aircraft-specific data is shared; anything that only affects how one screen looks is not.**

## 3. Sort every setting into shared or local

Filled in after reading the Blaze 1.23 and Garmin manuals (the full list comes in a later step). First guess:

| Setting | Shared or local | Notes |
|---|---|---|
| V-speeds | shared | already |
| Engine: limits, colour bands, gauge ranges | shared | |
| Engine: sender types and calibration | shared | |
| Engine: pulses per rev, cylinders, fuel | shared | |
| Engine hours | shared | belongs to the engine; one count, not one per screen |
| Oil change interval and countdown | shared | |
| Flight timer | shared | both screens show the same time |
| Units (F/C, psi/bar, knots) | shared | no mixed units in one cockpit |
| QNH | shared | already |
| Pitch offset | shared | David 2026-12-20: it corrects the AHRS against the aircraft's attitude, so it belongs to the aircraft, not the screen. Changed in flight from either screen, like QNH: the latest change is sent and both follow. |
| Selected altitude, heading bug | shared | the pilot's target; the round display keeps it if the Pi fails |
| Brightness, page shown, lean mode | local | only how one screen looks |

- [x] Go through the table. **Decided 2026-12-20 (David), as above.** The full list from the manuals is still to be sorted by the same rule.

## 4. Standing alone

- [x] Every device keeps a full copy of every shared group it uses, in its own flash, and runs from it with no bus.
- [x] A device with nothing stored (new or wiped): runs on built-in defaults, shows "NOT SET UP" until it gets the aircraft's settings from the bus or is set up, and never sends those defaults.
- [x] A device that has been apart from the bus and was changed meanwhile: handled by the version rules in section 5.
- [x] Bench units. **Decided 2026-12-20 (David): no aircraft ID.** One aircraft; a bench edit plugged back in is a real edit and should win; simulated builds never send on the bus, and that stays the safeguard (they must never send settings either).

## 5. Keeping them in step

Two kinds of shared setting (2026-12-20):

- **Live values**, changed in flight: QNH, pitch offset, selected altitude, heading bug. Whoever changes one sends it and every screen follows at once, as QNH does now. No prompts, no notices.
- **Setup groups**, changed on the ground: engine limits and bands, sender calibration, units, V-speeds, timers. Rules below.

- [x] Each setup group carries a version number, the version it was edited from and a checksum (no aircraft ID, see section 4).
- [x] How a device treats a group it receives. **Decided 2026-12-20 (David):**
  - edited from the version it has: take it quietly (a normal change, or one made on the bench and plugged back in);
  - it is behind (older version) or has nothing: take the newer copy quietly;
  - both copies were edited from the same version while apart: a mismatch. Both screens show it, and the pilot chooses which copy to keep on either screen. Nothing is overwritten silently, with one exception that is not expected in the aircraft, where all displays are on one bus: four or more displays that were powered two and two, each pair with its own change (the pair with the lower version can take the other's without asking);
  - fails its checksum or has a value out of range: ignored, keeps its own copy.
- [x] A notice on the other screen when a setup group arrives from another device, e.g. "ENGINE SETTINGS UPDATED FROM ROUND DISPLAY" for a few seconds. **Decided 2026-12-20 (David): show it; clutter is fine on the ground while settings are being changed.**
- [x] Who may edit which setup group. **Decided 2026-12-20 (David): any device, any group** (each device must be configurable alone; the version rules handle edits from either side). The Pi's touchscreen suits long entries such as sender tables; the knob suits single values.
- [x] When the groups are sent. **Decided 2026-12-20 (David):**
  - at start-up each device sends a summary: each group's version and checksum (one small message);
  - on a change the edited group is sent in full at once;
  - a device that is behind or empty asks for a group, and whoever has the newest copy answers;
  - the summary repeats about every 10 s, so a device plugged in later catches up; whole groups only go out when needed.
- [x] The speeds: moved to the new rules 2026-12-24 (David: the round display must be usable on its own). Both displays can change them.

## 6. Storage on each device

Agreed 2026-12-20 (David).


- [x] Round display (ESP32): Preferences (flash, wear levelled). Already used for the pitch offset, speeds, engine hours, oil change.
- [x] Feather backup display (RP2040): two slots with a checksum (as the speeds).
- [x] Pi: one settings file, written only on a change; the new file is written first, then swapped in, so a power cut cannot leave a damaged file. Later in the small writable partition (PLAN 30, read-only system).
- [x] Engine time. **Decided 2026-12-20 (David):** it only goes up, so the highest copy wins: every device keeps a copy, sends it on the bus and takes any higher value it sees, so a dead or replaced unit loses nothing. Round display counts and saves every minute (its flash wear levels: a few hundred wear cycles in 2,000 h); Feather saves every minute spread over several flash areas; Pi saves every 0.1 h and when the engine stops. Worst case about a minute lost, only if every device loses power at once. The stored value (about 7.4 h) is a simulator value: set the real figure before use.
- [ ] FRAM (Adafruit 1895, MB85RC256V, I2C 0x50, about 10^12 writes): left out for now (David 2026-12-20). Possibly later on the Pi to cut SD writes.
- [x] Backup: a command that saves all settings to a text file on the Mac, kept in git, and loads it back into a new or replaced unit; the Pi can do it over the network, so no USB cable to the round display is needed.

## 7. On the bus

**Built 2026-12-24 for the speeds** (summary, group data and request; `EFIS/settings_share.py` and the round display's `SettingsShare.h`). The live values and timers (7.6, 7.7) are built too. What changed from the draft in building it: a request names the one device asked, so only that one answers, at once; a change sends the summary and the others ask, rather than the group going out unasked; and just after a choice the summary names the copy it replaces, so any other change is not overwritten (random tests showed that it could be).

Draft 2026-12-22. Sending as decided in section 5 (David confirmed 2026-12-22: summary always, whole groups only on a change or a request; nothing stops when the engine runs).

### 7.1 The one hard rule, and the IDs

Two devices must never send the same CAN ID with different data at the same moment (the bus sees it as an error). So, as the QNH block already does, **every kind of message has eight IDs, one per device**, in the same order as the QNH block (four until 2026-12-24, 0x468 to 0x47B; David: room for four round displays and a spare):

| Offset | Device |
|---|---|
| +0 | spare |
| +1 | backup display (Feather) |
| +2 | Pi EFIS |
| +3 to +6 | round displays 1 to 4 (DISPLAY NUMBER on their SCREEN page) |
| +7 | not used |

Each kind starts on a multiple of 8, so a receiver catches all eight with one hardware filter (mask 0x7F8).

| IDs | Kind | When |
|---|---|---|
| 0x480 to 0x487 | **Summary**: one group's version and checksum | one group a second, round and round (every group every ~10 s), and at start-up |
| 0x488 to 0x48F | **Group data**: a whole group in pieces | on a change, or when asked |
| 0x490 to 0x497 | **Request**: "send me these groups" | when a device is behind or empty |
| 0x498 to 0x49F | **Live values**: pitch offset, selected altitude, heading bug | on a change, and after 1 s of silence |
| 0x4A0 to 0x4A7 | **Timers**: engine time, oil change, flight time | every 10 s, and at start-up |
| 0x4A8 to 0x4AF | **Alarms acknowledged**: which engine alarms (not a setting; `alarm_ack.py`, `AlarmAck.h`) | when a person acknowledges, twice |
| 0x4B0 and up | spare | |

All of them are above the speeds (0x460 to 0x467) and above every MGL ID (0x200 and up), so they can never delay flight or engine data. QNH stays as it is (0x2C to 0x33).

### 7.2 Groups

Each setup group is a small block of bytes with its own number. Shared, ground only (30 kt lock) unless marked.

| No. | Group | Table rows |
|---|---|---|
| 1 | Engine speed | 1 to 8 |
| 2 | Oil pressure | 9 to 12, 17 |
| 3 | Cylinders | 18 to 24 |
| 4 | Electrical and MAP | 25 to 32 |
| 5 | Engine timing rules | 34, 35 |
| 6 | Airspeed limits | 38 (today 0x460) |
| 7 | V-speeds | 39 (today 0x461) |
| 8 | Units | 40 |
| 9 | Fuel | 41 |
| 10 | Clock: UTC offset, daylight saving | 37, **any time** (only changes the clock shown) |
| 11 | Not used (was the setup password, dropped 2026-12-24) | 49 |
| 12 | Oil temperature, with the cold oil cautions | 13 to 17 |
| 13 | Points of a custom oil pressure sender | 12 |
| 14 | Points of a custom oil temperature sender | 16 |

Temperatures in 0.5 C steps, pressures in 0.01 bar (or 0.1 psi) steps, as agreed.

### 7.3 Summary (8 bytes)

| Byte | Content |
|---|---|
| 0 | group number |
| 1-2 | version: goes up by one on every edit |
| 3-4 | base: the version this device last agreed with the others on |
| 5-6 | checksum (CRC-16) of the group's bytes |
| 7 | flags: has a copy / NOT SET UP, mismatch shown |

A device that has only built-in defaults sends "NOT SET UP" and no version, so its defaults never spread.

**How a device decides** (the section 5 rules, made exact; "edited" means its version is above its base):

- same checksum: in step; both set base = version.
- I have nothing: ask for it.
- I have not edited, the other has a newer version: ask for it and take it quietly (the notice shows).
- I edited, the other has not: do nothing; the other will take mine.
- both edited since the same base: **mismatch**, both screens show it, the pilot picks one; the picked copy goes out as a new version.
- anything else that does not fit: mismatch (never overwrite silently).

A bench edit plugged back in counts as "I edited, the other has not", so it wins, as decided.

### 7.4 Group data

A group goes out as numbered pieces on the sender's own data ID:

- piece 0: group number, 0, version (2 bytes), length in bytes, checksum (2 bytes), layout number;
- pieces 1, 2, ...: group number, piece number, 6 bytes of the group.

A typical group is 20 to 30 bytes, so 4 to 6 frames. The receiver collects the pieces per sender, checks the length, checksum and every value's range, and only then uses and saves it. A group not complete within 0.5 s is thrown away and asked for again. The layout number lets a device with older software ignore a group it does not understand (and say "update software") instead of misreading it.

### 7.5 Request

Bytes 0-1: a bit per wanted group. Byte 2: the device asked, which answers at once. Byte 3: 1 when the copy will be taken (the device asked then counts that version as agreed, so a second change right after is not a mismatch), 0 when it is only wanted to show how the two differ. Bytes 4-5: the version asked for.

### 7.6 Live values (pitch offset, selected altitude, heading bug)

**Built 2026-12-24** (`EFIS/live_values.py` and the round display's `LiveValues.h`). Bytes:

| Bytes | Content |
|---|---|
| 0 | which are set: bit 0 pitch offset, 1 selected altitude, 2 heading bug |
| 1 | which a person has just changed, the same bits |
| 2 | pitch offset, 0.1 degree, + is up |
| 3 | pitch offset's change number |
| 4-5 | selected altitude, feet |
| 6-7 | heading bug, degrees |

As the QNH: sent on a change, the last frame heard is used, a device holding a set value speaks after about 1 s of silence, and a value nobody has set is never sent. Two things are different:

- A frame that only repeats a bug cannot undo a change made in the last 0.5 s.
- Each device keeps the pitch offset without power, so it has a change number: the one changed last wins, whichever device starts first. The selected altitude and heading bug are not kept once every device is off.

### 7.7 Timers

| Bytes | Content |
|---|---|
| 0-2 | engine time, minutes (at most 6500 h: the oil change has two bytes) |
| 3 | set number: goes up when a person types in the engine hours |
| 4-5 | oil changed at, engine time in 0.1 h |
| 6-7 | flight time, seconds; 65535 for just set back to 0 (said twice) |

Highest wins, as decided: a device takes engine time from any frame with a higher set number, or the same set number and more minutes. The set number is needed because typing in the logbook hours can lower the count, and plain "highest wins" would undo it. Oil change: the latest "changed at" wins. Flight time: a display that restarts in flight takes the running flight time back.

Set number 0 means nobody has typed the hours in: any other set number wins over it. Exactly 128 apart, the higher wins.

**Before fitting a display that has been used on the bench** (its set number can be later than the aircraft's, and its test hours would then replace the real ones on every display):

- [ ] Round display: load the firmware with everything erased (`EraseFlash=all`), then set its display number again. It takes the settings and the hours from the other displays.
- [ ] Pi: delete `engine_times.json` and `engine_times.json.bak` in `~/EFIS/` with the server stopped.
- [ ] The first installation: clear all of them, then type the real engine hours in once, on one display.

### 7.8 Bus load

Today the bus carries a few hundred frames a second. This adds, per device: 1 summary a second, 1 timers frame every 10 s, and a few frames when something changes. Under 1% of the bus.

### 7.9 Moving the speeds over

Done 2026-12-24: the speeds are groups 6 and 7. The Pi keeps sending 0x460/0x461 for the Feather backup display, which only follows; 0x464/0x465 are retired.

### Checklist

- [ ] David checks 7.1 to 7.9.
- [x] Free CAN IDs: 0x468 to 0x47F are unused (checked Protocol/can_messages.yaml and the code, 2026-12-22).
- [x] The messages used so far are in Protocol/can_messages.yaml (2026-12-24).

## 8. Safety

- [x] Engine and airframe settings can be changed on the ground only.
  - [x] **Decided 2026-12-22 (David): changes are blocked above 30 kt airspeed or ground speed**, the same as the Pi's speed settings today.
  - [x] **Decided 2026-12-22 (David): with neither airspeed nor ground speed, treat the aircraft as stopped and allow changes.** The lock is only there to stop fiddling with setup while flying; losing both speeds in the air is a major failure, and nobody would be changing settings then. No engine-stopped condition.
- [x] Risky items (alarm limits, calibration) need a hold of about 1 s to confirm. **Decided 2026-12-22 (David).**
- [x] Undo of the last change to each group. **Decided 2026-12-22 (David). Replaced 2026-12-24 (David):** a push after a change asks SAVE or UNDO, on SAVE, so two pushes save it. Not changed: nothing is asked or saved. Left alone for 10 seconds: the old value. The same for every number. A hold of 1 second is for choosing between two sets that do not match, and for resetting to defaults.
- [x] Temperatures in C (David's preference), stored in 0.5 C steps (David, 2026-12-22). A 0.5 C step is 0.9 F, so any whole-F limit stored to the nearest 0.5 C comes back as the same whole F (today's 116 C, typed as whole degrees, shows 240 F as 241). Pressures likewise in fine enough steps (0.01 bar is 0.15 psi).
- [x] Fuel: no sender planned for now (David, 2026-12-22); might be added later to match the Blaze.
- [x] A shared setting changed on one screen shows on the other at once, so nobody is surprised (done for the speeds, with a notice, 2026-12-24).
- [ ] The aircraft build refuses test settings (as AIRCRAFT_BUILD does now).

## 9. Next steps after this list

- [x] Read the Blaze 1.23 setup chapters and the Garmin engine configuration (AXIS and G5 manuals, 2026-12-21).
- [x] Full settings table: SETTINGS_TABLE.md, gone through group by group with David 2026-12-22. Everything Keep except tach time (dropped); fuel built in but off until a sender is fitted.
- [x] Message layout and storage design (built for the speeds, 2026-12-24).
- [x] Airspeed limits and V-speeds changed on the round display (1.0.140) or the Pi (server 1.7.20, page 0.8.63), 2026-12-24.
- [x] The round display's own settings that only the Pi had: V-speed tags, standard rate marks, slip cue, orientation (round display 1.0.141, Settings, SCREEN, 2026-12-24).
- [x] Menu on the round display; first engine group end to end (pulses per rev and limits), Pi engine page using it (round display 1.0.144, server 1.7.21, page 0.8.64, 2026-12-24). The byte layout is in Protocol/can_messages.yaml, 0x48A.
- [x] Oil: pressure and temperature limits, the two cold oil cautions, the senders with custom points, the gauges (round display 1.0.145, server 1.7.22, page 0.8.65, 2026-12-24).
- [x] Cylinders: EGT and CHT limits, which thermocouple input each probe is on (or not fitted), one CHT probe on each head or one for each cylinder, type K or J for the CHT probes, lean mode (round display 1.0.148, server 1.7.25, page 0.8.66, 2026-12-24).
- [x] Volts, amps and manifold pressure: limits, a caution for an alternator that does not charge, matching the volts and amps to a meter, the current sensor's zero and direction, the pressure matched to the AIR module with the engine stopped, the gauge (round display 1.0.149, server 1.7.28, page 0.8.67, 2026-12-24).
- [x] Times (engine hours from which RPM, oil change interval, the engine hours typed), units, fuel senders and the clock (round display 1.0.150, server 1.7.29, page 0.8.68, 2026-12-24). The engine hours, oil change and flight time are now one count on both displays (7.7). The displays start in C, psi and inHg. The clock can be changed in the air on the Pi only: the round display's settings do not open in flight.
- [x] The Feather backup display follows the engine speed, oil, cylinder, electrical and units groups and the custom oil senders' points (decided 2026-12-26, David: it follows the others; nothing is set on it). Built 2026-12-26: 1.7.53 loaded the same day; 1.7.54 (every oil sender and type J probes, asked for by David) loaded 2026-12-27; a limit and a sender changed on the Pi reached it and were still there after a restart the same day. It listens to the summaries, asks for a group that is not the one it has (0x491) and keeps the last copy in its flash. While two displays do not match it keeps what it has. The gauge ranges and the manifold pressure are not used: it does not show them.
- [x] Setup password: **dropped (David, 2026-12-24).** The 30 kt lock, SAVE or UNDO, and the notice on the other display cover it.
- [x] The live values (0x498): pitch offset, selected altitude and heading bug, changed on either display, in the air too (round display 1.0.151, server 1.7.30, page 0.8.69, 2026-12-24). The Feather backup display does not follow them.
