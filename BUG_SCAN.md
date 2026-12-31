# Bug scan, 2026-12-25

A read-through of all our code for bugs, at commit `faa00c2` (round display 1.0.153, server 1.7.31,
page 0.8.70, AIR 1.0.40, IMU 1.0.25, GPS 1.0.12, character display 1.7.46). Nothing was changed by
the scan and nothing was run on hardware.

How to use this list: tick an item when it is fixed, or strike it out when we decide to leave it.
Each item says where it is, what goes wrong, how sure we are, and one idea for a fix (an idea only,
to be talked over).

How sure:
- **Checked** — I read the code myself and it does what the item says.
- **Reported** — a reviewer traced it; I have not re-read it.
- **Possible** — the code allows it, but it needs something we have not seen or measured.

Sizes such as "about 4 degrees" are calculations, not measurements.

**Other display** notes (added 2026-12-25): for each item found on the Pi only or on the round
display only, how the other one does the same job, and which way the fix should go so the two
match. Four readers compared the code; I checked the main findings against the code myself, not every line.
Differences that are not faults are in group K (items 82 to 99).

**[WAITING]** in a title: the fault is in someone else's library, and we are holding off (items 33, 34 and 35, and the
library's half of 37). Find them with a search for `[WAITING]`.

Not covered: MotionCal's third-party C code, `Legacy/`, the fonts, the PixiJS library. A few bench
tools and the calibration scripts' screens were only skimmed.

---

## A. Fix before flying (wrong flight data on a display)

- [x] **1. Pi HSI: the CDI bar is on the wrong side**
  - Where: `EFIS/support/hsi.mjs:1332` (drawn at `:420`), `EFIS/support/efis-display.js:1160`, `EFIS/flightplan.py:56`
  - What: the server gives cross-track as positive when the aircraft is right of course, and the page draws the bar to the right for a positive value. Right of course, the bar is on the right, but the course is on the left. Flying towards the bar takes you further off.
  - Sure: Checked. I ran the server's calculation: east of a northbound leg gives +4.2 NM.
  - Fix idea: draw the bar at minus the cross-track on the page, and add a test.
  - **Fixed 2026-12-25** (page 0.8.71, hsi.mjs 1.0.21): the bar is drawn on the other side; the sign is tested in `EFIS/tests/test_flightplan.py`. Seen on the Mac, not yet on the Pi.

- [x] **2. AIR module: a restart in flight loses or corrupts airspeed**
  - Where: `Sensors/AIR_Module/MS4525DO.cpp:44` and `:265`, `Sensors/AIR_Module/AIR_Module.ino:774` and `:819`
  - What: the pitot sensor is zeroed at every start, and the "is the sensor there" test only passes within about 270 Pa of zero (about 41 kt). A restart above 41 kt (watchdog, power dip, master cycled): pitot "not found", airspeed failed until the next start on the ground. A restart below 41 kt with air on the pitot: that pressure becomes the zero, so airspeed under-reads and is flagged good (zeroed at 35 kt, a true 60 kt reads about 49). The AOA sensor is the same.
  - Sure: Checked. ISSUES.md item 8 notes the zero is only taken at power-up, but not this result.
  - Fix idea: tell that the sensor is there from its I2C answer and status bits, not from the pressure. Keep the last good zero in flash, and take a new one only at a power-on start with the pressure near zero and steady.
  - **Decided 2026-12-25 (not started):**
    - The zero is kept in the AIR module's own flash (the Feather's), written only when a new zero is taken at a start, never in flight.
    - At each start the saved zero is used straight away. A new zero is taken only if the reading is steady and within 36 Pa (15 kt) either way of the **saved** zero (relative to the last zero, not to the factory zero), so slow drift is followed in small steps. It is saved only if it differs by more than a few counts.
    - Over the limit: keep the saved zero and report "zero not taken" in the heartbeat. Each start also reports how far the new zero is from the saved one, to learn the real drift. If that comes near 36 Pa, raise the limit to about 20 kt (65 Pa).
    - First power-up or a replaced sensor (no saved zero): assume on the ground and not moving, take the zero as read. To go in the technical manual and the user manuals.
    - A manual zero command on USB only for now (from a display later, ISSUES.md item 9).
    - A wide absolute check stays as a fault test only: a zero more than about 270 Pa from the factory value flags the pitot as failed.
    - Sensor figures (±1 psi part, about 1 Pa per count): accuracy ±34 Pa, long-term drift ±69 Pa, total error band ±138 Pa over -10 to 85 C; measured noise at rest about 5 Pa.
  - **Fixed 2026-12-25 as decided** (AIR module 1.0.41, MS4525DO driver 1.1.2). Built; the rules were run on the Mac with the code cut out of the sketch (first start, inside and outside 36 Pa, not steady, no answer, drift followed in steps, fault limit, damaged record). Not loaded, so not tried with the real sensors or the real flash.
    - The AOA sensor gets the same, with its own saved zero.
    - "Zero not taken" in the heartbeat: sensors bit 4 (pitot) and bit 5 (AOA) are set when a new zero was taken at this start, clear when the saved one is in use. No display shows them yet.
    - The drift record is in the module's `?` report on USB: the zero in use, the saved one, what this start read, how many Pa apart and how steady.
    - "Steady" is: the 32 readings no more than 40 counts (42 Pa) apart. This is a guess from the 5 Pa noise; the `?` report shows the real figure at each start.
    - "A few counts": a new zero is written to the flash when it is more than 3 counts (3 Pa) from the saved one.
    - A sensor that does not answer at a start now comes back when it does, using its saved zero. Before, it stayed off until the next start.
    - The manual zero is `!Z` on USB. It takes the zero as read and saves it, so it is also what to do after a sensor is replaced.
    - Loading 1.0.41 the first time counts as a first power-up: do it on the ground in still air with nothing on the pitot.
  - **Both limits (steady 40 counts, write when more than 3 counts away) accepted by David, 2026-12-25.** To be checked against the `?` report over the first few starts with the real sensor.

- [x] **3. Character display: shows simulated data as real if its CAN chip is not found**
  - Where: `Sensors/Backup_Display/Backup_Display.ino:931` and `:965`
  - What: `simulate = !canUp`. If the MCP2515 does not answer at start (or after a watchdog restart in flight), the Flight page shows moving made-up airspeed, altitude and horizon, with the status letters I A G E all OK. The only clues are "29.92?" and "CAN 0/s" on the System page.
  - Sure: Checked. It is documented in the sketch as the default, but it contradicts "missing or stale shows as dashes".
  - Fix idea: never simulate by default; with no CAN chip show dashes and "NO CAN". Simulation only by the `M1` command.
  - **Fixed 2026-12-25** (character display 1.7.47): it never simulates unless told to with `M 1`. With no CAN chip every value is dashes and NO CAN shows on the bottom line of every page but the Engine page (no room there; its values are all dashes). On the Flight page it takes the place of the status letters. Built; not loaded, and not seen on the display.

- [x] **4. Character display: a failed knob read can become a huge turn**
  - Where: `Sensors/Backup_Display/Backup_Display.ino:618`; the Adafruit seesaw library's `getEncoderDelta()` (it ignores a failed read and returns whatever was in memory)
  - What: in QNH adjust, one failed I2C read can give thousands of clicks, which clamps the QNH to 28.00 or 31.00 and sends it at once. The AIR module and every display take it, and all altitudes shift by up to 1,000 to 1,900 ft. The button read on `:621` has the same weakness (a false push).
  - Sure: Checked in the code and the library. Possible in practice: it needs one failed read.
  - Fix idea: read the knob with our own checked read, as the round display does, and throw away more than 20 clicks in one read.
  - **Fixed 2026-12-25** (character display 1.7.47): the knob and its button are read with our own checked reads, the same as the round display. A failed read is no turn and leaves the button as it was; more than 20 clicks in one read is thrown away. The once-a-second serial line counts the bad reads. Built; not loaded.

- [x] **5. Round display: a failed knob read during a press counts as letting go**
  - Where: `ESP32-S3_EFIS/BackupEFIS/UserInput.ino:303`, `:162`, `:340`
  - What: on a failed button read `pressed` stays false. Only the "change screens" hold is protected. One push with a bad read in the middle becomes two pushes. A 3 s hold with a bad read fires the sync (QNH from GPS sent to the bus, pitch offset zeroed) or the choice on a DO NOT MATCH page. The file's header says "a bad bus can never make a press".
  - Sure: Checked. How often depends on the I2C error rate, which is not measured.
  - Fix idea: on a failed read keep the button as it was at the last good read.
  - **Fixed 2026-12-25** (round display 1.0.154): a failed read leaves the button as it was at the last good read. If the reads go on failing for 0.5 s with the button down, the knob is taken as gone: the button counts as let go and that does nothing (no push, no sync, no change of screen). Built; not loaded, and not tried with real failed reads.

- [x] **6. IMU: a sensor dropout of 0.2 to 1 s resumes without a filter restart**
  - Where: `Sensors/IMU_AHRS/IMU_AHRS.ino:997`, `LONG_OUTAGE_MS` at `:154`
  - What: the filter only starts over after more than 1 s without data. A 0.9 s dropout during a 25 deg/s roll leaves the bank about 20 degrees wrong, sent as good, and the accelerometer pulls it back at only about 0.5 deg/s, so it takes about a minute. A restart would settle in 1 to 2 s.
  - Sure: Checked (the path). The trigger is an I2C glitch.
  - Fix idea: restart the filter after any outage longer than about 0.2 s, or send the markers until it has settled again.
  - **Decided 2026-12-25 (not started):** not a plain restart (a restart sets pitch and roll from the raw accelerometer, which reads wings level in a balanced turn, and throws away the heading and the gyro drift). Instead:
    - After any dropout long enough to be marked failed (0.2 s), keep the attitude, heading and gyro drift and put the filter back into its quick-settle phase (the fast correction it uses just after a start, which allows for the turn using the speed). A 20 degree error is then gone in about 2 s.
    - Send the "not valid" markers for those 2 s.
    - The restart after more than 1 s stays, but its markers are lengthened from about 0.1 s to 2 s as well (see also item 38).
    - Limit that remains: quick-settle in a turn needs airspeed or GPS speed on the bus.
  - **Fixed 2026-12-25, not quite as decided** (IMU 1.0.26, AttitudeFilter 1.0.3, ahrs_sim 1.0.4). Built and run in the simulator; not loaded, not tried on the bench.
    - Why not as decided: in the simulator the quick-settle alone made a short dropout in rough air worse. With 0.2 g bumps, 0.5 s without readings in straight flight went from 1 degree of error (as it was) to 7 to 19 degrees, because for those seconds the horizon follows the bumps.
    - What it does now: (1) through the gap the filter assumes the aircraft kept rotating at the average of the rate just before and just after it (it used to count any gap as 0.1 s). (2) The accelerometer may then correct quickly, but only by up to about a third of the rotation assumed in the gap. So a gap while rolling is put right quickly, and a gap while not rolling changes almost nothing.
    - "Not valid" is sent (and the heartbeat says starting) until the filter says the horizon has settled, not for a fixed 2 s. That was 1.6 to 3.4 s in the tests. With no speed at all in a turn the accelerometer cannot be used, so nothing is sent until the turn ends (34 s in the test); before, a 30 degree error was sent as good for that time.
    - The restart after more than 1 s is kept; its "not valid" time is now also until settled (5 s in the test, counting the 3 s without readings).
    - Simulator, 0.9 s without readings while rolling into a 45 degree bank at about 25 deg/s, worst of 24 noise patterns, largest horizon error once the attitude is sent again: with airspeed in smooth air 2.0 degrees (was 30.6); rolling out 2.3 (27.7); with the GPS speed in a 20 kt wind 11.7 (30.6); in 0.2 g bumps 14.2 (30.0). In the last two the accelerometer itself is that far out in a steep turn, so part of the error stays for about 20 s.
    - 0.5 s without readings in straight flight or a standard turn in 0.2 g bumps: 2.2 and 2.4 degrees, the same as with no dropout.
    - The 38 tests there were before give the same results within 0.5 degrees, all inside their limits.
    - Not checked against a recording of the real sensors (no card with a log was in the Mac).
  - **Accepted as built by David, 2026-12-25.**

- [x] **7. IMU: the heading is not re-seeded when the magnetometer comes back**
  - Where: `Sensors/IMU_AHRS/IMU_AHRS.ino:995` to `:1007`, `:1097`
  - What: after the magnetometer has been lost for some minutes the gyro-only heading has drifted. When it returns the heartbeat says OK at once, but the heading creeps back over 20 s (100 s while turning), tens of degrees off with no flag. The compass command path restarts the filter for this reason; this path does not.
  - Sure: Reported (I read the lines around it, not the whole path).
  - Fix idea: when the magnetometer returns after a long loss, set the heading from it straight away.
  - Sure (2026-12-25): Checked. The pull back is at the normal 20 s rate (slower in a turn), and part of the error is learned as gyro drift meanwhile.
  - **Decided 2026-12-25 (not started):** when the magnetometer returns after being marked failed, set the heading from it in one step, as the filter does at a start, from the average of the first few readings (about 0.1 s). Pitch, roll and the gyro drift are kept. Done after every loss, short or long.
  - **Fixed 2026-12-25** (IMU 1.0.26, AttitudeFilter 1.0.3). When the magnetometer is good again the heading is set in one step from the average of the 5 good readings that made it count as back (0.05 s, not 0.1 s: waiting for more would only delay it). Pitch, roll and the gyro drift are kept. Until it is done the heartbeat still says the magnetometer is lost. Simulator: compass away for two minutes with a gyro zero the module never learned; heading error after it is back 3 degrees (5 in a turn), was 23. What is left is the zero that is off, not the return. Built; not loaded, not tried on the bench.

- [x] **8. Pi: a QNH change can be ignored**
  - Where: `EFIS/qnh_state.py:95`
  - What: the server compares a new value from the page with the last value the page reported, and a QNH taken from the bus does not update that. Pi set to 30.05, another display sets 30.06, you click the Pi back to 30.05: "no change", the page snaps back after 1.5 s, and it does the same on every retry until you move two or more clicks away.
  - Sure: Checked.
  - Fix idea: when a QNH is taken from the bus, forget what the page last reported (compare with the value held).
  - **Fixed 2026-12-25** (server 1.7.32, qnh_state 1.0.4): a value from the page is a change when it differs from the value the server holds. The record of the page's last report is gone: it was only there for pages older than 0.8.0 (20 October), which sent the QNH every second. Such an old page would now override the bus; no page that old is in use. Tested on the Mac, not yet on the Pi.
  - **Accepted without the old-page protection by David, 2026-12-25.**

