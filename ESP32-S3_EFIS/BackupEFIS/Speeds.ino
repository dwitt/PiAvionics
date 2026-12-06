/*****************************************************************************
 * Speeds.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The aircraft speeds shared on the CAN bus (PLAN.md item 28,
 * Protocol/can_messages.yaml 0x460 to 0x467). The Pi EFIS is the only place
 * they are edited (its Menu, on the ground); it sends the airspeed limits
 * (0x460: Vso, Vs1, Vfe, Vno, Vne) and the V-speeds (0x461: Vr, Vx, Vy, Vg),
 * one byte each in knots, on a change and every 10 s.
 *
 *    - A sensible set that differs from the one in use is used at once and
 *      saved in the flash, so the display has the EFIS's speeds from start up
 *      even when the EFIS is off. The same set again writes nothing.
 *    - A set that fails the EFIS's checks (EFIS/aircraft_settings.py) is
 *      ignored: every speed 1 to 255, and for the limits
 *      Vso <= Vs1 < Vno < Vne and Vso < Vfe <= Vne.
 *    - Until a set has ever been received, the built-in speeds are used
 *      (settings and vspeeds in BackupEFIS.ino).
 *    - When the EFIS asks (0x462, its own file is lost), this display answers
 *      on 0x464 / 0x465 with each wanted set it has received, after a random
 *      0 to 50 ms. The built-in speeds are never sent.
 *****************************************************************************/

const uint16_t ID_SPEEDS_LIMITS = 0x460;			// from the EFIS
const uint16_t ID_SPEEDS_VSPEEDS = 0x461;
const uint16_t ID_SPEEDS_REQUEST = 0x462;
const uint16_t ID_SPEEDS_LIMITS_ANSWER = 0x464;		// this display's answers
const uint16_t ID_SPEEDS_VSPEEDS_ANSWER = 0x465;
const uint8_t SPEEDS_WANT_LIMITS = 0x01;			// the request's bits
const uint8_t SPEEDS_WANT_VSPEEDS = 0x02;
const uint32_t SPEEDS_ANSWER_JITTER_MS = 50;
#define LIMITS_COUNT	5
#define LIMITS_KEY		"spdLimits"					// the flash (Preferences) keys
#define VSPEEDS_KEY		"spdVSpeeds"

// The V-speeds in the order of their bytes, with their tag letters
const char VSPEED_LETTERS[VSPEED_COUNT] = { 'R', 'X', 'Y', 'G' };

static bool limitsFromEfis = false;		// a set has been received from the EFIS (and saved)
static bool vspeedsFromEfis = false;
static uint8_t vspeedBytes[VSPEED_COUNT];	// the V-speeds in use, in byte order (vspeeds[] is sorted)
static uint8_t speedsWanted = 0;		// the sets the EFIS asked for, not answered yet
static uint32_t speedsAnswerAt = 0;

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
void limitsToBytes(uint8_t *b) {
	b[0] = settings.vso; b[1] = settings.vs1; b[2] = settings.vfe; b[3] = settings.vno; b[4] = settings.vne;
}

void useLimits(const uint8_t *b) {
	settings.vso = b[0]; settings.vs1 = b[1]; settings.vfe = b[2]; settings.vno = b[3]; settings.vne = b[4];
}

// The tags are kept in rising order of speed (drawVSpeedList() relies on it)
void useVSpeeds(const uint8_t *b) {
	memcpy(vspeedBytes, b, VSPEED_COUNT);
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

/*****************************************************************************
 * At start up (after preferences.begin): the sets saved in the flash, if any
 *****************************************************************************/
void loadSpeeds() {
	// the built-in V-speeds in byte order, for the comparison with a received set
	for (int i = 0; i < VSPEED_COUNT; i++) {
		for (int j = 0; j < VSPEED_COUNT; j++) {
			if (vspeeds[j].letter == VSPEED_LETTERS[i]) vspeedBytes[i] = vspeeds[j].knots;
		}
	}
	uint8_t b[LIMITS_COUNT];
	if (preferences.isKey(LIMITS_KEY) && preferences.getBytes(LIMITS_KEY, b, LIMITS_COUNT) == LIMITS_COUNT &&
			limitsGood(b)) {
		useLimits(b);
		limitsFromEfis = true;
	}
	if (preferences.isKey(VSPEEDS_KEY) && preferences.getBytes(VSPEEDS_KEY, b, VSPEED_COUNT) == VSPEED_COUNT &&
			vspeedsGood(b)) {
		useVSpeeds(b);
		vspeedsFromEfis = true;
	}
#ifdef DEBUG
	Serial.printf("speeds: limits %s, V-speeds %s\n", limitsFromEfis ? "from the flash" : "built in",
		vspeedsFromEfis ? "from the flash" : "built in");
#endif
}

/*****************************************************************************
 * A frame of the speeds block (0x460 to 0x462), from handleCanFrame()
 *****************************************************************************/
void speedsHeard(uint16_t id, const uint8_t *b) {
	if (id == ID_SPEEDS_LIMITS) {
		uint8_t current[LIMITS_COUNT];
		limitsToBytes(current);
		if (!limitsGood(b) || (limitsFromEfis && memcmp(current, b, LIMITS_COUNT) == 0)) {
			return;
		}
		useLimits(b);
		preferences.putBytes(LIMITS_KEY, b, LIMITS_COUNT);
		limitsFromEfis = true;
#ifdef DEBUG
		Serial.printf("%.1f s: limits from the EFIS saved: Vso %d Vs1 %d Vfe %d Vno %d Vne %d\n", millis() / 1000.0,
			b[0], b[1], b[2], b[3], b[4]);
#endif

	} else if (id == ID_SPEEDS_VSPEEDS) {
		if (!vspeedsGood(b) || (vspeedsFromEfis && memcmp(vspeedBytes, b, VSPEED_COUNT) == 0)) {
			return;
		}
		useVSpeeds(b);
		preferences.putBytes(VSPEEDS_KEY, b, VSPEED_COUNT);
		vspeedsFromEfis = true;
#ifdef DEBUG
		Serial.printf("%.1f s: V-speeds from the EFIS saved: Vr %d Vx %d Vy %d Vg %d\n", millis() / 1000.0,
			b[0], b[1], b[2], b[3]);
#endif

	} else if (id == ID_SPEEDS_REQUEST) {
		uint8_t held = (limitsFromEfis ? SPEEDS_WANT_LIMITS : 0) | (vspeedsFromEfis ? SPEEDS_WANT_VSPEEDS : 0);
		uint8_t wanted = b[0] & held;
		if (wanted != 0 && speedsWanted == 0) {
			speedsAnswerAt = millis() + random(SPEEDS_ANSWER_JITTER_MS + 1);
		}
		speedsWanted |= wanted;
	}
}

/*****************************************************************************
 * Once a frame: send the answers that are due
 *****************************************************************************/
void speedsService() {
	if (speedsWanted == 0 || (int32_t)(millis() - speedsAnswerAt) < 0) {
		return;
	}
	if (speedsWanted & SPEEDS_WANT_LIMITS) {
		uint8_t frame[8] = {};
		limitsToBytes(frame);
		canSend(ID_SPEEDS_LIMITS_ANSWER, frame);
	}
	if (speedsWanted & SPEEDS_WANT_VSPEEDS) {
		uint8_t frame[8] = {};
		memcpy(frame, vspeedBytes, VSPEED_COUNT);
		canSend(ID_SPEEDS_VSPEEDS_ANSWER, frame);
	}
	speedsWanted = 0;
}
