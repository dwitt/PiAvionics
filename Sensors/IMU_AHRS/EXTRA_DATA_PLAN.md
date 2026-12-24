# Plan: extra IMU data only when asked for

2026-12-23. David agreed to this plan the same day, with two changes: the speed limit is 30 knots, and the calibrations are kept in
two slots. **The IMU part (sections 1 to 4) is built**, IMU_AHRS 1.0.25. The round display part (section 5) is next.
Loaded and checked on the bench the same day: slowest update 4.9 ms with everything on, back to normal 2.8 s after the last request.
Not yet done with the real IMU: saving a new calibration in a slot, which needs the display part.

## The idea

Today there are two versions of the IMU software:

- the **normal** one, which sends attitude, acceleration and its heartbeat, and cannot be calibrated over CAN
- the **test** one (`RAW_DATA`), which also sends the raw sensor readings all the time, and can be calibrated

This plan makes them one, and keeps two calibrations to choose from. The IMU always starts as the normal one. It sends the extra data only while a display keeps
asking for it, and goes back to normal by itself when the asking stops.

## 1. What the IMU sends

**Always, as now** (about 21 messages a second, 1.1% of the bus):

| ID | What | How often |
|---|---|---|
| 0x48 | Heading, pitch, bank, turn rate | 10 a second |
| 0x49 | Acceleration (slip ball, G) | 10 a second |
| 0x701 | Heartbeat: version, health, uptime | 1 a second |

**Extra, only when asked for**, in two groups, because the calibration ball needs only the first:

| Group | ID | What | How often | Bus |
|---|---|---|---|---|
| **Compass** | 0x87 | Magnetometer with no calibration: what a new calibration is made from | 20 a second | 1.1% |
| | 0x86 | Magnetometer as the IMU uses it now: for the "NOW" half of the turn test | 20 a second | 1.1% |
| | 0x88 | Which calibration is in use, and what is in each slot | 3 a second | 0.1% |
| **Motion** | 0x84 | Gyro | 100 a second | 5.4% |
| | 0x85 | Accelerometer | 100 a second | 5.4% |

| What you are doing | Groups asked for | Extra on the bus |
|---|---|---|
| Flying | none | 0% |
| Turning the ball | Compass | 2.2% |
| Turn test | Compass + Motion | 13% |
| Recording raw data | Compass + Motion | 13% |

The sensor readings stay exactly as they were. Only *when* they are sent changes. 0x88 now also says which groups are on, and what
is in the slots.

## 2. How the display asks

The display already sends commands to the IMU on ID **0x24**. The first byte says which command:

| Command | Meaning | |
|---|---|---|
| 1 | Here is one part of a calibration | as before, now also the date and the fit |
| 2 | Store it in slot 1 or 2, and use it | now names the slot |
| 3 | Use slot 1, slot 2 or no calibration | now by slot |
| **4** | **Keep sending the extra data** | **new** |

Command 4 says which groups are wanted, and carries a fixed key number, so a stray message cannot switch anything on.

- The display sends it **once a second** for as long as it wants the data.
- The IMU sends a group until **3 seconds** after it was last asked for. One or two lost messages make no difference.
- If the display is switched off, unplugged or fails, the IMU goes back to normal within 3 seconds.
- The IMU never stores this. After a restart it is in normal mode until it is asked again.
- Each group has its own 3 second timer, so two displays can ask at once without disturbing each other.

## 3. How a calibration is stored

**Two slots, one in use.** The other one is your backup. Each slot holds:

- the **ten numbers**: the centre (3), the shape correction (6) and the field strength (1)
- **when** it was made: date and hour (UTC). The IMU has no clock, so the display takes it from the GPS. Without a GPS it is "not known"
- **how good the fit was**
- **its number**, one more with every save, which tells the newer from the older even without a date

**A new calibration always goes in the slot that is not in use.** The IMU refuses to write over the one it is using. So the two
alternate by themselves, and the one before is always there to go back to. To keep the other slot instead, first switch to it.

**The steps:**

1. **You choose SAVE** in the compass page's menu. It says which slot it will go in, and what it replaces.
2. **The display sends the twelve parts** (the ten numbers, the date and the fit), one in each message (command 1). The IMU keeps
   them in its working memory. Nothing is stored yet.
