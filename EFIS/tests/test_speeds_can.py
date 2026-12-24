"""Tests for speeds_can.py (standard library only; run anywhere):
    python3 -m unittest tests.test_speeds_can       (from the EFIS directory)
VERSION 1.1.3
"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import aircraft_settings       # noqa: E402
import settings_share as ss    # noqa: E402
import speeds_can as sc        # noqa: E402

LIMITS = {"vso": 35, "vs1": 40, "vfe": 87, "vno": 108, "vne": 171}
VS = {"vr": 52, "vx": 70, "vy": 74, "vg": 61}
SETTINGS = {"airspeed": LIMITS, "vspeeds": VS, "attitude": {"pitch_offset": 0.0}}
BOTH = {"airspeed", "vspeeds", "attitude"}


class TestPacking(unittest.TestCase):

    def test_pack_and_unpack(self):
        self.assertEqual(sc.pack("airspeed", LIMITS), bytes([35, 40, 87, 108, 171, 0, 0, 0]))
        self.assertEqual(sc.pack("vspeeds", VS), bytes([52, 70, 74, 61, 0, 0, 0, 0]))
        self.assertEqual(sc.unpack("airspeed", sc.pack("airspeed", LIMITS)), LIMITS)
        self.assertEqual(sc.unpack("vspeeds", bytes([52, 70, 74, 61])), VS)
        self.assertIsNone(sc.unpack("airspeed", bytes([1, 2, 3])))

    def test_pack_rounds_and_refuses_what_does_not_fit(self):
        self.assertEqual(sc.pack("vspeeds", dict(VS, vr=52.4))[0], 52)
        with self.assertRaises(ValueError):
            sc.pack("vspeeds", dict(VS, vr=256))
        with self.assertRaises(ValueError):
            sc.pack("vspeeds", dict(VS, vr=0))

    def test_engine_speed(self):
        d = aircraft_settings.DEFAULT_ENGINE_SPEED
        data = bytes([12, 0, 0, 0, 0, 255, 255, 16, 76, 80, 0, 88])     # the round display's built-in ones
        self.assertEqual(sc.pack_engine_speed(d), data)
        self.assertEqual(sc.unpack_engine_speed(data), d)
        other = dict(d, pulses_1=0.5, pulses_2=132.5, show="highest", low_alarm=50, low_caution=600, green_from=None,
                     high_caution=None, high_alarm=6000, gauge_bottom=500, gauge_top=6000)
        self.assertIsNone(aircraft_settings.check_engine_speed(other))
        self.assertEqual(sc.from_bytes("engine_speed", sc.to_bytes("engine_speed", other)), other)
        bad = bytearray(data)
        bad[4] = 9
        self.assertIsNotNone(aircraft_settings.check_engine_speed(sc.unpack_engine_speed(bad)))

    def test_oil(self):
        g = aircraft_settings.GROUPS
        built_in = {        # the round display's (EngineSettings.ino)
            "oil_pressure": "4500 8a00 ff7f ff7f 0000 2802 01",
            "oil_temperature": "dc00 e700 3500 8e00 4c00 fd00 32 0a 01",
            "oil_pressure_points": "6a00 0000 5b02 8a00 3d04 1401 1106 9e01 2107 f001",
            "oil_temperature_points": "cf12 5000 a408 7800 6104 a000 6d01 f000 ba00 2c01",
            "cylinders": "ff7f f005 af01 d001 01020304 01 05060708 00 0a11",
            "electrical": "6e78949b 00 821e 80808080 0000 0000 00 ffff 0a20 0000",
            "times": "0a 19", "units": "00 00 00", "fuel": "00 a000 ffff ffff 0000", "clock": "00 00"}
        for group, data in built_in.items():
            values, check = g[group]
            self.assertIsNone(check(values), group)
            self.assertEqual(sc.to_bytes(group, values).hex(), data.replace(" ", ""), group)
            self.assertEqual(sc.from_bytes(group, bytes.fromhex(data)), values, group)
            self.assertEqual(len(sc.to_bytes(group, values)), sc.GROUP_LENGTH[group])
        other = dict(g["oil_temperature"][0], takeoff_below=-18, running_below=None, gauge_bottom=-17.5, sender="custom")
        self.assertEqual(sc.from_bytes("oil_temperature", sc.to_bytes("oil_temperature", other)), other)
        points = dict(g["oil_temperature_points"][0], ohms_1=5000, c_1=-18)
        self.assertEqual(sc.from_bytes("oil_temperature_points", sc.to_bytes("oil_temperature_points", points)), points)
        electrical = dict(g["electrical"][0], volts_low_alarm=None, volts_correction=-0.3, alternator_below=None, amps_low_alarm=-50,
                          amps_low_caution=-1, amps_high_alarm=0, amps_zero=2046, amps_scale=15.62, amps_direction="reversed",
                          map_high_caution=29.5, map_high_alarm=70, map_gauge_bottom=0, map_correction=-1.5)
        self.assertIsNone(aircraft_settings.check_electrical(electrical))
        self.assertEqual(sc.from_bytes("electrical", sc.to_bytes("electrical", electrical)), electrical)
        bad = bytearray(sc.to_bytes("electrical", electrical))
        bad[15] = 2
        self.assertIsNotNone(aircraft_settings.check_electrical(sc.from_bytes("electrical", bytes(bad))))
        bad = bytearray(sc.to_bytes("oil_pressure", g["oil_pressure"][0]))
        bad[12] = 7
        self.assertIsNotNone(aircraft_settings.check_oil_pressure(sc.from_bytes("oil_pressure", bytes(bad))))
        for byte in (8, 12, 13, 17):                         # an input, a choice that does not exist is not "off"
            bad = bytearray(sc.to_bytes("cylinders", g["cylinders"][0]))
            bad[byte] = 9
            self.assertIsNotNone(aircraft_settings.check_cylinders(sc.from_bytes("cylinders", bytes(bad))), byte)

    def test_times_units_fuel_clock(self):
        for group, data, values in (
                ("times", "10 1e", {"count_above": 800, "oil_change_every": 30}),
                ("units", "01 01 01", {"temperature": "F", "oil_pressure": "bar", "manifold_pressure": "hPa"}),
                ("fuel", "02 a300 2f0f 0000 901a", {"level_input": 2, "tank": 16.3, "number_empty": 3887, "number_full": 0, "flow_pulses": 68000}),
                ("clock", "f9 01", {"utc_offset": -3.5, "daylight_saving": "on"}),
                ("clock", "1c 00", {"utc_offset": 14, "daylight_saving": "off"})):
            self.assertEqual(sc.to_bytes(group, values).hex(), data.replace(" ", ""), group)
            self.assertEqual(sc.from_bytes(group, bytes.fromhex(data)), values, group)
        for group, data in (("units", "02 00 00"), ("fuel", "03 a000 ffff ffff 0000"), ("clock", "00 02"), ("clock", "e7 00")):
            self.assertIsNotNone(aircraft_settings.GROUPS[group][1](sc.from_bytes(group, bytes.fromhex(data))), data)

    def test_request(self):
        self.assertEqual(sc.pack_request(["airspeed"]), bytes([1, 0, 0, 0, 0, 0, 0, 0]))
        self.assertEqual(sc.pack_request(["airspeed", "vspeeds"])[0], 3)

    def test_parse_answer(self):
        self.assertEqual(sc.parse_answer(0x467, bytes([52, 70, 74, 61, 0, 0, 0, 0])), ("vspeeds", VS, "backup display"))
        self.assertEqual(sc.parse_answer(0x466, sc.pack("airspeed", LIMITS)), ("airspeed", LIMITS, "backup display"))
        self.assertIsNone(sc.parse_answer(0x460, sc.pack("airspeed", LIMITS)))       # the EFIS's own message
        self.assertIsNone(sc.parse_answer(0x464, bytes([1])))


class TestSharer(unittest.TestCase):

    def test_sends_both_at_start_then_every_period(self):
        sharer = sc.SpeedsSharer()
        frames = sharer.frames(SETTINGS, BOTH, 100.0)
        self.assertEqual([i for i, _ in frames], [0x460, 0x461])
        self.assertEqual(sharer.frames(SETTINGS, BOTH, 105.0), [])
        self.assertEqual(len(sharer.frames(SETTINGS, BOTH, 110.0)), 2)

    def test_a_change_sends_both_at_once(self):
        sharer = sc.SpeedsSharer()
        sharer.frames(SETTINGS, BOTH, 100.0)
        changed = dict(SETTINGS, vspeeds=dict(VS, vy=75))
        frames = sharer.frames(changed, BOTH, 101.0)
        self.assertEqual(frames, [(0x460, sc.pack("airspeed", LIMITS)), (0x461, sc.pack("vspeeds", dict(VS, vy=75)))])
        self.assertEqual(sharer.frames(changed, BOTH, 105.0), [])     # the period starts again

    def test_defaults_are_never_sent_and_missing_groups_are_asked_for(self):
        sharer = sc.SpeedsSharer()
        self.assertEqual(sharer.frames(SETTINGS, set(), 100.0), [(0x462, bytes([3, 0, 0, 0, 0, 0, 0, 0]))])
        self.assertEqual(sharer.frames(SETTINGS, set(), 103.0), [])
        self.assertEqual(len(sharer.frames(SETTINGS, set(), 105.0)), 1)
        frames = sharer.frames(SETTINGS, {"airspeed"}, 106.0)         # the limits came back: sent, V-speeds wanted
        self.assertEqual([i for i, _ in frames], [0x460])
        frames = sharer.frames(SETTINGS, {"airspeed"}, 110.0)
        self.assertEqual(frames, [(0x462, bytes([2, 0, 0, 0, 0, 0, 0, 0]))])
        frames = sharer.frames(SETTINGS, BOTH, 111.0)
        self.assertEqual([i for i, _ in frames], [0x460, 0x461])

    def test_a_speed_that_does_not_fit_is_not_sent(self):
        sharer = sc.SpeedsSharer()
        frames = sharer.frames(dict(SETTINGS, vspeeds=dict(VS, vg=255.7)), BOTH, 100.0)
        self.assertEqual([i for i, _ in frames], [0x460])


class TestSpeedsShare(unittest.TestCase):
    """The Pi's file, its page and the bus, against a round display (settings_share.py stands in for it)."""

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "aircraft_settings.json")
        self.now, self.on, self.writes = 100.0, True, 0
        self.round = ss.SettingsShare(ss.ROUND, lambda i, b: self.on and self.share.heard(i, b, self.now))
        for number, length in ((6, 5), (7, 4), (1, 12)):
            self.round.add(number, length, lambda d, number=number: number == 1 or all(d))

    def tearDown(self):
        self.dir.cleanup()

    def start(self, saved=None):
        if saved is not None:
            with open(self.path, "w") as f:
                json.dump(saved, f)
        self.settings = aircraft_settings.AircraftSettings(self.path, log=lambda text: None)
        self.share = sc.SpeedsShare(self.settings, lambda i, b: self.on and self.round.heard(i, b, int(self.now * 1000)),
                                    {"airspeed": aircraft_settings.check_airspeed, "vspeeds": aircraft_settings.check_vspeeds,
                                     "engine_speed": aircraft_settings.check_engine_speed})

    def run_for(self, seconds):
        for _ in range(round(seconds * 10)):
            self.now += 0.1
            self.settings.reload_if_changed()
            self.share.service(self.now)
            self.round.service(int(self.now * 1000))
            if self.share.save_due(self.now):
                self.writes += 1
                self.assertEqual(self.settings.save(), (True, None))

    SAVED = {"airspeed": {"vso": 35, "vs1": 40, "vfe": 87, "vno": 108, "vne": 171}, "vspeeds": dict(VS)}

    def test_the_first_time_the_round_display_gets_the_pis(self):
        self.start(self.SAVED)
        self.run_for(6)
        self.assertEqual((self.round.groups[6].data, self.round.groups[7].data),
                         (bytes([35, 40, 87, 108, 171]), bytes([52, 70, 74, 61])))
        self.assertEqual(self.writes, 0)

    def test_changed_on_the_round_display(self):
        self.start(self.SAVED)
        self.run_for(6)
        self.round.edit(6, bytes([35, 40, 87, 112, 171]))
        self.run_for(0.5)
        self.assertEqual(self.settings.settings["airspeed"]["vno"], 112)
        self.assertEqual(self.share.facts(self.now)["notice"]["from"], "ROUND DISPLAY 1")
        self.run_for(10)
        self.assertIsNone(self.share.facts(self.now)["notice"])
        self.assertLessEqual(self.writes, 2)
        self.start()                            # after a restart, from the file
        self.assertEqual(self.settings.settings["airspeed"]["vno"], 112)
        self.run_for(6)
        self.assertEqual(self.share.share.groups[6].version, self.round.groups[6].version)
        self.assertIsNone(self.share.facts(self.now)["airspeed"])

    def test_changed_on_the_page_and_in_the_file(self):
        self.start(self.SAVED)
        self.run_for(6)
        self.assertEqual(self.settings.change("vspeeds", dict(VS, vy=76)), (True, None))
        self.run_for(1)
        self.assertEqual(self.round.groups[7].data, bytes([52, 70, 76, 61]))
        self.run_for(6)
        with open(self.path) as f:
            saved = json.load(f)
        saved["airspeed"]["vne"] = 165
        self.start(saved)                       # edited while the server was not running
        self.run_for(6)
        self.assertEqual(self.round.groups[6].data[4], 165)
        self.assertEqual(self.round.groups[7].data, bytes([52, 70, 76, 61]))

    def test_engine_speed_both_ways(self):
        self.start(self.SAVED)
        self.run_for(6)
        self.assertFalse(self.round.groups[1].has)          # the built-in settings are never sent
        d = aircraft_settings.DEFAULT_ENGINE_SPEED
        self.assertEqual(self.settings.change("engine_speed", dict(d, high_caution=3700)), (True, None))
        self.run_for(1)
        self.assertEqual(self.round.groups[1].data, sc.pack_engine_speed(dict(d, high_caution=3700)))
        self.round.edit(1, sc.pack_engine_speed(dict(d, pulses_2=100, show="highest", low_caution=700)))
        self.run_for(1)
        self.assertEqual(self.settings.settings["engine_speed"], dict(d, pulses_2=100, show="highest", low_caution=700))
        self.assertEqual(self.share.facts(self.now)["notice"]["group"], "engine_speed")
        self.run_for(6)
        self.start()                                        # after a restart, from the file
        self.assertEqual(self.settings.settings["engine_speed"]["pulses_2"], 100)
        self.run_for(6)
        self.assertEqual(self.share.share.groups[1].version, self.round.groups[1].version)

    def test_changed_on_both_while_apart(self):
        for use, vno in (("this", 105), ("theirs", 112)):
            self.start(self.SAVED)
            self.round.groups[6].has = False
            self.round.groups[6].version = self.round.groups[6].base = 0
            self.run_for(6)
            self.on = False
            self.settings.change("airspeed", dict(self.SAVED["airspeed"], vno=105))
            self.round.edit(6, bytes([35, 40, 87, 112, 171]))
            self.run_for(6)
            self.assertFalse(self.share.choose("airspeed", use, self.now)[0])
            self.on = True
            self.run_for(6)
            facts = self.share.facts(self.now)["airspeed"]
            self.assertEqual((facts["other"], facts["theirs"]["vno"]), ("ROUND DISPLAY 1", 112))
            self.assertEqual(self.share.choose("airspeed", use, self.now), (True, None))
            self.run_for(6)
            self.assertEqual((self.settings.settings["airspeed"]["vno"], self.round.groups[6].data[3]), (vno, vno))
            self.assertIsNone(self.share.facts(self.now)["airspeed"])

    def test_no_file_takes_the_round_displays_and_never_sends_the_defaults(self):
        self.start()
        self.run_for(6)
        self.assertFalse(self.round.groups[6].has)
        self.round.edit(6, bytes([36, 41, 88, 109, 172]))
        self.run_for(6)
        self.assertEqual(self.settings.settings["airspeed"]["vso"], 36)
        self.assertIn("airspeed", self.settings.saved_groups)
        self.assertNotIn("vspeeds", self.settings.saved_groups)
        self.assertFalse(self.round.groups[7].has)


if __name__ == "__main__":
    unittest.main()
