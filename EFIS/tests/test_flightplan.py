"""Tests for flightplan.py (standard library only; run anywhere):
    python3 -m unittest discover -s tests          (from the EFIS directory)"""
VERSION = "1.0.1"

import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import flightplan as f


def plan(*points):
    """A flight plan from (id, lat, lon) points, on its first leg"""
    fp = f.FlightPlan()
    fp.route_name = "TEST"
    fp.waypoints = [{'id': i, 'type': 'USER WAYPOINT', 'lat': lat, 'lon': lon, 'alt': None} for i, lat, lon in points]
    fp.active_leg = min(1, len(fp.waypoints) - 1)
    return fp


class TestCrossTrack(unittest.TestCase):
    """The sign the page's CDI bar depends on (hsi.mjs draws the bar on the other side: where the course is)"""

    def test_right_of_course_is_positive(self):
        # northbound leg, the aircraft east of it
        self.assertGreater(f.cross_track_distance(45.5, -74.9, 45.0, -75.0, 46.0, -75.0), 4.0)

    def test_left_of_course_is_negative(self):
        self.assertLess(f.cross_track_distance(45.5, -75.1, 45.0, -75.0, 46.0, -75.0), -4.0)

    def test_southbound_east_is_left(self):
        self.assertLess(f.cross_track_distance(45.5, -74.9, 46.0, -75.0, 45.0, -75.0), -4.0)

    def test_on_course_is_zero(self):
        self.assertAlmostEqual(f.cross_track_distance(45.5, -75.0, 45.0, -75.0, 46.0, -75.0), 0.0, places=3)

    def test_navigation_keeps_the_sign(self):
        fp = plan(("A", 45.0, -75.0), ("B", 46.0, -75.0))
        nav = f.compute_navigation(45_500_000, -74_900_000, fp)
        self.assertGreater(nav['xtrack'], 4.0)
        self.assertEqual(nav['to_from'], 'TO')
        self.assertEqual(nav['wpt_id'], 'B')


def fpl_text(*points):
    """A Garmin flight plan file with these (id, lat, lon) points"""
    ns = "http://www8.garmin.com/xmlschemas/FlightPlan/v1"
    table = "".join(f"<waypoint><identifier>{i}</identifier><type>USER WAYPOINT</type><lat>{lat}</lat><lon>{lon}</lon>"
                    f"</waypoint>" for i, lat, lon in points)
    route = "".join(f"<route-point><waypoint-identifier>{i}</waypoint-identifier><waypoint-type>USER WAYPOINT"
                    f"</waypoint-type></route-point>" for i, _, _ in points)
    return (f'<?xml version="1.0" encoding="utf-8"?><flight-plan xmlns="{ns}"><waypoint-table>{table}</waypoint-table>'
            f"<route><route-name>TEST</route-name>{route}</route></flight-plan>")


class TestLoad(unittest.TestCase):
    def setUp(self):
        self.file = os.path.join(tempfile.mkdtemp(prefix="efis_fpl_"), "plan.fpl")

    def load(self, fp, *points):
        with open(self.file, "w") as out:
            out.write(fpl_text(*points))
        with contextlib.redirect_stdout(io.StringIO()):
            return fp.load(self.file)

    def test_load_starts_on_the_first_leg(self):
        fp = f.FlightPlan()
        self.assertTrue(self.load(fp, ("A", 45.0, -75.0), ("B", 46.0, -75.0), ("C", 46.0, -74.0)))
        self.assertEqual((fp.active_leg, fp.active_waypoint_id, fp.direct_to_active), (1, "B", False))
        self.assertEqual(fp.previous_waypoint['id'], "A")

    def test_a_new_plan_clears_a_direct_to(self):
        fp = f.FlightPlan()
        self.load(fp, ("A", 45.0, -75.0), ("B", 46.0, -75.0), ("C", 46.0, -74.0))
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertTrue(fp.activate_direct_to(2, 45.2, -74.5))
        self.assertTrue(fp.direct_to_active)
        self.load(fp, ("X", 44.0, -76.0), ("Y", 44.0, -75.0))
        self.assertFalse(fp.direct_to_active)                       # not flown from the old Direct-To point
        self.assertEqual(fp.previous_waypoint['id'], "X")
        nav = f.compute_navigation(44_000_000, -75_500_000, fp)
        self.assertEqual(nav['wpt_id'], "Y")
        self.assertAlmostEqual(nav['xtrack'], 0.0, delta=2.0)       # on the leg X to Y (a great circle, so not exactly 0)
        self.assertAlmostEqual(nav['dtk'], 90.0, delta=1.0)

    def test_a_file_that_does_not_load_changes_nothing(self):
        fp = f.FlightPlan()
        self.load(fp, ("A", 45.0, -75.0), ("B", 46.0, -75.0))
        with open(self.file, "w") as out:
            out.write("<not a flight plan")
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertFalse(fp.load(self.file))
        self.assertEqual(fp.active_waypoint_id, "B")


if __name__ == "__main__":
    unittest.main()
