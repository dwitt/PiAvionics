"""Tests for engine_data.py (standard library only; the table check needs PyYAML and is skipped without it):
    python3 -m unittest discover -s tests          (from the EFIS directory)"""
VERSION = "1.0.14"

import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import aircraft_settings
import engine_data as ed

SPEED = aircraft_settings.DEFAULT_ENGINE_SPEED

TABLE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "Protocol", "engine_conversions.yaml")

# Frames captured on the bench bus 2026-12-04 (four 120 ohm in parallel on OIL P, 120 ohm on OIL T, room temperature)
BENCH = {
    0x202: bytes.fromhex("0100010000000100"),
    0x203: bytes.fromhex("0100000001000100"),
    0x205: bytes.fromhex("280173001c0f1c0f"),
    0x207: bytes.fromhex("0e00ad02"),
    0x208: bytes.fromhex("00000000c105440f"),
}


def ohms_to_raw(ohms, pullup):
    return round(ed.ADC_FULL_SCALE * ohms / (ohms + pullup))


def analog(oil_t_raw=0x128, oil_p_raw=428):
    return struct.pack("<HHHH", oil_t_raw, oil_p_raw, 3868, 3868)


def rpm_frame(rpm, raw_2=0):
    """0x208 with RPM 1 at this many revolutions a minute (the bench frame's MAP and current kept)"""
    return struct.pack("<HH", round(rpm * SPEED["pulses_1"]), raw_2) + BENCH[0x208][4:]


def tcs(values):
    return struct.pack("<hhhh", *values)


class Feed:
    """An EngineData started at t = 1000 s, fed the bench frames (or changes to them) every 0.1 s."""
    def __init__(self):
        self.t = 1000.0
        self.engine = ed.EngineData(self.t)
        self.frames = dict(BENCH)

    def run(self, seconds, skip=()):
        facts = None
        for _ in range(int(round(seconds / 0.1))):
            self.t += 0.1
            for can_id, data in self.frames.items():
                if can_id not in skip:
                    self.engine.on_frame(can_id, data, self.t)
            facts = self.engine.evaluate(self.t)
        return facts


