# Round display: every screen, choice and knob action

For David to go through. Written 2026-12-23 from BackupEFIS 1.0.132. **Built on 2026-12-24** in BackupEFIS 1.0.133, and the
6 second hold in the Pi EFIS (page 0.8.61, server 1.7.18). "Now" in the tables means 1.0.132, before the change.

## The rule for the knob, on every screen

David, 2026-12-24: the knob and the button must work the same way on the Pi and on every screen here.

| Action | Always means |
|---|---|
| Turn | Choose the next one: an item, a page or a line. While changing something, change its value |
| Push | Go into the one chosen, or finish |
| Hold 1 second, let go | Set or reset the thing being changed. Nothing if nothing is being changed |
| Hold 3 seconds, let go | Nothing: the way out, the old value is back (David, 2026-12-30, BackupEFIS 1.0.180) |
| Hold 4 seconds, let go | Next screen. RELEASE TO CHANGE SCREENS shows from 4 seconds until you let go. It was 3 seconds until 1.0.180, so 3 seconds in the older notes below is now 4 |
| Keep holding, 6 seconds | The message goes, and full brightness (no. 31). The screen stays the same, and letting go does nothing |

The screen changes when the knob is let go, not at 3 seconds (David, 2026-12-24, BackupEFIS 1.0.136). Before, a 6 second hold went to
the next screen at 3 seconds and back again at 6.

On the engine screen the pages are what you choose between, so turning still means "choose".

A push of 1 to 3 seconds with nothing to set: on the EFIS and engine screens it counts as an ordinary push, as on the Pi. In Settings
and on the compass page it does nothing.

### Where the knob does not follow this now

| No. | Where | Now | Suggestion | David |
|---|---|---|---|---|
| 24 | EFIS, item being changed | Thick cyan outline only. The Pi also fills the box with very dark teal. The pitch offset turns bold here, not on the Pi | **Change:** the same fill as the Pi, and no bold | **Yes**, the same as the Pi (2026-12-24) |
| 25 | EFIS, left alone for 10 seconds | Goes back to QNH, which keeps a thin cyan outline. The Pi shows no outline | Keep | **Keep** (2026-12-24): with one knob, the item chosen must always be outlined. The Pi can drop it because QNH has its own knob |
| 26 | Compass page, hold 1 second | Wipes the ball at once, or starts the turn test again. A 3 second hold let go too soon does this too | **Change:** START AGAIN becomes a line in the menu, and the hold does nothing | **Yes** (2026-12-24) |
| 27 | Compass page, turning | Turns the ball to look round it | Keep: there is nothing to choose until the menu is open | |
| 28 | Compass menu, end of the list | Stops at the ends. The EFIS items go round | **Change:** go round | **Yes** (2026-12-24) |
| 29 | Engine, Main: hold 1 second | The same as a push | Keep: it can only acknowledge an alarm or open and close the alert list | |

### Where the Pi has to be different

- The Pi has a knob just for QNH, so turning it changes the QNH without a push. Its lower knob does the same for the heading bug.
  With one knob here, everything needs a push first.
- Holding 3 seconds changes screen here. The Pi has no screens to change with the knob, so there it will do nothing (no. 31a).
- The Pi's engine page is chosen from its touch menu, and the knobs do nothing on it, so there is nothing there to match.

## 1. Changing screen: hold the knob for 4 seconds (3 before 1.0.180)

Now: EFIS, Engine, Compass (only while compass data arrives), then EFIS again.

| No. | When | Hold goes | David |
|---|---|---|---|
| 1 | In flight, above 30 knots | EFIS, Engine, EFIS | **Yes** (2026-12-24) |
| 1a | On the ground | EFIS, Engine, Settings, EFIS | **Yes** (2026-12-24) |

Since 1.0.161 (2026-12-27) the HSI comes after the EFIS: EFIS, HSI, Engine, and on the ground Settings. On the HSI the heading bug is
the only item, so it is always the one chosen. Since 1.0.170 (2026-12-28) it needs no push first: its number is not shown until the
knob is used, the first click shows it (under the heading), the next ones change it, and it goes 4 seconds after the last one, as on the Pi (3 before 1.0.181). A push
shows it or takes it away; held 1 second and let go, the bug goes to the current heading.

Agreed with it (2026-12-24):