- [x] **9. Pi HSI: keeps the old course after the flight plan is removed or fails to load**
  - Where: `EFIS/aio_server.py:1853` and `:1216`
  - What: removing the plan clears only the plan, the waypoint list and the active leg. The course, cross-track, distance, waypoint name, TO/FROM and CDI scale keep their last values, so the HSI shows a frozen course and CDI with GPS valid. A file that never loads is also retried and logged every 5 s for ever.
  - Sure: Checked.
  - Fix idea: clear all the navigation values when there is no plan; remember a file that failed so it is not retried until it changes.
  - **Fixed 2026-12-25** (server 1.7.33): with no plan every navigation value is cleared, and a file that does not load is tried once, then again only when it changes. Tested on the Mac, not yet on the Pi.

- [x] **10. Pi: Direct-To survives loading a new plan**
  - Where: `EFIS/flightplan.py:132` (`load()`), `EFIS/aio_server.py:1828`
  - What: `load()` resets the waypoints and the active leg but not the Direct-To start point. With Direct-To active, a new or changed plan is flown from the old Direct-To point to the new plan's waypoint 1, until cancel, a leg select or the next waypoint.
  - Sure: Checked.
  - Fix idea: clear the Direct-To in `load()`.
  - **Fixed 2026-12-25** (server 1.7.34, flightplan 1.0.2): loading a plan clears the Direct-To. A re-save of the same plan also cancels a Direct-To, which is accepted. Tested on the Mac, not yet on the Pi.

- [x] **11. Pi HSI: the heading box shows a heading that should be blanked**
  - Where: `EFIS/support/efis-display.js:1108`, `EFIS/support/hsi.mjs:1398` and `:1454`
  - What: after 300 s without the magnetometer the number should read "---". The page blanks it, then writes the gyro-only heading back in the same frame at full brightness. The PFD heading tape is hidden correctly.
  - Sure: Checked.
  - Fix idea: only pass the heading to the HSI when the status says to show it.
  - **Fixed 2026-12-25** (page 0.8.72, hsi.mjs 1.0.22): the HSI no longer writes the number while the heading is blanked, so the box stays at "---". Seen on the Mac, not yet on the Pi.

---

## B. Displayed values, smaller effect

- [x] **12. Pi VSI: the pointer does not return to zero**
  - Where: `EFIS/support/vsi-indicator.mjs:334`
  - What: the setter skips a value equal to `_value`, but `_value` is set to 0 once and never again. An exact 0 is never drawn after a non-zero value, so the pointer stays on the last reading. Usually 10 to 30 ft/min out; more if the value drops straight to 0. It also redraws every frame for every non-zero value.
  - Sure: Checked.
  - Fix idea: store the value after drawing.
  - **Decided 2026-12-25 (not started):** fix as in the fix idea.
  - **Other display (compared 2026-12-25):** the round display has no pointer. It draws its vertical speed number from the latest value on every frame, so the fault is not there. After the fix both show the latest value.
  - **Fixed 2026-12-26 (not loaded):** vsi-indicator 1.0.1. The first value is drawn too, if it is 0.

- [x] **13. AIR: vertical speed over-reads by roughly 6 to 8 %**
  - Where: `Sensors/AIR_Module/AIR_Module.ino:1050`, `:1173`, `:1185`
  - What: an altitude sample is taken at the first sensor pass 100 ms or more after the last, so samples are about 106 to 108 ms apart. Thirty of them span about 3.2 s but are divided by 3.0 s. 500 ft/min shows about 535. Worse whenever the loop slows (item 19).
  - Sure: Checked (the logic). The size is calculated, not measured.
  - Fix idea: store the time with each sample and divide by the real time between them.
  - **Decided 2026-12-25 (not started):** fix as in the fix idea. Checked again: the sensors are read every 11 to 12 ms, so the samples are 106 to 110 ms apart.
  - **Fixed 2026-12-26 (not loaded):** each altitude sample is stored with its time and the change is divided by the real time between them (AIR 1.0.42). Worked through on the Mac: a true 500 ft/min gave 550 before smoothing, now 500.

- [x] **14. Pi: the slip ball jumps after a data gap**
  - Where: `EFIS/support/attitude-indicator.mjs:555`, `EFIS/support/slipBall.mjs:168`
  - What: the smoothing uses the time since the last update with no limit. After an 8 s gap (aligning, an IMU dropout) the step is 20 times too big, so the ball can peg to one side for about 2 s. `Math.asin` at `attitude-indicator.mjs:525` gives NaN if the overshoot passes 1 g.
  - Sure: Checked.
  - Fix idea: limit the step to 1 (take the new value) and clamp before `asin`.
  - **Other display (compared 2026-12-25):** the round display (`CanInput.ino:181`, `BackupEFIS.ino:2188` and `:3225`) does not smooth the slip, so it cannot overshoot. Its ball and its trapezoid both use sideways acceleration over vertical acceleration. The Pi's ball uses the same sum, smoothed over 0.4 s. The Pi's triangle uses an arcsine of the sideways acceleration alone, so under g it moves further than the Pi's own ball (about twice as far at 2 g). To match: stop the overshoot, and change the Pi's triangle to the ball's sum (the arcsine then goes). The Pi would keep its 0.4 s smoothing.
  - **Decided 2026-12-26 (not started), replaces the earlier decision of the same day:** the Pi, the round display and the Feather character display all use one method:
    - Slip = sideways acceleration divided by vertical acceleration, as an angle (arctangent), for the ball and for the marker under the bank pointer. The Feather uses the sideways acceleration alone today.
    - No smoothing on any display (David, 2026-12-26): the IMU already smooths the acceleration over 0.3 s before sending it (`ACC_SEND_SMOOTHING`, since IMU 1.0.23), and that is the one place to change it if the ball is too lively. Today the Pi adds 0.4 s and the Feather about 0.5 s; the round display adds none. Without the Pi's smoothing there is nothing left to overshoot after a data gap.
    - Ball: 3 pixels per degree with a 20 pixel ball, to match a real tube: one ball width out is about 6.7 degrees and the end of the tube 15 degrees, on both. Today the Pi moves 6 pixels per degree and stops at 10 degrees; the round display about 2 (120 per g) and stops at about 21. The Pi's tube is shortened to suit: before and after pictures to David first.
    - Marker: moves one marker width for one ball width.
    - The Feather's ball moves in coarse steps, so its movement can only be near this.
    - No special handling near zero or negative g (David, 2026-12-26: a real ball floats there too). Only make sure 0 divided by 0 cannot give an invalid number.
    - Real tube, for comparison (2026-12-26): measured from the Winter bank indicator drawing David supplied (Art. 1110, 1120, 1115; scaled from the drawing, the curve is not dimensioned): window about 41 x 9 mm, centre line radius about 65 mm. With a ball of about 8 mm (assumed, not on the drawing) one ball width out is about 7 degrees and the end of the tube about 15 degrees.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the before and after pictures:** page 0.8.75, round 1.0.157, Feather 1.7.50. The marker goes to the same 15 degree end as the ball. The Feather's ball moves one ball width for 6.7 degrees too, so with only 6 steps each way it stops at 8 degrees. The Pi's marker is also hidden when the acceleration is lost (it stayed where it was; the round display's was hidden already).
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] **15. Pi: the clock freezes without warning if GPS time stops**
  - Where: `EFIS/support/efis-display.js:1235`, `EFIS/support/tempTimeDisplay.mjs:76`, `EFIS/aio_server.py:1386`, `EFIS/module_status.py:65`
  - What: the server never clears the hour and minute, there is no time-out for the 0x66 time message, and the time box has no validity flag. If the GPS module dies at 14:32 the box shows 14:32 for the rest of the flight.
  - Sure: Checked.
  - Fix idea: a time-out for 0x66 like the other GPS messages, and dashes in the box when it is old.
  - **Other display (compared 2026-12-25):** the round display (`CanInput.ino:114`, `BackupEFIS.ino:4135`) does not have the fault. It shows `--:--` 3.5 s after the last 0x66, on the EFIS page and in the engine page's LOCAL and UTC rows. To match: the Pi uses the same 3.5 s and `--:--` in both its UTC and LCL boxes.
  - **Correction (2026-12-26):** the round display has the fault too when the GPS loses its fix but the module keeps running. `GPS_Module.ino:570` updates the time only with a fix, but `:677` goes on sending the last one every second, so the time-out never comes and every display freezes at the time the fix was lost. Checked in the code, not on the bench.
  - **Decided 2026-12-26 (not started):** the module sends 0x66 only with a freshly read time. Each display remembers the last GPS time and counts on from it with its own timer, so the clock keeps running without the GPS. `--:--` only when there has been no GPS time since power-up. No battery-backed clocks (David: not required), so the clock chip on the Waveshare board stays unused.
  - **Module half done 2026-12-26 (not loaded):** GPS 1.0.13 sends 0x66 only with a freshly read time. The clocks on the displays that count on are still to do; until then they show dashes or stop as before.
  - **Fixed 2026-12-26 (not loaded):** the Pi's server (`aio_server.py` `count_clock()`), the round display (`CanInput.ino` `countClock()`) and the Feather count on from the last GPS time, over midnight too. The Pi also shows dashes when the page has lost the server, and in the LCL box as in the UTC box. Needs GPS 1.0.13: an older GPS module goes on sending the time it stopped at.

- [x] **16. Round display: false airspeed trend after a restart or a dropout**
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:1525` (`updateTrends()`)
  - What: the trend is worked out from the change since the last frame, whether or not the airspeed was valid, and starts from 0. After a restart in flight at 110 kt, or when air data returns, the trend line pegs for about 6 s and the digits go yellow ("trend reaches Vne") for about 2 s.
  - Sure: Checked.
  - Fix idea: start the trend again (rate 0, last = now) whenever the airspeed becomes valid.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/support/airspeedRibbon.mjs:236`) does not have the fault. Its trend starts again (rate 0) on the first frame, while the airspeed is not valid, and after more than 0.5 s between frames. To match: the round display does the same. Other differences in the trend are in item 83.
  - **Decided 2026-12-26 (not started):** the round display uses the Pi's whole trend method (restart rules, speed then rate smoothed 1 s each, nothing drawn under 2 kt, the yellow digits follow the drawn trend). Covers item 83 too. The round display keeps its own magenta, which its altitude trend line shares.
  - **Fixed 2026-12-26 (not loaded):** with 83. A Mac check of the display's own code: no trend after a dropout, and a steady 2 kt a second gives 12 kt.

- [x] **17. IMU: indicated airspeed is used as true airspeed in the turn correction**
  - Where: `Sensors/IMU_AHRS/IMU_AHRS.ino:455`, `:1098`
  - What: at 8,000 ft density altitude true airspeed is about 1.13 times indicated, so the correction is about 11 % short. A steady 30 degree bank settles about 4 degrees low (45 degrees: about 6.5 low), then shows a few degrees the other way after roll-out.
  - Sure: Checked (the code). The sizes are calculated.
  - Fix idea: have the AIR module's true airspeed on the bus (or work it out in the IMU from pressure altitude and OAT) and use that.
  - **Decided 2026-12-26 (not started):** the AIR module works out true airspeed (pitot and static pressure, outside temperature) and sends it in spare bytes of the outside temperature message 0x2A, with an invalid marker. No new message.
    - The IMU uses it for the turn correction. Without a valid one it uses indicated airspeed as today, then GPS speed. An older AIR module sends 0 in those bytes: treat that as no true airspeed.
    - The Pi and the round display use it for the TAS box and the standard rate marks, in place of their own calculations. Without the outside temperature they show what they do now.
    - Try the IMU part in `Sensors/TestTools/ahrs_sim` first. Update `Protocol/can_messages.yaml` and the generated documents. The IMU's CAN receive filter must let 0x2A through.
  - **Module half done 2026-12-26 (not loaded):** AIR 1.0.42 sends the true airspeed in bytes 3-4 of 0x2A (0.1 knot), and IMU 1.0.27 uses it. Simulator, 8,000 ft, two minutes of turning: horizon error at 30 degrees of bank 2.9 with the indicated airspeed, 0.5 with the true one; at 45 degrees 3.3 (5.9 after the turn) and 0.6. The Pi and the round display are still to do.
  - **Fixed 2026-12-26 (not loaded):** display half: the Pi (server and TAS box, standard rate marks, wind) and the round display use the AIR module's true airspeed. Standing still the Pi shows 0 as before; the round display shows dashes below 20 kt as before. Needs AIR 1.0.42: with an older one the TAS box shows dashes in flight.

- [x] **18. Round display: fuel level ramps up from zero after power-up**
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineData.ino:119`, `:251`, `:272`
  - What: the first fuel reading is smoothed from 0, so the level (and the SET FULL / SET EMPTY number) climbs for 10 to 15 s. The Pi takes the first reading at once.
  - Sure: Reported.
  - Fix idea: take the first reading as it is, as the Pi does.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/engine_data.py:290`) takes the first reading as it is. The smoothing is otherwise the same on both (0.1 of each 500 ms reading; a change of more than 200 is taken at once). Correction to the text above: because of that 200 rule the round display ramps only when the first sender number is 200 or less. To match: follow the Pi.
  - **Decided 2026-12-26 (not started):** the round display takes the first reading as it is, as the Pi does.
  - **Fixed 2026-12-26 (not loaded):** Round 1.0.155.

- [x] **19. AIR: a hung I2C bus stretches every time-out and filter**
  - Where: `Sensors/AIR_Module/AIR_Module.ino:55`, `:70`, `:1060`
  - What: fail counts and filter constants are per sample. Each of the six reads per pass can take the 25 ms time-out. With the pitot/static bus hung, "0.2 s" to mark a sensor failed becomes 2 s or more, with the last airspeed and altitude sent as good meanwhile. With only the AOA bus hung, the pass slows to about 16 Hz: altitude lags (about 1 s becomes about 6 s) and vertical speed over-reads about 24 %.
  - Sure: Possible. It needs a fault that times out (clock line held low), not a plain no-answer.
  - Fix idea: make the fail time and the filters depend on time, not on the number of samples; do not read a sensor that is marked failed on every pass.
  - **Decided 2026-12-26 (not started):** a sensor is failed after 20 bad readings or about 0.2 s of nothing but bad ones, whichever comes first (in `Sensors/Libraries/SensorHealth`, so the IMU gets it too), and a failed sensor is tried once a second until it answers. The filters stay as they are: the slowdown is then short, and item 13 corrects the vertical speed. Bench test: hold a clock wire to ground, each bus in turn.
  - **Fixed 2026-12-26 (not loaded):** failed after 20 bad readings or 0.2 s of only bad ones (SensorHealth 1.0.1; AIR 1.0.42, IMU 1.0.27). With 0.1 s passes that is 0.3 s, was 2 s. The AIR module reads a failed pressure sensor once a second until it answers. The IMU re-starts a failed sensor once a second (was 2 s) but still reads it on every pass: a dropout under a second is bridged by the filter, and waiting would lose that. Bench test (clock wire to ground) still to do.

