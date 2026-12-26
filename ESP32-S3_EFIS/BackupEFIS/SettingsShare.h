/*****************************************************************************
 * SettingsShare.h - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * Keeps groups of aircraft settings the same on every display (SETTINGS.md
 * sections 5 and 7, Protocol/can_messages.yaml 0x480 to 0x497). The rules
 * only: nothing about the screen, the flash or the CAN controller, so they
 * can be tested on the Mac. EFIS/settings_share.py is the same thing for the
 * Pi; change both together (EFIS/tests/test_settings_share.py runs the two
 * against each other).
 *
 * Any display can change any group. Each keeps its own copy, with
 *    version   one more at every change
 *    base      the version it last agreed with another display on
 * so version above base means changed here since then. Every display sends a
 * short summary of its groups in turn; one that finds it is behind asks for
 * the group and takes it; the one it asks counts that as agreed, so a second change
 * right after is not a disagreement. A group changed on two displays while they were
 * apart is not overwritten: both show that they differ, and the pilot
 * chooses. (The exception: four or more displays that were powered two and two,
 * each pair with its own change. The pair with the lower version can then take
 * the other's without asking.) A display with only its built-in values says so and never sends
 * them.
 *
 *    summary  0x480 + device: group, version (2), base (2), checksum (2),
 *                             flags. Just after a choice, flagged CHOICE: the
 *                             checksum of the copy that was not chosen in place
 *                             of the base (which is the version), so that only
 *                             that copy follows
 *    data     0x488 + device: group, piece, then piece 0: version (2), length,
 *                             checksum (2), layout; piece 1, 2 ...: 6 bytes
 *    request  0x490 + device: the groups wanted (a bit each, 2 bytes), the
 *                             device asked, 1 if the copy will be taken (0: only
 *                             to show how they differ), and its version (2)
 * Numbers are little endian. Times are in milliseconds.
 *****************************************************************************/
#pragma once
#include <stdint.h>
#include <string.h>

const uint16_t ID_SETTINGS_SUMMARY = 0x480;
const uint16_t ID_SETTINGS_DATA = 0x488;
const uint16_t ID_SETTINGS_REQUEST = 0x490;
const uint16_t ID_SETTINGS_LAST = 0x497;

// The devices: added to the IDs above (and to the first QNH, live values and
// times IDs). Round displays 1 to 4 are 3 to 6, 7 is spare, and 0 is nobody.
const uint8_t DEVICE_BACKUP = 1, DEVICE_PI = 2, DEVICE_ROUND = 3;
const uint8_t DEVICE_MASK = 7;
const int ROUND_DISPLAYS = 4;

const uint8_t SHARE_LAYOUT = 1;				// the layout of the groups' bytes
const uint8_t SHARE_MAX_LENGTH = 24;
const uint8_t SHARE_MAX_GROUPS = 16;
const uint8_t SHARE_HAS_COPY = 0x01, SHARE_DIFFERS = 0x02, SHARE_CHOICE = 0x04;	// the summary's flags
const uint32_t SHARE_SUMMARY_MS = 1000;		// one group's summary this often, in turn
const uint32_t SHARE_ASK_AGAIN_MS = 500;	// no answer: ask again
const uint8_t SHARE_ASK_TIMES = 3;			// (then not until its next summary)
// These two are longer than two rounds of the summaries (13 groups, one a second: a round is 13 s), so that one lost
// frame does not matter. Longer again if there are ever more than 14 groups
const uint32_t SHARE_DIFFERS_MS = 45000;	// the other not heard for this long: nothing to choose from
const uint32_t SHARE_CHOSEN_MS = 30000;		// the other has this long to follow a choice

// What to do about another device's copy
enum ShareAnswer { SHARE_NOTHING, SHARE_IN_STEP, SHARE_THEY_FOLLOW, SHARE_TAKE, SHARE_MISMATCH };

struct ShareCopy {			// what a summary says about a copy
	uint16_t version, base, checksum;
	bool choice;			// it was chosen instead of the copy with the checksum "over"
	uint16_t over;
};

