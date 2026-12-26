"""Aircraft settings kept on the Pi: the engine speed settings (RPM limits, gauge and sensors), the oil settings
(limits, gauges and senders, in bar and degrees C), the cylinders (EGT and CHT limits and probes), the volts, amps and manifold
pressure limits and calibrations, the engine hours' rule and the oil change interval, the units shown, the fuel
senders, the clock's offset from UTC, and the airspeed limits
(the speed tape's colours) and the V-speeds (its tags), in
knots (indicated, taken as calibrated until the airspeed correction table is filled in from flight testing).

The file is aircraft_settings.json beside this module. It is not in copytopiefis.sh, so a deploy never overwrites
it; without it the defaults below are used (David's Sonex flight manual, 197 / 125 / 100 / 46 / 40 mph CAS
converted to knots). It is changed from the Menu's Airspeed Limits and V-Speeds pages (on the ground only) or
over SSH; the server picks up a change within a few seconds. Each group is checked on its own: a group that is
missing or fails the checks is replaced as a whole by its defaults (the log says why), so the tape is never drawn
from half a set of speeds; a file that cannot be read gives the defaults for everything.

    {"airspeed": {"vso": 35, "vs1": 40, "vfe": 87, "vno": 108, "vne": 171},
     "vspeeds": {"vr": 52, "vx": 70, "vy": 74, "vg": 61},
     "engine_speed": {"pulses_1": 6, "pulses_2": null, "show": "rpm1", "low_alarm": null, "low_caution": null,
                      "green_from": 800, "high_caution": 3800, "high_alarm": 4000, "gauge_bottom": 0, "gauge_top": 4400},
     "oil_pressure": {...}, "oil_temperature": {...}, "oil_pressure_points": {...}, "oil_temperature_points": {...},
     "cylinders": {...}, "electrical": {...}, "times": {...}, "units": {...}, "fuel": {...}, "clock": {...},
     "attitude": {"pitch_offset": 0.0, "change": 0},
     "sharing": {"airspeed": {"version": 4, "base": 4, "checksum": 12345}, ...}}

The speeds are shared on CAN and can be changed on the round display too (settings_share.py, speeds_can.py SpeedsShare):
new ones from there are taken into the settings in memory (take()) and written a moment later, with each group's version
("sharing"; a file without it is version 1, and speeds edited in the file by hand count as a change). Only a group that
came from this file or from another display is ever sent, never the defaults. adopt() takes the backup display's copy
when a group is missing here.

The attitude group holds the pitch offset of the yellow aircraft symbol (degrees, + is up, -5 to 5 in 0.5 steps). It
is set with the knob (the last knob item) and may be changed in the air, unlike the speeds.
"""
import json
import os
import shutil
import threading

VERSION = "1.0.15"

SAVE_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "aircraft_settings.json")

DEFAULT_AIRSPEED = {
    "vso": 35,      # stall, landing configuration: bottom of the white arc, top of the low-speed red line (40 mph)
    "vs1": 40,      # stall, clean: bottom of the green arc (46 mph)
    "vfe": 87,      # maximum flap extended: top of the white arc (100 mph)
    "vno": 108,     # maximum structural cruising: green to yellow (125 mph)
    "vne": 171,     # never exceed: red line and the barber pole above it (197 mph)
}
DEFAULT_VSPEEDS = {
    "vr": 52,       # rotation (60 mph)
    "vx": 70,       # best angle of climb: the manual's climb with obstacles (80 mph)
    "vy": 74,       # best rate of climb (85 mph)
    "vg": 61,       # best glide (70 mph)
}
MAX_KT = 256        # every speed is below this: one byte on CAN (the tape's colour strips go to 300)
AIRBORNE_KT = 30    # a change is refused when airspeed or ground speed is above this (as display_orientation.py)


def is_airborne(speeds_kt):
    """True with any of the airspeed and ground speed (None entries ignored) above AIRBORNE_KT."""
    return any(s is not None and s > AIRBORNE_KT for s in speeds_kt)


def check_airspeed(speeds):
    """Return None if the airspeed limits are usable, otherwise why not."""
    problem = check_speeds(speeds, DEFAULT_AIRSPEED, "airspeed")
    if problem:
        return problem
    if not speeds["vso"] <= speeds["vs1"] < speeds["vno"] < speeds["vne"]:
        return "the speeds must be in order: vso <= vs1 < vno < vne"
    if not speeds["vso"] < speeds["vfe"] <= speeds["vne"]:
        return "vfe must be above vso and not above vne"
    return None


def check_speeds(speeds, defaults, what):
    """Return None if `speeds` has every speed in `defaults` as a number in range, otherwise why not."""
    if not isinstance(speeds, dict):
        return f"{what} is not a set of speeds"
    for name in defaults:
        value = speeds.get(name)
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            return f"{name} is missing or not a number"
        if not 0 < value < MAX_KT:
            return f"{name} {value} is outside 0 to {MAX_KT} kt"
    return None


