"""The aircraft speeds shared on CAN (PLAN.md item 28; Protocol/can_messages.yaml 0x460 to 0x467).

The EFIS is the only place the speeds are edited (aircraft_settings.py). It sends the airspeed limits (0x460) and the
V-speeds (0x461) at once when they change and every SEND_PERIOD seconds; the round display and the backup display keep
the last copy in their flash. Only a group that came from aircraft_settings.json is sent, never the built-in defaults,
so a lost file cannot overwrite the displays' copies. For a group that is not in the file the EFIS asks instead
(0x462, every REQUEST_PERIOD seconds), and a display answers with its copy on its own IDs (0x464 to 0x467).

Standard library only, so it can be tested anywhere (tests/test_speeds_can.py). How it is used (aio_server.py):
    sharer = SpeedsSharer()
    for can_id, payload in sharer.frames(settings.settings, settings.saved_groups, time.monotonic()): send it
    answer = parse_answer(msg.arbitration_id, msg.data)    # (group, speeds, source) or None
"""

VERSION = "1.0.0"

LIMITS_ID = 0x460
VSPEEDS_ID = 0x461
REQUEST_ID = 0x462

# Each group's speeds in byte order (the names of aircraft_settings.py)
ORDER = {
    "airspeed": ("vso", "vs1", "vfe", "vno", "vne"),
    "vspeeds": ("vr", "vx", "vy", "vg"),
}
GROUP_ID = {"airspeed": LIMITS_ID, "vspeeds": VSPEEDS_ID}
REQUEST_BIT = {"airspeed": 0x01, "vspeeds": 0x02}

# The displays' answers: ID -> (group, who sent it)
ANSWER_IDS = {
    0x464: ("airspeed", "round display"),
    0x465: ("vspeeds", "round display"),
    0x466: ("airspeed", "backup display"),
    0x467: ("vspeeds", "backup display"),
}

SEND_PERIOD = 10.0      # seconds between sends of the speeds when nothing changes
REQUEST_PERIOD = 5.0    # seconds between requests while a group is missing from the file


def pack(group, speeds):
    """The 8 data bytes of a group: one byte per speed in knots (rounded), the rest 0.
    Raises ValueError for a speed outside 1 to 255."""
    payload = bytearray(8)
    for i, name in enumerate(ORDER[group]):
        value = int(round(speeds[name]))
        if not 0 < value < 256:
            raise ValueError(f"{name} {speeds[name]} does not fit in one byte")
        payload[i] = value
    return bytes(payload)


def unpack(group, data):
    """The speeds of a group from its data bytes, or None if there are too few bytes."""
    names = ORDER[group]
    if data is None or len(data) < len(names):
        return None
    return {name: data[i] for i, name in enumerate(names)}


def pack_request(groups):
    """The 8 data bytes of a request (0x462) for the given groups."""
    wanted = 0
    for group in groups:
        wanted |= REQUEST_BIT[group]
    return bytes([wanted, 0, 0, 0, 0, 0, 0, 0])


def parse_answer(can_id, data):
    """A display's answer as (group, speeds, who sent it), or None if the ID is not an answer or the data is short.
    The speeds are not checked here (aircraft_settings.AircraftSettings.adopt does that)."""
    if can_id not in ANSWER_IDS:
        return None
    group, source = ANSWER_IDS[can_id]
    speeds = unpack(group, data)
    if speeds is None:
        return None
    return group, speeds, source


class SpeedsSharer:
    """Decides which speed frames the EFIS sends and when."""

    def __init__(self):
        self._last_sent = {}        # group -> the speeds last sent
        self._next_send = 0.0       # when the next send is due without a change
        self._next_request = 0.0    # when the next request may go

    def frames(self, settings, saved_groups, now):
        """The frames to send now: [(can_id, payload), ...].

        settings: aircraft_settings.AircraftSettings.settings; saved_groups: the groups that came from the file.
        Every saved group is sent together when one of them changed or SEND_PERIOD has passed; a request goes out for
        the groups that are not saved at most every REQUEST_PERIOD seconds."""
        out = []
        current = {group: {name: settings[group][name] for name in ORDER[group]}
                   for group in ORDER if group in saved_groups}
        changed = any(self._last_sent.get(group) != speeds for group, speeds in current.items())
        if current and (changed or now >= self._next_send):
            for group, speeds in current.items():
                try:
                    out.append((GROUP_ID[group], pack(group, speeds)))
                except ValueError:
                    pass        # a speed of 255.5 or more in a hand-edited file: that group is not sent
            self._next_send = now + SEND_PERIOD
        self._last_sent = current

        missing = [group for group in ORDER if group not in saved_groups]
        if not missing:
            self._next_request = 0.0        # ask at once if a group is ever lost later
        elif now >= self._next_request:
            out.append((REQUEST_ID, pack_request(missing)))
            self._next_request = now + REQUEST_PERIOD
        return out
