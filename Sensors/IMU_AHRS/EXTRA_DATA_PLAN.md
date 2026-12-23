# Plan: extra IMU data only when asked for

Draft 2026-12-23, for David to read. **Nothing here is built yet**, except where it says "already works".

## The idea

Today there are two versions of the IMU software:

- the **normal** one, which sends attitude, acceleration and its heartbeat, and cannot be calibrated over CAN
- the **test** one (`RAW_DATA`), which also sends the raw sensor readings all the time, and can be calibrated

This plan makes them one. The IMU always starts as the normal one. It sends the extra data only while a display keeps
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
| | 0x88 | Which calibration is in use, and which ones are stored | 1 a second | 0.1% |
| **Motion** | 0x84 | Gyro | 100 a second | 5.4% |
| | 0x85 | Accelerometer | 100 a second | 5.4% |

| What you are doing | Groups asked for | Extra on the bus |
|---|---|---|
| Flying | none | 0% |
| Turning the ball | Compass | 2.2% |
| Turn test | Compass + Motion | 13% |
| Recording raw data | Compass + Motion | 13% |

These messages and their contents stay exactly as they are today. Only *when* they are sent changes. (One spare byte of 0x88
will say which groups are on.)

## 2. How the display asks

The display already sends commands to the IMU on ID **0x24**. The first byte says which command:

| Command | Meaning | |
|---|---|---|
| 1 | Here is one number of a calibration | already works |
| 2 | Store the ten numbers and use them | already works |
| 3 | Use the NEW, OLD or no calibration | already works |
| **4** | **Keep sending the extra data** | **new** |

Command 4 says which groups are wanted, and carries a fixed key number, so a stray message cannot switch anything on.

- The display sends it **once a second** for as long as it wants the data.
- The IMU sends a group until **3 seconds** after it was last asked for. One or two lost messages make no difference.
- If the display is switched off, unplugged or fails, the IMU goes back to normal within 3 seconds.
- The IMU never stores this. After a restart it is in normal mode until it is asked again.
- Each group has its own 3 second timer, so two displays can ask at once without disturbing each other.

## 3. How a calibration is stored

This part **already works** and was tested on your IMU today. The plan adds only the speed check (step 4).

A calibration is **ten numbers**: the centre (3), the shape correction (6) and the field strength (1).

1. **You choose SAVE** in the compass page's menu.
2. **The display sends the ten numbers**, one in each message (command 1). The IMU keeps them in its working memory. Nothing is
   stored yet.
3. **The display sends "store them"** (command 2) with a checksum worked out from all ten.
4. **The IMU checks them.** It refuses if:
   - any number is missing, or the checksum does not match
   - the numbers could not be a real calibration (for example a field strength the Earth does not have)
   - **new: it is moving**, above 20 knots by airspeed or by GPS
5. **The IMU writes them** to its memory chip (EEPROM), then **reads them back** to make sure they are really there.
6. **It records the choice "use NEW"**, starts using it, and restarts the attitude filter so the heading goes straight to the
   right value.
7. **It answers** (0x88): done, or why not. The display shows SAVED AND IN USE, or NOT DONE with the reason. If numbers were
   lost on the way, or no answer comes, the display sends everything again, up to three times.

**Where it is kept.** The memory chip has three separate places, and it keeps them with the power off:

| Place | Contents | Written by a save? |
|---|---|---|
| Bytes 60 to 127 | OLD: your MotionCal calibration (compass, gyro and accelerometer) | **Never** |
| Bytes 256 to 299 | NEW: the ten numbers and their checksum | Yes, replaces the last NEW one |
| Bytes 320 to 323 | The choice: NEW, OLD or none | Yes |

**At power-up** the IMU reads the choice and checks the NEW calibration's checksum. If NEW is damaged or missing it uses OLD. The
gyro and accelerometer corrections always come from OLD, whichever compass calibration is chosen.

## 4. What changes in the IMU software

File: `IMU_AHRS.ino`, 1.0.24 to 1.0.25.

1. **Remove the `RAW_DATA` switch.** The code that sends the extra data and takes the commands is always built in.
2. **Add command 4:** check its key, then note the time for each group asked for.
3. **Send each group only while its timer is running.** The readings are taken and used 100 times a second either way; this only
   decides whether they are also sent.
4. **Add the speed check** to save and choose, with a new answer: "not while moving".
5. **Report it on USB:** the `?` report will say which groups are on, the speed used for the check, and how long the slowest loop took.
6. **Documents:** the message list, the IMU README and the bus load table.

File: `CompassStore.h`, 1.0.0 to 1.0.1: the new "not while moving" answer.

**What does not change:** the attitude filter, the sensor readings, the normal messages, where calibrations are stored, and the OLD
calibration.

## 5. What changes in the round display

1. **The compass page is always there** when you hold the knob, after the engine pages. With no IMU it says NO COMPASS DATA.
2. **It asks for the Compass group** while the page is open, and for Motion as well during the turn test.
3. **A new menu row, RECORD RAW DATA on or off.** While it is on, the display asks for both groups whatever page is showing. The
   display remembers it, so a short loss of power in flight does not stop the recording.
4. **RAW appears beside REC** on the EFIS page, only while the extra data is really arriving.
5. **A new message, NOT WHILE MOVING,** when the IMU refuses for that reason.

## 6. What could go wrong

| If this happens | Then |
|---|---|
| The display fails or is unplugged | The IMU is back to normal in 3 seconds |
| The IMU restarts in flight | It starts in normal mode, and sends the extra data again at the next request, within a second or so |
| Some messages are lost while saving | The checksum does not match, nothing is stored, and the display tries again |
| Power fails while saving | The checksum is wrong at the next power-up, so the IMU uses OLD |
| RECORD RAW DATA is left on | The bus carries 13% more, which is well within its limits. The display shows RAW |
| Someone saves in flight | Refused above 20 knots, **if** the IMU is getting a speed |
| Someone saves in flight with no airspeed and no GPS | **Not caught.** The IMU cannot tell that it is moving. The horizon would restart, and could be wrong for a while, longer in a turn |

The last one needs three things at once: both speeds lost, the compass page open, and SAVE or USE chosen in the menu. I do not
want to refuse when there is no speed, because then you could not calibrate on the bench with only the IMU and the display.

## 7. How I will test it

**On the Mac, with both ends' real code**
- Asking, stopping and lost messages: each group goes on and off when it should.
- 200,000 random messages: nothing is stored and nothing is switched on.
- Saving with lost messages, failing memory, and airspeed or GPS above 20 knots.

**On the bench**
- Normal mode: count the messages, to show it is the same as today's normal version.
- Pull the display's plug while it is asking: normal again within 3 seconds.
- A whole calibration: ball, turn test, save, power off and on.
- Simulated airspeed above 20 knots: the save is refused.
- The slowest loop with everything on: it must stay under the 10 ms it has (4.8 ms today in the test version).

**Loading:** the IMU and the round display need loading together. An old display with the new IMU would not show the compass page.

## 8. For David to decide

1. **Speed limit for saving:** 20 knots? It is above taxi speed and below flying speed. *Suggested: yes.*
2. **No speed at all:** still allow saving, so the bench works? *Suggested: yes.*
3. **RECORD RAW DATA:** should the display remember it after a power-off? *Suggested: yes, with RAW on the screen as the reminder.*
