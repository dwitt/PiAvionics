"""Runs the real aio_server handlers and receive loop with a fake CAN reader.
Needs the server's own libraries (aiohttp, python-can, ...), so it is skipped where they are not
installed (for example on the Mac) and is run on the Pi:  python3 -m unittest discover -s tests -v"""
VERSION = "1.7.17"

import asyncio
import contextlib
import io
import json
import os
import struct
import tempfile
import sys
import time
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
try:
    import aio_server as srv
except Exception as exc:       # missing libraries: skip
    srv = None
    SKIP_REASON = f"aio_server cannot be imported here: {exc}"
else:
    DEFAULT_NULL_INVALID_VALUES = srv.NULL_INVALID_VALUES      # before the tests change it


class FakeMsg:
    def __init__(self, can_id, data, extended=False, remote=False):
        self.arbitration_id = can_id
        self.is_extended_id, self.is_remote_frame = extended, remote
        self.data = bytes(data)


class FakeReader:
    """Gives the receive loop its messages, then cancels it."""
    def __init__(self, msgs):
        self.msgs = list(msgs)

    async def get_message(self):
        if not self.msgs:
            raise asyncio.CancelledError()
        return self.msgs.pop(0)


def heartbeat(number, state=1, mask=0x07, uptime=100):
    return FakeMsg(0x700 + number, bytes([number, 1, 0, 15, state, mask, uptime & 255, uptime >> 8]))


def air_frame(airspeed=112, altitude=2400, vsi=0):
    return FakeMsg(0x28, struct.pack("<hih", airspeed, altitude, vsi))


def ahrs_frame(yaw=900, pitch=20, roll=-30, turn=0):
    return FakeMsg(0x48, struct.pack("<hhhh", yaw, pitch, roll, turn))


def oat_frame(oat=228, tas=1180):
    return FakeMsg(0x2A, struct.pack("<hBhBBB", oat, 0, tas, 0, 0, 0))


def time_frame(hour=14, minute=32, second=10, day=26, month=12, year=26):
    return FakeMsg(0x66, bytes([year, month, day, hour, minute, second, 0, 0]))


def pressure_frame(static=9420, temperature=22, differential=620):
    return FakeMsg(0x2B, struct.pack("<hbhbbb", static, temperature, differential, 0, 0, 0))


def qnh_frame(can_id, inhg_x100):
    return FakeMsg(can_id, struct.pack("<hhBBBB", round(inhg_x100 / 2.95299875), inhg_x100 * 4, 0, 0, 0, 0))


def accel_frame(x=10, y=-20, z=981, calibration=3):
    return FakeMsg(0x49, struct.pack("<hhhh", x, y, z, calibration))


MARKER16 = 0x7FFF
MARKER32 = 0x7FFFFFFF


def gps_speed_frame(speed=112, altitude=2410, true_track=2, mag_track=352):
    return FakeMsg(0x64, struct.pack("<hhhh", speed, altitude, true_track, mag_track))


def gps_position_frame(latitude=43384272, longitude=-80104167):
    return FakeMsg(0x63, struct.pack("<ll", latitude, longitude))


def gps_status_frame(fix_quality=2, fix_type=3, satellites=12, declination=-10):
    # byte 3 is the magnetic declination, whole degrees, East positive (0x7F = not calculated yet)
    return FakeMsg(0x65, struct.pack("<BBBbhh", fix_quality, fix_type, satellites, declination, 90, 130))


def run_loop(data, times, msgs):
    try:
        asyncio.run(srv.process_can_messages(FakeReader(msgs), data, times))
    except asyncio.CancelledError:
        pass


