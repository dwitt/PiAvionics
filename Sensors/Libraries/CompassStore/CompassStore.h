/*****************************************************************************
 * CompassStore.h - the IMU's compass calibrations, and which one is used
 *
 * The old calibration (MotionCal, Sensor_Calibration library) stays where it
 * is in the EEPROM, bytes 60 to 127, and is never written here. The new one,
 * made on the round display's compass page from readings with no calibration,
 * has its own place, and so has the choice between them:
 *     OFF   the readings as they are
 *     OLD   the MotionCal calibration (also when nothing was ever chosen)
 *     NEW   the one from the display
 * The gyro and accelerometer zeros of the old one are used whatever is chosen.
 *
 * The commands come over CAN (Protocol/can_messages.yaml, 0x24) and are only
 * listened to in a RAW_DATA build. A calibration is ten numbers, one in each
 * frame, then SAVE with their CRC: a frame that was lost, or one from somewhere
 * else, can never change what is stored.
 *
 * No Arduino code here, so it can be tested on the Mac. Memory is anything with
 * uint8_t read(uint16_t address) and bool write(uint16_t address, uint8_t value).
 *****************************************************************************/
#ifndef COMPASS_STORE_H
#define COMPASS_STORE_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#define COMPASS_STORE_VERSION "1.0.0"

#define COMPASS_NEW_ADDRESS		256		// 'C' 'N', the ten numbers, CRC: 44 bytes
#define COMPASS_CHOICE_ADDRESS	320		// 'C' 'H', the choice, the choice inverted
#define COMPASS_NUMBERS			10

enum CompassChoice { COMPASS_OFF = 0, COMPASS_OLD = 1, COMPASS_NEW = 2 };

// Byte 0 of a command (0x24) and of the answer (0x88)
enum CompassCommand {
	COMPASS_STATUS = 0,			// answer only: sent every second
	COMPASS_NUMBER = 1,			// byte 1: which number, bytes 4-7: the number (float)
	COMPASS_SAVE = 2,			// bytes 2-3: the CRC of the ten numbers. Stores them and uses them
	COMPASS_CHOOSE = 3			// byte 1: the choice, bytes 2-3: COMPASS_CHOOSE_KEY
};
#define COMPASS_CHOOSE_KEY		0xCA1B

// Byte 1 of the answer
enum CompassResult { COMPASS_OK = 0, COMPASS_INCOMPLETE = 1, COMPASS_NOT_SENSIBLE = 2, COMPASS_NOT_STORED = 3, COMPASS_NOT_THERE = 4 };

// number[0-2] the centre (uT), [3-8] the matrix xx, yy, zz, xy, xz, yz, [9] the field strength (uT).
// calibrated = matrix x (reading - centre)
inline uint16_t compassCrc(const uint8_t *bytes, int count) {
	uint16_t crc = 0xFFFF;
	for (int i = 0; i < count; i++) {
		crc ^= bytes[i];
		for (int bit = 0; bit < 8; bit++) crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
	}
	return crc;
}