struct ShareGroup {
	uint8_t number, length;
	bool (*good)(const uint8_t *);		// the checks of the group's values

	bool has;							// a person's settings, not only the built-in ones
	uint16_t version, base;
	uint8_t data[SHARE_MAX_LENGTH];
	bool save;							// changed: to be saved (the sketch clears it)
	uint8_t takenFrom;					// new values came from this device (the sketch clears it)

	bool differs;						// changed on two displays: the pilot must choose
	uint8_t theirDevice;
	ShareCopy theirs;
	bool haveTheirData;
	uint8_t theirData[SHARE_MAX_LENGTH];
	uint32_t differsAt;					// when their copy was last heard

	bool chosen;						// a choice was made here: the other's old copy, and when
	ShareCopy chosenOver;
	uint32_t chosenAt;

	uint8_t wantDevice;					// asked this device for its copy (0: nobody)
	ShareCopy wanted;
	uint32_t wantAt;
	uint8_t wantTimes;
	uint32_t pieces;					// a bit for each piece received
	uint8_t received[SHARE_MAX_LENGTH];

	bool sendSummary, sendData;
};

class SettingsShare {
public:
	typedef void (*Sender)(uint16_t id, const uint8_t *b);
	ShareGroup groups[SHARE_MAX_GROUPS] = {};
	int count = 0;

	SettingsShare(uint8_t device, Sender send) : device(device), send(send) {}
	void setDevice(uint8_t d) { device = d; }

	void add(uint8_t number, uint8_t length, bool (*good)(const uint8_t *)) {
		ShareGroup &g = groups[count++];
		g = {};
		g.number = number;
		g.length = length;
		g.good = good;
	}

	ShareGroup *find(uint8_t number) {
		for (int i = 0; i < count; i++) {
			if (groups[i].number == number) return &groups[i];
		}
		return NULL;
	}

	// At start up: the copy that was saved
	void load(uint8_t number, const uint8_t *data, uint16_t version, uint16_t base) {
		ShareGroup *g = find(number);
		if (!g || !g->good(data)) return;
		memcpy(g->data, data, g->length);
		g->version = version;
		g->base = base;
		g->has = true;
	}

	// Changed by a person on this display. False if the values are not good.
	bool edit(uint8_t number, const uint8_t *data) {
		ShareGroup *g = find(number);
		if (!g || !g->good(data)) return false;
		if (g->has && memcmp(g->data, data, g->length) == 0) return true;
		memcpy(g->data, data, g->length);
		g->version++;
		g->differs = false;		// (that was about the old values: the next summary asks again)
		g->has = true;
		g->save = g->sendSummary = true;
		return true;
	}

	// The two copies differ, and the pilot chose: this display's, or theirs
	bool choose(uint8_t number, bool useTheirs, uint32_t now) {
		ShareGroup *g = find(number);
		if (!g || !g->differs || !g->haveTheirData) return false;
		if (useTheirs) memcpy(g->data, g->theirData, g->length);
		g->version = g->base = later(g->version, g->theirs.version) + 1;
		g->differs = false;
		g->chosen = !useTheirs;
		g->chosenOver = g->theirs;
		g->chosenAt = now;
		g->save = g->sendSummary = true;
		return true;
	}

	// A frame from 0x480 to 0x497
	void heard(uint16_t id, const uint8_t *b, uint32_t now) {
		uint8_t from = id & DEVICE_MASK;
		uint16_t kind = id & ~DEVICE_MASK;
		if (from == device || from == 0) return;
		if (kind == ID_SETTINGS_REQUEST) {
			if (b[2] != device) return;
			for (int i = 0; i < count; i++) {
				ShareGroup &g = groups[i];
				if (!g.has || !(at(b, 0) >> g.number & 1)) continue;
				g.sendData = true;
				uint16_t taken = at(b, 4);			// this version, or one from just before another change here
				if (b[3] == 1 && taken > g.base && taken <= g.version && !g.differs) {	// agreed up to there
					g.base = taken;
					g.save = true;
				}
			}
			return;
		}
		ShareGroup *g = find(b[0]);
		if (!g) return;
		if (kind == ID_SETTINGS_SUMMARY) {
			bool choice = b[7] & SHARE_CHOICE;
			ShareCopy copy = { at(b, 1), choice ? at(b, 1) : at(b, 3), at(b, 5), choice, at(b, 3) };
			if (b[7] & SHARE_HAS_COPY) summaryHeard(*g, from, copy, now);
		} else if (kind == ID_SETTINGS_DATA) {
			pieceHeard(*g, from, b, now);
		}
	}

