"""The aircraft speeds and engine settings shared on CAN (PLAN.md item 28; Protocol/can_messages.yaml 0x460 to 0x462, 0x480 to 0x497).

SpeedsShare: the airspeed limits, the V-speeds, the engine speed, oil, cylinder, electrical, times, units, fuel and clock settings can be changed here (the
Menu) or on the round display, and each follows the other; the rules are in settings_share.py (0x480 to 0x497). It joins them to aircraft_settings.py:
speeds changed on the page or in the file go out, and new ones from the bus are taken.

SpeedsSharer: the way before that (0x460 to 0x467), kept for the backup display, which only follows. The EFIS sends the
airspeed limits (0x460) and the V-speeds (0x461) at once when they change and every SEND_PERIOD seconds, and the backup
display keeps them in its flash. Only a group that came from a person is sent, never the built-in defaults, so a lost
file cannot overwrite its copy. For a group that is not in the file the EFIS asks (0x462, every REQUEST_PERIOD seconds),
and it answers with its copy (0x466, 0x467).

Standard library only, so it can be tested anywhere (tests/test_speeds_can.py). How they are used (aio_server.py):
    share = SpeedsShare(settings, send)
    share.heard(can_id, payload, now); share.service(now); if share.save_due(now): settings.save()
    sharer = SpeedsSharer()
    for can_id, payload in sharer.frames(settings.settings, settings.saved_groups, time.monotonic()): send it
    answer = parse_answer(msg.arbitration_id, msg.data)    # (group, speeds, source) or None
"""

import aircraft_settings
import settings_share

VERSION = "1.1.6"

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
    0x466: ("airspeed", "backup display"),
    0x467: ("vspeeds", "backup display"),
}

SEND_PERIOD = 10.0      # seconds between sends of the speeds when nothing changes
REQUEST_PERIOD = 5.0    # seconds between requests while a group is missing from the file

# the groups' numbers (SETTINGS.md 7.2) and how many bytes each has
GROUP_NUMBER = {"airspeed": 6, "vspeeds": 7, "engine_speed": 1, "oil_pressure": 2, "oil_temperature": 12,
                "oil_pressure_points": 13, "oil_temperature_points": 14, "cylinders": 3, "electrical": 4,
                "times": 5, "units": 8, "fuel": 9, "clock": 10}
GROUP_LENGTH = {"airspeed": 5, "vspeeds": 4, "engine_speed": 12, "oil_pressure": 13, "oil_temperature": 15,
                "oil_pressure_points": 20, "oil_temperature_points": 20, "cylinders": 20, "electrical": 22,
                "times": 2, "units": 3, "fuel": 9, "clock": 2}
ENGINE_RPMS = ("low_alarm", "low_caution", "green_from", "high_caution", "high_alarm", "gauge_bottom", "gauge_top")
ENGINE_OFF = 255        # a limit that is off
SETTING_OFF = 0x7FFF    # an oil limit that is off

