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
| V-speeds (0x460-0x467) | sent on change and on request | Pi only | Pi file, round display flash, Feather flash |
| QNH (0x2F) | sent on change | either knob | each device |
| Pitch offset | not shared | each display its own | each device |
| Brightness, page, Menu settings | not shared | each screen | each device |
| Engine limits, pulses per rev, sender constants | not shared: written in the code of each device | code changes | code (kept in step by hand) |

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

- [ ] Every device keeps a full copy of every shared group it uses, in its own flash, and runs from it with no bus.
- [ ] A device with nothing stored (new or wiped): runs on built-in defaults, shows "NOT SET UP" (or similar), and never sends those defaults.
- [ ] A device that has been apart from the bus (on the bench, or the other one off) and was changed meanwhile: what happens when they meet again? See section 5.
- [ ] Bench units: a unit from the bench must not overwrite the aircraft's settings. Option: an aircraft ID (registration) in each group, and a device ignores groups from another aircraft until told to take them.

## 5. Keeping them in step

Two kinds of shared setting (2026-12-20):

- **Live values**, changed in flight: QNH, pitch offset, selected altitude, heading bug. Whoever changes one sends it and every screen follows at once, as QNH does now. No prompts, no notices.
- **Setup groups**, changed on the ground: engine limits and bands, sender calibration, units, V-speeds, timers. Rules below.

- [x] Each setup group carries a version number, the version it was edited from, a checksum and an aircraft ID.
- [x] How a device treats a group it receives. **Decided 2026-12-20 (David):**
  - edited from the version it has: take it quietly (a normal change, or one made on the bench and plugged back in);
  - it is behind (older version) or has nothing: take the newer copy quietly;
  - both copies were edited from the same version while apart: a mismatch. Both screens show it, and the pilot chooses which copy to keep on either screen. Nothing is overwritten silently;
  - a different aircraft ID: ignored until the pilot tells the device to take it;
  - fails its checksum or has a value out of range: ignored, keeps its own copy.
- [x] A notice on the other screen when a setup group arrives from another device, e.g. "ENGINE SETTINGS UPDATED FROM ROUND DISPLAY" for a few seconds. **Decided 2026-12-20 (David): show it; clutter is fine on the ground while settings are being changed.**
- [x] Who may edit which setup group. **Decided 2026-12-20 (David): any device, any group** (each device must be configurable alone; the version rules handle edits from either side). The Pi's touchscreen suits long entries such as sender tables; the knob suits single values.
- [x] When the groups are sent. **Decided 2026-12-20 (David):**
  - at start-up each device sends a summary: each group's version and checksum (one small message);
  - on a change the edited group is sent in full at once;
  - a device that is behind or empty asks for a group, and whoever has the newest copy answers;
  - the summary repeats about every 10 s, so a device plugged in later catches up; whole groups only go out when needed.
- [ ] The speeds today: Pi is the only editor and there is no version-from or aircraft ID. Move them to the new rules (round display can then edit them too).

## 6. Storage on each device

- [ ] Round display (ESP32): Preferences (flash, wear levelled). Already used for the pitch offset, speeds, engine hours, oil change.
- [ ] Feather backup display (RP2040): two slots with a checksum (as the speeds).
- [ ] Pi: one settings file, written atomically and only on a change. Later in the small writable partition (PLAN 30, read-only system).
- [ ] Backup: a USB or Pi command that saves all settings to a text file on the Mac, kept in git, and can load it back into a new or replaced unit.

## 7. On the bus

- [ ] Message layout for the new groups. Engine settings will need more than the two frames the speeds use; probably a multi-frame transfer (the same need as the route, PLAN 29).
- [ ] Free CAN IDs for it (check Protocol/can_messages.yaml).
- [ ] Bus load: only on change and slowly in the background, so small.

## 8. Safety

- [ ] Engine and airframe settings can be changed on the ground only (engine stopped, as Garmin's configuration mode).
- [ ] Risky items (alarm limits, calibration) need a hold to confirm.
- [ ] A shared setting changed on one screen shows on the other at once, so nobody is surprised.
- [ ] The aircraft build refuses test settings (as AIRCRAFT_BUILD does now).

## 9. Next steps after this list

- [ ] Read the Blaze 1.23 setup chapters and the Garmin engine configuration (which Garmin manuals, where?).
- [ ] Full settings table (name, units, range, default, shared or local, ground-only).
- [ ] Message layout and storage design.
- [ ] Menu on the round display; first group end to end (pulses per rev and limits), Pi engine page using it.
- [ ] The rest, one group at a time.
