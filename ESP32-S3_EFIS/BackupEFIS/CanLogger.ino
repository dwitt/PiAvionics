/*****************************************************************************
 * CanLogger.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * With CAN_LOGGER on (the Waveshare board only: it has a microSD slot), and
 * RECORD on the settings screen at ON or RAW, every frame received from the CAN
 * bus is saved on the card, for example a drive with the IMU's raw data (RAW).
 * At OFF the file is closed and the card is left alone, so it can be taken out.
 * Frames this display sends itself (the QNH) are not in it.
 *
 * The files: /LOGS/LOG0001.TXT, LOG0002.TXT, ... a new one at every start,
 * and each time it is switched on, never overwriting. One frame a line, as
 * candump -L writes them, with the
 * time since the display started (there is no clock; the GPS's 0x66 frames
 * give the date and time when the GPS is on the bus):
 *    (0000000012.345678) can0 048#0C000300FEFF0000
 *
 * Two tasks on the other core from the drawing do the work, so neither waits
 * for the other:
 *    - receiving: takes each frame from the CAN controller as it arrives,
 *      notes the time, and puts it in two queues, one for the display
 *      (readCanFrames()) and one for the card
 *    - writing: turns the second queue into text and writes it. A card can
 *      stop for a few tenths of a second (0.3 s measured), and the queue holds
 *      over 10 seconds of a busy bus. The file is saved every second, so
 *      pulling the power loses about the last second.
 * To flip the picture the display needs its set up wires back (wsSendToPanel(),
 * WaveshareBoard.ino): the file is closed, the frames wait in the queue, and
 * they go into a new file after it.
 * Without a card it looks again every few seconds. When writing fails it tries
 * again after 30 s with a new file, and stops after 5 failures in a row, until
 * RECORD is switched off and on. The card is never formatted.
 *
 * The box at the top of the screen shows REC and the time recorded, amber if
 * any frame was lost, or in red NO CARD or REC FAIL (drawBenchMark()).
 *****************************************************************************/
#ifdef CAN_LOGGER

#include <SD_MMC.h>
#include <esp_timer.h>
#include <freertos/idf_additions.h>	// xQueueCreateWithCaps()

// The slot: CLK and CMD are also the display's set up wires, free once the
// display has started (wsReleasePanelBus()). D3 is on the I/O expander, high.
#define LOG_SD_CLK				2
#define LOG_SD_CMD				1
#define LOG_SD_D0				42

#define LOG_FOLDER				"/LOGS"
#define LOG_QUEUE_FRAMES		4096	// in PSRAM
#define DISPLAY_QUEUE_FRAMES	256
#define LOG_LINE_MAX			48		// the longest line: 44 characters
#define LOG_TEXT_SIZE			4096	// written to the card when this full
#define LOG_SAVE_MS				1000
#define LOG_RETRY_MS			3000	// no card: look again after this long
#define LOG_FAILED_RETRY_MS		30000	// a write failed: a new file after this long
#define LOG_MOST_FAILURES		5		// this many in a row: stop, until RECORD is switched off and on
#define LOG_PAUSE_MS			3000	// the longest wait for the card to be closed

struct LoggedFrame {
	int64_t micros;
	uint32_t id;
	uint8_t length;
	uint8_t data[8];
};

enum LogState : uint8_t { LOG_OFF, LOG_STARTING, LOG_NO_CARD, LOG_RECORDING, LOG_FAILED };

static QueueHandle_t logQueue = NULL;		// frames for the card
static QueueHandle_t displayQueue = NULL;	// frames for the display
static volatile LogState logState = LOG_OFF;
static volatile uint32_t logStartMs = 0;	// when this file was started
static volatile uint32_t logFrames = 0;		// frames written
static volatile uint32_t logLost = 0;		// frames that did not get to the card
static volatile uint32_t displayLost = 0;	// frames the display did not take in time
static volatile uint32_t logMostWaiting = 0;	// most frames waiting for the card
static volatile uint32_t logLongestMs = 0;	// the card's longest write or save
static char logName[32] = "";
static volatile bool logPauseWanted = false;	// the display wants the wires
static volatile bool logPaused = false;		// the card is closed, the display can use them
static File logFile;						// only the writing task uses it

/*****************************************************************************
 * The receiving task
 *****************************************************************************/
