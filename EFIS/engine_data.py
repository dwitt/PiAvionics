"""Engine data from the MGL RDAC XF for the EFIS engine page (PLAN.md item 26).

No CAN and no websocket in here, so every rule can be tested alone. The server feeds it the RDAC frames it
hears and publishes what evaluate() returns as "engine" in the JSON.

The server keeps the facts; the web page decides what to show (wording, colours, flashing, the alert list),
as in module_status.py. The rules are the round display's (ESP32-S3_EFIS/BackupEFIS/EngineData.ino), so the
two agree:
  - Conversions from Protocol/engine_conversions.yaml (version 1.1.11); the constants are copied here so the
    server needs no YAML (tests/test_engine_data.py checks them against the table where PyYAML is installed).
  - The RDAC sends by itself (nothing asks it). It sends no heartbeat, so it is lost when 0x208 stops.
  - Nothing alarms, and no sender counts as failed, for the first 10 s after start (the Blaze rule).
  - Each limit is a plain threshold. Getting worse is at once; a level is kept until the value is back inside
    its limit by a dead band, so a value sitting on a limit does not flicker.
  - An oil sender past the end of its range is not failed (David, 2026-12-05: a cold start must not show red X's):
    its value is held at the end of the range and marked "lo" or "hi" (off_scale), and its limits are checked with
    that value. With the VDO 5 bar and 150 C senders oil below -40 F is LO, pressure above about 77 psi HI
    and a temperature above 320 F HI.
  - A sender that is open or shorted (a broken or chafed wire), an oil pressure sender reading more than it can
    (past its end stop: a bad connection), or a thermocouple outside -50 to 1100 C has no value and is "failed" at
    once (the red X). For the ENGINE annunciation it must stay failed 1 s, and good again 10 s, so a loose one is
    not a new failure each time.
  - The limits work as warning lights (David, 2026-12-26): they count with the engine stopped too. An alarm that is
    already there when the 10 s end counts as acknowledged: the page shows it steady red. Any other flashes until
    a person acknowledges it, here or on another display (acknowledge(), alarm_ack.py). Once it has gone out it is an alarm like any other. Only the cautions for cold oil and for the
    alternator need the engine turning.
  - Running: by RPM once it is known, until then by oil pressure.
Units are those of the table: bar, degrees C, volts, amps, inHg, rpm. The page converts to psi and F.
The manifold pressure sensor's scale is its data sheet's, and the volts and it have a small correction (settings). The
amps are None until the current sensor's zero and scale are set. The volts have one more caution, for an alternator that
does not charge: too few volts with the RPM up. The RPM is
from RPM 1 (the stator), RPM 2 (the ring gear) or the higher of the two: their pulses a revolution, which is used and
the RPM limits are settings (aircraft_settings.py "engine_speed"), and so are the oil limits, gauges and senders, and
the EGT and CHT limits and which thermocouple input each probe is on (EngineData.use()). There can be one CHT probe for
each cylinder or one for each head: then the first CHT is the left head's and the second the right's. Two cautions are for cold oil: with the RPM up for take-off, and once the engine has run a while.

The engine hours, the oil change and the flight time are kept the same as the round display's (engine_times.py, self.times);
evaluate() counts them. The fuel level and flow have no value until their senders are fitted and set.

How it is used (aio_server.py):
    engine = EngineData(time.monotonic())
    engine.on_frame(can_id, data_bytes, now)      # for CAN IDs 0x201 to 0x208
    facts = engine.evaluate(now)                  # about every 0.1 s
"""

import math
import struct

import aircraft_settings
import alarm_ack
import engine_times
import settings_share

VERSION = "1.0.12"

# -----------------------------------------------------------------------------
# The RDAC frames (address 32: ID = 0x200 + type, Protocol/mgl_can_messages.yaml)
# -----------------------------------------------------------------------------
ID_FUEL_FLOW = 0x201    # the fuel flow sender's pulses in the last 4 s; every 4 s
ID_TC_1_4 = 0x202       # thermocouples 1 to 4, int16 degrees C before the cold junction
ID_TC_5_8 = 0x203       # thermocouples 5 to 8
ID_ANALOG = 0x205       # oil temperature, oil pressure (raw divider readings)
ID_FUEL = 0x206         # fuel pressure, coolant, fuel level 1 and 2 (raw)
ID_SUPPLY = 0x207       # cold junction (int16 degrees C), supply volts (raw)
ID_RPM_MAP = 0x208      # rpm, MAP (raw), current (raw); every 200 ms
RDAC_IDS = (ID_FUEL_FLOW, ID_TC_1_4, ID_TC_5_8, ID_ANALOG, ID_FUEL, ID_SUPPLY, ID_RPM_MAP)