class TestConversions(unittest.TestCase):
    def test_bench_120_ohm(self):
        r = ed.sender_ohms(428, ed.OILP_PULLUP_OHM)
        self.assertAlmostEqual(ed.oil_pressure_bar(r)[0], 3.1, delta=0.1)   # the Blaze showed 45 psi
        self.assertAlmostEqual(ed.oil_temp_c(120.0)[0], 77.9, delta=0.2)
        self.assertAlmostEqual(ed.oil_temp_c(36.5)[0], 120.0, delta=0.1)

    def test_open_shorted_and_past_range(self):
        self.assertIsNone(ed.sender_ohms(3908, 1000))
        self.assertIsNone(ed.sender_ohms(0, 1000))
        self.assertEqual(ed.oil_pressure_bar(10.0), (0.0, None))
        self.assertAlmostEqual(ed.oil_pressure_bar(184)[0], 5.0, delta=0.1)
        self.assertIsNone(ed.oil_pressure_bar(184)[1])
        top = 5.3
        self.assertEqual(ed.oil_pressure_bar(210), (top, "hi"))         # two 420 ohm in parallel: past 5 bar, HI
        self.assertEqual(ed.oil_pressure_bar(250), (top, "hi"))
        self.assertEqual(ed.oil_pressure_bar(251), (None, None))        # past the end stop: a bad connection
        self.assertEqual(ed.oil_pressure_bar(None), (None, None))       # open or shorted
        self.assertEqual(ed.oil_temp_c(40000), (-40.0, "lo"))           # below VDO's table
        self.assertEqual(ed.oil_temp_c(10), (160.0, "hi"))              # above 160 C
        self.assertEqual(ed.oil_temp_c(None), (None, None))

    def test_same_as_the_table(self):
        try:
            import yaml
        except ImportError:
            self.skipTest("PyYAML not installed")
        if not os.path.exists(TABLE):
            self.skipTest("Protocol/engine_conversions.yaml not here (the Pi has no Protocol folder)")
        with open(TABLE) as f:
            t = yaml.safe_load(f)
        self.assertEqual(t["version"], "1.1.12", "the table changed: check the constants in engine_data.py")
        self.assertEqual(t["resistive_input"]["full_scale"], ed.ADC_FULL_SCALE)
        self.assertEqual(t["resistive_input"]["pullup_ohm"]["oil_pressure"], ed.OILP_PULLUP_OHM)
        self.assertEqual(t["resistive_input"]["pullup_ohm"]["oil_temp"], ed.OILT_PULLUP_OHM)
        q = t["oil_pressure"]["quadratic"]
        self.assertEqual(((q["a"], q["b"], q["c"]), 5.3), ed.OILP_CURVES["vdo_5"])
        self.assertEqual([tuple(p) for p in t["oil_temp"]["table"]], ed.OILT_CURVES["vdo_150"])
        for name, key in (("vdo_2_bar", "vdo_2"), ("vdo_10_bar", "vdo_10")):
            q = t["oil_pressure"]["other_senders"][name]
            self.assertEqual(((q["a"], q["b"], q["c"]), q["top_bar"]), ed.OILP_CURVES[key])
        self.assertEqual([tuple(p) for p in t["oil_temp"]["other_senders"]["vdo_120_c"]["table"]], ed.OILT_CURVES["vdo_120"])
        self.assertEqual(t["thresholds"]["power_up_inhibit_s"], ed.INHIBIT_S)
        e = aircraft_settings.DEFAULT_ELECTRICAL
        for name in ("volts", "amps", "map"):
            for limit in ("low_alarm", "low_caution", "high_caution", "high_alarm"):
                self.assertEqual(t["thresholds"][name][limit], e.get(f"{name}_{limit}"), name)
        self.assertEqual((t["thresholds"]["alternator"]["caution_below"], t["thresholds"]["alternator"]["rpm_above"]),
                         (e["alternator_below"], e["alternator_rpm"]))
        self.assertEqual((t["manifold_pressure"]["inhg_per_count"], t["manifold_pressure"]["inhg_at_0"], t["manifold_pressure"]["raw_lowest"]),
                         (ed.MAP_INHG_PER_COUNT, ed.MAP_INHG_AT_0, ed.MAP_RAW_LOWEST))
        self.assertEqual((t["current"]["raw_lowest"], t["current"]["raw_open"]), (ed.AMPS_RAW_LOWEST, ed.SENSOR_RAW_OPEN))
        oil = t["thresholds"]["oil_pressure"], aircraft_settings.DEFAULT_OIL_PRESSURE
        for name in ("low_alarm", "low_caution", "high_caution", "high_alarm"):
            self.assertEqual(oil[0][name], oil[1][name], name)
        oil = t["thresholds"]["oil_temp"], aircraft_settings.DEFAULT_OIL_TEMPERATURE
        for name in ("high_caution", "high_alarm", "takeoff_below", "takeoff_rpm", "running_below", "running_minutes"):
            self.assertEqual(oil[0][name], oil[1][name], name)
        for name in ("egt", "cht"):
            for limit in ("high_caution", "high_alarm"):
                self.assertEqual(t["thresholds"][name][limit], aircraft_settings.DEFAULT_CYLINDERS[f"{name}_{limit}"], name)
        self.assertEqual(tuple(t["thermocouples"]["type_j"]["millivolts"]), ed.TYPE_J_MV)
        rpm = t["thresholds"]["rpm"]
        for name in ("low_alarm", "low_caution", "high_caution", "high_alarm"):
            self.assertEqual(rpm[name], SPEED[name], name)
        self.assertEqual(t["rpm"]["pulses_per_rev"], SPEED["pulses_1"])
        self.assertEqual(t["timeouts"]["rdac_lost"]["seconds"], ed.RDAC_LOST_S)


    def test_the_other_vdo_senders(self):
        # VDO's curve tables I and IV end at 184 ohm; table 1 of the temperature senders
        self.assertAlmostEqual(ed.oil_pressure_bar(184, "vdo_2")[0], 2.0, delta=0.03)
        self.assertAlmostEqual(ed.oil_pressure_bar(184, "vdo_10")[0], 10.0, delta=0.12)
        self.assertEqual(ed.oil_pressure_bar(200, "vdo_2")[1], "hi")
        self.assertEqual(ed.oil_pressure_bar(9, "vdo_10"), (0.0, None))
        self.assertEqual(ed.oil_pressure_bar(260, "vdo_2"), (None, None))
        for t, ohms in ((50, 197.29), (70, 97.05), (90, 51.21), (100, 38.47), (120, 22.44), (150, 10.97)):
            self.assertAlmostEqual(ed.oil_temp_c(ohms, "vdo_120")[0], t, delta=0.7)
        self.assertEqual(ed.oil_temp_c(18000, "vdo_120"), (-40.0, "lo"))
        self.assertEqual(ed.oil_temp_c(10, "vdo_120"), (150.0, "hi"))

    def test_vdos_tables_between_the_points(self):
        # the 5 C steps of VDO's tables, which are not in engine_data.py
        for sender, rows in (("vdo_150", [(26284.63, -35), (7721.35, -15), (4284.03, -5), (2473.6, 5), (1486.65, 15), (926.71, 25), (594.9, 35), (392.57, 45), (131.38, 75), (54.01, 105), (20.66, 145)]),
                             ("vdo_120", [(12439.5, -35), (3833.89, -15), (2249.44, -5), (1364.07, 5), (850.09, 15), (543.54, 25), (356.64, 35), (239.56, 45), (82.36, 75), (33.4, 105), (12.26, 145)])):
            for ohms, t in rows:
                self.assertAlmostEqual(ed.oil_temp_c(ohms, sender)[0], t, delta=0.25, msg=(sender, t))

    def test_custom_points(self):
        p, t = aircraft_settings.DEFAULT_OIL_PRESSURE_POINTS, aircraft_settings.DEFAULT_OIL_TEMPERATURE_POINTS
        for ohms in range(12, 183, 5):          # the built-in points are on the VDO curves
            self.assertAlmostEqual(ed.oil_pressure_bar(ohms, "custom", p)[0], ed.oil_pressure_bar(ohms)[0], delta=0.07)
        for ohms in (19, 25, 50, 80, 150, 300, 480):
            self.assertAlmostEqual(ed.oil_temp_c(ohms, "custom", t)[0], ed.oil_temp_c(ohms)[0], delta=0.7)
        self.assertEqual(ed.oil_pressure_bar(5, "custom", p), (0.0, None))
        self.assertEqual(ed.oil_pressure_bar(190, "custom", p), (4.96, "hi"))
        self.assertEqual(ed.oil_temp_c(600, "custom", t), (40.0, "lo"))
        self.assertEqual(ed.oil_temp_c(10, "custom", t), (150.0, "hi"))
        self.assertEqual(ed.oil_pressure_bar(None, "custom", p), (None, None))
        # in any order; the other way round (240 ohm empty to 33 ohm full)
        falling = {"ohms_1": 33, "bar_1": 5, "ohms_2": 240, "bar_2": 0, "ohms_3": 150, "bar_3": 1.5, "ohms_4": 100, "bar_4": 3,
                   "ohms_5": 60, "bar_5": 4}
        self.assertAlmostEqual(ed.oil_pressure_bar(125, "custom", falling)[0], 2.25)
        self.assertEqual(ed.oil_pressure_bar(300, "custom", falling), (0.0, None))
        self.assertEqual(ed.oil_pressure_bar(20, "custom", falling), (5.0, "hi"))
        for bad in (dict(p, bar_3=1.38), dict(p, bar_3=0.5), dict(p, ohms_2=10.6)):      # no curve, no reading
            self.assertEqual(ed.oil_pressure_bar(100, "custom", bad), (None, None))


