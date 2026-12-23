// WaveshareCardTest - Waveshare ESP32-S3-LCD-2.8C: looks at the microSD card.
// The card is never formatted. Serial at 115200, send a line:
//   list   mount the card and list what is on it (the first two folder
//          levels); only reads
//   write  write test: a new file of 8 MB in /LOGS (made if missing), written
//          in 4 kB blocks and saved (flush) every 16 kB, read back and
//          compared, then deleted. Nothing else on the card is touched; if a
//          file of that name is already there the test stops.
//
// The slot (Waveshare documentation): CLK GPIO2, CMD GPIO1, D0 GPIO42 (1 bit
// SD mode), D3 on the TCA9554 I/O expander's EXIO4 (kept high, so the card
// stays in SD mode). CLK and CMD are also the display's set up wires, so the
// display's CS (EXIO3) is kept high here.
//
// Build: --fqbn esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,USBMode=hwcdc,CDCOnBoot=cdc

#include <SD_MMC.h>
#include <Wire.h>

#define VERSION "1.0.1"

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

#define TEST_FOLDER			"/LOGS"
#define TEST_FILE			"/LOGS/CARDTEST.TMP"
#define TEST_BLOCK			4096
#define TEST_BLOCKS			2048	// 8 MB
#define TEST_FLUSH_BLOCKS	4		// saved every 16 kB (the logger will write about 10 kB a second)

static int lines = 0;
static uint8_t block[TEST_BLOCK];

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

bool mountCard() {
	SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
	// 1 bit mode, never format, 20 MHz
	if (!SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_DEFAULT)) {
		Serial.println("MOUNT FAILED: no card, or not FAT32");
		return false;
	}
	return true;
}

// A block's contents: different for every block, so a block in the wrong
// place is found too
void fillBlock(uint32_t number) {
	uint32_t x = number * 2654435761u + 1;
	for (int i = 0; i < TEST_BLOCK; i++) {
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		block[i] = x;
	}
}

void writeTest() {
	Serial.println("write test");
	if (!SD_MMC.exists(TEST_FOLDER) && !SD_MMC.mkdir(TEST_FOLDER)) {
		Serial.println("FAILED: cannot make " TEST_FOLDER);
		return;
	}
	if (SD_MMC.exists(TEST_FILE)) {
		Serial.println("STOPPED: " TEST_FILE " is already there");
		return;
	}
	File f = SD_MMC.open(TEST_FILE, FILE_WRITE);
	if (!f) {
		Serial.println("FAILED: cannot make " TEST_FILE);
		return;
	}

	// Write, timing each block and each save
	uint32_t longestWrite = 0, longestFlush = 0, slow = 0, total = 0;
	bool ok = true;
	for (uint32_t n = 0; n < TEST_BLOCKS && ok; n++) {
		fillBlock(n);
		uint32_t t = micros();
		ok = f.write(block, TEST_BLOCK) == TEST_BLOCK;
		t = micros() - t;
		total += t;
		longestWrite = max(longestWrite, t);
		if (t > 50000) slow++;
		if (n % TEST_FLUSH_BLOCKS == TEST_FLUSH_BLOCKS - 1) {
			t = micros();
			f.flush();
			t = micros() - t;
			total += t;
			longestFlush = max(longestFlush, t);
			if (t > 50000) slow++;
		}
	}
	f.close();
	Serial.printf("write %s: %.0f kB/s, longest write %.1f ms, longest save %.1f ms, %lu over 50 ms\n", ok ? "ok" : "FAILED",
		TEST_BLOCKS * (TEST_BLOCK / 1024.0) / (total / 1e6), longestWrite / 1000.0, longestFlush / 1000.0, (unsigned long)slow);

	// Read back and compare
	static uint8_t back[TEST_BLOCK];
	uint32_t bad = 0;
	f = SD_MMC.open(TEST_FILE, FILE_READ);
	uint32_t size = f ? f.size() : 0;
	for (uint32_t n = 0; f && n < TEST_BLOCKS; n++) {
		fillBlock(n);
		if (f.read(back, TEST_BLOCK) != TEST_BLOCK || memcmp(back, block, TEST_BLOCK) != 0) bad++;
	}
	if (f) f.close();
	Serial.printf("read back: %lu bytes, %lu bad blocks of %d\n", (unsigned long)size, (unsigned long)bad, TEST_BLOCKS);

	Serial.printf("test file deleted: %s\n", SD_MMC.remove(TEST_FILE) ? "yes" : "NO");
}

void lookAtCard() {
	const char *types[] = { "none", "MMC", "SD", "SDHC/SDXC", "unknown" };
	Serial.printf("card %s, %llu MB; file system %llu MB, %llu MB used\n", types[min((int)SD_MMC.cardType(), 4)],
		SD_MMC.cardSize() / 1048576, SD_MMC.totalBytes() / 1048576, SD_MMC.usedBytes() / 1048576);
	lines = 0;
	listFolder("/", 0);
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
		String line = Serial.readStringUntil('\n');
		line.trim();
		Serial.println("WaveshareCardTest " VERSION);
		if (mountCard()) {
			if (line == "write") {
				writeTest();
			} else if (line == "list") {
				lookAtCard();
			} else {
				Serial.println("send list or write");
			}
			SD_MMC.end();
		}
		Serial.println("END");
	}
	delay(20);
}
