"""The Feather backup display follows the engine settings the displays share (Sensors/Backup_Display SettingsFollow.h,
EngineSettings.h and EngineData.h): with the EFIS's settings_share.py on a made up bus, and its checks, values and alarms
against the EFIS's (aircraft_settings.py, engine_data.py) with the same numbers.
Run:  python3 -m unittest tests.test_settings_follow     (needs a C++ compiler, else it is skipped)"""
VERSION = "1.0.3"

import ctypes
import math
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
import aircraft_settings
import engine_data
import settings_share as ss
import speeds_can

SENDER = ctypes.CFUNCTYPE(None, ctypes.c_uint16, ctypes.POINTER(ctypes.c_uint8))
FOLLOWED = ("engine_speed", "oil_pressure", "cylinders", "electrical", "units", "oil_temperature",
            "oil_pressure_points", "oil_temperature_points", "clock")
NUMBER = {name: speeds_can.GROUP_NUMBER[name] for name in FOLLOWED}
LIBRARY = None


def setUpModule():
    global LIBRARY, _dir
    compiler = shutil.which("c++") or shutil.which("g++")
    if not compiler:
        raise unittest.SkipTest("no C++ compiler")
    _dir = tempfile.TemporaryDirectory()
    path = os.path.join(_dir.name, "follow.so")
    subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-shared", "-fPIC", "-o", path,
                    os.path.join(HERE, "settings_follow_c.cpp")], check=True)
    LIBRARY = ctypes.CDLL(path)
    LIBRARY.followNew.restype = ctypes.c_void_p


def good(name):
    def check(data):
        try:
            return aircraft_settings.GROUPS[name][1](speeds_can.from_bytes(name, data)) is None
        except (ValueError, IndexError):        # (a choice that does not exist)
            return False
    return check


class Feather:
    device = ss.BACKUP

    def __init__(self, send=lambda i, b: None):
        self.callback = SENDER(lambda i, b: send(i, bytes(b[:8])))
        self.d = ctypes.c_void_p(LIBRARY.followNew(self.callback))

    def __del__(self):
        LIBRARY.followFree(self.d)

    def heard(self, i, b, now): LIBRARY.followHeard(self.d, i, bytes(b), ctypes.c_uint32(now))
    def service(self, now): LIBRARY.followService(self.d, ctypes.c_uint32(now))
    def changed(self): return bool(LIBRARY.followChanged(self.d))
    def good(self, name, data): return bool(LIBRARY.followGood(self.d, NUMBER[name], bytes(data)))
    def set(self, name, data): LIBRARY.followSet(self.d, NUMBER[name], bytes(data))
    def acknowledge(self, channels=0xFFFF): return LIBRARY.followAcknowledge(self.d, channels)

    def state(self, name):
        out, data = (ctypes.c_int * 3)(), (ctypes.c_uint8 * 24)()
        LIBRARY.followState(self.d, NUMBER[name], out, data)
        return bool(out[0]), out[1], bytes(data[:out[2]])

    def pack(self):
        b = (ctypes.c_uint8 * 200)()
        return bytes(b[:LIBRARY.followPack(self.d, b)])

    def unpack(self, b): LIBRARY.followUnpack(self.d, bytes(b))

    def engine(self, raw, now_ms):
        value, level, flashing = (ctypes.c_float * 15)(), (ctypes.c_int * 13)(), (ctypes.c_int * 13)()
        LIBRARY.followEngine(self.d, (ctypes.c_int * 20)(*raw), ctypes.c_uint32(now_ms), value, level, flashing)
        return list(value), list(level), [bool(f) for f in flashing]