	// Often (once a frame): send what is due
	void service(uint32_t now) {
		if (count == 0) return;
		if (now - summaryAt >= SHARE_SUMMARY_MS) {
			summaryAt = now;
			groups[turn].sendSummary = true;
			turn = (turn + 1) % count;
		}
		bool sentData = false;
		for (int i = 0; i < count; i++) {
			ShareGroup &g = groups[i];
			if (g.differs && now - g.differsAt >= SHARE_DIFFERS_MS) g.differs = false;
			if (g.chosen && now - g.chosenAt >= SHARE_CHOSEN_MS) g.chosen = false;
			if (g.wantDevice && now - g.wantAt >= SHARE_ASK_AGAIN_MS) {
				if (g.wantTimes >= SHARE_ASK_TIMES) g.wantDevice = 0;
				else request(g, now);
			}
			if (g.sendSummary) {
				g.sendSummary = false;
				uint8_t b[8] = { g.number };
				put(b, 1, g.version);
				bool choice = g.chosen && g.version == g.base;
				put(b, 3, choice ? g.chosenOver.checksum : g.base);
				put(b, 5, g.has ? checksum(g.data, g.length) : 0);
				b[7] = (g.has ? SHARE_HAS_COPY : 0) | (g.differs ? SHARE_DIFFERS : 0) | (choice ? SHARE_CHOICE : 0);
				send(ID_SETTINGS_SUMMARY + device, b);
			}
			if (g.sendData && !sentData) {		// one group at a time: the controller's queue is short
				g.sendData = false;
				sentData = true;
				sendPieces(g);
			}
		}
	}

	// CRC-16 (CCITT, starting at 0xFFFF)
	static uint16_t checksum(const uint8_t *data, int length) {
		uint16_t crc = 0xFFFF;
		for (int i = 0; i < length; i++) {
			crc ^= (uint16_t)data[i] << 8;
			for (int bit = 0; bit < 8; bit++) crc = crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1;
		}
		return crc;
	}

private:
	uint8_t device;
	Sender send;
	uint32_t summaryAt = 0;
	int turn = 0;

	static uint16_t at(const uint8_t *b, int i) { return b[i] | (b[i + 1] << 8); }
	static void put(uint8_t *b, int i, uint16_t v) { b[i] = v & 0xFF; b[i + 1] = v >> 8; }
	static uint16_t later(uint16_t a, uint16_t b) { return a > b ? a : b; }

	ShareAnswer decide(const ShareGroup &g, const ShareCopy &o) {
		if (!g.has) return SHARE_TAKE;
		if (o.checksum == checksum(g.data, g.length)) return SHARE_IN_STEP;
		bool changedHere = g.version != g.base, changedThere = o.version != o.base;
		// a choice between the two, made on either display
		if (o.choice && o.over == checksum(g.data, g.length) && o.version > g.version) return SHARE_TAKE;
		if (g.chosen && o.checksum == g.chosenOver.checksum && o.version == g.chosenOver.version) return SHARE_THEY_FOLLOW;
		// one follows from the other
		if (!changedHere && o.version > g.version && o.base >= g.version) return SHARE_TAKE;
		if (!changedThere && g.version > o.version && g.base >= o.version) return SHARE_THEY_FOLLOW;
		return SHARE_MISMATCH;
	}