- In flight means airspeed or GPS ground speed above 30 knots, the same rule the IMU uses to refuse a compass save.
- Speed lost in flight: it stays in flight until a speed of 30 knots or less is seen.
- No speed since power-up counts as on the ground.
- Going above 30 knots in Settings, or on a page opened from it, goes back to EFIS or Engine, whichever was used last. Raw data
  recording carries on.
- It starts on EFIS or Engine, whichever was used last, never in Settings.

## 2. EFIS screen

Turn to pick an item, push to edit it, turn to change it, push to finish. After 10 seconds untouched it goes back to QNH.

Turning order since 1.0.174 (David, 2026-12-29), clockwise round the screen: QNH, time, brightness, heading bug, pitch offset, altitude
box, altitude bug. Anticlockwise is the reverse. The Pi's upper knob is the same (page 0.8.85), with its Menu button where the time is
here, and the heading bug only when it is in the list. The numbers and places in the table below are from before that.

| No. | Item | Turning changes it by | Hold 1 second while editing | Suggestion | David |
|---|---|---|---|---|---|
| 2 | QNH | 0.01 inHg | Sets it from the GPS altitude, on the ground | Keep | |
| 3 | Heading bug | 1 degree, 2 when turned fast | Sets it to the current heading | Keep | |
| 4 | Altitude box | GPS, pressure or density altitude | Nothing | Keep | |
| 5 | Altitude bug | 25 ft, 100 when turned fast | Sets it to the current altitude | Keep | |
| 5a | Time box | UTC (`Z`) or local time (`L`), kept in the flash | Nothing | Between the altitude bug and the brightness. **Built** in 1.0.160 | **Yes** (2026-12-27) |
| 6 | Pitch offset | 0.5 degree, up to 5 either way | Back to zero | Keep | |
| 7 | Brightness | 2 percent, down to off | Nothing | **Add:** a small sun at the lower left, opposite the GPS box, chosen and changed like the other items. Between the altitude bug and the pitch offset, as on the Pi. What it looks like is decided later, from drawings | **Yes** (2026-12-24) |

The sun, then chosen, being changed, and chosen in a steep bank. The arc fills up as it
gets brighter. The slider above the sun, as on the Pi, was not drawn: the dial does the same in less room.

No boxes (David, 2026-12-24, BackupEFIS 1.0.134): the sun and the GPS words stand alone, with a thin dark edge on the words. The sun
gets its box, a square one, only when it is chosen, as on the Pi, and opens into the dial when pushed. This replaces the boxes in the pictures of
section 6.

![The sun and the GPS words, alone, chosen and being changed](brightness_sun.png)

### The QNH after power-up

29.92 flashes until somebody has set the QNH, or it is heard from another display. A push to change it stops the flashing at once.
Left at 29.92, with a push to finish or by walking away, that is the QNH, and it is sent to the others (David, 2026-12-24, BackupEFIS
1.0.139). On the Pi the first click of the QNH knob, or a push, stops it (page 0.8.62, server 1.7.19).

### Getting the brightness back

The Pi can be turned down to nothing, and after 10 seconds the knob leaves the brightness, so there was no way to see how to turn it
up again. That is why holding 3 seconds there sets full brightness (David, 2026-12-24). Here that hold changes screen, so:

| No. | Suggestion | Why | David |
|---|---|---|---|
| 30 | A lowest setting that can still be read | | **No** (2026-12-24): it must go right to off, because the displays are sometimes left powered overnight |
| 31 | Keep holding, to 6 seconds: full brightness, from any screen, and back to the screen the hold started on. On the EFIS the sun is then being changed, as on the Pi | The way back from a dark screen, without seeing anything. Not the normal way to set the brightness | **Yes** to 6 seconds (2026-12-24) |
| 31a | The Pi changes to 6 seconds too, on both knobs. Letting go between 3 and 6 seconds does nothing there, so a hold that is too long still does not sync | The same on both displays | **Yes**, the same on the Pi (2026-12-24) |
| 32 | Always starts at full brightness | Turning it off and on brings it back too | **Yes** (2026-12-24) |
| 33 | Engine screen: no brightness of its own, so no fourth dot. The sun on the EFIS sets it for every screen | It is one backlight. The dots stay engine pages only, and the EFIS is one 3 second hold away | |

