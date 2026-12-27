// The round display's NavData.h as a library for test_nav_can.py. VERSION 1.0.1
#include "../../ESP32-S3_EFIS/BackupEFIS/NavData.h"

extern "C" {
void *navNew() { return new NavData(); }
void navHeard(void *p, int id, const uint8_t *b, uint32_t now) { ((NavData *)p)->heard(id, b, now); }
int navGet(void *p, uint32_t now, char *name, float *out) {
	NavData *n = (NavData *)p;
	strcpy(name, n->waypoint);
	out[0] = n->distance;
	out[1] = n->course;
	out[2] = n->crossTrack;
	out[3] = n->fullScale;
	out[4] = n->deflection();
	out[5] = n->to;
	out[6] = n->bearing;
	return n->valid(now);
}
}