def check_vspeeds(speeds):
    """Return None if the V-speeds (tags) are usable, otherwise why not."""
    return check_speeds(speeds, DEFAULT_VSPEEDS, "vspeeds")


# The RPM sensors, limits and gauge (Protocol/engine_conversions.yaml); None is off
DEFAULT_ENGINE_SPEED = {
    "pulses_1": 6,          # pulses a revolution on the RDAC's RPM 1: the alternator stator (AeroVee manual)
    "pulses_2": None,       # RPM 2, the ring gear: not used yet
    "show": "rpm1",         # the RPM used: "rpm1", "rpm2" or "highest" (of the two)
    "low_alarm": None,      # RPM; the low limits count with the engine stopped too
    "low_caution": None,
    "green_from": 800,
    "high_caution": 3800,
    "high_alarm": 4000,
    "gauge_bottom": 0,
    "gauge_top": 4400,
}
ENGINE_SHOW = ("rpm1", "rpm2", "highest")   # in the order of their numbers on CAN
RPM_STEP = 50               # the limits and the gauge are in steps of this, up to RPM_MAX
RPM_MAX = 6000
GAUGE_SPAN = 1000           # the gauge covers at least this much
PULSES_STEP = 0.5
PULSES_MAX = 200


def check_engine_speed(values):
    """Return None if the engine speed settings are usable, otherwise why not (as engineSpeedGood() on the round
    display). The limits that are on are in order, each above the one before; the green may start at the low caution."""
    if not isinstance(values, dict):
        return "engine_speed is not a set of settings"

    def number(name, low, high, step, off=False):
        value = values.get(name)
        if value is None and off and name in values:
            return None
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            return f"{name} is missing or not a number"
        if not low <= value <= high or value % step:
            return f"{name} {value} is not {low} to {high} in steps of {step}"
        return None

    limits = ("low_alarm", "low_caution", "green_from", "high_caution", "high_alarm")
    problem = number("pulses_1", PULSES_STEP, PULSES_MAX, PULSES_STEP) or \
        number("pulses_2", PULSES_STEP, PULSES_MAX, PULSES_STEP, off=True) or \
        number("gauge_bottom", 0, RPM_MAX, RPM_STEP) or number("gauge_top", 0, RPM_MAX, RPM_STEP)
    for name in limits:
        problem = problem or number(name, 0 if name == "green_from" else RPM_STEP, RPM_MAX, RPM_STEP, off=True)
    if problem:
        return problem
    if values.get("show") not in ENGINE_SHOW:
        return "show must be one of " + ", ".join(ENGINE_SHOW)
    if values["show"] == "rpm2" and values["pulses_2"] is None:
        return "RPM 2 is off, so it cannot be shown"
    before = None
    for name in limits:
        if values[name] is None:
            continue
        if before and (values[name] < values[before] or (values[name] == values[before] and name != "green_from")):
            return f"{name} must be above {before}"
        before = name
    if values["gauge_top"] - values["gauge_bottom"] < GAUGE_SPAN:
        return f"the gauge must cover at least {GAUGE_SPAN} RPM"
    return None


# The oil settings (Protocol/engine_conversions.yaml); None is off. Pressures are in bar in steps of 0.01 and
# temperatures in degrees C in steps of 0.5: whole psi and degrees F come back the same from them.
DEFAULT_OIL_PRESSURE = {
    "low_alarm": 0.69,      # 10 psi (AeroVee manual: the least, hot at idle)
    "low_caution": 1.38,    # 20 psi
    "high_caution": None,
    "high_alarm": None,
    "gauge_bottom": 0,
    "gauge_top": 5.52,      # 80 psi
    "sender": "vdo_5",      # VDO 5 bar (80 psi), David's
}
DEFAULT_OIL_TEMPERATURE = {
    "high_caution": 110,    # 230 F
    "high_alarm": 115.5,    # 240 F (AeroVee manual: the most)
    "takeoff_below": 26.5,  # 80 F (the manual's least for take-off): a caution below this with the RPM above takeoff_rpm
    "running_below": 71,    # 160 F (the manual's least): a caution below this once the engine has run running_minutes
    "gauge_bottom": 38,     # 100 F
    "gauge_top": 126.5,     # 260 F
    "takeoff_rpm": 2500,
    "running_minutes": 10,
    "sender": "vdo_150",    # VDO 150 C (300 F), David's
}
OIL_P_SENDERS = ("vdo_2", "vdo_5", "vdo_10", "custom")      # in the order of their numbers on CAN
OIL_T_SENDERS = ("vdo_120", "vdo_150", "custom")
BAR_STEP = 0.01
OIL_P_MIN, OIL_P_MAX = 0.07, 10.34      # 1 and 150 psi
OIL_P_SPAN = 1.37                       # the gauge covers at least 20 psi
C_STEP = 0.5
OIL_T_MIN, OIL_T_MAX = -18, 176.5       # 0 and 350 F
OIL_T_SPAN = 27.5                       # the gauge covers at least 50 F
TAKEOFF_RPM_MIN = 500
RUNNING_MINUTES_MAX = 60

