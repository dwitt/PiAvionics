"""An engine alarm acknowledged on one display stops flashing on all of them (David, 2026-12-27): the frame that says so,
nothing about the alarms themselves (engine_data.py has those). The same thing as AlarmAck.h of the round display and the
backup display; change both together (tests/test_alarm_ack.py runs the two against each other).

One frame (0x4A8 + device) when a person acknowledges, and again 200 ms later in case one is lost:
    0-1  the alarms that were on there, a bit each (CHANNELS)
    2-7  0
A display takes it for the ones of those that are in alarm there too. One that only it has goes on flashing, and so does
one that comes later. Times are in ms since the start."""

VERSION = "1.0.0"

ID_FIRST = 0x4A8
ID_LAST = 0x4AF
AGAIN_MS = 200
# the bits: (engine_data.py's name, cylinder or None)
CHANNELS = [(name, None) for name in ("rpm", "oil_p", "oil_t", "volts", "amps", "map")] + \
           [(group, i) for group in ("egt", "cht") for i in range(4)]


class AlarmAck:
    def __init__(self, device):
        self.can_id = ID_FIRST + device
        self._mask = 0
        self._left = 0          # frames still to send
        self._last_send = 0

    def press(self, channels):
        """A person acknowledged these here"""
        if not channels:
            return
        self._mask = self._mask | channels if self._left else channels
        self._left = 2

    def due(self, now):
        """Often: the 8 bytes to send now, or None"""
        if self._left == 0 or (self._left == 1 and now - self._last_send < AGAIN_MS):
            return None
        self._left -= 1
        self._last_send = now
        return self._mask.to_bytes(2, "little") + bytes(6)


def heard(payload):
    """The alarms in another display's frame, 0 for one that is not possible"""
    channels = int.from_bytes(payload[0:2], "little") if len(payload) == 8 else 0
    return 0 if channels >> len(CHANNELS) else channels
