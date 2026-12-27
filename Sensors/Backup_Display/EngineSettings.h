// EngineSettings.h - part of Backup_Display (see VERSION in Backup_Display.ino)
//
// The engine settings this display follows (SettingsFollow.h): the groups' bytes (Protocol/can_messages.yaml 0x48A), their
// checks and built-in values, and what they are in use. The checks and the built-in values are those of the round display
// (BackupEFIS EngineSettings.ino) and the EFIS (aircraft_settings.py): change them together. EFIS/tests/test_settings_follow.py
// compares them with the EFIS's.
//
// The senders and the probe type are followed too: the conversions of all of them are in EngineData.h.
#pragma once
#include <math.h>
#include <stdlib.h>
#include "SettingsFollow.h"

const uint8_t GROUP_ENGINE_SPEED = 1, GROUP_OIL_PRESSURE = 2, GROUP_CYLINDERS = 3, GROUP_ELECTRICAL = 4, GROUP_UNITS = 8, GROUP_CLOCK = 10,
              GROUP_OIL_TEMPERATURE = 12, GROUP_OILP_POINTS = 13, GROUP_OILT_POINTS = 14;
const uint8_t BYTE_OFF = 255;                        // an RPM or volts limit that is off
const int SETTING_OFF = 0x7FFF;                      // a pressure or temperature limit that is off
const int AMPS_OFF = -128;
enum { OILP_VDO_2, OILP_VDO_5, OILP_VDO_10, OILP_CUSTOM, OILP_SENDERS };       // the oil pressure senders
enum { OILT_VDO_120, OILT_VDO_150, OILT_CUSTOM, OILT_SENDERS };                // the oil temperature senders
const int CURVE_POINTS = 5;                          // of a custom sender
const int RPM_UNIT = 50, RPM_TOP = 120;              // the RPMs are in 50s, to 6000

#define TWO_BYTES(v) (uint8_t)((v) & 0xFF), (uint8_t)((v) >> 8)
const uint8_t BUILT_IN_ENGINE_SPEED[] = { 12, 0, 0, 0, 0, BYTE_OFF, BYTE_OFF, 16, 76, 80, 0, 88 };      // 6 pulses, 3800, 4000 RPM
const uint8_t BUILT_IN_OIL_PRESSURE[] = { TWO_BYTES(69), TWO_BYTES(138), TWO_BYTES(SETTING_OFF), TWO_BYTES(SETTING_OFF),   // 10, 20 psi
                                          TWO_BYTES(0), TWO_BYTES(552), OILP_VDO_5 };
const uint8_t BUILT_IN_CYLINDERS[] = { TWO_BYTES(SETTING_OFF), TWO_BYTES(1520), TWO_BYTES(431), TWO_BYTES(464),            // EGT 1400 F, CHT 420, 450 F
                                       1, 2, 3, 4, 1, 5, 6, 7, 8, 0, 10, 17 };
const uint8_t BUILT_IN_ELECTRICAL[] = { 110, 120, 148, 155, 0, 130, 30, (uint8_t)AMPS_OFF, (uint8_t)AMPS_OFF, (uint8_t)AMPS_OFF,
                                        (uint8_t)AMPS_OFF, 0, 0, 0, 0, 0, BYTE_OFF, BYTE_OFF, 10, 32, 0, 0 };
const uint8_t BUILT_IN_UNITS[] = { 0, 0, 0 };        // C, psi, inHg
const uint8_t BUILT_IN_OIL_TEMPERATURE[] = { TWO_BYTES(220), TWO_BYTES(231), TWO_BYTES(53), TWO_BYTES(142),                // 230, 240, 80, 160 F
                                             TWO_BYTES(76), TWO_BYTES(253), 50, 10, OILT_VDO_150 };
const uint8_t BUILT_IN_CLOCK[] = { 0, 0 };           // the local time less UTC in half hours, daylight saving: UTC
// A custom sender's points, the resistance in 0.1 ohm and the reading: the VDO 5 bar and 150 C curves
const uint8_t BUILT_IN_OILP_POINTS[] = { TWO_BYTES(106), TWO_BYTES(0), TWO_BYTES(603), TWO_BYTES(138), TWO_BYTES(1085), TWO_BYTES(276),
                                         TWO_BYTES(1553), TWO_BYTES(414), TWO_BYTES(1825), TWO_BYTES(496) };
const uint8_t BUILT_IN_OILT_POINTS[] = { TWO_BYTES(4815), TWO_BYTES(80), TWO_BYTES(2212), TWO_BYTES(120), TWO_BYTES(1121), TWO_BYTES(160),
                                         TWO_BYTES(365), TWO_BYTES(240), TWO_BYTES(186), TWO_BYTES(300) };

