"""The active waypoint of the Pi's flight plan on CAN, for the round displays' HSI (David, 2026-12-27).

Three frames, together, in this order: when something in them changes and at least every SEND_S.
    0x4B0   0-7  the waypoint's name, ASCII, filled up with 0 (a longer one is cut)
    0x4B2   0-1  the bearing to it from here, 0.1 degrees magnetic; the rest 0
    0x4B1   0-1  the distance to it, 0.1 NM, unsigned
            2-3  the leg's course, 0.1 degrees magnetic. 0x7FFF: no waypoint (the other bytes are 0)
            4-5  the distance off the course, 0.01 NM, positive: right of it
            6    the CDI's full scale, 0.05 NM
            7    1 TO, 2 FROM
Without a plan, a position or the declination "no waypoint" is said once, and then nothing is sent: a round display
that hears nothing for 3.5 s goes back to a plain heading indicator. It never works anything out itself.
The round display's half is BackupEFIS NavData.h; change both together (tests/test_nav_can.py runs the two together).
"""
import struct

VERSION = "1.0.1"

ID_WAYPOINT = 0x4B0
ID_COURSE = 0x4B1
ID_BEARING = 0x4B2
SEND_S = 1.0
NO_COURSE = 0x7FFF
NOTHING = struct.pack("<HhhBB", 0, NO_COURSE, 0, 0, 0)


def frames(waypoint, distance, course, bearing, cross_track, full_scale, to_from):
    """The three frames, [(CAN ID, bytes)], or None when any of it is not known."""
    if not waypoint or None in (distance, course, bearing, cross_track, full_scale) or to_from not in ("TO", "FROM"):
        return None
    name = waypoint.upper().encode("ascii", "replace")[:8].ljust(8, b"\0")
    off = max(-32767, min(32766, round(cross_track * 100)))
    return [(ID_WAYPOINT, name),
            (ID_BEARING, struct.pack("<h6x", round(bearing * 10) % 3600)),
            (ID_COURSE, struct.pack("<HhhBB", min(65535, round(distance * 10)), round(course * 10) % 3600, off,
                                    max(1, min(255, round(full_scale / 0.05))), 1 if to_from == "TO" else 2))]


class NavSender:
    def __init__(self):
        self._last = None       # the frames sent last, None: nothing, or "no waypoint"
        self._sent_at = 0.0

    def due(self, now, latest):
        """The frames to send now (often none). latest: from frames()"""
        if latest is None:
            stopped, self._last = self._last is not None, None
            return [(ID_COURSE, NOTHING)] if stopped else []
        if latest == self._last and now - self._sent_at < SEND_S:
            return []
        self._last, self._sent_at = latest, now
        return latest