class FakeBus:
    """Records what is sent; `error` makes every send fail like a bus nothing acknowledges."""
    def __init__(self, error=None):
        self.sent = []
        self.error = error

    def send(self, msg, timeout=None):
        if self.error is not None:
            raise self.error
        self.sent.append((msg.arbitration_id, bytes(msg.data), timeout))


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class ServerGlueTests(unittest.TestCase):
    def setUp(self):
        srv.NULL_INVALID_VALUES = False
        self.data = srv.AvionicsData()
        self.times = {}
        self.data._status.start = time.monotonic() - 60           # past the start-up grace period

    def healthy(self, imu_mask=0x07, air_mask=0x0F, gps_mask=0x03):
        run_loop(self.data, self.times, [
            heartbeat(1, 1, imu_mask), heartbeat(2, 1, air_mask), heartbeat(3, 1, gps_mask),
            air_frame(), ahrs_frame(), oat_frame(), gps_status_frame(),
        ])

    def test_healthy_run(self):
        self.healthy()
        snap = srv.update_status(self.data, self.times, time.monotonic())
        self.assertTrue(self.data.valid["airspeed"])
        self.assertTrue(self.data.valid["attitude"])
        self.assertEqual(self.data.airspeed, 112)
        self.assertEqual(self.data.altitude, 2400)
        self.assertEqual(self.data.modules["air"]["version"], "1.0.15")
        self.assertEqual(self.data.modules["imu"]["state"], 1)
        json.dumps({k: v for k, v in self.data.__dict__.items() if not k.startswith("_")})

    def test_rdac_frames_reach_the_engine_values(self):
        run_loop(self.data, self.times, [
            FakeMsg(0x205, bytes.fromhex("280173001c0f1c0f")), FakeMsg(0x207, bytes.fromhex("0e00ad02")),
            FakeMsg(0x208, bytes.fromhex("00000000c105440f")),
        ])
        engine = self.data._engine.evaluate(time.monotonic())
        self.assertTrue(engine["rdac"])
        self.assertAlmostEqual(engine["volts"], 11.94, delta=0.01)
        self.assertAlmostEqual(engine["oil_p_bar"], 0.54, delta=0.02)
        json.dumps(engine)

    def test_qnh_from_any_id_in_the_block_is_adopted(self):
        run_loop(self.data, self.times, [qnh_frame(0x2D, 3010)])
        self.assertEqual((self.data._qnh.value, self.data._qnh.is_set), (3010, True))
        run_loop(self.data, self.times, [qnh_frame(0x2E, 3015), qnh_frame(0x2F, 3020)])
        self.assertEqual(self.data._qnh.value, 3020)

    def test_qnh_accept_from_the_page_sets_and_sends_2992(self):
        handler = srv.MyWebSocketResponse()
        sent = []
        handler.data = self.data
        handler.can_bus = type("Bus", (), {"send": lambda _, message: sent.append(message)})()
        accept = type("Message", (), {"data": 'json{"qnh_accept": true}'})()
        handler.process_json_data(accept)
        self.assertEqual((self.data._qnh.value, self.data._qnh.is_set, self.data.qnh_set), (2992, True, True))
        handler.process_json_data(accept)
        self.assertEqual([(m.arbitration_id, struct.unpack("<hh", bytes(m.data[:4]))) for m in sent], [(0x2E, (1013, 11968))])

    def live_web(self, pitch=0.0, change=0):
        web = srv.MyWebSocketResponse()
        web.data = self.data
        web.can_bus = FakeBus()
        with tempfile.TemporaryDirectory() as directory:
            web.aircraft_settings = srv.aircraft_settings.AircraftSettings(os.path.join(directory, "none.json"), log=lambda _: None)
        web.aircraft_settings.set_pitch_offset(pitch, change)
        self.data._live.load(round(pitch * 10), change)
        return web

    def test_a_bug_from_the_page_goes_out_and_one_from_the_bus_comes_in(self):
        web = self.live_web()
        web.service_live()
        self.assertEqual((web.can_bus.sent, self.data.bugs), ([], {"altitude_bug": None, "heading_bug": None}))
        web.process_json_data(type("Message", (), {"data": 'json{"heading_bug": 270}'})())
        self.assertEqual(web.can_bus.sent[0][:2], (0x49A, struct.pack("<BBbBhh", 4, 4, 0, 0, 0, 270)))
        run_loop(self.data, self.times, [FakeMsg(0x49B, struct.pack("<BBbBhh", 6, 2, 0, 0, 4500, 270))])
        web.service_live()
        self.assertEqual(self.data.bugs, {"altitude_bug": 4500, "heading_bug": 270})
        for bad in ('"x"', "true", "400", "null"):
            web.process_json_data(type("Message", (), {"data": 'json{"heading_bug": %s}' % bad})())
        self.assertEqual(self.data.bugs["heading_bug"], 270)

    def test_the_pitch_offset_follows_the_one_changed_last(self):
        web = self.live_web(1.0, 4)
        run_loop(self.data, self.times, [FakeMsg(0x49B, struct.pack("<BBbBhh", 1, 0, -20, 3, 0, 0))])     # an older one
        web.service_live()
        self.assertEqual(web.aircraft_settings.settings["attitude"], {"pitch_offset": 1.0, "change": 4})
        self.assertEqual(web.can_bus.sent[-1][1], struct.pack("<BBbBhh", 1, 0, 10, 4, 0, 0))
        run_loop(self.data, self.times, [FakeMsg(0x49B, struct.pack("<BBbBhh", 1, 1, -20, 5, 0, 0))])     # a newer one
        web.service_live()
        self.assertEqual(self.data.aircraft["attitude"], {"pitch_offset": -2.0, "change": 5})
        web.process_json_data(type("Message", (), {"data": 'json{"pitch_offset": 0.5}'})())
        self.assertEqual(web.aircraft_settings.settings["attitude"], {"pitch_offset": 0.5, "change": 6})

    def test_qnh_out_of_range_is_ignored(self):
        run_loop(self.data, self.times, [qnh_frame(0x2D, 3200)])
        self.assertEqual((self.data._qnh.value, self.data._qnh.is_set), (2992, False))

    def test_air_report_in_0x2b_is_read_and_a_mismatch_flagged(self):
        run_loop(self.data, self.times, [qnh_frame(0x2D, 3010)])
        report = lambda: FakeMsg(0x2B, struct.pack("<hbhhB", 9420, 22, 620, 2992, 0))
        run_loop(self.data, self.times, [report()])
        now = time.monotonic()
        self.assertFalse(self.data._qnh.mismatch(now))
        self.data._qnh.on_air_report(2992, 0, now)
        self.assertFalse(self.data._qnh.mismatch(now))
        self.data._qnh.on_air_report(2992, 0, now + 2.5)
        self.assertTrue(self.data._qnh.mismatch(now + 2.5))

    def test_service_sends_a_change_on_0x2e_and_publishes_state(self):
        web = srv.MyWebSocketResponse()
        web.data = self.data
        web.can_bus = FakeBus()
        self.data._qnh.on_user(2992, time.monotonic())
        self.data._qnh.on_user(3005, time.monotonic())
        web.service_qnh()
        self.assertEqual(len(web.can_bus.sent), 1)
        can_id, payload, _ = web.can_bus.sent[0]
        self.assertEqual(can_id, 0x2E)
        self.assertEqual(struct.unpack("<hhBBBB", payload)[:2], (round(3005 / 2.95299875), 3005 * 4))
        self.assertEqual(self.data.controller_state["qnh"], 3005)
        self.assertTrue(self.data.qnh_set)

    def test_pitot_lost_flags_but_keeps_the_number_while_gate_is_off(self):
        self.healthy(air_mask=0x0E)
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertFalse(self.data.valid["airspeed"])
        self.assertTrue(self.data.valid["altitude"])
        self.assertEqual(self.data.airspeed, 112)                 # old display keeps working
        self.assertFalse(self.data.modules["air"]["sensors"]["pitot"])
        self.assertTrue(self.data.modules["air"]["sensors"]["static"])

    def test_pitot_lost_clears_the_number_when_gate_is_on(self):
        srv.NULL_INVALID_VALUES = True
        self.healthy(air_mask=0x0E)
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertIsNone(self.data.airspeed)
        self.assertEqual(self.data.altitude, 2400)

    def test_accel_gyro_lost_clears_attitude(self):
        self.healthy(imu_mask=0x04)
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertFalse(self.data.valid["attitude"])
        self.assertIsNone(self.data.pitch)
        self.assertIsNone(self.data.roll)
        self.assertIsNone(self.data.yaw)

    def test_stale_attitude_clears_like_the_old_monitor(self):
        self.healthy()
        later = time.monotonic() + 0.7
        for k in self.times:                                      # everything else stays fresh
            if k != 0x48:
                self.times[k] = later
        srv.update_status(self.data, self.times, later)
        self.assertIsNone(self.data.pitch)
        self.assertTrue(self.data.valid["airspeed"])

    def test_mag_lost_keeps_the_heading(self):
        self.healthy(imu_mask=0x05)
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertEqual(self.data.yaw, 90.0)
        self.assertTrue(self.data.heading_status["suspect"])
        self.assertFalse(self.data.modules["imu"]["sensors"]["magnetometer"])
        self.assertIsNotNone(self.data.heading_status["gyro_seconds"])

    def test_untrusted_values_are_sent_as_null_by_default(self):
        self.assertTrue(DEFAULT_NULL_INVALID_VALUES)

    def test_mag_track_is_decoded_next_to_the_true_track(self):
        run_loop(self.data, self.times, [gps_speed_frame(speed=95, true_track=2, mag_track=352)])
        self.assertEqual(self.data.gps_speed, 95)
        self.assertEqual(self.data.true_track, 2)
        self.assertEqual(self.data.mag_track, 352)
        self.assertIn("mag_track", {k: v for k, v in self.data.__dict__.items() if not k.startswith("_")})

    def test_gps_lost_clears_position_speed_track_and_navigation(self):
        srv.NULL_INVALID_VALUES = True
        self.healthy(gps_mask=0x00)                               # GPS module present but no NMEA
        run_loop(self.data, self.times, [gps_position_frame(), gps_speed_frame()])
        self.data.xtrack, self.data.dist, self.data.bearing, self.data.to_from = 0.4, 12.3, 91.0, "TO"
        self.data._dtk_true, self.data._bearing_true, self.data.wpt_id = 92.0, 91.0, "CYFD"
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertFalse(self.data.valid["gps_position"])
        for name in ("latitude", "longitude", "gps_speed", "gps_altitude", "true_track", "mag_track",
                     "xtrack", "dist", "bearing", "to_from"):
            self.assertIsNone(getattr(self.data, name), name)
        self.assertEqual(self.data.dtk, 102.0)                    # the leg's course does not depend on the position (declination -10)
        self.assertEqual(self.data.wpt_id, "CYFD")

    def test_gps_with_a_fix_keeps_position_speed_track_and_navigation(self):
        srv.NULL_INVALID_VALUES = True
        self.healthy()
        run_loop(self.data, self.times, [gps_position_frame(), gps_speed_frame()])
        self.data.xtrack, self.data.dist, self.data.bearing, self.data.to_from = 0.4, 12.3, 91.0, "TO"
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertTrue(self.data.valid["gps_position"])
        self.assertEqual(self.data.mag_track, 352)
        self.assertEqual(self.data.true_track, 2)
        self.assertEqual((self.data.xtrack, self.data.dist, self.data.to_from), (0.4, 12.3, "TO"))
        self.assertEqual(self.data.latitude, 43384272)

    # --- magnetic declination from the GPS module and the courses converted to magnetic (ISSUES.md #15) ---

    def test_declination_is_decoded_from_the_gps_status_message(self):
        run_loop(self.data, self.times, [gps_status_frame(declination=-10)])
        self.assertEqual(self.data.gps_declination, -10)
        run_loop(self.data, self.times, [gps_status_frame(declination=7)])
        self.assertEqual(self.data.gps_declination, 7)
        run_loop(self.data, self.times, [gps_status_frame(declination=0)])
        self.assertEqual(self.data.gps_declination, 0)             # a real declination of zero is not "unknown"
        run_loop(self.data, self.times, [gps_status_frame(declination=0x7F)])
        self.assertIsNone(self.data.gps_declination)               # 0x7F = not calculated yet
        json.dumps({k: v for k, v in self.data.__dict__.items() if not k.startswith("_")})

    def test_true_to_magnetic(self):
        self.assertEqual(srv.to_magnetic(92.0, -10), 102.0)        # west declination: magnetic is larger
        self.assertEqual(srv.to_magnetic(92.0, 10), 82.0)
        self.assertEqual(srv.to_magnetic(5.0, 10), 355.0)          # wraps below 0
        self.assertEqual(srv.to_magnetic(350.0, -20), 10.0)        # and above 360
        self.assertEqual(srv.to_magnetic(92.3, -10), 102.3)
        self.assertEqual(srv.to_magnetic(0.0, 0), 0.0)
        self.assertIsNone(srv.to_magnetic(None, -10))
        self.assertIsNone(srv.to_magnetic(92.0, None))

    def test_flight_plan_courses_are_sent_in_magnetic_degrees(self):
        srv.NULL_INVALID_VALUES = True
        self.healthy()                                             # declination -10 from the status frame
        run_loop(self.data, self.times, [gps_position_frame(), gps_speed_frame()])
        self.data._dtk_true, self.data._bearing_true = 92.0, 95.5
        self.data.xtrack, self.data.to_from, self.data.dist, self.data.wpt_id = 0.4, "TO", 12.3, "CYFD"
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertEqual(self.data.dtk, 102.0)
        self.assertEqual(self.data.bearing, 105.5)
        self.assertEqual((self.data.xtrack, self.data.to_from, self.data.dist), (0.4, "TO", 12.3))

    def test_navigation_is_held_back_until_the_declination_is_known(self):
        srv.NULL_INVALID_VALUES = True
        run_loop(self.data, self.times, [
            heartbeat(1, 1, 0x07), heartbeat(2, 1, 0x0F), heartbeat(3, 1, 0x03),
            air_frame(), ahrs_frame(), oat_frame(), gps_status_frame(declination=0x7F),
            gps_position_frame(), gps_speed_frame(),
        ])
        self.data._dtk_true, self.data._bearing_true = 92.0, 95.5
        self.data.xtrack, self.data.to_from, self.data.dist, self.data.wpt_id = 0.4, "TO", 12.3, "CYFD"
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertIsNone(self.data.gps_declination)
        self.assertIsNone(self.data.dtk)                           # no usable course yet ...
        self.assertIsNone(self.data.bearing)
        self.assertIsNone(self.data.xtrack)                        # ... so no cross-track or TO/FROM either
        self.assertIsNone(self.data.to_from)
        self.assertEqual((self.data.dist, self.data.wpt_id), (12.3, "CYFD"))
        # and with no flight plan there is nothing to hold back
        self.data._dtk_true = self.data._bearing_true = None
        self.data.xtrack = 0.4
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertEqual(self.data.xtrack, 0.4)

    # --- invalid-data markers (protocol 0.2.0): a marker is never shown as a number ---

    def send(self, *frames):
        run_loop(self.data, self.times, list(frames))
        srv.update_status(self.data, self.times, time.monotonic())

    def test_no_marker_in_a_healthy_run(self):
        self.healthy()
        run_loop(self.data, self.times, [pressure_frame(), accel_frame()])
        srv.update_status(self.data, self.times, time.monotonic())
        self.assertEqual(self.data._markers, set())
        self.assertEqual(self.data.accz, 981)
        self.assertEqual(self.data.static_pressure, 9420)

    def test_airspeed_marker_gives_none_and_an_invalid_airspeed_only(self):
        self.healthy()
        self.send(air_frame(airspeed=MARKER16, altitude=2400, vsi=150))
        self.assertIsNone(self.data.airspeed)
        self.assertFalse(self.data.valid["airspeed"])
        self.assertEqual(self.data.altitude, 2400)
        self.assertEqual(self.data.vsi, 150)
        self.assertTrue(self.data.valid["altitude"])
        self.assertTrue(self.data.valid["vsi"])

    def test_altitude_and_vertical_speed_markers(self):
        self.healthy()
        self.send(air_frame(airspeed=112, altitude=MARKER32, vsi=MARKER16))
        self.assertIsNone(self.data.altitude)                     # never 2147483647
        self.assertIsNone(self.data.vsi)                          # never 32767
        self.assertFalse(self.data.valid["altitude"])
        self.assertFalse(self.data.valid["vsi"])
        self.assertTrue(self.data.valid["airspeed"])
        self.assertEqual(self.data.airspeed, 112)

    def test_a_marker_clears_when_a_normal_frame_arrives(self):
        self.healthy()
        self.send(air_frame(airspeed=MARKER16))
        self.assertFalse(self.data.valid["airspeed"])
        self.send(air_frame(airspeed=95))
        self.assertTrue(self.data.valid["airspeed"])
        self.assertEqual(self.data.airspeed, 95)
        self.assertEqual(self.data._markers, set())

    def test_marker_makes_the_value_invalid_even_with_the_heartbeat_saying_ok(self):
        self.healthy(air_mask=0x0F)
        self.send(air_frame(airspeed=MARKER16))
        self.assertTrue(self.data.modules["air"]["sensors"]["pitot"])
        self.assertFalse(self.data.valid["airspeed"])

    def test_oat_marker(self):
        self.healthy()
        self.send(oat_frame(oat=MARKER16))
        self.assertIsNone(self.data.oat)                          # never 3276.7
        self.assertFalse(self.data.valid["oat"])
        self.send(oat_frame(oat=228))
        self.assertEqual(self.data.oat, 22.8)
        self.assertTrue(self.data.valid["oat"])

    def test_true_airspeed(self):
        self.healthy()
        self.assertEqual(self.data.true_airspeed, 118.0)
        self.send(oat_frame(tas=MARKER16))
        self.assertIsNone(self.data.true_airspeed)
        self.send(oat_frame(tas=0))                               # an AIR module from before 1.0.42: it is flying
        self.assertIsNone(self.data.true_airspeed)
        self.send(air_frame(airspeed=0), oat_frame(tas=0))        # standing still
        self.assertEqual(self.data.true_airspeed, 0)

    def test_the_clock_counts_on_from_the_last_gps_time(self):
        self.healthy()
        self.assertIsNone(self.data.tm_hour)                      # none yet
        self.send(time_frame(23, 59, 50))
        self.assertEqual((self.data.tm_hour, self.data.tm_min), (23, 59))
        srv.update_status(self.data, self.times, time.monotonic() + 20)
        self.assertEqual((self.data.tm_mday, self.data.tm_hour, self.data.tm_min), (27, 0, 0))
        srv.update_status(self.data, self.times, time.monotonic() + 3610)
        self.assertEqual((self.data.tm_hour, self.data.tm_min), (1, 0))
        self.send(time_frame(10, 5, 0), time_frame(10, 6, 0, month=0))      # not a time: not used
        self.assertEqual((self.data.tm_hour, self.data.tm_min), (10, 5))

    def test_only_the_buss_own_frames(self):
        self.healthy()
        frame = air_frame(airspeed=50)
        self.send(FakeMsg(0x28, frame.data, extended=True), FakeMsg(0x28, frame.data, remote=True), FakeMsg(0x28, frame.data[:6]))
        self.assertEqual(self.data.airspeed, 112)

    def test_pressure_markers(self):
        self.healthy()
        self.send(pressure_frame(static=MARKER16, differential=620))
        self.assertIsNone(self.data.static_pressure)
        self.assertFalse(self.data.valid["static_pressure"])
        self.assertEqual(self.data.differential_pressure, 620)
        self.assertTrue(self.data.valid["differential_pressure"])
        self.send(pressure_frame(static=9420, differential=MARKER16))
        self.assertIsNone(self.data.differential_pressure)
        self.assertFalse(self.data.valid["differential_pressure"])
        self.assertTrue(self.data.valid["static_pressure"])

    def test_heading_marker_blanks_the_heading_but_not_the_attitude(self):
        self.healthy()
        self.send(ahrs_frame(yaw=MARKER16, pitch=20, roll=-30, turn=5))
        self.assertIsNone(self.data.yaw)                          # never 3276.7
        self.assertFalse(self.data.valid["heading"])
        self.assertFalse(self.data.heading_status["valid"])
        self.assertTrue(self.data.valid["attitude"])
        self.assertEqual((self.data.pitch, self.data.roll), (2.0, -3.0))

    def test_heading_marker_with_the_magnetometer_lost_is_not_a_gyro_heading(self):
        self.healthy(imu_mask=0x05)
        self.send(ahrs_frame(yaw=MARKER16))
        self.assertFalse(self.data.valid["heading"])
        self.assertFalse(self.data.heading_status["suspect"])
        self.assertIsNone(self.data.heading_status["gyro_seconds"])

    def test_pitch_or_roll_marker_makes_the_attitude_invalid(self):
        self.healthy()
        self.send(ahrs_frame(yaw=900, pitch=MARKER16, roll=-30))
        self.assertIsNone(self.data.pitch)
        self.assertFalse(self.data.valid["attitude"])
        self.assertTrue(self.data.valid["heading"])
        self.send(ahrs_frame(yaw=900, pitch=20, roll=MARKER16))
        self.assertIsNone(self.data.roll)
        self.assertFalse(self.data.valid["attitude"])
        self.send(ahrs_frame(yaw=900, pitch=20, roll=-30))
        self.assertTrue(self.data.valid["attitude"])

    def test_turn_rate_marker(self):
        self.healthy()
        self.send(ahrs_frame(turn=MARKER16))
        self.assertIsNone(self.data.turn_rate)
        self.assertFalse(self.data.valid["turn_rate"])
        self.assertTrue(self.data.valid["attitude"])

    def test_accel_marker_on_any_axis_makes_the_acceleration_invalid(self):
        self.healthy()
        for axis, frame in (("accx", accel_frame(x=MARKER16)), ("accy", accel_frame(y=MARKER16)),
                            ("accz", accel_frame(z=MARKER16))):
            self.send(accel_frame())                              # a normal frame first
            self.assertTrue(self.data.valid["acceleration"])
            self.send(frame)
            self.assertIsNone(getattr(self.data, axis), axis)
            self.assertFalse(self.data.valid["acceleration"], axis)

    def test_a_marker_invalidates_at_once_not_only_at_the_next_status_check(self):
        self.healthy()
        srv.update_status(self.data, self.times, time.monotonic())
        run_loop(self.data, self.times, [air_frame(airspeed=MARKER16)])       # no status check yet
        self.assertIsNone(self.data.airspeed)                                  # the value is null at once ...
        self.assertTrue(self.data.valid["airspeed"])                           # ... but the flag is still the old one
        srv.apply_markers_to_valid(self.data, self.data.valid)                 # what the sending loop does
        self.assertFalse(self.data.valid["airspeed"])
        self.assertTrue(self.data.valid["altitude"])

    def test_markers_make_values_invalid_with_the_blanking_gate_off_too(self):
        srv.NULL_INVALID_VALUES = False
        self.healthy()
        self.send(air_frame(airspeed=MARKER16))
        self.assertIsNone(self.data.airspeed)                     # a marker is never kept as a number
        self.assertFalse(self.data.valid["airspeed"])

    # --- the EFIS heartbeat task (CAN 0x700) ---

    def run_heartbeat(self, bus, seconds=0.35, period=0.05, **kwargs):
        saved = {name: getattr(srv, name) for name in ["EFIS_HEARTBEAT_PERIOD"] + list(kwargs)}
        srv.EFIS_HEARTBEAT_PERIOD = period
        for name, value in kwargs.items():
            setattr(srv, name, value)
        heartbeat = srv.efis_heartbeat.EfisHeartbeat("1.6.1", time.monotonic())
        output = io.StringIO()

        async def run_briefly():
            task = asyncio.create_task(srv.send_efis_heartbeat(self.data, bus, heartbeat))
            await asyncio.sleep(seconds)
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass
        try:
            with contextlib.redirect_stdout(output):
                asyncio.run(run_briefly())
        finally:
            for name, value in saved.items():
                setattr(srv, name, value)
        return output.getvalue()

    def test_efis_heartbeat_is_sent_repeatedly_with_the_right_content(self):
        self.healthy()
        srv.update_status(self.data, self.times, time.monotonic())
        self.data.clients = {"controller": 1, "viewers": 2}
        bus = FakeBus()
        self.run_heartbeat(bus)
        self.assertGreaterEqual(len(bus.sent), 4)
        can_id, payload, timeout = bus.sent[0]
        self.assertEqual(can_id, 0x700)
        self.assertEqual(len(payload), 8)
        self.assertEqual(payload[:6], bytes([0, 1, 6, 1, 1, 0x0F]))          # module 0, v1.6.1, state OK, all four bits
        self.assertEqual(timeout, srv.EFIS_HEARTBEAT_SEND_TIMEOUT)             # a send can never wait for long
        self.assertEqual(self.data.efis["state"], 1)
        self.assertEqual(self.data.efis["display_clients"], 1)                 # viewers are not counted
        json.dumps({k: v for k, v in self.data.__dict__.items() if not k.startswith("_")})

    def test_efis_heartbeat_shows_a_missing_module_and_no_display(self):
        self.healthy(gps_mask=0x03)
        srv.update_status(self.data, self.times, time.monotonic())
        self.data._modules_ok_mask = 0x05                                      # IMU not healthy
        self.data.clients = {"controller": 0, "viewers": 1}
        bus = FakeBus()
        self.run_heartbeat(bus, seconds=0.12)
        payload = bus.sent[0][1]
        self.assertEqual((payload[4], payload[5]), (srv.efis_heartbeat.STATE_DEGRADED, 0x05))   # no display bit
        self.assertEqual(self.data.efis["display_clients"], 0)

    def test_efis_heartbeat_with_no_bus_still_publishes_the_facts(self):
        self.data.clients = None
        self.run_heartbeat(None, seconds=0.12)
        self.assertIsNotNone(self.data.efis)
        self.assertEqual(self.data.efis["display_clients"], 0)

    def test_failed_heartbeat_sends_do_not_stop_the_task_or_flood_the_log(self):
        import can
        bus = FakeBus(error=can.CanError("No buffer space available"))
        output = self.run_heartbeat(bus, seconds=0.4)                          # about 8 failed sends
        lines = [line for line in output.splitlines() if line.strip()]
        self.assertEqual(len(lines), 1)                                        # reported once, not 8 times
        self.assertIn("send failure", lines[0])
        self.assertIn("No buffer space", lines[0])
        self.assertIsNotNone(self.data.efis)                                   # and the task kept running

    def test_failed_sends_are_reported_again_after_the_log_period_with_a_count(self):
        import can
        bus = FakeBus(error=can.CanError("no ack"))
        output = self.run_heartbeat(bus, seconds=0.5, EFIS_HEARTBEAT_LOG_PERIOD=0.2)
        lines = [line for line in output.splitlines() if line.strip()]
        self.assertGreaterEqual(len(lines), 2)
        self.assertLess(len(lines), 8)

    # --- repeated send errors must not fill the log (ISSUES.md #14) ---

    def test_repeated_error_reporter_prints_once_then_counts(self):
        reporter = srv.RepeatedErrorReporter("QNH send", 60)
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            reporter.report("No buffer space available", 0.0)           # the first one at once
            reporter.report("No buffer space available", 10.0)
            reporter.report("No buffer space available", 59.9)
            reporter.report("No buffer space available", 60.0)          # a minute later: reported with the count
            reporter.report("No buffer space available", 61.0)
        lines = output.getvalue().splitlines()
        self.assertEqual(len(lines), 2)
        self.assertEqual(lines[0], "QNH send: 1 send failure(s) since the last report, last: No buffer space available")
        self.assertIn("3 send failure(s)", lines[1])                    # the three since the first report
        reporter.report("again", 130.0)                                  # (prints: the period is over again)

    def test_failed_qnh_sends_are_reported_once_not_every_time(self):
        import can
        handler = srv.MyWebSocketResponse()
        handler.backlight = None
        handler.data = self.data
        handler.can_bus = FakeBus(error=can.CanError("No buffer space available"))
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            for qnh in range(2900, 2930):                                # a different QNH each time, so each one is sent
                self.data._qnh.on_user(qnh, time.monotonic())
                self.data._qnh._last_send = None                         # (skip the 20 ms guard between steps)
                handler.service_qnh()
        lines = [line for line in output.getvalue().splitlines() if "QNH send" in line]
        self.assertEqual(len(lines), 1)                                  # thirty failures, one line
        self.assertIn("No buffer space available", lines[0])

    def test_monitor_status_task_updates_and_sleeps(self):
        self.healthy()

        async def run_briefly():
            task = asyncio.create_task(srv.monitor_status(self.data, self.times))
            await asyncio.sleep(0.25)
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass
        asyncio.run(run_briefly())
        self.assertIsNotNone(self.data.valid)
        self.assertIsNotNone(self.data.data_lost)


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class TestShareSpeeds(unittest.TestCase):
    """The speeds shared on CAN (0x460 to 0x497, speeds_can.py) through the real receive loop and task."""

    def setUp(self):
        import tempfile
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "aircraft_settings.json")
        self.data = srv.AvionicsData()
        self.lines = []

        self.times_path = srv.engine_times.SAVE_FILE
        srv.engine_times.SAVE_FILE = os.path.join(self.dir.name, "engine_times.json")

    def tearDown(self):
        srv.engine_times.SAVE_FILE = self.times_path
        self.dir.cleanup()

    def test_engine_hours_set_on_the_page_and_on_a_display(self):
        settings = srv.aircraft_settings.AircraftSettings(self.path, log=self.lines.append)
        times = self.data._engine.times
        response = srv.MyWebSocketResponse.__new__(srv.MyWebSocketResponse)
        response.data = self.data
        self.assertEqual(response.set_engine_hours({"hours": 86.4}, (100, None)), (False, "Not while flying"))
        self.assertFalse(response.set_engine_hours({"hours": 6500.1}, (0, None))[0])
        self.assertFalse(response.set_engine_hours({"hours": "5"}, (0, None))[0])
        self.assertEqual(response.set_engine_hours({"hours": 86.4}, (0, None)), (True, None))
        bus = FakeBus()
        self.run_task(bus, settings)
        self.assertIn((times.can_id, bytes([0x40, 0x14, 0, 1]) ), [(i, p[:4]) for i, p, _ in bus.sent])
        self.assertEqual(srv.engine_times.read(), (311040, 1, 864))
        run_loop(self.data, {}, [FakeMsg(0x4A3, bytes([60, 0, 0, 2, 10, 0, 0, 0])), FakeMsg(times.can_id, bytes([0, 0, 0, 9, 0, 0, 0, 0]))])
        self.assertEqual((times.seconds, times.set_number, times.oil_changed_at), (3600, 2, 10))      # not its own
        self.assertTrue(times.save)                                  # the task writes the file
        self.run_task(FakeBus(), settings)                          # the task started again: counted on, not from the file
        self.assertEqual(times.set_number, 2)
        srv.engine_times.write({"engine_seconds": 311040, "set_number": 1, "oil_changed_at": 864})
        times.load(0, 0, 0)
        times.save = self.data._times_read = False
        self.run_task(FakeBus(), settings)                          # a new start: from the file
        self.assertEqual(times.set_number, 1)
        self.assertGreaterEqual(times.seconds, 311040)

    def test_resets_from_the_timers_page(self):
        engine, times = self.data._engine, self.data._engine.times
        response = srv.MyWebSocketResponse.__new__(srv.MyWebSocketResponse)
        response.data = self.data
        times.load(36000, 1, 50)
        times.flight_ms = 60000
        engine._extremes["max_rpm"], engine._max_egt[0] = 3000, 700
        for wrong in ("hours", None, 5, ["flight"]):
            response.engine_reset(wrong)
        self.assertEqual((times.flight_ms, times.oil_changed_at, engine._extremes["max_rpm"]), (60000, 50, 3000))
        response.engine_reset("flight")
        self.assertEqual((times.flight_ms, times.oil_changed_at, times.due(0)[6:8]), (0, 50, b"\xff\xff"))      # and the others are told
        response.engine_reset("oil_change")
        self.assertEqual((times.oil_changed_at, engine._extremes["max_rpm"], times.save), (100, 3000, True))
        response.engine_reset("extremes")
        self.assertEqual((engine._extremes["max_rpm"], engine._max_egt[0]), (None, None))

    def test_alarms_acknowledged_here_and_on_another_display(self):
        engine, sent = self.data._engine, []
        response = srv.MyWebSocketResponse.__new__(srv.MyWebSocketResponse)
        response.data = self.data
        response.can_bus = type("Bus", (), {"send": lambda self, m, timeout=None: sent.append((m.arbitration_id, bytes(m.data)))})()
        response.ack_send_errors = srv.RepeatedErrorReporter("test", 1)
        response.acknowledge_alarms()                               # none on: nothing said
        self.assertEqual(sent, [])
        engine._levels["oil_p"] = engine._levels["cht"][1] = 2
        run_loop(self.data, {}, [FakeMsg(0x4AB, bytes([2, 0]) + bytes(6)), FakeMsg(0x4AA, bytes([255, 63]) + bytes(6))])     # (0x4AA: its own)
        self.assertEqual((engine._acked["oil_p"], engine._acked["cht"][1]), (True, False))
        response.service_ack()
        self.assertEqual(sent, [])                                  # what was heard is not said again
        response.acknowledge_alarms()
        self.assertEqual((sent, engine._acked["cht"]), ([(0x4AA, bytes([2, 8]) + bytes(6))], [False, True, False, False]))

    def run_task(self, bus, settings, seconds=0.12):
        saved = srv.SPEEDS_SERVICE_PERIOD
        srv.SPEEDS_SERVICE_PERIOD = 0.02

        async def run_briefly():
            task = asyncio.create_task(srv.share_speeds(self.data, bus, settings))
            await asyncio.sleep(seconds)
            task.cancel()
            try:
                await task
            except asyncio.CancelledError:
                pass
        try:
            asyncio.run(run_briefly())
        finally:
            srv.SPEEDS_SERVICE_PERIOD = saved

    def test_saved_speeds_are_sent_once_not_every_pass(self):
        with open(self.path, "w") as f:
            json.dump({"airspeed": {"vso": 35, "vs1": 40, "vfe": 87, "vno": 108, "vne": 171},
                       "vspeeds": {"vr": 52, "vx": 70, "vy": 74, "vg": 61}}, f)
        settings = srv.aircraft_settings.AircraftSettings(self.path, log=self.lines.append)
        bus = FakeBus()
        self.run_task(bus, settings)
        self.assertEqual([(i, p) for i, p, _ in bus.sent if i < 0x480],
                         [(0x460, bytes([35, 40, 87, 108, 171, 0, 0, 0])), (0x461, bytes([52, 70, 74, 61, 0, 0, 0, 0]))])

    def test_no_file_asks_and_takes_a_display_copy(self):
        settings = srv.aircraft_settings.AircraftSettings(self.path, log=self.lines.append)
        bus = FakeBus()
        self.run_task(bus, settings)
        self.assertEqual([i for i, _, _ in bus.sent if i < 0x480], [0x462])                 # no defaults sent, only the request
        run_loop(self.data, {}, [FakeMsg(0x467, bytes([50, 68, 72, 60, 0, 0, 0, 0]))])
        bus = FakeBus()
        self.run_task(bus, settings)
        self.assertEqual(settings.settings["vspeeds"], {"vr": 50, "vx": 68, "vy": 72, "vg": 60})
        self.assertEqual(settings.saved_groups, {"vspeeds", "attitude"})
        self.assertIn((0x461, bytes([50, 68, 72, 60, 0, 0, 0, 0])), [(i, p) for i, p, _ in bus.sent])
        self.assertNotIn(0x460, [i for i, _, _ in bus.sent])                   # the limits are still wanted

    def test_changed_on_the_round_display(self):
        settings = srv.aircraft_settings.AircraftSettings(self.path, log=self.lines.append)
        bus = FakeBus()
        out = []
        display = srv.settings_share.SettingsShare(srv.settings_share.ROUND, lambda i, b: out.append(FakeMsg(i, b)))
        display.add(6, 5, all)
        display.edit(6, bytes([35, 40, 87, 112, 171]))
        display.service(2000)
        run_loop(self.data, {}, out)
        self.run_task(bus, settings, 0.06)                 # it asks
        for i, payload, _ in bus.sent:
            if i >= 0x480:
                display.heard(i, payload, 2100)
        out.clear()
        display.service(2200)
        run_loop(self.data, {}, out)
        self.assertEqual({m.arbitration_id for m in out}, {0x48B})


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class TestKeepRunning(unittest.TestCase):
    """A server task that stops with an error is logged and started again; without the status task all data is lost."""

    def run_briefly(self, seconds, *tasks):
        async def run():
            running = [asyncio.create_task(t) for t in tasks]
            await asyncio.sleep(seconds)
            for t in running:
                t.cancel()
            return await asyncio.gather(*running, return_exceptions=True)
        out = io.StringIO()
        with mock.patch.object(srv, "TASK_RESTART_DELAY", 0.02), contextlib.redirect_stdout(out):
            results = asyncio.run(run())
        self.assertTrue(all(isinstance(r, asyncio.CancelledError) for r in results), results)       # as at shutdown
        return out.getvalue()

    def test_started_again_and_logged_once(self):
        starts, others = [], []

        async def fails():
            starts.append(1)
            await asyncio.sleep(0)
            {}["gone"]

        async def other():
            while True:
                others.append(1)
                await asyncio.sleep(0.01)
        log = self.run_briefly(0.3, srv.keep_running("test", fails), srv.keep_running("other", other))
        self.assertGreater(len(starts), 4)
        self.assertGreater(len(others), 15)
        self.assertEqual(log.count("Task test stopped"), 1)
        self.assertIn("KeyError at test_server_glue.py:", log)
        self.assertIn("(fails)", log)

    def test_without_the_status_everything_is_lost_until_it_works_again(self):
        data = srv.AvionicsData()
        with contextlib.redirect_stdout(io.StringIO()):
            run_loop(data, {}, [air_frame()])
        seen = {n: time.monotonic() for n in (0x28, 0x2A, 0x2B, 0x48, 0x49)}
        srv.update_status(data, seen, time.monotonic())
        data.engine = data._engine.evaluate(time.monotonic())
        self.assertTrue(data.valid["attitude"])
        with mock.patch.object(data._engine, "evaluate", side_effect=ValueError("on purpose")):
            log = self.run_briefly(0.1, srv.keep_running("status", lambda: srv.monitor_status(data, seen), lambda: srv.all_lost(data)))
            self.assertIn("on purpose", log)
            self.assertFalse(any(data.valid.values()))
            self.assertTrue(all(data.data_lost.values()))
            self.assertEqual((data.engine["rdac"], data.engine["data_fault"], data._modules_ok_mask), (False, True, 0))
            json.dumps(data.engine)
        self.run_briefly(0.05, srv.keep_running("status", lambda: srv.monitor_status(data, seen), lambda: srv.all_lost(data)))
        self.assertTrue(data.valid["attitude"])

    def test_every_task_of_the_server_runs_through_it(self):
        import inspect
        source = inspect.getsource(srv.main)
        tasks = source[source.index("coroutines = ["):source.index("# The knobs that were found")]
        self.assertEqual(tasks.count("keep_running("), 11)


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class TestPageWatch(unittest.TestCase):
    """The Pi's own browser is restarted when its page stops drawing (monitor_page)."""

    def silent(self, watch, start, seconds):
        return [t for t in range(start, start + seconds) if watch.check(t)]

    def test_silence(self):
        watch = srv.PageWatch()
        self.assertEqual(self.silent(watch, 0, 100), [])            # never drew: not watched
        for t in range(100, 200):
            watch.drawing()
            self.assertFalse(watch.check(t))
        self.assertEqual(self.silent(watch, 200, 100), [204])       # (one check since it last drew) once: it has to draw again first
        watch.drawing()
        watch.reloading()
        self.assertEqual(self.silent(watch, 300, 60), [320])        # it said so: 20 s

    def test_not_more_than_once_a_minute(self):
        watch = srv.PageWatch()
        watch.drawing()
        self.assertEqual(self.silent(watch, 0, 10), [5])
        watch.drawing()
        self.assertEqual(self.silent(watch, 10, 100), [65])

    def test_from_the_page_and_only_the_kiosk(self):
        response = srv.MyWebSocketResponse.__new__(srv.MyWebSocketResponse)
        response.data = response.backlight = response.orientation = response.aircraft_settings = response.speeds_share = None
        response.page_watch = srv.PageWatch()
        runs = []

        async def fake_run(*command):
            runs.append(command)
            return mock.Mock(wait=mock.AsyncMock(return_value=0))

        async def run():
            task = asyncio.create_task(srv.monitor_page(response))
            await asyncio.sleep(0.2)
            self.assertEqual(runs, [])
            response.process_json_data(mock.Mock(data='json{"drawing": true}'))
            await asyncio.sleep(0.2)
            task.cancel()
        out = io.StringIO()
        with mock.patch.object(srv, "PAGE_WATCH_PERIOD", 0.01), contextlib.redirect_stdout(out), \
                mock.patch.object(asyncio, "create_subprocess_exec", fake_run):
            asyncio.run(run())
        self.assertEqual(runs, [("pkill", "-KILL", "-f", "--", srv.KIOSK_BROWSER)])
        self.assertIn("restarting the browser", out.getvalue())
        with open(os.path.join(os.path.dirname(srv.__file__), "linux", "piefis-labwc.service")) as f:
            self.assertIn(srv.KIOSK_BROWSER, f.read())


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class TestPageMessages(unittest.TestCase):
    def test_a_backlight_that_always_fails(self):
        class Backlight:
            tries = 0

            @property
            def brightness(self):
                return 50

            @brightness.setter
            def brightness(self, value):
                Backlight.tries += 1
                raise (OSError(5, "Input/output error") if Backlight.tries % 2 else RuntimeError("odd"))
        with contextlib.redirect_stdout(io.StringIO()) as out:
            response = srv.MyWebSocketResponse()
            response.data, response.backlight = srv.AvionicsData(), Backlight()
            for _ in range(10):
                response.process_json_data(mock.Mock(data='json{"brightness": 40}'))
        self.assertEqual(Backlight.tries, 10)                       # each message tries again
        self.assertEqual(out.getvalue().count("Backlight: "), 1)
        self.assertEqual(response.data.controller_state["brightness"], 40)

    def test_an_old_pressed_is_not_known(self):
        data = srv.AvionicsData()
        sent = []

        async def send(response, ws, text):
            sent.append(json.loads(text))
        response = mock.Mock(clients=["page"], _send_tasks={})

        async def run():
            with mock.patch.object(srv, "send_to_client", send):
                task = asyncio.create_task(srv.send_json(response, data))
                await asyncio.sleep(0.12)
                task.cancel()
            return sent[-1]
        self.assertIsNone(asyncio.run(run())["pressed"])            # no knob read yet
        data.pressed = data.qnh_pressed = True
        data._button_read = {"pressed": time.monotonic(), "qnh_pressed": time.monotonic() - 0.6}
        last = asyncio.run(run())
        self.assertEqual((last["pressed"], last["qnh_pressed"]), (True, None))


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class TestBacklightPath(unittest.TestCase):
    """The backlight's name changed with the kernel (10-0045, then panel_backlight@1)."""
    def test_known_names_then_the_only_one(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            self.assertIsNone(srv.find_backlight_path(d))
            os.mkdir(os.path.join(d, "panel_backlight@1"))
            self.assertEqual(srv.find_backlight_path(d), os.path.join(d, "panel_backlight@1"))
            os.mkdir(os.path.join(d, "10-0045"))
            self.assertEqual(srv.find_backlight_path(d), os.path.join(d, "10-0045"))     # the first known name
        with tempfile.TemporaryDirectory() as d:
            os.mkdir(os.path.join(d, "some_other_backlight"))
            self.assertEqual(srv.find_backlight_path(d), os.path.join(d, "some_other_backlight"))
            os.mkdir(os.path.join(d, "a_second_one"))
            self.assertIsNone(srv.find_backlight_path(d))                           # two unknown ones: none
        self.assertIsNone(srv.find_backlight_path("/no/such/folder"))


class FakeSeesaw:
    """Stands in for the seesaw library: each open takes the next answer (an error to raise, or None for a good one)."""
    INPUT_PULLUP = 2

    def __init__(self, answers, version=4991 << 16):
        self.answers = list(answers)
        self.version = version
        self.resets = []                # the reset argument of each open

    def Seesaw(self, i2c, addr, reset=True):
        self.resets.append(reset)
        answer = self.answers.pop(0) if self.answers else None
        if answer is not None:
            raise answer
        return self

    def get_version(self):
        return self.version

    def pin_mode(self, pin, mode):
        pass


@unittest.skipIf(srv is None, "server libraries not installed")
class KnobConnectTests(unittest.TestCase):
    """connect_to_rotary_encoder: no reset unless the knob needs it, and never an exception (a wrong hardware ID
    stopped the server, 2026-12-24)."""

    def connect(self, answers):
        fake = FakeSeesaw(answers)
        out = io.StringIO()
        with mock.patch.multiple(srv, seesaw=fake, I2C=lambda bus: None, KNOB_CONNECT_INTERVAL=0,
                                 digitalio=mock.Mock(), rotaryio=mock.Mock()), contextlib.redirect_stdout(out):
            result = srv.connect_to_rotary_encoder(srv.LOWER_KNOB)
        return fake.resets, result, out.getvalue()

    def test_good_knob_is_not_reset(self):
        resets, result, _ = self.connect([])
        self.assertEqual(resets, [False])
        self.assertNotIn(None, result)

    def test_wrong_id_once_is_only_asked_again(self):
        resets, result, _ = self.connect([RuntimeError("0xff"), OSError(121, "I/O")])
        self.assertEqual(resets, [False] * 3)
        self.assertNotIn(None, result)

    def test_reset_once_when_it_keeps_answering_wrong(self):
        tries = srv.KNOB_CONNECT_TRIES
        resets, result, out = self.connect([RuntimeError("0xff")] * (tries + 1))
        self.assertEqual(resets, [False] * tries + [True, False])
        self.assertNotIn(None, result)
        self.assertIn("resetting it", out)

    def test_goes_on_without_a_knob_that_stays_wrong(self):
        resets, result, out = self.connect([RuntimeError("0xff")] * 50)
        self.assertEqual(result, (None, None))
        self.assertEqual(len(resets), 2 * srv.KNOB_CONNECT_TRIES)
        self.assertEqual(resets.count(True), 1)
        self.assertIn("Continuing without the Lower knob", out)

    def test_missing_knob_is_not_tried_again(self):
        resets, result, _ = self.connect([ValueError("No I2C device at address: 0x37")] * 50)
        self.assertEqual(result, (None, None))
        self.assertEqual(resets, [False])

    def test_slow_knob_does_not_hold_up_the_start(self):
        with mock.patch.object(srv, "KNOB_CONNECT_LIMIT_S", -1):
            resets, result, _ = self.connect([RuntimeError("0xff")] * 50)
        self.assertEqual(result, (None, None))
        self.assertEqual(resets, [False])


def fpl_text(*points):
    """A Garmin flight plan file with these (id, lat, lon) points"""
    ns = "http://www8.garmin.com/xmlschemas/FlightPlan/v1"
    table = "".join(f"<waypoint><identifier>{i}</identifier><type>USER WAYPOINT</type><lat>{lat}</lat><lon>{lon}</lon>"
                    f"</waypoint>" for i, lat, lon in points)
    route = "".join(f"<route-point><waypoint-identifier>{i}</waypoint-identifier><waypoint-type>USER WAYPOINT"
                    f"</waypoint-type></route-point>" for i, _, _ in points)
    return (f'<?xml version="1.0" encoding="utf-8"?><flight-plan xmlns="{ns}"><waypoint-table>{table}</waypoint-table>'
            f"<route><route-name>TEST</route-name>{route}</route></flight-plan>")


@unittest.skipIf(srv is None, "aio_server cannot be imported here")
class FlightPlanMonitorTests(unittest.TestCase):
    """monitor_flight_plan(): what the HSI is left with when the plan goes away (BUG_SCAN.md item 9)"""

    def setUp(self):
        self.data = srv.AvionicsData()
        self.times = {}
        self.folder = tempfile.mkdtemp(prefix="efis_fpl_")
        self.file = os.path.join(self.folder, "plan.fpl")
        leg = mock.patch.object(srv.flightplan, "LEG_FILE", os.path.join(self.folder, "active_leg.json"))
        leg.start()
        self.addCleanup(leg.stop)

    def write(self, text):
        with open(self.file, "w") as f:
            f.write(text)

    def watch(self, *steps):
        """Run the monitor; each step is done after it has had time to look at the folder"""
        output = io.StringIO()

        async def go():
            task = asyncio.ensure_future(srv.monitor_flight_plan(self.data))
            for step in steps:
                await asyncio.sleep(0.05)
                result = step()
                if asyncio.iscoroutine(result):
                    await result
            await asyncio.sleep(0.05)
            task.cancel()

        with mock.patch.object(srv, "FLIGHTPLAN_DIR", srv.Path(self.folder)), \
                mock.patch.object(srv, "FLIGHTPLAN_POLL_INTERVAL", 0.005), contextlib.redirect_stdout(output):
            asyncio.run(go())
        return output.getvalue()

    async def fly(self):
        """A GPS position on the first leg, so the navigation values are worked out"""
        try:
            await srv.process_can_messages(FakeReader([gps_position_frame(45_500_000, -74_900_000)]), self.data, self.times)
        except asyncio.CancelledError:
            pass

    def navigation(self):
        d = self.data
        return (d._dtk_true, d._bearing_true, d.dtk, d.bearing, d.xtrack, d.cdi_auto_nm, d.dist, d.to_from, d.wpt_id,
                d.route_name, d.route_waypoints, d.active_leg, d._flight_plan)

    def test_a_plan_is_loaded_and_navigated(self):
        self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0)))
        self.watch(self.fly)
        self.assertEqual((self.data.wpt_id, self.data.to_from, self.data.active_leg), ("B", "TO", 1))
        self.assertGreater(self.data.xtrack, 4.0)                  # east of a northbound leg: right of course

    def test_removing_the_plan_clears_the_navigation(self):
        self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0)))
        out = self.watch(self.fly, lambda: os.remove(self.file))
        self.assertEqual(self.navigation(), (None,) * 13)
        self.assertFalse(self.data.direct_to_active)
        self.assertIn("No flight plan files found", out)

    def test_a_plan_that_no_longer_loads_clears_the_navigation(self):
        self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0)))
        self.watch(self.fly, lambda: self.write("<not a flight plan"))
        self.assertEqual(self.navigation(), (None,) * 13)

    def test_a_changed_plan_cancels_a_direct_to(self):
        self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0), ("C", 46.0, -74.0)))

        def direct_to():
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertTrue(self.data._flight_plan.activate_direct_to(2, 45.2, -74.5))

        def flying_direct():
            self.assertTrue(self.data.direct_to_active)
            self.assertEqual(self.data.wpt_id, "C")

        # (one run of the monitor: it keeps the same plan object from file to file, as the server does)
        self.watch(self.fly, direct_to, self.fly, flying_direct,
                   lambda: self.write(fpl_text(("X", 44.0, -76.0), ("Y", 44.0, -75.0))), self.fly)
        self.assertFalse(self.data.direct_to_active)
        self.assertEqual((self.data.wpt_id, self.data.active_leg), ("Y", 1))

    def restarted(self):
        self.data, self.times = srv.AvionicsData(), {}

    def test_the_leg_is_kept_over_a_restart_but_not_for_another_plan(self):
        points = (("A", 45.0, -75.0), ("B", 46.0, -75.0), ("C", 46.0, -74.0))
        self.write(fpl_text(*points))

        def select():
            self.data._flight_plan.active_leg = 2
        self.watch(self.fly, select, self.fly)
        self.restarted()
        out = self.watch(self.fly, lambda: self.data._flight_plan.activate_direct_to(1, 45.2, -74.5))
        self.assertEqual((self.data.wpt_id, self.data.active_leg), ("C", 2))
        self.assertIn("as before the restart", out)
        self.restarted()                                            # and a Direct-To, with where it started
        self.watch(self.fly)
        self.assertEqual((self.data.wpt_id, self.data.direct_to_active), ("B", True))
        self.assertEqual(self.data._flight_plan.direct_to_origin, {"lat": 45.2, "lon": -74.5})
        self.restarted()
        os.utime(self.file, (1, 1))                                 # the plan sent again: another flight
        self.watch(self.fly)
        self.assertEqual((self.data.wpt_id, self.data.direct_to_active), ("B", False))

    def test_a_flight_that_has_arrived_starts_over(self):
        self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0), ("C", 45.5, -74.9)))

        def landed():
            self.data._flight_plan.active_leg = 2
            self.data.gps_speed = 5
        self.watch(self.fly, landed, self.fly)
        self.assertEqual(self.data.wpt_id, "C")
        self.restarted()
        self.watch(self.fly)
        self.assertEqual(self.data.wpt_id, "B")

    def test_what_goes_to_the_round_displays(self):
        self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0)))
        self.watch(self.fly)
        d = self.data
        d.valid, d.gps_declination, d.controller_state = {"gps_position": True}, -10, {"cdi_scale": 1.25}
        (name_id, name), (bearing_id, bearing), (course_id, course) = srv.navigation_frames(d)
        self.assertEqual((name_id, name, course_id), (0x4B0, b"B" + bytes(7), 0x4B1))
        self.assertEqual((bearing_id, struct.unpack("<h6x", bearing)[0]), (0x4B2, round((d._bearing_true + 10) % 360 * 10)))
        self.assertEqual(struct.unpack("<HhhBB", course), (round(d.dist * 10), 100, round(d.xtrack * 100), 25, 1))
        d.controller_state = {"cdi_scale": "auto"}
        self.assertEqual(srv.navigation_frames(d)[2][1][6], round(d.cdi_auto_nm / 0.05))
        for lose in (lambda: setattr(d, "gps_declination", None), lambda: d.valid.update(gps_position=False)):
            lose()
            self.assertIsNone(srv.navigation_frames(d))
            d.gps_declination = -10

    def test_a_file_that_does_not_load_is_tried_once(self):
        self.write("<not a flight plan")
        out = self.watch(lambda: None, lambda: None)               # many looks at the folder
        self.assertEqual(out.count("Error parsing flight plan XML"), 1)

    def test_a_file_that_did_not_load_is_tried_again_when_it_changes(self):
        self.write("<not a flight plan")
        self.watch(lambda: self.write(fpl_text(("A", 45.0, -75.0), ("B", 46.0, -75.0))), self.fly)
        self.assertEqual(self.data.wpt_id, "B")


if __name__ == "__main__":
    unittest.main()