# The points of a custom oil sender: resistances in ohm, and the reading at each (bar, degrees C), in any order.
# The built-in ones are on the curves of the VDO 5 bar and 150 C senders.
CURVE_POINTS = 5
OHMS_STEP = 0.1
OHMS_MAX = 5000
DEFAULT_OIL_PRESSURE_POINTS = {
    "ohms_1": 10.6, "bar_1": 0, "ohms_2": 60.3, "bar_2": 1.38, "ohms_3": 108.5, "bar_3": 2.76,
    "ohms_4": 155.3, "bar_4": 4.14, "ohms_5": 182.5, "bar_5": 4.96,
}
DEFAULT_OIL_TEMPERATURE_POINTS = {
    "ohms_1": 481.5, "c_1": 40, "ohms_2": 221.2, "c_2": 60, "ohms_3": 112.1, "c_3": 80,
    "ohms_4": 36.5, "c_4": 120, "ohms_5": 18.6, "c_5": 150,
}


def in_steps(value, step):
    """How many steps a setting is, or None if it is not a whole number of them."""
    count = round(value / step)
    return count if abs(value / step - count) < 1e-6 else None


def check_number(values, name, low, high, step, off=False):
    """Return None if a setting is a number in its range and steps (or off, None, if it can be), otherwise why not."""
    value = values.get(name)
    if value is None and off and name in values:
        return None
    if isinstance(value, bool) or not isinstance(value, (int, float)) or value != value:
        return f"{name} is missing or not a number"
    if not low <= value <= high or in_steps(value, step) is None:
        return f"{name} {value} is not {low} to {high} in steps of {step}"
    return None


def check_oil_pressure(values):
    """Return None if the oil pressure settings are usable, otherwise why not (as oilPressureGood() on the round
    display). The limits that are on are in order, each above the one before."""
    if not isinstance(values, dict):
        return "oil_pressure is not a set of settings"
    limits = ("low_alarm", "low_caution", "high_caution", "high_alarm")
    problem = None
    for name in limits:
        problem = problem or check_number(values, name, OIL_P_MIN, OIL_P_MAX, BAR_STEP, off=True)
    problem = problem or check_number(values, "gauge_bottom", 0, OIL_P_MAX, BAR_STEP) or \
        check_number(values, "gauge_top", 0, OIL_P_MAX, BAR_STEP)
    if problem:
        return problem
    if values.get("sender") not in OIL_P_SENDERS:
        return "sender must be one of " + ", ".join(OIL_P_SENDERS)
    on = [name for name in limits if values[name] is not None]
    for before, name in zip(on, on[1:]):
        if values[name] <= values[before]:
            return f"{name} must be above {before}"
    if in_steps(values["gauge_top"], BAR_STEP) - in_steps(values["gauge_bottom"], BAR_STEP) < in_steps(OIL_P_SPAN, BAR_STEP):
        return "the gauge must cover at least 20 psi"
    return None


def check_oil_temperature(values):
    """Return None if the oil temperature settings are usable, otherwise why not (as oilTemperatureGood() on the round
    display). The two cold limits are below the high ones."""
    if not isinstance(values, dict):
        return "oil_temperature is not a set of settings"
    problem = None
    for name in ("high_caution", "high_alarm", "takeoff_below", "running_below"):
        problem = problem or check_number(values, name, OIL_T_MIN, OIL_T_MAX, C_STEP, off=True)
    problem = problem or check_number(values, "gauge_bottom", OIL_T_MIN, OIL_T_MAX, C_STEP) or \
        check_number(values, "gauge_top", OIL_T_MIN, OIL_T_MAX, C_STEP) or \
        check_number(values, "takeoff_rpm", TAKEOFF_RPM_MIN, RPM_MAX, RPM_STEP) or \
        check_number(values, "running_minutes", 1, RUNNING_MINUTES_MAX, 1)
    if problem:
        return problem
    if values.get("sender") not in OIL_T_SENDERS:
        return "sender must be one of " + ", ".join(OIL_T_SENDERS)
    high = [name for name in ("high_caution", "high_alarm") if values[name] is not None]
    if len(high) == 2 and values["high_caution"] >= values["high_alarm"]:
        return "high_alarm must be above high_caution"
    for name in ("takeoff_below", "running_below"):
        if high and values[name] is not None and values[name] >= values[high[0]]:
            return f"{high[0]} must be above {name}"
    if values["gauge_top"] - values["gauge_bottom"] < OIL_T_SPAN:
        return "the gauge must cover at least 50 F"
    return None


