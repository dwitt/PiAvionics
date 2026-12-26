"""Tests for display_settings.py (standard library only):
    python3 -m unittest discover -s tests          (from the EFIS directory)"""
VERSION = "1.0.1"

import json
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import display_settings as ds


class TestLoadAndSave(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "display_settings.json")

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, text):
        with open(self.path, "w") as f:
            f.write(text)

    def test_defaults_without_a_file(self):
        settings, note = ds.load(self.path)
        self.assertEqual(settings, ds.DEFAULTS)
        self.assertIn("no settings file", note)

    def test_unreadable_file_gives_the_defaults(self):
        self.write("{not json")
        settings, note = ds.load(self.path)
        self.assertEqual(settings, ds.DEFAULTS)
        self.assertIn("could not be read", note)
        self.write("[1, 2]")
        self.assertEqual(ds.load(self.path)[0], ds.DEFAULTS)

    def test_one_bad_setting_keeps_the_others(self):
        self.write(json.dumps({"lower_display": "engine", "slip_cue": "sideways", "vspeed_tags": "yes",
                               "cdi_scale": 1.25}))
        settings, note = ds.load(self.path)
        self.assertEqual(settings["lower_display"], "engine")
        self.assertEqual(settings["cdi_scale"], 1.25)
        self.assertEqual(settings["slip_cue"], "both")             # bad: its default
        self.assertTrue(settings["vspeed_tags"])                   # not true/false: its default
        self.assertFalse(settings["frame_rate_shown"])             # missing: its default
        self.assertIn("slip_cue default", note)

    def test_round_trip_and_backup(self):
        settings = dict(ds.DEFAULTS, lower_display="engine", pfd_antialias=False)
        ds.save(settings, self.path)
        self.assertFalse(os.path.exists(self.path + ".bak"))
        self.assertEqual(ds.load(self.path)[0], settings)
        ds.save(dict(settings, slip_cue="ball"), self.path)
        self.assertEqual(ds.load(self.path)[0]["slip_cue"], "ball")
        self.assertEqual(ds.load(self.path + ".bak")[0], settings)
        self.assertFalse(os.path.exists(self.path + ".tmp"))

    def test_a_missing_or_damaged_file_uses_the_backup(self):
        first = dict(ds.DEFAULTS, lower_display="engine")
        ds.save(first, self.path)
        ds.save(dict(first, slip_cue="ball"), self.path)
        for damage in (lambda: os.remove(self.path), lambda: self.write('{"slip')):
            damage()
            settings, note = ds.load(self.path)
            self.assertEqual(settings, first)
            self.assertIn("display_settings.json.bak", note)

    def test_save_refuses_a_bad_value(self):
        with self.assertRaises(ValueError):
            ds.save(dict(ds.DEFAULTS, cdi_scale=2.0), self.path)
        self.assertFalse(os.path.exists(self.path))

    def test_checks(self):
        self.assertIsNone(ds.check("cdi_scale", "auto"))
        for scale in ds.CDI_SCALE_CHOICES_NM:
            self.assertIsNone(ds.check("cdi_scale", scale))
        self.assertIsNotNone(ds.check("cdi_scale", 2.0))
        self.assertIsNotNone(ds.check("lower_display", True))
        self.assertIsNotNone(ds.check("fps_cap_30", 1))
        self.assertIsNotNone(ds.check("brightness", 50))           # not a display setting


class TestDisplaySettings(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.tmp.name, "display_settings.json")
        self.lines = []
        self.settings = ds.DisplaySettings(self.path, log=self.lines.append)

    def tearDown(self):
        self.tmp.cleanup()

    def test_change_is_kept_in_memory_until_saved(self):
        self.assertEqual(self.settings.change("lower_display", "engine"), (True, None))
        self.assertEqual(self.settings.settings["lower_display"], "engine")
        self.assertFalse(os.path.exists(self.path))
        self.assertEqual(self.settings.save(), (True, None))
        self.assertEqual(ds.load(self.path)[0]["lower_display"], "engine")

    def test_nothing_is_written_without_a_change(self):
        self.assertEqual(self.settings.change("slip_cue", "both"), (False, None))     # the value it had
        self.assertEqual(self.settings.save(), (True, None))
        self.assertFalse(os.path.exists(self.path))

    def test_a_change_during_the_write_is_still_unsaved(self):
        save = ds.save

        def slow_save(settings, path):
            save(settings, path)
            self.settings.change("slip_cue", "ball")        # the pilot, while the thread writes
        self.settings.change("lower_display", "engine")
        with mock.patch.object(ds, "save", slow_save):
            self.assertEqual(self.settings.save(), (True, None))
        self.assertTrue(self.settings.unsaved)
        self.assertEqual(ds.load(self.path)[0]["slip_cue"], "both")
        self.assertEqual(self.settings.save(), (True, None))
        self.assertFalse(self.settings.unsaved)
        self.assertEqual(ds.load(self.path)[0]["slip_cue"], "ball")

    def test_a_bad_value_is_refused(self):
        changed, problem = self.settings.change("slip_cue", "sideways")
        self.assertFalse(changed)
        self.assertIn("slip_cue", problem)
        self.assertEqual(self.settings.settings["slip_cue"], "both")

    def test_cdi_scale_as_a_whole_number(self):
        self.assertEqual(self.settings.change("cdi_scale", 5), (True, None))
        self.assertEqual(self.settings.settings["cdi_scale"], 5.0)

    def test_loaded_at_start(self):
        ds.save(dict(ds.DEFAULTS, std_rate_marks=False), self.path)
        settings = ds.DisplaySettings(self.path, log=self.lines.append)
        self.assertFalse(settings.settings["std_rate_marks"])
        self.assertIn("from display_settings.json", self.lines[-1])


if __name__ == "__main__":
    unittest.main()
