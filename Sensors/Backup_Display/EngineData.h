// EngineData.h - part of Backup_Display (see VERSION in Backup_Display.ino)
//
// The engine values from the RDAC's raw numbers, and their cautions and alarms, with the settings the displays share
// (EngineSettings.h). The conversions are in Protocol/engine_conversions.yaml; the rules are those of the round display
// (BackupEFIS EngineData.ino) and the EFIS (engine_data.py): change them together. EFIS/tests/test_settings_follow.py gives
// this and the EFIS the same numbers and compares the results.
//
// The limits work as warning lights: they count with the engine stopped too. Only the cautions for cold oil and for an
// alternator that does not charge need the engine turning. Nothing for the first 10 s after power-up, and an alarm that is
// already there when they end counts as acknowledged: it does not flash. One acknowledged on another display does not either
// (AlarmAck.h).
#pragma once
#include "EngineSettings.h"
#include "AlarmAck.h"

const uint32_t ALARM_INHIBIT_MS = 10000;             // no caution or alarm for 10 s after power-up (the Blaze EMS-2 rule)
const float RDAC_ADC_FULL_SCALE = 3908;              // an open input reads this
const int RDAC_RAW_OPEN = 3888;                      // and this or more is an open input
const float OILP_PULLUP_OHM = 1000, OILT_PULLUP_OHM = 1500;
const float OILP_FAILED_OHM = 250;                   // more than the oil pressure sender can read: a bad connection
const float RDAC_SUPPLY_COUNTS_PER_VOLT = 57.3758f;
const int AMPS_RAW_LOWEST = 200;                     // less is no current sensor
const int TC_LOWEST_C = -50, TC_HIGHEST_C = 1100;    // a thermocouple outside these is a failed probe
const float RUNNING_RPM = 500, RUNNING_OILP_BAR = 0.35f;     // the engine is running: by RPM, or without it by oil pressure
// A caution or alarm clears only once the value is this far back inside its limit
const float RPM_DEAD_BAND = 20, OILP_DEAD_BAND_BAR = 1 / 14.5038f, TEMP_DEAD_BAND_C = 2 / 1.8f, VOLTS_DEAD_BAND = 0.1f, AMPS_DEAD_BAND = 1;
const float OFF_SCALE_BEYOND = 0.01f;                // LO is below the end of the sender's range and HI above it

// The RDAC's numbers, and which of its frames are on time
struct RdacRaw {
  bool heard = false, tcOk[2] = { false, false }, analogOk = false, supplyOk = false;   // tcOk: inputs 1 to 4, 5 to 8
  int tc[8] = {}, coldJunction = 0;                  // deg C
  int oilT = 0, oilP = 0, supply = 0, rpm[2] = { 0, 0 }, current = 0;
};

struct EngineValues {
  bool rdac = false;
  bool hasRpm = false, hasOilP = false, hasOilT = false, hasVolts = false, hasAmps = false;
  bool hasEgt[4] = { false, false, false, false }, hasCht[4] = { false, false, false, false };
  float rpm = 0, oilP = 0, oilT = 0, volts = 0, amps = 0;    // bar, deg C
  int oilPOffScale = 0, oilTOffScale = 0;            // past the end of the sender's range: -1 LO, 1 HI (the value is the end)
  float egt[4] = { 0, 0, 0, 0 }, cht[4] = { 0, 0, 0, 0 };    // deg C; with one CHT probe a head: the left, the right
};

// Sender resistance from the raw divider reading, -1 when the input is open or shorted
inline float senderOhms(int raw, float pullupOhm) {
  if (raw <= 0 || raw >= RDAC_RAW_OPEN) return -1;
  return pullupOhm * raw / (RDAC_ADC_FULL_SCALE - raw);
}

// The reading at a resistance, between a sender's points. Past the end points it is LO or HI, except a pressure that has come
// down to 0. A temperature is worked out on 1/T against the logarithm of the resistance, nearly a straight line for a thermistor
inline float curveReading(const CurvePoint *c, int points, float ohms, bool temperature, int &offScale) {
  const int last = points - 1;
  if (ohms < c[0].ohms || ohms > c[last].ohms) {
    const int end = ohms < c[0].ohms ? 0 : last;
    const bool top = c[end].value > c[last - end].value;
    offScale = top ? 1 : !temperature && c[end].value == 0 ? 0 : -1;
    return c[end].value;
  }
  int i = 1;
  while (i < last && ohms > c[i].ohms) i++;
  const CurvePoint &p = c[i - 1], &q = c[i];
  if (temperature) {
    const float t0 = 1 / (p.value + 273.15f), t1 = 1 / (q.value + 273.15f);
    return 1 / (t0 + (t1 - t0) * logf(ohms / p.ohms) / logf(q.ohms / p.ohms)) - 273.15f;
  }
  return p.value + (q.value - p.value) * (ohms - p.ohms) / (q.ohms - p.ohms);
}