- [x] **20. Pi VSI: not limited at full scale**
  - Where: `EFIS/support/vsi-indicator.mjs:377`
  - What: above about 2,300 ft/min either way the pointer leaves the VSI box and goes under the heading tape or the Menu button, instead of stopping at the end.
  - Sure: Reported.
  - Fix idea: stop the pointer at the end of the scale.
  - **Other display (compared 2026-12-25):** the round display has no VSI pointer. It has a number, which shows the true value at any size, and the altitude trend line, which stops at the end of the tape. To match: stop the Pi's pointer at the 2,000 mark. No other pointer, bar or tape on either display was found running past its end.
  - **Decided 2026-12-26 (not started):** the pointer stops just past the 2,000 mark, at about 2,200 ft/min, so more than 2,000 can be told from exactly 2,000. With item 12. A picture of the pointer at its stop to David before the Pi.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** vsi-indicator 1.0.2.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

---

## C. Knobs and settings

- [x] **21. Round display: the full-brightness hold reads past the end of the knob list**
  - Where: `ESP32-S3_EFIS/BackupEFIS/UserInput.ino:269`
  - What: the code looks for the brightness item starting from the selected one. With pitch offset selected (the last item, one click anticlockwise from home) it runs off the end of the list. Most likely it lands on a 4 by accident; it could also crash and restart the display.
  - Sure: Checked.
  - Fix idea: search from the start of the list.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/support/userInput.mjs:140`) does not have the fault: it searches from the start of the list and checks the answer. To match: follow the Pi. Both hold for 6 s, go to 100 % and leave brightness being edited. Differences: the Pi does it from either knob on any page, the round display selects brightness only on the EFIS screen; the round display shows RELEASE TO CHANGE SCREENS from 3 s to 6 s, the Pi shows nothing at 3 s.
  - **Decided 2026-12-26 (not started):** as the Pi: search for brightness from the start of the list and check that it was found. Nothing else about the hold changes.
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158.

- [x] **22. Pi: the full-brightness hold does nothing if the lower knob is already editing brightness**
  - Where: `EFIS/support/brightness.mjs:336`, `EFIS/support/efis-display.js:694`
  - What: the hold sets brightness to 100, then the edit code works the value out again from the knob position and overwrites it. Dim to 0 with the lower knob, hold 6 s: it stays 0, though the Pi log says "full brightness". The QNH knob's hold fails the same way.
  - Sure: Checked (code read; the reviewer also ran it).
  - Fix idea: re-anchor the knob to the new brightness when the value is set from outside.
  - **Other display (compared 2026-12-25):** the round display (`UserInput.ino:116` and `:271`) does not have the fault: it keeps the brightness value and adds each turn to it. The Pi works the value out from the knob position. To match: follow the round display (re-anchor the knob when the value is set from outside). Both are 2 % a click.
  - **Decided 2026-12-26 (not started):** when anything but a turn of the knob sets the brightness, the Pi takes a new starting point from the knob's position. The hold goes to 100 % and stays there with no turn needed; a later turn down goes on from 100 %. Test: dim to 0, hold, reads 100; one click down, reads 98.
  - **Fixed 2026-12-26 (not loaded):** brightness 1.0.6. Tested: dim to 0, hold, 100; one click down, 98.

- [x] **23. Pi: a knob press is timed on the page's clock**
  - Where: `EFIS/support/knobReader.mjs:76`
  - What: the page times a press from the last message that said "pressed", with no check that messages are still arriving. If they stop for 1 s while pressed, a short push becomes a long press (a sync on release). A 6 s gap gives "full brightness". This may explain the full-brightness events with nobody at the knob.
  - Sure: Possible. The code allows it; a gap at the same moment as a push has not been reproduced.
  - Fix idea: time the press on the server and send the events, or ignore the time while messages are old.
  - **Other display (compared 2026-12-25):** the round display (`UserInput.ino:168` and `:299`) does not have the fault: the button is read and timed in the same loop on one clock, and a "pressed" that is not confirmed for 0.5 s means the knob is gone; that release does nothing (item 5). The Pi page has no age check, and the Pi server keeps the last "pressed" through failed reads and gives up only after 3 of them (`aio_server.py:153`), which can take longer than the 1 s long press. To match: follow the round display, so on the Pi a "pressed" older than 0.5 s means no push, no sync and no hold. The 1 s, 3 s and 6 s times are the same on both.
  - **Decided 2026-12-26 (not started):** the round display's 0.5 s rule, in both places. The server stops reporting "pressed" when it has had no good reading of the button for 0.5 s; the page forgets a push when no message has arrived for 0.5 s. A forgotten push does nothing (no push, no sync, no full brightness). Test with gaps of 1 s and 6 s during a push, on both knobs.
  - **Fixed 2026-12-26 (not loaded):** server 1.7.37, page 0.8.76, both knobs, tested with gaps of 1 s and 6.5 s. If the knob is still held when it is heard of again, that push stays forgotten until it is let go (the round display takes it as a new push: to be matched there with its own items).
  - Round display matched 2026-12-26 (1.0.158, not loaded): a push that was forgotten stays forgotten until the knob is let go.

- [x] **24. Pi: a meter calibration is recalculated when another line is typed**
  - Where: `EFIS/support/airspeedLimitsPanel.mjs:334` and `:226`
  - What: every digit typed on any line stores the live reading again, and the correction is worked out from it. Volts reading 12.4, "Meter says" 12.6 gives +0.2. If the reading moves and you then type on another line, a different correction is saved without a word (or refused if it is over 1 V).
  - Sure: Checked.
  - Fix idea: store the reading only when a digit is typed on the "Meter says" line.
  - **Other display (compared 2026-12-25):** the round display (`EngineSettings.ino:1004`, `:1217`, `:1459`) does not have the fault. Volts: the knob turns the correction itself, 0.1 V a click, up to 1.0 V either way, and nothing is captured. Amps: the scale is worked out from the live reading at each click only. To match: the Pi takes the reading only when a digit is typed on the "Meter says" line.
  - **Decided 2026-12-26 (not started):** as the fix idea: the Pi takes the reading only when a digit is typed on the "Meter says" line. Only the Volts page can go wrong today (nothing else is typed on the Amps Sensor page). Test: type the meter value, let the reading move, type on another line, the correction stays.
  - **Fixed 2026-12-26 (not loaded):** airspeedLimitsPanel 1.1.8.

- [x] **25. Round display: the fuel flow sender cannot be turned OFF, and its steps are coarse**
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineSettings.ino:1037`, field at `:299`
  - What: each click moves 100 pulses per gallon. The comment says 10 up to 10,000 and the Pi allows steps of 10, so a number such as 68,250 cannot be set here. Stepping down from the lowest value gives 900, which is neither valid nor OFF (999), so the knob stops and OFF cannot be reached.
  - Sure: Checked.
  - Fix idea: handle OFF below as well as OFF above, and make the steps what the comment says.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/support/engineFuelPage.mjs:29`, `EFIS/aircraft_settings.py:472`) does not have the fault: 1,000 to 100,000 in steps of 10, with an Off key. Correction to the text above: the round display's steps are coarser than written, 100 below 10,000 and 1,000 from 10,000 up (up from 9,900 gives 10,900, then 11,900). To match: follow the Pi, steps of 10 over the whole range with OFF one click below 1,000 (how the knob covers that range quickly is to be talked over).
  - **Decided 2026-12-26 (not started):** as the Pi: 1,000 to 100,000 in steps of 10, OFF one click below 1,000. A slow click moves 10, a click of a quick turn 1,000. Put the comment right too.
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158, the stepping tested on the Mac with the display's own code: 1,000 to 100,000, OFF at the bottom, 68,250 can be set.

- [x] **26. Both displays: a limit at the very top of its Fahrenheit range goes wrong in Celsius**
  - Where: Pi `EFIS/support/engineOilPages.mjs:28`, `EFIS/support/engineCylinderPages.mjs:21`, `EFIS/support/units.mjs:37`; round display `ESP32-S3_EFIS/BackupEFIS/EngineSettings.ino:438`
  - What: oil temperature 350 F, CHT 600 F and lean 30 F round to one more than the page's own top value in C. On the Pi the page then refuses to save anything until it is retyped. On the round display the limit reads "OFF" while it is still in use.
  - Sure: Reported (two reviewers found it separately, one on each display).
  - Fix idea: work out the top of the range in C so it includes the F top value.
  - Confirmed 2026-12-26 by working out every value: only 350 F (shown 177, top 176), 600 F (316, top 315) and lean 30 F (17, top 16). EGT is fine.
  - **Decided 2026-12-26 (not started), instead of the fix idea:** on both displays a number that rounds past the page's top value is shown as the top value. The kept limit does not change unless it is changed. (Raising the C top to 177 would not do: it is 351 F, past what may be kept.) Test all three on both displays, to C and back.
  - **Fixed 2026-12-26 (not loaded):** a number that rounds past the page's top is shown as the top, and the kept limit stays (`airspeedLimitsPanel.mjs` `toShown()`, `EngineSettings.ino` `fieldAt()`). All three tested on the Pi's pages in C and F.

- [x] **27. Round displays: two with the same display number ignore each other's QNH**
  - Where: `ESP32-S3_EFIS/BackupEFIS/Qnh.ino:74`
  - What: a frame with our own ID is dropped as "our own, echoed back", but on the real bus a display never hears itself, so this only drops the other display's QNH. If they are set differently each keeps sending and the AIR module flips between the two. SAME DISPLAY NO. is shown, but the number can only be changed on the ground. 1 is the default number.
  - Sure: Checked.
  - Fix idea: take a QNH frame with our own ID like any other (except through the serial bridge, which does echo).
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/qnh_state.py:71`) does not have the fault: it takes a QNH from any ID in the block and has no own-ID test. To match: follow the Pi. See also item 91: the same own-ID drop affects the bugs, the pitch offset and the engine hours.
  - **Decided 2026-12-26 (not started):** as the Pi: a QNH from any ID is taken, also one with this display's own number, except when built for the serial bridge (it does send our own frames back). With item 91. SAME DISPLAY NO. stays.
  - **Fixed 2026-12-26 (not loaded):** Round 1.0.155: a QNH from any ID is taken, and the live values and engine times with this display's number too; only the serial bridge build drops its own.

- [x] **28. Round display: a QNH frame already waiting can undo a click**
  - Where: `ESP32-S3_EFIS/BackupEFIS/Qnh.ino:73`
  - What: if another device's once-a-second QNH frame arrives in the same loop as a knob click, it is handled on the next loop and replaces the new value, though the new value was sent later. This display then shows the old value while the others hold the new one. A small chance per click.
  - Sure: Reported.
  - Fix idea: after a change here, ignore other frames for a short hold time, as the live values already do.
  - **Other display (compared 2026-12-25):** the Pi server (`EFIS/qnh_state.py:71`) has the same rule (the last frame heard wins) and no hold, so it is partly there too. The page hides it for 1.5 s, then shows the old value. To match: the same hold in both `qnh_state.py` and `Qnh.ino`. A plain hold also ignores another person's real change during that time. The other QNH rules are the same on both (28.00 to 31.00, 0.01 a click, sent at once, repeated every second).
  - Confirmed 2026-12-26 by reading the code, and the Feather (`Sensors/Backup_Display/Backup_Display.ino:707`) has it too. It lasts about 1 s, until a display repeats its value: then either the click comes back or it is lost on all.
  - **Decided 2026-12-26 (not started), instead of a plain hold, the same on the Pi, the round display and the Feather:** for 0.5 s after a change here, a frame with the value from before the change is not taken and our value is sent again. Any other value is taken as usual, so another person's change still counts. Update `EFIS/docs/QNH_PLAN.md`.
  - **Fixed 2026-12-26 (not loaded):** qnh_state 1.0.5, round 1.0.155, Feather 1.7.48. Several clicks less than 0.5 s apart count as one change. Tests added; QNH_PLAN.md updated.

- [x] **29. Pi: a typed meter value is shown in the wrong form once the line is left**
  - Where: `EFIS/support/airspeedLimitsPanel.mjs:211`, `EFIS/support/engineElectricalPages.mjs:50` and `:75`
  - What: amps "Meter says" 5.2 shows as "5.20 mA"; volts 12.6 shows as "+12.6 V". The saved number is right; only the display misleads.
  - Sure: Reported.
  - Fix idea: show the typed value in the meter's own form until it is saved.
  - **Other display (compared 2026-12-25):** the round display (`EngineSettings.ino:1217`, `:1459`) does not have the fault. Its row always shows the corrected reading in volts or amps, the correction is on a separate line ("MEASURED 12.4  CORRECTION +0.2"), and the question is "CALL THIS 12.6 VOLTS?". To match: follow the round display.
  - Confirmed 2026-12-26 by running the page's own format.
  - **Decided 2026-12-26 (not started):** once the line is left, the number stays as it was typed (12.6 or 5.2), the form the live reading has there. The confirm page stays as it is (it shows the correction). With item 24.
  - **Fixed 2026-12-26 (not loaded):** airspeedLimitsPanel 1.1.8: the line shows the number as it was typed.

