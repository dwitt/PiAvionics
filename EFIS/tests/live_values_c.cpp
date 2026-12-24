// The round display's LiveValues.h as a library for test_live_values.py. VERSION 1.0.0
#include "../../ESP32-S3_EFIS/BackupEFIS/LiveValues.h"

extern "C" {
void *liveNew(int device) { return new LiveValues(device); }
void liveFree(void *p) { delete (LiveValues *)p; }
void liveLoad(void *p, int pitch, int number) { ((LiveValues *)p)->load(pitch, number); }
void liveChange(void *p, int item, int v, uint32_t now) { ((LiveValues *)p)->change(item, v, now); }
int liveHeard(void *p, const uint8_t *b, uint32_t now) { return ((LiveValues *)p)->heard(b, now); }
int liveDue(void *p, uint32_t now, uint8_t *b) { return ((LiveValues *)p)->due(now, b); }
void liveState(void *p, int *out) {
	LiveValues *l = (LiveValues *)p;
	out[0] = l->set; out[1] = l->number;
	for (int i = 0; i < LIVE_ITEMS; i++) out[2 + i] = l->value[i];
}
}