class Bus:
    """EFISes (settings_share.py) and the Feather. Frames arrive in order, some are lost."""

    def __init__(self, devices, loss=0.0, seed=1):
        self.now, self.loss, self.random = 1000, loss, random.Random(seed)
        self.queue, self.sent = [], []
        self.nodes = {d: self.share(d) for d in devices}
        self.feather = self.nodes[ss.BACKUP] = Feather(self.sender(ss.BACKUP))
        self.off = set()

    def sender(self, d):
        return lambda i, b: self.queue.append((d, i, b))

    def share(self, d):
        s = ss.SettingsShare(d, self.sender(d))
        for name, number in speeds_can.GROUP_NUMBER.items():
            s.add(number, speeds_can.GROUP_LENGTH[name], good(name))
        return s

    def run(self, seconds):
        for _ in range(int(seconds * 25)):
            self.now += 40
            for d, node in self.nodes.items():
                node.service(self.now)
            queue, self.queue = self.queue, []
            for source, i, b in queue:
                assert len(b) == 8 and i & 7 == source
                if source in self.off:
                    continue
                self.sent.append((i, b))
                for d, node in self.nodes.items():
                    if d != source and d not in self.off and self.random.random() >= self.loss:
                        node.heard(i, b, self.now)


def with_limits(name, **changes):
    return speeds_can.to_bytes(name, {**aircraft_settings.defaults()[name], **changes})


A = with_limits("engine_speed", high_alarm=4200)
B = with_limits("engine_speed", high_alarm=4400)
N = NUMBER["engine_speed"]


class Follow(unittest.TestCase):
    def test_built_in(self):
        f = Feather()
        for name in FOLLOWED:
            self.assertEqual(f.state(name), (False, 0, with_limits(name)), name)

    def test_takes_every_group_and_says_little(self):
        bus = Bus([2, 3])
        for name in FOLLOWED:
            data = {"engine_speed": A, "oil_pressure": with_limits(name, low_alarm=0.8), "cylinders": with_limits(name, egt_tc_1=9 - 1, cht_tc_4=1),
                    "electrical": with_limits(name, amps_zero=2048, amps_scale=20.0), "units": with_limits(name, temperature="F"),
                    "oil_temperature": with_limits(name, high_alarm=120.0),
                    "oil_pressure_points": with_limits(name, ohms_1=12.0),
                    "oil_temperature_points": with_limits(name, ohms_1=500.0),
                    "clock": with_limits(name, utc_offset=-5, daylight_saving="on")}[name]
            self.assertTrue(bus.nodes[2].edit(NUMBER[name], data), name)
        bus.run(40)
        for name in FOLLOWED:
            self.assertEqual(bus.feather.state(name), (True, 1, bus.nodes[2].groups[NUMBER[name]].data), name)
        self.assertTrue(bus.feather.changed())
        requests = [b for i, b in bus.sent if i == ss.REQUEST_ID + ss.BACKUP]
        self.assertEqual(len(requests), len(FOLLOWED))
        self.assertTrue(all(b[3] == 0 for b in requests))       # only looking: nothing is agreed by it
        self.assertFalse(any(i in (ss.SUMMARY_ID + ss.BACKUP, ss.DATA_ID + ss.BACKUP) for i, _ in bus.sent))

    def test_built_in_values_of_others_are_not_a_copy(self):
        bus = Bus([2])
        bus.run(30)
        self.assertFalse(bus.feather.state("engine_speed")[0])
        self.assertFalse(any(i & 7 == ss.BACKUP for i, _ in bus.sent))

    def test_a_change_with_frames_lost(self):
        for seed in range(20):
            bus = Bus([2, 3], loss=0.2, seed=seed)
            bus.nodes[2].edit(N, A)
            bus.run(100)
            self.assertEqual(bus.feather.state("engine_speed")[2], A)
            bus.nodes[3].edit(N, B)
            bus.run(150)
            self.assertEqual(bus.feather.state("engine_speed")[2], B)

    def test_an_old_copy_is_not_taken(self):
        bus = Bus([2, 3])
        bus.nodes[2].edit(N, A)
        bus.run(30)
        bus.off.add(3)                      # a display switched off during a change
        bus.nodes[2].edit(N, B)
        bus.run(30)
        self.assertEqual(bus.feather.state("engine_speed")[2], B)
        bus.off.clear()
        for _ in range(60):
            bus.run(1)
            self.assertEqual(bus.feather.state("engine_speed")[2], B)

    def test_displays_that_do_not_match(self):
        bus = Bus([2, 3])
        bus.nodes[2].edit(N, A)
        bus.run(30)
        bus.off.add(3)
        bus.nodes[3].edit(N, B)
        bus.nodes[2].edit(N, with_limits("engine_speed", high_alarm=4300))
        bus.run(30)
        before = bus.feather.state("engine_speed")
        bus.off.clear()
        bus.run(200)
        self.assertTrue(bus.nodes[2].groups[N].differs)
        self.assertEqual(bus.feather.state("engine_speed"), before)      # keeps what it has
        self.assertTrue(bus.nodes[2].choose(N, True, bus.now))
        bus.run(30)
        self.assertEqual(bus.feather.state("engine_speed")[2], B)

    def test_displays_wiped_and_set_up_again(self):
        bus = Bus([2])
        for data in (A, B, A, B):
            bus.nodes[2].edit(N, data)
        bus.run(30)
        self.assertEqual(bus.feather.state("engine_speed")[1:], (4, B))
        bus.nodes[2] = bus.share(2)
        bus.nodes[2].edit(N, A)
        bus.run(20)
        self.assertEqual(bus.feather.state("engine_speed")[2], B)
        bus.run(60)
        self.assertEqual(bus.feather.state("engine_speed"), (True, 1, A))

    def test_bad_values_and_a_wrong_checksum(self):
        f = Feather()
        for data, check in ((bytes(12), None), (A, 1)):
            check = ss.checksum(data) if check is None else check
            f.heard(ss.SUMMARY_ID + 2, struct.pack("<BHHHB", N, 5, 5, check, ss.HAS_COPY), 1000)
            f.heard(ss.DATA_ID + 2, struct.pack("<BBHBHB", N, 0, 5, 12, check, ss.LAYOUT), 1010)
            for p in range(2):
                f.heard(ss.DATA_ID + 2, bytes([N, p + 1]) + data[6 * p:6 * p + 6], 1020)
            self.assertFalse(f.state("engine_speed")[0])
            f.service(9000)

    def test_flash(self):
        bus = Bus([2])
        bus.nodes[2].edit(N, A)
        bus.run(20)
        saved, again = bus.feather.pack(), Feather()
        self.assertLessEqual(2 + len(saved) + 2, 160)           # ENGINE_RECORD_MOST
        again.unpack(saved)
        for name in FOLLOWED:
            self.assertEqual(again.state(name), bus.feather.state(name))
        again = Feather()
        again.unpack(bytes([1, 1, 0]) + bytes(12) + saved[15:])  # values that are not good
        self.assertFalse(again.state("engine_speed")[0])


