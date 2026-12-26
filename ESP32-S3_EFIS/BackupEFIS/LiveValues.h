/*****************************************************************************
 * LiveValues.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The pitch offset, the altitude bug and the heading bug, the same on every
 * display and changed on any of them, in the air too: the rules only, nothing
 * about the flash, the page or the CAN bus. The same thing as the Pi's
 * live_values.py; change both together (EFIS/tests/test_live_values.py runs the
 * two against each other).
 *
 * All three go in one frame (0x498 + device, SETTINGS.md 7.6), at once when one
 * is changed, and after about 1 s with no such frame on the bus:
 *    0     which are set (bit 0 pitch offset, 1 altitude bug, 2 heading bug)
 *    1     which a person has just changed, the same bits
 *    2     pitch offset in 0.1 degree, + is up
 *    3     pitch offset's change number
 *    4-5   altitude bug in feet
 *    6-7   heading bug in degrees, 0 to 359
 * The last bug heard is used, but a frame that only repeats one cannot undo a
 * change just made here. The bugs are not kept without power. The pitch offset
 * is, by every display, so the later change number wins: the one changed last,
 * whichever display starts first (exactly 128 apart neither is later: the higher).
 *****************************************************************************/
#pragma once
#include <stdint.h>

const uint16_t ID_LIVE = 0x498;
const uint16_t ID_LIVE_LAST = 0x49F;
const uint32_t LIVE_LISTEN_MS = 2000;		// at the start, only listen for this long
const uint32_t LIVE_SILENCE_MS = 1000;		// then speak after this much silence, and a little more...
const uint32_t LIVE_SILENCE_STEP_MS = 20;	// ...for each device number, so two never speak together
const uint32_t LIVE_GAP_MS = 20;			// never more than 50 frames a second
const uint32_t LIVE_HOLD_MS = 500;			// a repeat cannot undo a change made here for this long

enum LiveItem { LIVE_PITCH, LIVE_ALTITUDE, LIVE_HEADING, LIVE_ITEMS };
const int LIVE_LOWEST[LIVE_ITEMS] = { -50, -1000, 0 };
const int LIVE_HIGHEST[LIVE_ITEMS] = { 50, 12500, 359 };
const int LIVE_PITCH_STEP = 5;				// 0.1 degree

class LiveValues {
public:
	int value[LIVE_ITEMS] = {};
	uint8_t set = 0;						// a bit for each
	uint8_t number = 0;						// the pitch offset's change number (kept with it)

	LiveValues(uint8_t device) : device(device) {}
	void setDevice(uint8_t d) { device = d; }

	uint16_t id() { return ID_LIVE + device; }
	bool isSet(int item) { return set & (1 << item); }

	// The pitch offset kept from before. (0 that nobody has changed is not set.)
	void load(int pitch, uint8_t n) {
		if (!usable(LIVE_PITCH, pitch)) return;
		value[LIVE_PITCH] = pitch;
		number = n;
		if (pitch != 0 || n != 0) set |= 1 << LIVE_PITCH;
	}

	// A person changed one here
	void change(int item, int v, uint32_t now) {
		if (!usable(item, v) || (isSet(item) && v == value[item])) return;
		value[item] = v;
		set |= 1 << item;
		changed |= 1 << item;
		held |= 1 << item;
		changedAt[item] = now;
		if (item == LIVE_PITCH) number = number == 255 ? 1 : number + 1;
	}

	// A frame from another display. Returns the ones it changed here, a bit for each.
	uint8_t heard(const uint8_t *b, uint32_t now) {
		const uint8_t theirs = b[0], fresh = b[1];
		const int v[LIVE_ITEMS] = { (int8_t)b[2], (int16_t)(b[4] | b[5] << 8), (int16_t)(b[6] | b[7] << 8) };
		if (theirs == 0 || theirs > 7) return 0;
		for (int i = 0; i < LIVE_ITEMS; i++) {
			if ((theirs & (1 << i)) && !usable(i, v[i])) return 0;
		}
		lastActivity = now;
		uint8_t taken = 0;
		for (int i = 0; i < LIVE_ITEMS; i++) {
			const uint8_t bit = 1 << i;
			if (!(theirs & bit)) {
				if (set & bit) speak = true;		// it does not know this one
				continue;
			}
			if ((held & bit) && now - changedAt[i] >= LIVE_HOLD_MS) held &= ~bit;
			const bool same = (set & bit) && v[i] == value[i];
			bool take;
			if (!(set & bit)) {
				take = true;
			} else if (i == LIVE_PITCH) {
				const uint8_t ahead = b[3] - number;
				take = (ahead > 0 && ahead < 128) || (ahead == 128 && b[3] > number) || (ahead == 0 && v[i] > value[i]);	// (changed on both at once: the higher)
				if (!take && !(same && ahead == 0)) speak = true;
			} else {
				take = !same && ((fresh & bit) || !(held & bit));
				if (!take && !same) changed |= bit;		// say the change again
			}
			if (!take) continue;
			value[i] = v[i];
			if (i == LIVE_PITCH) number = b[3];
			set |= bit;
			changed &= ~bit;
			held &= ~bit;
			taken |= bit;
		}
		return taken;
	}

	// Often: true when b is to be sent now
	bool due(uint32_t now, uint8_t *b) {
		if (set == 0) return false;
		const bool silent = now >= LIVE_LISTEN_MS && now - lastActivity >= LIVE_SILENCE_MS + device * LIVE_SILENCE_STEP_MS;
		if (!(changed || speak || silent) || (sent && now - lastSend < LIVE_GAP_MS)) return false;
		b[0] = set;
		b[1] = changed;
		b[2] = (uint8_t)(int8_t)value[LIVE_PITCH];
		b[3] = number;
		for (int i = LIVE_ALTITUDE; i <= LIVE_HEADING; i++) {
			b[i * 2 + 2] = value[i] & 0xFF;
			b[i * 2 + 3] = (value[i] >> 8) & 0xFF;
		}
		changed = 0;
		speak = false;
		sent = true;
		lastSend = lastActivity = now;
		return true;
	}

private:
	uint8_t device;
	uint8_t changed = 0;					// changed here and not sent yet
	uint8_t held = 0;						// changed here within LIVE_HOLD_MS
	uint32_t changedAt[LIVE_ITEMS] = {};
	bool speak = false;						// another display needs what is here
	bool sent = false;
	uint32_t lastSend = 0, lastActivity = 0;	// activity: a frame heard or sent

	static bool usable(int item, int v) {
		return v >= LIVE_LOWEST[item] && v <= LIVE_HIGHEST[item] && (item != LIVE_PITCH || v % LIVE_PITCH_STEP == 0);
	}
};