def check_points(values, unit, low, high, step):
    """Return None if every point of a custom sender is in its range, otherwise why not. Points that make no curve are
    allowed, so that they can be changed one at a time; they give no reading (engine_data.sender_curve())."""
    if not isinstance(values, dict):
        return "the points are not a set of settings"
    for i in range(1, CURVE_POINTS + 1):
        problem = check_number(values, f"ohms_{i}", OHMS_STEP, OHMS_MAX, OHMS_STEP) or \
            check_number(values, f"{unit}_{i}", low, high, step)
        if problem:
            return problem
    return None


def check_oil_pressure_points(values):
    return check_points(values, "bar", 0, OIL_P_MAX, BAR_STEP)


def check_oil_temperature_points(values):
    return check_points(values, "c", OIL_T_MIN, OIL_T_MAX, C_STEP)


# The cylinders (Protocol/engine_conversions.yaml), in degrees C in steps of 0.5; None is off. A probe is on one of the
# RDAC's thermocouple inputs, 1 to 8, or is not fitted (None). With one CHT probe on each head cht_tc_1 is the left one
# (cylinders 1 and 2) and cht_tc_2 the right one (3 and 4); the other two are kept but not used.
DEFAULT_CYLINDERS = {
    "egt_high_caution": None,
    "egt_high_alarm": 760,      # 1400 F (AeroVee manual: the most)
    "cht_high_caution": 215.5,  # 420 F (the manual: climb, for 5 minutes)
    "cht_high_alarm": 232,      # 450 F (the manual: the most)
    "egt_tc_1": 1, "egt_tc_2": 2, "egt_tc_3": 3, "egt_tc_4": 4,
    "cht_probes": "two_per_head",
    "cht_tc_1": 5, "cht_tc_2": 6, "cht_tc_3": 7, "cht_tc_4": 8,
    "cht_type": "K",
    "lean_rise": 5,             # 9 F: lean mode, an EGT has peaked when it has risen this much
    "lean_drop": 8.5,           # 15 F: and then fallen this much
}
CHT_PROBES = ("one_per_head", "two_per_head")   # in the order of their numbers on CAN
CHT_TYPES = ("K", "J")                          # EGT probes are always type K (RDAC XF manual)
TC_INPUTS = 8
TC_NAMES = tuple(f"{group}_tc_{i}" for group in ("egt", "cht") for i in range(1, 5))
EGT_MAX, CHT_MAX = 982, 315.5           # 1800 and 600 F
LEAN_MIN, LEAN_MAX = 3, 16.5            # 5 and 30 F


def check_cylinders(values):
    """Return None if the cylinder settings are usable, otherwise why not (as cylindersGood() on the round display).
    No thermocouple input has two probes."""
    if not isinstance(values, dict):
        return "cylinders is not a set of settings"
    problem = None
    for group, most in (("egt", EGT_MAX), ("cht", CHT_MAX)):
        for name in ("caution", "alarm"):
            problem = problem or check_number(values, f"{group}_high_{name}", OIL_T_MIN, most, C_STEP, off=True)
    for name in TC_NAMES:
        problem = problem or check_number(values, name, 1, TC_INPUTS, 1, off=True)
    for name in ("lean_rise", "lean_drop"):
        problem = problem or check_number(values, name, LEAN_MIN, LEAN_MAX, C_STEP)
    if problem:
        return problem
    for name, choices in (("cht_probes", CHT_PROBES), ("cht_type", CHT_TYPES)):
        if values.get(name) not in choices:
            return f"{name} must be one of " + ", ".join(choices)
    for group in ("egt", "cht"):
        caution, alarm = values[f"{group}_high_caution"], values[f"{group}_high_alarm"]
        if caution is not None and alarm is not None and caution >= alarm:
            return f"{group}_high_alarm must be above {group}_high_caution"
    used = [values[name] for name in TC_NAMES if values[name] is not None]
    if len(set(used)) < len(used):
        return "two probes are on the same thermocouple input"
    return None


