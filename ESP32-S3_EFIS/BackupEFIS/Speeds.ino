/*****************************************************************************
 * Speeds.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The aircraft speeds: the airspeed limits (Vso, Vs1, Vfe, Vno, Vne: the speed
 * tape's colours) and the V-speeds (Vr, Vx, Vy, Vg: its tags), a byte each in
 * knots. They can be changed here (SpeedsPage.ino) or on the Pi EFIS's Menu, on
 * the ground, and every display follows: the rules are in SettingsShare.h, on
 * CAN 0x480 to 0x497. These are groups 6 and 7 (SETTINGS.md 7.2).
 *
 *    - This display's copy is in the flash, with its version, so it has the
 *      speeds from start up with nothing else on the bus.
 *    - A set that fails the checks (EFIS/aircraft_settings.py) is never used:
 *      every speed 1 to 255, and for the limits Vso <= Vs1 < Vno < Vne and
 *      Vso < Vfe <= Vne.
 *    - Until somebody has set them, or a set has come from another display, the
 *      built-in speeds are used (settings and vspeeds in BackupEFIS.ino). They
 *      are never sent.
 *    - New speeds from another display: a notice says so for a few seconds, on
 *      the ground.
 *
 * Before 1.0.140 the speeds came from the EFIS only (0x460 to 0x465). Speeds
 * saved then are kept, as version 0. The EFIS still sends 0x460 and 0x461 for
 * the backup display; they are not used here.
 *
 * The engine settings (SETTING_GROUPS, EngineSettings.ino) are kept, sent and
 * announced here in the same way, since 1.0.144.
 *****************************************************************************/

#define LIMITS_COUNT	5
#define SPEEDS_NOTICE_MS	5000				// how long the notice stays
const uint8_t SHARED_GROUPS[] = { GROUP_LIMITS, GROUP_VSPEEDS, GROUP_ENGINE_SPEED, GROUP_OIL_PRESSURE, GROUP_OIL_TEMPERATURE,
	GROUP_OILP_POINTS, GROUP_OILT_POINTS, GROUP_CYLINDERS, GROUP_ELECTRICAL,
	GROUP_TIMING, GROUP_UNITS, GROUP_FUEL, GROUP_CLOCK };

// The V-speeds in the order of their bytes, with their tag letters
const char VSPEED_LETTERS[VSPEED_COUNT] = { 'R', 'X', 'Y', 'G' };

static uint32_t noticeAt = 0;					// new speeds came from another display then (0: never)
static uint8_t noticeGroup = 0, noticeFrom = 0;
static uint32_t groupFailedAt[sizeof(SHARED_GROUPS)] = {};		// its last write to the flash failed then (0: it did not)

/*****************************************************************************
 * The checks (as aircraft_settings.py)
 *****************************************************************************/
bool limitsGood(const uint8_t *b) {
	for (int i = 0; i < LIMITS_COUNT; i++) {
		if (b[i] == 0) return false;
	}
	uint8_t vso = b[0], vs1 = b[1], vfe = b[2], vno = b[3], vne = b[4];
	return vso <= vs1 && vs1 < vno && vno < vne && vso < vfe && vfe <= vne;
}

bool vspeedsGood(const uint8_t *b) {
	for (int i = 0; i < VSPEED_COUNT; i++) {
		if (b[i] == 0) return false;
	}
	return true;
}

/*****************************************************************************
 * Put a set in use
 *****************************************************************************/
void useLimits(const uint8_t *b) {
	settings.vso = b[0]; settings.vs1 = b[1]; settings.vfe = b[2]; settings.vno = b[3]; settings.vne = b[4];
}

// The tags are kept in rising order of speed (drawVSpeedList() relies on it)
void useVSpeeds(const uint8_t *b) {
	for (int i = 0; i < VSPEED_COUNT; i++) {
		vspeeds[i].letter = VSPEED_LETTERS[i];
		vspeeds[i].knots = b[i];
	}
	for (int i = 1; i < VSPEED_COUNT; i++) {
		VSpeed v = vspeeds[i];
		int j = i - 1;
		while (j >= 0 && vspeeds[j].knots > v.knots) {
			vspeeds[j + 1] = vspeeds[j];
			j--;
		}
		vspeeds[j + 1] = v;
	}
}

// Put a group's bytes in use
void useSpeeds(uint8_t group, const uint8_t *b) {
	if (group == GROUP_LIMITS) {
		useLimits(b);
	} else if (group == GROUP_VSPEEDS) {
		useVSpeeds(b);
	} else {
		useSettings(group, b);
	}
}

