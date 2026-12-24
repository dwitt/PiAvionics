/*****************************************************************************
 * WaveshareBoard.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * What is different on the Waveshare ESP32-S3-LCD-2.8C (BOARD_WAVESHARE_2_8C
 * in BackupEFIS.ino): a 2.8" 480 x 480 round display (ST7701) on the board
 * itself. Worked out with WaveshareDisplayTest (1.0.5), from Waveshare's wiki,
 * schematic and demo (ESP32-S3-LCD-2.8C-Demo.zip):
 *    - the display's set up commands go out on the ESP32's own SPI (SPI2):
 *      SCK GPIO2, SDA GPIO1, 9 bits a word (1 bit: 0 command / 1 data, then
 *      8 bits). The GFX library's software SPI left the display dark or with
 *      wrong, flickering colours.
 *    - its CS and reset are on the board's TCA9554 I/O expander (I2C 0x20):
 *      bit 0 reset, bit 2 CS, bit 7 the buzzer (kept off)
 *    - the I2C bus is SDA GPIO15, SCL GPIO7, on the board's I2C header; the
 *      knob (seesaw) goes there too. The expander, the motion sensor
 *      (QMI8658) and the clock (PCF85063) share it.
 *    - the backlight is on GPIO6 with PWM, so it can be dimmed (the Qualia's
 *      can only be switched on or off)
 * The RGB pins and timing are in setupDisplay() (BackupEFIS.ino).
 *****************************************************************************/
#ifdef BOARD_WAVESHARE_2_8C

#include <driver/spi_master.h>

#define WS_I2C_SDA				15
#define WS_I2C_SCL				7
#define WS_EXPANDER_ADDRESS		0x20	// TCA9554
#define WS_EXPANDER_OUTPUT		0x01	// its registers
#define WS_EXPANDER_CONFIG		0x03
#define WS_EXPANDER_RESET_BIT	0x01	// EXIO1: display reset
#define WS_EXPANDER_CS_BIT		0x04	// EXIO3: display CS
#define WS_EXPANDER_BUZZER_BIT	0x80	// EXIO8: buzzer (high = on)
#define WS_LCD_SCK				2
#define WS_LCD_SDA				1
#define WS_BACKLIGHT_PIN		6
#define WS_BACKLIGHT_HZ			20000
#define WS_BACKLIGHT_BITS		10