class TestBenchFrames(unittest.TestCase):
    def test_values(self):
        f = Feed().run(1)
        self.assertTrue(f["rdac"])
        self.assertEqual(f["egt_c"], [15, 15, 14, 15])
        self.assertEqual(f["cht_c"], [15, 14, 15, 15])
        self.assertAlmostEqual(f["oil_t_c"], 77.1, delta=0.2)
        self.assertAlmostEqual(f["oil_p_bar"], 0.54, delta=0.02)       # 7.9 psi
        self.assertAlmostEqual(f["volts"], 11.94, delta=0.01)
        self.assertEqual(f["rpm"], 0)                                  # no stator on the bench
        self.assertFalse(f["running"])
        self.assertAlmostEqual(f["map_inhg"], 29.51, delta=0.01)
        self.assertAlmostEqual(f["map_measured_inhg"], 29.51, delta=0.01)
        self.assertIsNone(f["amps"])                                   # no zero and scale, and no sensor (3908)
        self.assertIsNone(f["amps_raw"])
        self.assertIsNone(f["outside_inhg"])

    def test_no_alarm_for_10_s_then_low_oil_pressure_and_volts(self):
        feed = Feed()
        feed.frames[0x208] = rpm_frame(2500)
        f = feed.run(9.5)
        self.assertTrue(f["inhibit"])
        self.assertEqual(f["alert_level"], 0)
        f = feed.run(1)
        self.assertFalse(f["inhibit"])
        self.assertEqual(f["levels"]["oil_p"], ed.ALARM)               # 7.9 psi, below 10
        self.assertEqual(f["levels"]["volts"], ed.CAUTION)             # 11.94 V, below 12.0
        self.assertEqual(f["alert_level"], ed.ALARM)
        self.assertEqual(f["worse_count"], 0)                          # there at the start: not new
        self.assertFalse(f["data_fault"])

    def test_rpm_from_the_stator(self):
        feed = Feed()
        feed.frames[0x208] = rpm_frame(3200)
        f = feed.run(1)
        self.assertEqual(f["rpm"], 3200)
        self.assertTrue(f["running"])

    def test_the_low_oil_pressure_warning_works_as_a_light(self):
        feed = Feed()
        f = feed.run(11)                                               # stopped, 7.9 psi: on, and known from the start
        self.assertEqual((f["levels"]["oil_p"], f["running_s"]), (ed.ALARM, 0))
        self.assertTrue(f["acked"]["oil_p"] and not f["unacknowledged"])
        limits = feed.engine.oil_p
        feed.engine.oil_p = dict(limits, low_alarm=0.2, low_caution=0.3)
        feed.frames[0x208] = rpm_frame(2500)
        f = feed.run(5)                                                # started, good pressure: out
        self.assertEqual((f["levels"]["oil_p"], f["acked"]["oil_p"], f["unacknowledged"]), (ed.NORMAL, False, False))
        count = f["worse_count"]
        feed.engine.oil_p = limits
        feed.frames[0x208] = rpm_frame(0)
        f = feed.run(5)                                                # stopped: on again, a new alarm
        self.assertEqual((f["levels"]["oil_p"], f["acked"]["oil_p"], f["unacknowledged"]), (ed.ALARM, False, True))
        self.assertEqual(f["worse_count"], count + 1)

    def test_a_new_alarm_beside_one_from_the_start(self):
        feed = Feed()
        feed.run(11)
        feed.engine.speed = dict(SPEED, low_alarm=700)
        f = feed.run(1)
        self.assertEqual((f["acked"]["oil_p"], f["acked"]["rpm"], f["unacknowledged"]), (True, False, True))

    def test_acknowledged_until_it_goes_and_comes_back(self):
        feed = Feed()
        feed.run(11)
        good = feed.engine.speed
        feed.engine.speed = dict(SPEED, low_alarm=700)
        feed.run(1)
        self.assertEqual(feed.engine.acknowledge(0b1000), 0)           # another display's, for the volts: not in alarm here
        self.assertTrue(feed.run(1)["unacknowledged"])
        self.assertEqual(feed.engine.acknowledge(), 0b11)              # RPM, and the oil pressure from the start
        f = feed.run(1)
        self.assertEqual((f["levels"]["rpm"], f["acked"]["rpm"], f["unacknowledged"]), (ed.ALARM, True, False))
        feed.engine.speed = good
        feed.run(1)
        feed.engine.speed = dict(SPEED, low_alarm=700)
        self.assertTrue(feed.run(1)["unacknowledged"])

    def test_rpm_2_and_the_higher_of_the_two(self):
        feed = Feed()
        feed.frames[0x208] = rpm_frame(3200, 20000)
        feed.engine.speed = dict(SPEED, pulses_2=10)
        self.assertEqual(feed.run(1)["rpm"], 3200)
        feed.frames[0x208] = rpm_frame(3200, 51000)                    # 60000 (MGL's example)
        f = feed.run(1)
        self.assertEqual(f["rpm_pulses"], [19200, 60000])
        feed.engine.speed = dict(SPEED, pulses_2=10, show="rpm2")
        self.assertEqual(feed.run(1)["rpm"], 6000)
        feed.engine.speed = dict(SPEED, pulses_2=10, show="highest")
        self.assertEqual(feed.run(1)["rpm"], 6000)
        feed.engine.speed = dict(SPEED, pulses_2=100, show="highest")
        self.assertEqual(feed.run(1)["rpm"], 3200)
        feed.engine.speed = dict(SPEED, show="highest")                # RPM 2 is off
        self.assertEqual(feed.run(1)["rpm"], 3200)
        self.assertEqual(ed.rpm_pulses(49999), 49999)
        self.assertEqual(ed.rpm_pulses(65535), 205350)

    def test_rpm_limits_from_the_settings(self):
        feed = Feed()
        feed.engine.speed = dict(SPEED, low_alarm=700, low_caution=1000, high_caution=3000, high_alarm=3500)
        for rpm, level in ((0, ed.ALARM), (600, ed.ALARM), (900, ed.CAUTION), (2000, ed.NORMAL), (3100, ed.CAUTION),
                           (3600, ed.ALARM), (300, ed.ALARM)):        # (stopped: the low ones count too)
            feed.frames[0x208] = rpm_frame(rpm)
            self.assertEqual(feed.run(11)["levels"]["rpm"], level, rpm)
        feed.engine.speed = dict(SPEED, high_caution=None, high_alarm=None)
        feed.frames[0x208] = rpm_frame(5000)
        self.assertEqual(feed.run(1)["levels"]["rpm"], ed.NORMAL)

    def test_running_by_oil_pressure_counts_time(self):
        # with no RPM (dashes), running comes from the oil pressure
        feed = Feed()
        feed.engine.speed = dict(SPEED, pulses_1=None, pulses_2=None)
        f = feed.run(5)
        self.assertIsNone(f["rpm"])
        self.assertTrue(f["running"])                                  # 0.54 bar >= 0.35
        self.assertAlmostEqual(f["running_s"], 4.9, delta=0.11)


    def test_highest_and_lowest_of_the_flight(self):
        # the lowest without the start and the stop, as the round display (lowestValues())
        e = ed.EngineData(0.0)
        def run(start, end, oil, volts, running=True):
            for i in range(round((end - start) * 10)):
                e._lowest_values({"oil_p": oil, "volts": volts}, running, start + i / 10)
        lows = lambda: (e._extremes["min_oil_p_bar"], e._extremes["min_volts"])
        run(0, 29, 0.5, 11.0)                   # the first 30 s do not count
        run(29, 40, 3.0, 14.0)
        self.assertEqual(lows(), (3.0, 14.0))
        run(40, 41, 2.0, None)
        self.assertEqual(lows(), (3.0, 14.0))   # not yet
        run(41, 47, 3.0, 14.0)
        self.assertEqual(lows(), (2.0, 14.0))
        run(47, 50, 0.4, 12.0)                  # stopping
        run(50, 60, 0.0, 12.0, False)
        run(60, 100, 2.5, 13.0)
        self.assertEqual(lows(), (2.0, 13.0))
        feed = Feed()
        feed.frames[0x208] = rpm_frame(3000)
        f = feed.run(2)
        self.assertAlmostEqual(f["max_rpm"], 3000, delta=10)
        self.assertEqual(f["max_oil_t_c"], f["oil_t_c"])
        feed.engine.reset_extremes()
        feed.frames[0x208] = rpm_frame(1000)
        self.assertAlmostEqual(feed.run(1)["max_rpm"], 1000, delta=10)

    def test_a_short_frame_is_not_read(self):
        feed = Feed()
        feed.frames[0x208] = BENCH[0x208][:6]
        self.assertFalse(feed.run(2)["rdac"])
        self.assertIsNotNone(Feed().run(2)["volts"])                   # (the supply frame has 4 bytes)


