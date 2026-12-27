// EngineData.h - part of Backup_Display (see VERSION in Backup_Display.ino)
//
// The engine values from the RDAC's raw numbers, and their cautions and alarms, with the settings the displays share
// (EngineSettings.h). The conversions are in Protocol/engine_conversions.yaml; the rules are those of the round display
// (BackupEFIS EngineData.ino) and the EFIS (engine_data.py): change them together. EFIS/tests/test_settings_follow.py gives
// this and the EFIS the same numbers and compares the results.
//
// The limits work as warning lights: they count with the engine stopped too. Only the cautions for cold oil and for an
// alternator that does not charge need the engine turning. Nothing for the first 10 s after power-up, and an alarm that is
// already there when they end counts as acknowledged: it does not flash.
#pragma once
#include "EngineSettings.h"

const uint32_t ALARM_INHIBIT_MS = 10000;             // no caution or alarm for 10 s after power-up (the Blaze EMS-2 rule)
const float RDAC_ADC_FULL_SCALE = 3908;              // an open input reads this
const int RDAC_RAW_OPEN = 3888;                      // and this or more is an open input
const float OILP_PULLUP_OHM = 1000, OILT_PULLUP_OHM = 1500;
const float OILP_FAILED_OHM = 250;                   // more than the oil pressure sender can read: a bad connection
const float OILP_TOP_BAR = 5.3f;                     // a little past the sender's 5 bar still reads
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
  int egt[4] = { 0, 0, 0, 0 }, cht[4] = { 0, 0, 0, 0 };      // deg C; with one CHT probe a head: the left, the right
};

// Sender resistance from the raw divider reading, -1 when the input is open or shorted
inline float senderOhms(int raw, float pullupOhm) {
  if (raw <= 0 || raw >= RDAC_RAW_OPEN) return -1;
  return pullupOhm * raw / (RDAC_ADC_FULL_SCALE - raw);
}

// VDO 5 bar (80 psi) sender: R = a p^2 + b p + c. NAN when it has failed (open, shorted or more than it can read)
inline float oilPressureBar(float ohms, int &offScale) {
  offScale = 0;
  if (ohms < 0 || ohms > OILP_FAILED_OHM) return NAN;
  const float a = -0.3682f, b = 36.465f, c = 10.648f;
  if (ohms <= c) return 0;
  const float disc = b * b - 4 * a * (c - ohms);
  const float p = disc < 0 ? OILP_TOP_BAR + 1 : (-b + sqrtf(disc)) / (2 * a);
  if (p <= OILP_TOP_BAR) return p;
  offScale = 1;
  return OILP_TOP_BAR;
}

// VDO 150 degC (300 F) sender, from VDO's curve table 2: ohm and degrees C, straight lines in 1/T against ln(R) between them.
// NAN when open or shorted
inline float oilTempC(float ohms, int &offScale) {
  static const float POINTS[][2] = {
    { 15.11f, 160 }, { 18.59f, 150 }, { 23.0f, 140 }, { 28.81f, 130 }, { 36.51f, 120 }, { 47.24f, 110 }, { 61.92f, 100 },
    { 82.96f, 90 }, { 112.08f, 80 }, { 155.29f, 70 }, { 221.17f, 60 }, { 322.17f, 50 }, { 481.53f, 40 }, { 739.98f, 30 },
    { 1168.64f, 20 }, { 1905.87f, 10 }, { 3240.18f, 0 }, { 5720.88f, -10 }, { 10540.68f, -20 }, { 19149.2f, -30 }, { 36563.56f, -40 } };
  const int last = sizeof(POINTS) / sizeof(POINTS[0]) - 1;
  offScale = 0;
  if (ohms < 0) return NAN;
  if (ohms < POINTS[0][0]) { offScale = 1; return POINTS[0][1]; }
  if (ohms > POINTS[last][0]) { offScale = -1; return POINTS[last][1]; }
  int i = 1;
  while (i < last && ohms > POINTS[i][0]) i++;
  const float t0 = 1 / (POINTS[i - 1][1] + 273.15f), t1 = 1 / (POINTS[i][1] + 273.15f);
  return 1 / (t0 + (t1 - t0) * logf(ohms / POINTS[i - 1][0]) / logf(POINTS[i][0] / POINTS[i - 1][0])) - 273.15f;
}

// One probe. An input of 0 is a probe that is not fitted
inline void readProbe(const RdacRaw &raw, int input, bool &has, int &value) {
  has = false;
  if (input < 1 || !raw.supplyOk || !raw.tcOk[input > 4]) return;
  value = raw.tc[input - 1] + raw.coldJunction;
  has = value >= TC_LOWEST_C && value <= TC_HIGHEST_C;
}

inline void engineFromRdac(EngineValues &e, const RdacRaw &raw, const EngineSettings &s) {
  e.rdac = raw.heard;
  if (!raw.heard) return;                            // the RDAC is lost: everything stays missing
  for (int i = 0; i < 4; i++) {
    readProbe(raw, s.egtTc[i], e.hasEgt[i], e.egt[i]);
    readProbe(raw, s.chtKnown ? s.chtTc[i] : 0, e.hasCht[i], e.cht[i]);
  }
  e.oilT = oilTempC(senderOhms(raw.oilT, OILT_PULLUP_OHM), e.oilTOffScale);
  e.hasOilT = s.oilTKnown && raw.analogOk && !isnan(e.oilT);
  e.oilP = oilPressureBar(senderOhms(raw.oilP, OILP_PULLUP_OHM), e.oilPOffScale);
  e.hasOilP = s.oilPKnown && raw.analogOk && !isnan(e.oilP);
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
  void acknowledge() {
    for (int i = 0; i < ALARM_CHANNELS; i++) if (level[i] == 2) acked[i] = true;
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

  static int levelOf(float value, const Limits &l, float band) {     // a comparison with NAN is false: an off limit never trips
    if (value < l.lowAlarm + band || value > l.highAlarm - band) return 2;
    if (value < l.lowCaution + band || value > l.highCaution - band) return 1;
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