# Volts, amps and manifold pressure (Protocol/engine_conversions.yaml), in volts, amps and inches of mercury; None is
# off, or for the current sensor not set. The corrections are added to what is measured. The current sensor's zero is the
# RDAC's number at 0 amps, and its scale is in mA for each count of that number.
DEFAULT_ELECTRICAL = {
    "volts_low_alarm": 11,
    "volts_low_caution": 12,
    "volts_high_caution": 14.8,
    "volts_high_alarm": 15.5,
    "volts_correction": 0,
    "alternator_below": 13,     # not charging: a caution below this with the RPM above alternator_rpm
    "alternator_rpm": 1500,
    "amps_low_alarm": None,     # the low limits count with the engine stopped too
    "amps_low_caution": None,
    "amps_high_caution": None,
    "amps_high_alarm": None,
    "amps_zero": None,
    "amps_scale": None,
    "amps_direction": "normal",
    "map_high_caution": None,
    "map_high_alarm": None,
    "map_gauge_bottom": 10,
    "map_gauge_top": 32,
    "map_correction": 0,
}
AMPS_DIRECTIONS = ("normal", "reversed")    # in the order of their numbers on CAN
VOLTS_STEP = 0.1
VOLTS_MIN, VOLTS_MAX = 8, 18
VOLTS_CORRECTION_MAX = 1
AMPS_MAX = 50                               # either way
AMPS_ZERO_MIN, AMPS_ZERO_MAX = 1500, 2600   # about 2048
AMPS_SCALE_STEP = 0.01
AMPS_SCALE_MIN, AMPS_SCALE_MAX = 1, 100     # mA a count
MAP_LIMIT_STEP = 0.5
MAP_MIN, MAP_MAX = 10, 70
MAP_GAUGE_SPAN = 10
MAP_CORRECTION_STEP = 0.01
MAP_CORRECTION_MAX = 1.5


def check_electrical(values):
    """Return None if the volts, amps and manifold pressure settings are usable, otherwise why not (as electricalGood()
    on the round display). The limits that are on are in order, and the alternator's below the high ones."""
    if not isinstance(values, dict):
        return "electrical is not a set of settings"
    volts = ("volts_low_alarm", "volts_low_caution", "volts_high_caution", "volts_high_alarm")
    amps = ("amps_low_alarm", "amps_low_caution", "amps_high_caution", "amps_high_alarm")
    pressure = ("map_high_caution", "map_high_alarm")
    problem = None
    for name in volts + ("alternator_below",):
        problem = problem or check_number(values, name, VOLTS_MIN, VOLTS_MAX, VOLTS_STEP, off=True)
    for name in amps:
        problem = problem or check_number(values, name, -AMPS_MAX, AMPS_MAX, 1, off=True)
    for name in pressure:
        problem = problem or check_number(values, name, MAP_MIN, MAP_MAX, MAP_LIMIT_STEP, off=True)
    problem = problem or \
        check_number(values, "volts_correction", -VOLTS_CORRECTION_MAX, VOLTS_CORRECTION_MAX, VOLTS_STEP) or \
        check_number(values, "alternator_rpm", TAKEOFF_RPM_MIN, RPM_MAX, RPM_STEP) or \
        check_number(values, "amps_zero", AMPS_ZERO_MIN, AMPS_ZERO_MAX, 1, off=True) or \
        check_number(values, "amps_scale", AMPS_SCALE_MIN, AMPS_SCALE_MAX, AMPS_SCALE_STEP, off=True) or \
        check_number(values, "map_gauge_bottom", 0, MAP_MAX, 1) or check_number(values, "map_gauge_top", 0, MAP_MAX, 1) or \
        check_number(values, "map_correction", -MAP_CORRECTION_MAX, MAP_CORRECTION_MAX, MAP_CORRECTION_STEP)
    if problem:
        return problem
    if values.get("amps_direction") not in AMPS_DIRECTIONS:
        return "amps_direction must be one of " + ", ".join(AMPS_DIRECTIONS)
    for limits in (volts, amps, pressure):
        on = [name for name in limits if values[name] is not None]
        for before, name in zip(on, on[1:]):
            if values[name] <= values[before]:
                return f"{name} must be above {before}"
    high = [name for name in volts[2:] if values[name] is not None]
    if high and values["alternator_below"] is not None and values["alternator_below"] >= values[high[0]]:
        return f"{high[0]} must be above alternator_below"
    if values["map_gauge_top"] - values["map_gauge_bottom"] < MAP_GAUGE_SPAN:
        return f"the gauge must cover at least {MAP_GAUGE_SPAN} inHg"
    return None


# The engine hours count from this RPM (without RPM from 5 psi of oil pressure), and the hours between oil changes
# (the hours themselves: engine_times.py)
DEFAULT_TIMES = {
    "count_above": 500,
    "oil_change_every": 25,     # AeroVee 2.1 manual: every 25 hours (or 3 months)
}
COUNT_ABOVE_MAX = 2000
OIL_CHANGE_MIN, OIL_CHANGE_MAX = 5, 100


def check_times(values):
    """Return None if the settings of the engine hours are usable, otherwise why not (as timingGood() on the round display)."""
    if not isinstance(values, dict):
        return "times is not a set of settings"
    return check_number(values, "count_above", 0, COUNT_ABOVE_MAX, RPM_STEP) or \
        check_number(values, "oil_change_every", OIL_CHANGE_MIN, OIL_CHANGE_MAX, 1)