class TestLevels(unittest.TestCase):
    def test_dead_band(self):
        limits = (None, None, 216, 232, 2 / 1.8)
        self.assertEqual(ed.alarm_level(216.5, limits, 0), ed.CAUTION)
        self.assertEqual(ed.alarm_level(215.5, limits, ed.CAUTION), ed.CAUTION)   # inside by less than 2 F
        self.assertEqual(ed.alarm_level(214.8, limits, ed.CAUTION), ed.NORMAL)    # inside by more than 2 F
        self.assertEqual(ed.alarm_level(233, limits, ed.CAUTION), ed.ALARM)       # worse at once
        self.assertEqual(ed.alarm_level(231.5, limits, ed.ALARM), ed.ALARM)
        self.assertEqual(ed.alarm_level(230, limits, ed.ALARM), ed.CAUTION)
        self.assertEqual(ed.alarm_level(None, limits, ed.ALARM), ed.NORMAL)

    def test_no_egt_caution(self):
        self.assertEqual(ed.alarm_level(750, (None, None, None, 760, 1), 0), ed.NORMAL)
        self.assertEqual(ed.alarm_level(761, (None, None, None, 760, 1), 0), ed.ALARM)

    def test_hot_cylinder_and_highest(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x203] = tcs([220, 1, 1, 1])                       # CHT 1 = 234 C
        f = feed.run(0.5)
        self.assertEqual(f["levels"]["cht"], [ed.ALARM, 0, 0, 0])
        feed.frames[0x203] = tcs([1, 1, 1, 1])
        f = feed.run(0.5)
        self.assertEqual(f["levels"]["cht"], [0, 0, 0, 0])
        self.assertEqual(f["max_cht_c"][0], 234)