- [x] **30. Pi: negative Celsius temperatures cannot be typed**
  - Where: `EFIS/support/units.mjs:58`, `EFIS/support/airspeedLimitsPanel.mjs:289`
  - What: the page says "-18 to 176" but the oil temperature pages have no "+/-" key. A value set from the round display shows, but cannot be retyped.
  - Sure: Reported.
  - Fix idea: add the "+/-" key to the temperature fields.
  - **Other display (compared 2026-12-25):** the round display does not have the fault: its knob reaches -18 C. The ranges are the same on both (oil 0 to 350 F or -18 to 176 C; EGT 0 to 1800 F or -18 to 982 C; CHT 0 to 600 F or -18 to 315 C). Only the Pi's "+/-" key is missing.
  - Confirmed 2026-12-26 by reading the code (a USB keyboard's minus is refused too).
  - **Decided 2026-12-26 (not started):** the "+/-" key on three pages, Cold Oil, Oil Temperature Sender and the custom sender's points, for their temperatures and only in C. Not on the high limits (oil temperature, EGT, CHT). Before and after pictures to David first.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** engineOilPages 1.0.2.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] **31. Round display: the first click of the altitude bug is not limited**
  - Where: `ESP32-S3_EFIS/BackupEFIS/UserInput.ino:98` (the sync at `:143` is limited)
  - What: above about 12,550 ft the bug appears above the allowed range, is never shared, and another display's bug replaces it within a second.
  - Sure: Reported.
  - Fix idea: limit it the same way as the sync.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/support/selectedAltitudeDisplay.mjs:199`) has the same fault: the first click is not limited, the sync is. The server then refuses the value without a word. To match: fix both. Range and steps are the same on both (-1,000 to 12,500 ft, 25 ft a click, 100 ft when turned fast). One more difference: with no altitude the Pi starts the bug at 0, the round display uses its last altitude without checking that it is valid.
  - Confirmed 2026-12-26 by reading the code on both. The heading bug's first click does not check for a valid heading either (`EFIS/support/headingIndicator.mjs:777`, `UserInput.ino:91`).
  - **Decided 2026-12-26 (not started), the same on both displays:** the first click of the altitude bug is held to -1,000 to 12,500 ft. Without a valid altitude (altitude bug) or heading (heading bug) the first click does nothing and the dashes stay; a bug already set can still be moved.
  - **Fixed 2026-12-26 (not loaded):** on both, the first click now does what a long press does: the altitude is held to -1,000 to 12,500 ft, and without a good altitude or heading nothing happens. The Pi's long press checks for a good value too, as the round display's did.

---

## D. Bus, libraries and modules

- [x] **32. Pi: the repo's `can0.service` lacks the bus-off fix**
  - Where: `EFIS/linux/can0.service:8`; `EFIS/PiEFIS_Setup_Guide.md:44` and `:292`
  - What: ISSUES.md says the Pi's own copy has `restart-ms 100` (added after can0 went bus-off and never recovered). The repo copy does not, and the setup guide says to copy the repo file, so a rebuilt SD card loses the fix. The guide also says `oscillator=12000000` where ISSUES.md gives the running value as 16000000.
  - Sure: Checked (the file). What is on the Pi now was not looked at.
  - Fix idea: copy the Pi's working file and config line into the repo and the guide.
  - **Other display (compared 2026-12-25):** the round display (`CanInput.ino:305`) checks the CAN state on every loop and recovers from bus-off by itself. Nothing to change there.
  - Checked on the Pi 2026-12-26 (read only): it is right, `restart-ms 100` and `oscillator=16000000`. Only the project's files are wrong.
  - **Decided 2026-12-26 (not started):** `restart-ms 100` in `EFIS/linux/can0.service`, and 16000000 in `EFIS/PiEFIS_Setup_Guide.md:44` and `EFIS/docs/Setup-Guide-PiOS-32bit-2024.md:24`, keeping the note to check the board. Nothing to change on the Pi.
  - **Fixed 2026-12-26 (not loaded):** the service file and both guides.

- [ ] **33. [WAITING] Feathers: CAN receive is one frame deep**
  - Where: `Sensors/Libraries/Adafruit_MCP2515/src/Adafruit_MCP2515.cpp:148` and `:351`
  - What: the chip's "roll over to the second buffer" bit is never set, so every wanted frame goes to the first buffer. A second one arriving before the sketch has read the first is dropped. The AIR module reads one frame per pass and accepts all of 0x20 to 0x3F. The character display has no filter at all, so the whole bus goes through one buffer.
  - Sure: Checked (the code). The chip's behaviour is from the datasheet as remembered, and the loss rate is not measured.
  - Fix idea: set the roll-over bit, and read until empty on each pass.
  - **WAITING (David, 2026-12-26): a fault in the Adafruit library itself.** Not fixed here for now and skipped in the review; to be sent back to the library's makers (an issue or a pull request) if we take it up. Reported in 2020 against the library Adafruit's was made from, with a way to switch the roll-over on, never merged (github.com/sandeepmistry/arduino-CAN/pull/47). Not reported to Adafruit. The datasheet confirms the bit.

- [ ] **34. [WAITING] Feathers: `filter()` writes the wrong registers**
  - Where: `Sensors/Libraries/Adafruit_MCP2515/src/Adafruit_MCP2515.cpp:31` and `:360`
  - What: a fault in the Adafruit library. Filters 3 to 5 are at 0x10, 0x14 and 0x18, but the code writes 0x0C to 0x17. That sets a pin control register, leaves set-up mode half way through, and never writes filter 5. Harmless today, but the second buffer's filters are not what the code thinks.
  - Sure: Checked.
  - Fix idea: correct the register addresses in our copy.
  - **WAITING (David, 2026-12-26): a fault in the Adafruit library itself.** Not fixed here for now and skipped in the review; to be sent back to the library's makers (an issue or a pull request) if we take it up. The same pull request 47 corrects the addresses, never merged. Not reported to Adafruit. The datasheet confirms the gap in the addresses.

- [ ] **35. [WAITING] Feathers: a frame with a length code of 9 to 15 overruns the receive buffer**
  - Where: `Sensors/Libraries/Adafruit_MCP2515/src/Adafruit_MCP2515.cpp:302`
  - What: the length code is used as the byte count without limiting it to 8, so such a frame writes past the 8-byte buffer and crashes the module. None of our devices sends one.
  - Sure: Checked.
  - Fix idea: limit the count to 8.
  - **WAITING (David, 2026-12-26): a fault in the Adafruit library itself.** Not fixed here for now and skipped in the review; to be sent back to the library's makers (an issue or a pull request) if we take it up. No report found for either library.

- [ ] **36. Feathers: one 10 ms transmit stall silences a module for 500 ms**
  - Where: `Sensors/Libraries/Adafruit_MCP2515/src/Adafruit_MCP2515.cpp:216` (our patch)
  - What: a heartbeat that cannot get on the bus for 10 ms marks the transmitter "down", and attitude and air data are then skipped too for 500 ms. Nothing starts the chip again if it resets by itself. A frame that lost arbitration once is counted as failed.
  - Sure: Possible. Unlikely at about 10 % bus load.
  - Fix idea: mark "down" only for real bus errors; start the chip again after a long silence.
  - Not waiting with 33 to 35: this one is in our own patch to that library, not in Adafruit's code.
  - **LEFT FOR NOW (David, 2026-12-26), to come back to:** the patch stays as it is. On the bench, read the `timeouts` and `skipped` counts in the `?` report of the AIR, GPS and IMU modules with everything connected: if they stay 0, close this item.

- [x] **37. IMU: the in-flight sensor re-start can spin for ever**
  - Where: `Sensors/Libraries/Adafruit_LSM6DS/Adafruit_LSM6DS.cpp:206`, called from `Sensors/IMU_AHRS/IMU_AHRS.ino:1015`
  - What: the reset waits for a bit to clear with no time limit, and a failed read looks like "not clear". The watchdog restarts the board after 2 s. If the chip is still silent, start-up halts for good, so a brief connector fault costs the attitude until a power cycle.
  - Sure: Possible. The chip must stop answering between being found and being reset.
  - Fix idea: a time limit on the wait; do not halt at start-up, keep retrying.
  - **[WAITING] for the library's half (David, 2026-12-26):** the endless wait is in Adafruit's own code and already reported to them (github.com/adafruit/Adafruit_LSM6DS/issues/54). Our half, the halt at start-up in `IMU_AHRS.ino`, stays in the review.
  - **Decided 2026-12-26 (not started), our half:** when the accelerometer/gyro does not answer at start-up, the IMU keeps trying it about once a second (as item 19 on the AIR module), reporting the failure as now, and restarts itself cleanly when it answers. The endless wait in the library is then ended by the watchdog and costs no attitude for good; the library is not touched. Bench test: disconnect the sensor, let the IMU restart, reconnect it.
  - **Fixed 2026-12-26 (not loaded):** our half (IMU 1.0.27): a silent accelerometer/gyro at start-up is asked for its identity once a second and the module restarts itself when it answers. The watchdog now also runs during start-up (8 s), because the library's endless wait can happen there too. Not covered: a chip that answers but does not take its settings still halts, as before. Bench test still to do.

- [x] **38. IMU: "filter ready" counts calls, not a started filter**
  - Where: `Sensors/IMU_AHRS/IMU_AHRS.ino:1100`, `Sensors/Libraries/AttitudeFilter/AttitudeFilter.cpp:49`
  - What: the filter does not start while the acceleration is under 0.5 g, but the count of updates still goes up. A restart during 0.1 s or more below 0.5 g sends level and heading 000 as good.
  - Sure: Possible. Rare.
  - Fix idea: count only updates the filter really used.
  - Note 2026-12-25: after a sensor dropout this is now covered (IMU 1.0.26 waits for the filter to say it has started and settled). At power-up and after a compass change it still counts calls.
  - Also found 2026-12-26 (code reading): after a restart in a turn the first attitude, taken from the accelerometer, can look level while banked, and is sent as good until the filter has corrected it.
  - **Decided 2026-12-26 (not started):** the test of item 6 (started and settled, `filterSettling`) at every start of the filter, also at power-up and after a compass change. The attitude then comes about 2 s later than now. Try both cases in ahrs_sim before and after.
  - **Fixed 2026-12-26 (not loaded):** at every start of the filter the attitude waits until it has settled (IMU 1.0.27). Simulator (ahrs_sim 1.0.5), first horizon sent: 12 degrees wrong in a standard turn, 29 in a steep turn and 5.5 after 0.3 s at 0.2 g; now 1.5, 3.8 and 1.3 at most over 24 noise patterns, and the attitude comes about 2 s after the start. In a turn with no speed at all none is sent until the turn ends.

- [x] **39. Character display: one-letter test commands are always live on USB**
  - Where: `Sensors/Backup_Display/Backup_Display.ino:500`
  - What: a stray `h` hangs it until the watchdog restarts it, `b` turns the backlight off, `m1` starts the simulation, `c` with no number sets the I2C clock to 0. Each also stalls for 1 s. The IMU guards its test commands with `!`.
  - Sure: Checked. It needs something on USB sending bytes (the Pi, when used for remote flashing).
  - Fix idea: the same `!` guard, and a build switch that is off for flight.
  - **Decided 2026-12-26 (not started):** as the fix idea, as the other modules: a `!` before any test command, and the same switch (`FAULT_INJECT`) that takes them all out for flight, on for now. Then part of item 40.
  - **Fixed 2026-12-26 (not loaded):** Feather display 1.7.51. A test command is now `!` and the letter (`!M1`), and `!C` without a number does nothing. `FAULT_INJECT` is 1 for now: set it to 0 for the flight build. Both builds compile.

- [x] **40. `FAULT_INJECT 1` is still set in the AIR, GPS and IMU sketches**
  - Where: `Sensors/AIR_Module/AIR_Module.ino:72`, `Sensors/GPS_Module/GPS_Module.ino:202`, `Sensors/IMU_AHRS/IMU_AHRS.ino:162`
  - What: each is marked "0 for flight". With it on, `!h` over USB hangs the loop on purpose.
  - Sure: Checked. Already on the open list.
  - Fix idea: set to 0 for the flight builds.
  - **Decided 2026-12-26 (not started):** not a fault on the AIR, GPS and IMU modules: David decided on 2026-10-17 that the test commands stay in the flight build (`Sensors/FAILURE_DETECTION_PLAN.md`, "fault injection stays in the flight build"). Only correct the "0 for flight" comments there. The Feather display is different, it can run a simulation: its switch (item 39) is set to 0 for flight, as the round display's aircraft build has no simulation (PLAN.md 27).
  - **Fixed 2026-12-26 (not loaded):** the three comments say that the test commands stay in the flight build.

- [x] **41. GPS: the serial buffer is the default 32 bytes**
  - Where: `Sensors/GPS_Module/GPS_Module.ino:320`
  - What: at 115200 baud any stall of the loop over about 2.7 ms while the GPS is sending loses a character. The sentence is then rejected and that data is 1 s old. All four send timers start together, and the once-a-minute magnetic variation sum can stall it too.
  - Sure: Possible. Not measured.
  - Fix idea: `Serial1.setFIFOSize(512)` before `begin`.
  - **Decided 2026-12-26 (not started):** as the fix idea, 512 characters (a second's burst is about 200 to 250). A setting of the board's own software, no library is changed.
  - **Fixed 2026-12-26 (not loaded):** 512 characters (GPS 1.0.13).

- [x] **42. GPS: gaps in the fix message while the GPS chip is silent**
  - Where: `Sensors/GPS_Module/GPS_Module.ino:534` and `:715`
  - What: the re-start of the GPS chip blocks the loop for up to 3 s, so the 0x65 message can be about 4 s apart against a 3.5 s time-out. The EFIS then flips between "no fix" and "status lost".
  - Sure: Reported (by arithmetic).
  - Fix idea: send 0x65 before the re-start, or do the re-start in steps.
  - **Decided 2026-12-26 (not started):** the 0x65 message (no fix) keeps going out while the chip is being re-started, from the same place as the heartbeat (`gpsService()`). Bench test with `!N`: the message times before and after.
  - **Fixed 2026-12-26 (not loaded):** 0x65 is sent from `gpsService()`, so it goes on while the GPS chip is being probed (GPS 1.0.13). Bench test with `!N` still to do.

- [x] **43. GPS: speed and track from before an outage go out with a new position**
  - Where: `Sensors/GPS_Module/GPS_Module.ino:551`, `:598`, `:618`
  - What: the fix flag is set by the first sentence, before the one that carries speed and track. For one message after a fix is regained, old speed and track go out beside a new position. At midnight UTC one frame can carry yesterday's date.
  - Sure: Possible. It assumes the order the chip sends its sentences in.
  - Fix idea: send speed and track only after a new RMC sentence.
  - Checked 2026-12-26 in the library code: GGA alone sets the fix, only RMC carries speed, track and date. The order our chip sends them in is not confirmed yet (look at its output on the bench).
  - **Decided 2026-12-26 (not started):** after the fix comes back, 0x64 (speed, track) and 0x66 (date, time) wait for a new RMC sentence. Date and time are sent only as a matching pair (with item 15).
  - **Fixed 2026-12-26 (not loaded):** 0x64 waits for an RMC sentence after the fix comes back. Date and time are taken only from the RMC, together, and sent once each, as soon as they are read (GPS 1.0.13). The order the chip sends its sentences in is still to be looked at on the bench; the code no longer depends on it.

- [x] **44. AIR: the first frames after a start carry values not yet measured**
  - Where: `Sensors/Libraries/SensorHealth/SensorHealth.h:83`, `Sensors/AIR_Module/AIR_Module.ino:966` and `:999`
  - What: sensors start as "valid", so the first pass sends static pressure 0.0 and airspeed 0 as good, and the altitude settles from about 9,500 ft over the first few samples. Mostly hidden by the 2 s wait for a QNH.
  - Sure: Reported.
  - Fix idea: start as "not valid" until the first good sample.
  - Checked 2026-12-26: confirmed in the code. The loop sends before it reads, so the first 0x28 and 0x29 go out unmeasured. The 9,500 ft is `staticPressureSmoothDeadband` starting from 0, settled in about 0.1 s.
  - **Decided 2026-12-26 (not started):** the pitot, static and AOA channels start as not valid, as the OAT already does (`markInvalid()` in `setup()`), in the AIR sketch, not in the SensorHealth library. Valid after 5 good samples; the existing "just come back" code then starts the filters from a real reading. The heartbeat says STARTING until then, so no false failure message at power-up.
  - **Fixed 2026-12-26 (not loaded):** pitot, static pressure and AOA start as not valid, and the heartbeat says STARTING until every sensor has given its first good readings, 2 s at most (AIR 1.0.42). This includes the outside temperature, which made the first second say DEGRADED.

---

## E. Pi server and page, robustness

- [x] **45. Pi: an error in the page's frame loop freezes both screens with no flag**
  - Where: `EFIS/support/efis-display.js:271` and `:1035`
  - What: the loop has no catch. One error skips the drawing, and NO DATA is drawn by the same loop, so it never appears: the last picture stays. No trigger was found with today's data.
  - Sure: Possible.
  - Fix idea: catch errors in the loop, log them to the Pi, and show a flag.
  - **Other display (compared 2026-12-25):** the round display has the same weakness in another form (item 73): a crash restarts the chip (the ESP32's usual behaviour, not checked here), but a hung loop leaves the last picture on the screen. To match: one rule for both, a stopped loop ends in a restart or a flag within a few seconds.
  - **Decided 2026-12-26 (not started):** catch errors in the loop and log them to the Pi (the page's `log` message). Lasting 0.5 s: both screens covered with a red X and DISPLAY FAILED, drawn apart from the normal drawing code. Lasting 3 s: the page reloads; if the error comes back, the X returns and it reloads again only every 30 s. A loop that is stuck, not in error, is not covered: with item 73, for both displays. Picture for David first; test with an error made on purpose on the Mac.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** new file displayGuard.mjs, page 0.8.76. It covers the page's own update and the drawing of both screens. Tested on the Mac with an error made on purpose: covered after 0.5 s, loaded again after 3 s, then every 30 s.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] **46. Pi: a server task that stops with an error stops silently**
  - Where: `EFIS/aio_server.py:2224`
  - What: the tasks are gathered with errors kept back, so a task that fails just ends with no log, leaving its values frozen. No input that causes it was found.
  - Sure: Reported (as a weakness, not a bug).
  - Fix idea: wrap each task so an error is logged and the task starts again.
  - **Other display (compared 2026-12-25):** the round display has only the logger's two tasks besides the main loop. The result of making them is not checked (item 72). Nothing else to match.
  - **Decided 2026-12-26 (not started):** each task is wrapped: an error is logged with its place (a repeating one at most once a minute) and the task starts again after 1 s, the others undisturbed. If `monitor_status` is the one that failed, all flight and engine data is flagged as lost until it works again (without it a module that dies keeps its last values, flagged good). Shutdown as now. Test each task with an error made on purpose.
  - **Fixed 2026-12-26 (not loaded):** server 1.7.37: every task runs through `keep_running()`. The engine hours are not read from their file again when their task is started again. Tested with errors made on purpose.

- [x] **47. Pi: a failed backlight write drops the page's connection**
  - Where: `EFIS/aio_server.py:610`
  - What: a write error from the backlight file is not caught, so the connection closes, the page reconnects after 1 s and sends the brightness again, and it repeats every second.
  - Sure: Possible. Whether the write can fail on this Pi is not known.
  - Fix idea: catch `OSError` there too.
  - **Other display (compared 2026-12-25):** the round display does not check its backlight writes; a failed one is ignored and nothing else is affected. The fix makes the Pi behave the same.
  - **Decided 2026-12-26 (not started):** catch `OSError` and `RuntimeError` (both can come from the rpi_backlight library) at the write, logged at most once a minute; the page's once-a-second brightness message keeps trying. Test with a pretend backlight that always fails.
  - **Fixed 2026-12-26 (not loaded):** server 1.7.37, tested with a pretend backlight that always fails.

- [x] **48. Pi: a display setting can be reported saved but not written**
  - Where: `EFIS/display_settings.py:135`
  - What: the save runs in a thread. If a second setting changes while the first is being written (about 3 s after the first change), the thread marks everything saved, and the second change is lost at the next restart.
  - Sure: Reported. It depends on timing.
  - Fix idea: count changes, and mark saved only if nothing changed during the write.
  - **Other display (compared 2026-12-25):** the round display saves to its flash in the main loop, in the same pass as the change, so it has no thread and no race. But it does not check the result of the write, and it shows SAVED before the write (`Speeds.ino:191`, `SpeedsPage.ino:76`). To match, the round display would check the result.
  - **Decided 2026-12-26 (not started):** Pi: saved only if nothing changed during the write, else it saves again (the speeds and engine settings are saved another way and are right). Round display: the result of `putBytes()` is checked; SAVED only if it worked, else NOT SAVED in amber and another try every 10 s, the new value staying in use. Tests: a change during a slowed save on the Pi; a write made to fail on the round display, with a picture for David.
  - **Pi half done 2026-12-26 (not loaded):** display_settings 1.0.1, tested with a change during the write. The round display's half is still to do.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** round display 1.0.158 (NOT SAVED), also for the engine hours. Still to test on the bench with a write made to fail.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.
  - **Bench check passed 2026-12-31** (round display, a test build of 1.0.180 with the first three saves made to fail, David at the knob): V-SPEEDS changed by 1 kt, NOT SAVED shown, tried again at 10, 20 and 30 s, the fourth try saved it. The Pi had the new speed throughout. Put back the same way.

- [x] **49. Pi: settings saves have a moment with no settings file**
  - Where: `EFIS/aircraft_settings.py:633`, `EFIS/display_settings.py:102`
  - What: the old file is renamed to `.bak` and then the new one renamed into place. A power cut between the two leaves only `.bak` and `.tmp`, and the loaders do not read `.bak`, so every group would load as defaults. The window is microseconds.
  - Sure: Reported.
  - Fix idea: copy to `.bak` instead of renaming, or read `.bak` when the file is missing (as the engine times already do).
  - **Other display (compared 2026-12-25):** the round display has no file swap; its flash store replaces one key at a time and keeps the old value until the new one is written (from the store's design, not tested here). One exception: the pitch offset is two keys, which a power cut can split. To match: the Pi reads `.bak` when the file is missing, as its engine times already do, so both give "old or new, never nothing".
  - **Decided 2026-12-26 (not started):** both Pi files (aircraft and display settings): the old file is copied to `.bak`, not renamed, so there is always a settings file; and `.bak` is read, with a line in the log, when the main file is missing or damaged. To go back to the defaults by hand, both files must then be deleted. The round display's pitch offset in two keys is left as it is. Tests: a save stopped at each step, a missing file, a damaged file.
  - **Fixed 2026-12-26 (not loaded):** aircraft_settings 1.0.15, display_settings 1.0.1. A damaged file is not copied over a good `.bak`. Tested with a save stopped at each step, a missing and a damaged file.

- [x] **50. Pi: the settings panel leaks a little memory on every key tap**
  - Where: `EFIS/support/airspeedLimitsPanel.mjs:446`, `EFIS/support/orientationPanel.mjs:127`
  - What: about 30 drawing contexts are left behind at each redraw. A few KB each, and mostly on the ground.
  - Sure: Reported (checked against the PixiJS source by the reviewer).
  - Fix idea: `destroy({ children: true, context: true })`.
  - **Other display (compared 2026-12-25):** nothing comparable on the round display (its settings pages make no objects; the text goes in fixed arrays).
  - Also found 2026-12-26: `orientationPanel.mjs:127,134` and `routeOverlay.mjs:118` have no clean-up at all, and `airspeedRibbon.mjs:106,146` (the speed marks) leaves the contexts too.
  - **Decided 2026-12-26 (not started):** `destroy({ children: true, context: true })` in all four places, after the tap has finished, as the settings pages do. Test on the Mac: a few hundred redraws of each, counting the contexts left before and after.
  - **Fixed 2026-12-26 (not loaded):** all four places. Measured on the Mac with 150 taps on a settings page: 137 drawing contexts became 2736 before, 154 stayed 154 now.

- [x] **51. Pi: the engine page is rebuilt about 10 times a second while the engine runs**
  - Where: `EFIS/support/engineDisplay.mjs:238`
  - What: the "has anything changed" check includes the unrounded RPM and OAT, so about 45 text objects are thrown away and made again on nearly every message. No leak; the cost on the Pi was not measured.
  - Sure: Possible.
  - Fix idea: compare what is shown (rounded values).
  - **Other display (compared 2026-12-25):** the round display draws the whole page on every pass, so there is nothing to match. One addition for the Pi: the manifold pressure in inches is also unrounded in the check, besides the RPM and OAT.
  - Correction 2026-12-26: about 5 times a second, not 10 (RPM and MAP arrive every 200 ms).
  - **Decided 2026-12-26 (not started):** RPM (to 10), MAP (as shown) and OAT (whole degrees) are rounded before the check. Then look at the frame rate on the Pi with the engine page showing; more only if that is not good.
  - **Fixed 2026-12-26 (not loaded):** engineDisplay 1.0.20. Still to do on the Pi: look at the frame rate with the engine page showing.

---

## F. Settings sharing, corner cases

- [x] **52. A group agreed by two displays can be overwritten silently**
  - Where: `ESP32-S3_EFIS/BackupEFIS/SettingsShare.h:244`
  - What: with four devices that were powered two and two, and saved different values a different number of times, the pair with the lower count takes the other pair's copy with no DO NOT MATCH. The header says such a group "is never overwritten".
  - Sure: Possible. It needs at least four devices split two and two.
  - Fix idea: to talk over; the version rule needs a closer look.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/settings_share.py:206`) has the same rule line for line, so the same fault. The fix goes into both files.
  - Confirmed 2026-12-26 by simulation with the Pi's class. In the aircraft all displays are on one bus, so not expected. Two single displays changed while apart always ask (200 of 200).
  - **Decided 2026-12-26 (not started):** the rule stays (a full fix needs more history than the message has room for). Only correct the comment "never overwritten" in both files and in SETTINGS.md.
  - **Fixed 2026-12-26 (not loaded):** comments only, in both files and SETTINGS.md.

