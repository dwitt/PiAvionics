// The round display's AlarmAck.h as a library for test_alarm_ack.py. VERSION 1.0.0
#include "../../ESP32-S3_EFIS/BackupEFIS/AlarmAck.h"

extern "C" {
void *ackNew(int device) { return new AlarmAck(device); }
int ackId(void *p) { return ((AlarmAck *)p)->id(); }
void ackPress(void *p, int channels) { ((AlarmAck *)p)->press(channels); }
int ackDue(void *p, uint32_t now, uint8_t *b) { return ((AlarmAck *)p)->due(now, b); }
int ackHeard(const uint8_t *b) { return AlarmAck::heard(b); }
}