## 3. Engine screen

Turn to change page. After 30 seconds untouched it goes back to Main, except in lean mode. A new alert also goes back to Main.

| No. | Page | Push | Hold 1 second | Suggestion | David |
|---|---|---|---|---|---|
| 8 | Main | Acknowledges alarms. With more than two alerts, lists them all | Same as a push | Keep | |
| 9 | Cylinders | Acknowledges an alarm if there is one, else starts or stops lean mode | Starts lean mode again | Keep | |
| 10 | Timers | Acknowledges an alarm if there is one, else picks what to reset: flight time, oil change, or this flight's highs and lows | Resets the one picked | Keep | |
| 11 | Setup | | | **Dropped:** Settings is its own screen (no. 1a) | **Yes** (2026-12-24) |

## 4. Settings screen (new, on the ground only)

Turn to choose a line, push to open it or to switch it on or off. A number: push, turn, push, then SAVE or UNDO.

| No. | Choice | What it does | Suggestion | David |
|---|---|---|---|---|
| 12 | Compass calibration | Opens the ball page. Always there; the readings start when it opens | **Add** | |
| 13 | Record: OFF, ON or RAW | ON records the CAN bus on the card; RAW the same with the IMU's raw readings. A push steps to the next. Remembered after a power-off. REC, and RAW, show at the top | **Built** in 1.0.143 | **Yes** (2026-12-24) |
| 14 | Information | Software versions, and which modules are on the bus | **Add** | |
| 15a | Airspeed limits, and V-speeds | A page each. Turn to choose a speed, push to change it, push when done: SAVE or UNDO, on SAVE. The Pi follows, and the other way round. If both were changed while apart, the page shows both sets and a 1 second hold chooses | **Built** in 1.0.140 | **Yes** (2026-12-24) |
| 15b | Screen: V-speed tags, standard rate marks, slip (both, ball or trapezoid), vertical flip for the bezel | A page. A push changes a line to its next choice, at once. For this display only | **Built** in 1.0.141 | **Yes** (2026-12-24) |
| 15c | Engine, engine speed | The RPM limits (any of them can be OFF), and a page for the sensors and the gauge: pulses per revolution of RPM 1 and RPM 2, which is shown, the gauge's ends, and what each input reads now. Changed and shared as 15a | **Built** in 1.0.144 | **Yes** (2026-12-24) |
| 15d | Engine, oil pressure and oil temperature | The limits (any of them can be OFF); COLD OIL, two cautions, for take-off and for running; SENDER AND GAUGE, with the resistance and what it reads now; CUSTOM POINTS, five, for another sender. Changed and shared as 15a | **Built** in 1.0.145 | **Yes** (2026-12-24) |
| 15e | Engine, cylinders | EGT and CHT limits (any of them can be OFF); EGT PROBES and CHT PROBES, which thermocouple input each one is on, or OFF, with what it reads now (two that want the same input trade places); one or two CHT probes per head, type K or J; LEAN MODE. Changed and shared as 15a | **Built** in 1.0.148 | **Yes** (2026-12-24) |
| 15f | Engine, volts, amps, MAP | Limits in volts, amps and inHg (any of them can be OFF); ALTERNATOR, a caution below these volts with the RPM above this; MATCH A METER for the volts and for the amps; the current sensor's SET ZERO and direction; the MAP gauge, MATCH OUTSIDE AIR (engine stopped) or a correction by hand. Changed and shared as 15a | **Built** in 1.0.149 | **Yes** (2026-12-24) |
| 15g | Engine, fuel | The level sender's input and the flow sender's pulses, or OFF; the tank; SET FULL and SET EMPTY take the sender's number now. With a sender on, the fuel shows beside the outside air temperature on the main engine page. Changed and shared as 15a | **Built** in 1.0.150 | **Yes** (2026-12-24) |
| 15h | Engine, times | From which RPM the engine hours count, and the hours between oil changes; SET ENGINE HOURS, a digit at a time, then a 1 second hold. Every display takes the hours | **Built** in 1.0.150 | **Yes** (2026-12-24) |
| 15i | Engine, units | Engine temperature C or F, oil pressure PSI or BAR, manifold pressure INHG or HPA. Changed and shared as 15a | **Built** in 1.0.150 | **Yes** (2026-12-24) |
| 15j | Clock | The local time's offset from UTC, and daylight saving. The local time is on the timers page, under UTC. Changed and shared as 15a | **Built** in 1.0.150 | **Yes** (2026-12-24) |
| 15 | The other engine and aircraft settings | The shared settings already agreed (`SETTINGS_TABLE.md`) | **Later** | |

