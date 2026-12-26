"""The engine hours, the oil change and the flight time, the same on every display (SETTINGS.md 7.7,
Protocol/can_messages.yaml 0x4A2). The rules, and the file they are kept in.

The rules are the same as the round display's EngineTimes.h; change both together (tests/test_engine_times.py runs the
two against each other).

Every display counts for itself, and sends what it has every 10 s and after a change (0x4A0 + device):

    0-2 engine time in minutes, 3 set number (one more each time a person types the hours in),
    4-5 the engine time at the last oil change in 0.1 h, 6-7 flight time in seconds (65535: just set back to 0)

The more minutes win, so a display that was off or is new catches up. Typed in hours can be fewer, so a later set
number wins before that. Set number 0 is never set: any other wins over it. (A display from the bench can hold a later one
than the aircraft's: clear it before fitting it, SETTINGS.md 7.7.) The later oil change wins. A display that starts takes the flight time from the others.

Kept in engine_times.json beside this module (never copied by copytopiefis.sh): every 0.1 h, when the engine stops and
when a person changes something, to spare the SD card. Times here are in milliseconds since the start.
"""
import json
import os

VERSION = "1.0.2"

SAVE_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "engine_times.json")

TIMES_ID = 0x4A0
FIRST_ID, LAST_ID = 0x4A0, 0x4A7
SEND_MS = 10000
AGAIN_MS = 1000         # flight time set back to 0: said twice, in case one is lost
START_MS = 25000        # the flight time is taken from the others this long after the start
MOST = 65000            # 6500.0 hours, in 0.1 h (the oil change has two bytes)
FLIGHT_RESET = 0xFFFF
SAVE_SECONDS = 360


def later_set(a, b):
    """Is set number a, another than b, the later one? (Exactly 128 apart neither is: the higher.)"""
    if a == 0 or b == 0:
        return b == 0
    ahead = (a - b) & 0xFF
    return ahead < 128 or (ahead == 128 and a > b)


class EngineTimes:
    def __init__(self, device, save_seconds=SAVE_SECONDS):
        self.device = device
        self.seconds = 0            # the engine time (kept)
        self.set_number = 0         # (kept)
        self.oil_changed_at = 0     # in 0.1 h of engine time (kept)
        self.flight_ms = 0
        self.save = False           # to be kept (the server clears it)
        self._save_seconds = save_seconds
        self._part_ms = 0
        self._unsaved = 0
        self._sent_at = 0
        self._reset_frames = 0
        self._send_now = True       # (at the start too)

    def load(self, seconds, set_number, oil):
        if not (0 <= seconds <= MOST * 360 and 0 <= set_number <= 255 and 0 <= oil <= seconds // 360):
            return False
        self.seconds, self.set_number, self.oil_changed_at = seconds, set_number, oil
        return True

    def _keep(self):
        self._unsaved = 0
        self.save = True

    def count(self, ms, counting, flying):
        """Often: the time gone by, and whether it counts for each."""
        if flying:
            self.flight_ms += ms
        if counting:
            self._part_ms += ms
            whole = self._part_ms // 1000
            self._part_ms %= 1000
            if self.seconds + whole > MOST * 360:
                whole = 0
            self.seconds += whole
            self._unsaved += whole
        if self._unsaved >= self._save_seconds or (self._unsaved > 0 and not counting):     # (it has just stopped)
            self._keep()

    def set_hours(self, tenths):
        """The hours a person typed in, in 0.1 h. The hours since the oil change stay as they are."""
        if not 0 <= tenths <= MOST:
            return False
        since = self.seconds // 360 - self.oil_changed_at
        self.seconds = tenths * 360
        self._part_ms = 0
        self.oil_changed_at = max(tenths - since, 0)
        self.set_number = 1 if self.set_number == 255 else self.set_number + 1      # (0: never set)
        self._send_now = True
        self._keep()
        return True

    def oil_changed(self):
        self.oil_changed_at = self.seconds // 360
        self._send_now = True
        self._keep()

    def reset_flight(self):
        self.flight_ms = 0
        self._reset_frames = 2
        self._send_now = True

    def heard(self, b, now):
        """Another display's frame."""
        if len(b) < 8:
            return
        minutes = int.from_bytes(b[0:3], "little")
        oil, flight = int.from_bytes(b[4:6], "little"), int.from_bytes(b[6:8], "little")
        if minutes > MOST * 6 or oil > minutes // 6:        # (not possible)
            return
        same = b[3] == self.set_number
        if not same and later_set(b[3], self.set_number):
            self.seconds, self._part_ms, self.set_number, self.oil_changed_at = minutes * 60, 0, b[3], oil
            self._keep()
        elif same:
            if minutes > self.seconds // 60:
                self._unsaved += minutes * 60 - self.seconds        # (kept with the next that are counted)
                self.seconds, self._part_ms = minutes * 60, 0
            if oil > self.oil_changed_at:
                self.oil_changed_at = oil
                self._keep()
        if flight == FLIGHT_RESET:
            self.flight_ms = 0
        elif now < START_MS and self._reset_frames == 0 and flight * 1000 > self.flight_ms:
            self.flight_ms = flight * 1000

    def due(self, now):
        """Often: the 8 bytes to send now, or None."""
        if not self._send_now and now - self._sent_at < (AGAIN_MS if self._reset_frames else SEND_MS):
            return None
        self._send_now = False
        self._sent_at = now
        flight = min(self.flight_ms // 1000, FLIGHT_RESET - 1)
        if self._reset_frames:
            self._reset_frames -= 1
            flight = FLIGHT_RESET
        return ((self.seconds // 60).to_bytes(3, "little") + bytes([self.set_number]) +
                self.oil_changed_at.to_bytes(2, "little") + flight.to_bytes(2, "little"))

    @property
    def can_id(self):
        return TIMES_ID + self.device

    @property
    def hours(self):
        return self.seconds / 3600

    def hours_to_oil_change(self, interval):
        return ((self.oil_changed_at + interval * 10) * 360 - self.seconds) / 3600

    # --- the file -------------------------------------------------------------

    def kept(self):
        """What the file has (taken before the write, which runs in a thread)."""
        return {"engine_seconds": self.seconds, "set_number": self.set_number, "oil_changed_at": self.oil_changed_at}


def read(path=None):
    """The file's times, or the older copy's if it cannot be read, as load() takes them. None without either."""
    path = path or SAVE_FILE
    for name in (path, path + ".bak"):
        try:
            with open(name) as f:
                kept = json.load(f)
            return tuple(int(kept[n]) for n in ("engine_seconds", "set_number", "oil_changed_at"))
        except (OSError, ValueError, KeyError, TypeError):
            continue
    return None


def write(kept, path=None):
    """Write the file so that a power cut leaves the old one or the new one; the old one is kept as .bak."""
    path = path or SAVE_FILE
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        json.dump(kept, f)
        f.flush()
        os.fsync(f.fileno())
    if os.path.exists(path):
        os.replace(path, path + ".bak")
    os.replace(tmp, path)
