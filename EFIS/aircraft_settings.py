"""Aircraft settings kept on the Pi: the airspeed limits (the speed tape's colours) and the V-speeds (its tags), in
knots (indicated, taken as calibrated until the airspeed correction table is filled in from flight testing).

The file is aircraft_settings.json beside this module. It is not in copytopiefis.sh, so a deploy never overwrites
it; without it the defaults below are used (David's Sonex flight manual, 197 / 125 / 100 / 46 / 40 mph CAS
converted to knots). It is changed from the Menu's Airspeed Limits and V-Speeds pages (on the ground only) or
over SSH; the server picks up a change within a few seconds. Each group is checked on its own: a group that is
missing or fails the checks is replaced as a whole by its defaults (the log says why), so the tape is never drawn
from half a set of speeds; a file that cannot be read gives the defaults for everything.

    {"airspeed": {"vso": 35, "vs1": 40, "vfe": 87, "vno": 108, "vne": 171},
     "vspeeds": {"vr": 52, "vx": 70, "vy": 74, "vg": 61},
     "attitude": {"pitch_offset": 0.0}}

The speeds are shared on CAN (speeds_can.py, Protocol/can_messages.yaml 0x460 to 0x467): the EFIS sends only a group
that came from this file, never its defaults, and asks the displays for a copy of a group that is missing or bad here
(adopt()). So a group is only written to the file when a person saved it or it was taken back from the bus.

The attitude group holds the pitch offset of the yellow aircraft symbol (degrees, + is up, -5 to 5 in 0.5 steps). It
is set with the knob (the last knob item) and may be changed in the air, unlike the speeds.
"""
import json
import os

VERSION = "1.0.5"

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


def save(settings, path=SAVE_FILE):
    """Write the groups in `settings` atomically (a power cut leaves the old file or the new one, never half); the
    old file is kept as .bak. A group left out is not written (it loads as its defaults). Raises ValueError if a group
    fails its checks or none is known."""
    settings = {group: settings[group] for group in GROUPS if group in settings}
    if not settings:
        raise ValueError("no settings to save")
    for group, (_, check) in GROUPS.items():
        if group in settings:
            problem = check(settings[group])
            if problem:
                raise ValueError(problem)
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
        self._log(f"aircraft settings {note}: {self.settings}")
        return True

    def change(self, group, speeds, speeds_kt=()):
        """Save a new set of speeds for one group ("airspeed" or "vspeeds", from the Menu's pages). `speeds_kt` are
        the airspeed and ground speed in knots (None entries ignored): any above AIRBORNE_KT refuses the change.
        Returns (True, None) or (False, reason); the reason is shown on the page."""
        if group not in ("airspeed", "vspeeds"):      # the attitude group is set with the knob (set_pitch_offset)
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
        default = GROUPS[group][0]
        old = dict(self.settings[group])
        new = {name: speeds[name] for name in default}
        written = {g: self.settings[g] for g in self.saved_groups | {"attitude"}}
        written[group] = new
        try:
            save(written, self._path)
        except OSError as e:
            return False, f"The file could not be written: {e}"
        changes = ", ".join(f"{n} {old[n]} -> {new[n]}" for n in default if old[n] != new[n]) or "no change"
        self._log(f"aircraft settings: {group} saved {source} ({changes})")
        self.reload_if_changed()
        return True, None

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
        try:
            save({g: self.settings[g] for g in self.saved_groups | {"attitude"}}, self._path)
        except (OSError, ValueError) as e:
            return False, str(e)
        self._stamp = self._file_stamp()    # our own write: no reload needed
        return True, None