- [x] **53. False DO NOT MATCH after two quick saves**
  - Where: `ESP32-S3_EFIS/BackupEFIS/SettingsShare.h:244` to `:246`
  - What: if a device saves again about 0.1 s after a save, before hearing that the other took the first, both report a mismatch that does not clear by itself. Likelier from the Pi than from a knob.
  - Sure: Possible.
  - Fix idea: to talk over with item 52.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/settings_share.py:206`) has the same rule line for line, so the same fault. The fix goes into both files, with item 52.
  - Confirmed 2026-12-26 by simulation: a second save about 0.03 s after the first was asked for. With 5 % of the frames lost and 6 saves on one display: 5 false mismatches and 2 not agreed in 150 runs.
  - **Decided 2026-12-26 (not started):** a display that sends its group's data, and does not show DO NOT MATCH for it, counts it as agreed (base = version, saved), in both files. Simulated: 0 false mismatches and 0 not agreed in 150, real conflicts still all shown (200 of 200). Add these cases to `tests/test_settings_share.py`.
  - **Fixed 2026-12-26 (not loaded):** Changed a little from the decision, because a random test showed a change could be lost without a word when both displays had been changed and data was only sent to show the difference. The request now says whether the copy will be taken and which version (0x490 bytes 3 to 5, before always 0), and the display asked counts that version as agreed. 2,500 random runs with nothing lost; a second change up to 0.6 s after the first never shows DO NOT MATCH.

- [x] **54. Pitch offset change numbers exactly 128 apart never agree**
  - Where: `ESP32-S3_EFIS/BackupEFIS/LiveValues.h:92`
  - What: neither side takes the other's value and both answer on every loop (up to 50 frames a second each), for ever, with different offsets.
  - Sure: Reported (the logic). The state is unlikely.
  - Fix idea: at exactly 128 apart, the higher value wins.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/live_values.py:100`) has the same rule, so the same fault. The fix goes into both files. "The higher value wins" does not settle equal offsets with numbers 128 apart, so the number needs a rule too.
  - Confirmed 2026-12-26 by simulation with the Pi's class: 100 frames a second between two displays, for ever, also with equal offsets.
  - **Decided 2026-12-26 (not started):** at exactly 128 apart the higher change number wins (not the higher value, which does not settle equal offsets), one line in both files. Simulated: every pair and 1,500 random groups of 3 to 5 displays agree. Add these cases to `tests/test_live_values.py`.
  - **Fixed 2026-12-26 (not loaded):** Tests for all 256 numbers.

