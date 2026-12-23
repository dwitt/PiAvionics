/*****************************************************************************
 * CompassLink.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * Sends a compass calibration to the IMU, or tells it which one to use, and
 * watches for its answer. The other end is Sensors/Libraries/CompassStore; the
 * frames are in Protocol/can_messages.yaml (0x24 to the IMU, 0x88 from it). No
 * Arduino code here, so both ends can be tested together on the Mac.
 *
 * The IMU also says every second which calibration it uses. That counts as the
 * answer too, so a lost answer does no harm. With no answer the whole thing is
 * sent again, LINK_TRIES times.
 *****************************************************************************/
#pragma once
#include "MagBall.h"

#define LINK_NUMBERS		10
#define LINK_TRIES			3
#define LINK_ANSWER_MS		1500	// a save takes the IMU about 0.3 s
#define LINK_LOST_MS		3000	// no word from the IMU for this long: nothing is known about it

enum CalChoice { CAL_OFF = 0, CAL_OLD = 1, CAL_NEW = 2 };
enum LinkState { LINK_IDLE, LINK_BUSY, LINK_DONE, LINK_FAILED };

class CompassLink {
public:
	// Send the ball's calibration, to be stored and used. Needs FIT_ELLIPSOID.
	void save(const MagBall &ball) {
		float m[3][3];
		ball.correction(m);
		const float n[LINK_NUMBERS] = { ball.centre.x, ball.centre.y, ball.centre.z,
			m[0][0] * ball.radius, m[1][1] * ball.radius, m[2][2] * ball.radius,
			m[0][1] * ball.radius, m[0][2] * ball.radius, m[1][2] * ball.radius, ball.radius };
		memcpy(number, n, sizeof(number));
		crc = checksum((const uint8_t *)number, sizeof(number));
		start(CAL_NEW, true);
	}
	void choose(CalChoice choice) { start(choice, false); }

	// The next frame to send (0x24), if there is one. Call often; one frame at
	// a time, so the CAN controller's queue never fills.
	bool next(uint8_t *b, uint32_t ms) {
		if (state != LINK_BUSY) return false;
		if (step > lastStep()) {
			if (ms - sentTime < LINK_ANSWER_MS) return false;
			if (++tries >= LINK_TRIES) {
				state = LINK_FAILED;
				return false;
			}
			step = 0;
		}
		memset(b, 0, 8);
		if (saving && step < LINK_NUMBERS) {
			b[0] = 1;									// COMPASS_NUMBER
			b[1] = step;
			memcpy(b + 4, &number[step], 4);
		} else {
			uint16_t key = saving ? crc : 0xCA1B;		// COMPASS_CHOOSE_KEY
			b[0] = saving ? 2 : 3;						// COMPASS_SAVE, COMPASS_CHOOSE
			b[1] = wanted;
			b[2] = key & 0xFF;
			b[3] = key >> 8;
			sentTime = ms;
		}
		step++;
		return true;
	}

	// A frame from the IMU (0x88)
	void heard(const uint8_t *b, uint32_t ms) {
		inUse = (CalChoice)b[2];
		haveOld = b[3] & 1;
		haveNew = b[3] & 2;
		heardTime = ms;
		everHeard = true;
		if (state != LINK_BUSY || step <= lastStep()) return;		// (not all sent yet)
		uint16_t stored = (uint16_t)(b[4] | (b[5] << 8));
		if (inUse == wanted && (!saving || stored == crc)) {
			state = LINK_DONE;
		} else if (b[0] == (saving ? 2 : 3) && b[1] != 0) {
			problem = b[1];
			if (b[1] == 1) sentTime = ms - LINK_ANSWER_MS;			// some were lost: send them again now
			else state = LINK_FAILED;
		}
	}

	// Whether the IMU says which calibration it uses
	bool known(uint32_t ms) const { return everHeard && ms - heardTime < LINK_LOST_MS; }

	LinkState state = LINK_IDLE;
	bool saving = false;			// what was asked for last: a save, or a choice
	CalChoice wanted = CAL_OLD;
	int problem = 0;				// why it failed: 0 no answer, else CompassResult
	CalChoice inUse = CAL_OLD;
	bool haveOld = false, haveNew = false;

private:
	float number[LINK_NUMBERS];
	uint16_t crc = 0;
	int step = 0, tries = 0;
	uint32_t sentTime = 0, heardTime = 0;
	bool everHeard = false;

	int lastStep() const { return saving ? LINK_NUMBERS : 0; }
	void start(CalChoice choice, bool save) {
		wanted = choice;
		saving = save;
		step = tries = problem = 0;
		state = LINK_BUSY;
	}
	static uint16_t checksum(const uint8_t *bytes, int count) {
		uint16_t sum = 0xFFFF;
		for (int i = 0; i < count; i++) {
			sum ^= bytes[i];
			for (int bit = 0; bit < 8; bit++) sum = (sum & 1) ? (sum >> 1) ^ 0xA001 : sum >> 1;
		}
		return sum;
	}
};