class TestElectrical(unittest.TestCase):
    """The settings of the volts, amps and manifold pressure."""
    def feed(self, rpm=2500, volts=14.0, raw_map=1200, raw_amps=2046, **changes):
        settings = aircraft_settings.defaults()
        settings["electrical"].update(changes)
        self.assertIsNone(aircraft_settings.check_electrical(settings["electrical"]))
        feed = Feed()
        feed.engine.use(settings)
        self.set(feed, rpm, volts, raw_map, raw_amps)
        return feed

    def set(self, feed, rpm=2500, volts=14.0, raw_map=1200, raw_amps=2046):
        feed.frames[0x207] = struct.pack("<hH", 14, round(volts * ed.SUPPLY_COUNTS_PER_VOLT))
        feed.frames[0x208] = struct.pack("<HHHH", round(rpm * SPEED["pulses_1"]), 0, raw_map, raw_amps)

    def test_alternator_not_charging(self):
        feed = self.feed(volts=12.6)
        self.assertEqual(feed.run(11)["levels"]["volts"], ed.CAUTION)
        self.set(feed, rpm=1400, volts=12.6)                           # taxi: not a caution
        self.assertEqual(feed.run(1)["levels"]["volts"], 0)
        self.set(feed, rpm=1490, volts=12.6)                           # inside the dead band, coming from below
        self.assertEqual(feed.run(1)["levels"]["volts"], 0)
        self.set(feed, rpm=1510, volts=12.6)
        self.assertEqual(feed.run(1)["levels"]["volts"], ed.CAUTION)
        self.set(feed, rpm=1490, volts=12.6)                           # and from above
        self.assertEqual(feed.run(1)["levels"]["volts"], ed.CAUTION)
        self.set(feed, volts=10.9)
        self.assertEqual(feed.run(1)["levels"]["volts"], ed.ALARM)
        self.assertEqual(self.feed(volts=12.6, alternator_below=None).run(11)["levels"]["volts"], 0)
        self.assertEqual(self.feed(volts=12.6, volts_correction=0.6).run(11)["levels"]["volts"], 0)

    def test_amps(self):
        sensor = {"amps_zero": 2046, "amps_scale": 15.0}
        self.assertAlmostEqual(self.feed(raw_amps=2446, **sensor).run(1)["amps"], 6.0)
        self.assertAlmostEqual(self.feed(raw_amps=2446, amps_direction="reversed", **sensor).run(1)["amps"], -6.0)
        for only in ({"amps_zero": 2046}, {"amps_scale": 15.0}):
            f = self.feed(raw_amps=2446, **only).run(1)
            self.assertIsNone(f["amps"])
            self.assertEqual(f["amps_raw"], 2446)
        for raw in (0, 199, 3908, 4095):
            f = self.feed(raw_amps=raw, **sensor).run(12)
            self.assertEqual((f["amps"], f["amps_raw"], f["levels"]["amps"]), (None, None, 0), raw)
        limits = {"amps_low_alarm": -10, "amps_low_caution": -5, "amps_high_caution": 15, "amps_high_alarm": 20}
        for amps, level in ((-11, 2), (-6, 1), (0, 0), (16, 1), (21, 2)):
            feed = self.feed(raw_amps=2046 + round(amps / 0.015), **sensor, **limits)
            self.assertEqual(feed.run(11)["levels"]["amps"], level, amps)
            self.set(feed, rpm=0, raw_amps=2046 + round(amps / 0.015))      # stopped: the same
            self.assertEqual(feed.run(5)["levels"]["amps"], level, amps)

    def test_map(self):
        f = self.feed(raw_map=1457, map_correction=0.07, map_high_caution=29, map_high_alarm=35).run(11)
        self.assertAlmostEqual(f["map_inhg"], 29.29, delta=0.01)
        self.assertAlmostEqual(f["map_measured_inhg"], 29.22, delta=0.01)
        self.assertEqual(f["levels"]["map"], ed.CAUTION)
        for raw in (0, 81, 3908):
            f = self.feed(raw_map=raw, map_high_caution=29).run(11)
            self.assertEqual((f["map_inhg"], f["map_measured_inhg"], f["levels"]["map"]), (None, None, 0))

    def test_smoothed_for_the_calibrations(self):
        feed = self.feed(raw_amps=2046)
        feed.run(1)
        self.set(feed, raw_amps=2056)                                  # noise is smoothed
        self.assertTrue(2046 < feed.run(0.1)["amps_raw"] < 2056)
        self.set(feed, raw_amps=2456)                                  # a load switched on is not
        self.assertEqual(feed.run(0.1)["amps_raw"], 2456)

    def test_outside_air(self):
        feed = self.feed()
        feed.run(1)
        self.assertAlmostEqual(feed.engine.evaluate(feed.t, 992.3)["outside_inhg"], 29.30, delta=0.01)