- [x] **55. The "chosen" flag is normally sent only once**
  - Where: `ESP32-S3_EFIS/BackupEFIS/SettingsShare.h:55`, 13 groups in `Speeds.ino:31`
  - What: a group's summary comes round every 13 s or more, but the flag lasts 10 s. If that one frame is missed the pilot must choose again. The 15 s "differs" time has only about 1.5 s to spare.
  - Sure: Reported (by arithmetic).
  - Fix idea: lengthen both times now that there are 13 groups.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/settings_share.py:40`) has the same times (summary 1 s, differs 15 s, chosen 10 s) and the same 13 groups, so the same fault. Change the same constants in both files. A point on the text above: the flag also goes out with the group's ordinary summary if that falls inside the 10 s, so "sent only once" may be the less common case (by arithmetic).
  - **Decided 2026-12-26 (not started):** both longer than two rounds of the 13 groups, in both files: chosen 30 s, differs 45 s. Simulated with item 53's fix, 100 runs each at 0, 2 and 5 % of the frames lost: the message no longer goes away by itself (was 0, 6 and 18) and every choice is taken (was 0, 1 and 1 not). DO NOT MATCH then stays up to 45 s after the other display is switched off. Tie the times to the number of groups in a comment.
  - **Fixed 2026-12-26 (not loaded):** 30 s and 45 s. With all 13 groups and 1 frame in 20 lost: DO NOT MATCH never went out by itself and a choice was always taken.

- [x] **56. A bench display can overwrite the aircraft's engine hours**
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineTimes.h:93`
  - What: the later "set number" wins. A display whose flash holds a higher set number from bench work would overwrite the hours on every display and the Pi when it joins the bus. By design, but worth knowing.
  - Sure: Reported.
  - Fix idea: to talk over (a way to clear a display's times before it goes in the aircraft).
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/engine_times.py:106`) has the same rule: a bench Pi's `engine_times.json` would overwrite the aircraft's hours in the same way. A way to clear the times before fitting is needed on both. Also on both: set numbers exactly 128 apart mean neither takes the other's (as item 54).
  - **Decided 2026-12-26 (not started):** no new screen. A display is cleared before it goes in the aircraft, and takes the hours from the others: the round display is loaded with the flash erased (`EraseFlash=all`; its display number is then set again), on the Pi `engine_times.json` and its `.bak` are deleted. Written in a short checklist "before fitting a display". At the first installation all are cleared and the real hours typed in once. In both files: set number 0 means never set, so it never wins over another number (and the count skips 0 when it goes round), and at exactly 128 apart the higher number wins (as item 54).
  - **Fixed 2026-12-26 (not loaded):** 0 is never set; tests for every number. The checklist before fitting a display is in SETTINGS.md 7.7.

---

## G. Engine pages, minor

- [x] **57. MIN OIL P and MIN VOLTS are usually the start or stop dip**
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineData.ino:642`
  - What: "running" starts at 500 RPM, before oil pressure has risen, and stays on during spin-down.
  - Sure: Possible. It depends on how fast oil pressure builds on the real engine.
  - Fix idea: start the minimums some seconds after "running", and stop them when RPM falls.
  - **Other display (compared 2026-12-25):** the Pi keeps no minimums (only the highest EGT and CHT), so there is nothing to match. The "running" rule is the same on both.
  - Manuals checked 2026-12-26 (David asked): the Blaze EMS-2 (page 7) has a MIN / MAX page; its picture shows a minimum only for the battery, and nothing is said about the start or stop. The Garmin AXIS guides show no such page (it records once a second); the installation manual's run-up check expects oil pressure within 30 s of the start.
  - **Decided 2026-12-26 (not started):** MIN OIL P stays. Both minimums start 30 s after "running", and a new low counts only if the engine is still running 5 s later. The alarms are not changed. Check the 30 and 5 s against the first real engine run.
  - **Fixed 2026-12-26 (not loaded):** Round 1.0.155. Tried on the Mac with a made up run: the start and the stop do not count, a dip in between does.

- [x] **58. Engine hours read up to 0.05 h apart on two pages**
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineDisplay.ino:1018` against `EngineSettings.ino:1329` and `:1654`
  - What: the timers page rounds, the settings pages round down (86.46 h reads 86.5 and 86.4).
  - Sure: Reported.
  - Fix idea: round down on both.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/support/engineTimesPages.mjs:17`) rounds down everywhere it shows the hours. To match: follow the Pi, round down on the round display's timers page.
  - **Decided 2026-12-26 (not started):** the timers page rounds down, as the Pi and the settings pages (they differ half the time now).
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158.

- [x] **59. Lean mode: a cylinder with no EGT at the start never peaks**
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineData.ino:815` and `:829`
  - What: if a probe has no value when lean mode starts, its start and peak are "not a number", so it never peaks after it recovers and its peak mark is drawn from a bad value.
  - Sure: Reported. Rare.
  - Fix idea: take the start and peak from the first good reading.
  - **Other display (compared 2026-12-25):** the Pi has no lean page (only the Lean Mode settings), so there is nothing to match. The rule chosen here is the one a Pi lean page would copy.
  - **Decided 2026-12-26 (not started):** the start and peak are taken from that cylinder's first good reading. A cylinder that comes back after its peak is not marked. Test in the simulation with a probe that has no reading at the start.
  - **Fixed 2026-12-26 (not loaded):** Round 1.0.155. Tried on the Mac with a probe that comes good after lean mode started.

- [x] ~~**60. Low and high limits set very close together latch a caution**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineData.ino:665`, `EFIS/engine_data.py:221`
  - What: if a low and a high limit of one value are closer than twice the dead band (volts 13.9 and 14.0 is allowed), a caution once raised stays until the value is missing. The same on both displays.
  - Sure: Reported. Not reachable with sensible limits.
  - Fix idea: the settings check refuses limits closer than twice the dead band.
  - **Decided 2026-12-26 (David):** left as it is; no sensible limits are that close.

- [x] **61. Character display: RPM pulses and engine limits are fixed in the code**
  - Where: `Sensors/Backup_Display/Backup_Display.ino:137` and `:261`
  - What: they will differ from the other displays when the shared settings are changed.
  - Sure: Reported. Known: the Feather's engine settings were dropped earlier.
  - Fix idea: to talk over.
  - Correction 2026-12-26: David had not dropped this. On 2026-12-24 David said the Feather is display only, a listener except for the QNH; that was wrongly noted here as its engine settings being dropped.
  - **Decided 2026-12-26 (David, not started):** the Feather follows the others: it takes the engine limits and the RPM pulses per revolution from the bus, as it does the speeds; nothing is set on it. New work, not a fix: after this review (SETTINGS.md section 9, the Feather's line). Another sender or probe type still needs a change in its code.
  - **Built 2026-12-26 (not loaded):** Feather display 1.7.53. It follows the engine speed, oil, cylinder, electrical and units groups and keeps them in its flash. With them come the cold oil and alternator cautions, amps limits, the dead bands, and LO and HI past the end of an oil sender's range, as on the other displays; an alarm already there when the first 10 s end is steady (item 62). An oil sender or probe type it does not know shows dashes. Tested on the Mac against the EFIS's own rules (`EFIS/tests/test_settings_follow.py`): the same values, cautions and alarms.
  - **Loaded 2026-12-26** (1.7.53). The Pi's engine groups were all still the built-in values (version 0), so there was nothing to take yet.
  - **Built 2026-12-26 (not loaded):** 1.7.54, asked for by David: every oil sender (VDO 2, 5 and 10 bar, 120 and 150 C, custom points) and type J CHT probes, as on the other displays. Tested on the Mac with every raw number of every sender against the EFIS's own conversions.
  - **Loaded 2026-12-27** (1.7.54). It runs normally on the bus. The Pi's engine groups were still all built in, so there was nothing to take yet.
  - **Bench check passed 2026-12-27:** David changed the high RPM alarm (4000 to 4500) and the oil pressure sender (VDO 5 to 10 bar) on the Pi. Both were in the Feather's flash (read back with picotool), and after a restart by software it asked for nothing, so it started with its saved copies. The restart was with the Pi on the bus and power left on.

- [x] **62. A failed RPM pickup switches off the low oil pressure alarm**
  - Where: both displays' "running" rule
  - What: RPM under 500 means "not running", which stops the low oil pressure alarm. A failed pickup in flight does the same. By design, but worth knowing.
  - Sure: Reported.
  - Fix idea: to talk over (for example, treat a known oil pressure above a threshold as "running" too).
  - **Decided 2026-12-26 (David, not started): the warnings work as warning lights,** on the Pi and the round display, as the Blaze EMS-2 (plain limits, its alarm output held off for 10 s after power-up) and the Garmin AXIS by default (an alert whenever the value is in the range; messages there at power-up count as acknowledged):
    - The low oil pressure limits always count, the engine running or not (as on the Feather). The low RPM and low amps limits too (off unless set).
    - An alarm already there when the first 10 s after power-up end counts as acknowledged: steady red, no flashing. It goes out when the value is good. One that comes later (the engine stopping) flashes until acknowledged.
    - Unchanged: the 10 s after power-up, the cold oil and alternator cautions (they need the RPM), the engine hours, and MIN OIL P (item 57), which still use "running".
    - Accepted: started without oil pressure, the alarm stays steady red and does not start to flash.
    - This replaces the idea of counting the engine as running above 30 kt. It changes PLAN.md item 25 (below the running RPM no alarm for zero values). Check: the Feather's alarms at power-up against this when it is given the shared limits (item 61); SETTINGS.md, the comments and the manuals' text.
  - **Fixed 2026-12-26 (not loaded):** engine_data 1.0.9, page 0.8.73, round 1.0.155. ENGINE on the EFIS page is steady too for an alarm that was there at the start, and flashes when a new one comes. The note on the amps page now says the low limits count with the engine off too.

---

## H. Display details

- [x] **63. Pi: heading reads "360" just below north**
  - Where: `EFIS/support/headingIndicator.mjs:103`, `EFIS/support/hsi.mjs:1454`
  - What: 359.5 to 359.9 shows 360 while the tape is labelled 000. The comment says this is prevented.
  - Sure: Reported.
  - Fix idea: wrap after rounding.
  - **Other display (compared 2026-12-25):** the round display (`BackupEFIS.ino:3142`) rounds and then wraps, so it does not have the fault. But the two displays differ on purpose in how they show north: the round display shows 360 (heading, bug and track run 001 to 360), the Pi shows 000 (heading, bug and DTK). The fix above leaves that difference. **David to choose 000 or 360.**
  - **Decided 2026-12-26 (David, not started): north is 360 on both displays,** 001 to 360 everywhere. On the Pi: heading (tape and HSI), heading bug, DTK (`hsi.mjs:816`), rounded first and then 0 made 360, as its wind direction already does. The compass card's letters and numbers stay. Look for other places that show a direction (menus, Direct To).
  - **Fixed 2026-12-26 (not loaded):** one function (`units.mjs` `directionText()`) for the heading, both HSI readouts, the bug and the wind. The Feather's heading and track show 360 too. The menus and Direct To show no directions.

- [x] **64. Pi: route list with no plan, or a new plan of the same length**
  - Where: `EFIS/support/routeOverlay.mjs:116` and `:70`
  - What: Route with no plan gives a dark panel with nothing on it. A different plan with the same number of waypoints, loaded while the list is open, leaves the old names, and Leg or Direct To then acts on the new plan.
  - Sure: Possible.
  - Fix idea: show "NO FLIGHT PLAN"; compare the names as well.
  - **Other display (compared 2026-12-25):** the round display has no flight plan and no route list. Nothing to match.
  - **Decided 2026-12-26 (David, not started):** "NO FLIGHT PLAN" with a Close button; the list is drawn again when any waypoint differs (not only the number of them), and a picked waypoint is then cleared. Picture for David first.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** routeOverlay 1.0.1.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] **65. Pi: altitude tape label pops in below sea level**
  - Where: `EFIS/support/ribbon.mjs:753`
  - What: between about -76 and -99 ft of each hundred the lowest label is not drawn. Appearance only.
  - Sure: Reported.
  - **Other display (compared 2026-12-25):** the round display (`BackupEFIS.ino:2679`) draws no labels below zero at all, only the ticks. The Pi labels the hundreds below zero. To match: follow the Pi (labels below zero on the round display too), with item 66.
  - **Decided 2026-12-26 (David, not started):** the Pi draws the lowest label in time; the round display gets labels below zero, as the Pi.
  - **Pi half done 2026-12-26 (not loaded):** ribbon 1.0.8. The round display's half is still to do.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** round display 1.0.158.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] **66. Round display: the altitude box shows 0 below sea level**
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:2770`
  - What: the pointer box shows 0 for any altitude below zero while the tape is right. The comment says "for now".
  - Sure: Checked.
  - **Other display (compared 2026-12-25):** the Pi (`EFIS/support/numericWheelDisplay.mjs:199`) shows a minus sign and the digits. To match: follow the Pi, a minus sign in the round display's box.
  - **Decided 2026-12-26 (David, not started):** a minus sign and the digits in the box, as the Pi. Picture for David first.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** round display 1.0.158.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] **67. Character display: two rows too long**
  - Where: `Sensors/Backup_Display/Backup_Display.ino:1022` and `:1117`
  - What: at -10 C or colder the bar beside the slip ball is cut off; HDOP of 10 or more with 10 or more satellites loses its last digit. The values shown are right.
  - Sure: Reported.
  - **Decided 2026-12-26 (David, not started):** no space in "OAT-10C" when the number needs three characters; HDOP without the decimal from 10 up.
  - **Fixed 2026-12-26 (not loaded):** Feather display 1.7.51.

- [x] **68. Short or extended frames are not checked on two displays**
  - Where: `Sensors/Backup_Display/Backup_Display.ino:895`, `ESP32-S3_EFIS/BackupEFIS/CanInput.ino:300`
  - What: a frame shorter than expected is read as if the missing bytes were 0, so a short 0x28 would show 0 kt and 0 ft as good. No device sends such frames today.
  - Sure: Reported.
  - Fix idea: check the length before reading, as the IMU does.
  - **Other display (compared 2026-12-25):** each display has half. The Pi (`EFIS/aio_server.py:1008`) rejects a short frame, so the value times out (one exception: `settings_share.py:138` pads with zeros), but it does not check the frame type. The round display (`CanInput.ino:298`) already rejects extended and remote frames, so that part of the text above does not apply to it; it pads short frames with zeros. To match: both checks on both.
  - **Decided 2026-12-26 (David, not started):** the round display and the Feather ignore a frame shorter than the message list says, as the Pi (and `settings_share.py:138` too, if the list has no short ones there); the Pi and the Feather ignore extended and remote frames, as the round display (the Feather already drops remote ones). Check every length against `Protocol/can_messages.yaml`, the RDAC's too, before refusing any.
  - **Fixed 2026-12-26 (not loaded):** 8 bytes, 4 for the RDAC's supply frame 0x207 (as recorded on the bench). The Pi and the Feather also ignore extended frames, and the Pi remote ones.

---

## I. Round display, other

- [x] **69. Cache write-back holds interrupts off (a lead for the one feed slip at each start)**
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:1496` (every frame) and `:1472` (three times at start)
  - What: the whole 460 KB picture is written back in one go with interrupts held off on the display's core. Held longer than about 0.5 ms it refills a strip late; longer than about 0.9 ms it loses an interrupt, which is the feed slip. The reviewer thinks the call may no longer be needed.
  - Sure: Possible. The hold-off time is not measured.
  - Fix idea: try a build without the call and watch the slip count and the picture.
  - **Other display (compared 2026-12-25):** nothing comparable on the Pi.
  - **Decided 2026-12-26 (David, not started):** try it without the call in `swapBuffers()`: `fillBounceBuffer()` reads the picture through the same cache, so the write-back looks unneeded. Compare the slip count, the frame rate and the picture (bench camera) before and after; back in if it does not help. The three at start can stay.
  - 2026-12-26: nothing changed in the code yet, it needs the display on the bench first.
  - **Measured 2026-12-30, closed, no change (Waveshare, a measuring build of 1.0.180, five starts):** the call in `swapBuffers()` takes 0.15 ms on average and 0.36 ms at the longest (590 pictures), under the 0.5 ms that would matter, and taking it out would gain under 1 % of a 43 ms picture. The three at start take 0.5 ms each. Slips go by the build: 0 in all five starts of the measuring build, 2 in all five of 1.0.180, always in the first seconds and no more after 30 minutes. When exactly, and why, is not known (the measuring build had none to time). They do not show: since 1.0.153 the rows decide which half is filled. Ten more starts of 1.0.180 with David watching: 2 slips in nine, 1 in one (the driver then stays on the wrong half, and only our rule keeps the picture right); David saw nothing in any of them.

