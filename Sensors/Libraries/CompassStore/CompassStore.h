/*****************************************************************************
 * CompassStore.h - the IMU's compass calibrations, and which one is used
 *
 * Two slots, each with a calibration, when it was made, how good its fit was and
 * a number that goes up with every save. One slot is used, or none:
 *     OFF      the readings as they are
 *     1 or 2   the calibration in that slot
 * The slot in use is never written: a new calibration goes into the other one and
 * is then used, so the one before it is always there to go back to.
 *
 * Up to 1.0.0 there was one place for a calibration from the display (bytes 256 to
 * 323) next to the MotionCal one (Sensor_Calibration library, bytes 60 to 147). With
 * both slots empty they are copied, MotionCal to slot 1 and the other to slot 2, and
 * the same one stays in use. The old places are never written, so older software
 * still finds what it left there.
 *
 * The commands come over CAN (Protocol/can_messages.yaml, 0x24). A calibration is
 * twelve parts of 4 bytes, one in each frame, then SAVE with their CRC: a frame that
 * was lost, or one from somewhere else, can never change what is stored.
 *
 * No Arduino code here, so it can be tested on the Mac. Memory is anything with
 * uint8_t read(uint16_t address) and bool write(uint16_t address, uint8_t value).
 *****************************************************************************/
#ifndef COMPASS_STORE_H
#define COMPASS_STORE_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#define COMPASS_STORE_VERSION "1.0.1"

#define COMPASS_SLOTS			2
#define COMPASS_CHOICE_ADDRESS	352		// 'C' 'U', the choice, the choice inverted
#define COMPASS_SLOT_ADDRESS	384		// slot 1, and slot 2 64 bytes on: 'C' 'S', the twelve parts, the number, CRC
#define COMPASS_SLOT_SPACING	64
#define COMPASS_1_0_0_NEW		256		// where 1.0.0 kept its calibration: 'C' 'N', the ten numbers, CRC
#define COMPASS_1_0_0_CHOICE	320		// and its choice: 'C' 'H', the choice, the choice inverted

#define COMPASS_NUMBERS			10
#define COMPASS_PARTS			12		// the ten numbers, then year - 2000, month, day, hour, then fit, 0, 0, 0
#define COMPASS_DATA_BYTES		(4 * COMPASS_PARTS)
#define COMPASS_RECORD_BYTES	(2 + COMPASS_DATA_BYTES + 2 + 2)

enum CompassChoice { COMPASS_OFF = 0, COMPASS_SLOT_1 = 1, COMPASS_SLOT_2 = 2 };

// Byte 0 of a command (0x24) and of the answer (0x88)
enum CompassCommand {
	COMPASS_STATUS = 0,			// answer only: sent every second while the compass data is asked for
	COMPASS_PART = 1,			// byte 1: which part (0-11), bytes 4-7: the part
	COMPASS_SAVE = 2,			// byte 1: the slot, bytes 2-3: the CRC of the twelve parts. Stores them and uses them
	COMPASS_CHOOSE = 3,			// byte 1: the choice, bytes 2-3: COMPASS_KEY
	COMPASS_KEEP_SENDING = 4,	// byte 1: groups of extra data, bytes 2-3: COMPASS_KEY (ExtraData.h)
	COMPASS_ABOUT_SLOT_1 = 5,	// answer only, with the status: what is in a slot
	COMPASS_ABOUT_SLOT_2 = 6
};
#define COMPASS_KEY				0xCA1B

// Byte 1 of the answer
enum CompassResult { COMPASS_OK = 0, COMPASS_INCOMPLETE = 1, COMPASS_NOT_SENSIBLE = 2, COMPASS_NOT_STORED = 3, COMPASS_NOT_THERE = 4,
	COMPASS_MOVING = 5, COMPASS_IN_USE = 6 };

// The fit, in 0.1 %. A calibration that is saved must have one, 1 to 254.
#define COMPASS_FIT_UNKNOWN		0		// copied from where 1.0.0 kept it
#define COMPASS_FIT_MOTIONCAL	255		// made with MotionCal

