# CAN messages: quick reference

> **Generated file. Do not edit.** Edit `Protocol/can_messages.yaml` and run `Protocol/.venv/bin/python Protocol/generate_can_docs.py`.

Version 0.5.2. 250 kbit/s, standard 11-bit IDs, numbers low byte first. The full description of each message is in `Protocol/CAN_PROTOCOL.md`, the engine unit's messages (MGL RDAC) are in `Protocol/MGL_CAN_PROTOCOL.md`, and the ID map and bus load are in `Protocol/CAN_BUS_MAP.md`.

The old lists (the Numbers spreadsheets and `CAN Messages.txt`) are in the `Superseded` folder, kept as history. They are not up to date.

A field that cannot be trusted is sent as the largest value of its type (0x7FFF, or 0x7FFFFFFF for 32 bits), where `CAN_PROTOCOL.md` lists an invalid marker for it.

## In use

| ID | Message | From | To | Every | Contents |
|:--:|---------|------|----|-------|----------|
| `0x028` | Airspeed, altitude and vertical speed | AIR module | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS | 100 ms | `airspeed` bytes 0-1, int16, kt<br/>`altitude` bytes 2-5, int32, ft<br/>`vertical_speed` bytes 6-7, int16, ft/min |
| `0x029` | Angle of attack | AIR module | — | 200 ms | `aoa` bytes 0-1, int16, deg |
| `0x02A` | Outside air temperature and true airspeed | AIR module | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS | 200 ms | `oat` bytes 0-1, int16, degC (raw × 0.1)<br/>`humidity` byte 2, uint8, %<br/>`true_airspeed` bytes 3-4, int16, kt (raw × 0.1) |
| `0x02B` | Raw static and pitot pressure | AIR module | Pi EFIS, Backup display, Round backup EFIS | 200 ms | `static_pressure` bytes 0-1, int16, hPa (raw × 0.1)<br/>`sensor_temperature` byte 2, int8, degC<br/>`differential_pressure` bytes 3-4, int16, Pa<br/>`qnh_in_use` bytes 5-6, int16, inHg (raw × 0.01)<br/>`flags` byte 7, uint8 |
| `0x02D` | Altimeter setting from the backup display | Backup display | AIR module, Pi EFIS, Round backup EFIS | 1 s | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x02E` | Altimeter setting from the Pi EFIS | Pi EFIS | AIR module, Backup display, Round backup EFIS | 1 s | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x02F` | Altimeter setting from round display 1 | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | Same rules as 0x2E | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x030` | Altimeter setting from round display 2 | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | Same rules as 0x2E | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x031` | Altimeter setting from round display 3 | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | Same rules as 0x2E | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x032` | Altimeter setting from round display 4 | Round backup EFIS | AIR module, Pi EFIS, Backup display, Round backup EFIS | Same rules as 0x2E | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x048` | Heading, pitch, roll and turn rate | IMU / AHRS module | Pi EFIS, Backup display, Round backup EFIS | 100 ms | `heading` bytes 0-1, int16, deg (raw × 0.1)<br/>`pitch` bytes 2-3, int16, deg (raw × 0.1)<br/>`roll` bytes 4-5, int16, deg (raw × 0.1)<br/>`turn_rate` bytes 6-7, int16, deg/s (raw × 0.1) |
| `0x049` | Acceleration | IMU / AHRS module | Pi EFIS, Backup display, Round backup EFIS | 100 ms | `accel_x` bytes 0-1, int16, m/s2 (raw × 0.01)<br/>`accel_y` bytes 2-3, int16, m/s2 (raw × 0.01)<br/>`accel_z` bytes 4-5, int16, m/s2 (raw × 0.01)<br/>`calibration` bytes 6-7, int16 |
| `0x063` | GPS position | GPS module | Pi EFIS, Backup display | 1 s | `latitude` bytes 0-3, int32, deg (raw × 1e-06)<br/>`longitude` bytes 4-7, int32, deg (raw × 1e-06) |
| `0x064` | GPS ground speed, altitude and track | GPS module | Pi EFIS, Backup display, IMU / AHRS module, Round backup EFIS | 1 s | `ground_speed` bytes 0-1, int16, kt<br/>`altitude` bytes 2-3, int16, ft<br/>`true_track` bytes 4-5, int16, deg<br/>`mag_track` bytes 6-7, int16, deg |
| `0x065` | GPS fix status | GPS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | `fix_quality` byte 0, uint8<br/>`fix_type` byte 1, uint8<br/>`satellites` byte 2, uint8, count<br/>`declination` byte 3, int8, deg<br/>`hdop` bytes 4-5, int16, raw × 0.01<br/>`vdop` bytes 6-7, int16, raw × 0.01 |
| `0x066` | UTC date and time | GPS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | `year` byte 0, uint8, years since 2000<br/>`month` byte 1, uint8, month<br/>`day` byte 2, uint8, day<br/>`hour` byte 3, uint8, h<br/>`minute` byte 4, uint8, min<br/>`second` byte 5, uint8, s |
| `0x460` | Airspeed limits from the Pi EFIS (the speed tape's colours) | Pi EFIS | Backup display | 10 s | `vso` byte 0, uint8, kt<br/>`vs1` byte 1, uint8, kt<br/>`vfe` byte 2, uint8, kt<br/>`vno` byte 3, uint8, kt<br/>`vne` byte 4, uint8, kt |
| `0x461` | V-speeds from the Pi EFIS (the speed tape's tags) | Pi EFIS | Backup display | 10 s | `vr` byte 0, uint8, kt<br/>`vx` byte 1, uint8, kt<br/>`vy` byte 2, uint8, kt<br/>`vg` byte 3, uint8, kt |
| `0x462` | The Pi EFIS asks for the displays' copies of the speeds | Pi EFIS | Backup display | 5 s | `wanted` byte 0, uint8 |
| `0x466` | The backup display's copy of the airspeed limits | Backup display | Pi EFIS | Only in answer to 0x462 | `vso` byte 0, uint8, kt<br/>`vs1` byte 1, uint8, kt<br/>`vfe` byte 2, uint8, kt<br/>`vno` byte 3, uint8, kt<br/>`vne` byte 4, uint8, kt |
| `0x467` | The backup display's copy of the V-speeds | Backup display | Pi EFIS | Only in answer to 0x462 | `vr` byte 0, uint8, kt<br/>`vx` byte 1, uint8, kt<br/>`vy` byte 2, uint8, kt<br/>`vg` byte 3, uint8, kt |
| `0x482` | The Pi EFIS's copy of the shared settings, in short | Pi EFIS | Round backup EFIS | 1 s | `group` byte 0, uint8<br/>`version` bytes 1-2, uint16<br/>`base` bytes 3-4, uint16<br/>`checksum` bytes 5-6, uint16<br/>`flags` byte 7, uint8 |
| `0x483` | Round display 1's copy of the shared settings, in short | Round backup EFIS | Pi EFIS, Round backup EFIS | 1 s | `group` byte 0, uint8<br/>`version` bytes 1-2, uint16<br/>`base` bytes 3-4, uint16<br/>`checksum` bytes 5-6, uint16<br/>`flags` byte 7, uint8 |
| `0x484` | Round display 2's copy of the shared settings, in short | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x483 | `group` byte 0, uint8<br/>`version` bytes 1-2, uint16<br/>`base` bytes 3-4, uint16<br/>`checksum` bytes 5-6, uint16<br/>`flags` byte 7, uint8 |
| `0x485` | Round display 3's copy of the shared settings, in short | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x483 | `group` byte 0, uint8<br/>`version` bytes 1-2, uint16<br/>`base` bytes 3-4, uint16<br/>`checksum` bytes 5-6, uint16<br/>`flags` byte 7, uint8 |
| `0x486` | Round display 4's copy of the shared settings, in short | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x483 | `group` byte 0, uint8<br/>`version` bytes 1-2, uint16<br/>`base` bytes 3-4, uint16<br/>`checksum` bytes 5-6, uint16<br/>`flags` byte 7, uint8 |
| `0x48A` | A group of shared settings from the Pi EFIS | Pi EFIS | Round backup EFIS | Only when asked (0x493) | `group` byte 0, uint8<br/>`piece` byte 1, uint8<br/>`content` bytes 2-7, bytes |
| `0x48B` | A group of shared settings from round display 1 | Round backup EFIS | Pi EFIS, Round backup EFIS | Only when asked (0x492) | `group` byte 0, uint8<br/>`piece` byte 1, uint8<br/>`content` bytes 2-7, bytes |
| `0x48C` | A group of shared settings from round display 2 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x48B | `group` byte 0, uint8<br/>`piece` byte 1, uint8<br/>`content` bytes 2-7, bytes |
| `0x48D` | A group of shared settings from round display 3 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x48B | `group` byte 0, uint8<br/>`piece` byte 1, uint8<br/>`content` bytes 2-7, bytes |
| `0x48E` | A group of shared settings from round display 4 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x48B | `group` byte 0, uint8<br/>`piece` byte 1, uint8<br/>`content` bytes 2-7, bytes |
| `0x492` | The Pi EFIS asks a display for its shared settings | Pi EFIS | Round backup EFIS | When its own are older or missing: up to 3 times, 0.5 s apart | `wanted` bytes 0-1, uint16<br/>`device` byte 2, uint8<br/>`taking` byte 3, uint8<br/>`version` bytes 4-5, uint16 |
| `0x493` | Round display 1 asks a display for its shared settings | Round backup EFIS | Pi EFIS, Round backup EFIS | When its own are older or missing: up to 3 times, 0.5 s apart | `wanted` bytes 0-1, uint16<br/>`device` byte 2, uint8<br/>`taking` byte 3, uint8<br/>`version` bytes 4-5, uint16 |
| `0x494` | Round display 2 asks a display for its shared settings | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x493 | `wanted` bytes 0-1, uint16<br/>`device` byte 2, uint8<br/>`taking` byte 3, uint8<br/>`version` bytes 4-5, uint16 |
| `0x495` | Round display 3 asks a display for its shared settings | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x493 | `wanted` bytes 0-1, uint16<br/>`device` byte 2, uint8<br/>`taking` byte 3, uint8<br/>`version` bytes 4-5, uint16 |
| `0x496` | Round display 4 asks a display for its shared settings | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x493 | `wanted` bytes 0-1, uint16<br/>`device` byte 2, uint8<br/>`taking` byte 3, uint8<br/>`version` bytes 4-5, uint16 |
| `0x49A` | The pitch offset, altitude bug and heading bug from the Pi EFIS | Pi EFIS | Round backup EFIS | At once when one is changed (at most one a 20 ms), and after 1040 ms with no frame of 0x498 to 0x49F | `set` byte 0, uint8<br/>`changed` byte 1, uint8<br/>`pitch_offset` byte 2, int8, deg (raw × 0.1)<br/>`pitch_change` byte 3, uint8<br/>`altitude_bug` bytes 4-5, int16, ft<br/>`heading_bug` bytes 6-7, int16, deg |
| `0x49B` | The pitch offset, altitude bug and heading bug from round display 1 | Round backup EFIS | Pi EFIS, Round backup EFIS | At once when one is changed (at most one a 20 ms), and after 1060 ms with no frame of 0x498 to 0x49F | `set` byte 0, uint8<br/>`changed` byte 1, uint8<br/>`pitch_offset` byte 2, int8, deg (raw × 0.1)<br/>`pitch_change` byte 3, uint8<br/>`altitude_bug` bytes 4-5, int16, ft<br/>`heading_bug` bytes 6-7, int16, deg |
| `0x49C` | The pitch offset, altitude bug and heading bug from round display 2 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x49B | `set` byte 0, uint8<br/>`changed` byte 1, uint8<br/>`pitch_offset` byte 2, int8, deg (raw × 0.1)<br/>`pitch_change` byte 3, uint8<br/>`altitude_bug` bytes 4-5, int16, ft<br/>`heading_bug` bytes 6-7, int16, deg |
| `0x49D` | The pitch offset, altitude bug and heading bug from round display 3 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x49B | `set` byte 0, uint8<br/>`changed` byte 1, uint8<br/>`pitch_offset` byte 2, int8, deg (raw × 0.1)<br/>`pitch_change` byte 3, uint8<br/>`altitude_bug` bytes 4-5, int16, ft<br/>`heading_bug` bytes 6-7, int16, deg |
| `0x49E` | The pitch offset, altitude bug and heading bug from round display 4 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x49B | `set` byte 0, uint8<br/>`changed` byte 1, uint8<br/>`pitch_offset` byte 2, int8, deg (raw × 0.1)<br/>`pitch_change` byte 3, uint8<br/>`altitude_bug` bytes 4-5, int16, ft<br/>`heading_bug` bytes 6-7, int16, deg |
| `0x4A2` | The engine hours, oil change and flight time from the Pi EFIS | Pi EFIS | Round backup EFIS | 10 s | `engine_time` bytes 0-2, uint24, min<br/>`set_number` byte 3, uint8<br/>`oil_changed_at` bytes 4-5, uint16, h (raw × 0.1)<br/>`flight_time` bytes 6-7, uint16, s |
| `0x4A3` | The engine hours, oil change and flight time from round display 1 | Round backup EFIS | Pi EFIS, Round backup EFIS | 10 s | `engine_time` bytes 0-2, uint24, min<br/>`set_number` byte 3, uint8<br/>`oil_changed_at` bytes 4-5, uint16, h (raw × 0.1)<br/>`flight_time` bytes 6-7, uint16, s |
| `0x4A4` | The engine hours, oil change and flight time from round display 2 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x4A3 | `engine_time` bytes 0-2, uint24, min<br/>`set_number` byte 3, uint8<br/>`oil_changed_at` bytes 4-5, uint16, h (raw × 0.1)<br/>`flight_time` bytes 6-7, uint16, s |
| `0x4A5` | The engine hours, oil change and flight time from round display 3 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x4A3 | `engine_time` bytes 0-2, uint24, min<br/>`set_number` byte 3, uint8<br/>`oil_changed_at` bytes 4-5, uint16, h (raw × 0.1)<br/>`flight_time` bytes 6-7, uint16, s |
| `0x4A6` | The engine hours, oil change and flight time from round display 4 | Round backup EFIS | Pi EFIS, Round backup EFIS | As 0x4A3 | `engine_time` bytes 0-2, uint24, min<br/>`set_number` byte 3, uint8<br/>`oil_changed_at` bytes 4-5, uint16, h (raw × 0.1)<br/>`flight_time` bytes 6-7, uint16, s |
| `0x700` | Pi EFIS heartbeat and view of the modules | Pi EFIS | Backup display, Round backup EFIS | 1 s | `module` byte 0, uint8<br/>`version_major` byte 1, uint8<br/>`version_minor` byte 2, uint8<br/>`version_patch` byte 3, uint8<br/>`state` byte 4, uint8<br/>`sensors` byte 5, uint8<br/>`uptime` bytes 6-7, uint16, s |
| `0x701` | IMU / AHRS module heartbeat, version and health | IMU / AHRS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | `module` byte 0, uint8<br/>`version_major` byte 1, uint8<br/>`version_minor` byte 2, uint8<br/>`version_patch` byte 3, uint8<br/>`state` byte 4, uint8<br/>`sensors` byte 5, uint8<br/>`uptime` bytes 6-7, uint16, s |
| `0x702` | AIR module heartbeat, version and health | AIR module | Pi EFIS, Backup display, Round backup EFIS | 1 s | `module` byte 0, uint8<br/>`version_major` byte 1, uint8<br/>`version_minor` byte 2, uint8<br/>`version_patch` byte 3, uint8<br/>`state` byte 4, uint8<br/>`sensors` byte 5, uint8<br/>`uptime` bytes 6-7, uint16, s |
| `0x703` | GPS module heartbeat, version and health | GPS module | Pi EFIS, Backup display, Round backup EFIS | 1 s | `module` byte 0, uint8<br/>`version_major` byte 1, uint8<br/>`version_minor` byte 2, uint8<br/>`version_patch` byte 3, uint8<br/>`state` byte 4, uint8<br/>`sensors` byte 5, uint8<br/>`uptime` bytes 6-7, uint16, s |
| `0x704` | Backup display heartbeat, version and health | Backup display | Pi EFIS | 1 s | `module` byte 0, uint8<br/>`version_major` byte 1, uint8<br/>`version_minor` byte 2, uint8<br/>`version_patch` byte 3, uint8<br/>`state` byte 4, uint8<br/>`sensors` byte 5, uint8<br/>`uptime` bytes 6-7, uint16, s |

## Only while a display asks for it (0x24)

| ID | Message | From | To | Every | Contents |
|:--:|---------|------|----|-------|----------|
| `0x024` | Compass calibration to the IMU, and asking for its extra data | Round backup EFIS | IMU / AHRS module | — | `command` byte 0, uint8<br/>`index` byte 1, uint8<br/>`key` bytes 2-3, uint16<br/>`part` bytes 4-7, bytes |
| `0x084` | Gyro readings | IMU / AHRS module | Round backup EFIS | 10 ms | `gyro_x` bytes 0-1, int16, deg/s (raw × 0.01)<br/>`gyro_y` bytes 2-3, int16, deg/s (raw × 0.01)<br/>`gyro_z` bytes 4-5, int16, deg/s (raw × 0.01)<br/>`sample_time` bytes 6-7, uint16, s (raw × 6.4e-05) |
| `0x085` | Accelerometer readings | IMU / AHRS module | Round backup EFIS | 10 ms | `accel_x` bytes 0-1, int16, m/s2 (raw × 0.002)<br/>`accel_y` bytes 2-3, int16, m/s2 (raw × 0.002)<br/>`accel_z` bytes 4-5, int16, m/s2 (raw × 0.002)<br/>`sample_number` bytes 6-7, uint16 |
| `0x086` | Magnetometer readings | IMU / AHRS module | Round backup EFIS | 50 ms | `mag_x` bytes 0-1, int16, uT (raw × 0.01)<br/>`mag_y` bytes 2-3, int16, uT (raw × 0.01)<br/>`mag_z` bytes 4-5, int16, uT (raw × 0.01)<br/>`sample_number` bytes 6-7, uint16 |
| `0x087` | Magnetometer readings without calibration | IMU / AHRS module | Round backup EFIS | 50 ms | `mag_x` bytes 0-1, int16, uT (raw × 0.01)<br/>`mag_y` bytes 2-3, int16, uT (raw × 0.01)<br/>`mag_z` bytes 4-5, int16, uT (raw × 0.01)<br/>`sample_number` bytes 6-7, uint16 |
| `0x088` | Compass calibration in use, and answers to 0x24 | IMU / AHRS module | Round backup EFIS | 1 s | `command` byte 0, uint8<br/>`result` byte 1, uint8<br/>`in_use` byte 2, uint8<br/>`stored` byte 3, uint8<br/>`crc` bytes 4-5, uint16<br/>`sending` byte 6, uint8 |

## Planned or reserved, not sent

| ID | Message | From | To | Every | Contents |
|:--:|---------|------|----|-------|----------|
| `0x023` | AHRS control command | Pi EFIS | IMU / AHRS module | — | `calibration` byte 0, uint8 |
| `0x02C` | Altimeter setting (spare sender ID for a future panel) | Future panel | AIR module, Pi EFIS, Backup display, Round backup EFIS | Same rules as 0x2E. Nothing sends it yet | `qnh_hpa` bytes 0-1, int16, hPa<br/>`qnh_inhg` bytes 2-3, int16, inHg (raw × 0.0025) |
| `0x051` | Oil pressure and temperature | EMS module | — | — | `oil_pressure_kpa` bytes 0-1, int16, kPa (raw × 0.1)<br/>`oil_temp_c` bytes 2-3, int16, degC (raw × 0.1)<br/>`oil_pressure_psi` bytes 4-5, int16, psi (raw × 0.1)<br/>`oil_temp_f` bytes 6-7, int16, degF (raw × 0.1) |
| `0x052` | EGT and CHT, cylinders 1 and 2 | EMS module | — | — | `egt_1` bytes 0-1, int16, degF<br/>`egt_2` bytes 2-3, int16, degF<br/>`cht_1` bytes 4-5, int16, degF<br/>`cht_2` bytes 6-7, int16, degF |
| `0x053` | EGT and CHT, cylinders 3 and 4 | EMS module | — | — | `egt_3` bytes 0-1, int16, degF<br/>`egt_4` bytes 2-3, int16, degF<br/>`cht_3` bytes 4-5, int16, degF<br/>`cht_4` bytes 6-7, int16, degF |
| `0x081` | Magnetometer X | IMU / AHRS module | Pi EFIS | — | `mag_x` bytes 0-3, float32 |
| `0x082` | Magnetometer Y | IMU / AHRS module | Pi EFIS | — | `mag_y` bytes 0-3, float32 |
| `0x083` | Magnetometer Z | IMU / AHRS module | Pi EFIS | — | `mag_z` bytes 0-3, float32 |
