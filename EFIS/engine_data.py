"""Engine data from the MGL RDAC XF for the EFIS engine page (PLAN.md item 26).

No CAN and no websocket in here, so every rule can be tested alone. The server feeds it the RDAC frames it
hears and publishes what evaluate() returns as "engine" in the JSON.

The server keeps the facts; the web page decides what to show (wording, colours, flashing, the alert list),
as in module_status.py. The rules are the round display's (ESP32-S3_EFIS/BackupEFIS/EngineData.ino), so the
two agree:
  - Conversions from Protocol/engine_conversions.yaml (version 1.1.4); the constants are copied here so the
    server needs no YAML (tests/test_engine_data.py checks them against the table where PyYAML is installed).
  - The RDAC sends by itself (nothing asks it). It sends no heartbeat, so it is lost when 0x208 stops.
  - Nothing alarms, and no sender counts as failed, for the first 10 s after start (the Blaze rule).
  - Each limit is a plain threshold. Getting worse is at once; a level is kept until the value is back inside
    its limit by a dead band, so a value sitting on a limit does not flicker.
  - An oil sender past the end of its range is not failed (David, 2026-12-05: a cold start must not show red X's):
    its value is held at the end of the range and marked "lo" or "hi" (off_scale), and its limits are checked with
    that value. Cold oil below 104 F is LO (no alarm); oil pressure above about 77 psi is HI (no alarm); oil
    temperature above 320 F is HI (an alarm).
  - A sender that is open or shorted (a broken or chafed wire), an oil pressure sender reading more than it can
    (past its end stop: a bad connection), or a thermocouple outside -50 to 1100 C has no value and is "failed" at
    once (the red X). For the ENGINE annunciation it must stay failed 1 s, and good again 10 s, so a loose one is
    not a new failure each time.
  - Low oil pressure counts only with the engine running, once the RPM is known (until then always).
  - Running: by RPM once it is known, until then by oil pressure.
Units are those of the table: bar, degrees C, volts, amps, inHg, rpm. The page converts to psi and F.
MAP and amps are None until their senders are calibrated (PLAN items 10 and 11). The RPM is
from RPM 1 (the stator), RPM 2 (the ring gear) or the higher of the two: their pulses a revolution, which is used and
the RPM limits are settings (aircraft_settings.py "engine_speed", set as EngineData.speed).

How it is used (aio_server.py):
    engine = EngineData(time.monotonic())
    engine.on_frame(can_id, data_bytes, now)      # for CAN IDs 0x202 to 0x208
    facts = engine.evaluate(now)                  # about every 0.1 s
"""

import math
import struct

import aircraft_settings

VERSION = "1.0.3"

# -----------------------------------------------------------------------------
# The RDAC frames (address 32: ID = 0x200 + type, Protocol/mgl_can_messages.yaml)
# -----------------------------------------------------------------------------
ID_TC_1_4 = 0x202       # thermocouples 1 to 4 (EGT 1 to 4), int16 degrees C before the cold junction
ID_TC_5_8 = 0x203       # thermocouples 5 to 8 (CHT 1 to 4)
ID_ANALOG = 0x205       # oil temperature, oil pressure (raw divider readings)
ID_SUPPLY = 0x207       # cold junction (int16 degrees C), supply volts (raw)
ID_RPM_MAP = 0x208      # rpm, MAP (raw), current (raw); every 200 ms
RDAC_IDS = (ID_TC_1_4, ID_TC_5_8, ID_ANALOG, ID_SUPPLY, ID_RPM_MAP)

RDAC_LOST_S = 1.0       # 0x208 older than this: the RDAC is lost and every engine value is missing
FRAME_TIMEOUT_S = 1.5   # the other frames (every 500 ms)