inline uint16_t compassCrc(const uint8_t *bytes, int count) {
	uint16_t crc = 0xFFFF;
	for (int i = 0; i < count; i++) {
		crc ^= bytes[i];
		for (int bit = 0; bit < 8; bit++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
	}
	return crc;
}

struct CompassSlot {
	bool valid = false;
	// [0-2] the centre (uT), [3-8] the matrix xx, yy, zz, xy, xz, yz, [9] the field strength (uT).
	// calibrated = matrix x (reading - centre)
	float number[COMPASS_NUMBERS];
	uint8_t date[4] = {0, 0, 0, 0};		// year - 2000, month, day, hour (UTC). All 0: not known
	uint8_t fit = COMPASS_FIT_UNKNOWN;
	uint16_t count = 0;					// 1 for the first calibration, 2 for the next
	uint16_t crc = 0;					// of the twelve parts, as sent with the save
};

template <class Memory> class CompassStore {
public:
	explicit CompassStore(Memory &memory) : _memory(memory) {}

	// Read the slots and the choice. motionCal: its ten numbers in our order, or NULL if there are none.
	void load(const float *motionCal) {
		for (int s = 0; s < COMPASS_SLOTS; s++) readSlot(s, _slot[s]);
		const bool chosen = readChoice(COMPASS_CHOICE_ADDRESS, 'U', _choice);
		// The choice is written last, so without one a copy may have been cut short: it is finished now. Not when
		// there has been a save since (then the choice itself was cut short).
		const bool saved = _slot[0].count > 2 || _slot[1].count > 2;
		if ((!_slot[0].valid && !_slot[1].valid) || (!chosen && !saved)) copyOld(motionCal);
		else if (!chosen) _choice = newest();
	}

	// The one used: a chosen slot with nothing good in it falls back to the other one
	CompassChoice inUse() const {
		if (_choice == COMPASS_OFF || valid(_choice)) return _choice;
		const CompassChoice other = _choice == COMPASS_SLOT_1 ? COMPASS_SLOT_2 : COMPASS_SLOT_1;
		return valid(other) ? other : COMPASS_OFF;
	}
	const CompassSlot &slot(int number) const { return _slot[number - 1]; }		// 1 or 2
	bool copied() const { return _copied; }										// this start copied the old places

	// The calibration in use on a reading, uT
	void apply(float *m) const {
		const CompassChoice used = inUse();
		if (used == COMPASS_OFF) return;
		const float *n = slot(used).number, *k = n + 3;
		const float x = m[0] - n[0], y = m[1] - n[1], z = m[2] - n[2];
		m[0] = k[0] * x + k[3] * y + k[4] * z;
		m[1] = k[3] * x + k[1] * y + k[5] * z;
		m[2] = k[4] * x + k[5] * y + k[2] * z;
	}

	// A command frame, 8 bytes. Returns true if an answer should be sent. "moving": nothing may be changed now.
	// "changed" is set when the compass changed: the heading must then start again. A save takes about 0.3 s.
	bool command(const uint8_t *b, bool moving, bool &changed) {
		changed = false;
		const uint16_t key = (uint16_t)(b[2] | (b[3] << 8));
		if (b[0] == COMPASS_PART) {
			if (b[1] < COMPASS_PARTS) {
				memcpy(_incoming + 4 * b[1], b + 4, 4);
				_arrived |= 1 << b[1];
			}
			return false;
		}
		const CompassChoice before = inUse();
		if (b[0] == COMPASS_SAVE && (b[1] == COMPASS_SLOT_1 || b[1] == COMPASS_SLOT_2)) {
			_answered = b[0];
			bool stored = false;
			_result = moving ? COMPASS_MOVING : save((CompassChoice)b[1], key, stored);
			if (_result != COMPASS_INCOMPLETE) _arrived = 0;
			changed = stored || inUse() != before;
			return true;
		}
		if (b[0] == COMPASS_CHOOSE && key == COMPASS_KEY && b[1] <= COMPASS_SLOTS) {
			_answered = b[0];
			const CompassChoice wanted = (CompassChoice)b[1];
			if (moving) _result = COMPASS_MOVING;
			else if (wanted != COMPASS_OFF && !valid(wanted)) _result = COMPASS_NOT_THERE;
			else _result = choose(wanted) ? COMPASS_OK : COMPASS_NOT_STORED;
			changed = inUse() != before;
			return true;
		}
		return false;
	}

	// The answer frame: to a command, or (status) every second. sending: the groups of extra data being sent.
	void answer(uint8_t *b, bool status, uint8_t sending) const {
		const CompassChoice used = inUse();
		const uint16_t crc = used == COMPASS_OFF ? 0 : slot(used).crc;
		b[0] = status ? (uint8_t)COMPASS_STATUS : _answered;
		b[1] = status ? (uint8_t)COMPASS_OK : (uint8_t)_result;
		b[2] = used;
		b[3] = (_slot[0].valid ? 1 : 0) | (_slot[1].valid ? 2 : 0);
		b[4] = crc & 0xFF;
		b[5] = crc >> 8;
		b[6] = sending;
		b[7] = 0;
	}

	// What is in a slot (1 or 2): another kind of 0x88 frame, sent with the status
	void about(uint8_t *b, int number) const {
		const CompassSlot &s = slot(number);
		memset(b, 0, 8);
		b[0] = number == COMPASS_SLOT_2 ? COMPASS_ABOUT_SLOT_2 : COMPASS_ABOUT_SLOT_1;
		if (s.valid) {
			memcpy(b + 1, s.date, 4);
			b[5] = s.fit;
			b[6] = s.count & 0xFF;
			b[7] = s.count >> 8;
		}
	}

	// Could these be a real calibration? (comparisons with NAN are false)
	static bool sensible(const float *n) {
		for (int i = 0; i < 3; i++) if (!(fabsf(n[i]) < 300)) return false;
		for (int i = 3; i < 6; i++) if (!(n[i] > 0.5f && n[i] < 2)) return false;
		for (int i = 6; i < 9; i++) if (!(fabsf(n[i]) < 0.4f)) return false;
		return n[9] >= 20 && n[9] <= 90;
	}
	// A real date and hour, or all 0 for not known
	static bool sensibleDate(const uint8_t *d) {
		if (!d[0] && !d[1] && !d[2] && !d[3]) return true;
		return d[0] < 100 && d[1] >= 1 && d[1] <= 12 && d[2] >= 1 && d[2] <= 31 && d[3] < 24;
	}

private:
	Memory &_memory;
	CompassSlot _slot[COMPASS_SLOTS];
	CompassChoice _choice = COMPASS_OFF;
	bool _copied = false;
	uint8_t _incoming[COMPASS_DATA_BYTES];
	uint16_t _arrived = 0;			// a bit for each part received
	uint8_t _answered = 0;
	CompassResult _result = COMPASS_OK;

	bool valid(CompassChoice slotNumber) const { return _slot[slotNumber - 1].valid; }
	CompassChoice newest() const {
		if (!_slot[0].valid && !_slot[1].valid) return COMPASS_OFF;
		if (!_slot[0].valid) return COMPASS_SLOT_2;
		return _slot[1].valid && _slot[1].count > _slot[0].count ? COMPASS_SLOT_2 : COMPASS_SLOT_1;
	}

	static void pack(const CompassSlot &s, uint8_t *data) {
		memset(data, 0, COMPASS_DATA_BYTES);
		memcpy(data, s.number, sizeof(s.number));
		memcpy(data + 40, s.date, 4);
		data[44] = s.fit;
	}
	static void unpack(const uint8_t *data, CompassSlot &s) {
		memcpy(s.number, data, sizeof(s.number));
		memcpy(s.date, data + 40, 4);
		s.fit = data[44];
		s.crc = compassCrc(data, COMPASS_DATA_BYTES);
	}

	bool readSlot(int index, CompassSlot &s) {
		uint8_t b[COMPASS_RECORD_BYTES];
		const int crcAt = COMPASS_RECORD_BYTES - 2;
		for (int i = 0; i < COMPASS_RECORD_BYTES; i++) b[i] = _memory.read(COMPASS_SLOT_ADDRESS + index * COMPASS_SLOT_SPACING + i);
		const uint16_t sum = compassCrc(b, crcAt);
		s.valid = false;
		if (b[0] != 'C' || b[1] != 'S' || b[crcAt] != (sum & 0xFF) || b[crcAt + 1] != (sum >> 8)) return false;
		unpack(b + 2, s);
		s.count = (uint16_t)(b[crcAt - 2] | (b[crcAt - 1] << 8));
		s.valid = sensible(s.number) && sensibleDate(s.date);
		return s.valid;
	}

	// Write a slot and read it back. What is in _slot afterwards is what is really stored.
	bool writeSlot(int index, const uint8_t *data, uint16_t count) {
		uint8_t b[COMPASS_RECORD_BYTES] = {'C', 'S'};
		const int crcAt = COMPASS_RECORD_BYTES - 2;
		memcpy(b + 2, data, COMPASS_DATA_BYTES);
		b[crcAt - 2] = count & 0xFF;
		b[crcAt - 1] = count >> 8;
		const uint16_t sum = compassCrc(b, crcAt);
		b[crcAt] = sum & 0xFF;
		b[crcAt + 1] = sum >> 8;
		for (int i = 0; i < COMPASS_RECORD_BYTES; i++) _memory.write(COMPASS_SLOT_ADDRESS + index * COMPASS_SLOT_SPACING + i, b[i]);
		return readSlot(index, _slot[index]) && _slot[index].count == count && _slot[index].crc == compassCrc(data, COMPASS_DATA_BYTES);
	}

	CompassResult save(CompassChoice wanted, uint16_t crc, bool &stored) {
		if (_arrived != (1 << COMPASS_PARTS) - 1 || compassCrc(_incoming, COMPASS_DATA_BYTES) != crc) return COMPASS_INCOMPLETE;
		CompassSlot s;
		unpack(_incoming, s);
		if (!sensible(s.number) || !sensibleDate(s.date) || s.fit == COMPASS_FIT_UNKNOWN || s.fit == COMPASS_FIT_MOTIONCAL) return COMPASS_NOT_SENSIBLE;
		if (wanted == inUse()) return slot(wanted).crc == crc ? COMPASS_OK : COMPASS_IN_USE;	// (the answer was lost: sent again)
		const uint16_t count = (_slot[0].count > _slot[1].count ? _slot[0].count : _slot[1].count) + 1;
		if (!writeSlot(wanted - 1, _incoming, count) || !choose(wanted)) return COMPASS_NOT_STORED;
		stored = true;
		return COMPASS_OK;
	}

	bool readChoice(uint16_t address, uint8_t letter, CompassChoice &choice) {
		uint8_t c[4];
		for (int i = 0; i < 4; i++) c[i] = _memory.read(address + i);
		if (c[0] != 'C' || c[1] != letter || c[2] > COMPASS_SLOTS || c[3] != (uint8_t)~c[2]) return false;
		choice = (CompassChoice)c[2];
		return true;
	}

	bool choose(CompassChoice choice) {
		const uint8_t b[4] = {'C', 'U', (uint8_t)choice, (uint8_t)~choice};
		bool stored = true;
		for (int i = 0; i < 4; i++) {
			if (_memory.read(COMPASS_CHOICE_ADDRESS + i) == b[i]) continue;		// no wear for nothing
			_memory.write(COMPASS_CHOICE_ADDRESS + i, b[i]);
			if (_memory.read(COMPASS_CHOICE_ADDRESS + i) != b[i]) stored = false;
		}
		if (stored) _choice = choice;
		return stored;
	}

	// Fill the empty slots from the places used up to 1.0.0. The choice there had the same numbers: 0 none,
	// 1 MotionCal (also when nothing was ever chosen), 2 the one from the display. If a slot cannot be written the
	// calibration is still used, and the next start tries again.
	void copyOld(const float *motionCal) {
		if (!_slot[0].valid && motionCal && sensible(motionCal)) copyOne(0, motionCal, COMPASS_FIT_MOTIONCAL, 1);
		uint8_t b[4 * COMPASS_NUMBERS + 4];
		for (int i = 0; i < (int)sizeof(b); i++) b[i] = _memory.read(COMPASS_1_0_0_NEW + i);
		float n[COMPASS_NUMBERS];
		memcpy(n, b + 2, sizeof(n));
		const uint16_t sum = compassCrc(b + 2, sizeof(n));
		if (!_slot[1].valid && b[0] == 'C' && b[1] == 'N' && b[42] == (sum & 0xFF) && b[43] == (sum >> 8) && sensible(n)) copyOne(1, n, COMPASS_FIT_UNKNOWN, 2);
		if (!_slot[0].valid && !_slot[1].valid) return;
		CompassChoice choice = COMPASS_SLOT_1;
		readChoice(COMPASS_1_0_0_CHOICE, 'H', choice);
		if (choice != COMPASS_OFF && !valid(choice)) choice = newest();
		choose(choice);
		_choice = choice;
	}
	void copyOne(int index, const float *numbers, uint8_t fit, uint16_t count) {
		_copied = true;
		CompassSlot s;
		memcpy(s.number, numbers, sizeof(s.number));
		s.fit = fit;
		uint8_t data[COMPASS_DATA_BYTES];
		pack(s, data);
		if (writeSlot(index, data, count)) return;
		s.count = count;
		s.crc = compassCrc(data, COMPASS_DATA_BYTES);
		s.valid = true;
		_slot[index] = s;
	}
};

#endif