RDAC_LOST_S = 1.0       # 0x208 older than this: the RDAC is lost and every engine value is missing
FRAME_TIMEOUT_S = 1.5   # the other frames (every 500 ms)
FLOW_TIMEOUT_S = 9.0    # 0x201
FLOW_COUNT_S = 4

# -----------------------------------------------------------------------------
# Conversions (Protocol/engine_conversions.yaml)
# -----------------------------------------------------------------------------
ADC_FULL_SCALE = 3908   # an open input reads this
OILP_PULLUP_OHM = 1000
OILT_PULLUP_OHM = 1500
# The VDO oil pressure senders: (a, b, c) of ohm = a p^2 + b p + c, p in bar (VDO's curve tables I, III and IV), and the
# highest that still reads, a little past the range; beyond is HI
OILP_CURVES = {
    "vdo_2": ((-3.1515, 93.686, 9.6307), 2.12),
    "vdo_5": ((-0.3682, 36.465, 10.648), 5.3),
    "vdo_10": ((-0.4108, 21.475, 10.241), 10.6),
}
OILP_FAILED_OHM = 250       # more than the sender can read (its end stop is about 190 to 200 ohm): a bad connection
# The VDO oil temperature senders: (ohm, degrees C) every 10 C, from VDO's curve tables 1 (92-027-004) and 2 (92-027-006).
# Between them as a custom sender's points (curve_reading()), within 0.2 C of the table's steps of 5 C.
OILT_CURVES = {
    "vdo_120": [
        (10.96, 150), (13.75, 140), (17.44, 130), (22.44, 120), (29.12, 110), (38.47, 100), (51.21, 90),
        (70.12, 80), (97.05, 70), (134.03, 60), (197.29, 50), (291.46, 40), (439.29, 30), (676.95, 20),
        (1075.63, 10), (1743.15, 0), (2929.9, -10), (5067.6, -20), (9134.53, -30), (17162.35, -40)],
    "vdo_150": [
        (15.11, 160), (18.59, 150), (23.0, 140), (28.81, 130), (36.51, 120),
        (47.24, 110), (61.92, 100), (82.96, 90), (112.08, 80), (155.29, 70), (221.17, 60), (322.17, 50),
        (481.53, 40), (739.98, 30), (1168.64, 20), (1905.87, 10), (3240.18, 0), (5720.88, -10), (10540.68, -20),
        (19149.2, -30), (36563.56, -40)],
}
OFF_SCALE_BEYOND = 0.01     # LO is below the end of the sender's range and HI above it: a limit at the end counts
SUPPLY_COUNTS_PER_VOLT = 57.3758
RPM_SCALED_FROM = 50000     # an RPM reading from here up counts in tens: 51000 is 60000 (MGL CAN protocol, RDAC XF message 8)
# The RDAC's MAP sensor, a Freescale MPX4250A: output / supply = 0.004 kPa - 0.04, read as 0 to 4095 of the supply
MAP_INHG_PER_COUNT = 0.0180282
MAP_INHG_AT_0 = 2.95300
MAP_RAW_LOWEST = 82         # less is a sensor that is not connected (it cannot read under 15 kPa),
AMPS_RAW_LOWEST = 200       # (the current sensor gives 0.5 to 4.5 V)
SENSOR_RAW_OPEN = ADC_FULL_SCALE - 20       # and this or more is an open input
SMOOTH_RAW = 0.2            # for the calibrations: how much of each new reading counts (one every 200 ms)
SMOOTH_RAW_JUMP = 20        # a bigger change is taken at once
SMOOTH_FUEL = 0.1           # the fuel moves in the tank (one reading every 500 ms)
FUEL_RAW_JUMP = 200
HPA_PER_INHG = 33.8639
TC_LOWEST_C = -50           # a thermocouple outside these is a failed probe
TC_HIGHEST_C = 1100
# The RDAC gives every thermocouple's voltage as degrees C of a type K probe, 24.9 mV for 600 C in a straight line (MGL
# CAN protocol, RDAC XF message 2). For a type J probe it is turned back into the voltage: mV every 50 C from -50 C (NIST)
TC_MV_PER_C = 24.9 / 600
TYPE_J_MV = (-2.431, 0.0, 2.585, 5.269, 8.010, 10.779, 13.555, 16.327, 19.090, 21.848, 24.610, 27.393, 30.216, 33.102,
             36.071, 39.132, 42.281)