void logReceiveTask(void *) {
	while (true) {
		twai_message_t message;
		if (twai_receive(&message, pdMS_TO_TICKS(100)) != ESP_OK) {
			vTaskDelay(1);			// (it returns at once while the controller is stopped)
			continue;
		}
		LoggedFrame frame = {};
		frame.micros = esp_timer_get_time();
		if (message.extd || message.rtr) {
			continue;				// as readCanFrames(): only 11 bit IDs with data
		}
		frame.id = message.identifier;
		frame.length = min((int)message.data_length_code, 8);
		memcpy(frame.data, message.data, frame.length);
		if (xQueueSend(displayQueue, &frame, 0) != pdTRUE) displayLost++;
		if (logState == LOG_RECORDING || logState == LOG_STARTING) {
			if (xQueueSend(logQueue, &frame, 0) != pdTRUE) logLost++;
		}
	}
}

/*****************************************************************************
 * Mount the card and make the next file. Returns false without a card.
 *****************************************************************************/
bool logOpen() {
	SD_MMC.setPins(LOG_SD_CLK, LOG_SD_CMD, LOG_SD_D0);
	if (!SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_DEFAULT)) {	// 1 bit mode, never format
		return false;
	}
	if (!SD_MMC.exists(LOG_FOLDER)) {
		SD_MMC.mkdir(LOG_FOLDER);
	}
	// One more than the highest number there
	int highest = 0;
	File folder = SD_MMC.open(LOG_FOLDER);
	for (File f = folder.openNextFile(); f; f = folder.openNextFile()) {
		int number;
		if (sscanf(f.name(), "LOG%d.TXT", &number) == 1) highest = max(highest, number);
	}
	folder.close();
	snprintf(logName, sizeof(logName), LOG_FOLDER "/LOG%04d.TXT", highest + 1);
	if (SD_MMC.exists(logName)) {
		SD_MMC.end();
		return false;
	}
	logFile = SD_MMC.open(logName, FILE_WRITE);
	if (!logFile) {
		SD_MMC.end();
		return false;
	}
	return true;
}

/*****************************************************************************
 * Lending the wires to the display. logPause() and logResume() are called from
 * the drawing side; logRest() by the writing task when the card is closed.
 *****************************************************************************/
bool logRunning() {
	return logQueue != NULL;
}

bool logPause() {
	if (!logRunning()) {
		return true;				// at start up, before the logger
	}
	logPauseWanted = true;
	uint32_t start = millis();
	while (!logPaused) {
		if (millis() - start > LOG_PAUSE_MS) {
			logPauseWanted = false;
			return false;
		}
		delay(5);
	}
	return true;
}

void logResume() {
	logPauseWanted = false;
	while (logPaused) {				// so that another pause cannot start before this one is over
		delay(1);
	}
}

// Wait this long, and for as long as the display has the wires
void logRest(uint32_t ms) {
	uint32_t start = millis();
	while (logPauseWanted || (recordMode != RECORD_OFF && millis() - start < ms)) {
		logPaused = logPauseWanted;
		vTaskDelay(pdMS_TO_TICKS(10));
	}
	logPaused = false;
}

/*****************************************************************************
 * The writing task
 *****************************************************************************/
