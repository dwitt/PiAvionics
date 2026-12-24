# Rotary encoder (knob) notes

VERSION 1.0.0, 2026-12-24

What we know about the Adafruit knob boards: how they lock up, what the software does about it, and what it would take to program them.

**Status:** nothing on the knob boards has been changed. The Pi's server handles a bad knob better since 1.7.26. Patching the knob firmware is undecided.

## 1. The hardware

| Item | Value |
|---|---|
| Board | Adafruit 4991, I2C QT rotary encoder, 1 inch square |
| Chip | ATSAMD09D14A, 48 MHz Cortex-M0+, 16 KB flash, 4 KB RAM (both Pi knobs answered with ID 0x55, which is the SAMD09) |
| Firmware | Adafruit "seesaw", dated 3 May 2021 (version 0x137F2AA3), read from the Pi knobs |
| Firmware source | [github.com/adafruit/seesaw](https://github.com/adafruit/seesaw), `boards/encoder`. Not `Adafruit_seesawPeripheral`, which is for a different chip (ATtiny) |
| Regulator | AP2112K-3.3 on the board, fed from VIN |
| Push button | seesaw pin 24 |

Where they are used:

| Knob | Address | Connected to |
|---|---|---|
| QNH knob (top) | 0x36 | Pi I2C bus 1 |
| Lower knob | 0x37 | Pi I2C bus 1 |
| Round display knob | 0x36 | the round display's own I2C bus |

The Pi's bus 1 is software I2C on GPIO 2 (SDA) and GPIO 3 (SCL), set in `/boot/firmware/config.txt`:

`dtoverlay=i2c-gpio,bus=1,i2c_gpio_sda=2,i2c_gpio_scl=3,i2c_gpio_delay_us=2`

Do not change the bus speed to try to fix a knob. The Pi 4's hardware I2C does not handle this chip's clock stretching properly, and slowing it to 50 kHz on 2026-11-15 made things worse. That is why the bus is software I2C.

## 2. What happened

- **2026-12-06:** the knob (there was one then) stopped answering while the server was running, with no restart involved. It did not come back until the Pi was shut down and started again about 10 hours later. The board was loose on the bench and may have been touched.
- **2026-12-24:** the server had started normally 11 times that day. At 13:47 the lower knob answered with ID 0xFF on three starts in a row, and each time the server stopped with an error. Then the lower knob disappeared, and by 13:48:55 both had. Both I2C wires were being held low. Unplugging the Pi's power brought both knobs back.

One stuck knob takes out both, because they share the two wires.

## 3. Why they may lock up

**Which step failed is not proven.** This comes from reading the firmware source and the chip's datasheet.

### Likely cause: a known chip fault

The [SAMD09 datasheet](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-42414-SAM-D09_Datasheet.pdf) (42414G, page 699) lists errata 13574 under chip Revision B: writing the I2C register CTRLB inside the address-match or data-ready interrupt "can cause the state machine to reset".

- The seesaw firmware does this for every address and every byte it receives (`SERCOM1_Handler` in `source/I2CSlave.cpp`, and the `prepare...` functions in `bsp/bsp_sercom.cpp`).
- It does not have the published workaround. [Microchip's own driver](https://github.com/osmocom/atmel-asf-projects/blob/master/sam0/drivers/sercom/i2c/i2c_slave.h) does, and names the SAMD09.
- We read each knob many times a second, so a rare fault has many chances to happen.
- We do not know the revision of our chips. Section 6 shows how to read it.

### Why it stays stuck

- **The clock time-out is off.** The chip can let go of a clock wire held low for 25 to 35 ms (CTRLA bit 30). The firmware never turns this on.
- **There is no watchdog.** An internal fault ends in an endless loop, and nothing restarts the chip.
- **The "reset" command is not a chip reset.** It stops the firmware's tasks and starts them again. If one does not confirm, it waits forever, and ignores further resets.
- **0xFF means "nothing to send".** The firmware sends it when it has no reply ready, which fits the wrong ID on 2026-12-24.

### Other possible causes

- A power glitch or a disturbance on the wires. The firmware has no brown-out setup of its own, and would stay stuck for the same reasons.
- Something in the firmware we have not found.

### Similar reports

- [seesaw issue 60](https://github.com/adafruit/seesaw/issues/60): a 4991 returning 65535, no fix posted
- [seesaw issue 69](https://github.com/adafruit/seesaw/issues/69): the version must be read twice

## 4. What the software does now

**Pi server 1.7.26 and later** (`open_seesaw()` in `EFIS/aio_server.py`):
- connects without sending the reset
- asks up to 5 times if the ID is wrong, then resets once and tries again
- starts no new try after about 3 seconds, and carries on without that knob
- reads each knob in its own thread, so a stuck knob cannot stop the flight data

Tested with a simulated bad knob, and with five server restarts on the real knobs. It has not been tried on a real knob that is locked up.

**Round displays** (`BackupEFIS` and `Backup_Display`): the Adafruit library still sends the reset at each start. No lockup has been traced to that. Passing `reset = false` to `begin()` would avoid it.

None of this stops a knob from locking up while it is running.

### If the knobs stop working

1. On the Pi, look at the two wires:

   ```bash
   pinctrl lev 2,3
   ```

   `1 1` is normal. A `0` that stays there means a wire is being held low.
2. Look for "Knob not answering" in `/var/log/piefis.log`.
3. Unplug the Pi's power for about 10 seconds. A reboot may not be enough, because the knobs can stay powered through it.

## 5. Options

| Option | What it fixes | What it takes |
|---|---|---|
| A. Leave it | The server no longer stops, but a stuck knob needs a power cycle | Nothing |
| B. Pi-controlled knob power | Any lockup, whatever the cause. The Pi would switch the knobs off and on by itself | A transistor or load switch and one GPIO, best done in the bezel redesign, plus server code. The I2C pull-ups must lose power too, or the chip can stay half powered through them |
| C. Patched firmware | The known chip fault, and recovery from most hangs | Section 6, on each board |
| D. A different knob board | Avoids this firmware | Choosing and testing another board, and new code |

For the aircraft, B and C together cover the most. B matters more, because it does not depend on having found the right cause.

The patch for C would:
1. use Microchip's workaround in the I2C interrupt
2. turn on the clock time-out
3. add a watchdog that restarts the chip if the firmware stops

There are about 1,290 bytes of flash free (the unmodified build is 14,836 of 16,128), so it should fit. It has not been written.

## 6. What it takes to program a board

**Not tried yet.** The commands were checked against the OpenOCD on the Mac, but not on a board.

### Parts

- A spare Adafruit 4991 to practise on, so the two working knobs are not at risk
- An SWD programmer. Any of these should work: a Raspberry Pi Debug Probe, a Pico set up as a debug probe, or a J-Link
- 3.3 V to power the knob board. The Debug Probe does not supply it, but a Feather's 3V pin can
- Thin wire and a fine soldering iron, or spring (pogo) pins

### Connections

The pads are 1.5 mm round, on the chip side of the board (opposite the knob), so the encoder can stay on.

| Knob board | Signal | Programmer |
|---|---|---|
| TP1 | SWCLK | SWCLK (SC on the Debug Probe) |
| TP2 | SWDIO | SWDIO (SD on the Debug Probe) |
| TP3 | RESET | RESET, if it has one. The Debug Probe does not |
| GND | ground | GND, shared with the 3.3 V supply |
| VIN | power in | the 3.3 V supply |

Disconnect the knob from the Pi or display first.

### Step 1: look, without changing anything

This reads the chip revision, whether it is locked, and saves a copy of the firmware. For a J-Link, use `interface/jlink.cfg`.

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" -f target/at91samdXX.cfg -c init -c "mdw 0x41002118" -c "mdb 0x41002102" -c "reset halt" -c "dump_image original.bin 0x0 0x4000" -c "dump_image userrow.bin 0x804000 0x40" -c "reset run" -c shutdown
```

- **First value** (chip ID): `0x1001drxx`. The digit `r` is the revision: 0 is A, 1 is B.
- **Second value** (status): if the lowest bit is 1, the chip is locked, and the copy will fail.
- Read it twice and compare the two copies before trusting them.

**If it is locked,** the original firmware cannot be saved. Erasing removes the lock, but going back then means loading Adafruit's version built from source. This is why the first try should be on a spare.

### Step 2: build the firmware

Adafruit's unmodified code builds on the Mac with the compiler from the Arduino Adafruit SAMD package (`arm-none-eabi-gcc` 9-2019q4). From a copy of the seesaw repository (we built commit 20e2892):

```bash
PATH="$HOME/Library/Arduino15/packages/adafruit/tools/arm-none-eabi-gcc/9-2019q4/bin:$PATH" make BOARD=encoder
```

The result is `build/encoder/seesaw-encoder.bin`.

### Step 3: load it

If the chip is locked, erase it first. **This cannot be undone:**

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" -f target/at91samdXX.cfg -c init -c "at91samd chip-erase" -c shutdown
```

Then power the board off and on, and load:

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" -f target/at91samdXX.cfg -c "program build/encoder/seesaw-encoder.bin verify reset exit 0x0"
```

If it says the start of the flash is protected, clear that with `at91samd bootloader 0`, power the board off and on, and load again.

This firmware keeps no settings in flash (`CONFIG_NO_EEPROM`), and the address comes from the solder jumpers, so an erase loses only the firmware.

To go back, load `original.bin` the same way.

### Step 4: test it

1. Load the **unmodified** build on the spare first. This proves the wiring and the tools before any of our changes are involved.
2. Check that the spare turns, pushes and answers at its address.
3. Load the patched version and check the same things.
4. Run it for several days, with many server restarts, before changing the two good knobs.

A lockup is rare, so a few good days do not prove the patch works.

### Risks

- A bad load leaves the knob dead, but it can be loaded again through the same pads.
- A slip with the iron can lift a pad or bridge to the chip next to it.
- 5 V on a signal pad would damage the chip. Everything must be 3.3 V.

## 7. Still to find out

- The chip revision, and whether the chips are locked (step 1)
- Whether errata 13574 is really what locks ours up
- Which knob was holding the wires on 2026-12-24
- Which GPIO could switch the knob power

## 8. Sources

- [SAMD09 datasheet, 42414G](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-42414-SAM-D09_Datasheet.pdf): errata in section 33, clock time-out under the I2C slave CTRLA register, chip ID and lock status in section 12
- [SAMD09 errata sheet, DS80000839B](https://ww1.microchip.com/downloads/aemDocuments/documents/MCU32/ProductDocuments/Errata/SAM-D09-Series-Family-Errata-DS80000839B.pdf): newer, but does not list 13574 itself
- [Knob firmware](https://github.com/adafruit/seesaw)
- [Knob board design files](https://github.com/adafruit/Adafruit-I2C-QT-Rotary-Encoder-PCB)
- [Adafruit's seesaw guide](https://cdn-learn.adafruit.com/downloads/pdf/adafruit-seesaw-atsamd09-breakout.pdf): covers programming a similar SAMD09 board with a J-Link