// --- The checks -------------------------------------------------------------------------------------------------------
// The limits that are on are in order, each above the one before; the green may start at the low caution
inline bool engineSpeedGood(const uint8_t *b) {
  const int pulses1 = bytesUint16(b, 0), pulses2 = bytesUint16(b, 2);
  if (pulses1 < 1 || pulses1 > 400 || pulses2 > 400) return false;
  if (b[4] > 2 || (b[4] == 1 && pulses2 == 0)) return false;
  int before = -1;
  for (int i = 5; i <= 9; i++) {
    const int value = b[i];
    if (value == BYTE_OFF) continue;
    if (value > RPM_TOP || (value == 0 && i != 7)) return false;
    if (i == 7 ? value < before : value <= before) return false;
    before = value;
  }
  return b[11] <= RPM_TOP && b[10] + 20 <= b[11];
}

inline bool oilPressureGood(const uint8_t *b) {
  int before = 0;
  for (int i = 0; i < 8; i += 2) {
    const int value = bytesInt16(b, i);
    if (value == SETTING_OFF) continue;
    if (value < 7 || value > 1034 || value <= before) return false;
    before = value;
  }
  const int bottom = bytesInt16(b, 8), top = bytesInt16(b, 10);
  return bottom >= 0 && top <= 1034 && bottom + 137 <= top && b[12] < OILP_SENDERS;
}

// The cold limits are below the high ones
inline bool oilTemperatureGood(const uint8_t *b) {
  for (int i = 0; i < 12; i += 2) {
    const int value = bytesInt16(b, i);
    if (value == SETTING_OFF && i < 8) continue;
    if (value < -36 || value > 353) return false;
  }
  const int caution = bytesInt16(b, 0), alarm = bytesInt16(b, 2);
  if (alarm != SETTING_OFF && caution != SETTING_OFF && caution >= alarm) return false;
  const int high = caution < alarm ? caution : alarm;            // (off is above them all)
  for (int i = 4; i < 8; i += 2) {
    const int cold = bytesInt16(b, i);
    if (cold != SETTING_OFF && cold >= high) return false;
  }
  if (bytesInt16(b, 8) + 55 > bytesInt16(b, 10)) return false;
  return b[12] >= 10 && b[12] <= RPM_TOP && b[13] >= 1 && b[13] <= 60 && b[14] < OILT_SENDERS;
}

// No thermocouple input is used twice
inline bool cylindersGood(const uint8_t *b) {
  for (int i = 0; i < 8; i += 4) {
    const int caution = bytesInt16(b, i), alarm = bytesInt16(b, i + 2), highest = i == 0 ? 1964 : 631;
    if (caution != SETTING_OFF && (caution < -36 || caution > highest)) return false;
    if (alarm != SETTING_OFF && (alarm < -36 || alarm > highest)) return false;
    if (alarm != SETTING_OFF && caution != SETTING_OFF && caution >= alarm) return false;
  }
  uint16_t used = 0;
  for (int i = 8; i <= 16; i++) {
    if (i == 12) continue;
    if (b[i] > 8) return false;
    if (b[i] == 0) continue;
    if (used & (1u << b[i])) return false;
    used |= 1u << b[i];
  }
  return b[12] <= 1 && b[17] <= 1 && b[18] >= 6 && b[18] <= 33 && b[19] >= 6 && b[19] <= 33;
}

inline bool electricalGood(const uint8_t *b) {
  int before = 0;
  for (int i = 0; i < 4; i++) {
    if (b[i] == BYTE_OFF) continue;
    if (b[i] < 80 || b[i] > 180 || b[i] <= before) return false;
    before = b[i];
  }
  if (abs((int8_t)b[4]) > 10) return false;
  if (b[5] != BYTE_OFF && (b[5] < 80 || b[5] > 180 || b[5] >= (b[2] < b[3] ? b[2] : b[3]))) return false;   // (off is above them all)
  if (b[6] < 10 || b[6] > RPM_TOP) return false;
  before = AMPS_OFF;
  for (int i = 7; i < 11; i++) {
    const int value = (int8_t)b[i];
    if (value == AMPS_OFF) continue;
    if (abs(value) > 50 || value <= before) return false;
    before = value;
  }
  const int zero = bytesUint16(b, 11), scale = bytesUint16(b, 13);
  if (zero != 0 && (zero < 1500 || zero > 2600)) return false;
  if (scale != 0 && (scale < 100 || scale > 10000)) return false;
  if (b[15] > 1) return false;
  for (int i = 16; i < 18; i++) if (b[i] != BYTE_OFF && (b[i] < 20 || b[i] > 140)) return false;
  if (b[17] != BYTE_OFF && b[16] != BYTE_OFF && b[16] >= b[17]) return false;
  return b[19] <= 70 && b[18] + 10 <= b[19] && abs(bytesInt16(b, 20)) <= 150;
}