# The units the engine pages show. What is kept and sent is always in degrees C, bar and inches of mercury
DEFAULT_UNITS = {
    "temperature": "C",         # the engine's (the outside air is always in C)
    "oil_pressure": "psi",
    "manifold_pressure": "inHg",
}
TEMPERATURE_UNITS = ("C", "F")              # in the order of their numbers on CAN
OIL_P_UNITS = ("psi", "bar")
MAP_UNITS = ("inHg", "hPa")


def check_units(values):
    if not isinstance(values, dict):
        return "units is not a set of settings"
    for name, choices in (("temperature", TEMPERATURE_UNITS), ("oil_pressure", OIL_P_UNITS), ("manifold_pressure", MAP_UNITS)):
        if values.get(name) not in choices:
            return f"{name} must be one of " + ", ".join(choices)
    return None


# The fuel senders on the RDAC, in US gallons. None: there is no sender, or its number is not set
DEFAULT_FUEL = {
    "level_input": None,        # the RDAC's fuel level input, 1 or 2
    "tank": 16,
    "number_empty": None,       # the sender's number with the tank empty, and full
    "number_full": None,
    "flow_pulses": None,        # of the flow sender, a gallon
}
FUEL_INPUTS = (None, 1, 2)      # in the order of their numbers on CAN
TANK_STEP = 0.1
TANK_MIN, TANK_MAX = 1, 100
FUEL_NUMBER_MAX = 3887          # 3888 and up is an open input
FUEL_NUMBER_SPAN = 100          # empty and full are at least this far apart
FLOW_PULSES_STEP = 10
FLOW_PULSES_MIN, FLOW_PULSES_MAX = 1000, 100000


def check_fuel(values):
    """Return None if the fuel senders' settings are usable, otherwise why not (as fuelGood() on the round display)."""
    if not isinstance(values, dict):
        return "fuel is not a set of settings"
    if isinstance(values.get("level_input"), bool) or values.get("level_input", 0) not in FUEL_INPUTS:
        return "level_input must be 1, 2 or null"
    problem = check_number(values, "tank", TANK_MIN, TANK_MAX, TANK_STEP) or \
        check_number(values, "number_empty", 0, FUEL_NUMBER_MAX, 1, off=True) or \
        check_number(values, "number_full", 0, FUEL_NUMBER_MAX, 1, off=True) or \
        check_number(values, "flow_pulses", FLOW_PULSES_MIN, FLOW_PULSES_MAX, FLOW_PULSES_STEP, off=True)
    if problem:
        return problem
    empty, full = values["number_empty"], values["number_full"]
    if empty is not None and full is not None and abs(full - empty) < FUEL_NUMBER_SPAN:
        return "number_empty and number_full are too close"
    return None


# The local time: UTC, this offset, and another hour with daylight saving on
DEFAULT_CLOCK = {
    "utc_offset": 0,            # hours
    "daylight_saving": "off",
}
OFF_ON = ("off", "on")          # in the order of their numbers on CAN
UTC_OFFSET_STEP = 0.5
UTC_OFFSET_MIN, UTC_OFFSET_MAX = -12, 14


def check_clock(values):
    if not isinstance(values, dict):
        return "clock is not a set of settings"
    if values.get("daylight_saving") not in OFF_ON:
        return "daylight_saving must be one of " + ", ".join(OFF_ON)
    return check_number(values, "utc_offset", UTC_OFFSET_MIN, UTC_OFFSET_MAX, UTC_OFFSET_STEP)


ALWAYS = ("clock",)             # the groups that may be changed in the air


DEFAULT_ATTITUDE = {
    "pitch_offset": 0.0,    # degrees the aircraft symbol is moved up (+) or down (-)
    "change": 0,            # its change number, so the display it was changed on last wins (live_values.py)
}
PITCH_OFFSET_MAX = 5.0      # degrees either way (as the G5)
PITCH_OFFSET_STEP = 0.5     # degrees per knob click


def check_attitude(attitude):
    """Return None if the attitude settings are usable, otherwise why not."""
    if not isinstance(attitude, dict):
        return "attitude is not a set of settings"
    value = attitude.get("pitch_offset")
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return "pitch_offset is missing or not a number"
    if not -PITCH_OFFSET_MAX <= value <= PITCH_OFFSET_MAX:
        return f"pitch_offset {value} is outside -{PITCH_OFFSET_MAX} to {PITCH_OFFSET_MAX}"
    change = attitude.get("change", 0)      # (not in a file from before 1.0.13)
    if isinstance(change, bool) or not isinstance(change, int) or not 0 <= change <= 255:
        return "change is not a number from 0 to 255"
    return None


def clean_pitch_offset(value):
    """The pitch offset from the page as a number in range on a 0.5 degree step, or None if it is not a number."""
    if isinstance(value, bool) or not isinstance(value, (int, float)) or value != value:
        return None
    value = max(-PITCH_OFFSET_MAX, min(PITCH_OFFSET_MAX, float(value)))
    return round(value / PITCH_OFFSET_STEP) * PITCH_OFFSET_STEP


