"""Tests for engine_data.py (standard library only; the table check needs PyYAML and is skipped without it):
    python3 -m unittest discover -s tests          (from the EFIS directory)"""
VERSION = "1.0.3"

import os
import struct
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import engine_data as ed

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


def rpm_frame(rpm):
    """0x208 with RPM 1 at this many revolutions a minute (the bench frame's MAP and current kept)"""
    return struct.pack("<HH", round(rpm * ed.RPM_PULSES_PER_REV), 0) + BENCH[0x208][4:]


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
        self.assertAlmostEqual(ed.oil_temp_c(120.0)[0], 77.6, delta=0.2)
        self.assertAlmostEqual(ed.oil_temp_c(36.5)[0], 120.0, delta=0.1)

    def test_open_shorted_and_past_range(self):
        self.assertIsNone(ed.sender_ohms(3908, 1000))
        self.assertIsNone(ed.sender_ohms(0, 1000))
        self.assertEqual(ed.oil_pressure_bar(10.0), (0.0, None))
        self.assertAlmostEqual(ed.oil_pressure_bar(184)[0], 5.0, delta=0.1)
        self.assertIsNone(ed.oil_pressure_bar(184)[1])
        top = ed.OILP_RANGE_BAR[1] + ed.OILP_RANGE_MARGIN_BAR
        self.assertEqual(ed.oil_pressure_bar(210), (top, "hi"))         # two 420 ohm in parallel: past 5 bar, HI
        self.assertEqual(ed.oil_pressure_bar(250), (top, "hi"))
        self.assertEqual(ed.oil_pressure_bar(251), (None, None))        # past the end stop: a bad connection
        self.assertEqual(ed.oil_pressure_bar(None), (None, None))       # open or shorted
        self.assertEqual(ed.oil_temp_c(1000), (40.0, "lo"))             # below 40 C: cold oil, LO
        self.assertEqual(ed.oil_temp_c(23000), (40.0, "lo"))            # about -20 C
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
        self.assertEqual(t["version"], "1.1.3", "the table changed: check the constants in engine_data.py")
        self.assertEqual(t["resistive_input"]["full_scale"], ed.ADC_FULL_SCALE)
        self.assertEqual(t["resistive_input"]["pullup_ohm"]["oil_pressure"], ed.OILP_PULLUP_OHM)
        self.assertEqual(t["resistive_input"]["pullup_ohm"]["oil_temp"], ed.OILT_PULLUP_OHM)
        q = t["oil_pressure"]["quadratic"]
        self.assertEqual((q["a"], q["b"], q["c"]), ed.OILP_QUADRATIC)
        k = t["oil_temp"]["steinhart_hart"]
        self.assertEqual((k["A"], k["B"], k["C"]), ed.OILT_STEINHART_HART)
        self.assertEqual(tuple(t["oil_temp"]["range_degC"]), ed.OILT_RANGE_C)
        self.assertEqual(t["thresholds"]["power_up_inhibit_s"], ed.INHIBIT_S)
        names = {"rpm": "rpm", "oil_pressure": "oil_p", "oil_temp": "oil_t", "volts": "volts", "egt": "egt", "cht": "cht"}
        for name, key in names.items():
            th = t["thresholds"][name]
            self.assertEqual((th["low_alarm"], th["low_caution"], th["high_caution"], th["high_alarm"]),
                             ed.LIMITS[key][:4], name)
        self.assertEqual(t["timeouts"]["rdac_lost"]["seconds"], ed.RDAC_LOST_S)


class TestBenchFrames(unittest.TestCase):
    def test_values(self):
        f = Feed().run(1)
        self.assertTrue(f["rdac"])
        self.assertEqual(f["egt_c"], [15, 15, 14, 15])
        self.assertEqual(f["cht_c"], [15, 14, 15, 15])
        self.assertAlmostEqual(f["oil_t_c"], 76.8, delta=0.2)
        self.assertAlmostEqual(f["oil_p_bar"], 0.54, delta=0.02)       # 7.9 psi
        self.assertAlmostEqual(f["volts"], 11.94, delta=0.01)
        self.assertEqual(f["rpm"], 0)                                  # no stator on the bench
        self.assertFalse(f["running"])
        self.assertIsNone(f["map_inhg"])
        self.assertIsNone(f["amps"])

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
        self.assertEqual(f["worse_count"], 1)
        self.assertFalse(f["data_fault"])

    def test_rpm_from_the_stator(self):
        feed = Feed()
        feed.frames[0x208] = rpm_frame(3200)
        f = feed.run(1)
        self.assertEqual(f["rpm"], 3200)
        self.assertTrue(f["running"])

    def test_stopped_engine_has_no_low_oil_pressure_alarm(self):
        f = Feed().run(11)                                             # RPM 0, 7.9 psi
        self.assertEqual(f["levels"]["oil_p"], ed.NORMAL)
        self.assertEqual(f["running_s"], 0)

    @mock.patch.object(ed, "RPM_PULSES_PER_REV", None)
    def test_running_by_oil_pressure_counts_time(self):
        # with no RPM (dashes), running comes from the oil pressure
        f = Feed().run(5)
        self.assertIsNone(f["rpm"])
        self.assertTrue(f["running"])                                  # 0.54 bar >= 0.35
        self.assertAlmostEqual(f["running_s"], 4.9, delta=0.11)


class TestLevels(unittest.TestCase):
    def test_dead_band(self):
        limits = ed.LIMITS["cht"]
        self.assertEqual(ed.alarm_level(216.5, limits, 0), ed.CAUTION)
        self.assertEqual(ed.alarm_level(215.5, limits, ed.CAUTION), ed.CAUTION)   # inside by less than 2 F
        self.assertEqual(ed.alarm_level(214.8, limits, ed.CAUTION), ed.NORMAL)    # inside by more than 2 F
        self.assertEqual(ed.alarm_level(233, limits, ed.CAUTION), ed.ALARM)       # worse at once
        self.assertEqual(ed.alarm_level(231.5, limits, ed.ALARM), ed.ALARM)
        self.assertEqual(ed.alarm_level(230, limits, ed.ALARM), ed.CAUTION)
        self.assertEqual(ed.alarm_level(None, limits, ed.ALARM), ed.NORMAL)

    def test_no_egt_caution(self):
        self.assertEqual(ed.alarm_level(750, ed.LIMITS["egt"], 0), ed.NORMAL)
        self.assertEqual(ed.alarm_level(761, ed.LIMITS["egt"], 0), ed.ALARM)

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

    def test_cold_oil_is_lo_not_failed(self):
        feed = Feed()
        feed.run(11)
        feed.frames[0x205] = analog(oil_t_raw=ohms_to_raw(4400, ed.OILT_PULLUP_OHM))     # about 0 C
        f = feed.run(3)
        self.assertEqual(f["oil_t_c"], 40.0)
        self.assertEqual(f["off_scale"]["oil_t"], "lo")
        self.assertFalse(f["failed"]["oil_t"])
        self.assertFalse(f["data_fault"])
        self.assertEqual(f["levels"]["oil_t"], 0)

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
