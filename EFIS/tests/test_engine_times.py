"""The engine hours kept the same on every display: engine_times.py (the Pi) and EngineTimes.h (the round display),
the two given the same things to do, and together on a made up bus.
Run:  python3 tests/test_engine_times.py     (the round display's part needs a C++ compiler; without one, Pi only)"""
VERSION = "1.0.1"

import ctypes
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import engine_times as et

LIBRARY = None


def setUpModule():
    global LIBRARY, _dir
    compiler = shutil.which("c++") or shutil.which("g++")
    header = os.path.join(HERE, "../../ESP32-S3_EFIS/BackupEFIS/EngineTimes.h")
    if compiler and os.path.exists(header):
        _dir = tempfile.TemporaryDirectory()
        path = os.path.join(_dir.name, "times.so")
        subprocess.run([compiler, "-std=c++17", "-Wall", "-shared", "-fPIC", "-o", path, os.path.join(HERE, "engine_times_c.cpp")], check=True)
        LIBRARY = ctypes.CDLL(path)
        LIBRARY.timesNew.restype = ctypes.c_void_p
        LIBRARY.timesOilIn.restype = ctypes.c_float


class Pi:
    def __init__(self, device, save_seconds=360):
        self.t = et.EngineTimes(device, save_seconds)
        for name in ("load", "count", "set_hours", "oil_changed", "reset_flight", "heard", "due"):
            setattr(self, name, getattr(self.t, name))

    def oil_in(self, interval):
        return self.t.hours_to_oil_change(interval)

    def state(self):
        s = (self.t.seconds, self.t.set_number, self.t.oil_changed_at, self.t.flight_ms, int(self.t.save))
        self.t.save = False
        return s


class Round:
    def __init__(self, device, save_seconds=60):
        self.p = ctypes.c_void_p(LIBRARY.timesNew(device, save_seconds))

    def load(self, s, n, o): LIBRARY.timesLoad(self.p, s, n, o)
    def count(self, ms, c, f): LIBRARY.timesCount(self.p, ms, int(c), int(f))
    def set_hours(self, t): return bool(LIBRARY.timesSetHours(self.p, t))
    def oil_changed(self): LIBRARY.timesOilChanged(self.p)
    def reset_flight(self): LIBRARY.timesResetFlight(self.p)
    def heard(self, b, now): LIBRARY.timesHeard(self.p, bytes(b), now)

    def due(self, now):
        b = (ctypes.c_uint8 * 8)()
        return bytes(b) if LIBRARY.timesDue(self.p, now, b) else None

    def oil_in(self, interval): return LIBRARY.timesOilIn(self.p, interval)

    def state(self):
        out = (ctypes.c_uint32 * 5)()
        LIBRARY.timesState(self.p, out)
        return tuple(out)