# The other groups' settings in byte order: name, the step it is counted in (or its choices), how many bytes,
# and where it is not the usual (two bytes signed with SETTING_OFF, one byte not signed and never off) signed and the number for off
_BAR, _C, _OHMS = aircraft_settings.BAR_STEP, aircraft_settings.C_STEP, aircraft_settings.OHMS_STEP
_VOLTS, _HALF = aircraft_settings.VOLTS_STEP, aircraft_settings.MAP_LIMIT_STEP
AMPS_OFF = -128         # an amps limit that is off
FUEL_NOT_SET = 0xFFFF
_TC = (None, *range(1, aircraft_settings.TC_INPUTS + 1))     # a thermocouple input, 0 for not fitted
OIL_LAYOUT = {
    "oil_pressure": [(name, _BAR, 2) for name in ("low_alarm", "low_caution", "high_caution", "high_alarm", "gauge_bottom", "gauge_top")] +
                    [("sender", aircraft_settings.OIL_P_SENDERS, 1)],
    "oil_temperature": [(name, _C, 2) for name in ("high_caution", "high_alarm", "takeoff_below", "running_below", "gauge_bottom", "gauge_top")] +
                       [("takeoff_rpm", aircraft_settings.RPM_STEP, 1), ("running_minutes", 1, 1), ("sender", aircraft_settings.OIL_T_SENDERS, 1)],
    "oil_pressure_points": [item for i in range(1, 6) for item in ((f"ohms_{i}", _OHMS, 2), (f"bar_{i}", _BAR, 2))],
    "oil_temperature_points": [item for i in range(1, 6) for item in ((f"ohms_{i}", _OHMS, 2), (f"c_{i}", _C, 2))],
    "cylinders": [(name, _C, 2) for name in ("egt_high_caution", "egt_high_alarm", "cht_high_caution", "cht_high_alarm")] +
                 [(f"egt_tc_{i}", _TC, 1) for i in range(1, 5)] + [("cht_probes", aircraft_settings.CHT_PROBES, 1)] +
                 [(f"cht_tc_{i}", _TC, 1) for i in range(1, 5)] + [("cht_type", aircraft_settings.CHT_TYPES, 1)] +
                 [("lean_rise", _C, 1), ("lean_drop", _C, 1)],
    "electrical": [(name, _VOLTS, 1, False, ENGINE_OFF) for name in ("volts_low_alarm", "volts_low_caution", "volts_high_caution", "volts_high_alarm")] +
                  [("volts_correction", _VOLTS, 1, True, None), ("alternator_below", _VOLTS, 1, False, ENGINE_OFF),
                   ("alternator_rpm", aircraft_settings.RPM_STEP, 1)] +
                  [(name, 1, 1, True, AMPS_OFF) for name in ("amps_low_alarm", "amps_low_caution", "amps_high_caution", "amps_high_alarm")] +
                  [("amps_zero", 1, 2, False, 0), ("amps_scale", aircraft_settings.AMPS_SCALE_STEP, 2, False, 0),
                   ("amps_direction", aircraft_settings.AMPS_DIRECTIONS, 1)] +
                  [(name, _HALF, 1, False, ENGINE_OFF) for name in ("map_high_caution", "map_high_alarm")] +
                  [("map_gauge_bottom", 1, 1), ("map_gauge_top", 1, 1), ("map_correction", aircraft_settings.MAP_CORRECTION_STEP, 2, True, None)],
    "times": [("count_above", aircraft_settings.RPM_STEP, 1), ("oil_change_every", 1, 1)],
    "units": [("temperature", aircraft_settings.TEMPERATURE_UNITS, 1), ("oil_pressure", aircraft_settings.OIL_P_UNITS, 1),
              ("manifold_pressure", aircraft_settings.MAP_UNITS, 1)],
    "fuel": [("level_input", aircraft_settings.FUEL_INPUTS, 1), ("tank", aircraft_settings.TANK_STEP, 2, False, None),
             ("number_empty", 1, 2, False, FUEL_NOT_SET), ("number_full", 1, 2, False, FUEL_NOT_SET),
             ("flow_pulses", aircraft_settings.FLOW_PULSES_STEP, 2, False, 0)],
    "clock": [("utc_offset", aircraft_settings.UTC_OFFSET_STEP, 1, True, None), ("daylight_saving", aircraft_settings.OFF_ON, 1)],
}
SAVE_DELAY = 2.0        # seconds after the last change before the file is written (few SD card writes)
NOTICE_SECONDS = 5.0    # how long the page says that new speeds came from another display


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


