"""Keeps groups of aircraft settings the same on every display (SETTINGS.md sections 5 and 7,
Protocol/can_messages.yaml 0x480 to 0x497). The rules only: nothing about the page, the file or the CAN bus.

The same thing as the round display's SettingsShare.h; change both together (tests/test_settings_share.py runs the two
against each other).

Any display can change any group. Each keeps its own copy, with a version (one more at every change) and a base (the
version it last agreed with another display on), so a version above its base means it was changed here since then. Every
display sends a short summary of its groups in turn; one that finds it is behind asks for the group and takes it; the
one it asks counts that as agreed, so a second change right after is not a disagreement. A group changed on two displays while they were apart is not overwritten: both show that they differ, and the pilot
chooses. (The exception: four or more displays that were powered two and two, each pair with its own change. The pair with
the lower version can then take the other's without asking.) A display with only its built-in values says so and never sends them.

    summary  0x480 + device: group, version (2), base (2), checksum (2), flags. Just after a choice, flagged CHOICE:
             the checksum of the copy that was not chosen in place of the base (which is the version), so that only
             that copy follows
    data     0x488 + device: group, piece, then piece 0: version (2), length, checksum (2), layout; piece 1, 2 ...: 6 bytes
    request  0x490 + device: the groups wanted (a bit each, 2 bytes), the device asked, 1 if the copy will be taken
             (0: only to show how they differ), and its version (2)

Numbers are little endian. Times are in milliseconds. Standard library only.
"""
import struct

VERSION = "1.0.4"

SUMMARY_ID = 0x480
DATA_ID = 0x488
REQUEST_ID = 0x490
FIRST_ID, LAST_ID = 0x480, 0x497

# The devices: added to the IDs above (and to the first QNH, live values and times IDs). Round displays 1 to 4 are 3 to 6,
# 7 is spare, and 0 is nobody.
BACKUP, PI, ROUND = 1, 2, 3
DEVICE_MASK = 7
ROUND_DISPLAYS = 4
DEVICE_NAMES = {0: "NOBODY", BACKUP: "BACKUP DISPLAY", PI: "PI EFIS", 7: "SPARE DISPLAY",
                **{ROUND + i: f"ROUND DISPLAY {i + 1}" for i in range(ROUND_DISPLAYS)}}

LAYOUT = 1                      # the layout of the groups' bytes
HAS_COPY, DIFFERS, CHOICE = 0x01, 0x02, 0x04    # the summary's flags
SUMMARY_MS = 1000               # one group's summary this often, in turn
ASK_AGAIN_MS = 500              # no answer: ask again
ASK_TIMES = 3                   # (then not until its next summary)
# These two are longer than two rounds of the summaries (13 groups, one a second: a round is 13 s), so that one lost frame
# does not matter. Longer again if there are ever more than 14 groups
DIFFERS_MS = 45000              # the other not heard for this long: nothing to choose from
CHOSEN_MS = 30000               # the other has this long to follow a choice

NOTHING, IN_STEP, THEY_FOLLOW, TAKE, MISMATCH = range(5)


def checksum(data):
    """CRC-16 (CCITT, starting at 0xFFFF)."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xFFFF
    return crc


class Copy:
    """What a summary says about a copy."""

    def __init__(self, version, base, check, choice=False):
        self.version, self.base, self.checksum = version, version if choice else base, check
        self.over = base if choice else None        # a choice: the checksum of the copy not chosen

    def same(self, other):
        return self.version == other.version and self.checksum == other.checksum


class Group:
    def __init__(self, number, length, good):
        self.number, self.length, self.good = number, length, good
        self.has = False            # a person's settings, not only the built-in ones
        self.version = self.base = 0
        self.data = bytes(length)
        self.save = False           # changed: to be saved (the user of this class clears it)
        self.taken_from = 0         # new values came from this device (the user of this class clears it)
        self.differs = False        # changed on two displays: the pilot must choose
        self.their_device = 0
        self.theirs = None
        self.their_data = None
        self.differs_at = 0         # when their copy was last heard
        self.chosen_over = None     # a choice was made here: the other's old copy, and when
        self.chosen_at = 0
        self.want_device = 0        # asked this device for its copy (0: nobody)
        self.wanted = None
        self.want_at = self.want_times = 0
        self.pieces = None          # piece number -> its bytes, once piece 0 has come
        self.send_summary = self.send_data = False


class SettingsShare:
    def __init__(self, device, send):
        """`send(can_id, payload)` sends a frame of 8 bytes."""
        self.device, self._send = device, send
        self.groups = {}
        self._summary_at = 0
        self._turn = 0

    def add(self, number, length, good):
        """A group of `length` bytes; good(data) says if its values are sensible."""
        self.groups[number] = Group(number, length, good)

    def load(self, number, data, version, base):
        """At start up: the copy that was saved."""
        g = self.groups[number]
        if g.good(data):
            g.data, g.version, g.base, g.has = bytes(data), version, base, True

    def edit(self, number, data):
        """Changed by a person on this display. False if the values are not good."""
        g = self.groups[number]
        if not g.good(data):
            return False
        if not (g.has and g.data == bytes(data)):
            g.data, g.has = bytes(data), True
            g.version = (g.version + 1) & 0xFFFF
            g.differs = False       # (that was about the old values: the next summary asks again)
            g.save = g.send_summary = True
        return True

    def choose(self, number, use_theirs, now):
        """The two copies differ, and the pilot chose: this display's, or theirs."""
        g = self.groups[number]
        if not g.differs or g.their_data is None:
            return False
        if use_theirs:
            g.data = g.their_data
        g.version = g.base = (max(g.version, g.theirs.version) + 1) & 0xFFFF
        g.differs = False
        g.chosen_over = None if use_theirs else g.theirs
        g.chosen_at = now
        g.save = g.send_summary = True
        return True

    def heard(self, can_id, b, now):
        """A frame from 0x480 to 0x497."""
        if len(b) < 8:                  # every one has 8: the missing bytes would count as 0
            return
        b = bytes(b)
        source, kind = can_id & DEVICE_MASK, can_id & ~DEVICE_MASK
        if source in (self.device, 0):
            return
        if kind == REQUEST_ID:
            wanted, asked, taking, version = struct.unpack_from("<HBBH", b)
            if asked == self.device:
                for g in self.groups.values():
                    if g.has and wanted >> g.number & 1:
                        g.send_data = True
                        # it takes this version, or one from just before another change here: agreed up to there
                        if taking == 1 and g.base < version <= g.version and not g.differs:
                            g.base = version
                            g.save = True
            return
        g = self.groups.get(b[0])
        if g is None:
            return
        if kind == SUMMARY_ID:
            if b[7] & HAS_COPY:
                self._summary_heard(g, source, Copy(*struct.unpack_from("<HHH", b, 1), bool(b[7] & CHOICE)), now)
        elif kind == DATA_ID:
            self._piece_heard(g, source, b)

    def service(self, now):
        """Often: send what is due."""
        if not self.groups:
            return
        if now - self._summary_at >= SUMMARY_MS:
            self._summary_at = now
            list(self.groups.values())[self._turn].send_summary = True
            self._turn = (self._turn + 1) % len(self.groups)
        for g in self.groups.values():
            if g.differs and now - g.differs_at >= DIFFERS_MS:
                g.differs = False
            if g.chosen_over is not None and now - g.chosen_at >= CHOSEN_MS:
                g.chosen_over = None
            if g.want_device and now - g.want_at >= ASK_AGAIN_MS:
                if g.want_times >= ASK_TIMES:
                    g.want_device = 0
                else:
                    self._request(g, now)
            if g.send_summary:
                g.send_summary = False
                choice = g.chosen_over is not None and g.version == g.base
                self._send(SUMMARY_ID + self.device, struct.pack(
                    "<BHHHB", g.number, g.version, g.chosen_over.checksum if choice else g.base,
                    checksum(g.data) if g.has else 0,
                    (HAS_COPY if g.has else 0) | (DIFFERS if g.differs else 0) | (CHOICE if choice else 0)))
            if g.send_data:
                g.send_data = False
                self._send(DATA_ID + self.device, struct.pack(
                    "<BBHBHB", g.number, 0, g.version, g.length, checksum(g.data), LAYOUT))
                for start in range(0, g.length, 6):
                    self._send(DATA_ID + self.device,
                               bytes([g.number, start // 6 + 1]) + g.data[start:start + 6].ljust(6, b"\0"))

    # ------------------------------------------------------------------------
    @staticmethod
    def _decide(g, o):
        """What to do about another device's copy."""
        if not g.has:
            return TAKE
        if o.checksum == checksum(g.data):
            return IN_STEP
        changed_here, changed_there = g.version != g.base, o.version != o.base
        # a choice between the two, made on either display
        if o.over == checksum(g.data) and o.version > g.version:
            return TAKE
        if g.chosen_over is not None and o.same(g.chosen_over):
            return THEY_FOLLOW
        # one follows from the other
        if not changed_here and o.version > g.version and o.base >= g.version:
            return TAKE
        if not changed_there and g.version > o.version and g.base >= o.version:
            return THEY_FOLLOW
        return MISMATCH

    def _summary_heard(self, g, source, o, now):
        answer = self._decide(g, o)
        if answer in (IN_STEP, THEY_FOLLOW) and g.differs and source == g.their_device:
            g.differs = False
        if answer == IN_STEP:
            version = max(g.version, o.version)
            if g.version != version or g.base != version:
                g.version = g.base = version
                g.save = True
        elif answer == TAKE:
            self._ask(g, source, o, now)
        elif answer == MISMATCH:
            if g.differs and source != g.their_device:
                return              # one at a time: the first, for as long as it is heard
            if not g.differs or not g.theirs.same(o):
                g.their_data = None
            g.differs, g.their_device, g.theirs, g.differs_at = True, source, o, now
            if g.their_data is None:
                self._ask(g, source, o, now)

    def _ask(self, g, source, o, now):
        if g.want_device and g.wanted.same(o):
            return                  # already asked, this one or another with the same
        g.want_device, g.wanted, g.want_times = source, o, 0
        self._request(g, now)

    def _request(self, g, now):
        g.want_at = now
        g.want_times += 1
        g.pieces = None
        self._send(REQUEST_ID + self.device, struct.pack(
            "<HBBH2x", 1 << g.number, g.want_device, self._decide(g, g.wanted) == TAKE, g.wanted.version))

    def _piece_heard(self, g, source, b):
        if g.want_device != source:
            return
        if b[1] == 0:
            version, length, check, layout = struct.unpack_from("<HBHB", b, 2)
            right = (version, length, check, layout) == (g.wanted.version, g.length, g.wanted.checksum, LAYOUT)
            g.pieces = {} if right else None
            return
        last = (g.length + 5) // 6
        if g.pieces is None or b[1] > last:
            return
        g.pieces[b[1]] = b[2:8]
        if len(g.pieces) < last:
            return
        # the whole group: what to do is worked out again, this copy may have changed meanwhile
        data = b"".join(g.pieces[i] for i in range(1, last + 1))[:g.length]
        g.want_device, g.pieces = 0, None
        if checksum(data) != g.wanted.checksum or not g.good(data):
            return
        answer = self._decide(g, g.wanted)
        if answer == TAKE:
            g.data, g.has = data, True
            g.version = g.base = g.wanted.version
            g.differs, g.chosen_over = False, None
            g.taken_from = source
            g.save = g.send_summary = True
        elif answer == MISMATCH and g.differs and g.their_device == source and g.theirs.same(g.wanted):
            g.their_data = data