# -----------------------------------------------------------------------------
# Conversions (Protocol/engine_conversions.yaml)
# -----------------------------------------------------------------------------
ADC_FULL_SCALE = 3908   # an open input reads this
OILP_PULLUP_OHM = 1000
OILT_PULLUP_OHM = 1500
OILP_QUADRATIC = (-0.3682, 36.465, 10.648)     # VDO 5 bar: ohm = a p^2 + b p + c, p in bar
OILP_RANGE_BAR = (0, 5)
OILP_RANGE_MARGIN_BAR = 0.3                    # a little past 5 bar still reads; beyond is HI
OILP_FAILED_OHM = 250       # more than the sender can read (its end stop is about 190 to 200 ohm): a bad connection
OILT_STEINHART_HART = (0.0015525513345798962, 0.00028091203795547765, -4.1934592032947954e-07)  # VDO 150 C
OILT_RANGE_C = (40, 160)
SUPPLY_COUNTS_PER_VOLT = 57.3758
RPM_SCALED_FROM = 50000     # an RPM reading from here up counts in tens: 51000 is 60000 (MGL CAN protocol, RDAC XF message 8)
MAP_ZERO_RAW = None         # None: the MAP sensor is not calibrated yet
MAP_INHG_PER_COUNT = None
AMPS_ZERO_RAW = None        # None: the current sensor is not calibrated yet (PLAN item 11)
AMPS_PER_COUNT = None
TC_LOWEST_C = -50           # a thermocouple outside these is a failed probe
TC_HIGHEST_C = 1100

# -----------------------------------------------------------------------------
# Limits (the table's thresholds; None = off) and the rules around them
# -----------------------------------------------------------------------------
INHIBIT_S = 10.0            # no caution, alarm or failed sender for this long after start
SENDER_FAILED_S = 1.0       # failed this long before it counts (longer than the 500 ms between frames)
SENDER_GOOD_S = 10.0        # and good this long before it is working again
RUNNING_RPM = 500
RUNNING_OILP_BAR = 0.35     # 5 psi: "running" until the RPM is known

# (low alarm, low caution, high caution, high alarm, dead band)
LIMITS = {
    # (the RPM limits are settings: aircraft_settings.DEFAULT_ENGINE_SPEED)
    "oil_p": (0.7, 1.4, None, None, 1 / 14.5038),     # dead band 1 psi
    "oil_t": (None, None, 110, 116, 2 / 1.8),         # 2 F
    "volts": (11.0, 12.0, 14.8, 15.5, 0.1),
    "egt":   (None, None, None, 760, 2 / 1.8),        # no EGT caution (decided 2026-10-26)
    "cht":   (None, None, 216, 232, 2 / 1.8),
}

RPM_DEAD_BAND = 20

NORMAL, CAUTION, ALARM = 0, 1, 2


# -----------------------------------------------------------------------------
# Conversions
# -----------------------------------------------------------------------------
def sender_ohms(raw, pullup_ohm):
    """Sender resistance from the raw divider reading; None if the input is open or shorted."""
    if raw is None or raw <= 0 or raw >= ADC_FULL_SCALE - 20:
        return None
    return pullup_ohm * raw / (ADC_FULL_SCALE - raw)


def oil_pressure_bar(ohms):
    """VDO 5 bar sender: (bar, off_scale). 0 below its zero resistance; past the range (5 bar and a margin) the
    end of the range and "hi"; (None, None) if open, shorted or past what the sender can read (a failed sender)."""
    if ohms is None or ohms > OILP_FAILED_OHM:
        return None, None
    a, b, c = OILP_QUADRATIC
    if ohms <= c:
        return 0.0, None
    top = OILP_RANGE_BAR[1] + OILP_RANGE_MARGIN_BAR
    disc = b * b - 4 * a * (c - ohms)
    if disc < 0:
        return top, "hi"        # past the top of the quadratic: far past the range
    p = (-b + math.sqrt(disc)) / (2 * a)
    return (top, "hi") if p > top else (p, None)


def oil_temp_c(ohms):
    """VDO 150 C sender (Steinhart-Hart): (degrees C, off_scale). Outside 40 to 160 C the end of the range and
    "lo" or "hi"; (None, None) if open or shorted (a failed sender)."""
    if ohms is None:
        return None, None
    a, b, c = OILT_STEINHART_HART
    ln = math.log(ohms)
    t = 1.0 / (a + b * ln + c * ln ** 3) - 273.15
    if t < OILT_RANGE_C[0]:
        return float(OILT_RANGE_C[0]), "lo"
    if t > OILT_RANGE_C[1]:
        return float(OILT_RANGE_C[1]), "hi"
    return t, None


