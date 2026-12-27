/*****************************************************************************
 * NavData.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The active waypoint of the Pi EFIS's flight plan, from CAN, for the HSI
 * (HsiPage.ino). The same thing as the Pi's nav_can.py, which has the layout of
 * the frames; change both together (EFIS/tests/test_nav_can.py runs the two
 * together).
 *
 * The Pi does all the sums. When it says there is no waypoint, or has said
 * nothing for NAV_TIMEOUT_MS, nothing is kept: a distance that stands still
 * looks right (David: back to a plain heading indicator).
 *****************************************************************************/
#pragma once
#include <stdint.h>
#include <string.h>

const uint16_t ID_NAV_WAYPOINT = 0x4B0;		// the name
const uint16_t ID_NAV_COURSE = 0x4B1;		// the distance, course and distance off it
const uint16_t ID_NAV_BEARING = 0x4B2;
#define NAV_TIMEOUT_MS		3500

class NavData {
public:
	char waypoint[9] = "";
	float distance = 0;			// NM
	float course = 0;			// of the leg, degrees magnetic
	float bearing = 0;			// to the waypoint from here, degrees magnetic
	float crossTrack = 0;		// NM, positive: right of the course
	float fullScale = 5;		// of the CDI, NM
	bool to = true;				// TO the waypoint, or FROM

	void heard(uint16_t id, const uint8_t *b, uint32_t now) {
		if (id == ID_NAV_WAYPOINT) {
			memcpy(waypoint, b, 8);
			waypoint[8] = 0;
			for (char *c = waypoint; *c; c++) {
				if (*c < ' ' || *c > '~') *c = '?';
			}
			return;
		}
		if (id == ID_NAV_BEARING) {
			bearing = (int16_t)(b[0] | b[1] << 8) / 10.0f;
			return;
		}
		const int16_t tenths = b[2] | b[3] << 8;
		known = tenths >= 0 && tenths < 3600 && b[6] != 0 && waypoint[0] != 0;
		if (!known) return;
		heardAt = now;
		distance = (uint16_t)(b[0] | b[1] << 8) / 10.0f;
		course = tenths / 10.0f;
		crossTrack = (int16_t)(b[4] | b[5] << 8) / 100.0f;
		fullScale = b[6] * 0.05f;
		to = b[7] != 2;
	}

	bool valid(uint32_t now) const { return known && now - heardAt <= NAV_TIMEOUT_MS; }

	// Where the CDI's bar is, -1 to 1 of the full scale: right of the course it is on the left
	float deflection() const {
		const float d = -crossTrack / fullScale;
		return d < -1 ? -1 : d > 1 ? 1 : d;
	}

private:
	bool known = false;
	uint32_t heardAt = 0;
};
