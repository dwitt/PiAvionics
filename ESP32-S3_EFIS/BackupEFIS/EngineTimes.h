/*****************************************************************************
 * EngineTimes.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The engine hours, the oil change and the flight time, the same on every
 * display: the rules only, nothing about the flash, the page or the CAN bus.
 * The same thing as the Pi's engine_times.py; change both together
 * (EFIS/tests/test_engine_times.py runs the two against each other).
 *
 * Every display counts for itself, and sends what it has every 10 s and after a
 * change (0x4A0 + device, SETTINGS.md 7.7):
 *    0-2   engine time in minutes
 *    3     set number: one more each time a person types the hours in
 *    4-5   the engine time at the last oil change, in 0.1 h
 *    6-7   flight time in seconds; 65535: just set back to 0 by a person
 * The more minutes win, so a display that was off or is new catches up. Typed
 * in hours can be fewer, so a later set number wins before that. Set number 0 is
 * never set: any other wins over it. (A display from the bench can hold a later one
 * than the aircraft's: clear it before fitting it, SETTINGS.md 7.7.) The later oil
 * change wins. A display that starts takes the flight time from the others.
 *****************************************************************************/
#pragma once
#include <stdint.h>

const uint16_t ID_TIMES = 0x4A0;
const uint16_t ID_TIMES_LAST = 0x4A7;
const uint32_t TIMES_SEND_MS = 10000;
const uint32_t TIMES_AGAIN_MS = 1000;		// flight time set back to 0: said twice, in case one is lost
const uint32_t TIMES_START_MS = 25000;		// the flight time is taken from the others this long after the start
const uint32_t TIMES_MOST = 65000;			// 6500.0 hours, in 0.1 h (the oil change has two bytes)
const uint16_t TIMES_FLIGHT_RESET = 0xFFFF;

class EngineTimes {
public:
	uint32_t seconds = 0;			// the engine time (kept)
	uint8_t setNumber = 0;			// (kept)
	uint16_t oilChangedAt = 0;		// in 0.1 h of engine time (kept)
	uint32_t flightMs = 0;
	bool save = false;				// to be kept (the sketch clears it)

	EngineTimes(uint8_t device, uint32_t saveSeconds) : device(device), saveSeconds(saveSeconds) {}

	void setDevice(uint8_t d) { device = d; }

	void load(uint32_t s, uint8_t set, uint16_t oil) {
		if (s > TIMES_MOST * 360 || oil > s / 360) return;
		seconds = s;
		setNumber = set;
		oilChangedAt = oil;
	}

	// Often: the time gone by, and whether it counts for each
	void count(uint32_t ms, bool counting, bool flying) {
		if (flying) flightMs += ms;
		if (counting) {
			partMs += ms;
			uint32_t whole = partMs / 1000;
			partMs %= 1000;
			if (seconds + whole > TIMES_MOST * 360) whole = 0;
			seconds += whole;
			unsaved += whole;
		}
		if (unsaved >= saveSeconds || (unsaved > 0 && !counting)) keep();		// (it has just stopped)
	}

	// The hours a person typed in, in 0.1 h. The hours since the oil change stay as they are
	bool setHours(uint32_t tenths) {
		if (tenths > TIMES_MOST) return false;
		uint32_t since = seconds / 360 - oilChangedAt;
		seconds = tenths * 360;
		partMs = 0;
		oilChangedAt = tenths > since ? tenths - since : 0;
		setNumber = setNumber == 255 ? 1 : setNumber + 1;		// (0: never set)
		sendNow = true;
		keep();
		return true;
	}

	void oilChanged() {
		oilChangedAt = seconds / 360;
		sendNow = true;
		keep();
	}

	void resetFlight() {
		flightMs = 0;
		resetFrames = 2;
		sendNow = true;
	}

	// Another display's frame
	void heard(const uint8_t *b, uint32_t now) {
		uint32_t minutes = b[0] | (b[1] << 8) | ((uint32_t)b[2] << 16);
		uint16_t oil = b[4] | (b[5] << 8), flight = b[6] | (b[7] << 8);
		if (minutes > TIMES_MOST * 6 || oil > minutes / 6) return;		// (not possible)
		bool same = b[3] == setNumber;
		if (!same && laterSet(b[3], setNumber)) {
			seconds = minutes * 60;
			partMs = 0;
			setNumber = b[3];
			oilChangedAt = oil;
			keep();
		} else if (same) {
			if (minutes > seconds / 60) {
				unsaved += minutes * 60 - seconds;		// (kept with the next that are counted)
				seconds = minutes * 60;
				partMs = 0;
			}
			if (oil > oilChangedAt) {
				oilChangedAt = oil;
				keep();
			}
		}
		if (flight == TIMES_FLIGHT_RESET) {
			flightMs = 0;
		} else if (now < TIMES_START_MS && resetFrames == 0 && flight * 1000u > flightMs) {
			flightMs = flight * 1000u;
		}
	}

	// Often, with the time since the start: true when b is to be sent
	bool due(uint32_t now, uint8_t *b) {
		if (!sendNow && now - sentAt < (resetFrames ? TIMES_AGAIN_MS : TIMES_SEND_MS)) return false;
		sendNow = false;
		sentAt = now;
		uint32_t minutes = seconds / 60, flight = flightMs / 1000;
		if (flight >= TIMES_FLIGHT_RESET) flight = TIMES_FLIGHT_RESET - 1;
		if (resetFrames) {
			resetFrames--;
			flight = TIMES_FLIGHT_RESET;
		}
		b[0] = minutes & 0xFF; b[1] = minutes >> 8 & 0xFF; b[2] = minutes >> 16;
		b[3] = setNumber;
		b[4] = oilChangedAt & 0xFF; b[5] = oilChangedAt >> 8;
		b[6] = flight & 0xFF; b[7] = flight >> 8;
		return true;
	}

	uint16_t id() const { return ID_TIMES + device; }
	float hours() const { return seconds / 3600.0f; }
	float hoursToOilChange(int interval) const { return ((oilChangedAt + interval * 10) * 360.0f - seconds) / 3600.0f; }

private:
	uint8_t device;
	uint32_t saveSeconds;
	uint32_t partMs = 0, unsaved = 0, sentAt = 0;
	uint8_t resetFrames = 0;
	bool sendNow = true;			// (at the start too)

	// Is set number a, another than b, the later one? (Exactly 128 apart neither is: the higher)
	static bool laterSet(uint8_t a, uint8_t b) {
		if (a == 0 || b == 0) return b == 0;
		uint8_t ahead = a - b;
		return ahead < 128 || (ahead == 128 && a > b);
	}

	void keep() {
		unsaved = 0;
		save = true;
	}
};