def alarm_level(value, limits, before):
    """0 normal, 1 caution, 2 alarm. A missing value never alarms. Getting worse is at once; the level before
    is kept until the value is the dead band back inside its limit."""
    if value is None:
        return NORMAL
    low_alarm, low_caution, high_caution, high_alarm, dead_band = limits

    def level(band):
        if (low_alarm is not None and value < low_alarm + band) or \
           (high_alarm is not None and value > high_alarm - band):
            return ALARM
        if (low_caution is not None and value < low_caution + band) or \
           (high_caution is not None and value > high_caution - band):
            return CAUTION
        return NORMAL

    return max(level(0), min(before, level(dead_band)))


def rpm_pulses(raw):
    """Pulses a minute from an RPM reading; at most 205350."""
    return raw if raw < RPM_SCALED_FROM else RPM_SCALED_FROM + (raw - RPM_SCALED_FROM) * 10


class EngineData:
    def __init__(self, now):
        """now: time.monotonic() at start (the 10 s inhibit runs from here)."""
        # the RPM sensors and limits in use (the server keeps them the same as the aircraft settings)
        self.speed = dict(aircraft_settings.DEFAULT_ENGINE_SPEED)
        self._start = now
        self._frames = {}                 # CAN ID -> (data bytes, time it arrived)
        self._levels = {"rpm": 0, "oil_p": 0, "oil_t": 0, "volts": 0, "egt": [0] * 4, "cht": [0] * 4}
        # the senders that can fail: whether each counts as failed, and since when it has disagreed
        self._sender_failed = {"oil_p": False, "oil_t": False, "egt": [False] * 4, "cht": [False] * 4}
        self._changing = {"oil_p": None, "oil_t": None, "egt": [None] * 4, "cht": [None] * 4}
        self._max_egt = [None] * 4        # the highest this flight (since start), degrees C
        self._max_cht = [None] * 4
        self._running_s = 0.0             # the engine running since start
        self._last_now = None
        self._worse = 0                   # counts the times something got worse (an alert arrived)

    # --- from the bus -------------------------------------------------------

    def on_frame(self, can_id, data, now):
        """An RDAC frame. Returns True if it is one this module uses."""
        if can_id not in RDAC_IDS:
            return False
        self._frames[can_id] = (bytes(data), now)
        return True

    # --- the values ---------------------------------------------------------

    def _fresh(self, can_id, now, timeout):
        frame = self._frames.get(can_id)
        return frame is not None and now - frame[1] <= timeout

    def _int16(self, can_id, offset, signed=True):
        d = self._frames[can_id][0]
        if len(d) < offset + 2:
            return None
        return struct.unpack_from("<h" if signed else "<H", d, offset)[0]

    def _values(self, now):
        """The engine values from the frames, and which senders have no value because they are bad."""
        v = {"rdac": self._fresh(ID_RPM_MAP, now, RDAC_LOST_S),
             "rpm": None, "rpm_pulses": [None, None], "map": None, "oil_p": None, "oil_t": None, "volts": None, "amps": None,
             "egt": [None] * 4, "cht": [None] * 4, "off_scale": {"oil_p": None, "oil_t": None}}
        bad = {"oil_p": False, "oil_t": False, "egt": [False] * 4, "cht": [False] * 4}
        if not v["rdac"]:
            return v, bad
        supply = self._fresh(ID_SUPPLY, now, FRAME_TIMEOUT_S)
        cold_junction = self._int16(ID_SUPPLY, 0) if supply else None
        for i in range(8):
            frame_id = ID_TC_1_4 if i < 4 else ID_TC_5_8
            c = None
            if cold_junction is not None and self._fresh(frame_id, now, FRAME_TIMEOUT_S):
                tc = self._int16(frame_id, 2 * (i % 4))
                if tc is not None and TC_LOWEST_C <= tc + cold_junction <= TC_HIGHEST_C:
                    c = tc + cold_junction
            group = "egt" if i < 4 else "cht"
            v[group][i % 4] = c
            bad[group][i % 4] = c is None
        if self._fresh(ID_ANALOG, now, FRAME_TIMEOUT_S):
            v["oil_t"], v["off_scale"]["oil_t"] = oil_temp_c(
                sender_ohms(self._int16(ID_ANALOG, 0, False), OILT_PULLUP_OHM))
            v["oil_p"], v["off_scale"]["oil_p"] = oil_pressure_bar(
                sender_ohms(self._int16(ID_ANALOG, 2, False), OILP_PULLUP_OHM))
        bad["oil_t"] = v["oil_t"] is None
        bad["oil_p"] = v["oil_p"] is None
        if supply:
            raw = self._int16(ID_SUPPLY, 2, False)
            v["volts"] = None if raw is None else raw / SUPPLY_COUNTS_PER_VOLT
        v["rpm_pulses"] = [None if raw is None else rpm_pulses(raw)
                           for raw in (self._int16(ID_RPM_MAP, 0, False), self._int16(ID_RPM_MAP, 2, False))]
        raw_map = self._int16(ID_RPM_MAP, 4, False)
        raw_amps = self._int16(ID_RPM_MAP, 6, False)
        rpms = [pulses / self.speed[f"pulses_{i}"] for i, pulses in enumerate(v["rpm_pulses"], 1)
                if self.speed["show"] in (f"rpm{i}", "highest") and self.speed[f"pulses_{i}"] and pulses is not None]
        v["rpm"] = max(rpms, default=None)
        if MAP_ZERO_RAW is not None and MAP_INHG_PER_COUNT is not None and raw_map is not None:
            v["map"] = (raw_map - MAP_ZERO_RAW) * MAP_INHG_PER_COUNT
        if AMPS_ZERO_RAW is not None and AMPS_PER_COUNT is not None and raw_amps is not None:
            v["amps"] = (raw_amps - AMPS_ZERO_RAW) * AMPS_PER_COUNT
        return v, bad

    # --- the senders --------------------------------------------------------

    def _update_sender(self, failed, counted, changing, now):
        """One sender: returns (counts as failed, since when it has disagreed, newly failed)."""
        if failed == counted:
            return counted, None, False
        if changing is None:
            return counted, now, False
        if now - changing >= (SENDER_FAILED_S if failed else SENDER_GOOD_S):
            return failed, None, failed
        return counted, changing, False

    def _update_senders(self, rdac, bad, now):
        """Keep which senders count as failed. Nothing in the first 10 s, and while the RDAC is lost they stay as
        they were (so the RDAC coming back does not make an old failure a new one). True if one newly failed."""
        if now - self._start < INHIBIT_S:
            return False
        newly = False
        for name in ("oil_p", "oil_t"):
            if not rdac:
                self._changing[name] = None
                continue
            self._sender_failed[name], self._changing[name], n = self._update_sender(
                bad[name], self._sender_failed[name], self._changing[name], now)
            newly = newly or n
        for name in ("egt", "cht"):
            for i in range(4):
                if not rdac:
                    self._changing[name][i] = None
                    continue
                self._sender_failed[name][i], self._changing[name][i], n = self._update_sender(
                    bad[name][i], self._sender_failed[name][i], self._changing[name][i], now)
                newly = newly or n
        return newly

    # --- every 0.1 s --------------------------------------------------------

    def evaluate(self, now):
        """Work out the values, levels and failures at `now`; returns the facts for the JSON (a dict)."""
        dt = 0.0 if self._last_now is None else max(0.0, now - self._last_now)
        self._last_now = now
        v, bad = self._values(now)
        inhibit = now - self._start < INHIBIT_S

        if v["rpm"] is not None:
            running = v["rpm"] >= RUNNING_RPM
        else:
            running = v["oil_p"] is not None and v["oil_p"] >= RUNNING_OILP_BAR
        if running:
            self._running_s += dt

        before = {k: (list(x) if isinstance(x, list) else x) for k, x in self._levels.items()}
        if inhibit or not v["rdac"]:
            levels = {"rpm": 0, "oil_p": 0, "oil_t": 0, "volts": 0, "egt": [0] * 4, "cht": [0] * 4}
        else:
            oil_p_counts = v["rpm"] is None or running
            s = self.speed          # the low RPM limits too: a stopped engine is not an alarm
            rpm_limits = (s["low_alarm"] if running else None, s["low_caution"] if running else None,
                          s["high_caution"], s["high_alarm"], RPM_DEAD_BAND)
            levels = {
                "rpm": alarm_level(v["rpm"], rpm_limits, before["rpm"]),
                "oil_p": alarm_level(v["oil_p"] if oil_p_counts else None, LIMITS["oil_p"], before["oil_p"]),
                "oil_t": alarm_level(v["oil_t"], LIMITS["oil_t"], before["oil_t"]),
                "volts": alarm_level(v["volts"], LIMITS["volts"], before["volts"]),
                "egt": [alarm_level(v["egt"][i], LIMITS["egt"], before["egt"][i]) for i in range(4)],
                "cht": [alarm_level(v["cht"][i], LIMITS["cht"], before["cht"][i]) for i in range(4)],
            }
        self._levels = levels

        worse = any(levels[k] > before[k] for k in ("rpm", "oil_p", "oil_t", "volts")) or \
            any(levels[k][i] > before[k][i] for k in ("egt", "cht") for i in range(4))
        if self._update_senders(v["rdac"], bad, now):
            worse = True
        if worse:
            self._worse += 1

        for i in range(4):
            if v["egt"][i] is not None:
                self._max_egt[i] = v["egt"][i] if self._max_egt[i] is None else max(self._max_egt[i], v["egt"][i])
            if v["cht"][i] is not None:
                self._max_cht[i] = v["cht"][i] if self._max_cht[i] is None else max(self._max_cht[i], v["cht"][i])

        all_levels = [levels["rpm"], levels["oil_p"], levels["oil_t"], levels["volts"]] + levels["egt"] + levels["cht"]
        any_failed = self._sender_failed["oil_p"] or self._sender_failed["oil_t"] or \
            any(self._sender_failed["egt"]) or any(self._sender_failed["cht"])
        return {
            "version": VERSION,
            "rdac": v["rdac"],                  # the RDAC is heard
            "rpm": v["rpm"],
            "rpm_pulses": v["rpm_pulses"],      # pulses a minute at RPM 1 and RPM 2, for the page of their settings
            "map_inhg": v["map"],
            "oil_p_bar": v["oil_p"],
            "oil_t_c": v["oil_t"],
            "off_scale": v["off_scale"],        # oil_p, oil_t: None, "lo" or "hi" (the value is the end of the range)
            "volts": v["volts"],
            "amps": v["amps"],
            "egt_c": v["egt"],
            "cht_c": v["cht"],
            "max_egt_c": list(self._max_egt),   # the highest this flight
            "max_cht_c": list(self._max_cht),
            # the sender has no value because it is open or shorted (the red X); only with the RDAC heard
            "failed": {"oil_p": v["rdac"] and bad["oil_p"], "oil_t": v["rdac"] and bad["oil_t"],
                       "egt": [v["rdac"] and b for b in bad["egt"]], "cht": [v["rdac"] and b for b in bad["cht"]]},
            "levels": levels,                   # 0 normal, 1 caution, 2 alarm
            "alert_level": max(all_levels),     # the worst, for the ENGINE annunciation
            # for the amber ENGINE: the RDAC lost or a sender failed for 1 s (not in the first 10 s)
            "data_fault": not inhibit and (not v["rdac"] or any_failed),
            "worse_count": self._worse,         # goes up each time something gets worse (a new alert)
            "inhibit": inhibit,
            "running": running,
            "running_s": round(self._running_s, 1),
        }
