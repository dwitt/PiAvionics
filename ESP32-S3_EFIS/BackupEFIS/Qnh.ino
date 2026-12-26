/*****************************************************************************
 * Qnh.ino - part of BackupEFIS (see VERSION in BackupEFIS.ino)
 *
 * The QNH (altimeter setting), shared with the other devices on the CAN bus
 * as EFIS/docs/QNH_PLAN.md describes, ported from the Backup_Display:
 *
 *    - This display sends on 0x2C + its device number (qnhIdSend: 0x2F to 0x32
 *      for round displays 1 to 4) and adopts a valid frame from any ID in 0x2C
 *      to 0x33.
 *      A frame is 2 bytes hPa then 2 bytes inHg x 400, little endian; a frame
 *      outside 28.00 to 31.00 inHg, or whose two fields disagree by more
 *      than 1 hPa, is ignored.
 *    - A change from the knob is sent at once (at most one frame every
 *      QNH_MIN_SEND_GAP_MS). A set value is sent again after 1000 ms +/- 20 ms
 *      with no QNH frame on the bus (the keep alive). For the first 2 s after
 *      start up nothing is sent unless the knob is turned, to give the others
 *      time to speak.
 *    - For QNH_HOLD_MS after a change here, a frame with the value from before
 *      it is not taken, and this display's is sent again: it was on its way when
 *      the knob was turned. Any other value is taken as usual.
 *    - Until a value is set or heard, the QNH is 29.92 and flashes once a
 *      second (as the Pi EFIS), and it is never sent. A push to edit it stops
 *      the flashing, and left at 29.92 it is then set to that: with the push to
 *      finish, or when the display goes back to rest (David, 2026-12-24).
 *    - Mismatch: if the AIR module (0x2B bytes 5-7) reports a different QNH
 *      for more than 2 s, the value is shown in amber (as the Pi EFIS).
 *    - Sync (a long press of the knob while editing the QNH, as the Pi EFIS):
 *      on the ground with a good GPS fix, the QNH that makes the altitude read
 *      the GPS altitude (groundQnhFromGps).
 *****************************************************************************/

static uint16_t qnhIdSend = ID_QNH_FIRST + DEVICE_ROUND;	// this display's QNH ID (setDisplayNumber(), ScreenPage.ino)
const uint32_t QNH_LISTEN_MS = 2000;
const uint32_t QNH_SILENCE_MS = 1000;
const uint32_t QNH_SILENCE_JITTER_MS = 20;			// plus or minus, drawn once for each silent period
const uint32_t QNH_MIN_SEND_GAP_MS = 20;			// never more than 50 frames a second
const uint32_t QNH_HOLD_MS = 500;					// a frame from before a change made here cannot undo it for this long
const uint32_t QNH_MISMATCH_AFTER_MS = 2000;
const uint32_t QNH_AIR_REPORT_MAX_AGE_MS = 1500;
const uint8_t AIR_FLAG_QNH_NOT_SET = 0x01;
const float INHG_X100_TO_HPA = 1.0f / 2.95299875f;
const int QNH_MIN = 2800;							// inHg x 100
const int QNH_MAX = 3100;

// Sync from the GPS (as the Pi EFIS's groundQnhFromGps)
const float QNH_SYNC_MAX_AIRSPEED_KT = 35;			// on the ground: airspeed below this (or, without airspeed, GS below the next)
const float QNH_SYNC_MAX_GS_KT = 30;
const float QNH_SYNC_MAX_VDOP = 2.5;				// GPS vertical quality needed

static int qnhValue = 2992;							// inHg x 100
static bool qnhPending = false;						// a changed value waiting to go out
static bool qnhHeld = false;						// changed here within QNH_HOLD_MS...
static int qnhBefore = 0;							// ...from this value...
static uint32_t qnhChangedAt = 0;					// ...last at
static bool qnhEverSent = false;
static uint32_t qnhLastSend = 0, qnhLastActivity = 0, qnhSilenceDelay = QNH_SILENCE_MS;	// activity = a QNH frame heard or sent
static int airQnh = -1;								// -1 = the AIR module sent the "no value" marker
static bool airNotSet = false;
static uint32_t airReportTime = 0, mismatchSince = 0;

uint32_t qnhDrawSilenceDelay() {
	return QNH_SILENCE_MS - QNH_SILENCE_JITTER_MS + esp_random() % (2 * QNH_SILENCE_JITTER_MS + 1);
}

// The receiver checks of the plan: 28.00 to 31.00 inHg, and the hPa field
// agrees with the inHg field to within 1 hPa
bool qnhFrameValid(int hpa, int x4) {
	if (x4 < QNH_MIN * 4 || x4 > QNH_MAX * 4) return false;
	return fabsf(x4 * 0.25f * INHG_X100_TO_HPA - hpa) <= 1.0f;
}

// Keep the display's qnh (inches) in step with qnhValue
void qnhShow() {
	qnh = qnhValue / 100.0;
}

/*****************************************************************************
 * A QNH frame (0x2C to 0x33) has arrived (called by handleCanFrame)
 *****************************************************************************/