// The points can be in any order; points that make no curve are good, but give no reading (senderCurve())
inline bool pointsGood(const uint8_t *b, int lowest, int highest) {
  for (int i = 0; i < CURVE_POINTS; i++) {
    const int ohms = bytesUint16(b, 4 * i), value = bytesInt16(b, 4 * i + 2);
    if (ohms < 1 || ohms > 50000 || value < lowest || value > highest) return false;
  }
  return true;
}
inline bool oilPPointsGood(const uint8_t *b) { return pointsGood(b, 0, 1034); }
inline bool oilTPointsGood(const uint8_t *b) { return pointsGood(b, -36, 353); }

inline bool unitsGood(const uint8_t *b) { return b[0] <= 1 && b[1] <= 1 && b[2] <= 1; }
inline bool clockGood(const uint8_t *b) { return (int8_t)b[0] >= -24 && (int8_t)b[0] <= 28 && b[1] <= 1; }     // -12 to +14 hours

// --- In use -------------------------------------------------------------------------------------------------------------
// In bar, degrees C, volts and amps. NAN is a limit that is off
struct Limits { float lowAlarm, lowCaution, highCaution, highAlarm; };
struct CurvePoint { float ohms, value; };             // bar or degrees C
struct SenderCurve { CurvePoint points[CURVE_POINTS]; bool good; };
struct EngineSettings {
  float pulses[2];                                   // a revolution, RPM 1 and RPM 2 (0: not used)
  int show;                                          // 0 RPM 1, 1 RPM 2, 2 the higher of the two
  Limits rpm, oilP, oilT, egt, cht, volts, amps;
  uint8_t oilPSender, oilTSender;                    // OILP_VDO_2..., OILT_VDO_120...
  SenderCurve oilPCurve, oilTCurve;                  // of the custom senders
  bool chtTypeJ;                                     // the CHT probes are type J, not K
  float takeoffBelow, takeoffRpm;                    // the oil is too cold below this with the RPM above that
  float runningBelow; uint32_t runningMs;            // and below this once the engine has run this long
  uint8_t egtTc[4], chtTc[4];                        // the thermocouple input of each probe, 1 to 8 (0: not fitted)
  bool heads;                                        // one CHT probe on each head: chtTc[0] is the left, chtTc[1] the right
  float voltsTrim, alternatorBelow, alternatorRpm;   // added to the volts; not charging below this with the RPM above that
  int ampsZero; float ampsPerCount;                  // the current sensor (0: not set)
  bool fahrenheit, bar;                              // the units shown
  int localOffset;                                   // the local time less UTC, minutes
};

inline void addEngineGroups(SettingsFollow &follow) {
  follow.add(GROUP_ENGINE_SPEED, sizeof(BUILT_IN_ENGINE_SPEED), BUILT_IN_ENGINE_SPEED, engineSpeedGood);
  follow.add(GROUP_OIL_PRESSURE, sizeof(BUILT_IN_OIL_PRESSURE), BUILT_IN_OIL_PRESSURE, oilPressureGood);
  follow.add(GROUP_CYLINDERS, sizeof(BUILT_IN_CYLINDERS), BUILT_IN_CYLINDERS, cylindersGood);
  follow.add(GROUP_ELECTRICAL, sizeof(BUILT_IN_ELECTRICAL), BUILT_IN_ELECTRICAL, electricalGood);
  follow.add(GROUP_UNITS, sizeof(BUILT_IN_UNITS), BUILT_IN_UNITS, unitsGood);
  follow.add(GROUP_OIL_TEMPERATURE, sizeof(BUILT_IN_OIL_TEMPERATURE), BUILT_IN_OIL_TEMPERATURE, oilTemperatureGood);
  follow.add(GROUP_OILP_POINTS, sizeof(BUILT_IN_OILP_POINTS), BUILT_IN_OILP_POINTS, oilPPointsGood);
  follow.add(GROUP_OILT_POINTS, sizeof(BUILT_IN_OILT_POINTS), BUILT_IN_OILT_POINTS, oilTPointsGood);
  follow.add(GROUP_CLOCK, sizeof(BUILT_IN_CLOCK), BUILT_IN_CLOCK, clockGood);
}