class TestCylinders(unittest.TestCase):
    """The settings of the cylinders: limits, which input each probe is on, one CHT for each head, type J."""
    def run_with(self, **changes):
        settings = aircraft_settings.defaults()
        settings["cylinders"].update(changes)
        self.assertIsNone(aircraft_settings.check_cylinders(settings["cylinders"]))
        self.feed = Feed()
        self.feed.engine.use(settings)
        self.feed.frames[0x202] = tcs([600, 610, 620, 630])            # with the cold junction at 14 C
        self.feed.frames[0x203] = tcs([180, 190, 170, 160])
        return self.feed.run(11)

    def test_probes_on_other_inputs(self):
        f = self.run_with(egt_tc_1=3, egt_tc_3=1, egt_tc_4=8, cht_tc_4=4)
        self.assertEqual(f["egt_c"], [634, 624, 614, 174])
        self.assertEqual(f["cht_c"], [194, 204, 184, 644])
        self.assertEqual(f["levels"]["cht"], [0, 0, 0, ed.ALARM])
        self.assertEqual(f["tc_c"], [614, 624, 634, 644, 194, 204, 184, 174])

    def test_a_probe_that_is_not_fitted_is_not_a_failure(self):
        f = self.run_with(egt_tc_4=None, cht_tc_2=None)
        self.feed.frames[0x202] = tcs([600, 610, 620, 0x7FFF])
        self.feed.frames[0x203] = tcs([180, 0x7FFF, 170, 160])
        f = self.feed.run(2)
        self.assertEqual((f["egt_c"][3], f["cht_c"][1]), (None, None))
        self.assertEqual((f["egt_off"], f["cht_off"]), ([False, False, False, True], [False, True, False, False]))
        self.assertFalse(any(f["failed"]["egt"] + f["failed"]["cht"]))
        self.assertFalse(f["data_fault"])

    def test_one_cht_probe_on_each_head(self):
        f = self.run_with(cht_probes="one_per_head", cht_tc_2=7, cht_tc_3=6)
        self.assertTrue(f["cht_heads"])
        self.assertEqual(f["cht_c"], [194, 184, None, None])
        self.feed.frames[0x203] = tcs([180, 0x7FFF, 210, 0x7FFF])      # the open inputs have no probe
        f = self.feed.run(2)
        self.assertEqual(f["levels"]["cht"], [0, ed.CAUTION, 0, 0])
        self.assertFalse(any(f["failed"]["cht"]))
        self.assertEqual(f["max_cht_c"][1], 224)

    def test_limits_are_used_and_can_be_off(self):
        f = self.run_with(egt_high_caution=620, egt_high_alarm=640, cht_high_caution=None, cht_high_alarm=None)
        self.assertEqual(f["levels"]["egt"], [0, ed.CAUTION, ed.CAUTION, ed.ALARM])
        self.feed.frames[0x203] = tcs([500, 190, 170, 160])
        self.assertEqual(self.feed.run(1)["levels"]["cht"], [0, 0, 0, 0])

    def test_other_probes_start_the_highest_again(self):
        self.run_with()
        settings = aircraft_settings.defaults()
        self.feed.frames[0x202] = tcs([1, 1, 1, 1])
        settings["cylinders"]["cht_high_caution"] = 200
        self.feed.engine.use(settings)
        self.assertEqual(self.feed.run(0.5)["max_egt_c"][0], 614)      # a limit does not
        settings["cylinders"].update(egt_tc_1=2, egt_tc_2=1)
        self.feed.engine.use(settings)
        self.assertEqual(self.feed.run(0.5)["max_egt_c"][0], 15)

    def test_type_j(self):
        # NIST's type J table: 10.779 mV at 200 C, 1.019 mV at 20 C; the RDAC sends 24.9 mV as 600
        raw = round((10.779 - 1.019) * 600 / 24.9)
        self.assertAlmostEqual(ed.thermocouple_c(raw, 20, "J"), 200, delta=3)
        self.assertAlmostEqual(ed.thermocouple_c(raw, 20), 255, delta=1)       # taken for type K it reads high
        self.assertAlmostEqual(ed.thermocouple_c(0, 14, "J"), 14, delta=0.01)
        self.assertIsNone(ed.thermocouple_c(0x7FFF, 20, "J"))
        self.assertIsNone(ed.thermocouple_c(-100, 20, "J"))
        self.assertIsNone(ed.thermocouple_c(raw, None, "J"))
        f = self.run_with(cht_type="J")
        self.assertEqual(f["egt_c"][0], 614)                           # the EGTs stay type K
        self.assertAlmostEqual(f["cht_c"][0], ed.thermocouple_c(180, 14, "J"))
        self.assertEqual(f["cht_c"], f["tc_j_c"][4:])


class TestFailures(unittest.TestCase):
    def test_open_oil_temp_sender(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x205] = analog(oil_t_raw=3908)
        f = feed.run(0.5)
        self.assertIsNone(f["oil_t_c"])
        self.assertTrue(f["failed"]["oil_t"])                          # the red X at once
        self.assertFalse(f["data_fault"])                              # the ENGINE annunciation after 1 s
        count = f["worse_count"]
        f = feed.run(1)
        self.assertTrue(f["data_fault"])
        self.assertEqual(f["worse_count"], count + 1)
        feed.frames[0x205] = analog()
        f = feed.run(5)
        self.assertFalse(f["failed"]["oil_t"])
        self.assertTrue(f["data_fault"])                               # good again only after 10 s
        f = feed.run(6)
        self.assertFalse(f["data_fault"])

    def test_cold_oil_reads_and_lo_is_not_failed(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x205] = analog(oil_t_raw=ohms_to_raw(3240, ed.OILT_PULLUP_OHM))     # 0 C
        f = feed.run(3)
        self.assertAlmostEqual(f["oil_t_c"], 0, delta=0.1)
        self.assertIsNone(f["off_scale"]["oil_t"])
        feed.frames[0x205] = analog(oil_t_raw=ohms_to_raw(60000, ed.OILT_PULLUP_OHM))    # below -40 C
        f = feed.run(3)
        self.assertEqual(f["oil_t_c"], -40.0)
        self.assertEqual(f["off_scale"]["oil_t"], "lo")
        self.assertFalse(f["failed"]["oil_t"])
        self.assertFalse(f["data_fault"])
        self.assertEqual(f["levels"]["oil_t"], 0)

    def oil_feed(self, celsius, rpm):
        """The feed with the oil at a temperature (its resistance found by halving) and an RPM"""
        self.feed.frames[0x208] = rpm_frame(rpm)
        low, high = 15.0, 5000.0
        for _ in range(50):
            mid = (low + high) / 2
            low, high = (mid, high) if ed.oil_temp_c(mid)[0] > celsius else (low, mid)
        self.feed.frames[0x205] = analog(oil_t_raw=ohms_to_raw(mid, ed.OILT_PULLUP_OHM), oil_p_raw=1500)

    def oil_level(self, celsius, rpm, seconds=1):
        self.oil_feed(celsius, rpm)
        return self.feed.run(seconds)["levels"]["oil_t"]

    def test_cold_oil_for_take_off(self):
        self.feed = Feed()
        self.oil_feed(20, 1500)
        self.feed.run(11)
        self.assertEqual(self.oil_level(20, 2500), ed.NORMAL)          # cold, at the RPM and not above it
        self.assertEqual(self.oil_level(20, 2550), ed.CAUTION)
        self.assertEqual(self.oil_level(20, 2490), ed.CAUTION)         # inside the dead band
        self.assertEqual(self.oil_level(20, 2450), ed.NORMAL)
        self.assertEqual(self.oil_level(45, 3200), ed.NORMAL)
        self.feed.engine.oil_t = dict(self.feed.engine.oil_t, takeoff_below=None)
        self.assertEqual(self.oil_level(20, 3200), ed.NORMAL)

    def test_cold_oil_once_the_engine_has_run_a_while(self):
        self.feed = Feed()
        self.assertEqual(self.oil_level(60, 2000, 590), ed.NORMAL)
        self.assertEqual(self.oil_level(60, 2000, 20), ed.CAUTION)
        self.assertEqual(self.oil_level(71.5, 2000), ed.CAUTION)       # inside the dead band
        self.assertEqual(self.oil_level(73, 2000), ed.NORMAL)
        self.feed.run(3, skip=ed.RDAC_IDS)                             # the RDAC lost: the time goes on
        self.assertEqual(self.oil_level(60, 2000, 2), ed.CAUTION)
        self.assertEqual(self.oil_level(60, 0, 2), ed.NORMAL)          # stopped: the time starts again
        self.assertEqual(self.oil_level(60, 2000, 300), ed.NORMAL)

    def test_oil_settings_are_used(self):
        self.feed = Feed()
        self.assertEqual(self.oil_level(100, 2000, 11), ed.NORMAL)
        self.feed.engine.oil_t = dict(self.feed.engine.oil_t, high_caution=90, high_alarm=99)
        self.assertEqual(self.oil_level(100, 2000), ed.ALARM)
        self.feed.engine.oil_t = dict(self.feed.engine.oil_t, high_caution=None, high_alarm=None)
        self.assertEqual(self.oil_level(100, 2000), ed.NORMAL)
        p = self.feed.run(1)["oil_p_bar"]
        self.assertAlmostEqual(self.feed.run(1)["oil_ohms"]["oil_p"], ed.sender_ohms(1500, ed.OILP_PULLUP_OHM) or 0, delta=1)
        if p is not None:
            self.fail("1500 counts should be past the pressure sender's end stop")
        self.feed.frames[0x205] = analog(oil_p_raw=ohms_to_raw(150, ed.OILP_PULLUP_OHM))
        self.assertEqual(self.feed.run(1)["levels"]["oil_p"], ed.NORMAL)
        self.feed.engine.oil_p = dict(self.feed.engine.oil_p, high_caution=3, high_alarm=6)
        self.assertEqual(self.feed.run(1)["levels"]["oil_p"], ed.CAUTION)
        self.feed.engine.oil_p = dict(self.feed.engine.oil_p, low_alarm=5)
        self.feed.engine.oil_p.update(low_caution=None, high_caution=None)
        self.assertEqual(self.feed.run(1)["levels"]["oil_p"], ed.ALARM)
        self.feed.engine.oil_p = dict(self.feed.engine.oil_p, sender="vdo_10")
        self.assertAlmostEqual(self.feed.run(1)["oil_p_bar"], 7.6, delta=0.2)

    def test_engine_hours_have_an_rpm_of_their_own(self):
        self.feed = Feed()
        times = self.feed.engine.times
        self.oil_feed(90, 0)
        self.feed.run(20)
        self.assertEqual((times.seconds, times.flight_ms), (0, 0))
        self.oil_feed(90, 700)
        self.feed.run(100)
        self.assertAlmostEqual(times.seconds, 100, delta=1)
        self.assertAlmostEqual(times.flight_ms, 100000, delta=1000)
        self.feed.engine.timing = {"count_above": 1000, "oil_change_every": 5}
        f = self.feed.run(100)
        self.assertAlmostEqual(times.seconds, 100, delta=1)            # below 1000 RPM: no engine hours, but flight time
        self.assertAlmostEqual(f["running_s"], 200, delta=1)
        self.assertAlmostEqual(f["oil_change_in"], 5 - f["hours"], delta=0.02)
        self.oil_feed(90, 0)
        self.feed.engine.timing["count_above"] = 0
        self.feed.run(20)
        self.assertAlmostEqual(times.seconds, 100, delta=1)            # from 0 RPM: still not with the engine stopped

    def test_fuel(self):
        feed = Feed()
        engine = feed.engine
        f = feed.run(2)
        self.assertEqual((f["fuel_gal"], f["fuel_gph"], f["fuel_numbers"]), (None, None, [None, None]))
        feed.frames[0x206] = struct.pack("<HHHH", 3908, 3908, 3908, 1700)
        feed.frames[0x201] = struct.pack("<HHHH", 278, 0, 0, 0)
        engine.fuel = {"level_input": 2, "tank": 16, "number_empty": None, "number_full": 3100, "flow_pulses": None}
        f = feed.run(2)
        self.assertEqual((f["fuel_gal"], f["fuel_gph"], f["fuel_numbers"]), (None, None, [None, 1700]))
        engine.fuel.update(number_empty=300, flow_pulses=68000)
        f = feed.run(1)
        self.assertAlmostEqual(f["fuel_gal"], 8.0)
        self.assertAlmostEqual(f["fuel_gph"], 278 * 900 / 68000)
        engine.fuel.update(number_empty=3100, number_full=300)         # a sender that goes the other way
        self.assertAlmostEqual(feed.run(1)["fuel_gal"], 8.0)
        engine.fuel["level_input"] = 1                                 # nothing there
        self.assertIsNone(feed.run(1)["fuel_gal"])
        engine.fuel["level_input"] = 2
        feed.frames[0x206] = struct.pack("<HHHH", 3908, 3908, 3908, 3800)
        self.assertEqual(feed.run(1)["fuel_gal"], 0)                   # past the ends
        self.assertIsNotNone(feed.run(8, skip=(0x201,))["fuel_gph"])   # it comes every 4 s
        self.assertIsNone(feed.run(2, skip=(0x201,))["fuel_gph"])
        self.assertIsNone(feed.run(3, skip=ed.RDAC_IDS)["fuel_gal"])

    def test_hot_oil_is_hi_and_an_alarm(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x205] = analog(oil_t_raw=ohms_to_raw(10, ed.OILT_PULLUP_OHM))
        f = feed.run(1)
        self.assertEqual(f["off_scale"]["oil_t"], "hi")
        self.assertFalse(f["failed"]["oil_t"])
        self.assertEqual(f["levels"]["oil_t"], 2)

    def test_high_oil_pressure_is_hi_without_an_alarm(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x205] = analog(oil_p_raw=ohms_to_raw(210, ed.OILP_PULLUP_OHM))
        f = feed.run(3)
        self.assertEqual(f["off_scale"]["oil_p"], "hi")
        self.assertFalse(f["failed"]["oil_p"])
        self.assertFalse(f["data_fault"])
        self.assertEqual(f["levels"]["oil_p"], 0)

    def test_oil_pressure_past_the_end_stop_is_failed(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x205] = analog(oil_p_raw=ohms_to_raw(400, ed.OILP_PULLUP_OHM))
        f = feed.run(2)
        self.assertIsNone(f["oil_p_bar"])
        self.assertTrue(f["failed"]["oil_p"])
        self.assertTrue(f["data_fault"])

    def test_open_thermocouple(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x202] = tcs([1, 1, 1, 0x7FFF])
        f = feed.run(2)
        self.assertEqual(f["failed"]["egt"], [False, False, False, True])
        self.assertIsNone(f["egt_c"][3])
        self.assertTrue(f["data_fault"])

    def test_rdac_lost(self):
        feed = Feed()
        feed.run(12)
        f = feed.run(1.2, skip=ed.RDAC_IDS)
        self.assertFalse(f["rdac"])
        self.assertIsNone(f["volts"])
        self.assertEqual(f["egt_c"], [None] * 4)
        self.assertEqual(f["alert_level"], 0)
        self.assertFalse(f["failed"]["oil_t"])                         # no X: the whole page shows no data
        self.assertTrue(f["data_fault"])

    def test_cold_junction_lost_loses_the_thermocouples(self):
        feed = Feed()
        feed.run(12)
        f = feed.run(2, skip=(0x207,))
        self.assertTrue(f["rdac"])
        self.assertEqual(f["cht_c"], [None] * 4)
        self.assertIsNone(f["volts"])


if __name__ == "__main__":
    unittest.main()