- [ ] **70. Flash saves from the drawing loop can hold up the picture feed**
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:2336`, `EngineData.ino:206`
  - What: a flash write stops both cores. Small writes are short (my test on 2026-12-24 showed no slips), but when the storage recycles a page (estimated every 30 to 40 engine minutes) the erase takes tens of ms: repeated strips for a couple of refreshes and some CAN frames lost. It recovers by itself.
  - Sure: Possible.
  - Fix idea: measure a page erase first.
  - **Other display (compared 2026-12-25):** the Pi does every file write in a thread, so neither the page nor the CAN loop waits for it. A failed write is logged and not tried again.
  - **Decided 2026-12-26 (David, not started):** measure a page erase on the board first (picture and lost CAN frames). Under about 0.1 s: leave it. Longer: back to David with options.
  - 2026-12-26: nothing changed in the code yet, it needs the display on the bench first.
  - **Measured 2026-12-30 (Waveshare, a test build of 1.0.180, 434 saves of 7 bytes, 10 a second for a minute, under a name of their own):** a normal save takes 4.6 ms (longest 5.3); one in 40 clears a page and takes 25.4 ms at the longest, with the picture feed held up for up to 16 ms, about one refresh. No CAN frames lost, but the bench bus was light (about 45 frames a second). 18 feed slips: 10 at the 11 long saves, 8 at other times during the test. David saw glitches on the screen. Under the 0.1 s agreed for leaving it; David to confirm, having seen them.
  - **On hold 2026-12-30 (David), nothing changed in the code.** He saw the picture jump every few seconds, which fits the long saves (every 5.5 s in the test); at one save a minute that is about once in 40 engine minutes. The save is the engine hours (`engTimes`, EngineData.ino). Ideas, none decided:
    - The hours on David's I2C EEPROM (Adafruit 5146, 24LC32, 4 KB, address 0x50) on the knob's I2C wires: saving there does not stop the processor. To find first: where it can be mounted on the back of the instrument, and whether the encoder board's second socket is free. Two copies with a check on each. FRAM (Adafruit 1895) would do the same.
    - No hours saved in flight while the Pi is heard (it keeps the same hours, every 0.1 h), only when the engine stops; every 6 minutes without the Pi. Never relying on another round display.
    - A larger settings area: the board has 16 MB of flash and the layout uses 4.
    - The tail logger (PLAN 23) keeping the times as one more device (SETTINGS.md 7.7), with its own FRAM; it would then have to send, not only listen.

- [x] **71. Logger: a full or failing card gets a new empty file every 3 s**
  - Where: `ESP32-S3_EFIS/BackupEFIS/CanLogger.ino:239` and `:123`
  - What: about 1,200 empty files an hour, the mark flipping between REC and REC FAIL. The display itself is not affected.
  - Sure: Checked (the code).
  - Fix idea: after a failed write, wait much longer, and stop after a few tries.
  - **Other display (compared 2026-12-25):** the Pi has no CAN recorder. Nothing to match.
  - **Decided 2026-12-26 (David, not started):** after a failed write, 30 s before the next try; after 5 failures in a row it stops with REC FAIL until RECORD is switched off and on (or a restart). A missing card is still tried every 3 s (it makes no files).
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158. Still to check on the bench with a full card, if one is easily made.

- [x] **72. Logger: if it cannot get memory at start, the display gets no CAN data**
  - Where: `ESP32-S3_EFIS/BackupEFIS/CanLogger.ino:252`
  - What: the receive task is never made, so every instrument fails with NO DATA. Unlikely, and only in builds with the logger.
  - Sure: Reported.
  - Fix idea: carry on without the logger.
  - **Other display (compared 2026-12-25):** the Pi has no CAN recorder; its CAN reading does not depend on one. Nothing to match.
  - **Decided 2026-12-26 (David, not started):** without the logger's memory the display reads the CAN controller itself, as in a build without the logger, and shows REC FAIL.
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158 (also if one of its two tasks cannot be started).

- [x] **73. No watchdog covers the round display's main loop**
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino` (no watchdog calls)
  - What: if the loop ever stopped, the driver would go on showing the last picture: a frozen horizon. No way to stop the loop was found.
  - Sure: Reported (as a weakness).
  - Fix idea: a task watchdog on the loop.
  - **Other display (compared 2026-12-25):** the Pi has the same weakness (item 45), and its server does not notice a stopped page: heartbeat bit 3 only says the page is connected. The round display sends no heartbeat at all, so nothing on the bus can tell that it has stopped. To match: one rule for both, a stopped loop ends in a restart or a flag within a few seconds.
  - **Decided 2026-12-26 (David, not started):** a loop hung for more than 5 s restarts the display. Round display: the ESP32's task watchdog on the loop task (`enableLoopWDT()`; the core's libraries have it at 5 s with a restart), switched on after `setup()`; check the slowest things in the loop first (the display turned over, waits on the logger). Pi: the page tells the server once a second that it is still drawing (counted in the drawing loop, not a plain timer); a page on the Pi itself that was drawing and is silent for 5 s has its browser restarted by the server, at most once a minute; a page on another computer never counts. Test both by hanging them on purpose, and time how long the picture takes to come back. Works with item 45 (errors in the page's loop).
  - **Pi half built 2026-12-26 (not loaded):** server 1.7.37, page 0.8.76. The page also says when it is about to load itself again (20 s allowed then). The browser is stopped by its command line and systemd starts it again, so nothing changes in the Pi's own set-up. Still to test on the Pi with a page hung on purpose. The round display's half is still to do.
  - **Fixed 2026-12-26 (not loaded):** both halves. Round display 1.0.158: `enableLoopWDT()` at the end of `setup()`, 5 s; the longest wait in the loop is 3 s (the display turned over while the card is being closed). Pi: server 1.7.37, page 0.8.76. Still to do on the bench: hang both on purpose and time how long the picture takes to come back.

---

## J. Documents, scripts and tools

- [x] **74. `copytopiefis.sh` prints "Done" even when some copies failed**
  - Where: `EFIS/copytopiefis.sh:24` to `:56`, `:102`
  - What: about 70 separate copies with no check. One failure leaves a mix of old and new files on the Pi.
  - Sure: Reported.
  - Fix idea: stop at the first failure and say which file.
  - **Decided 2026-12-26 (David, not started):** stop at the first failure, name the file, say the copy is not complete, and end with an error. To be done before the next copy to the Pi.
  - **Fixed 2026-12-26 (not loaded):** `copytopiefis.sh` 1.0.6. Tested with a stand-in for rsync: 69 copies in a good run; a failed one stops it, named, with an error.

- [x] **75. `flash_remote.sh` does not check the sketch against the board**
  - Where: `Sensors/flash_remote.sh:21` and `:66`
  - What: `flash_remote.sh AIR_Module <IMU serial>` would put AIR firmware on the IMU. A part serial number that matches two boards puts the first into boot mode, then fails and leaves it there.
  - Sure: Reported.
  - Fix idea: a table of serial number to sketch, and refuse a part number that matches more than one board.
  - **Decided 2026-12-26 (David, not started):** a table of serial number to sketch in the script (IMU `DF625857C7793E2F`, GPS `38503039350B242B`, AIR `38503039350B102C`; the Feather display's to be read); a mismatch or a board not in it is refused, and so is a part number that matches more than one board. To be done before the next load through the Pi.
  - **Fixed 2026-12-26 (not loaded):** `flash_remote.sh` 1.0.1, the Feather display's serial number (`38503039350B9941`) included. Tested: a wrong sketch, a part number that fits two boards and an unknown one are all refused.

- [x] **76. Message list wording**
  - Where: `Protocol/can_messages.yaml`; `EFIS/efis_heartbeat.py`
  - What: 0x48 roll is described as the NED convention, but the IMU sends left wing down positive (both displays expect that). The note on 0x86 and 0x87 gives the send order the wrong way round. The EFIS heartbeat's uptime wraps after 18.2 h where the list says it stops at 65535 (nothing reads it).
  - Sure: Reported. No effect on any display.
  - Fix idea: correct the wording; stop the uptime at 65535.
  - **Decided 2026-12-26 (David, not started):** correct the wording (the sign of the roll checked in the IMU's code first) and stop the uptime at 65535, with the comment in `efis_heartbeat.py`.
  - **Fixed 2026-12-26 (not loaded):** the message list and the documents made from it, `efis_heartbeat.py` 1.0.1. The order given for 0x86 and 0x87 was right after all, only easy to misread: worded again.

- [x] **77. Bench simulator handles the QNH differently from the real AIR module**
  - Where: `Sensors/Utilities/Bench_Sim/bench_sim.py`
  - What: it accepts 27.00 to 32.00 with no hPa cross-check (the real one: 28.00 to 31.00, checked), and never says "QNH not set". Bench only.
  - Sure: Reported.
  - **Decided 2026-12-26 (David, not started):** the real AIR module's rules: 28.00 to 31.00, the hPa check, and "QNH not set" until one is heard.
  - **Fixed 2026-12-26 (not loaded):** `bench_sim.py` 1.0.2. Not run on the bench.

- [x] **78. Calibration scripts start their fit from a matrix with Y and Z swapped**
  - Where: `Sensors/Calibration/MotionCal.py:416`, `Sensors/Calibration/magnetometer-calibration.py:137`
  - What: the starting values unpack as a Y/Z swap, and a mirrored answer scores as well as the true one, so the fit can say "Excellent" with axes swapped. These scripts do not write to the IMU.
  - Sure: Reported (the start value). The result was not run.
  - **Decided 2026-12-26 (David, not started):** start from the identity, `[1, 0, 0, 1, 0, 1]`, in both scripts. For a perfect sensor the present start already scores perfect with Y and Z swapped (worked out, not run: scipy is not installed). The scripts are for reference, never used with our IMU.
  - **Fixed 2026-12-26 (not loaded):** both scripts start from the identity. Found: `magnetometer-calibration.py` cannot run at all (part of it is pasted in twice, line 348, as it came); left, it is only for reference.

- [x] **79. The README's MotionCal steps no longer change the compass**
  - Where: `Sensors/Libraries/CompassStore/CompassStore.h:98`, `Sensors/Calibration/README.md`
  - What: once a calibration has been saved from the round display, a new MotionCal one written the old way is never used, though the read-back tool shows it.
  - Sure: Reported.
  - Fix idea: correct the README.
  - **Decided 2026-12-26 (David, not started):** the README points to the round display's compass page and says when a MotionCal calibration still counts (only copied when nothing has been saved from the round display).
  - **Fixed 2026-12-26 (not loaded):** the README has a section on which calibration the IMU uses.

- [x] **80. Calibration tool ignores a failed write**
  - Where: `DW_Sensor_Calibration/Sensor_Calibration_EEPROM.cpp:19` and `:61`
  - What: `IMU_Calibration` prints "Wrote calibration" even with no storage chip answering.
  - Sure: Reported.
  - **Decided 2026-12-26 (David, not started):** read the values back after the write and print "Wrote calibration" only if they match.
  - **Fixed 2026-12-26 (not loaded):** `Sensor_Calibration_EEPROM.cpp` reads back what it wrote (library 0.1.1). Both calibration sketches build; not run on a board.

- [x] ~~**81. GPS position has about 1 m resolution on the bus**~~ (left as it is)
  - Where: `Sensors/GPS_Module/GPS_Module.ino:626`
  - What: the position goes through a 32-bit float before it is packed, so it is good to about 1 m, not the 0.1 m the format could carry. Sender and readers agree. A note only.
  - Sure: Reported.
  - **Decided 2026-12-26 (David):** left as it is; the GPS itself is only good to a few metres.

---

## K. The Pi and the round display do the same job differently (found 2026-12-25)

Not faults by themselves. Found while comparing the two displays for the items above, to decide which
way each should go so the two match. How sure: Reported, unless it says Checked.

- [x] **82. Vne: red at Vne on the Pi, only above Vne on the round display**
  - Where: `EFIS/support/airspeedRibbon.mjs:224` (`>=`), `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:2514` (`>`)
  - What: at exactly Vne the Pi's digits are red and the round display's are not. The yellow "trend reaches Vne" differs the same way.
  - Sure: Checked.
  - **Decided 2026-12-26 (David, not started):** the round display follows the Pi: red at Vne, and yellow when the trend reaches Vne (`>=` in both tests). The AXIS pilot's guide says the same (red on reaching Vne).
  - **Fixed 2026-12-26 (not loaded):** at Vne and above red, and yellow when the drawn trend reaches Vne.

- [x] **83. Airspeed trend line: details differ**
  - Where: `EFIS/support/airspeedRibbon.mjs:236`, `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino` (`updateTrends()`)
  - What: the Pi smooths the speed and then the rate (1 s each), the round display the rate only (1 s). The shortest line drawn is 2 kt on the Pi and 1 kt on the round display. The yellow digits come from the drawn trend on the Pi and from the unlimited rate on the round display. The magenta is `0xFF6AFF` on the Pi and `0xFF00FF` on the round display. See also item 16.
  - **Decided 2026-12-26 (not started):** the Pi's method, with item 16. The colours stay as they are.
  - **Fixed 2026-12-26 (not loaded):** with 16 (`updateTrends()`): the Pi's method.

- [x] **84. Heading bug off the end of the tape**
  - Where: `EFIS/support/headingIndicator.mjs:472`, `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:3083`
  - What: the Pi lets the bug slide out of view; the round display parks it at the edge of the tape.
  - **Decided 2026-12-26 (David, not started):** the Pi parks the bug at the edge of the tape, on the shorter way round, as the round display. Picture for David first.
  - **Built 2026-12-26 (not loaded), waiting for David's look at the pictures:** headingIndicator 1.0.15.
  - **Accepted by David 2026-12-26** from the pictures. Not loaded.

- [x] ~~**85. Vertical speed: a pointer on the Pi, a number on the round display**~~ (left as it is)
  - What: the Pi has the pointer and no number; the round display has the number (0 within 10 ft/min) and no pointer. See items 12 and 20.
  - **Decided 2026-12-26 (David):** left as it is, with items 12 and 20.

- [x] ~~**86. Heading tape labels**~~ (left as it is)
  - Where: `EFIS/support/headingIndicator.mjs`, `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:3047`
  - What: the round display labels N, 3, 6, E and so on every 30 degrees; the Pi labels 000, 010 and so on every 10 degrees. North as 360 or 000 is in item 63.
  - **Decided 2026-12-26 (David):** left as it is; each suits its width.

- [x] ~~**87. EGT and CHT limit steps**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineSettings.ino:218`, `EFIS/support/engineCylinderPages.mjs:24`
  - What: the round display steps the EGT limits by 10 F (5 C) and the CHT limits by 5 F (2 C). The Pi takes any whole degree, so a limit typed on the Pi can be one the round display cannot set.
  - **Decided 2026-12-26 (David):** left as it is: typed on the Pi, turned on the round display, which shows and uses any value set on the Pi.

- [x] ~~**88. The highest EGT and CHT marks are cleared differently**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineDisplay.ino:1215`, `EFIS/engine_data.py:273`
  - What: the round display's THIS FLIGHT reset clears them, on that display only. The Pi clears them only when its server starts or a probe changes. The white marks can differ between the two.
  - **Decided 2026-12-26 (David):** left as it is; both start again at power-up.

- [x] ~~**89. Custom sender resistance steps**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/EngineSettings.ino:1043`, `EFIS/support/engineOilPages.mjs:60`
  - What: the round display steps by 0.1 ohm up to 100 ohm and by 1 ohm above (up from 99.9 gives 100.9). The Pi steps by 0.1 ohm over the whole range.
  - **Decided 2026-12-26 (David):** left as it is, as item 87.

- [x] **90. OAT missing, with a fuel sender fitted**
  - Where: `EFIS/support/engineDisplay.mjs:300`, `ESP32-S3_EFIS/BackupEFIS/EngineDisplay.ino:783`
  - What: the Pi shows "OAT ---°C"; the round display leaves the OAT out.
  - **Decided 2026-12-26 (David, not started):** the round display shows "OAT ---" as the Pi, with and without a fuel sender fitted (`EngineDisplay.ino:783` and `:852`).
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158.

- [x] **91. Two round displays with the same number also ignore each other's bugs, pitch offset and engine hours**
  - Where: `ESP32-S3_EFIS/BackupEFIS/CanInput.ino:236` and `:239`; the Pi drops its own ID for the bugs and pitch offset at `EFIS/aio_server.py:1446`
  - What: as item 27, for the other shared values. On the real bus a display never hears itself, so the test only drops the other display's frames.
  - Sure: Checked (the round display's two lines).
  - **Decided 2026-12-26 (not started):** the round display's two tests go, with item 27 and in the same way. The Pi's own-ID test can stay: there is only one Pi.
  - **Fixed 2026-12-26 (not loaded):** With item 27.

- [x] ~~**92. When a knob counts as lost**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/UserInput.ino:56`, `EFIS/aio_server.py:153` and `:1930`
  - What: the round display goes by time (0.5 s without a good read). The Pi goes by count (3 failed reads), and a read slower than 0.2 s still counts as an answer. See item 23.
  - **Decided 2026-12-26 (David):** nothing more than item 23.

- [x] ~~**93. The Pi page holds its own QNH and bugs for 1.5 s**~~ (left as it is)
  - Where: `EFIS/support/efis-display.js:112`, `EFIS/support/sharedBug.mjs:5`; both have the 0.5 s hold in `EFIS/live_values.py:27` and `ESP32-S3_EFIS/BackupEFIS/LiveValues.h:32`
  - What: the 1.5 s holds are on the Pi only. See item 28.
  - **Decided 2026-12-26 (David):** left as it is; the page has to wait for its server's answer.

- [x] ~~**94. Brightness at power-up**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:902`, `EFIS/support/efis-display.js:1296`
  - What: the round display always starts at 100 %. A reloaded Pi page takes the brightness its server remembers; whether that lasts through a power cycle was not checked.
  - **Decided 2026-12-26 (David):** left as it is. Checked: both start at 100 % at power-up.

- [x] **95. Heartbeats**
  - Where: `EFIS/module_status.py:108`, `ESP32-S3_EFIS/BackupEFIS/InstrumentStatus.ino:98`
  - What: the round display sends no heartbeat (see item 73). The Pi rejects a heartbeat whose first byte is not the module's number; the round display does not look at that byte.
  - **Decided 2026-12-26 (David, not started):** the round display checks the first byte too, as the Pi. It sends no heartbeat of its own (item 73 restarts a stopped display).
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158.

- [x] ~~**96. Settings sharing: differences outside the rule**~~ (left as it is)
  - Where: `EFIS/speeds_can.py:264`, `ESP32-S3_EFIS/BackupEFIS/Speeds.ino:114`; `EFIS/settings_share.py:183`, `ESP32-S3_EFIS/BackupEFIS/SettingsShare.h:208`; `EFIS/aio_server.py:350`
  - What: a copy saved before the versions were added loads as 1/1 on the Pi and 0/0 on the round display, so the Pi's old copy wins without a word. The round display sends one group's data per pass, the Pi every group asked for. The Pi keeps settings frames in a queue of 128 and drops the oldest without a word.
  - **Decided 2026-12-26 (David):** left as it is; it only concerns settings saved before 2026-12-24.

- [x] ~~**97. A knob click and a bus frame in the same moment**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/Speeds.ino:225`, `EFIS/aio_server.py:855` and `:1447`
  - What: the round display notes its own change before each frame it hears, so the higher value wins. The Pi hears first and skips its own change if one was taken, so the other's wins.
  - Sure: Possible (worked out from the order of the code, not seen).
  - **Decided 2026-12-26 (David):** left as it is; at worst one click on the Pi is lost.

- [x] ~~**98. How often values are saved**~~ (left as it is)
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:889` and `:403`, `EFIS/engine_times.py:32`, `EFIS/aio_server.py:205`
  - What: engine hours every 60 s of running on the round display, every 360 s on the Pi (to spare the SD card). Pitch offset 2 s after the last change on the round display (two keys), 3 s on the Pi (one file write).
  - Sure: Checked (the engine hours).
  - **Decided 2026-12-26 (David):** left as it is; the higher count wins.
  - 2026-12-30: how often the round display saves the engine hours is being looked at again under item 70 (on hold).

- [x] **99. An unused constant on the round display**
  - Where: `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino:817`
  - What: `ENCODER_FAST_CLICKS 3` is not used anywhere. The quick turn is 6 clicks on both displays.
  - **Decided 2026-12-26 (David, not started):** remove it.
  - **Fixed 2026-12-26 (not loaded):** round display 1.0.158.

---

## After the fixes: loading, bench checks, manuals (2026-12-26)

**Loaded 2026-12-26** on all five boards and the Pi, in one session. ("Not loaded" in the notes above was written before that.) The bench
checks and manual changes below have not been done yet.

**Loading**

Versions: AIR 1.0.42, IMU 1.0.27, GPS 1.0.13, round display 1.0.158, Feather display 1.7.52 (1.7.51 at first; 1.7.52 also finds a knob at 0x37), server 1.7.37, page 0.8.76.
They go together: the displays need the true airspeed from AIR 1.0.42 (with an older one the TAS shows dashes in
flight) and the clock needs GPS 1.0.13.

- [x] AIR: the first start counted as a first power-up: new zeros taken and saved (pitot 151, AOA 96 counts).
- [x] GPS: loaded, has a fix, and is on the CAN bus since later the same day (the Pi was taken off the bus for it: too few connectors).
- [ ] Feather display: `FAULT_INJECT` to 0 for the flight build (the bench build, with 1, is on it now).

**Bench checks**

- [x] 17, 2026-12-26: David blew on the pitot, up to 31 kt: the IMU had the true airspeed from the bus (31.5 kt) and used it, and went to the GPS
  speed below about 20 kt, as designed.
- 19: dropped 2026-12-26, not tested on the hardware. It meant shorting the AIR clock wire to ground, which could do damage.
- 37: dropped 2026-12-26, not tested on the hardware. It meant disconnecting the IMU's sensor, which could do damage.
- [x] 42, 43, 2026-12-26: GPS `!N` for 20 s and 75 s. The fix message (0x65) went on once a second, longest gap 1.02 s, with no fix and
  0 satellites; position, speed and time stopped. GPS NO DATA on the round display after about 5.5 s, off about 2.5 s after `!n`.
- [x] 15: the clock counts on with the GPS silenced (`!N`, nothing to unplug). Round display: yes, David watched it 2026-12-26.
  The Pi's server: yes, 75 s without GPS time (0x66), the minute sent to its page went on. Feather display: yes, David watched it.
- [ ] 36: read the CAN `timeouts` and `skipped` counts after a long run.
- [x] 48 (passed 2026-12-31): round display: NOT SAVED with a write made to fail, and that the next try works (test build).
- [x] 51, 2026-12-26: Pi with the engine page: 30 fps (the cap), 0 slow frames in 10 s, antialias on for the PFD (read by David).
- [x] 69 (2026-12-30: measured instead, the call is short, left in): round display with and without the cache write-back in `swapBuffers()`: slip count, frame rate, picture.
- [ ] 70: round display: time of a flash page erase, the picture and lost CAN frames.
- [ ] 71: round display: a full card, if one is easily made.
- [x] 73, 2026-12-26: both hung on purpose, both come back by themselves. Round display (3 times): first picture 6.9 s after the hang
  (5 s frozen, about 2 s dark). Pi (2 times, page process stopped): browser restarted after 5 to 6 s, page back after about 11.5 s.
  The Pi's sharing, clock and settings go on meanwhile, as only the browser is restarted.
- [x] 61: Feather display 1.7.54 on the bus: a limit and a sender changed on the Pi reach it, and it still has them after a restart (2026-12-27).
- [ ] 57, 62: a real engine run: the lowest values leave out the start and stop, and the warnings before and after it.

**Changes for the Word manuals** (done 2026-12-27: all three manuals are version 1.0.3)

Both user manuals:

- Engine warnings work as warning lights: they are on before the engine starts and after it stops. One that was there at power-up
  is steady, a new one flashes. The note after the alert table ("The low oil pressure alarm comes only when the engine is
  running...") is no longer right, nor is "Only with the engine running" for the low limits (round manual, engine speed table).
- The airspeed box turns red at Vne, not above it. It is yellow when the trend line reaches Vne (new on the Pi).
- North is shown as 360, never 000.
- UTC and local time count on when the GPS is lost.
- The slip ball moves as a real tube does: a tilt of 6.7 degrees moves it one ball width, and it stops at 15 degrees. The
  trapezoid moves with it. (On the Feather display it stops at 8 degrees.)
- Two round displays set to the same number now take each other's QNH and bugs. SAME DISPLAY NO. still means: change one.

EFIS User Manual:

- DISPLAY FAILED with a red X: the page cannot draw. It loads itself again after 3 seconds. Add it to the troubleshooting table.
- Route with no plan loaded says NO FLIGHT PLAN.
- The heading bug waits at the edge of the heading tape when it is off it, on the shorter way round.
- The +/- key on Cold Oil, Oil Temperature Sender and Temperature Points, in Celsius only.
- The vertical speed pointer stops just past 2,000 ft/min.

Round Display User Manual:

- Below sea level: a minus sign in the altitude box, and labels on the tape.
- NOT SAVED in amber: the setting is in use but could not be kept; the display tries again every 10 seconds.
- FLOW, PULSES/GAL: steps of 10, a quick turn steps of 1,000, OFF below 1,000.
- REC FAIL: a new try after 30 seconds. After 5 failures it stops until RECORD is switched off and on.
- OAT --- shows when there is no outside temperature.
- If the display hangs, it restarts by itself after 5 seconds.

Technical Manual:

- The versions above, and the same items as for the user manuals.
- True airspeed is worked out once, in the AIR module, and sent in 0x2A, bytes 3 and 4 (the "Humidity not used" line, both displays'
  own formulas, and the statement that each display calculates it).
- The slip formula, now one for all three displays (the Pi's two formulas and its line in the open items are out of date).
- `FAULT_INJECT` stays 1 in the AIR, IMU and GPS modules for flight (decided 2026-10-17). In the Feather display it is 0 for flight, and
  its test commands start with a `!` (`!M 1`, was `M 1`).
- Pi set-up: `can0.service` in the repository has `restart-ms 100` and the setup guide says 16 MHz, so those two open items are done.
- Going back to the default settings by hand: delete the settings file and its `.bak` copy, with the server stopped. With only
  the first deleted, the copy is used.
- A failed sensor is found after 20 bad readings or 0.2 s of only bad ones. The IMU sends no attitude until its filter has settled (about 2 s).
- The server restarts a task that stops with an error, and restarts the browser when the page has not drawn for 5 s.

---

## What came out clean

- CAN messages: every sender and reader checked agrees with `Protocol/can_messages.yaml`; nothing uses the retired IDs 0x468 to 0x47B.
- Engine: conversions, limits, alerts and time-outs agree rule for rule between the Pi and the round display.
- IMU: no error found in the attitude filter maths or the calibration order.
- Round display: no memory faults in the drawing code; the picture-feed fix in 1.0.153 is correct against the driver source.
- Pi page: number wheels, tape maths for positive values, heading wrap, reconnect, units.
