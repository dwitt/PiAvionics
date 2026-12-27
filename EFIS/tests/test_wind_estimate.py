"""The wind on the round display (WindEstimate.h) against the Pi's (support/windEstimate.mjs): the same samples through both.
From the EFIS directory:  python -m unittest tests.test_wind_estimate"""
import ctypes
import json
import os
import random
import shutil
import subprocess
import tempfile
import unittest

VERSION = "1.0.0"
HERE = os.path.dirname(os.path.abspath(__file__))
COMPILER = shutil.which("c++") or shutil.which("g++")
NODE = shutil.which("node")

JS = """import { WindEstimate } from %s;
let text = ''; for await (const part of process.stdin) text += part;
const w = new WindEstimate();
console.log(JSON.stringify(JSON.parse(text).map(([v, gs, track, tas, heading, turn, dt]) => {
    const r = w.update({ inputsValid: v, groundSpeed: gs, track, tas, heading, turnRate: turn, dt });
    return r ? [r.from, r.speed] : null; })));"""


@unittest.skipUnless(COMPILER and NODE, "needs a C++ compiler and node")
class WindTest(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        path = os.path.join(cls.dir, "wind.so")
        subprocess.run([COMPILER, "-std=c++17", "-Wall", "-shared", "-fPIC", "-o", path, os.path.join(HERE, "wind_estimate_c.cpp")], check=True)
        cls.lib = ctypes.CDLL(path)
        cls.lib.windNew.restype = ctypes.c_void_p
        cls.lib.windUpdate.argtypes = [ctypes.c_void_p, ctypes.c_int] + [ctypes.c_float] * 6 + [ctypes.POINTER(ctypes.c_float)]

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.dir)

    def round_display(self, samples):
        wind, out, result = self.lib.windNew(), (ctypes.c_float * 2)(), []
        for s in samples:
            result.append([out[0], out[1]] if self.lib.windUpdate(wind, *s, out) else None)
        return result

    def test_known_wind(self):
        # north at 100 knots true, over the ground 100 knots north and 20 east: 20 knots from the west
        r = self.round_display([(1, 101.98, 11.31, 100, 0, 0, 0.1)] * 100)
        self.assertIsNone(r[10])
        self.assertAlmostEqual(r[-1][0], 270, delta=0.1)
        self.assertAlmostEqual(r[-1][1], 20, delta=0.05)

    def test_same_as_the_pi(self):
        rng, samples, heading = random.Random(3), [], 350.0
        for i in range(6000):
            turn = 3.0 if i % 900 > 700 else rng.uniform(-1.5, 1.5)
            heading = (heading + turn * 0.05) % 360
            slow = 2500 < i < 2600
            samples.append([not 4000 < i < 4050, 20.0 if slow else 105 + rng.uniform(-4, 4), (heading + rng.uniform(-9, 9)) % 360,
                            98 + rng.uniform(-3, 3), heading, turn, rng.uniform(0.03, 0.07)])
        script = os.path.join(self.dir, "wind.mjs")
        with open(script, "w") as f:
            f.write(JS % json.dumps(os.path.join(HERE, "..", "support", "windEstimate.mjs")))
        run = subprocess.run([NODE, script], input=json.dumps(samples), capture_output=True, text=True, check=True)
        pi, here = json.loads(run.stdout), self.round_display(samples)
        self.assertGreater(sum(p is not None for p in pi), 5000)
        for p, r in zip(pi, here):
            self.assertEqual(p is None, r is None)
            if p:
                self.assertAlmostEqual((p[0] - r[0] + 180) % 360 - 180, 0, delta=0.1)
                self.assertAlmostEqual(p[1], r[1], delta=0.02)


if __name__ == "__main__":
    unittest.main()