template <class Memory> class CompassStore {
public:
	explicit CompassStore(Memory &memory) : _memory(memory) {}

	// Read both back from the memory. haveOld: the MotionCal calibration was loaded.
	void load(bool haveOld) {
		_haveOld = haveOld;
		_haveNew = readNew(_number, _crc);
		uint8_t c[4];
		for (int i = 0; i < 4; i++) c[i] = _memory.read(COMPASS_CHOICE_ADDRESS + i);
		_choice = COMPASS_OLD;
		if (c[0] == 'C' && c[1] == 'H' && c[2] <= COMPASS_NEW && c[3] == (uint8_t)~c[2]) _choice = (CompassChoice)c[2];
	}

	// The one used: a chosen calibration that is not there falls back to the other one
	CompassChoice inUse() const {
		if (_choice == COMPASS_NEW && !_haveNew) return _haveOld ? COMPASS_OLD : COMPASS_OFF;
		if (_choice == COMPASS_OLD && !_haveOld) return COMPASS_OFF;
		return _choice;
	}
	bool haveOld() const { return _haveOld; }
	bool haveNew() const { return _haveNew; }
	uint16_t crc() const { return _crc; }
	const float *numbers() const { return _number; }

	// The new calibration on a reading, uT
	void apply(float *m) const {
		const float x = m[0] - _number[0], y = m[1] - _number[1], z = m[2] - _number[2], *k = _number + 3;
		m[0] = k[0] * x + k[3] * y + k[4] * z;
		m[1] = k[3] * x + k[1] * y + k[5] * z;
		m[2] = k[4] * x + k[5] * y + k[2] * z;
	}

	// A command frame, 8 bytes. Returns true if an answer should be sent. "changed" is set when the compass changed:
	// the heading must then start again. A save takes about 0.3 s.
	bool command(const uint8_t *b, bool &changed) {
		changed = false;
		const uint16_t key = (uint16_t)(b[2] | (b[3] << 8));
		if (b[0] == COMPASS_NUMBER) {
			if (b[1] < COMPASS_NUMBERS) {
				memcpy(&_incoming[b[1]], b + 4, 4);
				_arrived |= 1 << b[1];
			}
			return false;
		}
		_answered = b[0];
		if (b[0] == COMPASS_SAVE) {
			_result = save(key);
			if (_result != COMPASS_INCOMPLETE) _arrived = 0;
			changed = _result == COMPASS_OK;
			return true;
		}
		if (b[0] == COMPASS_CHOOSE && key == COMPASS_CHOOSE_KEY && b[1] <= COMPASS_NEW) {
			const CompassChoice wanted = (CompassChoice)b[1], before = inUse();
			if ((wanted == COMPASS_NEW && !_haveNew) || (wanted == COMPASS_OLD && !_haveOld)) _result = COMPASS_NOT_THERE;
			else _result = choose(wanted) ? COMPASS_OK : COMPASS_NOT_STORED;
			changed = inUse() != before;
			return true;
		}
		return false;
	}

	// The answer frame: to a command, or (status) every second
	void answer(uint8_t *b, bool status) const {
		b[0] = status ? (uint8_t)COMPASS_STATUS : _answered;
		b[1] = status ? (uint8_t)COMPASS_OK : (uint8_t)_result;
		b[2] = inUse();
		b[3] = (_haveOld ? 1 : 0) | (_haveNew ? 2 : 0);
		b[4] = _crc & 0xFF;
		b[5] = _crc >> 8;
		b[6] = b[7] = 0;
	}

	// Could these be a real calibration? (comparisons with NAN are false)
	static bool sensible(const float *n) {
		for (int i = 0; i < 3; i++) if (!(fabsf(n[i]) < 300)) return false;
		for (int i = 3; i < 6; i++) if (!(n[i] > 0.5f && n[i] < 2)) return false;
		for (int i = 6; i < 9; i++) if (!(fabsf(n[i]) < 0.4f)) return false;
		return n[9] >= 20 && n[9] <= 90;
	}

private:
	Memory &_memory;
	bool _haveOld = false, _haveNew = false;
	CompassChoice _choice = COMPASS_OLD;
	float _number[COMPASS_NUMBERS] = {0, 0, 0, 1, 1, 1, 0, 0, 0, 50};
	uint16_t _crc = 0;
	float _incoming[COMPASS_NUMBERS];
	uint16_t _arrived = 0;			// a bit for each number received
	uint8_t _answered = 0;
	CompassResult _result = COMPASS_OK;

	bool readNew(float *number, uint16_t &crc) {
		uint8_t b[4 * COMPASS_NUMBERS + 4];
		for (int i = 0; i < (int)sizeof(b); i++) b[i] = _memory.read(COMPASS_NEW_ADDRESS + i);
		float n[COMPASS_NUMBERS];
		memcpy(n, b + 2, sizeof(n));
		const uint16_t sum = compassCrc(b + 2, sizeof(n));
		if (b[0] != 'C' || b[1] != 'N' || b[42] != (sum & 0xFF) || b[43] != (sum >> 8) || !sensible(n)) return false;
		memcpy(number, n, sizeof(n));
		crc = sum;
		return true;
	}

	CompassResult save(uint16_t crc) {
		if (_arrived != (1 << COMPASS_NUMBERS) - 1) return COMPASS_INCOMPLETE;
		uint8_t b[4 * COMPASS_NUMBERS + 4] = {'C', 'N'};
		memcpy(b + 2, _incoming, sizeof(_incoming));
		if (compassCrc(b + 2, sizeof(_incoming)) != crc) return COMPASS_INCOMPLETE;
		if (!sensible(_incoming)) return COMPASS_NOT_SENSIBLE;
		b[42] = crc & 0xFF;
		b[43] = crc >> 8;
		for (int i = 0; i < (int)sizeof(b); i++) _memory.write(COMPASS_NEW_ADDRESS + i, b[i]);
		_haveNew = readNew(_number, _crc) && _crc == crc;		// what is really in there now
		if (!_haveNew || !choose(COMPASS_NEW)) return COMPASS_NOT_STORED;
		return COMPASS_OK;
	}

	bool choose(CompassChoice choice) {
		const uint8_t b[4] = {'C', 'H', (uint8_t)choice, (uint8_t)~choice};
		bool stored = true;
		for (int i = 0; i < 4; i++) {
			if (_memory.read(COMPASS_CHOICE_ADDRESS + i) == b[i]) continue;		// no wear for nothing
			_memory.write(COMPASS_CHOICE_ADDRESS + i, b[i]);
			if (_memory.read(COMPASS_CHOICE_ADDRESS + i) != b[i]) stored = false;
		}
		if (stored) _choice = choice;
		return stored;
	}
};

#endif