## 5. Compass page

Turn to look round the ball, push for the menu. Opened from a line in Settings (no. 12). Holding 3 seconds goes to the next screen, as everywhere.

| No. | Menu row now | When it is there | Suggestion | David |
|---|---|---|---|---|
| 16 | SAVE THE NEW ONE, or SAVE IT ANYWAY | After the turn test, when the IMU answers | **Change:** say which slot it goes in and what it replaces | |
| 17 | TURN TEST, or TURN TEST AGAIN | When the ball is done | Keep | |
| 18 | USE NEW, USE OLD | When the IMU has them | **Change:** SLOT 1 and SLOT 2, each with its date and fit | |
| 19 | USE NONE | When the IMU answers | Keep, for testing | |
| 20 | BACK TO THE BALL | Always | Keep | |
| 21 | EXIT | | **Add:** back to Settings | |
| 21a | START AGAIN | Always | **Add:** clears the ball and starts it again. TURN TEST AGAIN (no. 17) already does the test alone | **Yes** to the line (2026-12-24) |

A green dot marks the calibration in use.

## 6. GPS status

**As built (David, 2026-12-24, BackupEFIS 1.0.135):** the Pi's words, 3D FIX, 2D FIX and NO FIX, with no box. NO FIX also shows when
nothing arrives from the GPS. The colours are in the table at the end of this section. The rest of the section is how we got there.

![3D FIX, 2D FIX and NO FIX](gps_fix_words.png)

David, 2026-12-23: wants to see whether the GPS data is good.

**Now:** without a fix, ground speed, GPS altitude and track turn to dashes. GPS NO DATA shows only when the GPS module or its chip has
failed. A poor or 2D fix looks the same as a good one. The GPS already sends all that is needed, once a second (0x65): fix type,
satellites, HDOP and VDOP.

**Match the Pi** (its box at the lower right of the HSI: 3D FIX, 2D FIX or NO FIX, WAAS, VAR; a touch adds satellites, HDOP and VDOP).

| No. | Idea | Suggestion | David |
|---|---|---|---|
| 22 | A small box on the EFIS screen, always there, for reference: 3D, 2D, or GPS in red with a red line through it when there is no fix | **Add** | **Yes**, at the lower right beside the slip ball (2026-12-23) |
| 23 | The rest under Settings, Information (no. 14): WAAS, VAR, satellites, HDOP, VDOP | **Add** | **Yes** for WAAS there (2026-12-23), if it is needed at all |

As it will look: 3D in green, white and amber, then 2D. The last picture, NO, was replaced on 2026-12-24.

![The box in each colour](gps_box_colours.png)

With no fix: GPS with a line through it, because NO did not say what was missing (David). Enlarged below. The box is a little wider,
36 dots instead of 30, for all the words.

![No fix](gps_box_no_fix.png)

The other places drawn were on top of the ground speed box (A) and on top of the altitude box (B). David chose C.

![Positions A, B and C, with the longer words](gps_box_positions.png)

The first ideas, signal bars and an amber message, are dropped: the words say the same.

Colours, with the Pi's limits:

| Words | HDOP | Pi | Round display |
|---|---|---|---|
| 3D, excellent | below 1.5 | Green | Green |
| 3D, good | 1.5 to 3 | Cyan | White (**David: yes**): cyan here means selected with the knob, and two greens are hard to tell apart |
| 3D, moderate | 3 to 5 | Yellow | Amber |
| 3D, poor | 5 or more | Red | Red |
| 2D | | Yellow | Amber |
| GPS with a line through it: no fix, or no GPS | | Red | Red |

## 7. Questions

1. **Where does Setup go?**

   David: Its own screen, Settings, on the ground only (2026-12-24).

2. **Brightness (no. 7): do you want it on the knob?**

   David: Yes, on the EFIS screen (2026-12-23), as a sun at the lower left (2026-12-24).

3. **Is there anything you never use that could be dropped?**

   David:
