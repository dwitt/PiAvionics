"""The pitch offset, the altitude bug and the heading bug, the same on every display and changed on any of them, in the
air too: the rules only, no CAN and no page. The same thing as the round display's LiveValues.h; change both together
(tests/test_live_values.py runs the two against each other).

All three go in one frame (0x498 + device, SETTINGS.md 7.6), at once when one is changed, and after about 1 s with no
such frame on the bus:
    0    which are set (bit 0 pitch offset, 1 altitude bug, 2 heading bug)
    1    which a person has just changed, the same bits
    2    pitch offset in 0.1 degree, + is up
    3    pitch offset's change number
    4-5  altitude bug in feet
    6-7  heading bug in degrees, 0 to 359
The last bug heard is used, but a frame that only repeats one cannot undo a change just made here. The bugs are not kept
without power. The pitch offset is, by every display, so the later change number wins: the one changed last, whichever
display starts first (exactly 128 apart neither is later: the higher). Times are in ms since the start."""

import struct

VERSION = "1.0.2"

ID_FIRST = 0x498
ID_LAST = 0x49F
LISTEN_MS = 2000            # at the start, only listen for this long
SILENCE_MS = 1000           # then speak after this much silence, and a little more...
SILENCE_STEP_MS = 20        # ...for each device number, so two never speak together
GAP_MS = 20                 # never more than 50 frames a second
HOLD_MS = 500               # a repeat cannot undo a change made here for this long

PITCH, ALTITUDE, HEADING = range(3)
RANGE = ((-50, 50), (-1000, 12500), (0, 359))
PITCH_STEP = 5              # 0.1 degree


def usable(item, value):
    return RANGE[item][0] <= value <= RANGE[item][1] and (item != PITCH or value % PITCH_STEP == 0)


class LiveValues:
    def __init__(self, device):
        self.device = device
        self.can_id = ID_FIRST + device
        self.value = [0, 0, 0]
        self.set = 0                    # a bit for each
        self.number = 0                 # the pitch offset's change number (kept with it)
        self._changed = 0               # changed here and not sent yet
        self._held = 0                  # changed here within HOLD_MS
        self._changed_at = [0, 0, 0]
        self._speak = False             # another display needs what is here
        self._last_send = None
        self._last_activity = 0         # a frame heard or sent

    def get(self, item):
        """The value, or None if it is not set"""
        return self.value[item] if self.set & (1 << item) else None

    def load(self, pitch, number):
        """The pitch offset kept from before. (0 that nobody has changed is not set.)"""
        if not usable(PITCH, pitch):
            return
        self.value[PITCH] = pitch
        self.number = number
        if pitch or number:
            self.set |= 1 << PITCH

    def change(self, item, value, now):
        """A person changed one here"""
        if not usable(item, value) or self.get(item) == value:
            return
        bit = 1 << item
        self.value[item] = value
        self.set |= bit
        self._changed |= bit
        self._held |= bit
        self._changed_at[item] = now
        if item == PITCH:
            self.number = 1 if self.number == 255 else self.number + 1

    def heard(self, payload, now):
        """A frame from another display. Returns the ones it changed here, a bit for each."""
        if len(payload) != 8:
            return 0
        theirs, fresh, pitch, number, altitude, heading = struct.unpack("<BBbBhh", payload)
        values = (pitch, altitude, heading)
        if not 0 < theirs <= 7 or any(theirs & (1 << i) and not usable(i, values[i]) for i in range(3)):
            return 0
        self._last_activity = now
        taken = 0
        for i, value in enumerate(values):
            bit = 1 << i
            if not theirs & bit:
                if self.set & bit:
                    self._speak = True              # it does not know this one
                continue
            if self._held & bit and now - self._changed_at[i] >= HOLD_MS:
                self._held &= ~bit
            same = self.get(i) == value
            if not self.set & bit:
                take = True
            elif i == PITCH:
                ahead = (number - self.number) & 0xFF
                take = (0 < ahead < 128 or (ahead == 128 and number > self.number)
                        or (ahead == 0 and value > self.value[i]))      # (changed on both at once: the higher)
                if not take and not (same and ahead == 0):
                    self._speak = True
            else:
                take = not same and bool(fresh & bit or not self._held & bit)
                if not take and not same:
                    self._changed |= bit            # say the change again
            if not take:
                continue
            self.value[i] = value
            if i == PITCH:
                self.number = number
            self.set |= bit
            self._changed &= ~bit
            self._held &= ~bit
            taken |= bit
        return taken

    def due(self, now):
        """Often: the 8 bytes to send now, or None"""
        if not self.set:
            return None
        silent = now >= LISTEN_MS and now - self._last_activity >= SILENCE_MS + self.device * SILENCE_STEP_MS
        if not (self._changed or self._speak or silent):
            return None
        if self._last_send is not None and now - self._last_send < GAP_MS:
            return None
        payload = struct.pack("<BBbBhh", self.set, self._changed, self.value[PITCH], self.number,
                              self.value[ALTITUDE], self.value[HEADING])
        self._changed = 0
        self._speak = False
        self._last_send = self._last_activity = now
        return payload