// The VDO pressure senders, 2, 5 and 10 bar: R = a p^2 + b p + c (VDO's curve tables I, III and IV). A little past the range
// still reads, beyond it is HI. NAN when it has failed (open, shorted or more than it can read)
inline float oilPressureBar(float ohms, const EngineSettings &s, int &offScale) {
  static const struct { float a, b, c, top; } CURVES[] = {
    { -3.1515f, 93.686f, 9.6307f, 2.12f }, { -0.3682f, 36.465f, 10.648f, 5.3f }, { -0.4108f, 21.475f, 10.241f, 10.6f } };
  offScale = 0;
  if (ohms < 0) return NAN;
  if (s.oilPSender == OILP_CUSTOM) return s.oilPCurve.good ? curveReading(s.oilPCurve.points, CURVE_POINTS, ohms, false, offScale) : NAN;
  if (ohms > OILP_FAILED_OHM) return NAN;
  const float a = CURVES[s.oilPSender].a, b = CURVES[s.oilPSender].b, c = CURVES[s.oilPSender].c, top = CURVES[s.oilPSender].top;
  if (ohms <= c) return 0;
  const float disc = b * b - 4 * a * (c - ohms);
  const float p = disc < 0 ? top + 1 : (-b + sqrtf(disc)) / (2 * a);
  if (p <= top) return p;
  offScale = 1;
  return top;
}

// The VDO temperature senders, 120 C and 150 C: ohm and degrees C every 10 C, from VDO's curve tables 1 and 2. NAN when open
// or shorted
inline float oilTempC(float ohms, const EngineSettings &s, int &offScale) {
  static const CurvePoint VDO_120[] = {
    { 10.96f, 150 }, { 13.75f, 140 }, { 17.44f, 130 }, { 22.44f, 120 }, { 29.12f, 110 }, { 38.47f, 100 }, { 51.21f, 90 },
    { 70.12f, 80 }, { 97.05f, 70 }, { 134.03f, 60 }, { 197.29f, 50 }, { 291.46f, 40 }, { 439.29f, 30 }, { 676.95f, 20 },
    { 1075.63f, 10 }, { 1743.15f, 0 }, { 2929.9f, -10 }, { 5067.6f, -20 }, { 9134.53f, -30 }, { 17162.35f, -40 } };
  static const CurvePoint VDO_150[] = {
    { 15.11f, 160 }, { 18.59f, 150 }, { 23.0f, 140 }, { 28.81f, 130 }, { 36.51f, 120 }, { 47.24f, 110 }, { 61.92f, 100 },
    { 82.96f, 90 }, { 112.08f, 80 }, { 155.29f, 70 }, { 221.17f, 60 }, { 322.17f, 50 }, { 481.53f, 40 }, { 739.98f, 30 },
    { 1168.64f, 20 }, { 1905.87f, 10 }, { 3240.18f, 0 }, { 5720.88f, -10 }, { 10540.68f, -20 }, { 19149.2f, -30 }, { 36563.56f, -40 } };
  offScale = 0;
  if (ohms < 0) return NAN;
  if (s.oilTSender == OILT_CUSTOM) return s.oilTCurve.good ? curveReading(s.oilTCurve.points, CURVE_POINTS, ohms, true, offScale) : NAN;
  if (s.oilTSender == OILT_VDO_120) return curveReading(VDO_120, sizeof(VDO_120) / sizeof(VDO_120[0]), ohms, true, offScale);
  return curveReading(VDO_150, sizeof(VDO_150) / sizeof(VDO_150[0]), ohms, true, offScale);
}

