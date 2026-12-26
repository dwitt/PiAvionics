"""The pitch offset and the bugs kept the same on every display: live_values.py (the Pi) and LiveValues.h (the round
display), the two given the same things to do, and together on a made up bus.
Run:  python3 tests/test_live_values.py     (the round display's part needs a C++ compiler; without one, Pi only)"""
VERSION = "1.0.1"

import ctypes
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import live_values as lv

COMPILER = shutil.which("c++") or shutil.which("g++")
HEADER = os.path.join(HERE, "../../ESP32-S3_EFIS/BackupEFIS/LiveValues.h")
LIBRARY = None


def setUpModule():
    global LIBRARY, _dir
    if COMPILER and os.path.exists(HEADER):
        _dir = tempfile.TemporaryDirectory()
        path = os.path.join(_dir.name, "live.so")
        subprocess.run([COMPILER, "-std=c++17", "-Wall", "-shared", "-fPIC", "-o", path,
                        os.path.join(HERE, "live_values_c.cpp")], check=True)
        LIBRARY = ctypes.CDLL(path)
        LIBRARY.liveNew.restype = ctypes.c_void_p


class Pi(lv.LiveValues):
    def state(self):
        return (self.set, self.number, *self.value)


class Round:
    def __init__(self, device):
        self.p = ctypes.c_void_p(LIBRARY.liveNew(device))

    def load(self, pitch, number): LIBRARY.liveLoad(self.p, pitch, number)
    def change(self, item, v, now): LIBRARY.liveChange(self.p, item, v, now)
    def heard(self, b, now): return LIBRARY.liveHeard(self.p, bytes(b), now)

    def due(self, now):
        b = (ctypes.c_uint8 * 8)()
        return bytes(b) if LIBRARY.liveDue(self.p, now, b) else None

    def state(self):
        out = (ctypes.c_int * 5)()
        LIBRARY.liveState(self.p, out)
        return tuple(out)


def frame(set_bits, fresh=0, pitch=0, number=0, altitude=0, heading=0):
    return struct.pack("<BBbBhh", set_bits, fresh, pitch, number, altitude, heading)


class Rules(unittest.TestCase):
    def test_nothing_set_is_never_sent(self):
        a = Pi(2)
        a.load(0, 0)
        self.assertTrue(all(a.due(t) is None for t in range(0, 10000, 20)))

    def test_a_change_goes_at_once_and_repeats_after_silence(self):
        a = Pi(2)
        a.change(lv.HEADING, 270, 100)
        self.assertEqual(a.due(100), frame(4, 4, heading=270))
        sent = [t for t in range(120, 5000, 20) if a.due(t)]
        self.assertEqual(sent[0], 2000)                         # only listening before
        self.assertEqual(sent[1] - sent[0], 1040)

    def test_a_repeat_cannot_undo_a_change_just_made(self):
        a = Pi(2)
        a.heard(frame(4, heading=90), 3000)
        a.change(lv.HEADING, 100, 3500)
        a.due(3500)
        self.assertEqual(a.heard(frame(4, heading=90), 3510), 0)
        self.assertEqual(a.due(3530), frame(4, 4, heading=100))         # said again
        self.assertEqual(a.heard(frame(4, 4, heading=80), 3600), 4)     # but a change made there is used
        self.assertEqual(a.get(lv.HEADING), 80)

    def test_the_last_pitch_offset_changed_wins_whichever_starts_first(self):
        for a_first in (True, False):
            old, new = Pi(3), Pi(2)
            old.load(10, 4)
            new.load(-5, 5)
            first, second = (old, new) if a_first else (new, old)
            second.heard(first.due(5000), 5000)
            answer = second.due(5020)
            if answer:
                first.heard(answer, 5020)
            self.assertEqual((old.state(), new.state()), ((1, 5, -5, 0, 0),) * 2)

    def test_numbers_exactly_128_apart_agree(self):
        kinds = [(Pi, Pi)] + ([(Pi, Round), (Round, Round)] if LIBRARY else [])
        for x, y in kinds:
            for number in range(256):
                for pitches in ((10, 20), (20, 10), (15, 15)):
                    a, b, frames = x(2), y(3), 0
                    a.load(pitches[0], number), b.load(pitches[1], (number + 128) & 255)
                    for now in range(2000, 4000, 20):
                        for d, other in ((a, b), (b, a)):
                            payload = d.due(now)
                            if payload:
                                frames += 1
                                other.heard(payload, now)
                    self.assertEqual(a.state(), b.state())
                    self.assertEqual(a.state()[1], max(number, (number + 128) & 255))
                    self.assertLess(frames, 6)

    def test_a_display_that_restarts_in_flight_gets_the_bugs_back(self):
        a, b = Pi(3), Pi(2)
        a.change(lv.ALTITUDE, 4500, 0)
        a.change(lv.HEADING, 5, 0)
        a.due(0)
        b.heard(a.due(9000), 100)
        self.assertEqual((b.get(lv.ALTITUDE), b.get(lv.HEADING)), (4500, 5))

    def test_one_that_misses_a_value_is_told(self):
        a = Pi(2)
        a.change(lv.ALTITUDE, 4500, 0)
        a.due(0)
        a.heard(frame(4, heading=5), 3000)
        self.assertEqual(a.due(3000), frame(6, altitude=4500, heading=5))

    def test_bad_frames_are_ignored(self):
        a = Pi(2)
        for bad in (frame(0), frame(8), frame(1, pitch=55), frame(1, pitch=3), frame(2, altitude=12501),
                    frame(2, altitude=-1001), frame(4, heading=360), frame(4, heading=-1), b"\x01"):
            self.assertEqual(a.heard(bad, 100), 0)
        self.assertEqual(a.state(), (0, 0, 0, 0, 0))