void logWriteTask(void *) {
	static char text[LOG_TEXT_SIZE + LOG_LINE_MAX];
	int failures = 0;				// writes that failed, one after the other
	while (true) {
		logRest(0);
		if (recordMode == RECORD_OFF) {
			logState = LOG_OFF;
			failures = 0;
			vTaskDelay(pdMS_TO_TICKS(20));
			continue;
		}
		if (logState == LOG_OFF) {
			xQueueReset(logQueue);
			logFrames = logLost = 0;
			logState = LOG_STARTING;
		}
		if (!logOpen()) {
			if (logState != LOG_FAILED) logState = LOG_NO_CARD;
			xQueueReset(logQueue);
			logRest(LOG_RETRY_MS);
			continue;
		}
		logStartMs = millis();
		logState = LOG_RECORDING;

		int length = 0;
		uint32_t framesInText = 0;
		uint32_t savedMs = millis();
		bool good = true;
		while (good && !((logPauseWanted || recordMode == RECORD_OFF) && length == 0)) {
			LoggedFrame frame;
			logMostWaiting = max((uint32_t)logMostWaiting, (uint32_t)uxQueueMessagesWaiting(logQueue));
			if (xQueueReceive(logQueue, &frame, pdMS_TO_TICKS(100)) == pdTRUE) {
				length += snprintf(text + length, LOG_LINE_MAX, "(%010lu.%06lu) can0 %03lX#",
					(unsigned long)(frame.micros / 1000000), (unsigned long)(frame.micros % 1000000), (unsigned long)frame.id);
				for (int i = 0; i < frame.length; i++) {
					length += snprintf(text + length, 3, "%02X", frame.data[i]);
				}
				text[length++] = '\n';
				framesInText++;
			}
			bool save = logPauseWanted || recordMode == RECORD_OFF || millis() - savedMs >= LOG_SAVE_MS;
			if (length >= LOG_TEXT_SIZE || (save && length > 0)) {
				uint32_t start = millis();
				good = logFile.write((const uint8_t *)text, length) == (size_t)length;
				if (save && good) {
					logFile.flush();
					good = !logFile.getWriteError();
					savedMs = millis();
					if (good) failures = 0;
				}
				logLongestMs = max((uint32_t)logLongestMs, (uint32_t)(millis() - start));
				if (good) logFrames += framesInText; else logLost += framesInText;
				length = 0;
				framesInText = 0;
			}
		}
		if (good) {					// switched off, or the display wants the wires: a new file after it
			logFile.close();
			SD_MMC.end();
			continue;
		}
		// The card was taken out, is full, or failed: try again later with a
		// new file, but not for ever (each try leaves a file on a full card)
		logState = LOG_FAILED;
		logFile.close();
		SD_MMC.end();
		failures++;
		do {
			logRest(LOG_FAILED_RETRY_MS);
		} while (failures >= LOG_MOST_FAILURES && recordMode != RECORD_OFF);
	}
}

/*****************************************************************************
 * Start the logger, after canSetup()
 *****************************************************************************/
void logSetup() {
	wsReleasePanelBus();
	displayQueue = xQueueCreate(DISPLAY_QUEUE_FRAMES, sizeof(LoggedFrame));
	logQueue = xQueueCreateWithCaps(LOG_QUEUE_FRAMES, sizeof(LoggedFrame), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (!displayQueue || !logQueue) {
		logNoMemory();
		return;
	}
	TaskHandle_t receiving = NULL;
	if (xTaskCreatePinnedToCore(logReceiveTask, "logReceive", 4096, NULL, 10, &receiving, 0) != pdPASS) {
		logNoMemory();
	} else if (xTaskCreatePinnedToCore(logWriteTask, "logWrite", 8192, NULL, 2, NULL, 0) != pdPASS) {
		vTaskDelete(receiving);
		logNoMemory();
	}
}

// Without the logger the display takes the frames from the controller itself
// (logNextFrame()), and the box says REC FAIL
void logNoMemory() {
	Serial.println("Logger: no memory");
	logState = LOG_FAILED;
	logQueue = NULL;
}

// The next frame for the display. False when there are no more.
bool logNextFrame(twai_message_t &message) {
	if (!logRunning()) {
		return twai_receive(&message, 0) == ESP_OK;
	}
	LoggedFrame frame;
	if ( xQueueReceive(displayQueue, &frame, 0) != pdTRUE) {
		return false;
	}
	message = {};
	message.identifier = frame.id;
	message.data_length_code = frame.length;
	memcpy(message.data, frame.data, frame.length);
	return true;
}

// The text for the box at the top of the screen, and its colour
uint32_t logMarkText(char *text, size_t size) {
	if (logState == LOG_RECORDING) {
		uint32_t seconds = (millis() - logStartMs) / 1000;
		snprintf(text, size, "REC %lu:%02lu", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
		return logLost > 0 ? CAUTION_COLOUR : LINE_COLOUR;
	}
	snprintf(text, size, logState == LOG_STARTING ? "REC ..." : logState == LOG_NO_CARD ? "NO CARD" : "REC FAIL");
	return logState == LOG_STARTING ? LINE_COLOUR : WARNING_COLOUR;
}

// For the debug print
void logStatusPrint() {
	const char *states[] = { "off", "starting", "NO CARD", "recording", "FAILED" };
	Serial.printf("Logger %s %s, %lu frames written, %lu lost, %lu lost to the display, most waiting %lu, longest write %lu ms\n",
		states[logState], logName, (unsigned long)logFrames, (unsigned long)logLost, (unsigned long)displayLost,
		(unsigned long)logMostWaiting, (unsigned long)logLongestMs);
}

#endif