/*****************************************************************************
 * At start up (after preferences.begin): the groups saved in the flash, if
 * any. A group is saved as its version (2 bytes), base (2) and values.
 *****************************************************************************/
const char *speedsKey(uint8_t group) {
	return group == GROUP_LIMITS ? "grpLimits" : group == GROUP_VSPEEDS ? "grpVSpeeds" : settingGroup(group)->key;
}

void loadSpeeds() {
	settingsShare.add(GROUP_LIMITS, LIMITS_COUNT, limitsGood);
	settingsShare.add(GROUP_VSPEEDS, VSPEED_COUNT, vspeedsGood);
	for (const SettingGroup &g : SETTING_GROUPS) settingsShare.add(g.number, g.length, g.good);
	useBuiltInSettings();
	for (uint8_t group : SHARED_GROUPS) {
		ShareGroup *g = settingsShare.find(group);
		const char *before = group == GROUP_LIMITS ? "spdLimits" : group == GROUP_VSPEEDS ? "spdVSpeeds" : NULL;	// saved before 1.0.140
		uint8_t b[4 + SHARE_MAX_LENGTH];
		if (preferences.isKey(speedsKey(group)) && preferences.getBytes(speedsKey(group), b, sizeof(b)) == 4u + g->length) {
			settingsShare.load(group, b + 4, (uint16_t)int16At(b, 0), (uint16_t)int16At(b, 2));
		} else if (before && preferences.isKey(before) && preferences.getBytes(before, b, sizeof(b)) == g->length) {
			settingsShare.load(group, b, 0, 0);
		}
		if (g->has) {
			useSpeeds(group, g->data);
		}
#ifdef DEBUG
		Serial.printf("%s: %s, version %u, base %u\n", speedsName(group), g->has ? "from the flash" : "built in", g->version, g->base);
#endif
	}
}

const char *speedsName(uint8_t group) {
	return group == GROUP_LIMITS ? "AIRSPEED LIMITS" : group == GROUP_VSPEEDS ? "V-SPEEDS" : settingGroup(group)->name;
}

// The group's values in use, whether a person set them or they are built in
void speedsInUse(uint8_t group, uint8_t *b) {
	if (group == GROUP_LIMITS) {
		b[0] = settings.vso; b[1] = settings.vs1; b[2] = settings.vfe; b[3] = settings.vno; b[4] = settings.vne;
		return;
	}
	const SettingGroup *g = settingGroup(group);
	if (g != NULL) {
		memcpy(b, g->bytes, g->length);
		return;
	}
	for (int i = 0; i < VSPEED_COUNT; i++) {
		for (int j = 0; j < VSPEED_COUNT; j++) {
			if (vspeeds[j].letter == VSPEED_LETTERS[i]) b[i] = vspeeds[j].knots;
		}
	}
}

// The displays that share the settings, by device number (SettingsShare.h)
const char *deviceName(uint8_t device) {
	const char *const names[] = { "", "BACKUP", "PI EFIS", "ROUND 1", "ROUND 2", "ROUND 3", "ROUND 4", "SPARE" };
	return names[device & DEVICE_MASK];
}
// The button on the DO NOT MATCH pages
void useTheirsText(char *text, size_t size, uint8_t device) {
	snprintf(text, size, "USE %s'S", device == DEVICE_PI ? "THE PI" : deviceName(device));
}

// Changed on two displays while they were apart: the pilot must choose
bool speedsDiffer(uint8_t group) {
	return settingsShare.find(group)->differs;
}
bool anySpeedsDiffer() {
	return speedsDiffer(GROUP_LIMITS) || speedsDiffer(GROUP_VSPEEDS) || speedsDiffer(GROUP_CLOCK) || engineSettingsDiffer();
}

// Write to the flash. Returns false, and keeps the time, if that failed: the
// caller tries again once saveDue() (NOT SAVED on the page until then)
bool saveBytes(const char *key, const uint8_t *b, size_t length, uint32_t &failedAt) {
	const bool good = preferences.putBytes(key, b, length) == length;
	failedAt = stampFor(!good);
	if (!good) Serial.printf("%.1f s: %s NOT SAVED\n", millis() / 1000.0, key);
	return good;
}
bool saveDue(uint32_t failedAt) {
	return failedAt == 0 || millis() - failedAt >= SAVE_AGAIN_MS;
}

/*****************************************************************************
 * Once a frame: send what is due, save what changed, and put new speeds from
 * another display in use
 *****************************************************************************/
