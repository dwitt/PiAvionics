// DisplayTest - Qualia ESP32-S3 RGB666 + 480x480 round display bring-up test
// Shows an alignment pattern (edge ring, crosshair, version text); optionally
// cycles red/green/blue/white fills first (CYCLE_COLORS). Serial at 115200.

#include <Arduino_GFX_Library.h>

#define VERSION "1.0.3"

// Uncomment to cycle colour fills; otherwise the alignment pattern stays on screen.
// #define CYCLE_COLORS

// Panel select: 480x480 round panels the library knows about.
#define PANEL_TL028WVC01   // 2.8" round (trying, 2026-12-07)
// #define PANEL_TL021WVC02   // 2.1" round (works)

Arduino_XCA9554SWSPI *expander = new Arduino_XCA9554SWSPI(
    PCA_TFT_RESET, PCA_TFT_CS, PCA_TFT_SCK, PCA_TFT_MOSI, &Wire, 0x3F);

Arduino_ESP32RGBPanel *rgbpanel = new Arduino_ESP32RGBPanel(
    TFT_DE, TFT_VSYNC, TFT_HSYNC, TFT_PCLK,
    TFT_R1, TFT_R2, TFT_R3, TFT_R4, TFT_R5,
    TFT_G0, TFT_G1, TFT_G2, TFT_G3, TFT_G4, TFT_G5,
    TFT_B1, TFT_B2, TFT_B3, TFT_B4, TFT_B5,
    1 /* hsync_polarity */, 50 /* hsync_front_porch */, 2 /* hsync_pulse_width */, 44 /* hsync_back_porch */,
    1 /* vsync_polarity */, 16 /* vsync_front_porch */, 2 /* vsync_pulse_width */, 18 /* vsync_back_porch */);

#if defined(PANEL_TL028WVC01)
Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
    480, 480, rgbpanel, 0 /* rotation */, true /* auto_flush */,
    expander, GFX_NOT_DEFINED /* RST */, TL028WVC01_init_operations, sizeof(TL028WVC01_init_operations));
#else
Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
    480, 480, rgbpanel, 0 /* rotation */, true /* auto_flush */,
    expander, GFX_NOT_DEFINED /* RST */, TL021WVC02_init_operations, sizeof(TL021WVC02_init_operations));
#endif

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
  gfx->setCursor(150, 180);
  gfx->print("Qualia S3");
  gfx->setTextSize(2);
  gfx->setCursor(150, 280);
  gfx->print("DisplayTest " VERSION);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("DisplayTest " VERSION);

  Wire.setClock(1000000);
  if (!gfx->begin()) {
    Serial.println("gfx->begin() failed");
  }
  expander->pinMode(PCA_TFT_BACKLIGHT, OUTPUT);
  expander->digitalWrite(PCA_TFT_BACKLIGHT, HIGH);
  Serial.println("display up, backlight on");
#ifndef CYCLE_COLORS
  pattern();
#endif
}

void loop() {
#ifdef CYCLE_COLORS
  step("red", RGB565_RED);
  step("green", RGB565_GREEN);
  step("blue", RGB565_BLUE);
  step("white", RGB565_WHITE);
  pattern();
  delay(4000);
#endif
}
