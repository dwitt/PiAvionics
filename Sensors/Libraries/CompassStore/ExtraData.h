/*****************************************************************************
 * ExtraData.h - which groups of extra data the IMU sends just now
 *
 * The IMU starts with none. A display that wants some asks once a second (0x24,
 * COMPASS_KEEP_SENDING), and a group stops EXTRA_DATA_MS after it was last asked
 * for: a display that fails or is unplugged cannot leave it on. Each group has its
 * own time, so two displays can ask for different ones. Never stored.
 *
 * No Arduino code here, so it can be tested on the Mac.
 *****************************************************************************/
#ifndef EXTRA_DATA_H
#define EXTRA_DATA_H

#include "CompassStore.h"

#define EXTRA_COMPASS	0x01	// 0x86, 0x87 (20 a second each) and 0x88 (3 a second)
#define EXTRA_MOTION	0x02	// 0x84, 0x85 (100 a second each)
#define EXTRA_GROUPS	2
#define EXTRA_DATA_MS	3000

class ExtraData {
public:
	// A command frame (0x24), 8 bytes. Returns true if it was a request for extra data.
	bool command(const uint8_t *b, uint32_t ms) {
		if (b[0] != COMPASS_KEEP_SENDING) return false;
		if ((b[2] | (b[3] << 8)) != COMPASS_KEY) return true;
		for (int i = 0; i < EXTRA_GROUPS; i++) {
			if (!(b[1] & (1 << i))) continue;
			_on |= 1 << i;
			_asked[i] = ms;
		}
		return true;
	}

	// The groups to send now. Call often: a group that ran out is forgotten here.
	uint8_t groups(uint32_t ms) {
		for (int i = 0; i < EXTRA_GROUPS; i++) if (ms - _asked[i] >= EXTRA_DATA_MS) _on &= ~(1 << i);
		return _on;
	}

private:
	uint8_t _on = 0;
	uint32_t _asked[EXTRA_GROUPS] = {0, 0};
};

#endif
