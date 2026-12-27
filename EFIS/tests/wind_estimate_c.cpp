// The round display's WindEstimate.h as a library for test_wind_estimate.py. VERSION 1.0.0
#include "../../ESP32-S3_EFIS/BackupEFIS/WindEstimate.h"

extern "C" {
void *windNew() { return new WindEstimate(); }
int windUpdate(void *p, int valid, float gs, float track, float tas, float heading, float turn, float dt, float *out) {
	WindEstimate *w = (WindEstimate *)p;
	w->update(valid, gs, track, tas, heading, turn, dt);
	out[0] = w->from;
	out[1] = w->speed;
	return w->known;
}
}