# -----------------------------------------------------------------------------
# The rules around the limits
# -----------------------------------------------------------------------------
INHIBIT_S = 10.0            # no caution, alarm or failed sender for this long after start
SENDER_FAILED_S = 1.0       # failed this long before it counts (longer than the 500 ms between frames)
SENDER_GOOD_S = 10.0        # and good this long before it is working again
RUNNING_RPM = 500
RUNNING_OILP_BAR = 0.35     # 5 psi: "running" until the RPM is known
LOWEST_AFTER_S = 30.0       # the lowest oil pressure and volts of this flight: from this long after the start,
LOWEST_WAIT_S = 5           # and only if the engine still runs this much later

# (the limits are settings: aircraft_settings.py)
VOLTS_DEAD_BAND = 0.1
AMPS_DEAD_BAND = 1
MAP_DEAD_BAND = 0.2                 # inHg
RPM_DEAD_BAND = 20
OILP_DEAD_BAND = 1 / 14.5038        # 1 psi
OILT_DEAD_BAND = 2 / 1.8            # 2 F (and the EGT and CHT)

NORMAL, CAUTION, ALARM = 0, 1, 2


# -----------------------------------------------------------------------------
# Conversions
# -----------------------------------------------------------------------------
def sender_ohms(raw, pullup_ohm):
    """Sender resistance from the raw divider reading; None if the input is open or shorted."""
    if raw is None or raw <= 0 or raw >= ADC_FULL_SCALE - 20:
        return None
    return pullup_ohm * raw / (ADC_FULL_SCALE - raw)


def sender_curve(points, unit):
    """A custom sender's points ("ohms_1", unit + "_1" ...) as [(ohms, reading), ...] in the order of the resistance, or
    None if they make no curve (the reading does not rise, or fall, all the way)."""
    curve = sorted((points[f"ohms_{i}"], points[f"{unit}_{i}"]) for i in range(1, aircraft_settings.CURVE_POINTS + 1))
    steps = [(b[0] - a[0], b[1] - a[1]) for a, b in zip(curve, curve[1:])]
    if any(ohms == 0 for ohms, _ in steps) or not (all(v > 0 for _, v in steps) or all(v < 0 for _, v in steps)):
        return None
    return curve


def curve_reading(curve, ohms, temperature):
    """A custom sender's (reading, off_scale) at a resistance, between its points. Past the end points it is "lo" or
    "hi", except a pressure that has come down to 0. A temperature is worked out on 1/T against the logarithm of the
    resistance, which is nearly a straight line for a thermistor."""
    if ohms is None or curve is None:
        return None, None
    if ohms < curve[0][0] or ohms > curve[-1][0]:
        end, other = (curve[0][1], curve[-1][1]) if ohms < curve[0][0] else (curve[-1][1], curve[0][1])
        return float(end), "hi" if end > other else None if end == 0 and not temperature else "lo"
    i = next(i for i in range(1, len(curve)) if ohms <= curve[i][0])
    (r0, v0), (r1, v1) = curve[i - 1], curve[i]
    if temperature:
        t0, t1 = 1 / (v0 + 273.15), 1 / (v1 + 273.15)
        return 1 / (t0 + (t1 - t0) * math.log(ohms / r0) / math.log(r1 / r0)) - 273.15, None
    return v0 + (v1 - v0) * (ohms - r0) / (r1 - r0), None


def oil_pressure_bar(ohms, sender="vdo_5", points=None):
    """An oil pressure sender: (bar, off_scale). 0 below its zero resistance; past the range (and a margin) the end of
    the range and "hi"; (None, None) if open, shorted or past what the sender can read (a failed sender)."""
    if sender == "custom":
        return curve_reading(sender_curve(points, "bar"), ohms, False)
    if ohms is None or ohms > OILP_FAILED_OHM:
        return None, None
    (a, b, c), top = OILP_CURVES[sender]
    if ohms <= c:
        return 0.0, None
    disc = b * b - 4 * a * (c - ohms)
    if disc < 0:
        return top, "hi"        # past the top of the quadratic: far past the range
    p = (-b + math.sqrt(disc)) / (2 * a)
    return (top, "hi") if p > top else (p, None)


def oil_temp_c(ohms, sender="vdo_150", points=None):
    """An oil temperature sender: (degrees C, off_scale). Outside its range (VDO's tables start at -40 C) the end of the
    range and "lo" or "hi"; (None, None) if open or shorted (a failed sender)."""
    return curve_reading(sender_curve(points, "c") if sender == "custom" else OILT_CURVES[sender], ohms, True)


