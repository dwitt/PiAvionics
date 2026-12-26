"""Settings kept the same on every display: settings_share.py (the Pi) and SettingsShare.h (the round display) on a
made up bus together, with frames lost, displays unplugged, switched off and changed while apart.
Run:  python3 tests/test_settings_share.py     (the round display's part needs a C++ compiler; without one, Pi only)"""
VERSION = "1.0.2"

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
import settings_share as ss

LENGTH = {6: 5, 7: 14}
GOOD = {6: lambda d: all(d), 7: lambda d: d[0] != 0}
SENDER = ctypes.CFUNCTYPE(None, ctypes.c_uint16, ctypes.POINTER(ctypes.c_uint8))
LIBRARY = None


def setUpModule():
    global LIBRARY, _dir
    compiler = shutil.which("c++") or shutil.which("g++")
    source = os.path.join(HERE, "settings_share_c.cpp")
    header = os.path.join(HERE, "../../ESP32-S3_EFIS/BackupEFIS/SettingsShare.h")
    if compiler and os.path.exists(header):
        _dir = tempfile.TemporaryDirectory()
        path = os.path.join(_dir.name, "share.so")
        subprocess.run([compiler, "-std=c++17", "-Wall", "-shared", "-fPIC", "-o", path, source], check=True)
        LIBRARY = ctypes.CDLL(path)
        LIBRARY.shareNew.restype = ctypes.c_void_p
        for name in ("Free", "Load", "Edit", "Choose", "Heard", "Service", "State"):
            getattr(LIBRARY, "share" + name).argtypes = None


class State:
    pass


class PiNode:
    def __init__(self, device, send):
        self.share = ss.SettingsShare(device, send)
        for n in LENGTH:
            self.share.add(n, LENGTH[n], GOOD[n])
        self.load, self.edit, self.choose = self.share.load, self.share.edit, self.share.choose
        self.heard, self.service = self.share.heard, self.share.service

    def state(self, n):
        g, s = self.share.groups[n], State()
        s.has, s.version, s.base, s.differs = g.has, g.version, g.base, g.differs
        s.data, s.theirs, s.taken = g.data, g.their_data if g.differs else None, g.taken_from
        return s


class RoundNode:
    def __init__(self, device, send):
        self.callback = SENDER(lambda i, b: send(i, bytes(b[:8])))
        self.s = ctypes.c_void_p(LIBRARY.shareNew(device, self.callback))

    def load(self, n, d, v, b): LIBRARY.shareLoad(self.s, n, bytes(d), v, b)
    def edit(self, n, d): return bool(LIBRARY.shareEdit(self.s, n, bytes(d)))
    def choose(self, n, theirs, now): return bool(LIBRARY.shareChoose(self.s, n, int(theirs), ctypes.c_uint32(now)))
    def heard(self, i, b, now): LIBRARY.shareHeard(self.s, i, bytes(b), ctypes.c_uint32(now))
    def service(self, now): LIBRARY.shareService(self.s, ctypes.c_uint32(now))

    def state(self, n):
        out, data, theirs = (ctypes.c_int * 6)(), (ctypes.c_uint8 * 24)(), (ctypes.c_uint8 * 24)()
        LIBRARY.shareState(self.s, n, out, data, theirs)
        s = State()
        s.has, s.version, s.base, s.differs, have, s.taken = out
        s.has, s.differs = bool(s.has), bool(s.differs)
        s.data = bytes(data[:LENGTH[n]])
        s.theirs = bytes(theirs[:LENGTH[n]]) if s.differs and have else None
        return s


