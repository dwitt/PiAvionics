// WaveshareCardTest - Waveshare ESP32-S3-LCD-2.8C: looks at the microSD card.
// It only reads: the card is never formatted and nothing is written to it.
// Serial at 115200: send any line and it mounts the card and lists what is on
// it (the first two folder levels).
//
// The slot (Waveshare documentation): CLK GPIO2, CMD GPIO1, D0 GPIO42 (1 bit
// SD mode), D3 on the TCA9554 I/O expander's EXIO4 (kept high, so the card
// stays in SD mode). CLK and CMD are also the display's set up wires, so the
// display's CS (EXIO3) is kept high here.
//
// Build: --fqbn esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,USBMode=hwcdc,CDCOnBoot=cdc

#include <SD_MMC.h>
#include <Wire.h>

#define VERSION "1.0.0"

#define I2C_SDA				15
#define I2C_SCL				7
#define EXPANDER_ADDRESS	0x20	// TCA9554
#define EXPANDER_OUTPUT		0x01	// its registers
#define EXPANDER_CONFIG		0x03
#define EXPANDER_BUZZER_BIT	0x80	// EXIO8: buzzer (high = on)

#define SD_CLK				2
#define SD_CMD				1
#define SD_D0				42

#define MAX_LEVELS			2		// folder levels listed
#define MAX_LINES			200		// entries listed

static int lines = 0;

bool expanderWrite(uint8_t reg, uint8_t value) {
	Wire.beginTransmission(EXPANDER_ADDRESS);
	Wire.write(reg);
	Wire.write(value);
	return Wire.endTransmission() == 0;
}

void listFolder(const char *path, int level) {
	File folder = SD_MMC.open(path);
	if (!folder || !folder.isDirectory()) {
		Serial.printf("cannot open %s\n", path);
		return;
	}
	for (File f = folder.openNextFile(); f; f = folder.openNextFile()) {
		if (lines++ >= MAX_LINES) {
			Serial.println("(more not listed)");
			return;
		}
		time_t t = f.getLastWrite();
		struct tm tm;
		localtime_r(&t, &tm);
		Serial.printf("%*s%s%s  %llu bytes  %04d-%02d-%02d\n", level * 2, "", f.name(), f.isDirectory() ? "/" : "",
			(unsigned long long)f.size(), tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
		if (f.isDirectory() && level + 1 < MAX_LEVELS) {
			listFolder(f.path(), level + 1);
		}
	}
}

void lookAtCard() {
	Serial.println("WaveshareCardTest " VERSION " (read only)");
	SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
	// 1 bit mode, never format, 20 MHz
	if (!SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_DEFAULT)) {
		Serial.println("MOUNT FAILED: no card, or not FAT32");
		Serial.println("END");
		return;
	}
	const char *types[] = { "none", "MMC", "SD", "SDHC/SDXC", "unknown" };
	Serial.printf("card %s, %llu MB; file system %llu MB, %llu MB used\n", types[min((int)SD_MMC.cardType(), 4)],
		SD_MMC.cardSize() / 1048576, SD_MMC.totalBytes() / 1048576, SD_MMC.usedBytes() / 1048576);
	lines = 0;
	listFolder("/", 0);
	SD_MMC.end();
	Serial.println("END");
}

void setup() {
	Serial.begin(115200);
	Wire.begin(I2C_SDA, I2C_SCL, 400000);
	// All outputs high (display CS and card D3 among them), buzzer off
	expanderWrite(EXPANDER_OUTPUT, 0xFF & ~EXPANDER_BUZZER_BIT);
	expanderWrite(EXPANDER_CONFIG, 0x00);
}

void loop() {
	if (Serial.available()) {
		while (Serial.available()) {
			Serial.read();
			delay(2);
		}
		lookAtCard();
	}
	delay(20);
}
