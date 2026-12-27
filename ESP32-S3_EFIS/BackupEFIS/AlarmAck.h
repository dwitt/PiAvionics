/*****************************************************************************
 * AlarmAck.h - part of BackupEFIS (see VERSION in BackupEFIS.ino) and of the
 * Backup_Display (a link to this file)
 *
 * An engine alarm acknowledged on one display stops flashing on all of them
 * (David, 2026-12-27): the frame that says so, nothing about the alarms
 * themselves. The same thing as the Pi's alarm_ack.py; change both together
 * (EFIS/tests/test_alarm_ack.py runs the two against each other).
 *
 * One frame (0x4A8 + device) when a person acknowledges, and again 200 ms later
 * in case one is lost:
 *    0-1   the alarms that were on there, a bit each (AckChannel)
 *    2-7   0
 * A display takes it for the ones of those that are in alarm there too. One
 * that only it has goes on flashing, and so does one that comes later.
 *****************************************************************************/
#pragma once
#include <stdint.h>

const uint16_t ID_ACK = 0x4A8;
const uint16_t ID_ACK_LAST = 0x4AF;
const uint32_t ACK_AGAIN_MS = 200;

enum AckChannel { ACK_RPM, ACK_OILP, ACK_OILT, ACK_VOLTS, ACK_AMPS, ACK_MAP, ACK_EGT, ACK_CHT = ACK_EGT + 4, ACK_CHANNELS = ACK_CHT + 4 };

class AlarmAck {
public:
	AlarmAck(uint8_t device) : device(device) {}
	void setDevice(uint8_t d) { device = d; }
	uint16_t id() { return ID_ACK + device; }

	// A person acknowledged these here
	void press(uint16_t channels) {
		if (channels == 0) return;
		mask = left > 0 ? mask | channels : channels;
		left = 2;
	}

	// Often: true when b is to be sent now
	bool due(uint32_t now, uint8_t *b) {
		if (left == 0 || (left == 1 && now - lastSend < ACK_AGAIN_MS)) return false;
		b[0] = mask & 0xFF;
		b[1] = mask >> 8;
		for (int i = 2; i < 8; i++) b[i] = 0;
		left--;
		lastSend = now;
		return true;
	}

	// The alarms in another display's frame, 0 for one that is not possible
	static uint16_t heard(const uint8_t *b) {
		const uint16_t channels = b[0] | b[1] << 8;
		return channels >> ACK_CHANNELS ? 0 : channels;
	}

private:
	uint8_t device;
	uint16_t mask = 0;
	int left = 0;						// frames still to send
	uint32_t lastSend = 0;
};
