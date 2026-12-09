// WaveshareDisplayTest - Waveshare ESP32-S3-LCD-2.8C (480x480 round, ST7701)
// bring-up test: the same alignment pattern as DisplayTest (the Qualia's), to
// check the panel set up, colours and orientation before porting BackupEFIS.
// Serial at 115200.
//
// The board (Waveshare wiki and schematic, demo ESP32-S3-LCD-2.8C-Demo.zip):
//   - RGB565 panel: R 46,3,8,18,17  G 14,13,12,11,10,9  B 5,45,48,47,21,
//     PCLK 41, DE 40, VSYNC 39, HSYNC 38; 30 MHz, the demo's porches
//   - the panel's set up commands: 3 wire SPI, SCK GPIO2, SDA GPIO1; its CS
//     and reset are on the TCA9554 I/O expander (I2C 0x20 on SDA 15 / SCL 7):
//     bit 0 reset, bit 2 CS (bit 7 the buzzer, kept off)
//   - backlight on GPIO6, PWM (dimmable)

#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <driver/spi_master.h>

#define VERSION "1.0.5"

// Uncomment to cycle colour fills; otherwise the alignment pattern stays on screen.
// #define CYCLE_COLORS

#define I2C_SDA			15
#define I2C_SCL			7
#define EXPANDER_ADDRESS	0x20	// TCA9554
#define EXPANDER_OUTPUT		0x01	// its registers
#define EXPANDER_CONFIG		0x03
#define EXPANDER_RESET_BIT	0x01	// EXIO1: panel reset
#define EXPANDER_CS_BIT		0x04	// EXIO3: panel CS
#define EXPANDER_BUZZER_BIT	0x80	// EXIO8: buzzer (high = on)

#define LCD_SCK			2
#define LCD_SDA			1
#define BACKLIGHT_PIN		6
#define BACKLIGHT_HZ		20000
#define BACKLIGHT_BITS		10

// The panel's set up commands, from Waveshare's demo (Display_ST7701.cpp, "2.8inch")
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

// The set up commands go out on the ESP32's own SPI (SPI2), 9 bits a word: 1
// bit (0 command, 1 data) then 8 bits, as Waveshare's demo does. The
// library's software SPI (1.0.0 - 1.0.4) gave a flickering picture or none.
// CS is worked by hand through the expander.
static spi_device_handle_t panelSpi = NULL;

void panelWord(bool data, uint8_t value) {
  spi_transaction_t t = {};
  t.cmd = data ? 1 : 0;
  t.addr = value;
  spi_device_transmit(panelSpi, &t);
}

// Send an init list in the library's format (only the operations it uses)
void panelInit(const uint8_t *ops, size_t length) {
  spi_bus_config_t buscfg = {};
  buscfg.mosi_io_num = LCD_SDA;
  buscfg.miso_io_num = -1;
  buscfg.sclk_io_num = LCD_SCK;
  buscfg.quadwp_io_num = -1;
  buscfg.quadhd_io_num = -1;
  buscfg.max_transfer_sz = 64;
  spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
  spi_device_interface_config_t devcfg = {};
  devcfg.command_bits = 1;
  devcfg.address_bits = 8;
  devcfg.mode = SPI_MODE0;
  devcfg.clock_speed_hz = 40000000;
  devcfg.spics_io_num = -1;
  devcfg.queue_size = 1;
  spi_bus_add_device(SPI2_HOST, &devcfg, &panelSpi);

  size_t i = 0;
  while (i < length) {
    uint8_t op = ops[i++];
    if (op == BEGIN_WRITE || op == END_WRITE) {
      continue;
    } else if (op == WRITE_COMMAND_8) {
      panelWord(false, ops[i++]);
    } else if (op == WRITE_C8_D8) {
      panelWord(false, ops[i++]);
      panelWord(true, ops[i++]);
    } else if (op == WRITE_BYTES) {
      uint8_t n = ops[i++];
      while (n--) panelWord(true, ops[i++]);
    } else if (op == DELAY) {
      delay(ops[i++]);
    } else {
      Serial.printf("panelInit: unknown operation %u at %u\n", op, (unsigned)(i - 1));
      return;
    }
  }
}

Arduino_ESP32RGBPanel *rgbpanel = new Arduino_ESP32RGBPanel(
    40 /* DE */, 39 /* VSYNC */, 38 /* HSYNC */, 41 /* PCLK */,
    46, 3, 8, 18, 17,		// R0-R4
    14, 13, 12, 11, 10, 9,	// G0-G5
    5, 45, 48, 47, 21,		// B0-B4
    1 /* hsync_polarity */, 50 /* hsync_front_porch */, 8 /* hsync_pulse_width */, 10 /* hsync_back_porch */,
    1 /* vsync_polarity */, 8 /* vsync_front_porch */, 2 /* vsync_pulse_width */, 18 /* vsync_back_porch */,
    0 /* pclk_active_neg */, 30000000 /* prefer_speed */, false /* useBigEndian */,
    0 /* de_idle_high */, 0 /* pclk_idle_high */, 480 * 10 /* bounce_buffer_size_px: as the demo (1.0.4, 1.0.3 flickered) */);

Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
    480, 480, rgbpanel, 0 /* rotation */, true /* auto_flush */,
    NULL /* bus: set up by panelInit() */);

