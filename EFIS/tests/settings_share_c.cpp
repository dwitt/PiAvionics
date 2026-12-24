// The round display's SettingsShare.h as a library for test_settings_share.py. VERSION 1.0.0
#include <stdlib.h>
#include "../../ESP32-S3_EFIS/BackupEFIS/SettingsShare.h"

static bool limitsGood(const uint8_t *b) {
	for (int i = 0; i < 5; i++) if (b[i] == 0) return false;
	return true;
}
static bool longGood(const uint8_t *b) { return b[0] != 0; }

extern "C" {
void *shareNew(int device, SettingsShare::Sender send) {
	SettingsShare *s = new SettingsShare(device, send);
	s->add(6, 5, limitsGood);
	s->add(7, 14, longGood);
	return s;
}
void shareFree(void *s) { delete (SettingsShare *)s; }
void shareLoad(void *s, int n, const uint8_t *d, int v, int b) { ((SettingsShare *)s)->load(n, d, v, b); }
int shareEdit(void *s, int n, const uint8_t *d) { return ((SettingsShare *)s)->edit(n, d); }
int shareChoose(void *s, int n, int theirs, uint32_t now) { return ((SettingsShare *)s)->choose(n, theirs, now); }
void shareHeard(void *s, int id, const uint8_t *b, uint32_t now) { ((SettingsShare *)s)->heard(id, b, now); }
void shareService(void *s, uint32_t now) { ((SettingsShare *)s)->service(now); }
// has, version, base, differs, have their data, taken from; the data and theirs
void shareState(void *s, int n, int *out, uint8_t *data, uint8_t *theirs) {
	ShareGroup *g = ((SettingsShare *)s)->find(n);
	int v[] = { g->has, g->version, g->base, g->differs, g->haveTheirData, g->takenFrom };
	for (int i = 0; i < 6; i++) out[i] = v[i];
	memcpy(data, g->data, g->length);
	memcpy(theirs, g->theirData, g->length);
}
}
