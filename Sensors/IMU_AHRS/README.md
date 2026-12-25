# IMU AHRS Arduino Project

This project implements an Attitude and Heading Reference System (AHRS) using an Adafruit Feather RP2040 with ISM330DHCX and LIS3MDL sensors.

## Hardware Setup

- **Board**: Adafruit Feather RP2040
- **IMU**: Adafruit ISM330DHCX + LIS3MDL FeatherWing
- **CAN Bus**: Adafruit CAN Bus FeatherWing
- **Storage**: Adafruit 24LC32 I2C EEPROM

## Development Environment Setup

### Prerequisites

1. **Arduino CLI**: Install via Homebrew
   ```bash
   brew install arduino-cli
   ```

2. **Required Arduino Cores**:
   ```bash
   arduino-cli core install rp2040:rp2040
   arduino-cli core install adafruit:avr
   arduino-cli core install adafruit:samd
   ```

3. **Required Libraries** (install via Arduino IDE or arduino-cli):
   - Adafruit ISM330DHCX
   - Adafruit LSM6DS
   - Adafruit LIS3MDL
   - Adafruit MCP2515
   - Adafruit EEPROM I2C
   - Adafruit AHRS
   - Adafruit Sensor Calibration

### Cursor/VS Code Configuration

The project includes the following configuration files in `.vscode/`:

- **`c_cpp_properties.json`**: Configured with proper include paths for Arduino libraries and RP2040 core
- **`arduino.json`**: Board configuration for Adafruit Feather RP2040
- **`tasks.json`**: Build tasks for verify, upload, and monitor
- **`launch.json`**: Debug configuration

### Using Cursor for Arduino Development

1. **Build/Verify**: Press `Cmd+Shift+P` and run "Tasks: Run Task" → "Arduino: Verify"
2. **Upload**: Press `Cmd+Shift+P` and run "Tasks: Run Task" → "Arduino: Upload"
3. **Monitor**: Press `Cmd+Shift+P` and run "Tasks: Run Task" → "Arduino: Monitor"

### Command Line Usage

```bash
# Verify/Compile
arduino-cli compile --fqbn rp2040:rp2040:adafruit_feather --output-dir ../build .

# Upload
arduino-cli upload --fqbn rp2040:rp2040:adafruit_feather --port /dev/tty.usbmodem101 .

# Monitor
arduino-cli monitor --port /dev/tty.usbmodem101 --config baudrate=115200
```

## Features

- **Sensor Fusion**: our `AttitudeFilter` (from 1.0.22). It takes the turning force out of the accelerometer, using the
  airspeed (0x28) from 20 kt up, else the GPS ground speed (0x64). Without a speed the gyro carries a turn alone.
  `-DOLD_FILTER` builds the Adafruit NXP filter used before (the version then ends in `-OLD`); it shows a false bank in turns.
- **Sensor dropouts** (from 1.0.26): after the accelerometer and gyro have been lost for up to about 1.2 s, the filter carries
  the attitude through the gap and lets the accelerometer correct it quickly; after longer it starts over. No attitude is
  sent (invalid markers, state STARTING) until the filter says the horizon has settled, about 2 s. When the magnetometer
  returns, the heading is set from it in one step. Tested in `TestTools/ahrs_sim`
- **CAN Bus Communication**: Sends attitude and acceleration data via CAN bus
- **Compass calibration**: made on the round display and stored in the EEPROM in one of two slots, with its date, fit and number.
  A new one goes in the slot that is not in use, so the one before it is always there to go back to. The MotionCal
  calibration was copied to slot 1 by 1.0.25; running MotionCal again changes nothing in the slots
  (`Sensors/Libraries/CompassStore`)
- **Real-time Processing**: 100Hz update rate for sensor fusion

## CAN Bus Messages

The byte layouts are in `Protocol/CAN_PROTOCOL.md` (quick reference: `CAN Reference/Can Docs.md`).

Sent:
- **0x48**, 10 a second: heading, pitch, roll and turn rate (degrees × 10)
- **0x49**, 10 a second: acceleration X, Y, Z (m/s² × 100)
- **0x701**, every second: heartbeat (version, state, sensors, uptime)

Received:
- **0x28** airspeed and **0x64** GPS ground speed, for the attitude filter

- **0x24**, from the round display: compass calibrations, and asking for the extra data. Calibrations are refused above 30 kt

Extra, only while a display keeps asking for it (once a second; it stops 3 s after the last time):
- compass group: **0x86** magnetometer as used and **0x87** without calibration, 20 a second; **0x88** which calibration is in
  use and what is in the slots, every second
- motion group: **0x84** gyro and **0x85** accelerometer, 100 a second

0x81 to 0x83 (magnetometer) and 0x23 are named in the code but never sent or read.

## Troubleshooting

### Include Path Errors
If you see include path errors in Cursor:
1. Ensure all required libraries are installed
2. Check that the paths in `c_cpp_properties.json` are correct for your system
3. Restart Cursor after making configuration changes

### Compilation Issues
- Verify the board is correctly set to "Adafruit Feather RP2040"
- Check that all required libraries are installed
- Ensure the correct port is specified in `arduino.json`

### Upload Issues
- Make sure the board is connected and the correct port is specified
- Try pressing the BOOTSEL button on the RP2040 if upload fails
- Check that no other application is using the serial port 