# each group: its defaults and its check
GROUPS = {
    "airspeed": (DEFAULT_AIRSPEED, check_airspeed),
    "vspeeds": (DEFAULT_VSPEEDS, check_vspeeds),
    "engine_speed": (DEFAULT_ENGINE_SPEED, check_engine_speed),
    "oil_pressure": (DEFAULT_OIL_PRESSURE, check_oil_pressure),
    "oil_temperature": (DEFAULT_OIL_TEMPERATURE, check_oil_temperature),
    "oil_pressure_points": (DEFAULT_OIL_PRESSURE_POINTS, check_oil_pressure_points),
    "oil_temperature_points": (DEFAULT_OIL_TEMPERATURE_POINTS, check_oil_temperature_points),
    "cylinders": (DEFAULT_CYLINDERS, check_cylinders),
    "electrical": (DEFAULT_ELECTRICAL, check_electrical),
    "times": (DEFAULT_TIMES, check_times),
    "units": (DEFAULT_UNITS, check_units),
    "fuel": (DEFAULT_FUEL, check_fuel),
    "clock": (DEFAULT_CLOCK, check_clock),
    "attitude": (DEFAULT_ATTITUDE, check_attitude),
}


def defaults():
    return {group: dict(default) for group, (default, _) in GROUPS.items()}


def load(path=SAVE_FILE):
    """The settings and a note on where they came from: (settings, note). Defaults for a group that is missing or
    bad, and for everything if the file is missing or cannot be read."""
    settings, note, _ = load_with_groups(path)
    return settings, note


def read_file(path):
    """What a settings file holds, or its .bak when the file is missing or damaged: (dict, note), or (None, the
    reason) when neither can be used."""
    reason = None
    for file in (path, path + ".bak"):
        name = os.path.basename(file)
        try:
            with open(file) as f:
                saved = json.load(f)
            if isinstance(saved, dict):
                return saved, f"from {name}" + (f" ({reason})" if reason else "")
            problem = f"{name} is not a set of settings"
        except FileNotFoundError:
            problem = "no settings file"
        except (OSError, ValueError) as e:
            problem = f"{name} could not be read: {e}"
        reason = reason or problem
    return None, reason


def write_file(saved, path):
    """Write a settings file so that there is a good one at every moment: a power cut leaves the old file or the new
    one, never half and never none. The old one is copied to .bak (not if it is damaged: the .bak is then the good one)."""
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(saved, f, indent=2)
        f.flush()
        os.fsync(f.fileno())
    try:
        with open(path) as f:
            good = isinstance(json.load(f), dict)
        if good:
            shutil.copyfile(path, path + ".bak")
    except (FileNotFoundError, ValueError):
        pass
    os.replace(tmp, path)


def load_with_groups(path=SAVE_FILE):
    """As load(), and the set of groups taken from the file (the others are defaults): (settings, note, groups)."""
    name = os.path.basename(path)
    saved, source = read_file(path)
    if saved is None:
        return defaults(), f"defaults ({source})", set()
    settings, notes, groups = {}, [], set()
    for group, (default, check) in GROUPS.items():
        if group not in saved:
            settings[group] = dict(default)
            notes.append(f"{group} defaults (not in {name})")
            continue
        speeds = saved[group]
        problem = check(speeds)
        if problem:
            settings[group] = dict(default)
            notes.append(f"{group} defaults ({name} ignored: {problem})")
        else:
            settings[group] = {n: speeds.get(n, default[n]) for n in default}
            groups.add(group)
    if not notes or ".bak" in source:
        notes.insert(0, source)
    return settings, "; ".join(notes), groups


def load_sharing(path=SAVE_FILE):
    """Each group's version, base and checksum as they were saved: {group: {...}}, empty if there are none."""
    try:
        sharing = read_file(path)[0]["sharing"]
        return {group: {n: int(sharing[group][n]) & 0xFFFF for n in ("version", "base", "checksum")}
                for group in sharing if group in GROUPS}
    except (OSError, ValueError, KeyError, TypeError):
        return {}


def save(settings, path=SAVE_FILE, sharing=None):
    """Write the groups in `settings` atomically (a power cut leaves the old file or the new one, never half); the
    old file is copied to .bak. A group left out is not written (it loads as its defaults). `sharing` is
    written with them. Raises ValueError if a group fails its checks or none is known."""
    settings = {group: settings[group] for group in GROUPS if group in settings}
    if not settings:
        raise ValueError("no settings to save")
    for group, (_, check) in GROUPS.items():
        if group in settings:
            problem = check(settings[group])
            if problem:
                raise ValueError(problem)
    if sharing:
        settings["sharing"] = sharing
    write_file(settings, path)