def thermocouple_c(raw, cold_junction, kind="K"):
    """A thermocouple's degrees C from the RDAC's number; None outside the range of a good probe."""
    if raw is None or cold_junction is None:
        return None
    if kind == "J":
        at = (cold_junction + 50) / 50              # the cold junction's own voltage, then back from the sum
        i = max(0, min(len(TYPE_J_MV) - 2, int(at // 1)))
        mv = raw * TC_MV_PER_C + TYPE_J_MV[i] + (TYPE_J_MV[i + 1] - TYPE_J_MV[i]) * (at - i)
        if not TYPE_J_MV[0] <= mv <= TYPE_J_MV[-1]:
            return None
        i = next(i for i in range(1, len(TYPE_J_MV)) if mv <= TYPE_J_MV[i]) - 1
        return 50 * (i + (mv - TYPE_J_MV[i]) / (TYPE_J_MV[i + 1] - TYPE_J_MV[i])) - 50
    c = raw + cold_junction
    return c if TC_LOWEST_C <= c <= TC_HIGHEST_C else None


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
        self._max_egt = [None] * 4        # the highest this flight (since start), degrees C
        self._max_cht = [None] * 4
        self._waiting = None              # the lowest values of each second, until they count (_lowest_values())
        self.reset_extremes()
        self._probes = None               # which thermocouples they are from
        self.use(aircraft_settings.defaults())
        self._running_since = None        # when the engine started, None while it is stopped
        self._takeoff_rpm = False         # the RPM is above the cold oil's take-off RPM
        self._charging_rpm = False        # the RPM is above the alternator's
        self._smooth = {}                 # the MAP and current numbers, smoothed for the calibrations
        self._start = now
        self._frames = {}                 # CAN ID -> (data bytes, time it arrived)
        self._levels = {"rpm": 0, "oil_p": 0, "oil_t": 0, "volts": 0, "amps": 0, "map": 0, "egt": [0] * 4, "cht": [0] * 4}
        # the senders that can fail: whether each counts as failed, and since when it has disagreed
        self._sender_failed = {"oil_p": False, "oil_t": False, "egt": [False] * 4, "cht": [False] * 4}
        self._changing = {"oil_p": None, "oil_t": None, "egt": [None] * 4, "cht": [None] * 4}
        self.times = engine_times.EngineTimes(settings_share.PI)      # the flight time in it is the engine running since start
        self._count_part = 0.0            # part of a millisecond not counted yet
        self._last_now = None
        self._starting = True             # the first 10 s
        self._acked = {k: ([False] * 4 if isinstance(x, list) else False) for k, x in self._levels.items()}
        self._worse = 0                   # counts the times something got worse (an alert arrived)

    def reset_extremes(self):
        """Start this flight's highest and lowest values again."""
        self._max_egt, self._max_cht = [None] * 4, [None] * 4
        self._extremes = {"max_rpm": None, "max_oil_t_c": None, "min_oil_p_bar": None, "min_volts": None}

    def _extreme(self, name, value):
        before = self._extremes[name]
        if value is not None:
            self._extremes[name] = value if before is None else (max if name.startswith("max") else min)(before, value)

    def _lowest_values(self, v, running, now):
        """The lowest oil pressure and volts of this flight, without the start and the stop: from LOWEST_AFTER_S after the
        engine started running, and a value only counts once the engine has run on for another LOWEST_WAIT_S. So the
        values of each second wait their turn, and are forgotten when the engine stops."""
        if not running:
            self._waiting = None
            return
        if self._waiting is None:
            self._waiting, self._lowest_from = [], now + LOWEST_AFTER_S
        second = int(now)
        while self._waiting and self._waiting[0][0] < second - LOWEST_WAIT_S:
            _, oil_p, volts = self._waiting.pop(0)
            self._extreme("min_oil_p_bar", oil_p)
            self._extreme("min_volts", volts)
        if now < self._lowest_from:
            return
        if not self._waiting or self._waiting[-1][0] != second:
            self._waiting.append([second, None, None])
        for i, value in ((1, v["oil_p"]), (2, v["volts"])):
            if value is not None:
                before = self._waiting[-1][i]
                self._waiting[-1][i] = value if before is None else min(before, value)

    def use(self, settings):
        """The settings to use (the server keeps them the same as the aircraft settings): the RPM sensors and limits,
        the oil limits and senders, and the cylinders. With other probes the highest this flight start again."""
        self.speed = settings["engine_speed"]
        self.oil_p = settings["oil_pressure"]
        self.oil_t = settings["oil_temperature"]
        self.oil_p_points = settings["oil_pressure_points"]
        self.oil_t_points = settings["oil_temperature_points"]
        self.electrical = settings["electrical"]
        self.timing = settings["times"]
        self.fuel = settings["fuel"]
        self.cylinders = c = settings["cylinders"]
        probes = [c[name] for name in aircraft_settings.TC_NAMES] + [c["cht_probes"], c["cht_type"]]
        if probes != self._probes:
            self._probes = probes
            self._max_egt, self._max_cht = [None] * 4, [None] * 4

    # --- acknowledging the alarms --------------------------------------------

    def _alarms(self, flashing=False):
        """The alarms that are on, a bit each (alarm_ack.CHANNELS); flashing: only those not acknowledged"""
        channels = 0
        for bit, (name, i) in enumerate(alarm_ack.CHANNELS):
            level, acked = self._levels[name], self._acked[name]
            if i is not None:
                level, acked = level[i], acked[i]
            if level == ALARM and not (flashing and acked):
                channels |= 1 << bit
        return channels

    def acknowledge(self, channels=None):
        """The alarms that are on stop flashing: all of them, or those of these channels (from another display).
        Returns the ones it was for."""
        channels = self._alarms() & (-1 if channels is None else channels)
        for bit, (name, i) in enumerate(alarm_ack.CHANNELS):
            if channels & (1 << bit):
                if i is None:
                    self._acked[name] = True
                else:
                    self._acked[name][i] = True
        return channels

    # --- from the bus -------------------------------------------------------

    def on_frame(self, can_id, data, now):
        """An RDAC frame. Returns True if it is one this module uses."""
        if can_id not in RDAC_IDS or len(data) < (4 if can_id == ID_SUPPLY else 8):     # (a short one is not read)
            return False
        self._frames[can_id] = (bytes(data), now)
        if can_id == ID_RPM_MAP:
            self._smooth_raw(can_id, (("map", 4), ("amps", 6)), SMOOTH_RAW, SMOOTH_RAW_JUMP)
        elif can_id == ID_FUEL:
            self._smooth_raw(can_id, (("fuel_1", 4), ("fuel_2", 6)), SMOOTH_FUEL, FUEL_RAW_JUMP)
        return True

    def _smooth_raw(self, can_id, numbers, part, jump):
        for name, offset in numbers:
            raw = self._int16(can_id, offset, False)
            before = self._smooth.get(name)
            if raw is not None:
                self._smooth[name] = raw if before is None or abs(raw - before) > jump else before + (raw - before) * part

    # --- the values ---------------------------------------------------------

    def _fresh(self, can_id, now, timeout):
        frame = self._frames.get(can_id)
        return frame is not None and now - frame[1] <= timeout

    def _int16(self, can_id, offset, signed=True):
        d = self._frames[can_id][0]
        if len(d) < offset + 2:
            return None
        return struct.unpack_from("<h" if signed else "<H", d, offset)[0]

    def _heads(self):
        """One CHT probe on each head: the first two are the left and the right."""
        return self.cylinders["cht_probes"] == "one_per_head"

    def _off(self, group, i):
        """No probe is fitted there."""
        return self.cylinders[f"{group}_tc_{i + 1}"] is None or (group == "cht" and i > 1 and self._heads())

    def _values(self, now):
        """The engine values from the frames, and which senders have no value because they are bad."""
        v = {"rdac": self._fresh(ID_RPM_MAP, now, RDAC_LOST_S),
             "rpm": None, "rpm_pulses": [None, None], "map": None, "oil_p": None, "oil_t": None, "volts": None, "amps": None,
             "egt": [None] * 4, "cht": [None] * 4, "off_scale": {"oil_p": None, "oil_t": None},
             "oil_ohms": {"oil_p": None, "oil_t": None}, "tc_c": [None] * 8, "tc_j_c": [None] * 8,
             "volts_measured": None, "map_measured": None, "amps_raw": None}
        bad = {"oil_p": False, "oil_t": False, "egt": [False] * 4, "cht": [False] * 4}
        if not v["rdac"]:
            return v, bad
        supply = self._fresh(ID_SUPPLY, now, FRAME_TIMEOUT_S)
        cold_junction = self._int16(ID_SUPPLY, 0) if supply else None
        for i in range(8):
            frame_id = ID_TC_1_4 if i < 4 else ID_TC_5_8
            if self._fresh(frame_id, now, FRAME_TIMEOUT_S):
                raw = self._int16(frame_id, 2 * (i % 4))
                v["tc_c"][i] = thermocouple_c(raw, cold_junction)
                v["tc_j_c"][i] = thermocouple_c(raw, cold_junction, "J")
        for group in ("egt", "cht"):
            readings = v["tc_j_c" if group == "cht" and self.cylinders["cht_type"] == "J" else "tc_c"]
            for i in range(4):
                if not self._off(group, i):
                    v[group][i] = readings[self.cylinders[f"{group}_tc_{i + 1}"] - 1]
                    bad[group][i] = v[group][i] is None
        if self._fresh(ID_ANALOG, now, FRAME_TIMEOUT_S):
            ohms = v["oil_ohms"]
            ohms["oil_t"] = sender_ohms(self._int16(ID_ANALOG, 0, False), OILT_PULLUP_OHM)
            ohms["oil_p"] = sender_ohms(self._int16(ID_ANALOG, 2, False), OILP_PULLUP_OHM)
            v["oil_t"], v["off_scale"]["oil_t"] = oil_temp_c(ohms["oil_t"], self.oil_t["sender"], self.oil_t_points)
            v["oil_p"], v["off_scale"]["oil_p"] = oil_pressure_bar(ohms["oil_p"], self.oil_p["sender"], self.oil_p_points)
        bad["oil_t"] = v["oil_t"] is None
        bad["oil_p"] = v["oil_p"] is None
        if supply:
            raw = self._int16(ID_SUPPLY, 2, False)
            if raw is not None:
                v["volts_measured"] = raw / SUPPLY_COUNTS_PER_VOLT
                v["volts"] = v["volts_measured"] + self.electrical["volts_correction"]
        v["rpm_pulses"] = [None if raw is None else rpm_pulses(raw)
                           for raw in (self._int16(ID_RPM_MAP, 0, False), self._int16(ID_RPM_MAP, 2, False))]
        raw_map = self._int16(ID_RPM_MAP, 4, False)
        raw_amps = self._int16(ID_RPM_MAP, 6, False)
        rpms = [pulses / self.speed[f"pulses_{i}"] for i, pulses in enumerate(v["rpm_pulses"], 1)
                if self.speed["show"] in (f"rpm{i}", "highest") and self.speed[f"pulses_{i}"] and pulses is not None]
        v["rpm"] = max(rpms, default=None)
        s = self.electrical
        if raw_map is not None and MAP_RAW_LOWEST <= raw_map < SENSOR_RAW_OPEN:
            v["map"] = raw_map * MAP_INHG_PER_COUNT + MAP_INHG_AT_0 + s["map_correction"]
            v["map_measured"] = self._smooth["map"] * MAP_INHG_PER_COUNT + MAP_INHG_AT_0
        if raw_amps is not None and AMPS_RAW_LOWEST <= raw_amps < SENSOR_RAW_OPEN:
            v["amps_raw"] = self._smooth["amps"]
            if s["amps_zero"] is not None and s["amps_scale"] is not None:
                v["amps"] = (raw_amps - s["amps_zero"]) * s["amps_scale"] / 1000 * (-1 if s["amps_direction"] == "reversed" else 1)
        return v, bad

    def _fuel(self, rdac, now):
        """The fuel in US gallons and gallons an hour (None without a sender, or before it is set), and the numbers of
        the two level inputs (None: nothing there). The level is a straight line between the empty and the full number."""
        s, numbers, level, flow = self.fuel, [None, None], None, None
        if rdac and self._fresh(ID_FUEL, now, FRAME_TIMEOUT_S):
            for i in range(2):
                raw = self._int16(ID_FUEL, 4 + 2 * i, False)
                if raw is not None and raw < SENSOR_RAW_OPEN:
                    numbers[i] = self._smooth[f"fuel_{i + 1}"]
        number = numbers[s["level_input"] - 1] if s["level_input"] else None
        if number is not None and s["number_empty"] is not None and s["number_full"] is not None:
            level = s["tank"] * max(0.0, min(1.0, (number - s["number_empty"]) / (s["number_full"] - s["number_empty"])))
        if rdac and s["flow_pulses"] and self._fresh(ID_FUEL_FLOW, now, FLOW_TIMEOUT_S):
            pulses = self._int16(ID_FUEL_FLOW, 0, False)
            flow = None if pulses is None else pulses * 3600 / FLOW_COUNT_S / s["flow_pulses"]
        return level, flow, numbers

    def _count(self, dt, rpm, running):
        """The engine hours (they have an RPM of their own) and the flight time."""
        ms = dt * 1000 + self._count_part
        self._count_part = ms % 1
        counting = running if rpm is None else rpm > 0 and rpm >= self.timing["count_above"]
        self.times.count(int(ms), counting, running)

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

    # --- cold oil -----------------------------------------------------------

    def _cold_oil_limit(self, v, running, now):
        """The oil temperature that is too cold now: for take-off with the RPM up, and for running once the engine has
        run a while. None when neither counts. The RPM has the dead band too, so it does not come and go at the limit.
        While the RDAC is lost the time goes on."""
        s = self.oil_t
        if v["rdac"]:
            if not running:
                self._running_since = None
            elif self._running_since is None:
                self._running_since = now
        self._takeoff_rpm = v["rpm"] is not None and \
            v["rpm"] > s["takeoff_rpm"] - (RPM_DEAD_BAND if self._takeoff_rpm else 0)
        limits = [s["takeoff_below"]] if self._takeoff_rpm else []
        if self._running_since is not None and now - self._running_since >= s["running_minutes"] * 60:
            limits.append(s["running_below"])
        return max((limit for limit in limits if limit is not None), default=None)

    def _volts_low_caution(self, v):
        """The volts that are too few now: with the RPM up also the alternator's limit, not charging."""
        s = self.electrical
        self._charging_rpm = v["rpm"] is not None and \
            v["rpm"] > s["alternator_rpm"] - (RPM_DEAD_BAND if self._charging_rpm else 0)
        limits = [s["volts_low_caution"]] + ([s["alternator_below"]] if self._charging_rpm else [])
        return max((limit for limit in limits if limit is not None), default=None)

    # --- every 0.1 s --------------------------------------------------------

    def evaluate(self, now, static_pressure=None):
        """Work out the values, levels and failures at `now`; returns the facts for the JSON (a dict).
        static_pressure: the AIR module's, in hPa (None: not valid), only passed on to compare the manifold pressure."""
        dt = 0.0 if self._last_now is None else max(0.0, now - self._last_now)
        self._last_now = now
        v, bad = self._values(now)
        inhibit = now - self._start < INHIBIT_S

        if v["rpm"] is not None:
            running = v["rpm"] >= RUNNING_RPM
        else:
            running = v["oil_p"] is not None and v["oil_p"] >= RUNNING_OILP_BAR
        self._count(dt, v["rpm"], running)
        fuel, flow, fuel_numbers = self._fuel(v["rdac"], now)

        cold = self._cold_oil_limit(v, running, now)
        volts_low = self._volts_low_caution(v)

        def oil(name):
            """The value for the limits: LO is below the end of the range, HI above it."""
            beyond = {"lo": -OFF_SCALE_BEYOND, "hi": OFF_SCALE_BEYOND}.get(v["off_scale"][name], 0)
            return None if v[name] is None else v[name] + beyond

        before = {k: (list(x) if isinstance(x, list) else x) for k, x in self._levels.items()}
        if inhibit or not v["rdac"]:
            levels = {"rpm": 0, "oil_p": 0, "oil_t": 0, "volts": 0, "amps": 0, "map": 0, "egt": [0] * 4, "cht": [0] * 4}
        else:
            s = self.speed
            rpm_limits = (s["low_alarm"], s["low_caution"], s["high_caution"], s["high_alarm"], RPM_DEAD_BAND)
            p = self.oil_p
            oil_p_limits = (p["low_alarm"], p["low_caution"], p["high_caution"], p["high_alarm"], OILP_DEAD_BAND)
            e = self.electrical
            hot = {group: (None, None, self.cylinders[f"{group}_high_caution"], self.cylinders[f"{group}_high_alarm"],
                           OILT_DEAD_BAND) for group in ("egt", "cht")}
            levels = {
                "rpm": alarm_level(v["rpm"], rpm_limits, before["rpm"]),
                "oil_p": alarm_level(oil("oil_p"), oil_p_limits, before["oil_p"]),
                "oil_t": alarm_level(oil("oil_t"), (None, cold, self.oil_t["high_caution"], self.oil_t["high_alarm"],
                                                    OILT_DEAD_BAND), before["oil_t"]),
                "volts": alarm_level(v["volts"], (e["volts_low_alarm"], volts_low, e["volts_high_caution"], e["volts_high_alarm"],
                                                  VOLTS_DEAD_BAND), before["volts"]),
                "amps": alarm_level(v["amps"], (e["amps_low_alarm"], e["amps_low_caution"], e["amps_high_caution"], e["amps_high_alarm"],
                                                AMPS_DEAD_BAND), before["amps"]),
                "map": alarm_level(v["map"], (None, None, e["map_high_caution"], e["map_high_alarm"], MAP_DEAD_BAND), before["map"]),
                "egt": [alarm_level(v["egt"][i], hot["egt"], before["egt"][i]) for i in range(4)],
                "cht": [alarm_level(v["cht"][i], hot["cht"], before["cht"][i]) for i in range(4)],
            }
        self._levels = levels

        worse = any(levels[k] > before[k] for k in ("rpm", "oil_p", "oil_t", "volts", "amps", "map")) or \
            any(levels[k][i] > before[k][i] for k in ("egt", "cht") for i in range(4))
        # what is there when the first 10 s end is not new; an alarm that has gone is a new one if it comes back
        ending = self._starting and not inhibit
        self._starting = inhibit
        if ending:
            worse = False
        for k, level in levels.items():
            if isinstance(level, list):
                self._acked[k] = [x == ALARM and (ending or a) for x, a in zip(level, self._acked[k])]
            else:
                self._acked[k] = level == ALARM and (ending or self._acked[k])
        if self._update_senders(v["rdac"], bad, now):
            worse = True
        if worse:
            self._worse += 1

        self._extreme("max_rpm", v["rpm"])
        self._extreme("max_oil_t_c", v["oil_t"])
        self._lowest_values(v, running, now)
        for i in range(4):
            if v["egt"][i] is not None:
                self._max_egt[i] = v["egt"][i] if self._max_egt[i] is None else max(self._max_egt[i], v["egt"][i])
            if v["cht"][i] is not None:
                self._max_cht[i] = v["cht"][i] if self._max_cht[i] is None else max(self._max_cht[i], v["cht"][i])

        all_levels = [levels[k] for k in ("rpm", "oil_p", "oil_t", "volts", "amps", "map")] + levels["egt"] + levels["cht"]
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
            "oil_ohms": v["oil_ohms"],          # the oil senders' resistance, for the pages of their settings
            "volts": v["volts"],
            "amps": v["amps"],
            # for the pages of their settings: without the corrections, the current sensor's number, and the outside air
            "volts_measured": v["volts_measured"],
            "map_measured_inhg": v["map_measured"],
            "amps_raw": v["amps_raw"],
            "outside_inhg": None if static_pressure is None else static_pressure / HPA_PER_INHG,
            "egt_c": v["egt"],
            "cht_c": v["cht"],                  # with cht_heads: the left head, the right head, None, None
            "cht_heads": self._heads(),
            "egt_off": [self._off("egt", i) for i in range(4)],     # no probe fitted
            "cht_off": [self._off("cht", i) for i in range(4)],
            "tc_c": v["tc_c"],                  # the thermocouple inputs 1 to 8, for the pages of their settings
            "tc_j_c": v["tc_j_c"],              # the same as type J probes
            "max_egt_c": list(self._max_egt),   # the highest this flight
            "max_cht_c": list(self._max_cht),
            **self._extremes,                   # and the others of this flight, for the Timers page
            # the sender has no value because it is open or shorted (the red X); only with the RDAC heard
            "failed": {"oil_p": v["rdac"] and bad["oil_p"], "oil_t": v["rdac"] and bad["oil_t"],
                       "egt": [v["rdac"] and b for b in bad["egt"]], "cht": [v["rdac"] and b for b in bad["cht"]]},
            "levels": levels,                   # 0 normal, 1 caution, 2 alarm
            "acked": {k: list(x) if isinstance(x, list) else x for k, x in self._acked.items()},    # an alarm that does not flash
            "unacknowledged": self._alarms(flashing=True) != 0,
            "alert_level": max(all_levels),     # the worst, for the ENGINE annunciation
            # for the amber ENGINE: the RDAC lost or a sender failed for 1 s (not in the first 10 s)
            "data_fault": not inhibit and (not v["rdac"] or any_failed),
            "worse_count": self._worse,         # goes up each time something gets worse (a new alert)
            "inhibit": inhibit,
            "running": running,
            "running_s": round(self.times.flight_ms / 1000, 1),
            "hours": self.times.hours,          # the engine hours, and to the next oil change (below 0: late)
            "oil_change_in": self.times.hours_to_oil_change(self.timing["oil_change_every"]),
            "fuel_gal": fuel,                   # US gallons
            "fuel_gph": flow,
            "fuel_numbers": fuel_numbers,       # the level inputs' numbers, for the page of their settings
        }
