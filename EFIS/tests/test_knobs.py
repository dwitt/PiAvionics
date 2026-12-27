"""The two knobs' reading threads (aio_server.read_input) with pretend encoders, one good and one failing.
Needs the server's own libraries, so it is skipped on the Mac and run on the Pi:
python3 -m unittest discover -s tests -v"""
VERSION = "1.0.1"

import contextlib
import io
import os
import sys
import time
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
try:
    import aio_server as srv
except Exception as exc:       # missing libraries: skip
    srv = None
    SKIP_REASON = f"aio_server cannot be imported here: {exc}"


class Encoder:
    def __init__(self, position):
        self._position, self.fail = position, False

    @property
    def position(self):
        if self.fail:
            raise OSError(6, "No such device or address")
        return self._position


class Button:
    value = True        # pulled up: not pushed


@unittest.skipIf(srv is None, "" if srv else SKIP_REASON)
class Knobs(unittest.TestCase):
    def setUp(self):
        self.saved = (srv.KNOB_RETRY_INTERVAL, srv.KNOB_DEAD_RETRY_INTERVAL)
        srv.KNOB_RETRY_INTERVAL = srv.KNOB_DEAD_RETRY_INTERVAL = 0.02

    def tearDown(self):
        srv.KNOB_RETRY_INTERVAL, srv.KNOB_DEAD_RETRY_INTERVAL = self.saved

    def test_each_knob_has_its_own_values_and_one_failing_leaves_the_other(self):
        data = srv.AvionicsData()
        self.assertEqual((data.knob_ok, data.qnh_knob_ok), (False, False))
        qnh, lower = Encoder(-5), Encoder(-9)
        with contextlib.redirect_stdout(io.StringIO()) as log:
            srv.start_knob_thread(qnh, Button(), data, srv.UPPER_KNOB)
            srv.start_knob_thread(lower, Button(), data, srv.LOWER_KNOB)
            time.sleep(0.2)
            self.assertEqual((data.qnh_position, data.position), (5, 9))
            self.assertEqual((data.knob_ok, data.qnh_knob_ok), (True, True))
            qnh.fail, lower._position = True, -12
            time.sleep(0.4)
            self.assertEqual((data.qnh_position, data.position), (5, 12))
            self.assertEqual((data.knob_ok, data.qnh_knob_ok), (True, False))
            qnh.fail = False
            time.sleep(0.2)
            self.assertTrue(data.qnh_knob_ok)
        self.assertIn("Upper knob not answering", log.getvalue())
        self.assertNotIn("Lower knob not answering", log.getvalue())


if __name__ == "__main__":
    unittest.main()