// The display's set up commands, from Waveshare's demo (Display_ST7701.cpp,
// "2.8inch"), in the GFX library's list format
static const uint8_t waveshare_2_8c_init_operations[] = {
	BEGIN_WRITE,
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x13,
	WRITE_C8_D8, 0xEF, 0x08,
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x10,
	WRITE_COMMAND_8, 0xC0,
	WRITE_BYTES, 2, 0x3B, 0x00,
	WRITE_COMMAND_8, 0xC1,
	WRITE_BYTES, 2, 0x10, 0x0C,
	WRITE_COMMAND_8, 0xC2,
	WRITE_BYTES, 2, 0x07, 0x0A,
	WRITE_C8_D8, 0xC7, 0x00,
	WRITE_C8_D8, 0xCC, 0x10,
	WRITE_C8_D8, 0xCD, 0x08,
	WRITE_COMMAND_8, 0xB0,
	WRITE_BYTES, 16, 0x05, 0x12, 0x98, 0x0E, 0x0F, 0x07, 0x07, 0x09,
		0x09, 0x23, 0x05, 0x52, 0x0F, 0x67, 0x2C, 0x11,
	WRITE_COMMAND_8, 0xB1,
	WRITE_BYTES, 16, 0x0B, 0x11, 0x97, 0x0C, 0x12, 0x06, 0x06, 0x08,
		0x08, 0x22, 0x03, 0x51, 0x11, 0x66, 0x2B, 0x0F,
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x11,
	WRITE_C8_D8, 0xB0, 0x5D,
	WRITE_C8_D8, 0xB1, 0x3E,
	WRITE_C8_D8, 0xB2, 0x81,
	WRITE_C8_D8, 0xB3, 0x80,
	WRITE_C8_D8, 0xB5, 0x4E,
	WRITE_C8_D8, 0xB7, 0x85,
	WRITE_C8_D8, 0xB8, 0x20,
	WRITE_C8_D8, 0xC1, 0x78,
	WRITE_C8_D8, 0xC2, 0x78,
	WRITE_C8_D8, 0xD0, 0x88,
	WRITE_COMMAND_8, 0xE0,
	WRITE_BYTES, 3, 0x00, 0x00, 0x02,
	WRITE_COMMAND_8, 0xE1,
	WRITE_BYTES, 11, 0x06, 0x30, 0x08, 0x30, 0x05, 0x30, 0x07, 0x30,
		0x00, 0x33, 0x33,
	WRITE_COMMAND_8, 0xE2,
	WRITE_BYTES, 12, 0x11, 0x11, 0x33, 0x33, 0xF4, 0x00, 0x00, 0x00,
		0xF4, 0x00, 0x00, 0x00,
	WRITE_COMMAND_8, 0xE3,
	WRITE_BYTES, 4, 0x00, 0x00, 0x11, 0x11,
	WRITE_COMMAND_8, 0xE4,
	WRITE_BYTES, 2, 0x44, 0x44,
	WRITE_COMMAND_8, 0xE5,
	WRITE_BYTES, 16, 0x0D, 0xF5, 0x30, 0xF0, 0x0F, 0xF7, 0x30, 0xF0,
		0x09, 0xF1, 0x30, 0xF0, 0x0B, 0xF3, 0x30, 0xF0,
	WRITE_COMMAND_8, 0xE6,
	WRITE_BYTES, 4, 0x00, 0x00, 0x11, 0x11,
	WRITE_COMMAND_8, 0xE7,
	WRITE_BYTES, 2, 0x44, 0x44,
	WRITE_COMMAND_8, 0xE8,
	WRITE_BYTES, 16, 0x0C, 0xF4, 0x30, 0xF0, 0x0E, 0xF6, 0x30, 0xF0,
		0x08, 0xF0, 0x30, 0xF0, 0x0A, 0xF2, 0x30, 0xF0,
	WRITE_COMMAND_8, 0xE9,
	WRITE_BYTES, 2, 0x36, 0x01,
	WRITE_COMMAND_8, 0xEB,
	WRITE_BYTES, 7, 0x00, 0x01, 0xE4, 0xE4, 0x44, 0x88, 0x40,
	WRITE_COMMAND_8, 0xED,
	WRITE_BYTES, 16, 0xFF, 0x10, 0xAF, 0x76, 0x54, 0x2B, 0xCF, 0xFF,
		0xFF, 0xFC, 0xB2, 0x45, 0x67, 0xFA, 0x01, 0xFF,
	WRITE_COMMAND_8, 0xEF,
	WRITE_BYTES, 6, 0x08, 0x08, 0x08, 0x45, 0x3F, 0x54,
	WRITE_COMMAND_8, 0xFF,
	WRITE_BYTES, 5, 0x77, 0x01, 0x00, 0x00, 0x00,
	WRITE_COMMAND_8, 0x11,
	END_WRITE,
	DELAY, 120,
	BEGIN_WRITE,
	WRITE_C8_D8, 0x3A, 0x66,
	WRITE_C8_D8, 0x36, 0x00,
	WRITE_C8_D8, 0x35, 0x00,
	WRITE_COMMAND_8, 0x29,
	END_WRITE,
};

static uint8_t wsExpanderOutput = 0;
static spi_device_handle_t wsPanelSpi = NULL;

bool wsExpanderWrite(uint8_t reg, uint8_t value) {
	Wire.beginTransmission(WS_EXPANDER_ADDRESS);
	Wire.write(reg);
	Wire.write(value);
	return Wire.endTransmission() == 0;
}

void wsExpanderBit(uint8_t bit, bool high) {
	wsExpanderOutput = high ? (wsExpanderOutput | bit) : (wsExpanderOutput & ~bit);
	wsExpanderWrite(WS_EXPANDER_OUTPUT, wsExpanderOutput);
}

// One 9 bit word to the display
void wsPanelWord(bool data, uint8_t value) {
	spi_transaction_t t = {};
	t.cmd = data ? 1 : 0;
	t.addr = value;
	spi_device_transmit(wsPanelSpi, &t);
}

/*****************************************************************************
 * The SPI bus to the display's set up registers (GPIO1 and 2). Returns false
 * if it cannot be used.
 *****************************************************************************/
bool wsOpenPanelBus() {
	if (wsPanelSpi != NULL) {
		return true;
	}
	spi_bus_config_t bus = {};
	bus.mosi_io_num = WS_LCD_SDA;
	bus.miso_io_num = -1;
	bus.sclk_io_num = WS_LCD_SCK;
	bus.quadwp_io_num = -1;
	bus.quadhd_io_num = -1;
	bus.max_transfer_sz = 64;
	if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
		return false;
	}
	spi_device_interface_config_t device = {};
	device.command_bits = 1;
	device.address_bits = 8;
	device.mode = SPI_MODE0;
	device.clock_speed_hz = 40000000;
	device.spics_io_num = -1;
	device.queue_size = 1;
	if (spi_bus_add_device(SPI2_HOST, &device, &wsPanelSpi) != ESP_OK) {
		wsPanelSpi = NULL;
		spi_bus_free(SPI2_HOST);
		return false;
	}
	return true;
}