void qnhHeard(uint16_t id, const uint8_t *b) {
	if (ownEcho(id, qnhIdSend)) return;
	int hpa = int16At(b, 0), x4 = int16At(b, 2);
	if (!qnhFrameValid(hpa, x4)) return;
	if (qnhHeld && millis() - qnhChangedAt >= QNH_HOLD_MS) qnhHeld = false;
	if (qnhHeld && x4 / 4 == qnhBefore && qnhBefore != qnhValue) {
		qnhPending = true;						// sent before our change: say ours again
		return;
	}
	qnhHeld = false;
	qnhValue = x4 / 4;
	qnhShow();
	qnhIsSet = true;
	qnhPending = false;							// whatever was waiting is older than this frame
	qnhLastActivity = millis();
	qnhSilenceDelay = qnhDrawSilenceDelay();
}

/*****************************************************************************
 * The AIR module's report of the QNH it is using (0x2B bytes 5-7)
 *****************************************************************************/
void qnhAirReport(const uint8_t *b) {
	int16_t inUse = int16At(b, 5);
	airQnh = (inUse == NO_VALUE) ? -1 : inUse;
	airNotSet = (b[7] & AIR_FLAG_QNH_NOT_SET) != 0;
	airReportTime = stampFor(true);
}

void qnhSend(uint32_t now) {
	int16_t hpa = lroundf(qnhValue * INHG_X100_TO_HPA);
	int16_t x4 = qnhValue * 4;
	const uint8_t frame[8] = { (uint8_t)(hpa & 0xFF), (uint8_t)(hpa >> 8), (uint8_t)(x4 & 0xFF), (uint8_t)(x4 >> 8), 0, 0, 0, 0 };
	canSend(qnhIdSend, frame);
	qnhPending = false;
	qnhEverSent = true;
	qnhLastSend = now;
	qnhLastActivity = now;
	qnhSilenceDelay = qnhDrawSilenceDelay();
}

/*****************************************************************************
 * A person set the QNH here (several clicks within QNH_HOLD_MS of each other
 * are one change)
 *****************************************************************************/
void qnhChange(int value) {
	uint32_t now = millis();
	if (!qnhHeld || now - qnhChangedAt >= QNH_HOLD_MS) qnhBefore = qnhValue;
	qnhHeld = true;
	qnhChangedAt = now;
	qnhValue = value;
	qnhShow();
	qnhIsSet = true;
	qnhPending = true;
}

/*****************************************************************************
 * Turned while editing the QNH: 0.01 inHg a click (as the Pi EFIS)
 *****************************************************************************/
void qnhAdjust(int clicks) {
	int next = constrain(qnhValue + clicks, QNH_MIN, QNH_MAX);
	if (next != qnhValue || !qnhIsSet) qnhChange(next);
}

/*****************************************************************************
 * The QNH that makes the altitude read the GPS altitude, inHg x 100, or -1
 * when a sync is not allowed: in the air, without a 3D fix with VDOP up to
 * QNH_SYNC_MAX_VDOP, or without static pressure (as the Pi EFIS). The same
 * formula as the AIR module:
 *    h = 145442.16 * ((QNH / 2992)^0.190263 - (P / 1013.25)^0.190263)
 * solved for QNH.
 *****************************************************************************/
int groundQnhFromGps() {
	bool onGround;
	if (valid.airspeed) {
		onGround = airspeed < QNH_SYNC_MAX_AIRSPEED_KT;
	} else {
		onGround = valid.gps && groundSpeed < QNH_SYNC_MAX_GS_KT;
	}
	if (!onGround || !valid.gps || !valid.staticPressure || gpsFix3d != 3 || gpsVdop > QNH_SYNC_MAX_VDOP) {
		return -1;
	}
	const float k = 0.190263;
	float result = 2992 * powf(gpsAltitude / 145442.16 + powf(staticPressure / 1013.25, k), 1 / k);
	int rounded = lroundf(result);
	return (rounded >= QNH_MIN && rounded <= QNH_MAX) ? rounded : -1;
}

// The long press: set the QNH from the GPS
void qnhSync() {
	int value = groundQnhFromGps();
	if (value > 0) qnhChange(value);
}

// True while the knob is changing the QNH
bool qnhEditing() {
	return knobItem == ITEM_QNH && knobEditing;
}

/*****************************************************************************
 * Send the QNH when it is due, and work out the mismatch with the AIR
 * module. Called once a frame.
 *****************************************************************************/
void qnhService() {
	uint32_t now = millis();

	// The pilot has been to it and left it at 29.92: that is the QNH
	static bool wasEditing = false;
	if (wasEditing && !qnhEditing() && !qnhIsSet) {
		qnhIsSet = true;
		qnhPending = true;
	}
	wasEditing = qnhEditing();

	bool guardOk = !qnhEverSent || now - qnhLastSend >= QNH_MIN_SEND_GAP_MS;
	bool silent = qnhIsSet && now >= QNH_LISTEN_MS && now - qnhLastActivity >= qnhSilenceDelay;
	if (guardOk && (qnhPending || silent)) {
		qnhSend(now);
	}

	// the AIR module using a different QNH
	bool airKnown = airReportTime != 0 && now - airReportTime <= QNH_AIR_REPORT_MAX_AGE_MS && (airQnh >= 0 || airNotSet);
	bool differs = qnhIsSet && airKnown && (airNotSet || airQnh != qnhValue);
	if (!differs) {
		mismatchSince = 0;
		qnhMismatch = false;
	} else {
		if (mismatchSince == 0) mismatchSince = max(now, 1UL);
		qnhMismatch = now - mismatchSince > QNH_MISMATCH_AFTER_MS;
	}
}