inline float settingBar(const uint8_t *b, int i) { const int v = bytesInt16(b, i); return v == SETTING_OFF ? NAN : v / 100.0f; }
inline float settingCelsius(const uint8_t *b, int i) { const int v = bytesInt16(b, i); return v == SETTING_OFF ? NAN : v / 2.0f; }
inline float settingByte(const uint8_t *b, int i, float unit) { return b[i] == BYTE_OFF ? NAN : b[i] * unit; }
inline float settingAmps(const uint8_t *b, int i) { return (int8_t)b[i] == AMPS_OFF ? NAN : (float)(int8_t)b[i]; }

// A custom sender's points in the order of their resistance. A curve only if the reading then rises, or falls, all the way
inline SenderCurve senderCurve(const uint8_t *b, float unit) {
  SenderCurve c;
  for (int i = 0; i < CURVE_POINTS; i++) {
    const CurvePoint p = { bytesUint16(b, 4 * i) / 10.0f, bytesInt16(b, 4 * i + 2) * unit };
    int j = i;
    for (; j > 0 && c.points[j - 1].ohms > p.ohms; j--) c.points[j] = c.points[j - 1];
    c.points[j] = p;
  }
  c.good = true;
  const bool rises = c.points[1].value > c.points[0].value;
  for (int i = 1; i < CURVE_POINTS; i++) {
    const CurvePoint &p = c.points[i - 1], &q = c.points[i];
    if (q.ohms == p.ohms || q.value == p.value || (q.value > p.value) != rises) c.good = false;
  }
  return c;
}

inline EngineSettings engineSettingsFrom(const SettingsFollow &follow) {
  EngineSettings s = {};
  const uint8_t *b = follow.find(GROUP_ENGINE_SPEED)->data;
  s.pulses[0] = bytesUint16(b, 0) / 2.0f;
  s.pulses[1] = bytesUint16(b, 2) / 2.0f;
  s.show = b[4];
  s.rpm = { settingByte(b, 5, RPM_UNIT), settingByte(b, 6, RPM_UNIT), settingByte(b, 8, RPM_UNIT), settingByte(b, 9, RPM_UNIT) };

  b = follow.find(GROUP_OIL_PRESSURE)->data;
  s.oilP = { settingBar(b, 0), settingBar(b, 2), settingBar(b, 4), settingBar(b, 6) };
  s.oilPSender = b[12];
  s.oilPCurve = senderCurve(follow.find(GROUP_OILP_POINTS)->data, 0.01f);

  b = follow.find(GROUP_OIL_TEMPERATURE)->data;
  s.oilT = { NAN, NAN, settingCelsius(b, 0), settingCelsius(b, 2) };
  s.takeoffBelow = settingCelsius(b, 4);
  s.runningBelow = settingCelsius(b, 6);
  s.takeoffRpm = b[12] * (float)RPM_UNIT;
  s.runningMs = b[13] * 60000UL;
  s.oilTSender = b[14];
  s.oilTCurve = senderCurve(follow.find(GROUP_OILT_POINTS)->data, 0.5f);

  b = follow.find(GROUP_CYLINDERS)->data;
  s.egt = { NAN, NAN, settingCelsius(b, 0), settingCelsius(b, 2) };
  s.cht = { NAN, NAN, settingCelsius(b, 4), settingCelsius(b, 6) };
  s.heads = b[12] == 0;
  for (int i = 0; i < 4; i++) {
    s.egtTc[i] = b[8 + i];
    s.chtTc[i] = s.heads && i > 1 ? 0 : b[13 + i];
  }
  s.chtTypeJ = b[17] == 1;

  b = follow.find(GROUP_ELECTRICAL)->data;
  s.volts = { settingByte(b, 0, 0.1f), settingByte(b, 1, 0.1f), settingByte(b, 2, 0.1f), settingByte(b, 3, 0.1f) };
  s.voltsTrim = (int8_t)b[4] * 0.1f;
  s.alternatorBelow = settingByte(b, 5, 0.1f);
  s.alternatorRpm = b[6] * (float)RPM_UNIT;
  s.amps = { settingAmps(b, 7), settingAmps(b, 8), settingAmps(b, 9), settingAmps(b, 10) };
  s.ampsZero = bytesUint16(b, 11);
  s.ampsPerCount = bytesUint16(b, 13) * (b[15] ? -1e-5f : 1e-5f);

  b = follow.find(GROUP_UNITS)->data;
  s.fahrenheit = b[0] == 1;
  s.bar = b[1] == 1;

  b = follow.find(GROUP_CLOCK)->data;
  s.localOffset = (int8_t)b[0] * 30 + b[1] * 60;
  return s;
}