@unittest.skipUnless(COMPILER and os.path.exists(HEADER), "no C++ compiler or no round display code")
class BothTheSame(unittest.TestCase):
    def test_the_same_things_give_the_same_answers(self):
        for seed in range(300):
            r = random.Random(seed)
            a, b = Pi(3), Round(3)
            pitch, number = r.randrange(-60, 61), r.choice((0, 1, 127, 128, 254, 255))
            a.load(pitch, number)
            b.load(pitch, number)
            now = 0
            for _ in range(300):
                now += r.choice((0, 5, 20, 100, 499, 1100))
                what = r.random()
                if what < 0.25:
                    item = r.randrange(3)
                    v = (r.randrange(-12, 13) * 5, r.randrange(-1100, 12700), r.randrange(-2, 362))[item]
                    a.change(item, v, now)
                    b.change(item, v, now)
                elif what < 0.6:
                    f = frame(r.randrange(9), r.randrange(8), r.randrange(-11, 12) * 5, (a.number + r.choice((0, 0, 1, -1, 127, 128))) & 255,
                              r.randrange(-1020, 12520), r.randrange(-1, 361))
                    self.assertEqual(a.heard(f, now), b.heard(f, now))
                self.assertEqual(a.due(now), b.due(now), (seed, now))
                self.assertEqual(a.state(), b.state(), (seed, now))

    def test_on_a_bus_with_delays_and_power_cuts_all_end_the_same(self):
        for seed in range(200):
            r = random.Random(seed)
            devices = [Pi(2), Round(3), Pi(1)][:r.choice((2, 3))]
            up = [0] * len(devices)                             # each one's start time
            queue, arrives = [], {}                             # (one display's frames never pass each other)
            for now in range(0, 60000, 10):
                if now < 40000:
                    if r.random() < 0.02:
                        i, item = r.randrange(len(devices)), r.randrange(3)
                        v = (r.randrange(-10, 11) * 5, r.randrange(-40, 500) * 25, r.randrange(360))[item]
                        if r.random() < 0.2:                    # changed on two at the same moment
                            devices[i - 1].change(item, (v + 5 if item == 0 and v < 50 else v), now - up[i - 1])
                        devices[i].change(item, v, now - up[i])
                    if r.random() < 0.0005:                     # one restarts: it keeps only the pitch offset
                        i = r.randrange(len(devices))
                        _, number, pitch, _, _ = devices[i].state()
                        kind = type(devices[i])
                        devices[i] = kind((2, 3, 1)[i])
                        devices[i].load(pitch, number)
                        up[i] = now
                for at, sender, payload, i in [q for q in queue if q[0] <= now]:
                    devices[i].heard(payload, now - up[i])
                queue = [q for q in queue if q[0] > now]
                for i, d in enumerate(devices):
                    payload = d.due(now - up[i])
                    if payload:
                        arrives[i] = max(arrives.get(i, 0), now + r.randrange(10, 60))
                        queue += [(arrives[i], i, payload, j) for j in range(len(devices)) if j != i]
            states = [d.state() for d in devices]
            self.assertEqual(len(set(states)), 1, (seed, states))

    def test_two_never_change_a_value_back(self):
        # one turned a click at a time, the other repeating: the click always stays
        for seed in range(100):
            r = random.Random(seed)
            a, b, queue, now = Pi(2), Round(3), [], 0
            arrives = {}                                        # (one display's frames never pass each other)
            heading = 0
            a.change(lv.HEADING, 0, 0)
            next_click = 3000
            for now in range(0, 40000, 5):
                if now == next_click:
                    heading = (heading + 1) % 360
                    a.change(lv.HEADING, heading, now)
                    next_click += r.randrange(1, 500) * 5
                for q in [q for q in queue if q[0] <= now]:
                    q[2].heard(q[1], now)
                queue = [q for q in queue if q[0] > now]
                for d, other in ((a, b), (b, a)):
                    payload = d.due(now)
                    if payload:
                        arrives[d] = max(arrives.get(d, 0), now + r.randrange(5, 60))
                        queue.append((arrives[d], payload, other))
                self.assertEqual(a.get(lv.HEADING), heading)


if __name__ == "__main__":
    unittest.main()
