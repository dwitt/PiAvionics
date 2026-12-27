# PiAvionics plan

Agreed 2026-10-27. Item numbers are kept from the review so earlier references still work (gaps are dropped items).

## Scope decisions

- The backup display (Sensors/Backup_Display) is only a backup. It backs up both the Pi EFIS and the MGL EMS-2, which is the primary engine monitor.
- The Pi EFIS gets no Engine page (reopened 2026-12-04: David wants the round display's engine screens as a possible lower portion of the Pi EFIS, see item 26). The conversion table (`Protocol/engine_conversions.yaml`, `Protocol/engine_convert.py`) stays as the reference for the backup display only.
- No EGT caution (the EMS-2 manual gives none). EGT has a high alarm only.
- No request for the uAvionix UCP ICD. The tailBeaconX serial research stays in RESUME.md as a note only.

## A. Engine alarms

1. ~~Gate the low oil pressure alarm on RPM, so it stays quiet on a stopped engine.~~ Dropped 2026-12-26 (David): the engine warnings work as warning lights and count with the engine stopped too (item 25).
2. Volts limits and alarms: done in firmware 1.7.42 (low 11.0 alarm and 12.0 caution, high 14.8 caution and 15.5 alarm). Amps limits: on the Pi and the round display since 2026-12-24 (settings, off until chosen; since 2026-12-26 the low ones count with the engine stopped too), with a caution for an alternator that does not charge; choose them after the current sensor is calibrated (item 11). Not yet on the Feather backup display.
3. Add a simulated high CHT/EGT mode, to test those alarms without probes.

## B. Backup display

4. Done 2026-12-24 on the Pi EFIS and the round display (C or F, psi or bar, inHg or hPa; they start in C, psi and inHg). The Feather backup display is still fixed in psi and F.
5. Line up the G on the Flight page with HDG and ALT.
5a. Module status annunciator: an Adafruit 0.54" quad 14-segment alphanumeric display (HT16K33, I2C, default 0x70; the Feather wing or the STEMMA QT backpack, which can sit on the panel on a cable) showing the status letters I A G E, one character per module, on every LCD page.
    - Same scheme as now: capital steady = OK, lower case steady = degraded or starting, a letter flashing against `-` = failed or no heartbeat.
    - Frees the status letters from row 3 of the Flight page; matters if the LCD becomes 24x2 (not decided).
    - Brightness (16 levels) could be a field on the System page.
    - Optional and must not stop the sketch if it is missing (the 25 ms I2C timeout applies, and it must not trip the watchdog).
    - Check: the product and its I2C address against 0x20 (LCD backpack) and 0x36 (encoder); the 3.3 V current at full brightness; wing stack or panel backpack.
    - Possible later uses, not decided: a flashing alarm word (OILP, CHT3) until acknowledged; QNH as `30.30`.

## D. Bench and hardware

9. Check the real VDO senders: oil T in hot water, oil pressure against a known pressure.
10. RPM source decided 2026-10-30: the alternator stator is the primary and the Littelfuse 55505 Hall geartooth sensor on the flywheel ring gear is the backup, one on each RDAC RPM input. Still to do:
    - Count the ring gear teeth (the toothed part is magnetic, so the sensor will see it). **Tooth count: not known yet.**
    - Measure the stator output on the bench before connecting it. The RDAC manual gives no maximum input voltage; add a series resistor if it is well above 35 V peak to peak.
    - Settings for both inputs: low gain, ballast off, filter off, sensitivity trimmer set well below the signal.
    - Hall wiring: black GND to the RDAC ground (engine block), white/black OUT to the RPM input (internal pull-up, no external one), red VDD to the 12 V supply (not `5VOU`: VDD minus 2 V is below the 4 V peak to peak low-gain minimum). Rated to 15 kHz and 2 mm air gap.
    - Bench-test that the RDAC counts the Hall pulse rate (teeth x rpm / 60) and that the flywheel magnets do not disturb the sensor.
    - Firmware: one pulses-per-rev value per input (the stator is 6) and a rule for choosing between the two, then the oil pressure gate (item 1). Enter both values in the EMS-2 setup (item 14).
    - Done 2026-12-06 for RPM 1: the stator at 6 pulses a revolution (Protocol/engine_conversions.yaml 1.1.3; EFIS server engine_data.py 1.0.2; BackupEFIS 1.0.118; Backup_Display 1.7.45). RPM now shows 0 with no stator signal, and "running" comes from RPM (500 and up) on the EFIS and the round display, so a bench resistor on OIL P no longer counts as running and gives no low oil pressure alarm there. Check against idle (800 to 900) or a hand tachometer on the first engine run. Still to do: RPM 2 (tooth count), the rule for choosing between them, the oil pressure gate on the Feather backup display (item 1).
    - Done 2026-12-24: pulses per revolution for both inputs, which RPM is shown (RPM 1, RPM 2 or the higher), and the RPM limits are settings on the Pi and the round display. The sensors page shows what each input reads, to set RPM 2 without counting teeth. **Check before relying on RPM 2: the RDAC can send at most 205350 pulses a minute (MGL CAN protocol), which is only about 1580 RPM with 130 teeth.** A sensor on something with fewer teeth or magnets (up to about 45 a revolution for 4500 RPM) would work.
    - David (2026-12-06): in the end every setting like this (pulses per revolution, sender constants, limits) should be configurable, not a code constant.
11. Calibrate the LM335 and the current sensor (zero and gain: on the Pi or the round display, Engine, Amps, Sensor, since 2026-12-24). First decide where the current sensor goes: battery line or panel feed.
12. Confirm the thermocouple-to-cylinder wiring.
13. Buy the EGT probes.
13a. Test and set the crowbar OVP module (`Crowbar_OVP/`, trimmer RV1). It must trip clearly above the 15.5 V high alarm, about 16 V, so the display warns before the bus is shorted. Not yet tested or set.
14. Set up the EMS-2 (including the oil T sender type VDO 150, so it agrees with the backup display). The checklist is `EMS2_SETUP.md`; do it when the EMS-2 is online.
32. The knobs (Adafruit rotary encoders) can lock up and hold their I2C wires until the power is cut (2026-12-06 and 2026-12-24). What we know, the options (Pi-controlled knob power, patched knob firmware, another board) and what it takes to program a board are in `Electronics/Rotary_Encoder/ENCODER_NOTES.md`. Undecided; first look at what programming a board involves, on a spare.

## E. Docs

15. Update RESUME.md and the memory file with the alarms, acknowledge, CYL label, HDG move, start with PG selected, the dropped EGT caution and the scope decisions above.

## F. Parked

16. Aircraft test of the slip ball, horizon and G on both displays.
17. COM radio Feather module (GTR 205x, RS-232 `$PGRMC`).
19. Airport data source (OurAirports vs NASR). Waits on which airport David flies from.
20. Flight plan transfer from ForeFlight to the Pi at the aircraft. Needs a way to switch the Pi's local network on, and a fixed Samba share (the path is `/home/pi` but the user is `david`). Merges the old items 20 and 21.
    - Idea (David, 2026-12-05): a separate ESP32 Wi-Fi bridge module on the CAN bus, keeping the radio off the EFIS. GDL 90 out to ForeFlight (attitude, GPS, engine) is an open format; sending a route from ForeFlight to other avionics is, as far as known, not open, so a `.fpl` export may stay the way the route gets in.

## G. System test

22. Write and run the full system test table (this was "plan step 7"). It covers pulling each module's CAN cable and closing the Pi page, and checking that the failure detection and heartbeat bits respond correctly. Do it last, once the module set is final.

## H. Data logging

Two independent loggers, so one failure mode does not lose everything. The tail module is the one more likely to survive a crash; the Pi log is the convenient one.

23. Tail logger: a separate board on the CAN bus that only listens (not the backup display: a shared SPI bus with the CAN chip and an SD card that can stall or fail would put the backup at risk).
    - Hardware: Feather RP2040, CAN FeatherWing, SD card (an Adalogger FeatherWing has the slot and an RTC; check its SD chip select against CAN CS 7). MCP2515 in listen-only mode (check the patched library supports it).
    - Location: in the tail rather than the panel, so it has a better chance of surviving a crash. Needs only power and the CAN bus.
    - Log raw CAN frames (timestamp, ID, 8 bytes, about 16 bytes a frame, a few MB an hour) and decode later with the `Protocol/` yaml files. UTC from the GPS time on the bus; no RTC needed.
    - Write from a RAM buffer, flush about once a second (power can go with no warning); a new file at each power-up. The sketch must run with no card or a bad one.
    - Not the internal flash for logging while receiving: a flash erase stops both cores for tens of ms and CAN frames would be lost. Later option: a small SPI FRAM chip (no erase, fast, unlimited endurance) as a ring buffer of the last few minutes; check the sizes available.
    - Later: offload over the CAN bus after landing. A request and response protocol on low-priority IDs (file list, then numbered chunks with a CRC and retry), only when the engine is stopped. About 15 KB/s at best on a 250 kbit/s bus, so minutes per flight hour. It reads from the SD or the FRAM, so it also recovers the data if the card goes bad.
    - Open decisions: log from power-up or only with the engine running; whether it sends a heartbeat so the displays show it as a module (a new heartbeat ID in the protocol); whether to just pull the card first and add the CAN offload later.
24. Pi EFIS logger: the server already has every value at 20 Hz, so it writes decoded CSV or JSON lines, no new hardware.
    - Not on the boot SD card (corruption on power loss): a USB stick, or at least a separate partition with regular flushes.
    - Getting the data off: pull the USB stick, or serve it on the Samba share from item 20 when the network is on.
    - Later: after landing, the Pi pulls the tail log over the CAN bus (item 23) and stores it beside its own.
    - Suggested order: this first (no hardware, shows what is worth logging), then item 23 with the SD card only.

## I. Round engine display (BackupEFIS engine pages)

25. Oil sender start-up and off-scale rules. Decided 2026-12-04: for now follow the Blaze EMS-2 (manual 1.23): alarms inhibited for the first 10 s after power-up, each limit a plain threshold, "running" from an RPM threshold (the Blaze's HOBBS RPM). The Blaze manual says nothing about start-up checks, warm-up or off-scale senders. Open, for when David fine-tunes the instrument:
    - Done 2026-12-05 (engine_data.py 1.0.1, BackupEFIS 1.0.115): past the end of the range shows LO / HI and is not a failure (oil T below 104 F LO, no alarm (since 2026-12-24 it reads down to -40 F, VDO's own table, and has the cold oil cautions); oil P above about 77 psi HI, no alarm; oil T above 320 F HI, an alarm). Failed (red X) only when open, shorted, or oil P past the sender's end stop (over 250 ohm, a bad connection). David: the alarms stay as they are for now (10 s inhibit, then plain limits that clear themselves); the start-up logic below is for later.
    - David's start-up logic, as an improvement over the Blaze: flash all alarms for 5 s at power-up (a lamp test) then clear them; with RPM below the running threshold, zero or LO values do not alarm; after RPM comes up, oil P must start to move within 10 s and be in the green (20 psi) within 30 s, else an alarm; oil T has no low alarm while warming (an optional "not warmed up after N minutes" caution); once in the green, leaving it is a normal alarm. The times as settings (code constants first, maybe the knob later).
    - **Decided 2026-12-26 (David), in place of "zero or LO values do not alarm below the running RPM":** the engine warnings work as warning lights, as the Blaze and the Garmin. The low oil pressure, low RPM and low amps limits count with the engine stopped too. An alarm already there when the first 10 s end counts as acknowledged: steady red, and it goes out when the value is good. One that comes later flashes. The cold oil and alternator cautions still need the RPM. Done on the Pi (engine_data.py 1.0.9) and the round display (1.0.155), not loaded yet.
    - Oil P off the top of the scale on a cold engine: alarm, caution or HI only?
    - Until RPM is calibrated, "running" comes from oil P >= 5 psi, which cannot catch "started without oil pressure". Option: alternator volts above about 13.5 V as the running signal.
    - Set the Blaze's own limits to match, and watch what it actually does on a cold start (the manual is silent).
26. Engine screens on the Pi EFIS (see the reopened scope decision). The round display's main engine page, redrawn for the HSI's canvas (the lower half in portrait, the right half in landscape).
    - Layout done 2026-12-04: `EFIS/support/engineDisplay.mjs` 1.0.9, portrait (576 x 512) and landscape (512 x 576) tables chosen by the canvas shape, EFIS box and font sizes, the GI 275 green. Shown only with `?engine=1`, `alerts`, `top` or `off` (fixed test values); David checked it on the Pi's own screen.
    - Decided 2026-12-04 for the first version: the main page only (cylinders/lean and timers pages later); a Menu setting "Lower display: HSI / Engine" (a knob later, with the second knob); with the HSI showing, an engine caution or alarm shows an ENGINE annunciation on the PFD, no automatic page switch; a new alarm flashes for a few seconds then stays steady, like the EFIS annunciators (a real acknowledge comes with the knob); flight time from the server, no engine hours on the Pi (the round display and the Blaze keep them).
    - Server done 2026-12-04 (EFIS server 1.7.13, `EFIS/engine_data.py` 1.0.0): it listens to the RDAC frames (the RDAC sends by itself; 0x019 only gets its calibration reply) and publishes "engine" in the JSON with the round display's rules (conversions, 10 s inhibit, dead bands, failed senders). Facts only: the page builds the alert list. Checked live on the bench: the values match the frames decoded by hand.
    - Page done 2026-12-04 (page 0.8.50, `engineDisplay.mjs` 1.0.10, `engineView.mjs` 1.0.0): live values with dashes for RPM, MAP and amps, red X's for failed senders, the alert list and flash-then-steady, the ENGINE annunciation, the Menu row "Lower Display". David saw it live on the Pi 2026-12-04.
    - Menu settings kept across restarts, done 2026-12-05 (server 1.7.14, `EFIS/display_settings.py` 1.0.0; page 0.8.51, `displaySettings.mjs` 1.0.0). The kiosk's browser storage is in /run, so the server keeps the Pi page's Menu rows (Lower Display, Slip Cue, V-Speed Tags, Std Rate Marks), the Maintenance rows and the CDI scale in `~/EFIS/display_settings.json` (not copied by copytopiefis.sh). Written 3 s after the last change and only when a value changed. Viewers keep their own in their browser. Not brightness (starts at 100). To do: David's check across a reboot.
    - Knobs, decided 2026-12-27 (David), in place of the QNH-only upper knob: the upper knob works the flight display, with the round display's list, order and rest on the QNH, but the heading bug is in that list only while the HSI is not showing (or a knob has failed); the lower knob works the lower half. On the HSI it is the heading bug for now, until the HSI's own knob use is designed (on both displays, perhaps with the flight plan). Held 3 s it changes between the HSI and the engine page, 6 s is full brightness. If the upper knob fails, the lower one works the flight display's list. Built and tested on the Mac 2026-12-27 (server 1.7.38, page 0.8.78, `lowerKnob.mjs`, `holdMessage.mjs`); on the Pi since the same day, David: seems okay.
    - The Cylinders and Timers pages and lean mode on the Pi: built and tested on the Mac 2026-12-27 (server 1.7.39, page 0.8.79, `enginePages.mjs`), not on the Pi yet. The round display's rules and words; the lower knob works them, a touch on the page dots shows the next page. The highest and lowest of this flight are each display's own; the flight time and the oil change are shared. A push on the main page does nothing yet.
    - Alarms the same on every display, done 2026-12-27 (server 1.7.40, page 0.8.80, BackupEFIS 1.0.159, Backup_Display 1.7.55; tested on the Mac; loaded on the Pi and both displays 2026-12-27): on the Pi an engine alarm flashes (its annunciation and its digits) until acknowledged by a push of the lower knob on the engine page or a touch on the annunciations; with the HSI showing, the red ENGINE flashes until then, and a touch on it opens the engine page and acknowledges. With more than four alerts the push also shows them all for 5 s (the round display's alert list). An acknowledgement is shared (0x4A8 block, David: "Yes, share it"): it counts for the alarms that are on at the other display too. The red ENGINE on the round display's EFIS screen now also flashes until acknowledged, not for 5 s. The Feather takes part. Bench check passed 2026-12-27 (David): acknowledged on each of the three in turn, all three stopped flashing each time. First finding (David, 2026-12-27): the Feather had a `!` on every value and nothing flashed. A limit that is off was NAN, and on the RP2040 NAN plus the dead band is infinity, so every value was below it: always in alarm since the start-up, and so known (since 1.7.53; the tests on the Mac cannot show it). Fixed in Backup_Display 1.7.56, loaded the same day. The IMU asks for NAN before it calculates, so it is not affected.
    - UTC or local time, loaded on all three 2026-12-27, David tried it: works well (page 0.8.81, BackupEFIS 1.0.160, Backup_Display 1.7.57): the time box on the round display's EFIS screen and the time on the Feather's GPS page are chosen with the knob and switch between UTC (Z) and local (L); each display keeps its own choice. The Feather now follows the clock settings too. The Pi keeps its two boxes (David); the local one has rounded corners all round.
    - The Pi's Menu with the upper knob, on the Pi 2026-12-27, David tried it: fine (page 0.8.82, `menuPages.mjs`; 0.8.84: the Engine menu, too tall for the screen, is in two columns): the Menu button is the knob's last item (one click back from the QNH) and a push opens it; in the menus a turn moves the highlight and a push presses it. Back and Cancel, a touch beside a menu, and OK after a save go to the menu before, not out of the Menu. Touch works as before; numbers are typed on the screen (David).
    - Manuals to change: the shared acknowledge and the alert list on the Pi; the time box on the round display and the Feather; the Menu with the knob, and Back.
    - The round display's HSI, first version without the flight plan, loaded 2026-12-27, bench check to do (1.0.162 loaded 2026-12-27: 28 frames a second with live data, 18 before the compass was drawn with whole numbers, the EFIS 25; 1.0.163, loaded 2026-12-27: the arrow at the top edge pointing down, and the heading bug turned over so that the arrow fits in its V, as on the Pi (David); 1.0.164, loaded the same day: the V is clear; BackupEFIS 1.0.161, `HsiPage.ino`): the compass fills the display, laid out as the GI 275's (David chose it from `ESP32-S3_EFIS/hsi_drawing.png`), with the heading bug, GPS track, ground speed, wind (`WindEstimate.h`, the Pi's method) and GPS fix. The hold goes EFIS, HSI, engine, settings. The course needle, waypoint and distance wait for item 29.
    - Later (David, 2026-12-27): the flight plan from CAN on the round HSI (item 29); vertical speed, compass calibration and recording on the Pi still to be talked about.
    - Manuals to change when this is on the Pi: the knobs in the EFIS User Manual (knob table, setting the QNH, choosing an item, quick reference) and in the Technical Manual; and the Pi's Cylinders and Timers pages and lean mode.
    - Small follow-up for both displays: hide a cylinder's "highest this flight" mark while it is below the bottom of the scale.

27. No simulation in the aircraft (David, 2026-12-04): the aircraft build of the round display must not be able to run a simulation by accident. SIMULATE and DEBUG are compile-time switches, so a build without them has no simulation code and no serial test commands (!e, !h, !k, !m). Since 1.0.109 a SIMULATE build never writes the engine hours or oil change to flash. Done in 1.0.113: any test switch (DEBUG, SIMULATE, SERIAL_CAN_BRIDGE or a _TEST switch) makes a bench build, which shows "BENCH 1.0.113" at the top of the screen in both modes; uncommenting AIRCRAFT_BUILD stops the compile (#error) if any of them is on. Checked: the aircraft build compiles only with all of them off.

## J. Shared data and the Pi's SD card (David, 2026-12-05)

28. Aircraft settings shared on CAN. Some settings (V-speeds, airspeed limits) would be useful on the round displays, and the EFIS should not be the only copy. Proposed: no dedicated storage module (it would be another single point of failure). The EFIS stays the place they are edited; on a change, and slowly in the background, it sends them on the bus with a version number and a checksum; each device that needs them keeps the last copy in its own flash (ESP32 NVS; RP2040 two slots with a checksum); if the EFIS's file is missing or damaged it asks on the bus and a device with a copy answers. Needs the message layout. Screen preferences (item 26's Menu settings) stay on each screen. Decided 2026-12-05 (David): the speeds first (Vso, Vs1, Vfe, Vno, Vne, Vr, Vg, Vx, Vy, knots, one byte each, two messages in the free range 0x460 and up); the pitch offset later, as its own step (it changes in flight on either display, so it needs a rule for which one wins). Edited only on the EFIS. The round display and the Feather backup display both receive and keep them; no indication of where a display's speeds came from. Done 2026-12-06: CAN block 0x460-0x467 (Protocol/can_messages.yaml); EFIS server 1.7.16 (speeds_can.py; aircraft_settings.py only sends and writes groups that came from the file, and takes a display's copy back when its file is missing or damaged; speeds limited to 255 kt); BackupEFIS 1.0.117 (Speeds.ino, the tags and tape colours follow the EFIS, kept in its flash); Backup_Display 1.7.44 (kept in its flash, answers, not shown yet). Checked on the bench: the EFIS took the backup display's copy back after its file was removed; both displays keep their copy across a restart. The round display gets the bus through the Mac bridge until its CAN transceiver is fitted. **2026-12-24:** the speeds can be changed on the round display as well as the Pi, and each follows the other (SETTINGS.md section 7; 0x468 to 0x473).
29. Route and active leg on CAN for a backup HSI. The route is only on the EFIS today; if it goes down, a round HSI would lose it. The EFIS sends the route (about 60 frames for 20 waypoints) and the active leg on a change and slowly in the background; the receiver keeps it and computes course and distance from the GPS module's position. Needs a multi-frame message layout.
30. The Pi's SD card: fewer writes and safe power cuts. David wants to move away from regular SD card writes and worries about power being pulled. Measured 2026-12-05: about 18 MB written in the first 3.5 h after a boot; the system log is persistent (`/etc/systemd/journald.conf.d/50-persistent.conf`, 50 MB, synced every 5 min), the server appends to `/var/log/piefis.log`, and the apt, man-db, dpkg backup and zram writeback timers run; Chromium is already in /run. Steps, roughly in order:
    - Logs in RAM and the timers off (updates by hand on the ground): planned 2026-12-05, see `EFIS/linux/SD_CARD.md` (system log and /var/log in RAM, hourly log rotation, logs saved at a clean shutdown to `~/saved_logs`, last 3 kept; apt, man-db, dpkg backup and e2scrub timers off; swap in RAM only). Measured 2026-12-05 before: about 11 MB an hour (65 MB in 5 h 51 min).
    - Pi software brought up to date 2026-12-05 on a copy: the running card was copied file by file onto a second card (new PARTUUID 609b68dc), which now runs the EFIS; the original card (Debian 13, kernel 6.12, Chromium 144, labwc 0.9) is kept unchanged as the fallback. 271 packages: kernel 6.18.65, Chromium 156, labwc 0.20.2, Mesa 26.2. `rpi-eeprom` is held (`apt-mark hold`), so the Pi 4's bootloader chip is unchanged and the old card still boots as before. The new kernel renamed the backlight (10-0045 to panel_backlight@1): server 1.7.15 finds either. Checked: CAN, touch mapping, knob, Samba share, RAM logs, shutdown button and saved logs, orientation. Log on the Pi: ~/upgrade_2026-12-05.log.
    - Aircraft card, decided 2026-12-05: no industrial card (too expensive for the flying David does, with the round display and the Blaze EMS-2 as backups). A consumer endurance card (SanDisk High Endurance or Samsung PRO Endurance, 32 GB, from a proper store) plus a second one as a spare copy kept in the aircraft, both copied the same way; the read-only system (below) does more for power cuts.
    - A clean shutdown when the master goes off: a hold-up supply (supercapacitor or UPS board) and a power-lost signal, tied in with the sleep button.
    - A read-only system (the Raspberry Pi OS overlay) with a small writable partition for the settings files.
    - A high-endurance SD card (see the decision above: consumer endurance card and a spare copy, not industrial).
    - Item 28's copies on the bus, so the card is not the only copy.
    - Item 24 (Pi flight logger) writes all flight: a USB stick or the tail logger (item 23) rather than the boot card.

## K. Compass in the airplane (David, 2026-12-23)

31. Correct the compass for the airplane, by turning it on the ground in 45 degree steps. For after the IMU is installed. The tumble calibration (round display, BackupEFIS 1.0.131, IMU_AHRS 1.0.24) corrects only what turns with the IMU by itself: the sensor, its case, screws and DE9. The airplane's own magnetism (steel rods, wiring, engine) needs this second step, which adds to the tumble and does not replace it.
    - First: check the mounting spot before drilling (live field readings while the controls are moved and the electrics switched; needs a small screen). Then tumble outdoors, away from the airplane, fully assembled with its own plug.
    - To build: an airplane mode on the round display's compass page, eight stops, that works out the airplane's part and saves it in the IMU with the tumble calibration. The turn test already measures the error, but does not correct it.
    - Doing it: level ground away from hangars, vehicles and concrete with steel in it; canopy closed, radios on, engine running or at least a few headings checked that way; start on one known direction (a compass rose), which also shows whether the IMU is mounted slightly turned.

## Dropped

- 6 to 8: Main EFIS engine page (reopened 2026-12-04 as item 26).
- 18: tailBeaconX UCP ICD request.
