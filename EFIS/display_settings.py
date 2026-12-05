"""Display settings kept on the Pi for its own page: the Menu's display rows (Lower Display, Slip Cue, V-Speed Tags,
Std Rate Marks), the Maintenance rows (Frame Rate, PFD Antialias, HSI Antialias, 30 fps Cap) and the CDI scale.

The kiosk browser keeps its storage in /run (RAM), so the page's own storage is lost at every restart; the server
keeps these instead (EFIS/docs/ORIENTATION_PLAN.md: "the saved setting must live on the Pi's disk, written by the
server"). Only the Pi's own page (the controller) uses them; viewer pages keep their own choices in their browser.

The file is display_settings.json beside this module. It is not in copytopiefis.sh, so a deploy never overwrites it;
without it the defaults below are used. Each setting is checked on its own: one that is missing or bad gets its
default (the log says why); a file that cannot be read gives the defaults for everything.

    {"lower_display": "hsi", "slip_cue": "both", "vspeed_tags": true, "std_rate_marks": true,
     "frame_rate_shown": false, "pfd_antialias": true, "hsi_antialias": false, "fps_cap_30": true,
     "cdi_scale": "auto"}

The SD card is written only when a setting really changes, and the server waits a few seconds after the last change
before writing (several quick presses make one write; David, 2026-12-05, wants as few SD card writes as possible).
"""
import json
import os

VERSION = "1.0.0"

SAVE_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "display_settings.json")

CDI_SCALE_CHOICES_NM = (5.0, 1.25, 0.25)  # the fixed CDI scales the page may set (G5 / G3X VFR scales); else "auto"

DEFAULTS = {
    "lower_display": "hsi",         # the second canvas: "hsi" or "engine" (PLAN.md item 26)
    "slip_cue": "both",             # "both", "ball" or "trapezoid"
    "vspeed_tags": True,            # V-speed tags on the speed tape
    "std_rate_marks": True,         # standard-rate bank marks on the bank arc
    "frame_rate_shown": False,      # Maintenance: the frame rate in the corner
    "pfd_antialias": True,          # Maintenance: antialias the PFD canvas (the page reloads)
    "hsi_antialias": False,         # Maintenance: antialias the HSI canvas (the page reloads)
    "fps_cap_30": True,             # Maintenance: draw on every other refresh of the 60 Hz screen
    "cdi_scale": "auto",            # "auto" or one of CDI_SCALE_CHOICES_NM
}

CHOICES = {
    "lower_display": ("hsi", "engine"),
    "slip_cue": ("both", "ball", "trapezoid"),
    "cdi_scale": ("auto",) + CDI_SCALE_CHOICES_NM,
}


def check(name, value):
    """Return None if `value` is usable for the setting `name`, otherwise why not."""
    if name not in DEFAULTS:
        return f"unknown setting {name}"
    if isinstance(DEFAULTS[name], bool):
        return None if isinstance(value, bool) else f"{name} must be true or false"
    if isinstance(value, bool) or value not in CHOICES[name]:
        return f"{name} must be one of {', '.join(str(c) for c in CHOICES[name])}"
    return None


def defaults():
    return dict(DEFAULTS)


def load(path=SAVE_FILE):
    """The settings and a note on where they came from: (settings, note). The default for a setting that is missing
    or bad, and for everything if the file is missing or cannot be read."""
    file_name = os.path.basename(path)
    try:
        with open(path) as f:
            saved = json.load(f)
    except FileNotFoundError:
        return defaults(), "defaults (no settings file)"
    except (OSError, ValueError) as e:
        return defaults(), f"defaults ({file_name} could not be read: {e})"
    if not isinstance(saved, dict):
        return defaults(), f"defaults ({file_name} is not a set of settings)"
    settings, notes = {}, []
    for name, default in DEFAULTS.items():
        if name not in saved:
            settings[name] = default
            notes.append(f"{name} default (not in {file_name})")
            continue
        problem = check(name, saved[name])
        if problem:
            settings[name] = default
            notes.append(f"{name} default ({file_name} ignored: {problem})")
        else:
            settings[name] = saved[name]
    return settings, "; ".join(notes) or f"from {file_name}"


def save(settings, path=SAVE_FILE):
    """Write the settings atomically (a power cut leaves the old file or the new one, never half); the old file
    is kept as .bak. Raises ValueError if a setting fails its check."""
    for name in DEFAULTS:
        problem = check(name, settings.get(name))
        if problem:
            raise ValueError(problem)
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump({name: settings[name] for name in DEFAULTS}, f, indent=2)
        f.flush()
        os.fsync(f.fileno())
    if os.path.exists(path):
        os.replace(path, path + ".bak")
    os.replace(tmp, path)


class DisplaySettings:
    """The settings in memory (used at once) and the file (written by save(), which the server calls a few seconds
    after the last change)."""

    def __init__(self, path=SAVE_FILE, log=print):
        self._path = path
        self._log = log
        self.settings, note = load(path)
        self.unsaved = False                # a change not yet written to the file
        log(f"display settings {note}: {self.settings}")

    def change(self, name, value):
        """Take a new value for one setting. Returns (changed, reason): (True, None) for a new value, (False, None)
        for the value it already had, (False, reason) for a value that fails the check."""
        if isinstance(value, int) and not isinstance(value, bool) and name == "cdi_scale":
            value = float(value)            # the page may send 5 for 5.0
        problem = check(name, value)
        if problem:
            return False, problem
        if self.settings[name] == value:
            return False, None
        self.settings = dict(self.settings, **{name: value})
        self.unsaved = True
        return True, None

    def save(self):
        """Write the settings in memory to the file (in a thread: it waits for the SD card). Returns (ok, reason).
        Nothing is written if nothing changed since the last save."""
        if not self.unsaved:
            return True, None
        try:
            save(self.settings, self._path)
        except (OSError, ValueError) as e:
            return False, str(e)
        self.unsaved = False
        return True, None


if __name__ == "__main__":
    print(f"display_settings {VERSION}")
    print(load())
