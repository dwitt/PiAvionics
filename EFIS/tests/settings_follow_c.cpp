// The Feather display's settings and engine rules as a library for test_settings_follow.py. VERSION 1.0.1
#include "../../Sensors/Backup_Display/EngineData.h"

struct Display {
	SettingsFollow follow;
	EngineAlarms alarms;
	EngineSettings settings;
	EngineValues values;
	Display(SettingsFollow::Sender send) : follow(send) { addEngineGroups(follow); use(); }
	void use() { settings = engineSettingsFrom(follow); }
};

extern "C" {
void *followNew(SettingsFollow::Sender send) { return new Display(send); }
void followFree(Display *d) { delete d; }
void followHeard(Display *d, int id, const uint8_t *b, uint32_t now) { d->follow.heard(id, b, now); }
void followService(Display *d, uint32_t now) { d->follow.service(now); }
int followChanged(Display *d) { bool c = d->follow.changed; d->follow.changed = false; if (c) d->use(); return c; }
int followAsking(Display *d) { return d->follow.asking(); }
// has, version, length; the data
void followState(Display *d, int n, int *out, uint8_t *data) {
	const FollowGroup *g = d->follow.find(n);
	out[0] = g->has; out[1] = g->version; out[2] = g->length;
	memcpy(data, g->data, g->length);
}
int followPack(Display *d, uint8_t *b) { d->follow.pack(b); return d->follow.packedLength(); }
void followUnpack(Display *d, const uint8_t *b) { d->follow.unpack(b); d->use(); }
int followGood(Display *d, int n, const uint8_t *b) { return d->follow.find(n)->good(b); }
void followSet(Display *d, int n, const uint8_t *b) { memcpy((void *)d->follow.find(n)->data, b, d->follow.find(n)->length); d->use(); }

// raw: heard, thermocouples 1 to 4 and 5 to 8 on time, analog, supply; 8 thermocouples, cold junction, oil temperature, oil
// pressure, supply, RPM 1, RPM 2, current. value: RPM, oil pressure, oil temperature, volts, amps, 4 EGT, 4 CHT (NAN is
// missing), and the two oil senders off scale. level: as AlarmChannel
void followEngine(Display *d, const int *raw, uint32_t now, float *value, int *level, int *flashing) {
	RdacRaw r;
	r.heard = raw[0]; r.tcOk[0] = raw[1]; r.tcOk[1] = raw[2]; r.analogOk = raw[3]; r.supplyOk = raw[4];
	for (int i = 0; i < 8; i++) r.tc[i] = raw[5 + i];
	r.coldJunction = raw[13]; r.oilT = raw[14]; r.oilP = raw[15]; r.supply = raw[16];
	r.rpm[0] = raw[17]; r.rpm[1] = raw[18]; r.current = raw[19];
	EngineValues v;
	engineFromRdac(v, r, d->settings);
	d->alarms.update(v, d->settings, now);
	value[0] = v.hasRpm ? v.rpm : NAN;
	value[1] = v.hasOilP ? v.oilP : NAN;
	value[2] = v.hasOilT ? v.oilT : NAN;
	value[3] = v.hasVolts ? v.volts : NAN;
	value[4] = v.hasAmps ? v.amps : NAN;
	for (int i = 0; i < 4; i++) {
		value[5 + i] = v.hasEgt[i] ? v.egt[i] : NAN;
		value[9 + i] = v.hasCht[i] ? v.cht[i] : NAN;
	}
	value[13] = v.hasOilP ? v.oilPOffScale : 0;
	value[14] = v.hasOilT ? v.oilTOffScale : 0;
	for (int i = 0; i < ALARM_CHANNELS; i++) { level[i] = d->alarms.level[i]; flashing[i] = d->alarms.unacknowledged(i, 1); }
}
int followAcknowledge(Display *d, int channels) { return d->alarms.acknowledge(channels); }
}