class Checks(unittest.TestCase):
    def test_the_same_as_the_efis(self):
        """Settings with one to three bytes changed: both take them or both refuse."""
        f, r = Feather(), random.Random(7)
        for name in FOLLOWED:
            check, taken = good(name), 0
            for _ in range(20000):
                data = bytearray(with_limits(name))
                for _ in range(r.randint(1, 3)):
                    i = r.randrange(len(data))
                    data[i] = r.choice((0, 1, 2, 7, 8, 127, 128, 255, data[i] - 1 & 255, data[i] + 1 & 255, r.randrange(256)))
                    if r.random() < 0.2 and i + 1 < len(data):
                        data[i:i + 2] = b"\xff\x7f"
                expected = check(data)
                taken += expected
                self.assertEqual(f.good(name, data), expected, f"{name} {list(data)}")
            self.assertGreater(taken, 200, name)


KEYS = ("rpm", "oil_p", "oil_t", "volts", "amps")


class Engine(unittest.TestCase):
    """The same frames and settings to the Feather's rules and the EFIS's."""

    def both(self, seed, **changes):
        r, hand = random.Random(seed), random.Random(seed)
        settings = aircraft_settings.defaults()
        for name, change in changes.items():
            settings[name].update(change)
            self.assertIsNone(aircraft_settings.GROUPS[name][1](settings[name]))
        f, e = Feather(), engine_data.EngineData(0.0)
        for name in FOLLOWED:
            f.set(name, speeds_can.to_bytes(name, settings[name]))
        e.use(settings)
        tc, cj = [600, 650, 700, 640, 180, 190, 170, 175], 20
        oil_t, oil_p, supply, rpm, current = 150, 390, 800, [14700, 4900], 2100
        seen = set()
        for step in range(1, 6000):
            now = step * 0.2
            walk = lambda v, by, low, high: max(low, min(high, v + r.randint(-by, by)))
            tc = [walk(v, 12, -80, 1090) for v in tc]
            oil_t, oil_p = walk(oil_t, 25, 0, 3908), walk(oil_p, 20, 0, 3908)
            supply, current = walk(supply, 6, 500, 1000), walk(current, 60, 0, 3908)
            rpm = [walk(rpm[0], 700, 0, 52000), walk(rpm[1], 300, 0, 9000)]
            heard = step % 700 > 12
            if heard:
                e.on_frame(engine_data.ID_TC_1_4, struct.pack("<4h", *tc[:4]), now)
                e.on_frame(engine_data.ID_TC_5_8, struct.pack("<4h", *tc[4:]), now)
                e.on_frame(engine_data.ID_ANALOG, struct.pack("<4H", oil_t, oil_p, 0, 0), now)
                e.on_frame(engine_data.ID_SUPPLY, struct.pack("<hH", cj, supply), now)
                e.on_frame(engine_data.ID_RPM_MAP, struct.pack("<4H", *rpm, 1500, current), now)
            else:
                e._frames.clear()
            facts = e.evaluate(now)
            value, level, flashing = f.engine([heard] * 5 + tc + [cj, oil_t, oil_p, supply, *rpm, current], round(now * 1000))
            expected = [facts[k] for k in ("rpm", "oil_p_bar", "oil_t_c", "volts", "amps")] + facts["egt_c"] + facts["cht_c"]
            for got, want in zip(value, expected):
                if want is None:
                    self.assertTrue(math.isnan(got), f"step {step}: {value} {expected}")
                else:
                    self.assertAlmostEqual(got, want, delta=max(0.02, abs(want) * 1e-4), msg=f"step {step}")
            self.assertEqual([{None: 0, "lo": -1, "hi": 1}[facts["off_scale"][k]] for k in ("oil_p", "oil_t")], value[13:])
            levels = [e._levels[k] for k in KEYS] + e._levels["egt"] + e._levels["cht"]
            order = [0, 1, 2, 3, 4, *range(5, 13)]
            self.assertEqual([level[i] for i in order], levels, f"step {step}: {expected}")
            acked = [e._acked[k] for k in KEYS] + e._acked["egt"] + e._acked["cht"]
            self.assertEqual(flashing, [x == 2 and not s for x, s in zip(levels, acked)], f"step {step}")
            if hand.random() < 0.1:         # acknowledged on another display: the same ones (no manifold pressure on the Feather)
                channels = hand.randrange(1 << 14)
                self.assertEqual(f.acknowledge(channels), e.acknowledge(channels) & ~(1 << 5), f"step {step}")
            seen.update((k, x) for k, x in enumerate(levels))
        return seen

    def test_built_in_settings(self):
        self.assertGreater(len(self.both(1)), 20)

    def test_every_limit(self):
        seen = set()
        for seed in range(2, 8):
            seen |= self.both(
                seed, engine_speed={"pulses_1": 6, "pulses_2": 2, "low_alarm": 500, "low_caution": 700, "show": ("rpm1", "rpm2", "highest")[seed % 3]},
                oil_pressure={"high_caution": 4.0, "high_alarm": 5.0},
                cylinders={"egt_high_caution": 700, "cht_probes": ("one_per_head", "two_per_head")[seed % 2], "egt_tc_1": 5, "cht_tc_1": 1,
                           "cht_tc_3": None if seed < 5 else 7},
                electrical={"amps_zero": 2048, "amps_scale": 20, "amps_low_alarm": -20, "amps_low_caution": -10, "amps_high_caution": 20,
                            "amps_high_alarm": 30, "volts_correction": -0.3, "amps_direction": ("normal", "reversed")[seed % 2]})
        self.assertEqual({(i, x) for i in range(13) for x in range(3)} - seen, set())        # every level of every channel

    def test_every_sender_and_probe(self):
        rising = {"ohms_1": 240, "bar_1": 0, "ohms_2": 33, "bar_2": 6, "ohms_3": 100, "bar_3": 3, "ohms_4": 150, "bar_4": 2,
                  "ohms_5": 60, "bar_5": 4.5}               # (not in order, and falling with the resistance)
        for seed, (pressure, temperature, probes) in enumerate((("vdo_2", "vdo_120", "J"), ("vdo_10", "vdo_150", "K"),
                                                                ("custom", "custom", "J"), ("vdo_5", "vdo_120", "K"))):
            self.both(20 + seed, oil_pressure={"sender": pressure}, oil_temperature={"sender": temperature},
                      cylinders={"cht_type": probes}, oil_pressure_points=rising if seed == 2 else {},
                      oil_temperature_points={"ohms_1": 600, "c_1": 20} if seed == 2 else {})

    def test_every_number_of_every_sender(self):
        """Each raw number once, against the EFIS's own functions."""
        settings = aircraft_settings.defaults()
        points = settings["oil_pressure_points"], settings["oil_temperature_points"]
        for pressure in ("vdo_2", "vdo_5", "vdo_10", "custom"):
            for temperature in ("vdo_120", "vdo_150", "custom"):
                f = Feather()
                f.set("oil_pressure", with_limits("oil_pressure", sender=pressure))
                f.set("oil_temperature", with_limits("oil_temperature", sender=temperature))
                for raw in range(0, 3909):
                    value = f.engine([1] * 5 + [100] * 8 + [20, raw, raw, 800, 0, 0, 0], 1000)[0]
                    p = engine_data.oil_pressure_bar(engine_data.sender_ohms(raw, engine_data.OILP_PULLUP_OHM), pressure, points[0])
                    t = engine_data.oil_temp_c(engine_data.sender_ohms(raw, engine_data.OILT_PULLUP_OHM), temperature, points[1])
                    for got, off, (want, scale) in ((value[1], value[13], p), (value[2], value[14], t)):
                        self.assertEqual(math.isnan(got), want is None, (pressure, temperature, raw))
                        if want is not None:
                            self.assertAlmostEqual(got, want, delta=0.02, msg=f"{pressure} {temperature} {raw}")
                            self.assertEqual({None: 0, "lo": -1, "hi": 1}[scale], off, (pressure, temperature, raw))

    def test_points_that_make_no_curve(self):
        f = Feather()
        f.set("oil_pressure", with_limits("oil_pressure", sender="custom"))
        raw = [1] * 5 + [100] * 8 + [20, 150, 390, 800, 14700, 0, 0]
        self.assertFalse(math.isnan(f.engine(raw, 1000)[0][1]))
        f.set("oil_pressure_points", with_limits("oil_pressure_points", bar_3=0.5))
        self.assertTrue(math.isnan(f.engine(raw, 1000)[0][1]))

    def test_acknowledged(self):
        f = Feather()
        fine = [1] * 5 + [100] * 8 + [20, 300, 1000, 800, 2100 * 6, 0, 0]
        fast = fine[:17] + [4100 * 6] + fine[18:]
        f.engine(fine, 11000)
        self.assertTrue(f.engine(fast, 12000)[2][0])
        f.acknowledge()
        self.assertEqual((f.engine(fast, 13000)[1][0], f.engine(fast, 13000)[2][0]), (2, False))
        f.engine(fine, 14000)
        self.assertTrue(f.engine(fast, 15000)[2][0])            # gone and back: a new alarm


if __name__ == "__main__":
    unittest.main()