class Bus:
    """The displays by device number, each on the bus or not. Frames arrive in order, some are lost."""

    def __init__(self, kinds, loss=0.0, seed=1):
        self.now, self.loss, self.random = 0, loss, random.Random(seed)
        self.kinds, self.queue, self.frames = kinds, [], []
        self.on = {d: True for d in kinds}
        self.nodes = {d: self.make(d) for d in kinds}

    def make(self, device):
        return self.kinds[device](device, lambda i, b: self.queue.append((device, i, b)))

    def restart(self, device):
        """Power off and on: only what is saved is left."""
        old = {n: self.nodes[device].state(n) for n in LENGTH}
        self.nodes[device] = self.make(device)
        for n, s in old.items():
            if s.has:
                self.nodes[device].load(n, s.data, s.version, s.base)

    def run(self, ms, step=40):
        for _ in range(ms // step):
            self.now += step
            for node in self.nodes.values():
                node.service(self.now)
            queue, self.queue = self.queue, []
            for source, i, b in queue:
                assert len(b) == 8 and i & 7 == source
                self.frames.append((i, b))
                for d, node in self.nodes.items():
                    if d != source and self.on[source] and self.on[d] and self.random.random() >= self.loss:
                        node.heard(i, b, self.now)

    def states(self, n=6):
        return {d: node.state(n) for d, node in self.nodes.items()}


A, B, C = bytes([35, 40, 87, 108, 171]), bytes([35, 40, 87, 112, 171]), bytes([35, 40, 87, 105, 171])


class Rules(unittest.TestCase):
    pairs = [(PiNode, PiNode)]

    def pair(self):
        if LIBRARY is not None and len(self.pairs) == 1:
            self.pairs = [(PiNode, PiNode), (PiNode, RoundNode), (RoundNode, PiNode), (RoundNode, RoundNode)]
        for x, y in self.pairs:
            with self.subTest(pi=x.__name__, round=y.__name__):
                yield Bus({2: x, 3: y})

    def same(self, bus, data, n=6):
        for d, s in bus.states(n).items():
            self.assertEqual((d, s.data, s.has, s.differs, s.version == s.base), (d, data, True, False, True))

    def test_a_change_on_either_is_followed(self):
        for bus in self.pair():
            bus.nodes[2].load(6, A, 1, 1)
            bus.run(3000)
            self.same(bus, A)
            bus.nodes[3].edit(6, B)
            bus.run(300)
            self.assertEqual(bus.nodes[2].state(6).data, B)
            self.assertEqual(bus.nodes[2].state(6).taken, 3)
            bus.run(3000)
            self.same(bus, B)
            bus.nodes[2].edit(6, C)
            bus.run(3000)
            self.same(bus, C)

    def test_built_in_values_are_never_sent(self):
        for bus in self.pair():
            bus.run(10000)
            self.assertFalse([i for i, b in bus.frames if i >= ss.DATA_ID or b[7]])
            self.assertFalse(any(s.has for s in bus.states().values()))

    def test_changed_on_one_while_apart(self):
        for bus in self.pair():
            bus.nodes[2].load(6, A, 4, 4)
            bus.run(3000)
            bus.on[3] = False
            bus.nodes[3].edit(6, C)
            bus.nodes[3].edit(6, B)
            bus.run(3000)
            bus.restart(3)
            bus.on[3] = True
            bus.run(5000)
            self.same(bus, B)

    def apart(self, bus):
        bus.nodes[2].load(6, A, 4, 4)
        bus.run(3000)
        bus.on[3] = False
        bus.nodes[2].edit(6, C)
        bus.nodes[3].edit(6, B)
        bus.run(3000)
        bus.on[3] = True
        bus.run(5000)

    def test_changed_on_both_while_apart(self):
        for where in (2, 3):
            for theirs in (False, True):
                for bus in self.pair():
                    self.apart(bus)
                    s = bus.states()
                    self.assertEqual((s[2].data, s[2].theirs, s[3].data, s[3].theirs), (C, B, B, C))
                    self.assertTrue(s[2].differs and s[3].differs)
                    self.assertTrue(bus.nodes[where].choose(6, theirs, bus.now))
                    bus.run(3000)
                    self.same(bus, (C if where == 2 else B) if not theirs else (B if where == 2 else C))

    def test_a_restart_before_choosing(self):
        for bus in self.pair():
            self.apart(bus)
            bus.restart(2)
            bus.run(5000)
            self.assertTrue(all(s.differs and s.theirs for s in bus.states().values()))
            bus.nodes[2].choose(6, True, bus.now)
            bus.restart(3)
            bus.run(20000)
            self.same(bus, B)

    def test_unplugged_again_there_is_nothing_to_choose(self):
        for bus in self.pair():
            self.apart(bus)
            bus.on[3] = False
            bus.run(ss.DIFFERS_MS + 1000)
            self.assertFalse(any(s.differs for s in bus.states().values()))
            self.assertFalse(bus.nodes[2].choose(6, False, bus.now))

    def test_a_second_change_right_after_the_first(self):
        # the second comes while the other display is taking the first: that is not a disagreement
        for first in (2, 3):
            for wait in range(0, 600, 40):
                for bus in self.pair():
                    bus.nodes[2].load(6, A, 4, 4)
                    bus.run(3000)
                    bus.nodes[first].edit(6, B)
                    bus.run(wait)
                    bus.nodes[first].edit(6, C)
                    for _ in range(100):
                        bus.run(40)
                        self.assertFalse(any(s.differs for s in bus.states().values()), wait)
                    self.same(bus, C)

    def test_a_group_of_several_pieces(self):
        for bus in self.pair():
            long = bytes(range(1, 15))
            bus.nodes[3].edit(7, long)
            bus.run(3000)
            self.same(bus, long, 7)

    def test_values_that_are_not_good(self):
        for bus in self.pair():
            self.assertFalse(bus.nodes[2].edit(6, bytes(5)))
            self.assertFalse(bus.nodes[3].edit(6, bytes(5)))

    def test_the_older_copies_of_the_first_version(self):
        # the Pi's file starts at version 1, the round display's saved speeds at 0: the Pi's win, as before
        for bus in self.pair():
            bus.nodes[2].load(6, A, 1, 1)
            bus.nodes[3].load(6, B, 0, 0)
            bus.run(5000)
            self.same(bus, A)


class Chance(unittest.TestCase):
    """Anything may happen in any order. Nothing changed by a person is lost without being shown."""

    def one(self, seed):
        r = random.Random(seed)
        kinds = [PiNode, RoundNode] if LIBRARY is not None else [PiNode]
        bus = Bus({2: r.choice(kinds), 3: r.choice(kinds)}, loss=r.choice((0, 0.1, 0.3)), seed=seed)
        # Every set of values, and the sets it was made from (what the person making it saw)
        came_from, number, value = {None: set()}, 0, {2: None, 3: None}

        def look():
            """New values on a display: they must come from the ones that were there, or have been chosen."""
            for d in (2, 3):
                s = bus.nodes[d].state(6)
                data = s.data if s.has else None
                if data != value[d]:
                    self.assertTrue(value[d] is None or value[d] in came_from[data],
                                    f"seed {seed}: {value[d]} was lost to {data}")
                    value[d] = data

        for _ in range(r.randrange(5, 40)):
            what, d = r.random(), r.choice((2, 3))
            if what < 0.35:
                old = value[d]
                number += 1
                new = bytes([1 + number % 250, 1 + number // 250, 9, 9, 9])
                came_from[new] = came_from[old] | {old}
                bus.nodes[d].edit(6, new)
            elif what < 0.5:
                bus.on[3] = not bus.on[3]
            elif what < 0.6:
                bus.restart(d)
            elif what < 0.8:
                s = bus.nodes[d].state(6)
                if s.theirs:
                    theirs = r.random() < 0.5
                    kept, lost = (s.theirs, s.data) if theirs else (s.data, s.theirs)
                    self.assertTrue(bus.nodes[d].choose(6, theirs, bus.now))
                    came_from[kept] = came_from[kept] | came_from[lost] | {lost}
                    for values in came_from.values():       # and what was made from it
                        if kept in values:
                            values |= {lost}
            look()
            for _ in range(r.randrange(1, 60)):
                bus.run(80)
                look()

        # In the end, all plugged in: the same, or both say they differ; after a choice the same
        bus.on[3], bus.loss = True, 0
        bus.run(ss.DIFFERS_MS + 5000)
        s = bus.states()
        if s[2].differs or s[3].differs:
            self.assertTrue(s[2].theirs == s[3].data and s[3].theirs == s[2].data, f"seed {seed}")
            bus.nodes[r.choice((2, 3))].choose(6, r.random() < 0.5, bus.now)
            bus.run(20000)
            s = bus.states()
        self.assertFalse(s[2].differs or s[3].differs, f"seed {seed}")
        self.assertEqual((s[2].data, s[2].version, s[2].base), (s[3].data, s[3].version, s[3].base), f"seed {seed}")

    def several(self, seed):
        """The same with three to six displays, and only what matters in the end: nothing keeps asking or differing, and
        after the pilot's choices every display has the same."""
        r = random.Random(seed)
        kinds = [PiNode, RoundNode] if LIBRARY is not None else [PiNode]
        devices = [2] + sorted(r.sample((3, 4, 5, 6, 7), r.randrange(2, 6)))
        bus = Bus({d: r.choice(kinds) for d in devices}, loss=r.choice((0, 0.1, 0.3)), seed=seed)
        made = set()
        for i in range(r.randrange(5, 40)):
            what, d = r.random(), r.choice(devices)
            if what < 0.35:
                made.add(bytes([1 + i, 9, 9, 9, 9]))
                bus.nodes[d].edit(6, bytes([1 + i, 9, 9, 9, 9]))
            elif what < 0.55:
                bus.on[d] = not bus.on[d]
            elif what < 0.65:
                bus.restart(d)
            elif what < 0.75 and bus.nodes[d].state(6).theirs:
                self.assertTrue(bus.nodes[d].choose(6, r.random() < 0.5, bus.now))
            bus.run(r.randrange(80, 5000))
        bus.on, bus.loss = {d: True for d in devices}, 0
        bus.run(ss.DIFFERS_MS + 5000)
        for choices in range(len(devices) + 1):
            states = bus.states()
            differing = [d for d, s in states.items() if s.theirs]
            if not differing:
                break
            self.assertTrue(bus.nodes[r.choice(differing)].choose(6, r.random() < 0.5, bus.now), f"seed {seed}")
            bus.run(20000)
        s = list(bus.states().values())
        self.assertFalse(any(x.differs for x in s), f"seed {seed}")
        self.assertEqual(len({(x.data, x.version, x.base) for x in s if made}), 1 if made else 0, f"seed {seed}")
        if made:
            self.assertIn(s[0].data, made)

    def test_several_displays_by_chance(self):
        for seed in range(int(os.environ.get("SEEDS", "150"))):
            self.several(seed)

    def test_four_round_displays_follow_one_change(self):
        for seed in range(20):
            kinds = [PiNode, RoundNode] if LIBRARY is not None else [PiNode]
            bus = Bus({d: random.Random(seed * 10 + d).choice(kinds) for d in (2, 3, 4, 5, 6)})
            bus.nodes[2].load(6, A, 4, 4)
            bus.run(15000)
            for d, data in ((5, B), (3, C), (2, A), (6, B)):
                bus.nodes[d].edit(6, data)
                bus.run(1000)
                self.assertEqual([(s.data, s.differs) for s in bus.states().values()], [(data, False)] * 5)

    def test_two_that_agree_are_shown_as_one(self):
        # a third that differs from both keeps showing the first it heard, so the page does not change back and forth
        kinds = [PiNode, RoundNode] if LIBRARY is not None else [PiNode]
        for kind in kinds:
            bus = Bus({2: kind, 3: kind, 4: kind})
            bus.nodes[2].load(6, A, 4, 4)
            bus.run(3000)
            bus.on[4] = False
            bus.nodes[4].edit(6, C)
            bus.nodes[2].edit(6, B)
            bus.run(3000)
            bus.on[4] = True
            bus.run(5000)
            for _ in range(200):
                bus.run(80)
                self.assertEqual(bus.nodes[4].state(6).theirs, B)
            bus.nodes[4].choose(6, False, bus.now)
            bus.run(3000)
            self.assertEqual([(s.data, s.differs) for s in bus.states().values()], [(C, False)] * 3)

    def test_by_chance(self):
        for seed in range(int(os.environ.get("SEEDS", "150"))):
            self.one(seed)


if __name__ == "__main__":
    unittest.main()