class Bus:
    """The displays together. Each counts when it is on; frames reach the others that are on."""
    def __init__(self, kinds):
        self.kinds, self.nodes, self.started, self.now, self.frames = kinds, {}, {}, 0, []
        for d in kinds:
            self.start(d)

    def start(self, d, kept=(0, 0, 0)):
        self.nodes[d], self.started[d] = self.kinds[d](d), self.now
        self.nodes[d].load(*kept)

    def run(self, seconds, running=False, counting=None, step=100):
        for _ in range(seconds * 1000 // step):
            self.now += step
            for d, n in list(self.nodes.items()):
                n.count(step, running if counting is None else counting, running)
                b = n.due(self.now - self.started[d])
                if b:
                    self.frames.append((d, b))
                    for other, o in self.nodes.items():
                        if other != d:
                            o.heard(b, self.now - self.started[other])

    def states(self):
        return [n.state()[:4] for n in self.nodes.values()]


class Rules(unittest.TestCase):
    def buses(self):
        yield Bus({2: Pi, 3: Pi})
        if LIBRARY:
            yield Bus({2: Pi, 3: Round})
            yield Bus({2: Round, 3: Round})

    def test_new_display_takes_the_hours(self):
        for bus in self.buses():
            bus.start(2, (312 * 3600, 4, 3000))
            bus.run(12)
            self.assertEqual(bus.states(), [(312 * 3600, 4, 3000, 0)] * 2)

    def test_both_count_the_same(self):
        for bus in self.buses():
            bus.run(7200, running=True, step=500)
            a, b = bus.states()
            self.assertEqual(a[0], 7200)
            self.assertEqual(a, b)

    def test_one_that_was_off_catches_up_and_gets_the_flight_time_back(self):
        for bus in self.buses():
            bus.start(2, (36000, 0, 0))
            bus.run(20)
            bus.run(1000, running=True)
            kept = bus.nodes[3].state()[:3]
            del bus.nodes[3]
            bus.run(300, running=True)
            bus.start(3, kept)
            bus.run(30, running=True)
            a, b = bus.states()
            self.assertAlmostEqual(a[0], b[0], delta=60)
            self.assertAlmostEqual(a[3], b[3], delta=2500)

    def test_typed_hours_win_though_fewer_and_the_oil_change_stays(self):
        for bus in self.buses():
            bus.start(2, (400 * 3600, 0, 3900))
            bus.run(12)
            self.assertTrue(bus.nodes[3].set_hours(864))
            bus.run(1)
            for s in bus.states():
                self.assertEqual(s[:3], (311040, 1, 764))
            self.assertAlmostEqual(bus.nodes[2].oil_in(25), 15.0, places=3)

    def test_typed_hours_below_the_hours_since_the_oil_change(self):
        for bus in self.buses():
            bus.start(2, (400 * 3600, 0, 3900))
            bus.nodes[2].set_hours(50)
            self.assertEqual(bus.nodes[2].state()[2], 0)
            self.assertFalse(bus.nodes[2].set_hours(65001))

    def test_the_set_number_goes_round(self):
        for bus in self.buses():
            bus.start(2, (3600, 255, 0))
            bus.start(3, (3600, 255, 0))
            bus.nodes[2].set_hours(5)
            bus.run(1)
            for s in bus.states():
                self.assertEqual(s[:2], (1800, 1))           # (0 is "never set")

    def test_a_display_never_set_never_wins(self):
        kinds = [Pi] + ([Round] if LIBRARY else [])
        for kind in kinds:
            for number in range(1, 256):
                aircraft, bench = kind(2), kind(3)
                aircraft.load(3600 * 100, number, 900), bench.load(3600 * 500, 0, 4900)
                aircraft.heard(bench.due(0), 30000), bench.heard(aircraft.due(0), 30000)
                self.assertEqual(aircraft.state()[:3], (3600 * 100, number, 900))
                self.assertEqual(bench.state()[:3], (3600 * 100, number, 900))

    def test_set_numbers_exactly_128_apart_agree(self):
        for kind in [Pi] + ([Round] if LIBRARY else []):
            for number in range(1, 256):
                other = (number + 128) & 255
                a, b = kind(2), kind(3)
                a.load(3600 * 100, number, 900), b.load(3600 * 200, other, 1900)
                first, second = a.due(0), b.due(0)
                a.heard(second, 30000), b.heard(first, 30000)
                self.assertEqual(a.state()[:3], b.state()[:3])
                self.assertEqual(a.state()[1], max(number, other))

    def test_oil_changed_and_flight_reset(self):
        for bus in self.buses():
            bus.start(2, (36000, 0, 0))
            bus.run(40, running=True)
            bus.nodes[3].oil_changed()
            bus.nodes[2].reset_flight()
            bus.run(3)
            a, b = bus.states()
            self.assertEqual((a[2], b[2]), (100, 100))
            self.assertEqual((a[3], b[3]), (0, 0))
            self.assertEqual([b[6:] for _, b in bus.frames].count(b"\xff\xff"), 2)

    def test_impossible_frames_are_ignored(self):
        for kind in [Pi] + ([Round] if LIBRARY else []):
            n = kind(3)
            n.load(3600, 1, 5)
            n.heard(b"\xff\xff\xff\x02\x00\x00\x00\x00", 0)
            n.heard(bytes([60, 0, 0, 2, 11, 0, 0, 0]), 0)      # the oil changed after now
            self.assertEqual(n.state()[:3], (3600, 1, 5))

    def test_sends_every_10_s(self):
        for bus in self.buses():
            bus.run(60)
            self.assertIn(sum(d == 2 for d, _ in bus.frames), (6, 7))

    def test_saves_few_times(self):
        t = et.EngineTimes(2)
        saves = 0
        for i in range(36000):          # an hour, then stopped
            t.count(100, True, True)
            saves, t.save = saves + t.save, False
        t.count(100, False, False)
        self.assertEqual(saves + t.save, 10)
        t.count(1500, True, True)
        t.count(100, False, False)
        self.assertTrue(t.save)


class SameAsRound(unittest.TestCase):
    @unittest.skipUnless(LIBRARY is not None or shutil.which("c++") or shutil.which("g++"), "no C++ compiler")
    def test_the_two_do_the_same(self):
        r = random.Random(5)
        for _ in range(300):
            a, b = Pi(3, 60), Round(3, 60)
            now = 0
            kept = (r.randrange(0, 2000000), r.randrange(256), r.randrange(0, 5000))
            a.load(*kept), b.load(*kept)
            for _ in range(150):
                what = r.random()
                now += r.choice((50, 100, 400, 3000))
                if what < 0.5:
                    args = (r.choice((40, 100, 999, 60000)), r.random() < .7, r.random() < .7)
                    a.count(*args), b.count(*args)
                elif what < 0.75:
                    s = a.t.seconds // 60
                    m = max(0, min(400000, s + r.choice((0, 0, 1, -1, 7, -300, 5000))))
                    oil = max(0, r.choice((a.t.oil_changed_at, m // 6, m // 6 + 1, r.randrange(m // 6 + 1))))
                    frame = m.to_bytes(3, "little") + bytes([(a.t.set_number + r.choice((0, 0, 0, 1, 2, 127, 128, 255))) & 255]) + \
                        min(oil, 65535).to_bytes(2, "little") + r.choice((0, 65535, r.randrange(20000))).to_bytes(2, "little")
                    a.heard(frame, now), b.heard(frame, now)
                elif what < 0.8:
                    t = r.choice((0, 65000, 65001, r.randrange(65000)))
                    self.assertEqual(a.set_hours(t), b.set_hours(t))
                elif what < 0.85:
                    a.oil_changed(), b.oil_changed()
                elif what < 0.9:
                    a.reset_flight(), b.reset_flight()
                self.assertEqual(a.due(now), b.due(now))
                self.assertEqual(a.state(), b.state())
                self.assertAlmostEqual(a.oil_in(25), b.oil_in(25), delta=0.01)


class File(unittest.TestCase):
    def test_write_and_read(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "t.json")
            self.assertIsNone(et.read(path))
            t = et.EngineTimes(2)
            t.set_hours(864)
            et.write(t.kept(), path)
            self.assertEqual(et.read(path), (311040, 1, 864))
            t.set_hours(900)
            et.write(t.kept(), path)
            with open(path, "w") as f:
                f.write("{")
            self.assertEqual(et.read(path), (311040, 1, 864))      # the older copy

    def test_wrong_file(self):
        t = et.EngineTimes(2)
        self.assertFalse(t.load(-5, 0, 0))
        self.assertFalse(t.load(3600, 0, 11))
        self.assertTrue(t.load(3600, 0, 10))


if __name__ == "__main__":
    unittest.main()