// The RDAC gives every thermocouple's voltage as degrees C of a type K probe, 24.9 mV for 600 C in a straight line, to which
// its own temperature (the cold junction) is added. For a type J probe the number is turned back into the voltage first: mV
// every 50 C from -50 C (NIST). NAN when it cannot be real
inline float thermocoupleReading(int raw, int coldJunction, bool typeJ) {
  static const float TYPE_J_MV[] = { -2.431f, 0, 2.585f, 5.269f, 8.010f, 10.779f, 13.555f, 16.327f, 19.090f, 21.848f, 24.610f, 27.393f,
                                     30.216f, 33.102f, 36.071f, 39.132f, 42.281f };
  if (typeJ) {
    const int last = sizeof(TYPE_J_MV) / sizeof(TYPE_J_MV[0]) - 1;
    const float at = (coldJunction + 50) / 50.0f;
    int i = (int)floorf(at);
    i = i < 0 ? 0 : i > last - 1 ? last - 1 : i;
    const float mv = raw * (24.9f / 600) + TYPE_J_MV[i] + (TYPE_J_MV[i + 1] - TYPE_J_MV[i]) * (at - i);
    if (mv < TYPE_J_MV[0] || mv > TYPE_J_MV[last]) return NAN;
    i = 0;
    while (i < last - 1 && mv > TYPE_J_MV[i + 1]) i++;
    return 50 * (i + (mv - TYPE_J_MV[i]) / (TYPE_J_MV[i + 1] - TYPE_J_MV[i])) - 50;
  }
  const float c = raw + coldJunction;
  return c >= TC_LOWEST_C && c <= TC_HIGHEST_C ? c : NAN;
}

// One probe. An input of 0 is a probe that is not fitted
inline void readProbe(const RdacRaw &raw, int input, bool typeJ, bool &has, float &value) {
  has = false;
  if (input < 1 || !raw.supplyOk || !raw.tcOk[input > 4]) return;
  value = thermocoupleReading(raw.tc[input - 1], raw.coldJunction, typeJ);
  has = !isnan(value);
}

inline void engineFromRdac(EngineValues &e, const RdacRaw &raw, const EngineSettings &s) {
  e.rdac = raw.heard;
  if (!raw.heard) return;                            // the RDAC is lost: everything stays missing
  for (int i = 0; i < 4; i++) {
    readProbe(raw, s.egtTc[i], false, e.hasEgt[i], e.egt[i]);
    readProbe(raw, s.chtTc[i], s.chtTypeJ, e.hasCht[i], e.cht[i]);
  }
  e.oilT = oilTempC(senderOhms(raw.oilT, OILT_PULLUP_OHM), s, e.oilTOffScale);
  e.hasOilT = raw.analogOk && !isnan(e.oilT);
  e.oilP = oilPressureBar(senderOhms(raw.oilP, OILP_PULLUP_OHM), s, e.oilPOffScale);
  e.hasOilP = raw.analogOk && !isnan(e.oilP);
  e.hasVolts = raw.supplyOk;
  e.volts = raw.supply / RDAC_SUPPLY_COUNTS_PER_VOLT + s.voltsTrim;
  // RPM 1, RPM 2 or the higher. From 50000 pulses a minute up the RDAC counts in tens
  for (int i = 0; i < 2; i++) {
    if (s.pulses[i] <= 0 || (s.show != 2 && s.show != i)) continue;
    const float pulses = raw.rpm[i] < 50000 ? raw.rpm[i] : 50000 + (raw.rpm[i] - 50000) * 10.0f;
    const float rpm = pulses / s.pulses[i];
    if (!e.hasRpm || rpm > e.rpm) e.rpm = rpm;
    e.hasRpm = true;
  }
  e.hasAmps = s.ampsZero != 0 && s.ampsPerCount != 0 && raw.current >= AMPS_RAW_LOWEST && raw.current < RDAC_RAW_OPEN;
  e.amps = (raw.current - s.ampsZero) * s.ampsPerCount;
}

// EGT and CHT have a channel for each cylinder; the Engine page shows the worst of the four
enum AlarmChannel : uint8_t { ALARM_RPM, ALARM_OILP, ALARM_OILT, ALARM_VOLTS, ALARM_AMPS, ALARM_EGT, ALARM_CHT = ALARM_EGT + 4,
                              ALARM_CHANNELS = ALARM_CHT + 4 };

class EngineAlarms {
public:
  int level[ALARM_CHANNELS] = {};                    // 0 normal, 1 caution, 2 alarm
  bool acked[ALARM_CHANNELS] = {};

