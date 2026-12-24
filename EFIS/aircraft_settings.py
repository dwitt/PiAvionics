"""Aircraft settings kept on the Pi: the engine speed settings (RPM limits, gauge and sensors), and the airspeed limits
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
     "attitude": {"pitch_offset": 0.0},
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
import threading

VERSION = "1.0.7"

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
    "low_alarm": None,      # RPM; the low limits only count with the engine running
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


DEFAULT_ATTITUDE = {
    "pitch_offset": 0.0,    # degrees the aircraft symbol is moved up (+) or down (-)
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
    "attitude": (DEFAULT_ATTITUDE, check_attitude),
}


def defaults():
    return {group: dict(default) for group, (default, _) in GROUPS.items()}


def load(path=SAVE_FILE):
    """The settings and a note on where they came from: (settings, note). Defaults for a group that is missing or
    bad, and for everything if the file is missing or cannot be read."""
    settings, note, _ = load_with_groups(path)
    return settings, note


def load_with_groups(path=SAVE_FILE):
    """As load(), and the set of groups taken from the file (the others are defaults): (settings, note, groups)."""
    name = os.path.basename(path)
    try:
        with open(path) as f:
            saved = json.load(f)
    except FileNotFoundError:
        return defaults(), "defaults (no settings file)", set()
    except (OSError, ValueError) as e:
        return defaults(), f"defaults ({name} could not be read: {e})", set()
    settings, notes, groups = {}, [], set()
    for group, (default, check) in GROUPS.items():
        if isinstance(saved, dict) and group not in saved:
            settings[group] = dict(default)
            notes.append(f"{group} defaults (not in {name})")
            continue
        speeds = saved.get(group) if isinstance(saved, dict) else None
        problem = check(speeds)
        if problem:
            settings[group] = dict(default)
            notes.append(f"{group} defaults ({name} ignored: {problem})")
        else:
            settings[group] = {n: speeds[n] for n in default}
            groups.add(group)
    return settings, "; ".join(notes) or f"from {name}", groups


def load_sharing(path=SAVE_FILE):
    """Each group's version, base and checksum as they were saved: {group: {...}}, empty if there are none."""
    try:
        with open(path) as f:
            sharing = json.load(f)["sharing"]
        return {group: {n: int(sharing[group][n]) & 0xFFFF for n in ("version", "base", "checksum")}
                for group in sharing if group in GROUPS}
    except (OSError, ValueError, KeyError, TypeError):
        return {}


def save(settings, path=SAVE_FILE, sharing=None):
    """Write the groups in `settings` atomically (a power cut leaves the old file or the new one, never half); the
    old file is kept as .bak. A group left out is not written (it loads as its defaults). `sharing` is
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
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(settings, f, indent=2)
        f.flush()
        os.fsync(f.fileno())
    if os.path.exists(path):
        os.replace(path, path + ".bak")
    os.replace(tmp, path)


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
        """Save a new set of speeds for one group ("airspeed", "vspeeds" or "engine_speed", from the
        Menu's pages). `speeds_kt` are
        the airspeed and ground speed in knots (None entries ignored): any above AIRBORNE_KT refuses the change.
        Returns (True, None) or (False, reason); the reason is shown on the page."""
        if group not in ("airspeed", "vspeeds", "engine_speed"):      # the attitude group is set with the knob (set_pitch_offset)
            return False, f"Unknown settings {group}"
        if any(s is not None and s > AIRBORNE_KT for s in speeds_kt):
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

    def set_pitch_offset(self, value):
        """Take a new pitch offset from the knob (allowed in the air). It is kept in memory at once (the pages see it
        on the next update); save() writes the file, which the server does a moment after the knob stops.
        Returns the offset used, or None if the value was not a number."""
        value = clean_pitch_offset(value)
        if value is None:
            return None
        old = self.settings["attitude"]["pitch_offset"]
        if value != old:
            self.settings = dict(self.settings, attitude={"pitch_offset": value})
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