	void summaryHeard(ShareGroup &g, uint8_t from, const ShareCopy &o, uint32_t now) {
		ShareAnswer answer = decide(g, o);
		if ((answer == SHARE_IN_STEP || answer == SHARE_THEY_FOLLOW) && g.differs && from == g.theirDevice) g.differs = false;
		if (answer == SHARE_IN_STEP) {
			uint16_t version = later(g.version, o.version);
			if (g.version != version || g.base != version) {
				g.version = g.base = version;
				g.save = true;
			}
		} else if (answer == SHARE_TAKE) {
			ask(g, from, o, now);
		} else if (answer == SHARE_MISMATCH) {
			if (g.differs && from != g.theirDevice) return;		// one at a time: the first, for as long as it is heard
			if (!g.differs || !same(g.theirs, o)) g.haveTheirData = false;
			g.differs = true;
			g.theirDevice = from;
			g.theirs = o;
			g.differsAt = now;
			if (!g.haveTheirData) ask(g, from, o, now);
		}
	}

	static bool same(const ShareCopy &a, const ShareCopy &b) { return a.version == b.version && a.checksum == b.checksum; }

	void ask(ShareGroup &g, uint8_t from, const ShareCopy &o, uint32_t now) {
		if (g.wantDevice && same(g.wanted, o)) return;		// already asked, this one or another with the same
		g.wantDevice = from;
		g.wanted = o;
		g.wantTimes = 0;
		request(g, now);
	}

	void request(ShareGroup &g, uint32_t now) {
		g.wantAt = now;
		g.wantTimes++;
		g.pieces = 0;
		uint8_t b[8] = {};
		put(b, 0, 1 << g.number);
		b[2] = g.wantDevice;
		b[3] = decide(g, g.wanted) == SHARE_TAKE;
		put(b, 4, g.wanted.version);
		send(ID_SETTINGS_REQUEST + device, b);
	}

	void sendPieces(const ShareGroup &g) {
		uint8_t b[8] = { g.number, 0 };
		put(b, 2, g.version);
		b[4] = g.length;
		put(b, 5, checksum(g.data, g.length));
		b[7] = SHARE_LAYOUT;
		send(ID_SETTINGS_DATA + device, b);
		for (int piece = 1; (piece - 1) * 6 < g.length; piece++) {
			uint8_t d[8] = { g.number, (uint8_t)piece };
			for (int i = 0; i < 6 && (piece - 1) * 6 + i < g.length; i++) d[2 + i] = g.data[(piece - 1) * 6 + i];
			send(ID_SETTINGS_DATA + device, d);
		}
	}

	void pieceHeard(ShareGroup &g, uint8_t from, const uint8_t *b, uint32_t now) {
		if (g.wantDevice != from) return;
		int last = (g.length + 5) / 6;				// the number of its last piece
		if (b[1] == 0) {
			g.pieces = (at(b, 2) == g.wanted.version && at(b, 5) == g.wanted.checksum && b[4] == g.length &&
				b[7] == SHARE_LAYOUT) ? 1 : 0;
			return;
		}
		if (!(g.pieces & 1) || b[1] > last) return;
		for (int i = 0; i < 6 && (b[1] - 1) * 6 + i < g.length; i++) g.received[(b[1] - 1) * 6 + i] = b[2 + i];
		g.pieces |= 1UL << b[1];
		if (g.pieces != (2UL << last) - 1) return;

		// The whole group: what to do is worked out again, this copy may have changed meanwhile
		g.wantDevice = 0;
		if (checksum(g.received, g.length) != g.wanted.checksum || !g.good(g.received)) return;
		ShareAnswer answer = decide(g, g.wanted);
		if (answer == SHARE_TAKE) {
			memcpy(g.data, g.received, g.length);
			g.version = g.base = g.wanted.version;
			g.has = true;
			g.differs = g.chosen = false;
			g.takenFrom = from;
			g.save = g.sendSummary = true;
		} else if (answer == SHARE_MISMATCH && g.differs && g.theirDevice == from && same(g.theirs, g.wanted)) {
			memcpy(g.theirData, g.received, g.length);
			g.haveTheirData = true;
		}
	}
};
