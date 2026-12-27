"""An alarm acknowledged, said to the other displays: alarm_ack.py (the Pi) and AlarmAck.h (the round and the backup
display), the two given the same things to do. What each does with it is in test_engine_data.py and test_settings_follow.py.
Run:  python3 tests/test_alarm_ack.py     (the C++ part needs a compiler; without one, Pi only)"""
VERSION = "1.0.0"

import ctypes
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import alarm_ack

COMPILER = shutil.which("c++") or shutil.which("g++")
ROUND = os.path.join(HERE, "../../ESP32-S3_EFIS/BackupEFIS")
LIBRARY = None


def setUpModule():
    global LIBRARY, _dir
    if COMPILER and os.path.exists(os.path.join(ROUND, "AlarmAck.h")):
        _dir = tempfile.TemporaryDirectory()
        path = os.path.join(_dir.name, "ack.so")
        subprocess.run([COMPILER, "-std=c++17", "-Wall", "-shared", "-fPIC", "-o", path, os.path.join(HERE, "alarm_ack_c.cpp")], check=True)
        LIBRARY = ctypes.CDLL(path)
        LIBRARY.ackNew.restype = ctypes.c_void_p


class Rules(unittest.TestCase):
    def test_said_twice_and_then_no_more(self):
        a = alarm_ack.AlarmAck(2)
        self.assertEqual(a.can_id, 0x4AA)
        self.assertIsNone(a.due(0))
        a.press(0)
        self.assertIsNone(a.due(0))
        a.press(0x0042)
        sent = [(t, a.due(t)) for t in range(1000, 3000, 20)]
        self.assertEqual([x for x in sent if x[1]], [(1000, b"\x42" + bytes(7)), (1200, b"\x42" + bytes(7))])

    def test_another_push_before_the_second_adds_to_it(self):
        a = alarm_ack.AlarmAck(2)
        a.press(1)
        a.due(0)
        a.press(4)
        self.assertEqual([a.due(20)[0], a.due(40), a.due(220)[0], a.due(500)], [5, None, 5, None])
        a.press(2)
        self.assertEqual(a.due(600)[0], 2)

    def test_a_frame_that_is_not_possible(self):
        self.assertEqual(alarm_ack.heard(b"\xff\x3f" + bytes(6)), 0x3FFF)
        self.assertEqual(alarm_ack.heard(b"\xff\x7f" + bytes(6)), 0)
        self.assertEqual(alarm_ack.heard(b"\x01\x00"), 0)

    def test_the_round_display_does_the_same(self):
        if LIBRARY is None:
            self.skipTest("no C++ compiler")
        r = random.Random(1)
        for device in range(8):
            pi, p = alarm_ack.AlarmAck(device), ctypes.c_void_p(LIBRARY.ackNew(device))
            self.assertEqual(LIBRARY.ackId(p), pi.can_id)
            now = 0
            for _ in range(5000):
                now += r.choice((1, 20, 50, 199, 200, 201))
                if r.random() < 0.2:
                    channels = r.randrange(1 << 14) if r.random() < 0.9 else 0
                    pi.press(channels)
                    LIBRARY.ackPress(p, channels)
                b = (ctypes.c_uint8 * 8)()
                self.assertEqual(pi.due(now), bytes(b) if LIBRARY.ackDue(p, now, b) else None)
        for channels in range(0, 1 << 16, 7):
            payload = channels.to_bytes(2, "little") + bytes(6)
            self.assertEqual(LIBRARY.ackHeard(payload), alarm_ack.heard(payload))

    def test_the_order_of_the_bits_in_the_header(self):
        with open(os.path.join(ROUND, "AlarmAck.h")) as f:
            names = re.search(r"enum AckChannel \{(.*?)\}", f.read()).group(1)
        self.assertEqual([n.split()[0][4:].lower() for n in names.split(",")][:8], ["rpm", "oilp", "oilt", "volts", "amps", "map", "egt", "cht"])
        self.assertEqual([n.replace("_", "") for n, i in alarm_ack.CHANNELS if i in (None, 0)], ["rpm", "oilp", "oilt", "volts", "amps", "map", "egt", "cht"])


if __name__ == "__main__":
    unittest.main()