void speedsService() {
	settingsShare.service(millis());
	for (size_t i = 0; i < sizeof(SHARED_GROUPS); i++) {
		const uint8_t group = SHARED_GROUPS[i];
		ShareGroup *g = settingsShare.find(group);
		if (g->takenFrom) {
			uint8_t before[SHARE_MAX_LENGTH];
			speedsInUse(group, before);
			if (memcmp(before, g->data, g->length) != 0) {
				noticeAt = stampFor(true);
				noticeGroup = group;
				noticeFrom = g->takenFrom;
				speedsPageCancel();			// (a change being made was to the old ones)
				enginePageCancel();
			}
			useSpeeds(group, g->data);
			g->takenFrom = 0;
		}
		if (g->save && saveDue(groupFailedAt[i])) {
			uint8_t b[4 + SHARE_MAX_LENGTH] = { (uint8_t)(g->version & 0xFF), (uint8_t)(g->version >> 8),
				(uint8_t)(g->base & 0xFF), (uint8_t)(g->base >> 8) };
			memcpy(b + 4, g->data, g->length);
			g->save = !saveBytes(speedsKey(group), b, 4 + g->length, groupFailedAt[i]);
#ifdef DEBUG
			if (g->save) continue;
			Serial.printf("%.1f s: %s saved, version %u, base %u:", millis() / 1000.0, speedsName(group), g->version, g->base);
			for (int i = 0; i < g->length; i++) Serial.printf(" %u", g->data[i]);
			Serial.println();
#endif
		}
	}
}

/*****************************************************************************
 * New speeds came from another display: say so for a few seconds, on the
 * ground (looks as RELEASE TO CHANGE SCREENS)
 *****************************************************************************/
void drawSpeedsNotice() {
	if (noticeAt == 0 || millis() - noticeAt >= SPEEDS_NOTICE_MS || inFlight) {
		return;
	}
	const int halfWidth = 164, top = 270, height = 60;
	canvas->fillRoundRect(CENTRE_X - halfWidth, top, 2 * halfWidth, height, BUG_BOX_RADIUS, rgb565(OUTLINE_COLOUR));
	drawChoiceBox(CENTRE_X - halfWidth, top, 2 * halfWidth, height, true, false);
	textMidAt(&FreeSans12pt7b, CENTRE_X, top + 18, speedsName(noticeGroup), rgb565(LINE_COLOUR));
	char text[32];
	snprintf(text, sizeof(text), "UPDATED FROM %s", deviceName(noticeFrom));
	textMidAt(&FreeSans12pt7b, CENTRE_X, top + 42, text, rgb565(LINE_COLOUR));
}

//----------------------------------------------------------------------------
// The pitch offset, the altitude bug and the heading bug, the same on every
// display (LiveValues.h)
//----------------------------------------------------------------------------

// A frame from another display (called by handleCanFrame)
void liveHeard(const uint8_t *b) {
	liveChanges();								// (a turn of the knob since the last frame comes first)
	const uint8_t taken = liveValues.heard(b, millis());
	if (taken & (1 << LIVE_PITCH)) {
		pitchOffset = liveValues.value[LIVE_PITCH] / 10.0;
		pitchOffsetChanged = max(millis(), 1UL);		// (to be saved)
	}
	if (taken & (1 << LIVE_ALTITUDE)) {
		altitudeBug = liveValues.value[LIVE_ALTITUDE];
		altitudeBugSet = true;
		resetAltitudeAlert();
	}
	if (taken & (1 << LIVE_HEADING)) {
		headingBug = liveValues.value[LIVE_HEADING];
		headingBugSet = true;
	}
#ifdef DEBUG
	if (taken) Serial.printf("%.1f s: from the bus: pitch offset %.1f, altitude bug %.0f, heading bug %.0f\n", millis() / 1000.0, pitchOffset, altitudeBug, headingBug);
#endif
}

// What the knob has changed here
void liveChanges() {
	const uint32_t now = millis();
	const int pitchTenths = lroundf(pitchOffset * 10);
	if (pitchTenths != liveValues.value[LIVE_PITCH]) liveValues.change(LIVE_PITCH, pitchTenths, now);
	if (altitudeBugSet) liveValues.change(LIVE_ALTITUDE, lroundf(altitudeBug), now);
	if (headingBugSet) liveValues.change(LIVE_HEADING, (int)lroundf(headingBug) % 360, now);
}

// Once a frame
void liveService() {
	liveChanges();
	uint8_t frame[8];
	if (liveValues.due(millis(), frame)) canSend(liveValues.id(), frame);
}