static uint8_t expanderOutput = 0;

bool expanderWrite(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(EXPANDER_ADDRESS);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

void expanderBit(uint8_t bit, bool high) {
  expanderOutput = high ? (expanderOutput | bit) : (expanderOutput & ~bit);
  expanderWrite(EXPANDER_OUTPUT, expanderOutput);
}

void step(const char *name, uint16_t color) {
  Serial.printf("fill %s\n", name);
  gfx->fillScreen(color);
  delay(1000);
}

void pattern() {
  Serial.println("alignment pattern");
  gfx->fillScreen(RGB565_BLACK);
  // Edge rings: outermost should just touch the bezel all the way round.
  gfx->drawCircle(240, 240, 239, RGB565_WHITE);
  gfx->drawCircle(240, 240, 238, RGB565_WHITE);
  gfx->drawCircle(240, 240, 230, RGB565_RED);
  gfx->drawCircle(240, 240, 200, RGB565_DARKGREY);
  gfx->drawFastHLine(0, 240, 480, RGB565_YELLOW);
  gfx->drawFastVLine(240, 0, 480, RGB565_YELLOW);
  // Colour dots at 12/3/6/9 o'clock to confirm orientation.
  gfx->fillCircle(240, 30, 12, RGB565_RED);
  gfx->fillCircle(450, 240, 12, RGB565_GREEN);
  gfx->fillCircle(240, 450, 12, RGB565_BLUE);
  gfx->fillCircle(30, 240, 12, RGB565_WHITE);
  gfx->setTextColor(RGB565_CYAN);
  gfx->setTextSize(3);
  gfx->setCursor(130, 180);
  gfx->print("Waveshare 2.8C");
  gfx->setTextSize(2);
  gfx->setCursor(130, 280);
  gfx->print("WaveshareDisplayTest " VERSION);
}

// Big colour patches, to see how each colour comes out (1.0.2)
void colourPatches() {
  Serial.println("colour patches");
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillRect(90, 60, 100, 100, RGB565_WHITE);
  gfx->fillRect(290, 60, 100, 100, RGB565_RED);
  gfx->fillRect(40, 190, 100, 100, RGB565_GREEN);
  gfx->fillRect(190, 190, 100, 100, RGB565_BLUE);
  gfx->fillRect(340, 190, 100, 100, 0x8410);	// mid grey
  gfx->setTextSize(2);
  gfx->setTextColor(RGB565_WHITE);
  gfx->setCursor(105, 165); gfx->print("WHITE");
  gfx->setCursor(310, 165); gfx->print("RED");
  gfx->setCursor(55, 295); gfx->print("GREEN");
  gfx->setCursor(210, 295); gfx->print("BLUE");
  gfx->setCursor(355, 295); gfx->print("GREY");
  gfx->setCursor(130, 360); gfx->print("background BLACK");
  gfx->setCursor(150, 390); gfx->print("Test " VERSION);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("WaveshareDisplayTest " VERSION);

  // The expander: all outputs, buzzer off, reset the panel, then select it
  Wire.begin(I2C_SDA, I2C_SCL, 400000);
  delay(120);				// as the demo
  expanderOutput = 0xFF & ~EXPANDER_BUZZER_BIT;
  bool found = expanderWrite(EXPANDER_OUTPUT, expanderOutput) && expanderWrite(EXPANDER_CONFIG, 0x00);
  Serial.println(found ? "expander found" : "expander NOT found");
  expanderBit(EXPANDER_RESET_BIT, false);
  delay(10);
  expanderBit(EXPANDER_RESET_BIT, true);
  delay(50);
  expanderBit(EXPANDER_CS_BIT, false);

  Serial.println("panel reset, CS low, sending set up commands");
  panelInit(waveshare_2_8c_init_operations, sizeof(waveshare_2_8c_init_operations));
  expanderBit(EXPANDER_CS_BIT, true);	// set up done: release the panel's CS
  if (!gfx->begin()) {
    Serial.println("gfx->begin() failed");
  }

  ledcAttach(BACKLIGHT_PIN, BACKLIGHT_HZ, BACKLIGHT_BITS);
  ledcWrite(BACKLIGHT_PIN, (1 << BACKLIGHT_BITS) - 1);	// full brightness
  Serial.println("display up, backlight on");
#ifndef CYCLE_COLORS
  colourPatches();
#endif
}

void loop() {
  static uint32_t lastBeat = 0;
  if (millis() - lastBeat >= 1000) {	// heartbeat (1.0.3): to read the state any time
    lastBeat = millis();
    Serial.printf("running %lu s, version " VERSION "\n", (unsigned long)(millis() / 1000));
  }
#ifdef CYCLE_COLORS
  step("red", RGB565_RED);
  step("green", RGB565_GREEN);
  step("blue", RGB565_BLUE);
  step("white", RGB565_WHITE);
  pattern();
  delay(4000);
#endif
}
