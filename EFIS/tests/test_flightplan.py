"""Tests for flightplan.py (standard library only; run anywhere):
    python3 -m unittest discover -s tests          (from the EFIS directory)"""
VERSION = "1.0.0"

import os
import sys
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


if __name__ == "__main__":
    unittest.main()
