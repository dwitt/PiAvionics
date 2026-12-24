// The round display's EngineTimes.h as a library for test_engine_times.py. VERSION 1.0.0
#include "../../ESP32-S3_EFIS/BackupEFIS/EngineTimes.h"

extern "C" {
void *timesNew(int device, int saveSeconds) { return new EngineTimes(device, saveSeconds); }
void timesFree(void *t) { delete (EngineTimes *)t; }
void timesLoad(void *t, uint32_t s, int set, int oil) { ((EngineTimes *)t)->load(s, set, oil); }
void timesCount(void *t, uint32_t ms, int counting, int flying) { ((EngineTimes *)t)->count(ms, counting, flying); }
int timesSetHours(void *t, uint32_t tenths) { return ((EngineTimes *)t)->setHours(tenths); }
void timesOilChanged(void *t) { ((EngineTimes *)t)->oilChanged(); }
void timesResetFlight(void *t) { ((EngineTimes *)t)->resetFlight(); }
void timesHeard(void *t, const uint8_t *b, uint32_t now) { ((EngineTimes *)t)->heard(b, now); }
int timesDue(void *t, uint32_t now, uint8_t *b) { return ((EngineTimes *)t)->due(now, b); }
void timesState(void *t, uint32_t *out) {		// and clears save, as the sketch does
	EngineTimes *e = (EngineTimes *)t;
	out[0] = e->seconds; out[1] = e->setNumber; out[2] = e->oilChangedAt; out[3] = e->flightMs; out[4] = e->save;
	e->save = false;
}
float timesOilIn(void *t, int interval) { return ((EngineTimes *)t)->hoursToOilChange(interval); }
}