class AircraftSettings:
    """The settings the server sends to the pages, reloaded when the file changes."""

    def __init__(self, path=SAVE_FILE, log=print):
        self._path = path
        self._log = log
        self._stamp = None
        self.settings = None
        self.saved_groups = set()       # the groups that came from the file (the others are defaults)
        self.sharing = {}               # each group's version, base and checksum (speeds_can.SpeedsShare)
        self.lock = threading.Lock()    # held while the file is written: saves run in threads
        self.reload_if_changed()

    def _file_stamp(self):
        try:
            st = os.stat(self._path)
            return (st.st_mtime_ns, st.st_size)
        except OSError:
            return None

    def reload_if_changed(self):
        """Load the file at start and again whenever it changes (or appears or goes). True if it was loaded."""
        stamp = self._file_stamp()
        if self.settings is not None and stamp == self._stamp:
            return False
        self._stamp = stamp
        self.settings, note, self.saved_groups = load_with_groups(self._path)
        self.sharing = load_sharing(self._path)
        self._log(f"aircraft settings {note}: {self.settings}")
        return True

    def change(self, group, speeds, speeds_kt=()):
        """Save a new set of speeds for one group (any but the attitude, from the Menu's pages). `speeds_kt` are
        the airspeed and ground speed in knots (None entries ignored): any above AIRBORNE_KT refuses the change (but not the clock's).
        Returns (True, None) or (False, reason); the reason is shown on the page."""
        if group not in GROUPS or group == "attitude":      # the attitude group is set with the knob (set_pitch_offset)
            return False, f"Unknown settings {group}"
        if group not in ALWAYS and is_airborne(speeds_kt):
            return False, "Not while flying"
        default, check = GROUPS[group]
        problem = check(speeds)
        if problem:
            return False, problem
        return self._save_group(group, speeds, "from the page")

    def adopt(self, group, speeds, source):
        """Take a group back from a display's copy on the bus (speeds_can.py), allowed in the air. Only a group that
        is not from the file is taken: the file always wins. Returns True if it was saved."""
        if group not in ("airspeed", "vspeeds") or group in self.saved_groups:
            return False
        if GROUPS[group][1](speeds):
            return False
        ok, reason = self._save_group(group, speeds, f"from the {source}'s copy on the bus")
        if not ok:
            self._log(f"aircraft settings: {group} from the {source} not saved: {reason}")
        return ok

    def _save_group(self, group, speeds, source):
        """Save one group of speeds (already checked) with the other groups from the file. Returns (ok, reason)."""
        with self.lock:
            return self._save_group_locked(group, speeds, source)

    def _save_group_locked(self, group, speeds, source):
        default = GROUPS[group][0]
        old = dict(self.settings[group])
        new = {name: speeds[name] for name in default}
        written = {g: self.settings[g] for g in self.saved_groups | {"attitude"}}
        written[group] = new
        try:
            save(written, self._path, self.sharing)
        except OSError as e:
            return False, f"The file could not be written: {e}"
        changes = ", ".join(f"{n} {old[n]} -> {new[n]}" for n in default if old[n] != new[n]) or "no change"
        self._log(f"aircraft settings: {group} saved {source} ({changes})")
        self.reload_if_changed()
        return True, None

    def take(self, group, speeds, source):
        """Use new speeds from another display (already checked), allowed in the air: in memory at once; save() writes
        the file, which share_speeds() does a moment later."""
        old = self.settings[group]
        changes = ", ".join(f"{n} {old[n]} -> {speeds[n]}" for n in speeds if old[n] != speeds[n]) or "no change"
        self.settings = dict(self.settings, **{group: dict(speeds)})
        self.saved_groups = self.saved_groups | {group}
        self._log(f"aircraft settings: {group} from the {source} ({changes})")

    def set_pitch_offset(self, value, change=None):
        """Take a new pitch offset from the knob or another display (allowed in the air), with its change number if it is known. It is kept in memory at once (the pages see it
        on the next update); save() writes the file, which the server does a moment after the knob stops.
        Returns the offset used, or None if the value was not a number."""
        value = clean_pitch_offset(value)
        if value is None:
            return None
        attitude = {"pitch_offset": value, "change": self.settings["attitude"]["change"] if change is None else change}
        if attitude != self.settings["attitude"]:
            self.settings = dict(self.settings, attitude=attitude)
        return value

    def save(self):
        """Write the settings in memory to the file (in a thread: it waits for the SD card). Returns (ok, reason)."""
        with self.lock:
            try:
                save({g: self.settings[g] for g in self.saved_groups | {"attitude"}}, self._path, self.sharing)
            except (OSError, ValueError) as e:
                return False, str(e)
            self._stamp = self._file_stamp()    # our own write: no reload needed
            return True, None