def pack_engine_speed(values):
    """The engine speed settings as the 12 bytes of their group (ESP32-S3_EFIS/BackupEFIS/EngineSettings.ino): the
    pulses of RPM 1 and RPM 2 in halves (2 bytes each, 0 for off), which is shown, and the limits and the gauge in 50
    RPM (255 for off)."""
    data = bytearray()
    for name in ("pulses_1", "pulses_2"):
        data += int((values[name] or 0) / aircraft_settings.PULSES_STEP).to_bytes(2, "little")
    data.append(aircraft_settings.ENGINE_SHOW.index(values["show"]))
    for name in ENGINE_RPMS:
        data.append(ENGINE_OFF if values[name] is None else int(values[name] // aircraft_settings.RPM_STEP))
    return bytes(data)


def unpack_engine_speed(data):
    """The settings from the 12 bytes, not checked (aircraft_settings.check_engine_speed)."""
    values = {}
    for i, name in enumerate(("pulses_1", "pulses_2")):
        halves = int.from_bytes(data[2 * i:2 * i + 2], "little")
        pulses = halves * aircraft_settings.PULSES_STEP
        values[name] = None if halves == 0 else int(pulses) if halves % 2 == 0 else pulses
    values["show"] = dict(enumerate(aircraft_settings.ENGINE_SHOW)).get(data[4])
    for i, name in enumerate(ENGINE_RPMS):
        values[name] = None if data[5 + i] == ENGINE_OFF else data[5 + i] * aircraft_settings.RPM_STEP
    return values


def _layout(group):
    """OIL_LAYOUT's settings with all five parts: name, step, size, signed, the number for off (None: it is never off)"""
    for name, step, size, *rest in OIL_LAYOUT[group]:
        two = size == 2 and step != _OHMS
        yield (name, step, size, *(rest or (two, SETTING_OFF if two else None)))


def pack_oil(group, values):
    """One of the groups of OIL_LAYOUT as its bytes (ESP32-S3_EFIS/BackupEFIS/EngineSettings.ino): two-byte
    numbers little endian, signed (the resistances not), SETTING_OFF for off."""
    data = bytearray()
    for name, step, size, signed, off in _layout(group):
        value = values[name]
        count = step.index(value) if isinstance(step, tuple) else off if value is None else round(value / step)
        data += count.to_bytes(size, "little", signed=signed)
    return bytes(data)


def unpack_oil(group, data):
    """The settings from an oil group's bytes, not checked (aircraft_settings.check_oil_pressure and the others)."""
    values, at = {}, 0
    for name, step, size, signed, off in _layout(group):
        count = int.from_bytes(data[at:at + size], "little", signed=signed)
        at += size
        if isinstance(step, tuple):
            values[name] = step[count] if count < len(step) else count      # (not one of them: the check refuses it)
        elif count == off:
            values[name] = None
        else:
            value = round(count * step, 2)
            values[name] = int(value) if value == int(value) else value
    return values


def to_bytes(group, values):
    """A group as it is shared (0x488 to 0x48F). Raises ValueError for a speed that does not fit."""
    if group in OIL_LAYOUT:
        return pack_oil(group, values)
    return pack_engine_speed(values) if group == "engine_speed" else pack(group, values)[:GROUP_LENGTH[group]]


def from_bytes(group, data):
    if group in OIL_LAYOUT:
        return unpack_oil(group, data)
    return unpack_engine_speed(data) if group == "engine_speed" else unpack(group, data)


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


class SpeedsShare:
    """The airspeed limits, V-speeds, engine speed, oil and cylinder settings, kept the same as the round display's (settings_share.py)."""

    def __init__(self, settings, send, checks):
        """settings: aircraft_settings.AircraftSettings; send(can_id, payload); checks: group -> its check, which
        returns None for good speeds (aircraft_settings.check_airspeed, check_vspeeds)."""
        self._settings = settings
        self._save_at = None
        self._notice = None         # {"id", "group", "from"} and until when
        self._notice_until = 0.0
        self.share = settings_share.SettingsShare(settings_share.PI, send)
        for group, number in GROUP_NUMBER.items():
            self.share.add(number, GROUP_LENGTH[group],
                           lambda data, group=group: checks[group](from_bytes(group, data)) is None)
            data = self._saved(group)
            if data is None:
                continue
            was = settings.sharing.get(group)
            if was is None:
                self.share.load(number, data, 1, 1)             # a file from before the versions
            elif was["checksum"] == settings_share.checksum(data):
                self.share.load(number, data, was["version"], was["base"])
            else:                                               # changed in the file while the server was not running
                self.share.load(number, data, was["version"] + 1, was["base"])
                self.share.groups[number].save = True

    def _saved(self, group):
        """The group's bytes if a person's speeds are in use, None if they are the defaults (or do not fit)."""
        if group not in self._settings.saved_groups:
            return None
        try:
            return to_bytes(group, self._settings.settings[group])
        except ValueError:
            return None

    def adopt(self, group):
        """The backup display's copy was taken: it has no version, so any other display's copy is newer."""
        self.share.load(GROUP_NUMBER[group], self._saved(group), 0, 0)

    def heard(self, can_id, payload, now):
        self.share.heard(can_id, payload, int(now * 1000))

    def service(self, now):
        """Often. Not while the file is being written (settings.lock), when the settings may be the old ones."""
        for group, number in GROUP_NUMBER.items():
            g, data = self.share.groups[number], self._saved(group)
            if g.taken_from:
                continue
            if data is None:
                if g.has:           # its file was removed: as at start up, any other display's copy is taken
                    g.has, g.version, g.base, g.differs = False, 0, 0, False
            elif not g.has or data != g.data:
                self.share.edit(number, data)       # changed on the page or in the file
        self.share.service(int(now * 1000))
        self._apply(now)

    def _apply(self, now):
        for group, number in GROUP_NUMBER.items():
            g = self.share.groups[number]
            if g.taken_from:
                source = settings_share.DEVICE_NAMES[g.taken_from]
                if g.data != self._saved(group):
                    self._settings.take(group, from_bytes(group, g.data), source.lower())
                    self._notice = {"id": int(now * 1000), "group": group, "from": source}
                    self._notice_until = now + NOTICE_SECONDS
                g.taken_from = 0
            if g.save:
                g.save = False
                self._settings.sharing = {name: {"version": s.version, "base": s.base,
                                                 "checksum": settings_share.checksum(s.data)}
                                          for name, s in ((n, self.share.groups[i]) for n, i in GROUP_NUMBER.items())
                                          if s.has}
                self._save_at = now + SAVE_DELAY

    def choose(self, group, use, now):
        """The speeds were changed on two displays, and the pilot chose on the page: "this" or "theirs".
        Returns (ok, reason)."""
        number = GROUP_NUMBER.get(group)
        if number is None or use not in ("this", "theirs"):
            return False, "Unknown settings"
        if self._settings.lock.locked():
            return False, "Busy, try again"
        g = self.share.groups[number]
        source = settings_share.DEVICE_NAMES[g.their_device].lower()
        if not self.share.choose(number, use == "theirs", int(now * 1000)):
            return False, "The other display is not there"
        if use == "theirs":
            self._settings.take(group, from_bytes(group, g.data), source)
        self._apply(now)
        return True, None

    def save_due(self, now):
        """True once when the file is to be written."""
        if self._save_at is None or now < self._save_at:
            return False
        self._save_at = None
        return True

    def facts(self, now):
        """For the page: the groups that differ, with the other display's speeds, and the notice of new speeds."""
        facts = {"notice": self._notice if now < self._notice_until else None}
        for group, number in GROUP_NUMBER.items():
            g = self.share.groups[number]
            facts[group] = {"other": settings_share.DEVICE_NAMES[g.their_device],
                            "theirs": from_bytes(group, g.their_data) if g.their_data else None} if g.differs else None
        return facts
