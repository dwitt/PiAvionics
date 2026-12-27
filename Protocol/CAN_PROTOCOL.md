# PiAvionics CAN messages

> **Generated file. Do not edit.** Edit `Protocol/can_messages.yaml` and run `Protocol/.venv/bin/python Protocol/generate_can_docs.py`.

Version 0.5.11 · reviewed 2026-12-27

Sensor modules broadcast their data on fixed IDs. The Pi EFIS listens, shares the QNH with the AIR module and the other displays, and sends its own heartbeat (0x700). The only command to a module is the 0x24 from a round EFIS to the IMU: compass calibrations, and asking for its extra data; there is no general way to address a module yet (see ISSUES.md issue 9).

## Bus at a glance

| | |
|---|---|
| Bit rate | 250 kbit/s |
| Identifiers | Standard 11-bit |
| Byte order | Little-endian |
| Data length | 8 bytes for every message unless stated (mag messages use 4). A receiver ignores a shorter frame, and any with a 29-bit identifier or without data (remote) |
| Termination | 120 ohm at each end of the bus |
| Hardware | MCP2515 controller, 250 kbit/s (Pi uses can0 via SocketCAN) |

- Lower IDs win bus arbitration. The PiAvionics data IDs (0x23 to 0x88) are lower than every MGL device ID (0x200 and up). The speeds (0x460 to 0x467), the shared settings (0x480 to 0x4AF) and the heartbeats (0x700 to 0x704) are not: they are sent rarely and can wait.
- Device numbers (protocol 0.5.0). Everything the displays share has a block of eight IDs, one per display, so two never send the same ID: first ID + device number. 0 spare, 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4, 7 not used (its IDs are free). The QNH block (0x2C) has the same numbers. DISPLAY NUMBER on a round display's SCREEN page (1 to 4) sets its number. A round display that hears a settings summary (0x480 block) with its own number says SAME DISPLAY NO. Until 0.4.6 the blocks had four IDs each, 0x468 to 0x47B, now free again.
- Modules send each message on a timer (period_ms). Each interval varies by a flat +/- 20 ms about the period, drawn once per send (SendTimer library; AIR_Module 1.0.37, IMU_AHRS 1.0.17, GPS_Module 1.0.10, measured on the bus 2026-10-20: means within 1 ms of the period, minimum period - 20 ms; about 1.5% of frames are later than period + 25 ms because the module's loop was busy). Before that the random number was drawn again on every pass of loop(), so the jitter was only 1 to 3 ms and the mean 2 to 3 ms over the period. The jitter is not needed for collision handling, because CAN arbitration never drops a frame.
- Invalid-data markers (protocol 0.2.0). A field that cannot be trusted is sent as the largest positive value of its type: 0x7FFF for a 16-bit field, 0x7FFFFFFF for a 32-bit field. No real value can reach it (see the Invalid marker column). A receiver must show such a field as failed and never as a number. The EFIS server understands the markers (1.6.0 onward); the module firmware sends them from AIR_Module 1.0.35 and IMU_AHRS 1.0.16 (2026-10-18); the GPS module sends none (its frames stop instead). A module's heartbeat (0x701 to 0x703) also says which sensor is lost.
- Timeouts (decided 2026-10-17; in the EFIS since October 2026, EFIS/module_status.py, and in both backup displays). Data is treated as lost after: 0.5 s without 0x28, 0x48 or 0x49; 1.5 s without 0x2A or 0x2B; 3.5 s without 0x63, 0x64 or 0x65; 3 s without a module heartbeat (the module is shown as missing).
- Three things make a value invalid on the EFIS: the marker, a heartbeat that says the sensor is lost, or the message not arriving within its timeout. All three look the same on the display.

## Status key

- **✅ Active**: Sent by the module and used by the receiver.
- **🟡 Partial**: Exists, but something is missing or always zero. See the notes.
- **⚪ Planned**: Designed but not implemented in firmware or the EFIS yet.
- **🔘 Reserved**: ID is claimed or named in code, but nothing is sent on it.

## Message index

| ID | Name | Sent by | Received by | Rate | Bytes | Status |
|:--:|------|---------|-------------|------|:-----:|--------|
| `0x023` | [AHRS_CONTROL](#0x023-ahrs_control) | Pi EFIS | IMU / AHRS module | — | 8 | ⚪ Planned |
| `0x024` | [COMPASS_COMMAND](#0x024-compass_command) | Round backup EFIS | IMU / AHRS module | — | 8 | ✅ Active |
| `0x028` | [AIR_DATA](#0x028-air_data) | AIR module | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS | 100 ms | 8 | ✅ Active |
| `0x029` | [AOA](#0x029-aoa) | AIR module | — | 200 ms | 8 | 🟡 Partial |
| `0x02A` | [OAT](#0x02a-oat) | AIR module | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS | 200 ms | 8 | ✅ Active |
| `0x02B` | [STATIC_PRESSURE](#0x02b-static_pressure) | AIR module | Pi EFIS, Backup display, Round backup EFIS | 200 ms | 8 | ✅ Active |
| `0x02C` | [QNH_SPARE_2C](#0x02c-qnh_spare_2c) | Future panel | AIR module, Pi EFIS, Backup display, Round backup EFIS | — | 8 | 🔘 Reserved |
| `0x02D` | [QNH_BACKUP](#0x02d-qnh_backup) | Backup display | AIR module, Pi EFIS, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x02E` | [QNH](#0x02e-qnh) | Pi EFIS | AIR module, Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x02F` | [QNH_ROUND_EFIS](#0x02f-qnh_round_efis) | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x030` | [QNH_ROUND_2](#0x030-qnh_round_2) | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x031` | [QNH_ROUND_3](#0x031-qnh_round_3) | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x032` | [QNH_ROUND_4](#0x032-qnh_round_4) | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x048` | [AHRS_ORIENT](#0x048-ahrs_orient) | IMU / AHRS module | Pi EFIS, Backup display, Round backup EFIS | 100 ms | 8 | ✅ Active |
| `0x049` | [AHRS_ACCEL](#0x049-ahrs_accel) | IMU / AHRS module | Pi EFIS, Backup display, Round backup EFIS | 100 ms | 8 | ✅ Active |
| `0x051` | [EMS_OIL](#0x051-ems_oil) | EMS module | — | — | 8 | ⚪ Planned |
| `0x052` | [EMS_EGT_CHT_12](#0x052-ems_egt_cht_12) | EMS module | — | — | 8 | ⚪ Planned |
| `0x053` | [EMS_EGT_CHT_34](#0x053-ems_egt_cht_34) | EMS module | — | — | 8 | ⚪ Planned |
| `0x063` | [GPS_POSITION](#0x063-gps_position) | GPS module | Pi EFIS, Backup display | 1 s | 8 | ✅ Active |
| `0x064` | [GPS_SPEED_TRACK](#0x064-gps_speed_track) | GPS module | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x065` | [GPS_STATUS](#0x065-gps_status) | GPS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x066` | [TIME_SYNC](#0x066-time_sync) | GPS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x081` | [MAG_X](#0x081-mag_x) | IMU / AHRS module | Pi EFIS | — | 4 | 🔘 Reserved |
| `0x082` | [MAG_Y](#0x082-mag_y) | IMU / AHRS module | Pi EFIS | — | 4 | 🔘 Reserved |
| `0x083` | [MAG_Z](#0x083-mag_z) | IMU / AHRS module | Pi EFIS | — | 4 | 🔘 Reserved |
| `0x084` | [RAW_GYRO](#0x084-raw_gyro) | IMU / AHRS module | Round backup EFIS | 10 ms | 8 | ✅ Active |
| `0x085` | [RAW_ACCEL](#0x085-raw_accel) | IMU / AHRS module | Round backup EFIS | 10 ms | 8 | ✅ Active |
| `0x086` | [RAW_MAG](#0x086-raw_mag) | IMU / AHRS module | Round backup EFIS | 50 ms | 8 | ✅ Active |
| `0x087` | [CLEAN_MAG](#0x087-clean_mag) | IMU / AHRS module | Round backup EFIS | 50 ms | 8 | ✅ Active |
| `0x088` | [COMPASS_ANSWER](#0x088-compass_answer) | IMU / AHRS module | Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x460` | [SPEEDS_LIMITS](#0x460-speeds_limits) | Pi EFIS | Backup display | 10 s | 8 | ✅ Active |
| `0x461` | [SPEEDS_VSPEEDS](#0x461-speeds_vspeeds) | Pi EFIS | Backup display | 10 s | 8 | ✅ Active |
| `0x462` | [SPEEDS_REQUEST](#0x462-speeds_request) | Pi EFIS | Backup display | 5 s | 8 | ✅ Active |
| `0x466` | [SPEEDS_LIMITS_BACKUP](#0x466-speeds_limits_backup) | Backup display | Pi EFIS | — | 8 | ✅ Active |
| `0x467` | [SPEEDS_VSPEEDS_BACKUP](#0x467-speeds_vspeeds_backup) | Backup display | Pi EFIS | — | 8 | ✅ Active |
| `0x482` | [SETTINGS_SUMMARY_EFIS](#0x482-settings_summary_efis) | Pi EFIS | Round backup EFIS, Backup display | 1 s | 8 | ✅ Active |
| `0x483` | [SETTINGS_SUMMARY_ROUND](#0x483-settings_summary_round) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | 1 s | 8 | ✅ Active |
| `0x484` | [SETTINGS_SUMMARY_ROUND_2](#0x484-settings_summary_round_2) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x485` | [SETTINGS_SUMMARY_ROUND_3](#0x485-settings_summary_round_3) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x486` | [SETTINGS_SUMMARY_ROUND_4](#0x486-settings_summary_round_4) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x48A` | [SETTINGS_DATA_EFIS](#0x48a-settings_data_efis) | Pi EFIS | Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x48B` | [SETTINGS_DATA_ROUND](#0x48b-settings_data_round) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x48C` | [SETTINGS_DATA_ROUND_2](#0x48c-settings_data_round_2) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x48D` | [SETTINGS_DATA_ROUND_3](#0x48d-settings_data_round_3) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x48E` | [SETTINGS_DATA_ROUND_4](#0x48e-settings_data_round_4) | Round backup EFIS | Pi EFIS, Round backup EFIS, Backup display | — | 8 | ✅ Active |
| `0x491` | [SETTINGS_REQUEST_BACKUP](#0x491-settings_request_backup) | Backup display | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x492` | [SETTINGS_REQUEST_EFIS](#0x492-settings_request_efis) | Pi EFIS | Round backup EFIS | — | 8 | ✅ Active |
| `0x493` | [SETTINGS_REQUEST_ROUND](#0x493-settings_request_round) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x494` | [SETTINGS_REQUEST_ROUND_2](#0x494-settings_request_round_2) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x495` | [SETTINGS_REQUEST_ROUND_3](#0x495-settings_request_round_3) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x496` | [SETTINGS_REQUEST_ROUND_4](#0x496-settings_request_round_4) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x49A` | [LIVE_EFIS](#0x49a-live_efis) | Pi EFIS | Round backup EFIS | — | 8 | ✅ Active |
| `0x49B` | [LIVE_ROUND](#0x49b-live_round) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x49C` | [LIVE_ROUND_2](#0x49c-live_round_2) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x49D` | [LIVE_ROUND_3](#0x49d-live_round_3) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x49E` | [LIVE_ROUND_4](#0x49e-live_round_4) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x4A2` | [TIMES_EFIS](#0x4a2-times_efis) | Pi EFIS | Round backup EFIS | 10 s | 8 | ✅ Active |
| `0x4A3` | [TIMES_ROUND](#0x4a3-times_round) | Round backup EFIS | Pi EFIS, Round backup EFIS | 10 s | 8 | ✅ Active |
| `0x4A4` | [TIMES_ROUND_2](#0x4a4-times_round_2) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x4A5` | [TIMES_ROUND_3](#0x4a5-times_round_3) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x4A6` | [TIMES_ROUND_4](#0x4a6-times_round_4) | Round backup EFIS | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x4A9` | [ALARM_ACK_BACKUP](#0x4a9-alarm_ack_backup) | Backup display | Pi EFIS, Round backup EFIS | — | 8 | ✅ Active |
| `0x4AA` | [ALARM_ACK_EFIS](#0x4aa-alarm_ack_efis) | Pi EFIS | Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x4AB` | [ALARM_ACK_ROUND](#0x4ab-alarm_ack_round) | Round backup EFIS | Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x4AC` | [ALARM_ACK_ROUND_2](#0x4ac-alarm_ack_round_2) | Round backup EFIS | Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x4AD` | [ALARM_ACK_ROUND_3](#0x4ad-alarm_ack_round_3) | Round backup EFIS | Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x4AE` | [ALARM_ACK_ROUND_4](#0x4ae-alarm_ack_round_4) | Round backup EFIS | Pi EFIS, Backup display, Round backup EFIS | — | 8 | ✅ Active |
| `0x4B0` | [NAV_WAYPOINT](#0x4b0-nav_waypoint) | Pi EFIS | Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x4B1` | [NAV_COURSE](#0x4b1-nav_course) | Pi EFIS | Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x4B2` | [NAV_BEARING](#0x4b2-nav_bearing) | Pi EFIS | Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x700` | [EFIS_HEARTBEAT](#0x700-efis_heartbeat) | Pi EFIS | Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x701` | [IMU_HEARTBEAT](#0x701-imu_heartbeat) | IMU / AHRS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x702` | [AIR_HEARTBEAT](#0x702-air_heartbeat) | AIR module | Pi EFIS, Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x703` | [GPS_HEARTBEAT](#0x703-gps_heartbeat) | GPS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | 8 | ✅ Active |
| `0x704` | [BACKUP_HEARTBEAT](#0x704-backup_heartbeat) | Backup display | Pi EFIS | 1 s | 8 | ✅ Active |

## Messages

### 0x023 AHRS_CONTROL

**AHRS control command**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | IMU / AHRS module |
| Rate | — |
| Data length | 8 bytes |
| Status | ⚪ Planned |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `calibration` | uint8 |  | 1 = save calibration |
| 1-7 | `reserved` | uint8 |  |  |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `calibration` | `reserved` (1/7) | `reserved` (2/7) | `reserved` (3/7) | `reserved` (4/7) | `reserved` (5/7) | `reserved` (6/7) | `reserved` (7/7) |

**Notes**

- IMU_AHRS.ino defines CAN_CALIB_MSG_ID as 0x23, but nothing sends or receives it. See Sensors/IMU_AHRS/IMU_Calibration_Design.md.

### 0x024 COMPASS_COMMAND

**Compass calibration to the IMU, and asking for its extra data**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | IMU / AHRS module |
| Rate | — |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `command` | uint8 |  | 1 = one part of a calibration, 2 = save the twelve parts in a slot and use it, 3 = choose which slot to use, 4 = keep sending extra data |
| 1 | `index` | uint8 |  | Command 1: which part, 0 to 11. Command 2: slot 1 or 2. Command 3: 0 = none, 1 = slot 1, 2 = slot 2. Command 4: bit 0 = compass (0x86, 0x87, 0x88), bit 1 = motion (0x84, 0x85) |
| 2-3 | `key` | uint16 |  | Command 2: CRC-16 (0xA001, from 0xFFFF) of the twelve parts, 48 bytes. Commands 3 and 4: 0xCA1B |
| 4-7 | `part` | bytes |  | Command 1: the part. Command 4: byte 4 is 1 while the compass page is open there (BackupEFIS 1.0.152), else 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `command` | `index` | `key` (1/2) | `key` (2/2) | `part` (1/4) | `part` (2/4) | `part` (3/4) | `part` (4/4) |

**Notes**

- Parts 0 to 9 are numbers (float32): the centre X, Y, Z (uT), the matrix xx, yy, zz, xy, xz, yz, and the field strength (uT); calibrated = matrix x (reading - centre). Part 10 is when it was made: year - 2000, month, day, hour (UTC, one byte each, all 0 if not known). Part 11 is the fit in 0.1 % (1 to 254), then three zeros.
- The IMU answers commands 2 and 3 with 0x88. It refuses them above 30 kt airspeed (0x28) or ground speed (0x64), and refuses to save in the slot that is in use: a new calibration goes in the other one. Without any speed it allows them.
- One round display at a time: one that opens its compass page while it hears another's (command 4, byte 4) waits until that is closed. All use this one ID, so two must not send a calibration together. The IMU does not read byte 4.
- Command 4 is sent once a second for as long as the data is wanted. A group stops 3 s after it was last asked for. The IMU starts with none and never stores this. IMU_AHRS 1.0.25 onward (1.0.24-RAW took ten numbers, commands 1 to 3 with other meanings, and sent the extra data all the time). Sensors/Libraries/CompassStore.

### 0x028 AIR_DATA

**Airspeed, altitude and vertical speed**

| | |
|---|---|
| Sent by | AIR module |
| Received by | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS |
| Rate | 100 ms |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 0.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0-1 | `airspeed` | int16 | kt | Indicated airspeed from the pitot sensor | `0x7FFF` |
| 2-5 | `altitude` | int32 | ft | Altitude using the QNH block 0x2C to 0x33. Invalid while the AIR module is in its 2 s start-up listen window | `0x7FFFFFFF` |
| 6-7 | `vertical_speed` | int16 | ft/min | Climb rate from the static pressure, positive = climbing. A steady value: smoothed over about 3 s and held until it moves 30 ft/min, in steps of 10 (0 at rest) | `0x7FFF` |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `airspeed` (1/2) | `airspeed` (2/2) | `altitude` (1/4) | `altitude` (2/4) | `altitude` (3/4) | `altitude` (4/4) | `vertical_speed` (1/2) | `vertical_speed` (2/2) |

**Notes**

- Invalid markers (AIR_Module 1.0.35 onward, 2026-10-18): airspeed is 0x7FFF when the pitot sensor is lost; altitude (0x7FFFFFFF) and vertical speed (0x7FFF) when the static pressure sensor is lost. Before 1.0.35 a pitot loss sent airspeed 0, and a static loss held the last altitude (0 if the sensor was never found) and sent vertical speed 0. The AIR heartbeat (0x702) mask bits 0 and 2 say which sensor is lost.
- Altitude is a full 4-byte integer with no padding byte. The older Can Docs.md showed a 3-byte altitude and is wrong.
- Vertical speed is computed by AIR_Module from the low-passed static pressure (standard atmosphere, not QNH): the altitude change over the last 3 s, divided by the measured time (from 1.0.42; before it was divided by 3 s although the samples spanned about 3.2 s, and read 6 to 8 % high). From AIR_Module 1.0.38 (2026-10-21) that rate is smoothed with a time constant of about 3 s (it was about 1 s) and then sent as a steady value: it holds until the smoothed rate is 30 ft/min away from it, and then moves to the nearest 10 ft/min. At rest it was +-56 ft/min with the old smoothing (4 minutes, the static pressure wanders by a few feet); with 1.0.38 it sat at 0 and -30 for 150 s. A real change of 500 ft/min reads 450 after about 8 s, like a mechanical VSI (6 to 9 s). The displays show the value as sent; they do no smoothing of their own.

**Code**

- Sender: AIR_Module.ino (CAN_AIR_MSG_ID)
- Receiver: aio_server.py process_altitude_message, Backup_Display.ino

### 0x029 AOA

**Angle of attack**

| | |
|---|---|
| Sent by | AIR module |
| Received by | — |
| Rate | 200 ms |
| Data length | 8 bytes |
| Status | 🟡 Partial |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `aoa` | int16 | deg | Scaling not decided. Not calculated yet; always 0 |
| 2-7 | `unused` | uint8 |  | Not defined. Currently carries stale bytes from the previous message |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `aoa` (1/2) | `aoa` (2/2) | `unused` (1/6) | `unused` (2/6) | `unused` (3/6) | `unused` (4/6) | `unused` (5/6) | `unused` (6/6) |

**Notes**

- The AIR module sends this message, but the AOA value is never calculated.
- The EFIS has no handler for 0x29.
- Stale bytes 2-7 come from a shared buffer in AIR_Module.ino.

**Code**

- Sender: AIR_Module.ino (CAN_AOA_MSG_ID)

### 0x02A OAT

**Outside air temperature and true airspeed**

| | |
|---|---|
| Sent by | AIR module |
| Received by | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS |
| Rate | 200 ms |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 1.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0-1 | `oat` | int16 | degC (raw × 0.1) | MAX31865 RTD temperature | `0x7FFF` |
| 2 | `humidity` | uint8 | % | Not available; always 0 | — |
| 3-4 | `true_airspeed` | int16 | kt (raw × 0.1) | From the pitot and static pressure and the outside temperature (AIR_Module 1.0.42). 0 from an older module: treat 0 as none | `0x7FFF` |
| 5-7 | `unused` | uint8 |  | Always 0 | — |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `oat` (1/2) | `oat` (2/2) | `humidity` | `true_airspeed` (1/2) | `true_airspeed` (2/2) | `unused` (1/3) | `unused` (2/3) | `unused` (3/3) |

**Notes**

- True airspeed (AIR_Module 1.0.42 onward, 2026-12-26) is invalid when the pitot, the static pressure or the outside temperature is lost. The IMU (IMU_AHRS 1.0.27) uses it to take the turning force out of the accelerometer; without it, for 700 ms or as 0 or invalid, it uses the indicated airspeed (0x28), then the GPS ground speed (0x64). The EFIS and the round display show it in their TAS boxes and use it for the standard rate turn marks (2026-12-26; before, each worked out its own).
- When the RTD (MAX31865) is lost (open or shorted probe, MAX31865 board missing, or a temperature outside -60 to 80 C) the AIR module keeps sending this message with the invalid marker 0x7FFF in the temperature (AIR_Module 1.0.35 onward, decided 2026-10-17), so the EFIS can tell a failed sensor from a silent module. Before 1.0.35 it stopped sending. Heartbeat 0x702 bit 3 says the same.

**Code**

- Sender: AIR_Module.ino (CAN_TEMP_MSG_ID)
- Receiver: aio_server.py process_oat_message; Backup_Display.ino canHandleFrame

### 0x02B STATIC_PRESSURE

**Raw static and pitot pressure**

| | |
|---|---|
| Sent by | AIR module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 200 ms |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 1.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0-1 | `static_pressure` | int16 | hPa (raw × 0.1) | Filtered static pressure | `0x7FFF` |
| 2 | `sensor_temperature` | int8 | degC | Whole degrees | — |
| 3-4 | `differential_pressure` | int16 | Pa | Filtered pitot (differential) pressure | `0x7FFF` |
| 5-6 | `qnh_in_use` | int16 | inHg (raw × 0.01) | The QNH the AIR module is using for the altitude (inHg x 100, 2992 is 29.92) | `0x7FFF` |
| 7 | `flags` | uint8 |  | Bit 0 = QNH not set (the AIR module has heard no QNH frame and is using 29.92). Other bits 0 | — |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `static_pressure` (1/2) | `static_pressure` (2/2) | `sensor_temperature` | `differential_pressure` (1/2) | `differential_pressure` (2/2) | `qnh_in_use` (1/2) | `qnh_in_use` (2/2) | `flags` |

**Notes**

- Bytes 5-7 report the QNH in use (2026-10-20, see EFIS/docs/QNH_PLAN.md). They were padding (always 0), so a receiver that unpacks them as padding is not affected. A receiver compares bytes 5-6 with its own QNH to detect a baro mismatch.
- Matches the legacy CircuitPython format (struct "<hbhBBB"). The differential pressure (bytes 3-4) was missing from the old Can Docs.md.
- Invalid markers (AIR_Module 1.0.35 onward, 2026-10-18): static pressure is 0x7FFF when the static sensor is lost, differential pressure when the pitot is lost. Before 1.0.35 the differential pressure was 0 when the pitot was lost and the static pressure held its last value. The 1.5 s timeout was not in the 2026-10-17 decision list; it was set equal to the OAT message because the EFIS uses both for density altitude.

**Code**

- Sender: AIR_Module.ino (CAN_RAW_MSG_ID)
- Receiver: aio_server.py process_static_pressure_message; Backup_Display.ino canHandleFrame

### 0x02C QNH_SPARE_2C

**Altimeter setting (spare sender ID for a future panel)**

| | |
|---|---|
| Sent by | Future panel |
| Received by | AIR module, Pi EFIS, Backup display, Round backup EFIS |
| Rate | Same rules as 0x2E. Nothing sends it yet |
| Data length | 8 bytes |
| Status | 🔘 Reserved |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Part of the QNH block 0x2C to 0x33. See 0x2E for the rules.

### 0x02D QNH_BACKUP

**Altimeter setting from the backup display**

| | |
|---|---|
| Sent by | Backup display |
| Received by | AIR module, Pi EFIS, Round backup EFIS |
| Rate | 1 s (Sent when a person changes the setting, and after 1000 ms +/- 20 ms of silence on the QNH block while the display holds a set value) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Part of the QNH block 0x2C to 0x33. See 0x2E for the rules.

**Code**

- Sender: Backup_Display.ino (qnhService, qnhSend)
- Receiver: AIR_Module.ino, aio_server.py

### 0x02E QNH

**Altimeter setting from the Pi EFIS**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | AIR module, Backup display, Round backup EFIS |
| Rate | 1 s (Sent when a person changes the setting, and after 1000 ms +/- 20 ms of silence on the QNH block while the EFIS holds a set value) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational. Receivers check it agrees with the inHg field |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 (2992 x 4 = 11968 is 29.92 inHg) |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- QNH block 0x2C to 0x33 (decided 2026-10-20, see EFIS/docs/QNH_PLAN.md). Any device with a QNH control may set the QNH and every device holds the value. One device sends on one ID only (0x2E EFIS, 0x2D backup display, 0x2F to 0x32 round displays 1 to 4, 0x2C spare); two devices never send the same ID. The payload is the same on all of them. Receivers take 0x2C to 0x33; the AIR module's hardware filter is ID 0x20, mask 0x7E0.
- Rules. (1) Change: a person changes the QNH on a device, which sends the new value at once on its own ID, every change, at most one frame per 20 ms. (2) Hear: a device adopts a valid frame from any ID in the block; the last frame heard wins and CAN arbitration is the only arbiter. For 0.5 s after a change by a person, a frame with the value from before it is not taken and the device sends its own again (it was on its way). (3) Speak on silence: a device that holds a set value and has heard no QNH frame for 1000 ms +/- 20 ms (drawn once per silent period) sends its value. (4) Never invent: a device sends only a value a person entered or one it adopted; the 29.92 a device starts with ("not set") is never sent, unless a person goes to it and leaves it at 29.92, which enters it. (5) Silence is not a fault. (6) The AIR module reports the QNH it is using in 0x2B bytes 5-7, and a display flags a mismatch if its set value differs from that for more than 2 s.
- Receiver checks: inHg x 400 must be 11200 to 12400 (28.00 to 31.00 inHg), and the hPa field must agree with the inHg field to within 1 hPa. A frame that fails is ignored.
- Power-up: a device listens for 2 s and adopts any valid frame. If it hears none it uses 29.92 flagged "not set". Nothing is stored in non-volatile memory.
- The inHg field is x400, not x100 as the old Can Docs.md said. The AIR module divides it by 4 to get x100.

**Code**

- Sender: aio_server.py (qnh_state.py)
- Receiver: AIR_Module.ino (CAN_QNH_FIRST_ID to CAN_QNH_LAST_ID)

### 0x02F QNH_ROUND_EFIS

**Altimeter setting from round display 1**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | AIR module, Pi EFIS, Backup display, Round backup EFIS |
| Rate | Same rules as 0x2E |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Part of the QNH block 0x2C to 0x33. See 0x2E for the rules.
- Sent by a round display with DISPLAY NUMBER 1, as it comes (BackupEFIS 1.0.82 onward, Qnh.ino) from its own CAN controller. A copy built with SIMULATE sends nothing; one built with SERIAL_CAN_BRIDGE sends through ESP32-S3_EFIS/can_bridge.sh instead.

### 0x030 QNH_ROUND_2

**Altimeter setting from round display 2**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | AIR module, Pi EFIS, Backup display, Round backup EFIS |
| Rate | Same rules as 0x2E |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Part of the QNH block 0x2C to 0x33. See 0x2E for the rules.

### 0x031 QNH_ROUND_3

**Altimeter setting from round display 3**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | AIR module, Pi EFIS, Backup display, Round backup EFIS |
| Rate | Same rules as 0x2E |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Part of the QNH block 0x2C to 0x33. See 0x2E for the rules.

### 0x032 QNH_ROUND_4

**Altimeter setting from round display 4**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | AIR module, Pi EFIS, Backup display, Round backup EFIS |
| Rate | Same rules as 0x2E |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `qnh_hpa` | int16 | hPa | Informational |
| 2-3 | `qnh_inhg` | int16 | inHg (raw × 0.0025) | inHg x 400 |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `qnh_hpa` (1/2) | `qnh_hpa` (2/2) | `qnh_inhg` (1/2) | `qnh_inhg` (2/2) | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Part of the QNH block 0x2C to 0x33. See 0x2E for the rules.
- 0x32 was planned for an engine monitor's RPM (EMS_RPM), which was never built.

### 0x048 AHRS_ORIENT

**Heading, pitch, roll and turn rate**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 100 ms |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 0.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0-1 | `heading` | int16 | deg (raw × 0.1) | Fused yaw, clockwise positive (NED), 0 to 360 | `0x7FFF` |
| 2-3 | `pitch` | int16 | deg (raw × 0.1) | Aircraft (NED) convention | `0x7FFF` |
| 4-5 | `roll` | int16 | deg (raw × 0.1) | Left wing down positive (the opposite sign to NED) | `0x7FFF` |
| 6-7 | `turn_rate` | int16 | deg/s (raw × 0.1) | About the vertical, right positive; 0.5 deg/s deadband. From the gyro (IMU_AHRS 1.0.22), before that derived from yaw | `0x7FFF` |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `heading` (1/2) | `heading` (2/2) | `pitch` (1/2) | `pitch` (2/2) | `roll` (1/2) | `roll` (2/2) | `turn_rate` (1/2) | `turn_rate` (2/2) |

**Notes**

- Invalid markers (IMU_AHRS 1.0.16 onward, 2026-10-18): all four fields (heading, pitch, roll, turn rate) are 0x7FFF when the accelerometer/gyro (ISM330DHCX) is lost. Before 1.0.16 the last attitude was held and kept being sent. When only the magnetometer is lost the IMU keeps running as a 6-axis AHRS: pitch and roll stay correct and the heading continues from the gyro alone, drifting about 0.1 deg/s. That heading is NOT marked invalid; the EFIS learns of it from heartbeat 0x701 (sensors bit 1 clear) and shows it under a red X for 5 minutes (decision 1 in EFIS/docs/MODULE_STATUS_PLAN.md).
- The IMU converts its native frame (NWU) to aircraft NED before sending, except the sign of the roll (left wing down positive). The EFIS only divides by 10.
- From IMU_AHRS 1.0.22 (2026-12-23) the attitude comes from our AttitudeFilter, which uses the airspeed (0x28, from 20 kt up) or else the GPS ground speed (0x64) to take the turning force out of the accelerometer. The Adafruit NXP filter before it showed a false bank in turns (up to 23 deg in a flat circle in the car). From IMU_AHRS 1.0.27 it uses the true airspeed (0x2A) when there is one.
- After every start (power-up, a change of compass, a long sensor dropout) all four fields are 0x7FFF until the filter's horizon has settled, about 2 s (IMU_AHRS 1.0.27; before, about 0.1 s). Longer while the accelerometer cannot be used, as in a turn with no speed at all.

**Code**

- Sender: IMU_AHRS.ino (CAN_EULER_MSG_ID)
- Receiver: aio_server.py process_ahrs_orient_message, Backup_Display.ino

### 0x049 AHRS_ACCEL

**Acceleration**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 100 ms |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 0.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0-1 | `accel_x` | int16 | m/s2 (raw × 0.01) | Sensor X (forward) | `0x7FFF` |
| 2-3 | `accel_y` | int16 | m/s2 (raw × 0.01) | Sensor Y (left) | `0x7FFF` |
| 4-5 | `accel_z` | int16 | m/s2 (raw × 0.01) | Sensor Z (up) | `0x7FFF` |
| 6-7 | `calibration` | int16 |  | Calibration status; always 0 today | — |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `accel_x` (1/2) | `accel_x` (2/2) | `accel_y` (1/2) | `accel_y` (2/2) | `accel_z` (1/2) | `accel_z` (2/2) | `calibration` (1/2) | `calibration` (2/2) |

**Notes**

- Invalid markers (IMU_AHRS 1.0.16 onward, 2026-10-18): the three accelerations are 0x7FFF when the accelerometer is lost. Before 1.0.16 the last values were held.
- Calibrated values in the sensor's native frame, not converted to aircraft axes.
- From IMU_AHRS 1.0.23 (2026-12-23) a low pass over 0.3 s of every sample. Before that, one sample as it was: vibration made the slip ball jump.

**Code**

- Sender: IMU_AHRS.ino (CAN_ACC_MSG_ID)
- Receiver: aio_server.py process_ahrs_accel_message; Backup_Display.ino canHandleFrame

### 0x051 EMS_OIL

**Oil pressure and temperature**

| | |
|---|---|
| Sent by | EMS module |
| Received by | — |
| Rate | — |
| Data length | 8 bytes |
| Status | ⚪ Planned |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `oil_pressure_kpa` | int16 | kPa (raw × 0.1) |  |
| 2-3 | `oil_temp_c` | int16 | degC (raw × 0.1) |  |
| 4-5 | `oil_pressure_psi` | int16 | psi (raw × 0.1) |  |
| 6-7 | `oil_temp_f` | int16 | degF (raw × 0.1) |  |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `oil_pressure_kpa` (1/2) | `oil_pressure_kpa` (2/2) | `oil_temp_c` (1/2) | `oil_temp_c` (2/2) | `oil_pressure_psi` (1/2) | `oil_pressure_psi` (2/2) | `oil_temp_f` (1/2) | `oil_temp_f` (2/2) |

**Notes**

- From the old Can Docs.md. Nothing sends or decodes it yet.

### 0x052 EMS_EGT_CHT_12

**EGT and CHT, cylinders 1 and 2**

| | |
|---|---|
| Sent by | EMS module |
| Received by | — |
| Rate | — |
| Data length | 8 bytes |
| Status | ⚪ Planned |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `egt_1` | int16 | degF |  |
| 2-3 | `egt_2` | int16 | degF |  |
| 4-5 | `cht_1` | int16 | degF |  |
| 6-7 | `cht_2` | int16 | degF |  |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `egt_1` (1/2) | `egt_1` (2/2) | `egt_2` (1/2) | `egt_2` (2/2) | `cht_1` (1/2) | `cht_1` (2/2) | `cht_2` (1/2) | `cht_2` (2/2) |

**Notes**

- From the old Can Docs.md, where EGT 2 was labelled "byte 0 / byte 2" (a typo; bytes 2-3 here).

### 0x053 EMS_EGT_CHT_34

**EGT and CHT, cylinders 3 and 4**

| | |
|---|---|
| Sent by | EMS module |
| Received by | — |
| Rate | — |
| Data length | 8 bytes |
| Status | ⚪ Planned |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `egt_3` | int16 | degF |  |
| 2-3 | `egt_4` | int16 | degF |  |
| 4-5 | `cht_3` | int16 | degF |  |
| 6-7 | `cht_4` | int16 | degF |  |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `egt_3` (1/2) | `egt_3` (2/2) | `egt_4` (1/2) | `egt_4` (2/2) | `cht_3` (1/2) | `cht_3` (2/2) | `cht_4` (1/2) | `cht_4` (2/2) |

**Notes**

- From the old Can Docs.md.

### 0x063 GPS_POSITION

**GPS position**

| | |
|---|---|
| Sent by | GPS module |
| Received by | Pi EFIS, Backup display |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3.5 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-3 | `latitude` | int32 | deg (raw × 1e-06) | North positive |
| 4-7 | `longitude` | int32 | deg (raw × 1e-06) | East positive |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `latitude` (1/4) | `latitude` (2/4) | `latitude` (3/4) | `latitude` (4/4) | `longitude` (1/4) | `longitude` (2/4) | `longitude` (3/4) | `longitude` (4/4) |

**Notes**

- Sent only while the GPS has a fix. Decided 2026-10-17: no invalid markers on the GPS messages; when the GPS has no data or no fix the frames simply stop, and the EFIS times the data out after 3.5 s. 0x65 and the GPS heartbeat (0x703) say why.

**Code**

- Sender: GPS_Module.ino (CAN_GPS1_MSG_ID)
- Receiver: aio_server.py process_gps1_message; Backup_Display.ino canHandleFrame

### 0x064 GPS_SPEED_TRACK

**GPS ground speed, altitude and track**

| | |
|---|---|
| Sent by | GPS module |
| Received by | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3.5 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `ground_speed` | int16 | kt | Whole knots |
| 2-3 | `altitude` | int16 | ft | GPS altitude |
| 4-5 | `true_track` | int16 | deg | Whole degrees; held at 0 below 2 kt |
| 6-7 | `mag_track` | int16 | deg | True track corrected with WMM2025 declination, held at 0 below 2 kt. The EFIS uses this one for the HSI track diamond (the compass rose is magnetic) |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `ground_speed` (1/2) | `ground_speed` (2/2) | `altitude` (1/2) | `altitude` (2/2) | `true_track` (1/2) | `true_track` (2/2) | `mag_track` (1/2) | `mag_track` (2/2) |

**Notes**

- Sent only while the GPS has a fix. After the fix comes back it waits for a new RMC sentence, the one with speed and track (GPS_Module 1.0.13), so old values never go out beside a new position.

**Code**

- Sender: GPS_Module.ino (CAN_GPS2_MSG_ID)
- Receiver: aio_server.py process_gps2_message; Backup_Display.ino canHandleFrame

### 0x065 GPS_STATUS

**GPS fix status**

| | |
|---|---|
| Sent by | GPS module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0 | `fix_quality` | uint8 |  | 0 = no fix, 1 = GPS, 2 = DGPS (WAAS) | — |
| 1 | `fix_type` | uint8 |  | 1 = no fix, 2 = 2D, 3 = 3D | — |
| 2 | `satellites` | uint8 | count | Satellites used in the fix | — |
| 3 | `declination` | int8 | deg | Magnetic declination at the GPS position from the module's WMM2025 calculation, whole degrees, East positive (magnetic = true - declination). 0x7F until the module has calculated it (first fix with a date). Held at the last value when the fix is lost | `0x07F` |
| 4-5 | `hdop` | int16 | raw × 0.01 | Horizontal dilution of precision | — |
| 6-7 | `vdop` | int16 | raw × 0.01 | Vertical dilution of precision | — |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `fix_quality` | `fix_type` | `satellites` | `declination` | `hdop` (1/2) | `hdop` (2/2) | `vdop` (1/2) | `vdop` (2/2) |

**Notes**

- Sent every second whether or not there is a fix, so the display can show "No Fix", also while the module is trying to reach a silent GPS chip (GPS_Module 1.0.13; before, there were gaps of about 4 s).
- Also a good "GPS module is alive" indicator.
- The declination (byte 3, added in GPS_Module 1.0.9; it was a reserved byte that always read 0) lets the EFIS and the backup display convert true courses to magnetic. The EFIS hides the flight-plan course until it is known.

**Code**

- Sender: GPS_Module.ino (CAN_GPS3_MSG_ID)
- Receiver: aio_server.py process_gps3_message; Backup_Display.ino canHandleFrame

### 0x066 TIME_SYNC

**UTC date and time**

| | |
|---|---|
| Sent by | GPS module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `year` | uint8 | years since 2000 | 26 means 2026 |
| 1 | `month` | uint8 | month | 1 to 12 |
| 2 | `day` | uint8 | day | 1 to 31 |
| 3 | `hour` | uint8 | h | UTC |
| 4 | `minute` | uint8 | min |  |
| 5 | `second` | uint8 | s |  |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `year` | `month` | `day` | `hour` | `minute` | `second` | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Sent once for each date and time read from the GPS with a fix (its RMC sentence), so about once a second. Without a fix nothing is sent (GPS_Module 1.0.13; before, the last time went on being sent and every clock stopped at it). Each display counts on from the last one with its own timer, so its clock keeps running without the GPS; it shows dashes only until the first one after power-up (2026-12-26).
- The EFIS decodes the bytes as signed (fine for the values here).
- Moved from 0x19 on 2026-10-23, because 0x19 is MGL's "General Command" message from host 1, the only message the MGL RDAC XF acts on. Bench test with a real RDAC XF: a request-calibration command sent on 0x19 made it reply on 0x209, but the same command on 0x29, 0x49 and 0x66 got no reply.

**Code**

- Sender: GPS_Module.ino (CAN_TIME_SYNC_MSG_ID)
- Receiver: aio_server.py process_time_sync_message; Backup_Display.ino canHandleFrame

### 0x081 MAG_X

**Magnetometer X**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Pi EFIS |
| Rate | — |
| Data length | 4 bytes |
| Status | 🔘 Reserved |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-3 | `mag_x` | float32 |  | Units not confirmed (probably uT) |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 |
|------|:---:|:---:|:---:|:---:|
| Field | `mag_x` (1/4) | `mag_x` (2/4) | `mag_x` (3/4) | `mag_x` (4/4) |

**Notes**

- Defined in IMU_AHRS.ino and decoded by the EFIS (for a calibration display), but IMU_AHRS.ino never sends it.

### 0x082 MAG_Y

**Magnetometer Y**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Pi EFIS |
| Rate | — |
| Data length | 4 bytes |
| Status | 🔘 Reserved |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-3 | `mag_y` | float32 |  | Units not confirmed (probably uT) |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 |
|------|:---:|:---:|:---:|:---:|
| Field | `mag_y` (1/4) | `mag_y` (2/4) | `mag_y` (3/4) | `mag_y` (4/4) |

**Notes**

- See 0x81.

### 0x083 MAG_Z

**Magnetometer Z**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Pi EFIS |
| Rate | — |
| Data length | 4 bytes |
| Status | 🔘 Reserved |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-3 | `mag_z` | float32 |  | Units not confirmed (probably uT) |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 |
|------|:---:|:---:|:---:|:---:|
| Field | `mag_z` (1/4) | `mag_z` (2/4) | `mag_z` (3/4) | `mag_z` (4/4) |

**Notes**

- See 0x81.

### 0x084 RAW_GYRO

**Gyro readings**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Round backup EFIS |
| Rate | 10 ms |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `gyro_x` | int16 | deg/s (raw × 0.01) | Sensor X (forward), calibrated |
| 2-3 | `gyro_y` | int16 | deg/s (raw × 0.01) | Sensor Y (left), calibrated |
| 4-5 | `gyro_z` | int16 | deg/s (raw × 0.01) | Sensor Z (up), calibrated |
| 6-7 | `sample_time` | uint16 | s (raw × 6.4e-05) | When the sample was read; wraps every 4.19 s |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `gyro_x` (1/2) | `gyro_x` (2/2) | `gyro_y` (1/2) | `gyro_y` (2/2) | `gyro_z` (1/2) | `gyro_z` (2/2) | `sample_time` (1/2) | `sample_time` (2/2) |

**Notes**

- Only while a display asks for the motion group (0x24, command 4; IMU_AHRS 1.0.25 onward). Sent every filter update, for the turn test on the round EFIS, or to be recorded on its SD card (CAN_LOGGER) and used to try other attitude filters.

### 0x085 RAW_ACCEL

**Accelerometer readings**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Round backup EFIS |
| Rate | 10 ms |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `accel_x` | int16 | m/s2 (raw × 0.002) | Sensor X (forward), calibrated |
| 2-3 | `accel_y` | int16 | m/s2 (raw × 0.002) | Sensor Y (left), calibrated |
| 4-5 | `accel_z` | int16 | m/s2 (raw × 0.002) | Sensor Z (up), calibrated |
| 6-7 | `sample_number` | uint16 |  | Counts up by 1; a gap means a lost sample |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `accel_x` (1/2) | `accel_x` (2/2) | `accel_y` (1/2) | `accel_y` (2/2) | `accel_z` (1/2) | `accel_z` (2/2) | `sample_number` (1/2) | `sample_number` (2/2) |

**Notes**

- See 0x84.

### 0x086 RAW_MAG

**Magnetometer readings**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Round backup EFIS |
| Rate | 50 ms |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `mag_x` | int16 | uT (raw × 0.01) | Sensor X (forward), calibrated |
| 2-3 | `mag_y` | int16 | uT (raw × 0.01) | Sensor Y (left), calibrated |
| 4-5 | `mag_z` | int16 | uT (raw × 0.01) | Sensor Z (up), calibrated |
| 6-7 | `sample_number` | uint16 |  | The 0x85 sample it belongs to |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `mag_x` (1/2) | `mag_x` (2/2) | `mag_y` (1/2) | `mag_y` (2/2) | `mag_z` (1/2) | `mag_z` (2/2) | `sample_number` (1/2) | `sample_number` (2/2) |

**Notes**

- Only while a display asks for the compass group (0x24, command 4). With every 5th sample, and only while the magnetometer works.

### 0x087 CLEAN_MAG

**Magnetometer readings without calibration**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Round backup EFIS |
| Rate | 50 ms |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `mag_x` | int16 | uT (raw × 0.01) | Sensor X (forward), not calibrated |
| 2-3 | `mag_y` | int16 | uT (raw × 0.01) | Sensor Y (left), not calibrated |
| 4-5 | `mag_z` | int16 | uT (raw × 0.01) | Sensor Z (up), not calibrated |
| 6-7 | `sample_number` | uint16 |  | The 0x85 sample it belongs to |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `mag_x` (1/2) | `mag_x` (2/2) | `mag_y` (1/2) | `mag_y` (2/2) | `mag_z` (1/2) | `mag_z` (2/2) | `sample_number` (1/2) | `sample_number` (2/2) |

**Notes**

- The same reading as 0x86, as the sensor gave it. 0x86 goes first, this one straight after it. The round EFIS's compass page makes a new calibration from these, so it is never made on top of an old one.

### 0x088 COMPASS_ANSWER

**Compass calibration in use, and answers to 0x24**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `command` | uint8 |  | The command answered (0x24 byte 0); 0 = status; 5 and 6 = what is in slot 1 and slot 2 (see the notes) |
| 1 | `result` | uint8 |  | 0 = done, 1 = parts missing or CRC wrong, 2 = not a sensible calibration, 3 = could not be stored, 4 = nothing in that slot, 5 = not while moving, 6 = that slot is in use |
| 2 | `in_use` | uint8 |  | 0 = none, 1 = slot 1, 2 = slot 2 |
| 3 | `stored` | uint8 |  | Bit 0 = there is a calibration in slot 1, bit 1 = in slot 2 |
| 4-5 | `crc` | uint16 |  | CRC of the calibration in use, as in the save; 0 if none is used |
| 6 | `sending` | uint8 |  | The groups of extra data being sent, bits as in 0x24 command 4 |
| 7 | `reserved` | uint8 |  |  |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `command` | `result` | `in_use` | `stored` | `crc` (1/2) | `crc` (2/2) | `sending` | `reserved` |

**Notes**

- The status and both slots are sent every second while a display asks for the compass group (0x24, command 4); an answer to a save or a choice is always sent.
- With command 5 or 6: byte 1 year - 2000, 2 month, 3 day, 4 hour (UTC; all 0 = not known), 5 the fit in 0.1 % (0 = not known, 255 = made with MotionCal), 6-7 the number of the calibration (1 for the first, one more with every save). All 0 = the slot is empty.

### 0x460 SPEEDS_LIMITS

**Airspeed limits from the Pi EFIS (the speed tape's colours)**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Backup display |
| Rate | 10 s (Sent at once when the speeds change on the EFIS, then every 10 s; not sent while the EFIS has no saved limits of its own) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `vso` | uint8 | kt | Stall, landing configuration: bottom of the white strip, top of the low speed red |
| 1 | `vs1` | uint8 | kt | Stall, clean: bottom of the green strip |
| 2 | `vfe` | uint8 | kt | Maximum flap extended: top of the white strip |
| 3 | `vno` | uint8 | kt | Maximum structural cruising: green to yellow |
| 4 | `vne` | uint8 | kt | Never exceed: red above it |
| 5-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `vso` | `vs1` | `vfe` | `vno` | `vne` | `reserved` (1/3) | `reserved` (2/3) | `reserved` (3/3) |

**Notes**

- Speeds block 0x460 to 0x467: the older way, now for the backup display only, which follows and never changes them. The EFIS and the round display share them on 0x480 to 0x497, and either can change them. Every speed is indicated knots, 1 to 255. The EFIS sends 0x460 and 0x461 together.
- Rules. (1) Send: the EFIS sends both at once when a speed changes and then every 10 s. (2) Keep: a display that receives a sensible set different from its saved copy uses it at once and saves it in its flash; a set equal to its copy writes nothing. (3) Check: a receiver ignores a set that fails the EFIS's checks (every speed 1 to 255; vso <= vs1 < vno < vne; vso < vfe <= vne). (4) Never invent: the EFIS sends only speeds a person saved or that it took back from the bus (0x462); its built-in defaults are never sent, so they cannot overwrite the displays' copies. (5) A display starts with its saved copy, or its built-in defaults if it has never received one.

**Code**

- Sender: aio_server.py share_speeds (speeds_can.py), EFIS server 1.7.16 onward; checked on the bus 2026-12-06
- Receiver: Backup_Display speedsHeard (1.7.44); checked 2026-12-06: the EFIS took the backup display's copy back when its file was removed

### 0x461 SPEEDS_VSPEEDS

**V-speeds from the Pi EFIS (the speed tape's tags)**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Backup display |
| Rate | 10 s (Sent with 0x460: at once on a change, then every 10 s) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `vr` | uint8 | kt | Rotation |
| 1 | `vx` | uint8 | kt | Best angle of climb |
| 2 | `vy` | uint8 | kt | Best rate of climb |
| 3 | `vg` | uint8 | kt | Best glide |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `vr` | `vx` | `vy` | `vg` | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- The rules of 0x460 apply. Check: every speed 1 to 255 (no order between them).

### 0x462 SPEEDS_REQUEST

**The Pi EFIS asks for the displays' copies of the speeds**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Backup display |
| Rate | 5 s (Only while the EFIS has no saved copy of a group (its file is missing or damaged): every 5 s until it has one) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `wanted` | uint8 |  | Bit 0 the limits (0x460 layout), bit 1 the V-speeds (0x461 layout) |
| 1-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` | `reserved` (1/7) | `reserved` (2/7) | `reserved` (3/7) | `reserved` (4/7) | `reserved` (5/7) | `reserved` (6/7) | `reserved` (7/7) |

**Notes**

- A display answers within about 100 ms (a random delay of 0 to 50 ms) on its own IDs, with each wanted group it has received from the EFIS. A display that has only its built-in defaults stays silent. Each display has its own answer IDs, so two answers never collide on one ID.
- The EFIS takes the first sensible answer for each group, saves it in aircraft_settings.json and then sends it on 0x460 / 0x461 as usual.

### 0x466 SPEEDS_LIMITS_BACKUP

**The backup display's copy of the airspeed limits**

| | |
|---|---|
| Sent by | Backup display |
| Received by | Pi EFIS |
| Rate | Only in answer to 0x462 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `vso` | uint8 | kt | Stall, landing configuration: bottom of the white strip, top of the low speed red |
| 1 | `vs1` | uint8 | kt | Stall, clean: bottom of the green strip |
| 2 | `vfe` | uint8 | kt | Maximum flap extended: top of the white strip |
| 3 | `vno` | uint8 | kt | Maximum structural cruising: green to yellow |
| 4 | `vne` | uint8 | kt | Never exceed: red above it |
| 5-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `vso` | `vs1` | `vfe` | `vno` | `vne` | `reserved` (1/3) | `reserved` (2/3) | `reserved` (3/3) |

**Notes**

- Same layout as 0x460.

### 0x467 SPEEDS_VSPEEDS_BACKUP

**The backup display's copy of the V-speeds**

| | |
|---|---|
| Sent by | Backup display |
| Received by | Pi EFIS |
| Rate | Only in answer to 0x462 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `vr` | uint8 | kt | Rotation |
| 1 | `vx` | uint8 | kt | Best angle of climb |
| 2 | `vy` | uint8 | kt | Best rate of climb |
| 3 | `vg` | uint8 | kt | Best glide |
| 4-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `vr` | `vx` | `vy` | `vg` | `reserved` (1/4) | `reserved` (2/4) | `reserved` (3/4) | `reserved` (4/4) |

**Notes**

- Same layout as 0x461. The backup display keeps the speeds but does not show them yet.

### 0x482 SETTINGS_SUMMARY_EFIS

**The Pi EFIS's copy of the shared settings, in short**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS, Backup display |
| Rate | 1 s (One group a second in turn, and at once on a change) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  | 1 the engine speed settings, 2 oil pressure, 3 the cylinders, 4 the volts, amps and manifold pressure, 5 the times, 6 the airspeed limits, 7 the V-speeds, 8 the units, 9 the fuel, 10 the clock, 12 oil temperature, 13 and 14 the points of a custom oil pressure and oil temperature sender (SETTINGS.md 7.2) |
| 1-2 | `version` | uint16 |  | One more at every change |
| 3-4 | `base` | uint16 |  | The version last agreed with another display. With flag bit 2: the checksum of the copy that was not chosen |
| 5-6 | `checksum` | uint16 |  | CRC-16 (CCITT, starting at 0xFFFF) of the group's bytes |
| 7 | `flags` | uint8 |  | Bit 0 has a copy (0: only the built-in values), bit 1 differs from another display's, bit 2 just chosen by the pilot |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `version` (1/2) | `version` (2/2) | `base` (1/2) | `base` (2/2) | `checksum` (1/2) | `checksum` (2/2) | `flags` |

**Notes**

- The aircraft settings that every display shares, 0x480 to 0x497: eight IDs for each kind of message, one per device (see Device numbers), so two never send the same ID. Any display can change a group, on the ground (the Pi also changes the clock in the air). EFIS/settings_share.py and BackupEFIS SettingsShare.h hold the same rules.
- Rules. (1) A version above its base was changed there since the displays last agreed. (2) Same checksum: in step, both take the higher version as version and base. (3) No copy, or not changed here and the other's is newer and made from this one: ask for it (0x490 block) and use it. (4) Changed on both: nothing is overwritten, both say they differ, and the pilot chooses (with several, one at a time); the copy chosen gets a new version, and for 30 s its summary says which copy it replaces. A display that is asked for a copy that will be taken counts that version as agreed. (5) Built-in values are never sent.
- The backup display only follows (Backup_Display 1.7.54, SettingsFollow.h; groups 1 to 4, 8 and 12 to 14, and 10 since 1.7.57): it sends no summary and no group, asks (0x491) for a higher version or for its first copy, and takes any other copy only when nobody has had its own for 45 s. While two displays differ it keeps what it has.

**Code**

- Sender: speeds_can.py SpeedsShare (server 1.7.20, the engine speed settings 1.7.21, oil 1.7.22, cylinders 1.7.25, electrical 1.7.28, times, units, fuel and clock 1.7.29); BackupEFIS Speeds.ino (1.0.140, 1.0.144, 1.0.145, 1.0.148 to 1.0.150); checked on the bus 2026-12-24
- Receiver: the same

### 0x483 SETTINGS_SUMMARY_ROUND

**Round display 1's copy of the shared settings, in short**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | 1 s (One group a second in turn, and at once on a change) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  | 1 the engine speed settings, 2 oil pressure, 3 the cylinders, 4 the volts, amps and manifold pressure, 5 the times, 6 the airspeed limits, 7 the V-speeds, 8 the units, 9 the fuel, 10 the clock, 12 oil temperature, 13 and 14 the points of a custom oil pressure and oil temperature sender (SETTINGS.md 7.2) |
| 1-2 | `version` | uint16 |  | One more at every change |
| 3-4 | `base` | uint16 |  | The version last agreed with another display. With flag bit 2: the checksum of the copy that was not chosen |
| 5-6 | `checksum` | uint16 |  | CRC-16 (CCITT, starting at 0xFFFF) of the group's bytes |
| 7 | `flags` | uint8 |  | Bit 0 has a copy (0: only the built-in values), bit 1 differs from another display's, bit 2 just chosen by the pilot |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `version` (1/2) | `version` (2/2) | `base` (1/2) | `base` (2/2) | `checksum` (1/2) | `checksum` (2/2) | `flags` |

**Notes**

- The rules of 0x482.

### 0x484 SETTINGS_SUMMARY_ROUND_2

**Round display 2's copy of the shared settings, in short**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | As 0x483 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  | 1 the engine speed settings, 2 oil pressure, 3 the cylinders, 4 the volts, amps and manifold pressure, 5 the times, 6 the airspeed limits, 7 the V-speeds, 8 the units, 9 the fuel, 10 the clock, 12 oil temperature, 13 and 14 the points of a custom oil pressure and oil temperature sender (SETTINGS.md 7.2) |
| 1-2 | `version` | uint16 |  | One more at every change |
| 3-4 | `base` | uint16 |  | The version last agreed with another display. With flag bit 2: the checksum of the copy that was not chosen |
| 5-6 | `checksum` | uint16 |  | CRC-16 (CCITT, starting at 0xFFFF) of the group's bytes |
| 7 | `flags` | uint8 |  | Bit 0 has a copy (0: only the built-in values), bit 1 differs from another display's, bit 2 just chosen by the pilot |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `version` (1/2) | `version` (2/2) | `base` (1/2) | `base` (2/2) | `checksum` (1/2) | `checksum` (2/2) | `flags` |

**Notes**

- The rules of 0x482.

### 0x485 SETTINGS_SUMMARY_ROUND_3

**Round display 3's copy of the shared settings, in short**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | As 0x483 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  | 1 the engine speed settings, 2 oil pressure, 3 the cylinders, 4 the volts, amps and manifold pressure, 5 the times, 6 the airspeed limits, 7 the V-speeds, 8 the units, 9 the fuel, 10 the clock, 12 oil temperature, 13 and 14 the points of a custom oil pressure and oil temperature sender (SETTINGS.md 7.2) |
| 1-2 | `version` | uint16 |  | One more at every change |
| 3-4 | `base` | uint16 |  | The version last agreed with another display. With flag bit 2: the checksum of the copy that was not chosen |
| 5-6 | `checksum` | uint16 |  | CRC-16 (CCITT, starting at 0xFFFF) of the group's bytes |
| 7 | `flags` | uint8 |  | Bit 0 has a copy (0: only the built-in values), bit 1 differs from another display's, bit 2 just chosen by the pilot |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `version` (1/2) | `version` (2/2) | `base` (1/2) | `base` (2/2) | `checksum` (1/2) | `checksum` (2/2) | `flags` |

**Notes**

- The rules of 0x482.

### 0x486 SETTINGS_SUMMARY_ROUND_4

**Round display 4's copy of the shared settings, in short**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | As 0x483 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  | 1 the engine speed settings, 2 oil pressure, 3 the cylinders, 4 the volts, amps and manifold pressure, 5 the times, 6 the airspeed limits, 7 the V-speeds, 8 the units, 9 the fuel, 10 the clock, 12 oil temperature, 13 and 14 the points of a custom oil pressure and oil temperature sender (SETTINGS.md 7.2) |
| 1-2 | `version` | uint16 |  | One more at every change |
| 3-4 | `base` | uint16 |  | The version last agreed with another display. With flag bit 2: the checksum of the copy that was not chosen |
| 5-6 | `checksum` | uint16 |  | CRC-16 (CCITT, starting at 0xFFFF) of the group's bytes |
| 7 | `flags` | uint8 |  | Bit 0 has a copy (0: only the built-in values), bit 1 differs from another display's, bit 2 just chosen by the pilot |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `version` (1/2) | `version` (2/2) | `base` (1/2) | `base` (2/2) | `checksum` (1/2) | `checksum` (2/2) | `flags` |

**Notes**

- The rules of 0x482.

### 0x48A SETTINGS_DATA_EFIS

**A group of shared settings from the Pi EFIS**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS, Backup display |
| Rate | Only when asked (0x493) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  |  |
| 1 | `piece` | uint8 |  | 0 the header, then 1, 2 ... with 6 bytes of the group each |
| 2-7 | `content` | bytes |  | Piece 0: version (uint16), length in bytes (uint8), checksum (uint16), layout (uint8, 1). Others: the group's bytes. Groups 6 and 7 as 0x460 and 0x461, without the reserved bytes |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `piece` | `content` (1/6) | `content` (2/6) | `content` (3/6) | `content` (4/6) | `content` (5/6) | `content` (6/6) |

**Notes**

- The receiver uses a group only when all its pieces came, the checksum is right and its values pass the checks.
- Group 1, the engine speed settings, 12 bytes: 0-1 RPM 1 pulses a revolution in halves (uint16, 1 to 400); 2-3 RPM 2 the same, 0 for off; 4 the RPM shown (0 RPM 1, 1 RPM 2, 2 the higher of the two); 5 low alarm, 6 low caution, 7 green from, 8 high caution, 9 high alarm, each in 50 RPM (0 to 120), 255 for off; 10 and 11 the gauge's bottom and top in 50 RPM. Checks: the limits that are on are in order (the green may start at the low caution), RPM 2 is not shown when it is off, and the gauge covers at least 1000 RPM.
- The oil groups: a pressure is an int16 in 0.01 bar and a temperature an int16 in 0.5 C, 0x7FFF for off. Group 2, oil pressure, 13 bytes: 0-1 low alarm, 2-3 low caution, 4-5 high caution, 6-7 high alarm, 8-9 and 10-11 the gauge's bottom and top, 12 the sender (0 VDO 2 bar, 1 VDO 5 bar, 2 VDO 10 bar, 3 custom). Checks: the limits that are on are 0.07 to 10.34 bar (1 to 150 psi) and each is above the one before, the gauge covers at least 1.37 bar (20 psi).
- Group 3, the cylinders, 20 bytes (temperatures as above): 0-1 EGT high caution, 2-3 EGT high alarm, 4-5 CHT high caution, 6-7 CHT high alarm; 8 to 11 the RDAC thermocouple input of EGT 1 to 4 (1 to 8, 0 not fitted); 12 the CHT probes (0 one on each head, 1 one for each cylinder); 13 to 16 the input of CHT 1 to 4, or with one on each head of the left head, the right head and two that are not used; 17 the CHT probes' type (0 K, 1 J); 18 and 19 lean mode: an EGT has peaked when it has risen this much and then fallen this much, in 0.5 C (6 to 33). Checks: EGT limits -18 to 982 C (0 to 1800 F), CHT limits -18 to 315.5 C (0 to 600 F), each caution below its alarm, no input used twice.
- Group 4, the volts, amps and manifold pressure, 22 bytes: 0 to 3 volts low alarm, low caution, high caution and high alarm in 0.1 V (80 to 180, 255 off); 4 the volts correction, added to what is measured (int8, 0.1 V, -10 to 10); 5 alternator not charging: a caution below this (0.1 V, 80 to 180, 255 off) with the RPM above byte 6, in 50 RPM (10 to 120); 7 to 10 amps low alarm, low caution, high caution and high alarm (int8, -50 to 50 A, -128 off); 11-12 the RDAC's current number at 0 amps (uint16, 1500 to 2600, 0 not set); 13-14 amps for each count of it (uint16, 0.01 mA, 100 to 10000, 0 not set); 15 the current sensor's direction (0 normal, 1 reversed); 16 and 17 manifold pressure high caution and high alarm in 0.5 inHg (20 to 140, 255 off); 18 and 19 its gauge's bottom and top in inHg (0 to 70); 20-21 its correction (int16, 0.01 inHg, -150 to 150). Checks: the limits that are on are in order, the alternator's volts are below the high ones, and the gauge covers at least 10 inHg.
- Group 5, the times, 2 bytes: 0 the engine hours count from this RPM, in 50 RPM (0 to 40; without RPM from 5 psi of oil pressure); 1 the hours from one oil change to the next (5 to 100). The hours themselves are in 0x4A2.
- Group 8, the units the displays show, 3 bytes: 0 engine temperatures (0 C, 1 F), 1 oil pressure (0 psi, 1 bar), 2 manifold pressure (0 inHg, 1 hPa). What is kept and sent does not change with them.
- Group 9, the fuel, 9 bytes: 0 the level sender's input on the RDAC (1 or 2, 0 none); 1-2 the tank in 0.1 US gallon (uint16, 10 to 1000); 3-4 and 5-6 the sender's number with the tank empty and full (uint16, 0 to 3887, 65535 not set, at least 100 apart); 7-8 the flow sender's pulses a US gallon in 10 (uint16, 100 to 10000, 0 none).
- Group 10, the clock, 2 bytes: 0 local time less UTC in half hours, without daylight saving (int8, -24 to 28); 1 daylight saving (0 off, 1 on: another hour).
- Group 12, oil temperature, 15 bytes: 0-1 high caution, 2-3 high alarm, 4-5 the caution below this with the RPM above byte 12 (too cold for take-off), 6-7 the caution below this once the engine has run for byte 13, 8-9 and 10-11 the gauge's bottom and top, 12 RPM in 50 (10 to 120), 13 minutes (1 to 60), 14 the sender (0 VDO 120 C, 1 VDO 150 C, 2 custom). Checks: -18 to 176.5 C (0 to 350 F), the caution below the alarm, the two cold limits below them, the gauge covers at least 27.5 C (50 F).
- Groups 13 and 14, the five points of a custom oil pressure and oil temperature sender, 20 bytes: for each point the resistance in 0.1 ohm (uint16, 1 to 50000) and the pressure or temperature. In any order. Points that do not rise or fall all the way are sent and kept, but give no reading.

### 0x48B SETTINGS_DATA_ROUND

**A group of shared settings from round display 1**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | Only when asked (0x492) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  |  |
| 1 | `piece` | uint8 |  | 0 the header, then 1, 2 ... with 6 bytes of the group each |
| 2-7 | `content` | bytes |  | Piece 0: version (uint16), length in bytes (uint8), checksum (uint16), layout (uint8, 1). Others: the group's bytes. Groups 6 and 7 as 0x460 and 0x461, without the reserved bytes |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `piece` | `content` (1/6) | `content` (2/6) | `content` (3/6) | `content` (4/6) | `content` (5/6) | `content` (6/6) |

**Notes**

- The rules of 0x48A.

### 0x48C SETTINGS_DATA_ROUND_2

**A group of shared settings from round display 2**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | As 0x48B |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  |  |
| 1 | `piece` | uint8 |  | 0 the header, then 1, 2 ... with 6 bytes of the group each |
| 2-7 | `content` | bytes |  | Piece 0: version (uint16), length in bytes (uint8), checksum (uint16), layout (uint8, 1). Others: the group's bytes. Groups 6 and 7 as 0x460 and 0x461, without the reserved bytes |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `piece` | `content` (1/6) | `content` (2/6) | `content` (3/6) | `content` (4/6) | `content` (5/6) | `content` (6/6) |

**Notes**

- The rules of 0x48A.

### 0x48D SETTINGS_DATA_ROUND_3

**A group of shared settings from round display 3**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | As 0x48B |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  |  |
| 1 | `piece` | uint8 |  | 0 the header, then 1, 2 ... with 6 bytes of the group each |
| 2-7 | `content` | bytes |  | Piece 0: version (uint16), length in bytes (uint8), checksum (uint16), layout (uint8, 1). Others: the group's bytes. Groups 6 and 7 as 0x460 and 0x461, without the reserved bytes |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `piece` | `content` (1/6) | `content` (2/6) | `content` (3/6) | `content` (4/6) | `content` (5/6) | `content` (6/6) |

**Notes**

- The rules of 0x48A.

### 0x48E SETTINGS_DATA_ROUND_4

**A group of shared settings from round display 4**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS, Backup display |
| Rate | As 0x48B |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `group` | uint8 |  |  |
| 1 | `piece` | uint8 |  | 0 the header, then 1, 2 ... with 6 bytes of the group each |
| 2-7 | `content` | bytes |  | Piece 0: version (uint16), length in bytes (uint8), checksum (uint16), layout (uint8, 1). Others: the group's bytes. Groups 6 and 7 as 0x460 and 0x461, without the reserved bytes |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `group` | `piece` | `content` (1/6) | `content` (2/6) | `content` (3/6) | `content` (4/6) | `content` (5/6) | `content` (6/6) |

**Notes**

- The rules of 0x48A.

### 0x491 SETTINGS_REQUEST_BACKUP

**The backup display asks a display for its shared settings**

| | |
|---|---|
| Sent by | Backup display |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | When its own are older or missing: up to 3 times, 0.5 s apart |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `wanted` | uint16 |  | A bit for each group: bit 1 the engine speed settings, bit 2 oil pressure, bit 3 the cylinders, bit 4 the volts, amps and manifold pressure, bit 5 the times, bit 6 the airspeed limits, bit 7 the V-speeds, bit 8 the units, bit 9 the fuel, bit 10 the clock, bit 12 oil temperature, bits 13 and 14 the custom oil senders' points |
| 2 | `device` | uint8 |  | Who is asked: 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4. Only it answers |
| 3 | `taking` | uint8 |  | 1: the copy will be taken, so the one asked counts it as agreed. 0: only to show how the two differ (always 0 before server 1.7.35 and BackupEFIS 1.0.155) |
| 4-5 | `version` | uint16 |  | The version asked for, from the other's summary |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` (1/2) | `wanted` (2/2) | `device` | `taking` | `version` (1/2) | `version` (2/2) | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Answered at once on the 0x488 block. Byte 3 is always 0, so its copy never counts as agreed between the displays that can change it.

**Code**

- Sender: Backup_Display SettingsFollow.h (1.7.54); tested on the Mac with settings_share.py; checked on the bus 2026-12-27

### 0x492 SETTINGS_REQUEST_EFIS

**The Pi EFIS asks a display for its shared settings**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS |
| Rate | When its own are older or missing: up to 3 times, 0.5 s apart |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `wanted` | uint16 |  | A bit for each group: bit 1 the engine speed settings, bit 2 oil pressure, bit 3 the cylinders, bit 4 the volts, amps and manifold pressure, bit 5 the times, bit 6 the airspeed limits, bit 7 the V-speeds, bit 8 the units, bit 9 the fuel, bit 10 the clock, bit 12 oil temperature, bits 13 and 14 the custom oil senders' points |
| 2 | `device` | uint8 |  | Who is asked: 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4. Only it answers |
| 3 | `taking` | uint8 |  | 1: the copy will be taken, so the one asked counts it as agreed. 0: only to show how the two differ (always 0 before server 1.7.35 and BackupEFIS 1.0.155) |
| 4-5 | `version` | uint16 |  | The version asked for, from the other's summary |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` (1/2) | `wanted` (2/2) | `device` | `taking` | `version` (1/2) | `version` (2/2) | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Answered at once on the 0x488 block.

### 0x493 SETTINGS_REQUEST_ROUND

**Round display 1 asks a display for its shared settings**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | When its own are older or missing: up to 3 times, 0.5 s apart |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `wanted` | uint16 |  | A bit for each group: bit 1 the engine speed settings, bit 2 oil pressure, bit 3 the cylinders, bit 4 the volts, amps and manifold pressure, bit 5 the times, bit 6 the airspeed limits, bit 7 the V-speeds, bit 8 the units, bit 9 the fuel, bit 10 the clock, bit 12 oil temperature, bits 13 and 14 the custom oil senders' points |
| 2 | `device` | uint8 |  | Who is asked: 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4. Only it answers |
| 3 | `taking` | uint8 |  | 1: the copy will be taken, so the one asked counts it as agreed. 0: only to show how the two differ (always 0 before server 1.7.35 and BackupEFIS 1.0.155) |
| 4-5 | `version` | uint16 |  | The version asked for, from the other's summary |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` (1/2) | `wanted` (2/2) | `device` | `taking` | `version` (1/2) | `version` (2/2) | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Answered at once on the 0x488 block.

### 0x494 SETTINGS_REQUEST_ROUND_2

**Round display 2 asks a display for its shared settings**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x493 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `wanted` | uint16 |  | A bit for each group: bit 1 the engine speed settings, bit 2 oil pressure, bit 3 the cylinders, bit 4 the volts, amps and manifold pressure, bit 5 the times, bit 6 the airspeed limits, bit 7 the V-speeds, bit 8 the units, bit 9 the fuel, bit 10 the clock, bit 12 oil temperature, bits 13 and 14 the custom oil senders' points |
| 2 | `device` | uint8 |  | Who is asked: 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4. Only it answers |
| 3 | `taking` | uint8 |  | 1: the copy will be taken, so the one asked counts it as agreed. 0: only to show how the two differ (always 0 before server 1.7.35 and BackupEFIS 1.0.155) |
| 4-5 | `version` | uint16 |  | The version asked for, from the other's summary |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` (1/2) | `wanted` (2/2) | `device` | `taking` | `version` (1/2) | `version` (2/2) | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Answered at once on the 0x488 block.

### 0x495 SETTINGS_REQUEST_ROUND_3

**Round display 3 asks a display for its shared settings**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x493 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `wanted` | uint16 |  | A bit for each group: bit 1 the engine speed settings, bit 2 oil pressure, bit 3 the cylinders, bit 4 the volts, amps and manifold pressure, bit 5 the times, bit 6 the airspeed limits, bit 7 the V-speeds, bit 8 the units, bit 9 the fuel, bit 10 the clock, bit 12 oil temperature, bits 13 and 14 the custom oil senders' points |
| 2 | `device` | uint8 |  | Who is asked: 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4. Only it answers |
| 3 | `taking` | uint8 |  | 1: the copy will be taken, so the one asked counts it as agreed. 0: only to show how the two differ (always 0 before server 1.7.35 and BackupEFIS 1.0.155) |
| 4-5 | `version` | uint16 |  | The version asked for, from the other's summary |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` (1/2) | `wanted` (2/2) | `device` | `taking` | `version` (1/2) | `version` (2/2) | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Answered at once on the 0x488 block.

### 0x496 SETTINGS_REQUEST_ROUND_4

**Round display 4 asks a display for its shared settings**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x493 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `wanted` | uint16 |  | A bit for each group: bit 1 the engine speed settings, bit 2 oil pressure, bit 3 the cylinders, bit 4 the volts, amps and manifold pressure, bit 5 the times, bit 6 the airspeed limits, bit 7 the V-speeds, bit 8 the units, bit 9 the fuel, bit 10 the clock, bit 12 oil temperature, bits 13 and 14 the custom oil senders' points |
| 2 | `device` | uint8 |  | Who is asked: 1 backup display, 2 Pi EFIS, 3 to 6 round displays 1 to 4. Only it answers |
| 3 | `taking` | uint8 |  | 1: the copy will be taken, so the one asked counts it as agreed. 0: only to show how the two differ (always 0 before server 1.7.35 and BackupEFIS 1.0.155) |
| 4-5 | `version` | uint16 |  | The version asked for, from the other's summary |
| 6-7 | `reserved` | uint8 |  | Always 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `wanted` (1/2) | `wanted` (2/2) | `device` | `taking` | `version` (1/2) | `version` (2/2) | `reserved` (1/2) | `reserved` (2/2) |

**Notes**

- Answered at once on the 0x488 block.

### 0x49A LIVE_EFIS

**The pitch offset, altitude bug and heading bug from the Pi EFIS**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS |
| Rate | At once when one is changed (at most one a 20 ms), and after 1040 ms with no frame of 0x498 to 0x49F |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `set` | uint8 |  | A bit for each that is set: 0 pitch offset, 1 altitude bug, 2 heading bug. The bytes of one that is not set are not used |
| 1 | `changed` | uint8 |  | The same bits: a person has just changed it |
| 2 | `pitch_offset` | int8 | deg (raw × 0.1) | The aircraft symbol moved up (+) or down, -5.0 to 5.0 in steps of 0.5 |
| 3 | `pitch_change` | uint8 |  | The pitch offset's change number: one more each time a person changes it (255 is followed by 1) |
| 4-5 | `altitude_bug` | int16 | ft | -1000 to 12500 |
| 6-7 | `heading_bug` | int16 | deg | Magnetic, 0 to 359 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `set` | `changed` | `pitch_offset` | `pitch_change` | `altitude_bug` (1/2) | `altitude_bug` (2/2) | `heading_bug` (1/2) | `heading_bug` (2/2) |

**Notes**

- Changed on any display, in the air too. 0x498 to 0x49F, one ID per device as 0x480. The last bug heard is used, but one without its changed bit cannot undo a change made here in the last 500 ms. A later pitch change number (exactly 128 apart the higher; up to 127 more) wins; with the same one the higher offset. A device that hears an older pitch offset, or a frame without one it has, answers. Nothing is sent in the first 2 s after a start unless a person changes it or it is an answer. A frame with any value out of range is ignored. EFIS/live_values.py and BackupEFIS LiveValues.h hold the same rules.

**Code**

- Sender: live_values.py, aio_server.py service_live() (server 1.7.30); checked on the bus 2026-12-24
- Receiver: BackupEFIS LiveValues.h (1.0.151)

### 0x49B LIVE_ROUND

**The pitch offset, altitude bug and heading bug from round display 1**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | At once when one is changed (at most one a 20 ms), and after 1060 ms with no frame of 0x498 to 0x49F |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `set` | uint8 |  | A bit for each that is set: 0 pitch offset, 1 altitude bug, 2 heading bug. The bytes of one that is not set are not used |
| 1 | `changed` | uint8 |  | The same bits: a person has just changed it |
| 2 | `pitch_offset` | int8 | deg (raw × 0.1) | The aircraft symbol moved up (+) or down, -5.0 to 5.0 in steps of 0.5 |
| 3 | `pitch_change` | uint8 |  | The pitch offset's change number: one more each time a person changes it (255 is followed by 1) |
| 4-5 | `altitude_bug` | int16 | ft | -1000 to 12500 |
| 6-7 | `heading_bug` | int16 | deg | Magnetic, 0 to 359 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `set` | `changed` | `pitch_offset` | `pitch_change` | `altitude_bug` (1/2) | `altitude_bug` (2/2) | `heading_bug` (1/2) | `heading_bug` (2/2) |

**Notes**

- The rules of 0x49A.

### 0x49C LIVE_ROUND_2

**The pitch offset, altitude bug and heading bug from round display 2**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x49B |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `set` | uint8 |  | A bit for each that is set: 0 pitch offset, 1 altitude bug, 2 heading bug. The bytes of one that is not set are not used |
| 1 | `changed` | uint8 |  | The same bits: a person has just changed it |
| 2 | `pitch_offset` | int8 | deg (raw × 0.1) | The aircraft symbol moved up (+) or down, -5.0 to 5.0 in steps of 0.5 |
| 3 | `pitch_change` | uint8 |  | The pitch offset's change number: one more each time a person changes it (255 is followed by 1) |
| 4-5 | `altitude_bug` | int16 | ft | -1000 to 12500 |
| 6-7 | `heading_bug` | int16 | deg | Magnetic, 0 to 359 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `set` | `changed` | `pitch_offset` | `pitch_change` | `altitude_bug` (1/2) | `altitude_bug` (2/2) | `heading_bug` (1/2) | `heading_bug` (2/2) |

**Notes**

- The rules of 0x49A.

### 0x49D LIVE_ROUND_3

**The pitch offset, altitude bug and heading bug from round display 3**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x49B |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `set` | uint8 |  | A bit for each that is set: 0 pitch offset, 1 altitude bug, 2 heading bug. The bytes of one that is not set are not used |
| 1 | `changed` | uint8 |  | The same bits: a person has just changed it |
| 2 | `pitch_offset` | int8 | deg (raw × 0.1) | The aircraft symbol moved up (+) or down, -5.0 to 5.0 in steps of 0.5 |
| 3 | `pitch_change` | uint8 |  | The pitch offset's change number: one more each time a person changes it (255 is followed by 1) |
| 4-5 | `altitude_bug` | int16 | ft | -1000 to 12500 |
| 6-7 | `heading_bug` | int16 | deg | Magnetic, 0 to 359 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `set` | `changed` | `pitch_offset` | `pitch_change` | `altitude_bug` (1/2) | `altitude_bug` (2/2) | `heading_bug` (1/2) | `heading_bug` (2/2) |

**Notes**

- The rules of 0x49A.

### 0x49E LIVE_ROUND_4

**The pitch offset, altitude bug and heading bug from round display 4**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x49B |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `set` | uint8 |  | A bit for each that is set: 0 pitch offset, 1 altitude bug, 2 heading bug. The bytes of one that is not set are not used |
| 1 | `changed` | uint8 |  | The same bits: a person has just changed it |
| 2 | `pitch_offset` | int8 | deg (raw × 0.1) | The aircraft symbol moved up (+) or down, -5.0 to 5.0 in steps of 0.5 |
| 3 | `pitch_change` | uint8 |  | The pitch offset's change number: one more each time a person changes it (255 is followed by 1) |
| 4-5 | `altitude_bug` | int16 | ft | -1000 to 12500 |
| 6-7 | `heading_bug` | int16 | deg | Magnetic, 0 to 359 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `set` | `changed` | `pitch_offset` | `pitch_change` | `altitude_bug` (1/2) | `altitude_bug` (2/2) | `heading_bug` (1/2) | `heading_bug` (2/2) |

**Notes**

- The rules of 0x49A.

### 0x4A2 TIMES_EFIS

**The engine hours, oil change and flight time from the Pi EFIS**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS |
| Rate | 10 s (And at once when one of them is set; a flight time set back to 0 is said twice, 1 s apart) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-2 | `engine_time` | uint24 | min | At most 6500 hours |
| 3 | `set_number` | uint8 |  | One more each time a person types in the engine hours (255 is followed by 1). 0: never typed in, and any other wins over it |
| 4-5 | `oil_changed_at` | uint16 | h (raw × 0.1) | The engine hours at the last oil change |
| 6-7 | `flight_time` | uint16 | s | The engine running since the power came on. 65535: just set back to 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `engine_time` (1/3) | `engine_time` (2/3) | `engine_time` (3/3) | `set_number` | `oil_changed_at` (1/2) | `oil_changed_at` (2/2) | `flight_time` (1/2) | `flight_time` (2/2) |

**Notes**

- Every display counts for itself, and takes the others' as follows (0x4A0 to 0x4A7, one ID per device as 0x480). A later set number (up to 127 more; exactly 128 apart the higher) wins with all it says; with the same one the higher engine time and the later oil change win. The flight time is taken only in the first 25 s after a start, so a display that restarts in flight gets it back. EFIS/engine_times.py and BackupEFIS EngineTimes.h hold the same rules.

**Code**

- Sender: engine_times.py, aio_server.py share_speeds() (server 1.7.29); checked on the bus 2026-12-24
- Receiver: BackupEFIS EngineTimes.h (1.0.150)

### 0x4A3 TIMES_ROUND

**The engine hours, oil change and flight time from round display 1**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | 10 s (And at once when one of them is set; a flight time set back to 0 is said twice, 1 s apart) |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-2 | `engine_time` | uint24 | min | At most 6500 hours |
| 3 | `set_number` | uint8 |  | One more each time a person types in the engine hours (255 is followed by 1). 0: never typed in, and any other wins over it |
| 4-5 | `oil_changed_at` | uint16 | h (raw × 0.1) | The engine hours at the last oil change |
| 6-7 | `flight_time` | uint16 | s | The engine running since the power came on. 65535: just set back to 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `engine_time` (1/3) | `engine_time` (2/3) | `engine_time` (3/3) | `set_number` | `oil_changed_at` (1/2) | `oil_changed_at` (2/2) | `flight_time` (1/2) | `flight_time` (2/2) |

**Notes**

- The rules of 0x4A2.

### 0x4A4 TIMES_ROUND_2

**The engine hours, oil change and flight time from round display 2**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x4A3 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-2 | `engine_time` | uint24 | min | At most 6500 hours |
| 3 | `set_number` | uint8 |  | One more each time a person types in the engine hours (255 is followed by 1). 0: never typed in, and any other wins over it |
| 4-5 | `oil_changed_at` | uint16 | h (raw × 0.1) | The engine hours at the last oil change |
| 6-7 | `flight_time` | uint16 | s | The engine running since the power came on. 65535: just set back to 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `engine_time` (1/3) | `engine_time` (2/3) | `engine_time` (3/3) | `set_number` | `oil_changed_at` (1/2) | `oil_changed_at` (2/2) | `flight_time` (1/2) | `flight_time` (2/2) |

**Notes**

- The rules of 0x4A2.

### 0x4A5 TIMES_ROUND_3

**The engine hours, oil change and flight time from round display 3**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x4A3 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-2 | `engine_time` | uint24 | min | At most 6500 hours |
| 3 | `set_number` | uint8 |  | One more each time a person types in the engine hours (255 is followed by 1). 0: never typed in, and any other wins over it |
| 4-5 | `oil_changed_at` | uint16 | h (raw × 0.1) | The engine hours at the last oil change |
| 6-7 | `flight_time` | uint16 | s | The engine running since the power came on. 65535: just set back to 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `engine_time` (1/3) | `engine_time` (2/3) | `engine_time` (3/3) | `set_number` | `oil_changed_at` (1/2) | `oil_changed_at` (2/2) | `flight_time` (1/2) | `flight_time` (2/2) |

**Notes**

- The rules of 0x4A2.

### 0x4A6 TIMES_ROUND_4

**The engine hours, oil change and flight time from round display 4**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | As 0x4A3 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-2 | `engine_time` | uint24 | min | At most 6500 hours |
| 3 | `set_number` | uint8 |  | One more each time a person types in the engine hours (255 is followed by 1). 0: never typed in, and any other wins over it |
| 4-5 | `oil_changed_at` | uint16 | h (raw × 0.1) | The engine hours at the last oil change |
| 6-7 | `flight_time` | uint16 | s | The engine running since the power came on. 65535: just set back to 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `engine_time` (1/3) | `engine_time` (2/3) | `engine_time` (3/3) | `set_number` | `oil_changed_at` (1/2) | `oil_changed_at` (2/2) | `flight_time` (1/2) | `flight_time` (2/2) |

**Notes**

- The rules of 0x4A2.

### 0x4A9 ALARM_ACK_BACKUP

**The engine alarms acknowledged on the backup display**

| | |
|---|---|
| Sent by | Backup display |
| Received by | Pi EFIS, Round backup EFIS |
| Rate | When a person acknowledges, and again 200 ms later in case one is lost |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `alarms` | uint16 |  | The alarms that were on there, a bit each: 0 RPM, 1 oil pressure, 2 oil temperature, 3 volts, 4 amps, 5 manifold pressure, 6 to 9 EGT 1 to 4, 10 to 13 CHT 1 to 4 (with one probe on each head: 10 left, 11 right). A frame with bit 14 or 15 is not used |
| 2-7 | `reserved` | uint8[6] |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `alarms` (1/2) | `alarms` (2/2) | `reserved` (1/6) | `reserved` (2/6) | `reserved` (3/6) | `reserved` (4/6) | `reserved` (5/6) | `reserved` (6/6) |

**Notes**

- An alarm acknowledged on one display stops flashing on all of them (0x4A8 to 0x4AF, one ID per device as 0x480). A display takes it for the ones of these that are in alarm there too. One that only it has goes on flashing, and so does one that comes later or goes away and comes back. What was heard is not sent on. EFIS/alarm_ack.py and BackupEFIS AlarmAck.h (used by the Backup_Display too) hold the same rules.

**Code**

- Sender: BackupEFIS AlarmAck.h (Backup_Display 1.7.55, BackupEFIS 1.0.159), alarm_ack.py (server 1.7.40)
- Receiver: The same

### 0x4AA ALARM_ACK_EFIS

**The engine alarms acknowledged on the Pi EFIS**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Backup display, Round backup EFIS |
| Rate | As 0x4A9 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `alarms` | uint16 |  | The alarms that were on there, a bit each: 0 RPM, 1 oil pressure, 2 oil temperature, 3 volts, 4 amps, 5 manifold pressure, 6 to 9 EGT 1 to 4, 10 to 13 CHT 1 to 4 (with one probe on each head: 10 left, 11 right). A frame with bit 14 or 15 is not used |
| 2-7 | `reserved` | uint8[6] |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `alarms` (1/2) | `alarms` (2/2) | `reserved` (1/6) | `reserved` (2/6) | `reserved` (3/6) | `reserved` (4/6) | `reserved` (5/6) | `reserved` (6/6) |

**Notes**

- The rules of 0x4A9.

### 0x4AB ALARM_ACK_ROUND

**The engine alarms acknowledged on round display 1**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | As 0x4A9 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `alarms` | uint16 |  | The alarms that were on there, a bit each: 0 RPM, 1 oil pressure, 2 oil temperature, 3 volts, 4 amps, 5 manifold pressure, 6 to 9 EGT 1 to 4, 10 to 13 CHT 1 to 4 (with one probe on each head: 10 left, 11 right). A frame with bit 14 or 15 is not used |
| 2-7 | `reserved` | uint8[6] |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `alarms` (1/2) | `alarms` (2/2) | `reserved` (1/6) | `reserved` (2/6) | `reserved` (3/6) | `reserved` (4/6) | `reserved` (5/6) | `reserved` (6/6) |

**Notes**

- The rules of 0x4A9.

### 0x4AC ALARM_ACK_ROUND_2

**The engine alarms acknowledged on round display 2**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | As 0x4A9 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `alarms` | uint16 |  | The alarms that were on there, a bit each: 0 RPM, 1 oil pressure, 2 oil temperature, 3 volts, 4 amps, 5 manifold pressure, 6 to 9 EGT 1 to 4, 10 to 13 CHT 1 to 4 (with one probe on each head: 10 left, 11 right). A frame with bit 14 or 15 is not used |
| 2-7 | `reserved` | uint8[6] |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `alarms` (1/2) | `alarms` (2/2) | `reserved` (1/6) | `reserved` (2/6) | `reserved` (3/6) | `reserved` (4/6) | `reserved` (5/6) | `reserved` (6/6) |

**Notes**

- The rules of 0x4A9.

### 0x4AD ALARM_ACK_ROUND_3

**The engine alarms acknowledged on round display 3**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | As 0x4A9 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `alarms` | uint16 |  | The alarms that were on there, a bit each: 0 RPM, 1 oil pressure, 2 oil temperature, 3 volts, 4 amps, 5 manifold pressure, 6 to 9 EGT 1 to 4, 10 to 13 CHT 1 to 4 (with one probe on each head: 10 left, 11 right). A frame with bit 14 or 15 is not used |
| 2-7 | `reserved` | uint8[6] |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `alarms` (1/2) | `alarms` (2/2) | `reserved` (1/6) | `reserved` (2/6) | `reserved` (3/6) | `reserved` (4/6) | `reserved` (5/6) | `reserved` (6/6) |

**Notes**

- The rules of 0x4A9.

### 0x4AE ALARM_ACK_ROUND_4

**The engine alarms acknowledged on round display 4**

| | |
|---|---|
| Sent by | Round backup EFIS |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | As 0x4A9 |
| Data length | 8 bytes |
| Status | ✅ Active |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `alarms` | uint16 |  | The alarms that were on there, a bit each: 0 RPM, 1 oil pressure, 2 oil temperature, 3 volts, 4 amps, 5 manifold pressure, 6 to 9 EGT 1 to 4, 10 to 13 CHT 1 to 4 (with one probe on each head: 10 left, 11 right). A frame with bit 14 or 15 is not used |
| 2-7 | `reserved` | uint8[6] |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `alarms` (1/2) | `alarms` (2/2) | `reserved` (1/6) | `reserved` (2/6) | `reserved` (3/6) | `reserved` (4/6) | `reserved` (5/6) | `reserved` (6/6) |

**Notes**

- The rules of 0x4A9.

### 0x4B0 NAV_WAYPOINT

**The name of the active waypoint**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS |
| Rate | 1 s (While a flight plan is flown, before 0x4B2 and 0x4B1; also when something in the three changes) |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3.5 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-7 | `waypoint` | char |  | ASCII, filled up with 0. A name longer than 8 is cut |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `waypoint` (1/8) | `waypoint` (2/8) | `waypoint` (3/8) | `waypoint` (4/8) | `waypoint` (5/8) | `waypoint` (6/8) | `waypoint` (7/8) | `waypoint` (8/8) |

**Notes**

- Goes with 0x4B1, which has the rules.

**Code**

- Sender: nav_can.py, aio_server.py send_navigation() (server 1.7.41)
- Receiver: BackupEFIS NavData.h (1.0.165)

### 0x4B1 NAV_COURSE

**The distance to the active waypoint, the course and how far off it**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS |
| Rate | 1 s (While a flight plan is flown; also when something in it changes) |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3.5 s without a message |

| Bytes | Field | Type | Unit | Description | Invalid marker |
|:-----:|-------|------|------|-------------|-------------|
| 0-1 | `distance` | uint16 | NM (raw × 0.1) |  | — |
| 2-3 | `course` | int16 | deg (raw × 0.1) | Of the leg, magnetic. 0x7FFF: there is no waypoint, and the other bytes are 0 | `0x7FFF` |
| 4-5 | `cross_track` | int16 | NM (raw × 0.01) | Off the course, positive: right of it | — |
| 6 | `cdi_scale` | uint8 | NM (raw × 0.05) | The full scale of the CDI, as the Pi's HSI has it | — |
| 7 | `to_from` | uint8 |  | 1: TO, 2: FROM | — |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `distance` (1/2) | `distance` (2/2) | `course` (1/2) | `course` (2/2) | `cross_track` (1/2) | `cross_track` (2/2) | `cdi_scale` | `to_from` |

**Notes**

- The Pi EFIS does all the sums; a round display only shows them. With the plan cleared, the position lost or the declination not known the Pi says "no waypoint" once and stops. A round display that hears that, or nothing for 3.5 s, goes back to a plain heading indicator (David, 2026-12-27).

**Code**

- Sender: nav_can.py, aio_server.py send_navigation() (server 1.7.41)
- Receiver: BackupEFIS NavData.h (1.0.165)

### 0x4B2 NAV_BEARING

**The bearing to the active waypoint**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Round backup EFIS |
| Rate | 1 s (While a flight plan is flown, between 0x4B0 and 0x4B1) |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3.5 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0-1 | `bearing` | int16 | deg (raw × 0.1) | From here straight to the waypoint, magnetic |
| 2-7 | `spare` | uint8 |  | 0 |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `bearing` (1/2) | `bearing` (2/2) | `spare` (1/6) | `spare` (2/6) | `spare` (3/6) | `spare` (4/6) | `spare` (5/6) | `spare` (6/6) |

**Notes**

- Goes with 0x4B1, which has the rules.

**Code**

- Sender: nav_can.py, aio_server.py send_navigation() (server 1.7.42)
- Receiver: BackupEFIS NavData.h (1.0.166)

### 0x700 EFIS_HEARTBEAT

**Pi EFIS heartbeat and view of the modules**

| | |
|---|---|
| Sent by | Pi EFIS |
| Received by | Backup display, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `module` | uint8 |  | Node number (0 EFIS, 1 IMU, 2 AIR, 3 GPS, 4 backup display). Always equals the ID minus 0x700 |
| 1 | `version_major` | uint8 |  | Firmware version |
| 2 | `version_minor` | uint8 |  | Firmware version |
| 3 | `version_patch` | uint8 |  | Firmware version |
| 4 | `state` | uint8 |  | 0 = starting, 1 = OK, 2 = degraded (a sensor is missing or invalid), 3 = failed (halted, not producing data) |
| 5 | `sensors` | uint8 |  | Bit mask of sensors that are present and giving valid data (1 = good). Bit meanings are per module, see the notes |
| 6-7 | `uptime` | uint16 | s | Seconds since the module started; stops at 65535 (18 h). A drop means the module restarted |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `module` | `version_major` | `version_minor` | `version_patch` | `state` | `sensors` | `uptime` (1/2) | `uptime` (2/2) |

**Notes**

- Decided 2026-10-17 (EFIS/docs/MODULE_STATUS_PLAN.md). Same layout as the module heartbeats (0x701 and the rules there), module number 0. Sent by a task in aio_server.py every second, so it stops if the EFIS software stops. The backup display (Sensors/Backup_Display) uses it to tell "the Pi is alive but a module is missing" from "the Pi is dead".
- Version bytes: the EFIS server's version. Uptime: seconds since the EFIS server started.
- Sensors mask for the EFIS: bit 0 the AIR module is seen healthy (heartbeat state 1 and arriving), bit 1 the IMU module, bit 2 the GPS module, bit 3 a display (browser) client is connected. Bits 4 to 7 are 0.
- State: 1 all three modules healthy, 2 a module is degraded, failed or missing, 3 no display page has been connected for 30 s.

**Code**

- Sender: aio_server.py send_efis_heartbeat (efis_heartbeat.py), EFIS server 1.6.1 onward
- Receiver: Backup_Display.ino

### 0x701 IMU_HEARTBEAT

**IMU / AHRS module heartbeat, version and health**

| | |
|---|---|
| Sent by | IMU / AHRS module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `module` | uint8 |  | Node number (0 EFIS, 1 IMU, 2 AIR, 3 GPS, 4 backup display). Always equals the ID minus 0x700 |
| 1 | `version_major` | uint8 |  | Firmware version |
| 2 | `version_minor` | uint8 |  | Firmware version |
| 3 | `version_patch` | uint8 |  | Firmware version |
| 4 | `state` | uint8 |  | 0 = starting, 1 = OK, 2 = degraded (a sensor is missing or invalid), 3 = failed (halted, not producing data) |
| 5 | `sensors` | uint8 |  | Bit mask of sensors that are present and giving valid data (1 = good). Bit meanings are per module, see the notes |
| 6-7 | `uptime` | uint16 | s | Seconds since the module started; stops at 65535 (18 h). A drop means the module restarted |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `module` | `version_major` | `version_minor` | `version_patch` | `state` | `sensors` | `uptime` (1/2) | `uptime` (2/2) |

**Notes**

- Heartbeat, same layout for every module. It is sent once as soon as the CAN bus is up (state 0 while starting, or 3 if start-up failed), then every second. Firmware: IMU_AHRS 1.0.15, AIR_Module 1.0.34, GPS_Module 1.0.8 (ModuleInfo library 1.3.0). The EFIS shows it on its Modules page (EFIS/module_status.py). The sensors mask follows the live health of each sensor, not just what was found at start-up. A sensor is invalid after a short run of bad samples (IMU and AIR pressure: 20 samples or 0.2 s, whichever comes first; AIR temperature: 2 s) and valid again after a few good ones. The status LED shows the same: green state 1, amber state 2, red state 3 (also red when CAN frames are not acknowledged).
- The EFIS records the time each heartbeat arrived, the version, the state and the sensors mask. A module is shown as missing when no heartbeat has arrived for 3 s (three missed). Which modules the EFIS expects is EFIS configuration.
- Sensors mask for the IMU: bit 0 ISM330DHCX (gyro and accelerometer), bit 1 LIS3MDL (magnetometer), bit 2 calibration loaded. State 2 (degraded) when the magnetometer is lost (the AHRS keeps running on gyro and accelerometer only) or calibration is missing. State 3 (failed) when the accelerometer/gyro is lost: there is no attitude. A missing magnetometer at start-up is no longer fatal; a missing ISM330DHCX still halts start-up with state 3, and from IMU_AHRS 1.0.27 the module asks for it once a second and restarts itself when it answers.
- The version bytes are the VERSION string of the sketch ("1.0.3" is 1, 0, 3). The same text is in the USB product string and the '?' report (ModuleInfo library).

**Code**

- Sender: IMU_AHRS.ino (sendHeartbeat), ModuleInfo library
- Receiver: aio_server.py process_heartbeat_message; Backup_Display.ino canHandleFrame; BackupEFIS InstrumentStatus.ino

### 0x702 AIR_HEARTBEAT

**AIR module heartbeat, version and health**

| | |
|---|---|
| Sent by | AIR module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `module` | uint8 |  | Node number (0 EFIS, 1 IMU, 2 AIR, 3 GPS, 4 backup display). Always equals the ID minus 0x700 |
| 1 | `version_major` | uint8 |  | Firmware version |
| 2 | `version_minor` | uint8 |  | Firmware version |
| 3 | `version_patch` | uint8 |  | Firmware version |
| 4 | `state` | uint8 |  | 0 = starting, 1 = OK, 2 = degraded (a sensor is missing or invalid), 3 = failed (halted, not producing data) |
| 5 | `sensors` | uint8 |  | Bit mask of sensors that are present and giving valid data (1 = good). Bit meanings are per module, see the notes |
| 6-7 | `uptime` | uint16 | s | Seconds since the module started; stops at 65535 (18 h). A drop means the module restarted |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `module` | `version_major` | `version_minor` | `version_patch` | `state` | `sensors` | `uptime` (1/2) | `uptime` (2/2) |

**Notes**

- See 0x701 for the layout and the rules.
- Sensors mask for the AIR module: bit 0 pitot MS4525DO, bit 1 AOA MS4525DO, bit 2 static pressure SSC, bit 3 outside air temperature (MAX31865 RTD). All four follow the live health of the sensor. State 0 lasts until each has given its first good readings, 2 s at most (AIR_Module 1.0.42). A sensor that is not found at start-up no longer stops the module: its bit is clear and the others keep working. An MS4525DO (pitot, AOA) that was missing at start-up stayed invalid until the next restart up to AIR_Module 1.0.40, because it was zeroed at start-up. From 1.0.41 its zero is kept in the module's flash, so it comes back when it answers. State 2 when any of bits 0 to 3 is clear; state 3 only when neither the pitot nor the static pressure works (or CAN did not start).
- From AIR_Module 1.0.41, bit 4 (pitot) and bit 5 (AOA) say that a new zero was taken at this start (or by the !Z command on USB). Clear means the zero saved in the flash is in use: the reading at the start was not steady or was more than 36 Pa (15 kt) from the saved zero, as after a restart in flight. They are not sensors and do not change the state. No receiver uses them yet.

**Code**

- Sender: AIR_Module.ino (sendHeartbeat), ModuleInfo library
- Receiver: aio_server.py process_heartbeat_message; Backup_Display.ino canHandleFrame; BackupEFIS InstrumentStatus.ino

### 0x703 GPS_HEARTBEAT

**GPS module heartbeat, version and health**

| | |
|---|---|
| Sent by | GPS module |
| Received by | Pi EFIS, Backup display, Round backup EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `module` | uint8 |  | Node number (0 EFIS, 1 IMU, 2 AIR, 3 GPS, 4 backup display). Always equals the ID minus 0x700 |
| 1 | `version_major` | uint8 |  | Firmware version |
| 2 | `version_minor` | uint8 |  | Firmware version |
| 3 | `version_patch` | uint8 |  | Firmware version |
| 4 | `state` | uint8 |  | 0 = starting, 1 = OK, 2 = degraded (a sensor is missing or invalid), 3 = failed (halted, not producing data) |
| 5 | `sensors` | uint8 |  | Bit mask of sensors that are present and giving valid data (1 = good). Bit meanings are per module, see the notes |
| 6-7 | `uptime` | uint16 | s | Seconds since the module started; stops at 65535 (18 h). A drop means the module restarted |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `module` | `version_major` | `version_minor` | `version_patch` | `state` | `sensors` | `uptime` (1/2) | `uptime` (2/2) |

**Notes**

- See 0x701 for the layout and the rules.
- Sensors mask for the GPS module: bit 0 NMEA data arriving from the GPS chip, bit 1 has a position fix. No fix is not a fault, so a missing fix does not change state; it stays 1 (OK) while NMEA is arriving. 0x65 carries the fix details. State 2 (degraded) when no valid NMEA has arrived for 5 s; the module then re-probes the GPS chip every 5 s. LED: blue no fix, yellow 2D, green 3D, amber silent.

**Code**

- Sender: GPS_Module.ino (sendHeartbeat), ModuleInfo library
- Receiver: aio_server.py process_heartbeat_message; Backup_Display.ino canHandleFrame; BackupEFIS InstrumentStatus.ino

### 0x704 BACKUP_HEARTBEAT

**Backup display heartbeat, version and health**

| | |
|---|---|
| Sent by | Backup display |
| Received by | Pi EFIS |
| Rate | 1 s |
| Data length | 8 bytes |
| Status | ✅ Active |
| Treated as lost after | 3 s without a message |

| Bytes | Field | Type | Unit | Description |
|:-----:|-------|------|------|-------------|
| 0 | `module` | uint8 |  | Node number (0 EFIS, 1 IMU, 2 AIR, 3 GPS, 4 backup display). Always equals the ID minus 0x700 |
| 1 | `version_major` | uint8 |  | Firmware version |
| 2 | `version_minor` | uint8 |  | Firmware version |
| 3 | `version_patch` | uint8 |  | Firmware version |
| 4 | `state` | uint8 |  | 0 = starting, 1 = OK, 2 = degraded (a sensor is missing or invalid), 3 = failed (halted, not producing data) |
| 5 | `sensors` | uint8 |  | Bit mask of sensors that are present and giving valid data (1 = good). Bit meanings are per module, see the notes |
| 6-7 | `uptime` | uint16 | s | Seconds since the module started; stops at 65535 (18 h). A drop means the module restarted |

**Byte layout**

| Byte | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|------|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| Field | `module` | `version_major` | `version_minor` | `version_patch` | `state` | `sensors` | `uptime` (1/2) | `uptime` (2/2) |

**Notes**

- Same layout as the module heartbeats (0x701 and the rules there), module number 4. Sent from Backup_Display 1.7.10 (2026-10-25), checked on the bus. The EFIS shows it on its Modules page.
- State: 0 until the second core has started, then 1, or 2 if the rotary encoder was not found. The display halts and restarts through the watchdog if the LCD is missing, so it never sends 3. Sensors mask: bit 0 LCD, bit 1 encoder.

**Code**

- Sender: Backup_Display.ino heartbeatService
- Receiver: aio_server.py process_heartbeat_message

## Nodes

| Node | Role | Code |
|------|------|------|
| AIR module | Airspeed, altitude, AOA, static and outside air temperature | `Sensors/AIR_Module/AIR_Module.ino` |
| IMU / AHRS module | Attitude, heading, acceleration | `Sensors/IMU_AHRS/IMU_AHRS.ino` |
| GPS module | Position, speed, track, time | `Sensors/GPS_Module/GPS_Module.ino` |
| Pi EFIS | Display computer (Raspberry Pi). Listens to everything, shares the QNH. | `EFIS/aio_server.py` |
| Backup display | Feather RP2040 with a 20x4 LCD and rotary encoder; shows the flight, GPS, engine and system pages from the bus alone, sets the QNH, and follows the speeds and engine settings of the other displays | `Sensors/Backup_Display/Backup_Display.ino` |
| Round backup EFIS | Up to four on the bus, each with its own DISPLAY NUMBER. ESP32-S3 with a round display (Qualia with a 2.1" one, Waveshare with a 2.8" one; GI 275 style attitude indicator); shows the flight and engine data from the bus, sets the QNH, and calibrates the IMU's compass | `ESP32-S3_EFIS/BackupEFIS/BackupEFIS.ino` |
| Future panel | Spare sender for the QNH ID 0x2C | — |
| CAN display feather | The old KS0108 display design, superseded by the backup display (kept for reference) | `Legacy/CAN_Display_v1/CAN_Feather/CAN_Feather.ino` |
| EMS module | Engine monitor (planned). Only a legacy CircuitPython version exists. | — |

## IDs named in code but unused

| ID | Name | Note |
|:--:|------|------|
| `0x038` | ENCODER | Named in the EFIS code (CAN_MSG_ID.ENCODER) but unused. The rotary encoder is read over I2C, not CAN. |
