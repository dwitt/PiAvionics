"""Tests for speeds_can.py (standard library only; run anywhere):
    python3 -m unittest tests.test_speeds_can       (from the EFIS directory)
VERSION 1.0.0
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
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

    def test_request(self):
        self.assertEqual(sc.pack_request(["airspeed"]), bytes([1, 0, 0, 0, 0, 0, 0, 0]))
        self.assertEqual(sc.pack_request(["airspeed", "vspeeds"])[0], 3)

    def test_parse_answer(self):
        self.assertEqual(sc.parse_answer(0x465, bytes([52, 70, 74, 61, 0, 0, 0, 0])), ("vspeeds", VS, "round display"))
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


if __name__ == "__main__":
    unittest.main()