/*****************************************************************************
 * Start the I2C bus and the expander, reset the display and send it its set
 * up commands (step 1 of setupDisplay()). Returns false if the expander does
 * not answer.
 *****************************************************************************/
bool wsStartPanel() {
	Wire.begin(WS_I2C_SDA, WS_I2C_SCL, 400000);
	delay(120);								// as Waveshare's demo

	// The expander: all outputs, buzzer off, reset the display, select it
	wsExpanderOutput = 0xFF & ~WS_EXPANDER_BUZZER_BIT;
	if (!wsExpanderWrite(WS_EXPANDER_OUTPUT, wsExpanderOutput) || !wsExpanderWrite(WS_EXPANDER_CONFIG, 0x00)) {
		return false;
	}
	wsExpanderBit(WS_EXPANDER_RESET_BIT, false);
	delay(10);
	wsExpanderBit(WS_EXPANDER_RESET_BIT, true);
	delay(50);
	wsExpanderBit(WS_EXPANDER_CS_BIT, false);

	if (!wsOpenPanelBus()) {
		return false;
	}
	wsPanelOperations(waveshare_2_8c_init_operations, sizeof(waveshare_2_8c_init_operations));
	wsExpanderBit(WS_EXPANDER_CS_BIT, true);	// done: release the display's CS
	return true;
}

// The same later on, with the display's CS. The card recorder (CanLogger.ino)
// uses the same two wires: it stops and lets go of them first, and then carries
// on with a new file. Returns false if nothing was sent.
bool wsSendToPanel(const uint8_t *ops, size_t length) {
#ifdef CAN_LOGGER
	if (!logPause()) {
		return false;
	}
#endif
	bool open = wsOpenPanelBus();
	if (open) {
		wsExpanderBit(WS_EXPANDER_CS_BIT, false);
		wsPanelOperations(ops, length);
		wsExpanderBit(WS_EXPANDER_CS_BIT, true);
	}
#ifdef CAN_LOGGER
	if (logRunning()) {
		wsReleasePanelBus();
	}
	logResume();
#endif
	return open;
}

/*****************************************************************************
 * Send the display a list of commands in the GFX library's format (only the
 * operations the lists here use)
 *****************************************************************************/
void wsPanelOperations(const uint8_t *ops, size_t length) {
	size_t i = 0;
	while (i < length) {
		uint8_t op = ops[i++];
		if (op == BEGIN_WRITE || op == END_WRITE) {
			continue;
		} else if (op == WRITE_COMMAND_8) {
			wsPanelWord(false, ops[i++]);
		} else if (op == WRITE_C8_D8) {
			wsPanelWord(false, ops[i++]);
			wsPanelWord(true, ops[i++]);
		} else if (op == WRITE_BYTES) {
			uint8_t n = ops[i++];
			while (n--) {
				wsPanelWord(true, ops[i++]);
			}
		} else if (op == DELAY) {
			delay(ops[i++]);
		} else {
			Serial.printf("Display set up: unknown operation %u\n", op);
			break;
		}
	}
}

/*****************************************************************************
 * The backlight, 0 (off) to 100 (full)
 *****************************************************************************/
void wsSetBacklight(int percent) {
	static bool attached = false;
	if (!attached) {
		ledcAttach(WS_BACKLIGHT_PIN, WS_BACKLIGHT_HZ, WS_BACKLIGHT_BITS);
		attached = true;
	}
	percent = constrain(percent, 0, 100);
	ledcWrite(WS_BACKLIGHT_PIN, (uint32_t)percent * ((1 << WS_BACKLIGHT_BITS) - 1) / 100);
}

/*****************************************************************************
 * Let go of the display's set up wires (SPI2: GPIO1 and 2), once the display
 * has started: the microSD slot uses the same two (CanLogger.ino)
 *****************************************************************************/
void wsReleasePanelBus() {
	if (wsPanelSpi != NULL) {
		spi_bus_remove_device(wsPanelSpi);
		spi_bus_free(SPI2_HOST);
		wsPanelSpi = NULL;
	}
}

#endif