3. **The display sends "store them in slot 1"** (command 2) with a checksum worked out from all of them.
4. **The IMU checks them.** It refuses if:
   - any part is missing, or the checksum does not match
   - the numbers could not be a real calibration (for example a field strength the Earth does not have)
   - that slot is in use
   - it is moving, above 30 knots by airspeed or by GPS (the same 30 knots as the Pi's settings)
5. **The IMU writes them** to its memory chip (EEPROM), then **reads them back** to make sure they are really there.
6. **It records the choice "use slot 1"**, starts using it, and restarts the attitude filter so the heading goes straight to the
   right value.
7. **It answers** (0x88): done, or why not. If parts were lost on the way, or no answer comes, the display sends everything again.

**Where it is kept.** The memory chip keeps these with the power off:

| Place | Contents | Written? |
|---|---|---|
| Bytes 60 to 147 | The MotionCal calibration, as it always was | Never |
| Bytes 256 to 323 | Today's calibration from the display and the old choice | Never again |
| Bytes 352 to 355 | The choice: slot 1, slot 2 or none | By a save or a choice |
| Bytes 384 to 437 | Slot 1 | By a save |
| Bytes 448 to 501 | Slot 2 | By a save |

**The first start** copies MotionCal to slot 1 and today's calibration to slot 2, which stays in use. If the power fails while
it copies, the next start finishes it.

**At every power-up** the IMU reads the choice and checks both slots. If the one in use is damaged it uses the other one.

**MotionCal is not used any more** after the copy. Its gyro and accelerometer corrections are still read, but on this IMU they are all
zero, so they do nothing.

## 4. What changes in the IMU software

File: `IMU_AHRS.ino`, 1.0.24 to 1.0.25.

1. **Remove the `RAW_DATA` switch.** The code that sends the extra data and takes the commands is always built in.
2. **Add command 4:** check its key, then note the time for each group asked for.
3. **Send each group only while its timer is running.** The readings are taken and used 100 times a second either way; this only
   decides whether they are also sent.
4. **Add the speed check** to save and choose, with a new answer: "not while moving".
5. **Report it on USB:** the `?` report will say which groups are on, the speed used for the check, and how long the slowest loop took.
6. **Documents:** the message list, the IMU README and the bus load table.

File: `CompassStore.h`, 1.0.0 to 1.0.1: the two slots, and the new answers "not while moving" and "that slot is in use". New file:
`ExtraData.h`, which groups are asked for.

**What does not change:** the attitude filter, the sensor readings and the normal messages.

## 5. What changes in the round display

Built in BackupEFIS 1.0.133 (2026-12-24). Every choice is in `ESP32-S3_EFIS/ROUND_DISPLAY_SELECTIONS.md`.

1. **The compass page is always there** on the ground, opened from the Settings screen. With no IMU it says NO COMPASS DATA.
2. **It asks for the Compass group** while the page is open, and for Motion as well during the turn test.
3. **A line in Settings, RECORD RAW DATA on or off.** While it is on, the display asks for both groups whatever page is showing. The
   display remembers it, so a short loss of power in flight does not stop the recording.
4. **RAW appears beside REC** at the top of every screen, only while the extra data is really arriving.
5. **A new message, NOT WHILE MOVING,** when the IMU refuses for that reason.
6. **The menu shows the two slots,** with date, fit and which one is in use, and says which one a save replaces.

## 6. What could go wrong

| If this happens | Then |
|---|---|
| The display fails or is unplugged | The IMU is back to normal in 3 seconds |
| The IMU restarts in flight | It starts in normal mode, and sends the extra data again at the next request, within a second or so |
| Some messages are lost while saving | The checksum does not match, nothing is stored, and the display tries again |
| Power fails while saving | The slot in use was not touched, so the IMU carries on with it |
| RECORD RAW DATA is left on | The bus carries 13% more, which is well within its limits. The display shows RAW |
| Someone saves in flight | Refused above 30 knots, **if** the IMU is getting a speed |
| Someone saves in flight with no airspeed and no GPS | **Not caught.** The IMU cannot tell that it is moving. The horizon would restart, and could be wrong for a while, longer in a turn |

The last one needs three things at once: both speeds lost, the compass page open, and SAVE or USE chosen in the menu. I do not
want to refuse when there is no speed, because then you could not calibrate on the bench with only the IMU and the display.

## 7. How I will test it

**On the Mac, with both ends' real code**
- Asking, stopping and lost messages: each group goes on and off when it should.
- 200,000 random messages: nothing is stored and nothing is switched on.
- Saving with lost messages, failing memory, and airspeed or GPS above 30 knots.

**On the bench**
- Normal mode: count the messages, to show it is the same as today's normal version.
- Pull the display's plug while it is asking: normal again within 3 seconds.
- A whole calibration: ball, turn test, save, power off and on.
- Simulated airspeed above 30 knots: the save is refused.
- The slowest loop with everything on: it must stay under the 10 ms it has (4.8 ms today in the test version).

**Loading:** the IMU and the round display need loading together. An old display with the new IMU would not show the compass page.

## 8. Decided (David, 2026-12-23)

1. **Speed limit for saving:** 30 knots, as everywhere else (screen orientation, airspeed limits, setup lock).
2. **No speed at all:** saving is allowed, so the bench works.
3. **RECORD RAW DATA** (since 2026-12-24 RECORD: OFF, ON or RAW, which also starts and stops the card recorder): the display remembers it after a power-off, with RAW on the screen as the reminder.
4. **Two slots** instead of old and new, with the date, the fit and a running number.
