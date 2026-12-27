"""The active waypoint on CAN: nav_can.py, and what the round display's NavData.h makes of its frames.
From the EFIS directory:  python -m unittest tests.test_nav_can"""
import ctypes
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import nav_can

VERSION = "1.0.1"
HERE = os.path.dirname(os.path.abspath(__file__))
COMPILER = shutil.which("c++") or shutil.which("g++")
GOOD = ("CYFD", 12.3, 92.4, 95.1, -0.55, 5.0, "TO")


class SenderTest(unittest.TestCase):
    def test_nothing_without_all_of_it(self):
        self.assertEqual(len(nav_can.frames(*GOOD)), 3)
        for i in range(7):
            self.assertIsNone(nav_can.frames(*[None if n == i else v for n, v in enumerate(GOOD)]))

    def test_when(self):
        s, a, b = nav_can.NavSender(), nav_can.frames(*GOOD), nav_can.frames("CYKF", *GOOD[1:])
        self.assertEqual(s.due(0, None), [])                    # nothing to say, so silent
        self.assertEqual(s.due(1, a), a)
        self.assertEqual(s.due(1.8, a), [])
        self.assertEqual(s.due(2.0, a), a)                      # every second
        self.assertEqual(s.due(2.2, b), b)                      # a change at once
        self.assertEqual(s.due(2.4, None), [(0x4B1, nav_can.NOTHING)])
        self.assertEqual(s.due(9, None), [])                    # said once
        self.assertEqual(s.due(9.2, b), b)


@unittest.skipUnless(COMPILER, "needs a C++ compiler")
class RoundDisplayTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        path = os.path.join(cls.dir, "nav.so")
        subprocess.run([COMPILER, "-std=c++17", "-Wall", "-shared", "-fPIC", "-o", path, os.path.join(HERE, "nav_data_c.cpp")], check=True)
        cls.lib = ctypes.CDLL(path)
        cls.lib.navNew.restype = ctypes.c_void_p
        cls.lib.navHeard.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_char_p, ctypes.c_uint32]
        cls.lib.navGet.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_char_p, ctypes.POINTER(ctypes.c_float)]

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir)

    def setUp(self):
        self.nav = self.lib.navNew()

    def hear(self, frames, now):
        for can_id, data in frames:
            self.lib.navHeard(self.nav, can_id, data, now)

    def get(self, now):
        name, out = ctypes.create_string_buffer(9), (ctypes.c_float * 7)()
        return bool(self.lib.navGet(self.nav, now, name, out)), name.value.decode(), [round(v, 3) for v in out]

    def test_the_same_comes_out(self):
        self.assertFalse(self.get(0)[0])
        self.hear(nav_can.frames(*GOOD), 1000)
        self.assertEqual(self.get(1000), (True, "CYFD", [12.3, 92.4, -0.55, 5.0, 0.11, 1.0, 95.1]))      # left of course: the bar right
        self.hear(nav_can.frames("a long name", 700, 359.97, 359.96, 900, 0.25, "FROM"), 2000)
        self.assertEqual(self.get(2000), (True, "A LONG N", [700, 0, 327.66, 0.25, -1, 0, 0]))
        self.hear(nav_can.frames("Čé", 1, 5, 7, 0, 1.25, "TO"), 3000)
        self.assertEqual(self.get(3000)[1], "??")

    def test_back_to_a_heading_indicator(self):
        self.hear(nav_can.frames(*GOOD), 1000)
        self.assertTrue(self.get(4500)[0])
        self.assertFalse(self.get(4501)[0])                     # nothing for 3.5 s
        self.hear(nav_can.frames(*GOOD), 9000)
        self.hear([(0x4B1, nav_can.NOTHING)], 9200)             # or the Pi says so
        self.assertFalse(self.get(9200)[0])

    def test_a_course_without_a_name_yet(self):
        self.hear(nav_can.frames(*GOOD)[2:], 1000)
        self.assertFalse(self.get(1000)[0])


if __name__ == "__main__":
    unittest.main()
