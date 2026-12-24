# Round display: every screen, choice and knob action

For David to go through. Written 2026-12-23 from BackupEFIS 1.0.132. **Nothing here has been changed yet:** the document is settled
first, then it is built.

Write in the **David** column: keep, change, drop, or a note.

## 1. Changing screen: hold the knob for 3 seconds

| No. | Now | Suggestion | David |
|---|---|---|---|
| 1 | EFIS, then Engine, then Compass (only while compass data arrives), then EFIS again | **Change:** EFIS and Engine only. Compass moves to a new Setup page (no. 11), so it is never in the way in flight | |

## 2. EFIS screen

Turn to pick an item, push to edit it, turn to change it, push to finish. After 10 seconds untouched it goes back to QNH.

| No. | Item | Turning changes it by | Hold 1 second while editing | Suggestion | David |
|---|---|---|---|---|---|
| 2 | QNH | 0.01 inHg | Sets it from the GPS altitude, on the ground | Keep | |
| 3 | Heading bug | 1 degree, 2 when turned fast | Sets it to the current heading | Keep | |
| 4 | Altitude box | GPS, pressure or density altitude | Nothing | Keep | |
| 5 | Altitude bug | 25 ft, 100 when turned fast | Sets it to the current altitude | Keep | |
| 6 | Pitch offset | 0.5 degree, up to 5 either way | Back to zero | Keep | |
| 7 | Brightness | | | **Add:** the Waveshare can dim, but nothing on the knob does it yet | **Yes** (2026-12-23) |

## 3. Engine screen

Turn to change page. After 30 seconds untouched it goes back to Main, except in lean mode. A new alert also goes back to Main.

| No. | Page | Push | Hold 1 second | Suggestion | David |
|---|---|---|---|---|---|
| 8 | Main | Acknowledges alarms. With more than two alerts, lists them all | Same as a push | Keep | |
| 9 | Cylinders | Acknowledges an alarm if there is one, else starts or stops lean mode | Starts lean mode again | Keep | |
| 10 | Timers | Acknowledges an alarm if there is one, else picks what to reset: flight time, oil change, or this flight's highs and lows | Resets the one picked | Keep | |
| 11 | Setup | Opens the Setup menu | | **Add** as the fourth page | |

## 4. Setup menu (new)

| No. | Choice | What it does | Suggestion | David |
|---|---|---|---|---|
| 12 | Compass calibration | Opens the ball page. Always there; the readings start when it opens | **Add** | |
| 13 | Record raw data, on or off | Remembered after a power-off. RAW shows on the EFIS while the data arrives | **Add** | |
| 14 | Information | Software versions, and which modules are on the bus | **Add** | |
| 15 | Engine and aircraft settings | The shared settings already agreed (`SETTINGS_TABLE.md`) | **Later** | |

## 5. Compass page

Turn to look round the ball, push for the menu, hold 1 second to start again. During the turn test the same hold starts only the test again.

| No. | Menu row now | When it is there | Suggestion | David |
|---|---|---|---|---|
| 16 | SAVE THE NEW ONE, or SAVE IT ANYWAY | After the turn test, when the IMU answers | **Change:** say which slot it goes in and what it replaces | |
| 17 | TURN TEST, or TURN TEST AGAIN | When the ball is done | Keep | |
| 18 | USE NEW, USE OLD | When the IMU has them | **Change:** SLOT 1 and SLOT 2, each with its date and fit | |
| 19 | USE NONE | When the IMU answers | Keep, for testing | |
| 20 | BACK TO THE BALL | Always | Keep | |
| 21 | EXIT | | **Add:** back to Setup | |

A green dot marks the calibration in use.

## 6. GPS status

David, 2026-12-23: wants to see whether the GPS data is good.

**Now:** without a fix, ground speed, GPS altitude and track turn to dashes. GPS NO DATA shows only when the GPS module or its chip has
failed. A poor or 2D fix looks the same as a good one. The GPS already sends all that is needed, once a second (0x65): fix type,
satellites, HDOP and VDOP.

**Match the Pi** (its box at the lower right of the HSI: 3D FIX, 2D FIX or NO FIX, WAAS, VAR; a touch adds satellites, HDOP and VDOP).

| No. | Idea | Suggestion | David |
|---|---|---|---|
| 22 | A small box on the EFIS screen, always there, for reference: 3D, 2D, or GPS in red with a red line through it when there is no fix | **Add** | **Yes**, at the lower right beside the slip ball (2026-12-23) |
| 23 | The rest under Setup, Information (no. 14): WAAS, VAR, satellites, HDOP, VDOP | **Add** | **Yes** for WAAS there (2026-12-23), if it is needed at all |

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

1. **Setup as a fourth engine page (no. 11): is that a good place?** You get there with a hold and a few clicks, and there is no new knob action to remember.

   David:

2. **Brightness (no. 7): do you want it on the knob?**

   David: Yes, on the EFIS screen (2026-12-23).

3. **Is there anything you never use that could be dropped?**

   David:
