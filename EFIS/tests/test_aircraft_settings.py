"""Tests for aircraft_settings.py (standard library only; run anywhere):
    python3 -m unittest tests.test_aircraft_settings       (from the EFIS directory)
or  python3 -m unittest discover -s tests
VERSION 1.0.10
"""
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import aircraft_settings as ac        # noqa: E402

GOOD = {"vso": 35, "vs1": 40, "vfe": 87, "vno": 108, "vne": 171}
VS = {"vr": 52, "vx": 70, "vy": 74, "vg": 61}
ATT = {"pitch_offset": 0.0}


class TestAircraftSettings(unittest.TestCase):

    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.path = os.path.join(self.dir, "aircraft_settings.json")
        self.lines = []

    def write(self, content):
        with open(self.path, "w") as f:
            f.write(content if isinstance(content, str) else json.dumps(content))

    def test_defaults_without_a_file(self):
        settings, note = ac.load(self.path)
        self.assertEqual(settings["airspeed"], ac.DEFAULT_AIRSPEED)
        self.assertEqual(settings["vspeeds"], ac.DEFAULT_VSPEEDS)
        self.assertIn("no settings file", note)

    def test_good_file(self):
        self.write({"airspeed": dict(GOOD, vne=170)})
        settings, note = ac.load(self.path)
        self.assertEqual(settings["airspeed"]["vne"], 170)
        self.assertEqual(settings["vspeeds"], ac.DEFAULT_VSPEEDS)    # a file saved before the V-speeds
        self.assertIn("vspeeds defaults (not in", note)
        self.write({"airspeed": GOOD, "vspeeds": dict(VS, vy=75), "attitude": ATT,
                    **{group: ac.GROUPS[group][0] for group in ac.GROUPS if group not in ("airspeed", "vspeeds", "attitude")}})
        settings, note = ac.load(self.path)
        self.assertEqual(settings["vspeeds"]["vy"], 75)
        self.assertEqual(note, "from aircraft_settings.json")

    def test_a_bad_group_does_not_spoil_the_other(self):
        self.write({"airspeed": dict(GOOD, vne=170), "vspeeds": dict(VS, vg=0)})
        settings, note = ac.load(self.path)
        self.assertEqual(settings["airspeed"]["vne"], 170)
        self.assertEqual(settings["vspeeds"], ac.DEFAULT_VSPEEDS)
        self.assertIn("vspeeds defaults", note)
        self.assertIn("vg 0 is outside", note)

    def test_bad_files_use_the_defaults(self):
        for content, why in [("{not json", "could not be read"),
                             ({"airspeed": dict(GOOD, vfe="87")}, "vfe is missing or not a number"),
                             ({"airspeed": dict(GOOD, vne=None)}, "vne is missing"),
                             ({"airspeed": dict(GOOD, vno=180)}, "in order"),
                             ({"airspeed": dict(GOOD, vfe=30)}, "vfe must be above vso"),
                             ({"airspeed": dict(GOOD, vso=0)}, "outside"),
                             ({"airspeed": dict(GOOD, vs1=True)}, "not a number"),
                             ([1, 2], "not a set of settings")]:
            self.write(content)
            settings, note = ac.load(self.path)
            self.assertEqual(settings["airspeed"], ac.DEFAULT_AIRSPEED, content)
            self.assertIn(why, note, content)

    def test_a_missing_or_damaged_file_uses_the_backup(self):
        ac.save({"airspeed": dict(GOOD, vne=170)}, self.path)
        ac.save({"airspeed": GOOD}, self.path, {"airspeed": {"version": 3, "base": 2, "checksum": 1}})
        ac.save({"airspeed": GOOD}, self.path, {"airspeed": {"version": 4, "base": 2, "checksum": 1}})
        for damage in (lambda: os.remove(self.path), lambda: self.write("{half"), lambda: self.write([1])):
            damage()
            settings, note, groups = ac.load_with_groups(self.path)
            self.assertEqual((settings["airspeed"], groups), (GOOD, {"airspeed"}))
            self.assertIn("aircraft_settings.json.bak", note)
            self.assertEqual(ac.load_sharing(self.path)["airspeed"]["version"], 3)
        ac.save({"airspeed": dict(GOOD, vne=165)}, self.path)      # over a damaged file: the good .bak stays
        with open(self.path + ".bak") as f:
            self.assertEqual(json.load(f)["sharing"]["airspeed"]["version"], 3)

    def test_a_save_stopped_at_any_step_leaves_the_old_or_the_new(self):
        old, new = {"airspeed": GOOD}, {"airspeed": dict(GOOD, vne=165)}
        for step in ("os.fsync", "shutil.copyfile", "os.replace"):
            ac.save(old, self.path)
            with mock.patch.object(ac, step.split(".")[0]) as module:
                real = __import__(step.split(".")[0])
                module.configure_mock(**{n: getattr(real, n) for n in ("replace", "fsync", "path") if hasattr(real, n)})
                setattr(module, step.split(".")[1], mock.Mock(side_effect=KeyboardInterrupt))
                with self.assertRaises(KeyboardInterrupt):
                    ac.save(new, self.path)
            self.assertEqual(ac.load(self.path)[0]["airspeed"], GOOD, step)

    def test_save_is_atomic_keeps_a_backup_and_refuses_bad_speeds(self):
        ac.save({"airspeed": GOOD, "vspeeds": VS, "attitude": ATT}, self.path)
        ac.save({"airspeed": dict(GOOD, vne=170), "vspeeds": VS, "attitude": ATT}, self.path)
        self.assertEqual(ac.load(self.path)[0]["airspeed"]["vne"], 170)
        with open(self.path + ".bak") as f:
            self.assertEqual(json.load(f)["airspeed"]["vne"], 171)
        self.assertFalse(os.path.exists(self.path + ".tmp"))
        with self.assertRaises(ValueError):
            ac.save({"airspeed": dict(GOOD, vno=200), "vspeeds": VS, "attitude": ATT}, self.path)
        with self.assertRaises(ValueError):
            ac.save({}, self.path)                          # nothing to save
        self.assertEqual(ac.load(self.path)[0]["airspeed"]["vne"], 170)
        ac.save({"airspeed": GOOD}, self.path)              # a group left out is not written
        settings, _, groups = ac.load_with_groups(self.path)
        self.assertEqual((groups, settings["vspeeds"]), ({"airspeed"}, ac.DEFAULT_VSPEEDS))

    def test_speeds_must_fit_one_byte(self):
        self.assertIsNone(ac.check_vspeeds(dict(VS, vg=255)))
        self.assertIn("outside", ac.check_vspeeds(dict(VS, vg=256)))

    def test_saved_groups(self):
        self.assertEqual(ac.AircraftSettings(self.path, log=self.lines.append).saved_groups, set())
        self.write({"airspeed": GOOD, "vspeeds": dict(VS, vr=0)})       # bad V-speeds: defaults, not saved
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertEqual(settings.saved_groups, {"airspeed"})

    def test_a_page_change_does_not_write_the_default_group(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertEqual(settings.change("airspeed", dict(GOOD, vfe=85), (0, 0)), (True, None))
        self.assertEqual(settings.saved_groups, {"airspeed", "attitude"})
        with open(self.path) as f:
            self.assertNotIn("vspeeds", json.load(f))

    def test_adopt_a_copy_from_the_bus(self):
        self.write({"airspeed": GOOD, "attitude": {"pitch_offset": 1.5}})
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertFalse(settings.adopt("airspeed", dict(GOOD, vne=150), "round display"))   # the file wins
        self.assertFalse(settings.adopt("vspeeds", dict(VS, vr=0), "round display"))          # fails the check
        self.assertTrue(settings.adopt("vspeeds", dict(VS, vy=77), "round display"))
        self.assertEqual(settings.saved_groups, {"airspeed", "vspeeds", "attitude"})
        loaded = ac.load(self.path)[0]
        self.assertEqual((loaded["vspeeds"]["vy"], loaded["airspeed"]["vne"], loaded["attitude"]["pitch_offset"]),
                         (77, 171, 1.5))
        self.assertTrue(any("round display's copy" in line for line in self.lines))
        self.assertFalse(settings.adopt("vspeeds", dict(VS, vy=80), "backup display"))       # now from the file

    def test_pitch_offset_save_does_not_write_default_speeds(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        settings.set_pitch_offset(2.0)
        self.assertEqual(settings.save(), (True, None))
        with open(self.path) as f:
            self.assertEqual(json.load(f), {"attitude": {"pitch_offset": 2.0, "change": 0}})

    def test_reload_only_when_the_file_changes(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertEqual(settings.settings["airspeed"]["vfe"], 87)
        self.assertFalse(settings.reload_if_changed())
        self.write({"airspeed": dict(GOOD, vfe=80)})
        self.assertTrue(settings.reload_if_changed())
        self.assertEqual(settings.settings["airspeed"]["vfe"], 80)
        self.assertFalse(settings.reload_if_changed())
        os.remove(self.path)
        self.assertTrue(settings.reload_if_changed())
        self.assertEqual(settings.settings["airspeed"]["vfe"], 87)
        self.assertEqual(len(self.lines), 3)

    def test_change_airspeed_from_the_page(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertEqual(settings.change("airspeed", dict(GOOD, vfe=85), (31, 0)), (False, "Not while flying"))
        self.assertEqual(settings.change("airspeed", dict(GOOD, vfe=85), (None, 40))[0], False)
        self.assertFalse(os.path.exists(self.path))
        ok, reason = settings.change("airspeed", dict(GOOD, vno=200), (0, 0))
        self.assertFalse(ok)
        self.assertIn("in order", reason)
        self.assertEqual(settings.change("airspeed", dict(GOOD, vfe=85), (20, None)), (True, None))
        self.assertEqual(settings.settings["airspeed"]["vfe"], 85)
        self.assertEqual(ac.load(self.path)[0]["airspeed"]["vfe"], 85)
        self.assertTrue(any("vfe 87 -> 85" in line for line in self.lines))
        self.assertFalse(settings.reload_if_changed())       # already loaded after the save
        self.assertEqual(settings.change("vspeeds", dict(VS, vy=75), (0, 0)), (True, None))
        saved = ac.load(self.path)[0]
        self.assertEqual((saved["vspeeds"]["vy"], saved["airspeed"]["vfe"]), (75, 85))
        self.assertEqual(settings.change("vspeeds", dict(VS, vx=None), (0, 0))[0], False)
        self.assertEqual(settings.change("engine", VS, (0, 0)), (False, "Unknown settings engine"))



    # ---- pitch offset (the attitude group, set with the knob) ----

    def test_pitch_offset_defaults_for_an_old_file(self):
        self.write({"airspeed": GOOD, "vspeeds": VS})
        settings, note = ac.load(self.path)
        self.assertEqual(settings["attitude"], {"pitch_offset": 0.0, "change": 0})
        self.assertIn("attitude defaults", note)

    def test_pitch_offset_out_of_range_in_the_file(self):
        self.write({"airspeed": GOOD, "vspeeds": VS, "attitude": {"pitch_offset": 9}})
        settings, note = ac.load(self.path)
        self.assertEqual(settings["attitude"]["pitch_offset"], 0.0)
        self.assertIn("pitch_offset 9", note)

    def test_pitch_offset_cleaned(self):
        self.assertEqual(ac.clean_pitch_offset(2.3), 2.5)
        self.assertEqual(ac.clean_pitch_offset(-7), -5.0)
        self.assertEqual(ac.clean_pitch_offset(5.2), 5.0)
        self.assertIsNone(ac.clean_pitch_offset("2"))
        self.assertIsNone(ac.clean_pitch_offset(True))
        self.assertIsNone(ac.clean_pitch_offset(float("nan")))

    def test_pitch_offset_set_in_the_air_and_saved(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertEqual(settings.set_pitch_offset(1.5), 1.5)
        self.assertEqual(settings.settings["attitude"]["pitch_offset"], 1.5)
        self.assertFalse(os.path.exists(self.path))         # kept in memory until saved
        self.assertEqual(settings.save(), (True, None))
        self.assertFalse(settings.reload_if_changed())      # its own write is not a change
        loaded, _ = ac.load(self.path)
        self.assertEqual(loaded["attitude"]["pitch_offset"], 1.5)
        self.assertEqual(loaded["airspeed"], ac.DEFAULT_AIRSPEED)

    def test_speed_change_keeps_the_pitch_offset(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        settings.set_pitch_offset(-2.0)
        ok, _ = settings.change("airspeed", dict(GOOD, vne=170), (0, 0))
        self.assertTrue(ok)
        loaded, _ = ac.load(self.path)
        self.assertEqual(loaded["attitude"]["pitch_offset"], -2.0)

    def test_engine_speed_checks(self):
        d, check = ac.DEFAULT_ENGINE_SPEED, ac.check_engine_speed
        self.assertIsNone(check(d))
        for good in ({"pulses_2": 200, "show": "rpm2"}, {"show": "highest"}, {"low_caution": 800, "low_alarm": 700},
                     {n: None for n in ("low_alarm", "low_caution", "green_from", "high_caution", "high_alarm")},
                     {"green_from": 0}, {"gauge_bottom": 3400}, {"pulses_1": 0.5}):
            self.assertIsNone(check(dict(d, **good)), good)
        for bad in ({"show": "rpm2"}, {"show": "both"}, {"pulses_1": None}, {"pulses_1": 0}, {"pulses_1": 6.3}, {"pulses_1": True},
                    {"pulses_2": 200.5}, {"high_caution": 4000}, {"high_caution": 3810}, {"high_alarm": 6050}, {"low_caution": 850},
                    {"low_alarm": 0}, {"low_alarm": 800, "low_caution": 800}, {"green_from": None, "low_caution": 3800},
                    {"gauge_bottom": 3450}, {"gauge_top": float("nan")}, {"high_alarm": "4000"}):
            self.assertIsNotNone(check(dict(d, **bad)), bad)
        self.assertIsNotNone(check({n: v for n, v in d.items() if n != "low_alarm"}))      # a missing one is not off

    def test_oil_checks(self):
        cases = {
            "oil_pressure": (
                [{"low_alarm": None, "low_caution": None}, {"high_caution": 4.14, "high_alarm": 4.83}, {"low_alarm": 0.07},
                 {"high_alarm": 10.34}, {"gauge_bottom": 4.15}, {"sender": "custom"}],
                [{"low_caution": 0.69}, {"high_caution": 1}, {"high_alarm": 10.35}, {"low_alarm": 0}, {"low_alarm": 0.695},
                 {"gauge_bottom": None}, {"gauge_bottom": 4.16}, {"gauge_top": 11}, {"sender": "vdo"}, {"sender": None}, {"low_alarm": "1"}]),
            "oil_temperature": (
                [{"high_caution": None}, {"high_caution": None, "high_alarm": None, "takeoff_below": 150}, {"takeoff_below": None},
                 {"running_below": 109.5}, {"gauge_bottom": 99}, {"takeoff_rpm": 6000}, {"running_minutes": 60}],
                [{"high_caution": 115.5}, {"takeoff_below": 110}, {"running_below": 116, "high_caution": None}, {"running_below": 71.2},
                 {"gauge_bottom": 99.5}, {"takeoff_rpm": 450}, {"takeoff_rpm": 2510}, {"takeoff_rpm": None}, {"running_minutes": 0},
                 {"running_minutes": 1.5}, {"sender": "vdo_5"}, {"gauge_top": float("nan")}, {"high_alarm": True}]),
            "oil_pressure_points": ([{"ohms_1": 0.1}, {"ohms_5": 5000}, {"bar_3": 0}],
                                    [{"ohms_1": 0}, {"ohms_1": 5000.1}, {"ohms_1": 10.65}, {"bar_1": -0.01}, {"bar_1": None}]),
            "oil_temperature_points": ([{"c_1": -18}], [{"c_1": -18.5}, {"c_1": 20.2}, {"ohms_2": None}]),
            "cylinders": (
                [{"egt_high_caution": 750}, {"egt_high_alarm": None, "egt_high_caution": 982}, {"cht_high_alarm": 315.5},
                 {"egt_tc_4": None, "cht_tc_1": None}, {"egt_tc_1": 5, "cht_tc_1": 1}, {"cht_probes": "one_per_head"}, {"cht_type": "J"},
                 {"lean_rise": 3, "lean_drop": 16.5}],
                [{"egt_high_caution": 760}, {"cht_high_caution": 232}, {"egt_high_alarm": 982.5}, {"cht_high_alarm": 316},
                 {"egt_tc_1": 2}, {"cht_tc_4": 1}, {"egt_tc_1": 0}, {"egt_tc_1": 9}, {"egt_tc_1": 1.5}, {"cht_probes": None},
                 {"cht_type": "E"}, {"lean_rise": 2.5}, {"lean_drop": None}, {"lean_drop": 17}]),
            "electrical": (
                [{"volts_low_alarm": None, "volts_high_alarm": None}, {"volts_correction": -1}, {"alternator_below": None},
                 {"alternator_below": 14.7}, {"volts_high_caution": None, "volts_high_alarm": None, "alternator_below": 18},
                 {"amps_low_alarm": -50, "amps_high_alarm": 50}, {"amps_low_alarm": 5}, {"amps_zero": 2048, "amps_scale": 14.65},
                 {"amps_direction": "reversed"}, {"map_high_alarm": 29.5}, {"map_gauge_bottom": 22}, {"map_correction": -1.5}],
                [{"volts_low_alarm": 12}, {"volts_low_caution": 12.05}, {"volts_low_alarm": 7.9}, {"volts_correction": 1.1},
                 {"volts_correction": None}, {"alternator_below": 14.8}, {"alternator_rpm": 1520}, {"alternator_rpm": None},
                 {"amps_low_alarm": 5, "amps_high_alarm": 5}, {"amps_high_alarm": 51}, {"amps_high_alarm": 1.5}, {"amps_zero": 1499},
                 {"amps_zero": 0}, {"amps_scale": 0.99}, {"amps_scale": 14.655}, {"amps_direction": None}, {"map_high_alarm": 9.5},
                 {"map_high_alarm": 29.3}, {"map_high_caution": 30, "map_high_alarm": 30}, {"map_gauge_bottom": 23},
                 {"map_gauge_top": None}, {"map_correction": 1.51}, {"map_correction": 0.005}]),
            "times": ([{"count_above": 0}, {"count_above": 2000, "oil_change_every": 5}, {"oil_change_every": 100}],
                      [{"count_above": 510}, {"count_above": 2050}, {"count_above": None}, {"oil_change_every": 4},
                       {"oil_change_every": 25.5}, {"oil_change_every": 101}]),
            "units": ([{"temperature": "F"}, {"oil_pressure": "bar", "manifold_pressure": "hPa"}],
                      [{"temperature": "K"}, {"temperature": None}, {"oil_pressure": "PSI"}, {"manifold_pressure": ["hPa"]}]),
            "fuel": (
                [{"level_input": 2}, {"tank": 1}, {"tank": 100}, {"tank": 16.3}, {"number_empty": 0, "number_full": 100},
                 {"number_empty": 3887, "number_full": 0}, {"number_full": 1}, {"flow_pulses": 1000}, {"flow_pulses": 100000}],
                [{"level_input": 0}, {"level_input": 3}, {"level_input": True}, {"level_input": "1"}, {"tank": 0.9}, {"tank": 100.1},
                 {"tank": 16.25}, {"tank": None}, {"number_empty": 3888}, {"number_empty": -1}, {"number_empty": 500, "number_full": 599},
                 {"flow_pulses": 990}, {"flow_pulses": 68005}, {"flow_pulses": 0}]),
            "clock": ([{"utc_offset": -12}, {"utc_offset": 14}, {"utc_offset": 9.5}, {"daylight_saving": "on"}],
                      [{"utc_offset": -12.5}, {"utc_offset": 14.5}, {"utc_offset": 5.75}, {"utc_offset": None}, {"daylight_saving": True}]),
        }
        for group, (good, bad) in cases.items():
            built_in, check = ac.GROUPS[group]
            self.assertIsNone(check(built_in))
            for change in good:
                self.assertIsNone(check(dict(built_in, **change)), (group, change))
            for change in bad:
                self.assertIsNotNone(check(dict(built_in, **change)), (group, change))
            self.assertIsNotNone(check({n: v for n, v in list(built_in.items())[1:]}), group)
            self.assertIsNotNone(check(None), group)

    def test_only_the_clock_is_changed_in_the_air(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        self.assertEqual(settings.change("clock", {"utc_offset": -5, "daylight_saving": "on"}, (100, None)), (True, None))
        self.assertEqual(settings.change("units", dict(ac.DEFAULT_UNITS, temperature="F"), (100, None)), (False, "Not while flying"))
        self.assertEqual(settings.change("units", dict(ac.DEFAULT_UNITS, temperature="F"), (0, 0)), (True, None))
        self.assertEqual(settings.settings["clock"]["utc_offset"], -5)
        self.assertEqual(settings.saved_groups & {"clock", "units", "fuel"}, {"clock", "units"})

    def test_attitude_not_changed_through_the_speed_pages(self):
        settings = ac.AircraftSettings(self.path, log=self.lines.append)
        ok, reason = settings.change("attitude", {"pitch_offset": 1.0}, (0, 0))
        self.assertFalse(ok)

if __name__ == "__main__":
    unittest.main()