  // On every pass, whatever the page. An alarm that goes away and comes back is a new one
  void update(const EngineValues &e, const EngineSettings &s, uint32_t now) {
    const bool counts = now >= ALARM_INHIBIT_MS;
    const float cold = coldOilLimit(e, s, now), notCharging = alternatorLimit(e, s);
    set(ALARM_RPM, counts && e.hasRpm, e.rpm, s.rpm, RPM_DEAD_BAND);
    set(ALARM_OILP, counts && e.hasOilP, e.oilP + e.oilPOffScale * OFF_SCALE_BEYOND, s.oilP, OILP_DEAD_BAND_BAR);
    Limits limits = s.oilT;
    limits.lowCaution = cold;
    set(ALARM_OILT, counts && e.hasOilT, e.oilT + e.oilTOffScale * OFF_SCALE_BEYOND, limits, TEMP_DEAD_BAND_C);
    limits = s.volts;
    limits.lowCaution = fmaxf(limits.lowCaution, notCharging);       // (of a number and NAN: the number)
    set(ALARM_VOLTS, counts && e.hasVolts, e.volts, limits, VOLTS_DEAD_BAND);
    set(ALARM_AMPS, counts && e.hasAmps, e.amps, s.amps, AMPS_DEAD_BAND);
    for (int i = 0; i < 4; i++) {
      set(ALARM_EGT + i, counts && e.hasEgt[i], e.egt[i], s.egt, TEMP_DEAD_BAND_C);
      set(ALARM_CHT + i, counts && e.hasCht[i], e.cht[i], s.cht, TEMP_DEAD_BAND_C);
    }
    for (int i = 0; i < ALARM_CHANNELS; i++) {
      if (level[i] < 2) acked[i] = false;
      else if (starting && counts) acked[i] = true;                  // it was there from the start
    }
    if (counts) starting = false;
  }

  bool unacknowledged(int first = 0, int count = ALARM_CHANNELS) const {
    for (int i = first; i < first + count; i++) if (level[i] == 2 && !acked[i]) return true;
    return false;
  }
  // The alarms of these channels (AckChannel's bits) that are on stop flashing. Returns the ones it was for
  uint16_t acknowledge(uint16_t channels = 0xFFFF) {
    uint16_t taken = 0;
    for (int i = 0; i < ALARM_CHANNELS; i++) {
      const uint16_t bit = 1 << (i < ALARM_EGT ? i : i - ALARM_EGT + ACK_EGT);      // (no manifold pressure here)
      if (level[i] != 2 || !(channels & bit)) continue;
      acked[i] = true;
      taken |= bit;
    }
    return taken;
  }
  // The worst level of a group of channels (the four cylinders of EGT or of CHT)
  int worst(int first, int count) const {
    int most = 0;
    for (int i = first; i < first + count; i++) if (level[i] > most) most = level[i];
    return most;
  }

private:
  bool starting = true, takeoffRpm = false, chargingRpm = false, running = false;
  uint32_t runningSince = 0;

  // NAN is an off limit, asked for before any sum with it: on the RP2040 NAN + 1 is infinity, and everything is below that
  static bool below(float value, float limit, float band) { return !isnan(limit) && value < limit + band; }
  static bool above(float value, float limit, float band) { return !isnan(limit) && value > limit - band; }
  static int levelOf(float value, const Limits &l, float band) {
    if (below(value, l.lowAlarm, band) || above(value, l.highAlarm, band)) return 2;
    if (below(value, l.lowCaution, band) || above(value, l.highCaution, band)) return 1;
    return 0;
  }
  // Getting worse is at once; a level is kept until the value is the dead band back inside its limit
  void set(int channel, bool counts, float value, const Limits &limits, float deadBand) {
    if (!counts) { level[channel] = 0; return; }
    const int now = levelOf(value, limits, 0), kept = levelOf(value, limits, deadBand);
    level[channel] = max(now, level[channel] < kept ? level[channel] : kept);
  }
  static int max(int a, int b) { return a > b ? a : b; }

  // The oil temperature that is too cold now: for take-off with the RPM up, and once the engine has run a while. NAN when
  // neither counts. While the RDAC is lost the time goes on
  float coldOilLimit(const EngineValues &e, const EngineSettings &s, uint32_t now) {
    if (e.rdac) {
      const bool runs = e.hasRpm ? e.rpm >= RUNNING_RPM : e.hasOilP && e.oilP >= RUNNING_OILP_BAR;
      if (runs && !running) runningSince = now;
      running = runs;
    }
    takeoffRpm = e.hasRpm && e.rpm > s.takeoffRpm - (takeoffRpm ? RPM_DEAD_BAND : 0);
    const bool longEnough = running && now - runningSince >= s.runningMs;
    return fmaxf(takeoffRpm ? s.takeoffBelow : NAN, longEnough ? s.runningBelow : NAN);
  }
  // The volts that are too few with the engine turning fast enough to charge
  float alternatorLimit(const EngineValues &e, const EngineSettings &s) {
    chargingRpm = e.hasRpm && e.rpm > s.alternatorRpm - (chargingRpm ? RPM_DEAD_BAND : 0);
    return chargingRpm ? s.alternatorBelow : NAN;
  }
};
