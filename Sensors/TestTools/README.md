# Test tools for the sensor-module failure tests

Scratch scripts used on 2026-10-17 for `Sensors/FAILURE_DETECTION_PLAN.md`. They run **on the Pi**
(`scp Sensors/TestTools/* david@pi-efis.local:/tmp/`, then `ssh david@pi-efis.local`). They need `candump`
(can-utils) and `python3` there. The modules must be plugged into the Pi's USB (the `/dev/serial/by-id/*IMU*`,
`*AIR*`, `*GPS*` names are used).

| Script | What it does |
|---|---|
| `fi.sh IMU\|AIR\|GPS "!M"` | Send one fault-injection command to a module, wait 2 s, print its heartbeat state and mask. |
| `ftest.py "cmd@sec cmd@sec" total_sec` | IMU: send commands at the given times (e.g. `"!G@1 !g@4"`), record 701/48/49 into `/tmp/f.log`, print the `?` report lines. Then run `an.py` to see heartbeat state/mask and attitude over time. |
| `atest.py "cmd@sec ..." total_sec` | Same for the AIR module: records 702/28/2A/2B into `/tmp/a.log`, prints the report and a timeline of heartbeat, airspeed/altitude/VSI and OAT. |
| `gtest.py "cmd@sec ..." total_sec` | Same for the GPS module: 703/63/64/65, `/tmp/g.log`. |
| `an.py` | Prints the timeline for the IMU capture in `/tmp/f.log`. |

Fault commands (start with `!`, capital = on, lower case = off):
IMU `!G/!g` accel-gyro, `!M/!m` magnetometer, `!z` reset ISM330DHCX, `!x` reset LIS3MDL;
AIR `!P/!p` pitot, `!A/!a` AOA, `!S/!s` static, `!O/!o` OAT; GPS `!N/!n` silence the GPS;
all three `!h` hang the main loop on purpose (the watchdog should restart the module within about 3 s).

Lessons built into them: set the tty to `raw -echo hupcl` first (with echo on, the Pi feeds the module's own report back
to it as commands), and keep the port open while sending (open, write, close can lose the byte).

## ahrs_sim

Runs on the Mac. Flies a simulated aircraft and compares the attitude filter in IMU_AHRS 1.0.19 (OLD) and
`Libraries/AttitudeFilter` (NEW) with the truth, next to the method of FlyONSPEED's OnSpeed-Gen2 (FOS: airspeed
correction in front of a Madgwick filter, horizon only). `./ahrs_sim/run.sh` runs every test; `./ahrs_sim/run.sh 48` runs
NEW and FOS with 48 noise patterns. The field (53 uT, 69.5 degrees down) and the sensor errors are assumed, not measured.
The last tests are sensor dropouts, handled as IMU_AHRS does (from 1.0.26): no accelerometer and gyro for 0.5 to 3 s, and
a compass that returns after two minutes. Each line ends with how long no attitude was sent, or the heading error after
the compass is back. `./ahrs_sim/run.sh before` runs them as the module handled them up to 1.0.25.

## ahrs_replay

Runs on the Mac. Runs the attitude filters on a real recording: a CAN log from the round backup EFIS (BackupEFIS with
`CAN_LOGGER`, `/LOGS/LOGnnnn.TXT` on the Waveshare's card) with an IMU sending its extra data (`RAW_DATA` builds up to IMU_AHRS 1.0.24, asked for with 0x24 since).

    ./ahrs_replay/run.sh /Volumes/<card>/LOGS/LOG0001.TXT 60-85=25 150-175=25

The optional `start-end=km/h` gives the new filter a speed for those seconds of the recording, when neither the AIR nor the GPS
module was on the bus. It prints lost samples, whether the old filter run here (OLD) follows what the module sent (REC), and
how OLD and `Libraries/AttitudeFilter` (NEW) settle each time the IMU was left still. Everything goes to
`ahrs_replay/build/replay.csv`. Below `AttitudeFilter::MIN_SPEED` (4 m/s, 14 km/h) the speed is not used in turns.
Bank is shown as sent in 0x48: left wing down is positive (AttitudeFilter itself has right wing down positive).
