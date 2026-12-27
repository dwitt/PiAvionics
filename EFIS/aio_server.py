""" Asynchronous I/O based webserver to handle page and websocket"""
# pyright: reportMissingImports=false

VERSION = "1.7.42"

import asyncio
import ipaddress
import json
import struct
import sys
import time
import datetime
import signal
import threading


class _StampedStream:
    """Prefix every line written to stdout/stderr with a local timestamp (service log has none)."""
    def __init__(self, stream):
        self._stream = stream
        self._pending = ""

    def write(self, text):
        self._pending += text
        *lines, self._pending = self._pending.split("\n")
        for line in lines:
            stamp = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
            self._stream.write(f"{stamp} {line}\n")
        self._stream.flush()
        return len(text)

    def flush(self):
        self._stream.flush()

    def __getattr__(self, name):
        return getattr(self._stream, name)


sys.stdout = _StampedStream(sys.stdout)
sys.stderr = _StampedStream(sys.stderr)

from pathlib import Path
from aiohttp import web #pylint: disable=import-error
import aiohttp #pylint: disable=import-error
import can #pylint: disable=import-error

from enum import Enum
from flightplan import FlightPlan, compute_navigation
import flightplan
import nav_can
import module_status
import display_orientation
import aircraft_settings
import display_settings
import efis_heartbeat
import qnh_state
import engine_data
import engine_times
import live_values
import alarm_ack
import settings_share
import speeds_can
import collections
import traceback

#import board #pylint: disable=import-error
from adafruit_extended_bus import ExtendedI2C as I2C
from adafruit_seesaw import seesaw, rotaryio, digitalio #pylint: disable=import-error

from rpi_backlight import Backlight
import os

# =============================================================================
# DEBUGGING CONSTANTS
# =============================================================================
DEBUG = False
DEBUG_CAN = False
DEBUG_JSON = False
DEBUG_QNH = False
DEBUG_GPS_TIME = False
DEBUG_BRIGHTNESS = False
DEBUG_DISABLE_ENCODER = False
DEBUG_DISABLE_CAN = False
DEBUG_WEBSOCKET = False
DEBUG_NAV = False

# =============================================================================
# CAN BUS CONFIGURATION
# =============================================================================
QNH_SERVICE_PERIOD = 0.02  # seconds between QNH sends and silence checks (the 20 ms send guard in qnh_state.py)
CAN_BITRATE = 250000
CAN_CHANNEL = 'can0'
CAN_TIMEOUT = 0.1

# CAN message IDs - using enum for type safety
class CAN_MSG_ID(Enum):
    """CAN message ID enumeration"""
    ALTITUDE_AIRSPEED_VSI = 0x28
    OAT = 0x2A
    QNH = 0x2E
    STATIC_PRESSURE = 0x2B
    AHRS_ORIENT = 0x48
    AHRS_ACCEL = 0x49
    ENCODER = 0x38
    GPS1 = 0x63
    GPS2 = 0x64
    GPS3 = 0x65
    MAGX = 0x81
    MAGY = 0x82
    MAGZ = 0x83
    TIME_SYNC = 0x66
    IMU_HEARTBEAT = 0x701
    AIR_HEARTBEAT = 0x702
    GPS_HEARTBEAT = 0x703
    BACKUP_HEARTBEAT = 0x704

# =============================================================================
# HARDWARE CONFIGURATION
# =============================================================================

# Backlight configuration
# The touch display's backlight: its name changed with the kernel (6.12: 10-0045, 6.18: panel_backlight@1; Pi software
# update 2026-12-05). The first that exists is used, else the only backlight there is (find_backlight_path()).
BACKLIGHT_NAMES = ("10-0045", "panel_backlight@1")
BACKLIGHT_DIR = "/sys/class/backlight"  # Base directory for backlight devices


def find_backlight_path(backlight_dir=BACKLIGHT_DIR, names=BACKLIGHT_NAMES):
    """The backlight's sysfs path: the first of `names` that exists, else the only backlight in `backlight_dir`,
    else None."""
    for name in names:
        path = os.path.join(backlight_dir, name)
        if os.path.exists(path):
            return path
    try:
        found = os.listdir(backlight_dir)
    except OSError:
        return None
    return os.path.join(backlight_dir, found[0]) if len(found) == 1 else None

# Encoder configuration
ENCODER_I2C_BUS = 1  # I2C bus number for rotary encoder

# The two knobs, both on the same I2C bus: the upper one works the flight display, the lower one the HSI or the engine
# page (David, 2026-12-27). Each stores its readings in its own attributes of AvionicsData. The upper one's are still
# named qnh_, from when it set the QNH only (2026-12-20).
Knob = collections.namedtuple("Knob", "name address position pressed ok")
UPPER_KNOB = Knob("Upper knob", 0x36, "qnh_position", "qnh_pressed", "qnh_knob_ok")
LOWER_KNOB = Knob("Lower knob", 0x37, "position", "pressed", "knob_ok")     # A0 bridged on the board
ENCODER_THRESHOLD = 100  # Minimum change in encoder position to register
ENCODER_MAX_PLAUSIBLE = 2**30  # Reads near +/-2^31 are corrupted I2C transfers (sign-bit glitch)
ENCODER_REBASELINE_COUNT = 5  # Consecutive rejected reads before accepting a new baseline
ENCODER_POLL_INTERVAL = 0.02  # Encoder poll period in seconds (50 Hz)
ENCODER_BUTTON_PIN = 24  # GPIO pin for encoder button
KNOB_PRESS_LOG_S = 1.0  # presses at least this long are logged with their length
KNOB_HOLD_LOG_S = 6.0  # a press still held this long is logged at once (the page's full-brightness hold)
KNOB_SLOW_READ_S = 0.2  # a knob read (position and button) taking longer than this counts as a failure
KNOB_FAILS_TO_REPORT = 3  # this many failed or slow reads in a row are logged as "knob not answering"
KNOB_CONNECT_TRIES = 5  # tries to connect to a knob without resetting it, and as many again after a reset
KNOB_CONNECT_INTERVAL = 0.1  # seconds between those tries
KNOB_CONNECT_LIMIT_S = 3.0  # no new try after this long: a knob must not hold up the server's start
KNOB_BUTTON_STALE_S = 0.5  # a "pressed" with no good reading for this long is not sent any more (as the round display)
KNOB_RETRY_INTERVAL = 0.25  # seconds between tries while the knob is failing
KNOB_DEAD_RETRY_INTERVAL = 3.0  # and once it is "not answering": a try can hold the bus for about 1 s, and the other knob needs it
BRIGHTNESS_LOG_SETTLE_S = 2.0  # a brightness change is logged once it has not changed for this long
SEESAW_EXPECTED_PRODUCT_ID = 4991  # Expected product ID for seesaw encoder

# =============================================================================
# TIMEOUT AND RATE CONFIGURATION
# =============================================================================
# How long each CAN message may be missing before its data is treated as lost is in
# module_status.DATA_TIMEOUTS (0.5 s for attitude and air data, 1.5 s OAT, 3.5 s GPS) and
# module_status.HEARTBEAT_TIMEOUT (3 s, module missing).
# While False, data that is invalid or timed out is only flagged in the JSON ("valid",
# "data_lost"); the old fields keep their last value, so the current display (which cannot
# handle null in most places) keeps working. Attitude and acceleration are cleared as before.
# Set True once the display handles null/invalid values (display step A of MODULE_STATUS_PLAN.md).
NULL_INVALID_VALUES = True    # a value that cannot be trusted is sent as null (the page ignores it anyway)
STATUS_UPDATE_PERIOD = 0.1  # seconds between status evaluations
EFIS_HEARTBEAT_PERIOD = 1.0         # seconds between EFIS heartbeats (CAN 0x700)
EFIS_HEARTBEAT_SEND_TIMEOUT = 0.05  # a send that cannot complete gives up after this long (seconds)
NAV_SERVICE_PERIOD = 0.2            # seconds between looks at whether the active waypoint has to be sent (nav_can.py)
EFIS_HEARTBEAT_LOG_PERIOD = 60.0    # failed sends are reported at most this often, with a count
QNH_SEND_LOG_PERIOD = 60.0          # the same for the QNH message to the AIR module
BACKLIGHT_LOG_PERIOD = 60.0         # and for a brightness that cannot be set
TASK_LOG_PERIOD = 60.0              # and for the same error stopping a task (keep_running())
TASK_RESTART_DELAY = 1.0            # seconds before a task that stopped with an error starts again
# The Pi's own page says once a second that it is still drawing. Silent for PAGE_SILENT_S, its browser is restarted
PAGE_WATCH_PERIOD = 1.0
PAGE_SILENT_S = 5
PAGE_RELOAD_S = 20                  # it said that it is loading itself again: this long to be back
PAGE_RESTART_PERIOD = 60.0          # not more often than this
KIOSK_BROWSER = "--user-data-dir=/run/piefis/chromium-kiosk"    # in the kiosk's command line (linux/piefis-labwc.service)
DECLINATION_UNKNOWN = 0x7F  # GPS status byte 3 until the GPS module has calculated the declination

# Invalid-data markers (Protocol/can_messages.yaml, protocol 0.2.0): a module sends this value in a field
# when it cannot give a reading. No real value ever reaches it.
MARKER_INT16 = 0x7FFF
MARKER_INT32 = 0x7FFFFFFF
TAS_ZERO_BELOW = 20         # kt: a true airspeed of 0 is only believed below this airspeed

# Which instrument's validity a field with a marker makes false
MARKER_INSTRUMENT = {
    "airspeed": "airspeed",
    "altitude": "altitude",
    "vertical_speed": "vsi",
    "oat": "oat",
    "static_pressure": "static_pressure",
    "differential_pressure": "differential_pressure",
    "heading": "heading",
    "pitch": "attitude",
    "roll": "attitude",
    "turn_rate": "turn_rate",
    "accel_x": "acceleration",
    "accel_y": "acceleration",
    "accel_z": "acceleration",
}
ORIENTATION_UPDATE_PERIOD = 0.2  # seconds between display orientation checks (trial timeout)
AIRCRAFT_SETTINGS_PERIOD = 2     # seconds between checks for a changed aircraft settings file
SPEEDS_SERVICE_PERIOD = 0.1      # seconds between checks of the speeds shared on CAN (speeds_can.py)
SPEEDS_LOG_PERIOD = 60.0         # failed speeds sends are reported at most this often, with a count
PITCH_OFFSET_SAVE_DELAY = 3      # seconds after the last pitch offset change before it is written to the SD card
DISPLAY_SETTINGS_SAVE_DELAY = 3  # seconds after the last display setting change before it is written to the SD card

# Display clients (EFIS/docs/MULTI_CLIENT_PLAN.md). The page served to this computer's own browser
# (the Pi's kiosk Chromium) is the controller: its commands are processed. Any other page is a
# viewer: it receives the data but everything it sends is ignored.
MAX_VIEWERS = 4              # further viewers are refused (HTTP 503)
CLIENT_SEND_TIMEOUT = 0.5    # seconds; a client that cannot take one message in this time is dropped
JSON_UPDATE_RATE = 0.05  # seconds between JSON updates (20Hz = 50ms)

# =============================================================================
# FLIGHT PLAN CONFIGURATION
# =============================================================================
FLIGHTPLAN_DIR = Path.home() / 'flightplans'
FLIGHTPLAN_POLL_INTERVAL = 5.0  # seconds between checking for new .fpl files

# =============================================================================
# DATA CONVERSION AND SCALING FACTORS
# =============================================================================

# QNH conversion and configuration
QNH_TO_HPA_CONVERSION = 2.95299875  # 1 inHg = 2.95299875 hPa (hectopascals)
QNH_MIN_INHG_X_100 = 2800  # Minimum QNH in inHg × 100 format (28.00 inHg)
QNH_MAX_INHG_X_100 = 3100  # Maximum QNH in inHg × 100 format (31.00 inHg)
QNH_DEFAULT_INHG_X_100 = 2992  # Default QNH: 29.92 inHg × 100
QNH_ACCURACY_MULTIPLIER = 4  # QNH is multiplied by 4 to create inHg × 400 for accuracy preservation in short int

# AHRS scaling factor - AHRS values are sent as 10x actual value
AHRS_SCALING_FACTOR = 10
# *****************************************************************************
# *** CLASS for Avionics Data                                               ***
# *****************************************************************************

class RepeatedErrorReporter:
    """Prints an error that keeps happening without filling the log: the first time at once, then at most once
    every `period` seconds with how many happened since (nothing acknowledging the Pi's CAN frames once logged
    366,000 lines, ISSUES.md #14)."""

    def __init__(self, label, period, what="send failure(s)"):
        self.label = label
        self.period = period
        self.what = what
        self.count = 0
        self.last_report = None

    def report(self, error, now):
        self.count += 1
        if self.last_report is None or now - self.last_report >= self.period:
            print(f"{self.label}: {self.count} {self.what} since the last report, last: {error}", flush=True)
            self.count = 0
            self.last_report = now


class PageWatch:
    """Whether the Pi's own page is still drawing (monitor_page()). It is only watched once it has drawn, and it is
    counted in checks, not on the clock: after a stop of this server its waiting messages are read first."""

    def __init__(self):
        self._silent = None             # checks since the page last said it is drawing, None: not watched
        self._last_restart = None

    def drawing(self):
        self._silent = 0

    def reloading(self):
        """The page is about to load itself again"""
        self._silent = PAGE_SILENT_S - PAGE_RELOAD_S

    def check(self, now):
        """Called every PAGE_WATCH_PERIOD: True when the browser is to be restarted"""
        if self._silent is None:
            return False
        self._silent += 1
        if self._silent <= PAGE_SILENT_S or \
                (self._last_restart is not None and now - self._last_restart < PAGE_RESTART_PERIOD):
            return False
        self._silent, self._last_restart = None, now
        return True


class AvionicsData:
    """Class to store all the avionics data received over the CAN bus."""
    # An instance of this class will be used to share the data between the
    # process_can_messages and send_json functions
    def __init__(self):
        # Initialize default values for all data attributes
        self.altitude = None
        self.airspeed = None
        self.vsi = None
        self.static_pressure = None
        self.temperature = None
        self.differential_pressure = None
        self.oat = None             # Outside Air Temperature (°C, from MAX31865 RTD)
        self.true_airspeed = None    # knots, from the AIR module (0x2A); None without a good one
        self.can_qnh = None
        self.can_qnh_hpa = None
        self.qnh_set = False        # False while the QNH is 29.92 "not set" (nobody has set it and none was heard)
        self.qnh_mismatch = False   # the AIR module reports a different QNH from the one held (qnh_state.py)
        self.yaw = None
        self.pitch = None
        self.roll = None
        self.turn_rate = None
        self.accx = None
        self.accy = None
        self.accz = None
        self.calib = None
        self.latitude = None
        self.longitude = None
        self.gps_speed = None
        self.gps_altitude = None
        self.true_track = None
        self.mag_track = None        # GPS track corrected to magnetic with the module's WMM2025 declination (the HSI uses this one)
        self.gps_fix_quality = None  # 0=No fix, 1=GPS, 2=DGPS (WAAS)
        self.gps_fix_3d = None       # 1=No fix, 2=2D, 3=3D
        self.gps_satellites = None   # Number of satellites in use
        self.gps_hdop = None         # Horizontal dilution of precision
        self.gps_vdop = None         # Vertical dilution of precision
        self.gps_declination = None  # magnetic declination from the GPS module, whole degrees, East + (None until it has one)
        self.magx = None
        self.magy = None
        self.magz = None
        self._gps_time = None       # the last time from the GPS, and when it came in (time.monotonic())
        self.tm_year = None         # the clock, UTC: counted on from the last GPS time (count_clock())
        self.tm_mon = None
        self.tm_mday = None
        self.tm_hour = None
        self.tm_min = None
        self.tm_sec = None
        self.position = None        # the lower knob
        self.pressed = None
        self.knob_ok = False        # it is answering (False until its first good read)
        self.qnh_position = None    # the upper knob
        self.qnh_pressed = None
        self.qnh_knob_ok = False    # while False the lower knob works the flight display's items
        # Module health and data validity (module_status.py, evaluated about every 0.1 s)
        self.modules = None         # per module: present, missing, state, version, uptime, age, restarted_age, sensors
        self.valid = None           # per instrument: True if the value can be trusted
        self.data_lost = None       # per message group: True if it has stopped arriving
        self.heading_status = None  # valid, suspect (gyro-only heading), gyro_seconds
        self.system_state = None    # 1 all modules OK, 2 otherwise (for the EFIS heartbeat)
        self.controller_state = None  # last qnh / brightness the controlling page sent, for viewer pages
        self.clients = None         # {"controller": n, "viewers": n} connected display pages
        self.efis = None            # this server's own heartbeat (version, state, mask, uptime, display_clients)
        self.display = None         # screen orientation, saved setting and any trial (display_orientation.py)
        self.aircraft = None        # aircraft settings: airspeed limits and V-speeds in knots (aircraft_settings.py)
        self.aircraft_save = None   # answer to the page's last save: {"id", "ok", "reason"}
        self.aircraft_sharing = None  # speeds that differ from the round display's, and new ones (speeds_can.SpeedsShare)
        self.engine = None          # engine values, levels and failures from the RDAC (engine_data.py), about every 0.1 s
        # The web page decides what to show (wording, colours, flashing) from these facts.
        # Navigation (computed from flight plan + GPS position)
        self.dtk = None         # desired track (degrees)
        self.bearing = None     # bearing to active waypoint (degrees)
        self.xtrack = None      # cross-track error (NM, +right/-left)
        self.cdi_auto_nm = None  # automatic CDI full scale here (NM, 5.0 or 1.25; flightplan.auto_cdi_scale)
        self.dist = None        # distance to active waypoint (NM)
        self.to_from = None     # 'TO' or 'FROM'
        self.wpt_id = None      # active waypoint identifier
        self.route_name = None  # flight plan route name
        self.route_waypoints = None  # list of {id, type} dicts for route display
        self.active_leg = None       # index of active waypoint in route
        self.direct_to_active = False  # True when Direct-To navigation is active
        # Internal (not serialized to JSON)
        self._flight_plan = None  # FlightPlan instance
        self._markers = set()      # names of the fields that carry an invalid-data marker in their latest frame
        self._dtk_true = None      # desired track and bearing as worked out from the flight plan, in TRUE degrees;
        self._bearing_true = None  # update_status() sends them as dtk and bearing in magnetic degrees
        self._status = module_status.StatusTracker(time.monotonic())  # heartbeats and validity
        self._qnh = qnh_state.QnhState(time.monotonic())  # the shared QNH: adopt, send, mismatch
        self._started = time.monotonic()
        self._live = live_values.LiveValues(settings_share.PI)   # the pitch offset and the bugs, shared on CAN
        self._live_taken = 0        # the ones another display changed, not used yet (a bit for each)
        self.bugs = {"altitude_bug": None, "heading_bug": None}      # feet and degrees, None until set (for the pages)
        self._engine = engine_data.EngineData(self._started)  # the RDAC frames and the engine alarm rules
        self._ack = alarm_ack.AlarmAck(settings_share.PI)   # an alarm acknowledged here, for the other displays
        self._times_read = False    # the engine hours have been read from their file
        self._button_read = {}     # when each knob's button was last read, by the name of its attribute (monotonic)
        self._modules_ok_mask = 0  # bit 0 AIR, 1 IMU, 2 GPS seen healthy (for the EFIS heartbeat 0x700)
        self._speeds_answers = collections.deque(maxlen=16)  # the backup display's copies of the speeds (0x466, 0x467), unread
        self._settings_frames = collections.deque(maxlen=128)  # the shared settings' frames (0x480-0x497), unread

    def ms(self):
        """Milliseconds since the start (the clock of live_values.py)"""
        return int((time.monotonic() - self._started) * 1000)

# *****************************************************************************

def is_local_address(remote):
    """True if `remote` (a client address string) is this computer: 127.0.0.1, ::1 or ::ffff:127.0.0.1."""
    try:
        address = ipaddress.ip_address(remote)
    except (ValueError, TypeError):
        return False
    if address.version == 6 and address.ipv4_mapped is not None:
        address = address.ipv4_mapped
    return address.is_loopback

# *****************************************************************************
# *** CLASS Web Socket Response Handler
# *** Created so that the web socket response object can be exposed for
# *** later use sending data to the socket.
# *****************************************************************************

class MyWebSocketResponse:
    """Class to handle websocket responses"""
    def __init__(self):
        # Connected display pages: websocket -> {"role": "controller" or "viewer", "remote": address}
        self._clients = {}
        self._send_tasks = {}   # websocket -> the send in progress for it (see send_json)
        self.can_bus = None
        self.data = None
        self.qnh_send_errors = RepeatedErrorReporter("QNH send", QNH_SEND_LOG_PERIOD)
        self.ack_send_errors = RepeatedErrorReporter("Alarm acknowledge send", QNH_SEND_LOG_PERIOD)
        self.live_send_errors = RepeatedErrorReporter("Pitch offset and bugs send", QNH_SEND_LOG_PERIOD)
        self.backlight_errors = RepeatedErrorReporter("Backlight", BACKLIGHT_LOG_PERIOD, "brightness change(s) not made")
        self.page_watch = PageWatch()
        self.orientation = None     # display_orientation.DisplayOrientation, set in main()
        self._orientation_tasks = set()   # keeps the orientation commands from being garbage collected
        self.speeds_share = None          # speeds_can.SpeedsShare, set by share_speeds()
        self.aircraft_settings = None     # aircraft_settings.AircraftSettings, set in main()
        self._pitch_offset_save = None    # the pending save of a pitch offset change (a task)
        self.display_settings = None      # display_settings.DisplaySettings, set in main()
        self._display_settings_save = None    # the pending save of a display setting change (a task)
        # Initialize backlight with error handling
        self.backlight = None
        self.last_brightness = None
        # brightness log: a change is logged once it has settled (BRIGHTNESS_LOG_SETTLE_S), not every step of a turn
        self._brightness_logged = None
        self._brightness_pending = None
        self._brightness_changed_at = 0.0
        try:
            # Check if the backlight path exists
            backlight_path = find_backlight_path()
            if backlight_path is None:
                print(f"Warning: no backlight found ({', '.join(BACKLIGHT_NAMES)}).")
                print("Available backlight devices:")
                if os.path.exists(BACKLIGHT_DIR):
                    for item in os.listdir(BACKLIGHT_DIR):
                        print(f"  - {os.path.join(BACKLIGHT_DIR, item)}")
                else:
                    print(f"  Backlight directory {BACKLIGHT_DIR} does not exist")
                print("Continuing without backlight control.")
            else:
                self.backlight = Backlight(backlight_sysfs_path=backlight_path)
                # Test if backlight is accessible
                current_brightness = self.backlight.brightness
                print(f"Backlight {backlight_path} initialized successfully. Current brightness: {current_brightness}%")
        except PermissionError as e:
            print(f"Permission error accessing backlight: {e}")
            print("You may need to create a udev rule:")
            print("  echo 'SUBSYSTEM==\"backlight\",RUN+=\"/bin/chmod 666 /sys/class/backlight/%k/brightness /sys/class/backlight/%k/bl_power\"' | sudo tee -a /etc/udev/rules.d/backlight-permissions.rules")
            print("Then reboot or run: sudo udevadm control --reload-rules && sudo udevadm trigger")
            print("Continuing without backlight control.")
        except Exception as e:
            print(f"Warning: Could not initialize backlight: {e}")
            print("Continuing without backlight control.")
            self.backlight = None

    @property
    def web_socket(self):
        """The controller's websocket (the Pi's own page) if one is connected, else None"""
        for web_socket, info in self._clients.items():
            if info["role"] == "controller" and not web_socket.closed:
                return web_socket
        return None

    @property
    def clients(self):
        """All open websockets (controller and viewers)"""
        return [web_socket for web_socket in self._clients if not web_socket.closed]

    def _role(self, request):
        """'controller' for a page opened on this computer, otherwise 'viewer'"""
        return "controller" if is_local_address(request.remote) else "viewer"

    def _update_client_counts(self):
        """Keep data.clients up to date for the status page and the EFIS heartbeat"""
        if self.data is None:
            return
        roles = [info["role"] for web_socket, info in self._clients.items() if not web_socket.closed]
        self.data.clients = {"controller": roles.count("controller"), "viewers": roles.count("viewer")}

    # Function that is called when a request to create a websocket is received
    async def handler(self, request):
        """Handler to process web socket requests"""
        if DEBUG_QNH:
            print("handler called")
        role = self._role(request)

        if role == "viewer":
            viewers = sum(1 for web_socket, info in self._clients.items()
                          if info["role"] == "viewer" and not web_socket.closed)
            if viewers >= MAX_VIEWERS:
                print(f"Display viewer from {request.remote} refused: {MAX_VIEWERS} viewers already connected",
                      flush=True)
                return web.Response(status=503, text="Too many viewers")
        else:
            # A page that was reloaded leaves its old socket behind: only one controller at a time
            for web_socket, info in list(self._clients.items()):
                if info["role"] == "controller" and not web_socket.closed:
                    await web_socket.close()

        # Create a websocket response object and prepare it for use
        web_socket = web.WebSocketResponse()
        await web_socket.prepare(request)

        self._clients[web_socket] = {"role": role, "remote": request.remote}
        self._update_client_counts()
        print(f"Display {role} connected from {request.remote}", flush=True)
        try:
            # Iterate over the messages (msg) return by the Web Socket (web_socket)
            # I expect we should sit in this loop until told to close the socket
            async for msg in web_socket:
                if DEBUG_WEBSOCKET:
                    print("websocket message received")
                if msg.type == aiohttp.WSMsgType.TEXT:
                    # Check message length before slicing to avoid IndexError
                    if len(msg.data) >= 5 and msg.data[0:5] == 'close':
                        if DEBUG_WEBSOCKET:
                            print("websocket close message")
                        await web_socket.close()
                    elif len(msg.data) >= 5 and msg.data[0:5] == 'ready':
                        # do nothing really other than recognize that ready
                        # was sent
                        if DEBUG_WEBSOCKET:
                            print("websocket ready message")
                    # The efis-display.js will send json data prefixed with 'json'
                    elif len(msg.data) >= 4 and msg.data[0:4] == 'json':
                        if role == "controller":
                            if DEBUG_WEBSOCKET:
                                print("json message")
                            # process the json send from the efis-display.js
                            self.process_json_data(msg)
                        elif DEBUG_WEBSOCKET:
                            print("json message from a viewer ignored")
                elif msg.type == aiohttp.WSMsgType.ERROR:
                    if DEBUG_WEBSOCKET:
                        print('ws connection closed with exception %s' % web_socket.exception())
            if DEBUG_WEBSOCKET:
                print('websocket connection closed')
        finally:
            # Always execute this code
            # Close the web socket and forget it
            if DEBUG_WEBSOCKET:
                print('websocket connection closed in finally')
            await web_socket.close()
            self._clients.pop(web_socket, None)
            self._update_client_counts()
            print(f"Display {role} from {request.remote} disconnected", flush=True)

        # Return the websocket response object - required by aiohttp's API
        return web_socket

    def log_brightness(self, brightness):
        """Log a brightness change from the controlling page once it has settled (the page sends its brightness
        about once a second and on every step of a turn): "Brightness 0 -> 100"."""
        try:
            brightness = max(0, min(100, int(brightness)))
        except (ValueError, TypeError):
            return
        now = time.monotonic()
        if brightness != self._brightness_pending:
            self._brightness_pending = brightness
            self._brightness_changed_at = now
        if (self._brightness_pending != self._brightness_logged and
                now - self._brightness_changed_at >= BRIGHTNESS_LOG_SETTLE_S):
            before = "start" if self._brightness_logged is None else self._brightness_logged
            print(f"Brightness {before} -> {self._brightness_pending} from the page", flush=True)
            self._brightness_logged = self._brightness_pending

    def process_json_data(self, web_socket_message):
        """Process any json that is contained in the web socket message"""

        if DEBUG_CAN:
            print("websocket message with json received")

        # decode the json
        try:
            dict_object = json.loads(web_socket_message.data[4:])
            try:
                if self.data is not None and self.data.controller_state is None:
                    self.data.controller_state = {}

                # Get QNH. It is only processed when the message carries one: a route command
                # (active_leg, direct_to) has no qnh and must not send a default to the CAN bus.
                # QNH is received in inHg × 100 format (e.g., 2992 = 29.92 inHg)
                qnh = dict_object.get('qnh', None)
                if qnh is not None:
                    # Validate and clamp QNH to reasonable range (28.00-31.00 inHg)
                    # Convert to int to handle any float values, then clamp
                    qnh = int(qnh)
                    qnh = max(QNH_MIN_INHG_X_100, min(QNH_MAX_INHG_X_100, qnh))

                    if DEBUG_QNH:
                        print(f"QNH from json= {qnh} (clamped to range {QNH_MIN_INHG_X_100}-{QNH_MAX_INHG_X_100})")

                    # A change by the person at the controller page: hold it and send it at once.
                    # Every QNH change is logged with its source (finding what set 28.00, 2026-11-14).
                    if self.data is not None:
                        previous = self.data._qnh.value
                        if self.data._qnh.on_user(qnh, time.monotonic()):
                            print(f"QNH {previous} -> {qnh} from the page", flush=True)
                        self.service_qnh()

                # The person at the controller page left the 29.92 of "not set" as it is: it is the QNH
                if dict_object.get('qnh_accept') is True and self.data is not None:
                    if self.data._qnh.on_accept():
                        print(f"QNH {self.data._qnh.value} accepted from the page", flush=True)
                    self.service_qnh()

                # A line the page wants in this log (e.g. a knob jump it ignored), kept short
                page_log = dict_object.get('log', None)
                if isinstance(page_log, str):
                    print(f"Page: {page_log[:200]}", flush=True)

                # The page is still drawing (once a second), or is about to load itself again
                if dict_object.get('drawing') is True:
                    self.page_watch.drawing()
                if dict_object.get('reloading') is True:
                    self.page_watch.reloading()
                
                # The pilot's CDI scale ("auto", or a fixed full scale in NM), kept for reloads and viewer pages
                cdi_scale = dict_object.get('cdi_scale', None)
                if cdi_scale is not None and self.data is not None:
                    if cdi_scale == 'auto' or cdi_scale in display_settings.CDI_SCALE_CHOICES_NM:
                        previous = self.data.controller_state.get('cdi_scale', 'auto')
                        self.data.controller_state['cdi_scale'] = cdi_scale
                        print(f"CDI scale {previous} -> {cdi_scale} from the page", flush=True)
                        self.change_display_setting('cdi_scale', cdi_scale, log=False)

                # Process brightness if provided
                brightness = dict_object.get('brightness', None)
                if brightness is not None:
                    if DEBUG_BRIGHTNESS:
                        print(f'Brightness received from client: {brightness}')
                    if self.data is not None:
                        try:
                            self.data.controller_state["brightness"] = max(0, min(100, int(brightness)))
                        except (ValueError, TypeError):
                            pass
                    self.log_brightness(brightness)
                    
                    if self.backlight is not None:
                        try:
                            # Ensure brightness is in valid range (0-100)
                            brightness = max(0, min(100, int(brightness)))
                            # Only write to backlight if value has changed
                            if brightness != self.last_brightness:
                                self.backlight.brightness = brightness
                                self.last_brightness = brightness
                                if DEBUG_BRIGHTNESS:
                                    print(f'Backlight brightness set to: {brightness}%')
                        except (ValueError, TypeError, AttributeError, OSError, RuntimeError) as e:
                            # (the page sends its brightness about once a second: that tries again)
                            self.backlight_errors.report(e, time.monotonic())
                    else:
                        if DEBUG_BRIGHTNESS:
                            print("Backlight not available, skipping brightness update")

                # Process active_leg selection (leg mode from route overlay)
                active_leg = dict_object.get('active_leg', None)
                if active_leg is not None and self.data._flight_plan is not None:
                    active_leg = int(active_leg)
                    fp = self.data._flight_plan
                    if 1 <= active_leg < len(fp.waypoints):
                        fp.active_leg = active_leg
                        fp.direct_to_origin = None  # clear any Direct-To
                        self.data.active_leg = active_leg
                        self.data.direct_to_active = False
                        print(f"Leg selected: {fp.active_waypoint_id} (leg {active_leg})")

                # Process Direct-To command
                direct_to = dict_object.get('direct_to', None)
                if direct_to is not None and self.data._flight_plan is not None:
                    fp = self.data._flight_plan
                    index = int(direct_to)
                    if self.data.latitude is not None and self.data.longitude is not None:
                        lat = self.data.latitude / 1_000_000
                        lon = self.data.longitude / 1_000_000
                        if fp.activate_direct_to(index, lat, lon):
                            self.data.active_leg = fp.active_leg
                            self.data.direct_to_active = True

                # Process Cancel Direct-To command
                if dict_object.get('cancel_direct_to', False) and self.data._flight_plan is not None:
                    self.data._flight_plan.cancel_direct_to()
                    self.data.direct_to_active = False

                # Display orientation commands from the Menu (only the controller's messages get here)
                if self.orientation is not None:
                    if 'orientation_request' in dict_object:
                        self._start_orientation(self.orientation_request(dict_object['orientation_request']))
                    if dict_object.get('orientation_keep', False):
                        self._start_orientation(self.orientation_keep())
                    if dict_object.get('orientation_revert', False):
                        self._start_orientation(self.orientation_revert())

                # The aircraft symbol's pitch offset from the knob (degrees, + up; allowed in the air): used at once,
                # saved to aircraft_settings.json a moment after the knob stops
                pitch_offset = dict_object.get('pitch_offset', None)
                if pitch_offset is not None and self.aircraft_settings is not None:
                    self.service_live()         # (one from another display that came before this)
                    previous = self.aircraft_settings.settings["attitude"]["pitch_offset"]
                    value = self.aircraft_settings.set_pitch_offset(pitch_offset)
                    if value is not None and value != previous:
                        if self.data is not None:
                            self.data.aircraft = self.aircraft_settings.settings
                        print(f"Pitch offset {previous:+.1f} -> {value:+.1f} deg from the page", flush=True)
                        self._schedule_pitch_offset_save()
                        self.service_live()

                # The engine alarms acknowledged with the knob or a touch: {"engine_ack": true}
                if dict_object.get('engine_ack') is True and self.data is not None:
                    self.acknowledge_alarms()

                # A timer reset with the knob on the engine's Timers page: {"engine_reset": "flight", "oil_change" or "extremes"}
                if 'engine_reset' in dict_object and self.data is not None:
                    self.engine_reset(dict_object['engine_reset'])

                # The bugs from the knob: {"altitude_bug": feet} or {"heading_bug": degrees}
                for name, item in (("altitude_bug", live_values.ALTITUDE), ("heading_bug", live_values.HEADING)):
                    bug = dict_object.get(name, None)
                    if isinstance(bug, (int, float)) and not isinstance(bug, bool) and self.data is not None:
                        self.service_live()
                        self.data._live.change(item, round(bug), self.data.ms())
                        self.service_live()

                # A display setting from the Menu or Maintenance rows (display_settings.py), used at once and saved
                # a few seconds after the last change: {"display_setting": {"name": "lower_display", "value": "engine"}}
                setting = dict_object.get('display_setting', None)
                if isinstance(setting, dict):
                    self.change_display_setting(setting.get('name'), setting.get('value'))

                # New speeds from the Menu's Airspeed Limits or V-Speeds page (refused in the air):
                # {"aircraft_settings": {"group": "airspeed" (any of speeds_can.GROUP_NUMBER), "speeds": {...}}, "request_id": n}
                change = dict_object.get('aircraft_settings', None)
                if isinstance(change, dict) and self.aircraft_settings is not None:
                    self._start_orientation(self.save_aircraft_settings(change.get('group'), change.get('speeds'),
                                                                        dict_object.get('request_id')))

                # The speeds were changed here and on another display, and the pilot chose (refused in the air):
                # {"aircraft_choose": {"group": "airspeed" (any of speeds_can.GROUP_NUMBER), "use": "this" or "theirs"}, "request_id": n}
                choice = dict_object.get('aircraft_choose', None)
                if isinstance(choice, dict) and self.speeds_share is not None:
                    self.choose_aircraft_settings(choice.get('group'), choice.get('use'), dict_object.get('request_id'))

            except (KeyError, ValueError, TypeError) as e:
                # Data not received or invalid format, ignore it
                if DEBUG:
                    print(f"Error processing JSON data: {e}")
        except (json.JSONDecodeError, IndexError, AttributeError) as e:
            # If we didn't get valid JSON data, just ignore it
            if DEBUG:
                print(f"Error decoding JSON message: {e}")

    def change_display_setting(self, name, value, log=True):
        """Take a new display setting from the controller page; the file is written DISPLAY_SETTINGS_SAVE_DELAY
        after the last change (several quick presses make one write to the SD card)."""
        if self.display_settings is None:
            return
        previous = self.display_settings.settings.get(name)
        changed, problem = self.display_settings.change(name, value)
        if problem:
            print(f"Display setting {name} = {value!r} from the page refused: {problem}", flush=True)
        elif changed:
            if log:
                print(f"Display setting {name} {previous} -> {value} from the page", flush=True)
            self._schedule_display_settings_save()

    def _schedule_display_settings_save(self):
        if self._display_settings_save is not None:
            self._display_settings_save.cancel()
        self._display_settings_save = None
        try:
            self._display_settings_save = asyncio.get_running_loop().create_task(self._save_display_settings_later())
        except RuntimeError:        # no running loop (not expected in the server)
            pass

    async def _save_display_settings_later(self):
        await asyncio.sleep(DISPLAY_SETTINGS_SAVE_DELAY)
        ok, reason = await asyncio.to_thread(self.display_settings.save)
        print("Display settings " + ("saved" if ok else f"not saved: {reason}"), flush=True)

    async def get_display_settings(self, request):
        """The saved display settings for the Pi's own page, read before it makes its canvases (antialias can only
        be chosen then). The defaults if the settings are not loaded yet."""
        if self.display_settings is None:
            return web.json_response(display_settings.defaults())
        return web.json_response(self.display_settings.settings)

    def _schedule_pitch_offset_save(self):
        """Save the settings PITCH_OFFSET_SAVE_DELAY after the last pitch offset change (one write per adjustment,
        not one per knob click)"""
        if self._pitch_offset_save is not None:
            self._pitch_offset_save.cancel()
        self._pitch_offset_save = None
        try:
            self._pitch_offset_save = asyncio.get_running_loop().create_task(self._save_pitch_offset_later())
        except RuntimeError:        # no running loop (not expected in the server)
            pass

    async def _save_pitch_offset_later(self):
        await asyncio.sleep(PITCH_OFFSET_SAVE_DELAY)
        ok, reason = await asyncio.to_thread(self.aircraft_settings.save)
        offset = self.aircraft_settings.settings["attitude"]["pitch_offset"]
        print(f"Pitch offset {offset:+.1f} deg " + ("saved" if ok else f"not saved: {reason}"), flush=True)

    def _start_orientation(self, coroutine):
        """Run an orientation or settings command in the background (the message handler is not async)"""
        try:
            task = asyncio.get_running_loop().create_task(coroutine)
        except RuntimeError:        # no running loop (not expected in the server)
            coroutine.close()
            return
        self._orientation_tasks.add(task)
        task.add_done_callback(self._orientation_tasks.discard)

    async def orientation_request(self, name):
        """Start a trial of a new screen orientation (refused while flying or when already trying one)"""
        speeds = (self.data.airspeed if self.data is not None else None,
                  self.data.gps_speed if self.data is not None else None)
        ok, reason = await self.orientation.request(name, speeds)
        print(f"Display orientation trial of {name}: " + ("started" if ok else f"refused ({reason})"), flush=True)

    async def save_aircraft_settings(self, group, speeds, request_id):
        """Save one group of the page's speeds (in a thread: the save waits for the SD card) and answer the page"""
        speeds_kt = (self.data.airspeed if self.data is not None else None,
                     self.data.gps_speed if self.data is not None else None)
        if group == "engine_hours":
            ok, reason = self.set_engine_hours(speeds, speeds_kt)
        else:
            ok, reason = await asyncio.to_thread(self.aircraft_settings.change, group, speeds, speeds_kt)
        if not ok:
            print(f"Aircraft settings ({group}) from the page not saved: {reason}", flush=True)
        if self.data is not None:
            self.data.aircraft = self.aircraft_settings.settings
            self.data.aircraft_save = {"id": request_id, "ok": ok, "reason": reason}

    def set_engine_hours(self, values, speeds_kt):
        """The engine hours typed on the page: every display takes them (engine_times.py). Not a setting, so they are not
        in the aircraft settings; share_speeds() sends and saves them."""
        if aircraft_settings.is_airborne(speeds_kt):
            return False, "Not while flying"
        hours = values.get("hours") if isinstance(values, dict) else None
        if isinstance(hours, bool) or not isinstance(hours, (int, float)) or not 0 <= hours <= engine_times.MOST / 10:
            return False, f"The hours must be 0 to {engine_times.MOST / 10:.0f}"
        times = self.data._engine.times
        before = times.hours
        times.set_hours(round(hours * 10))
        print(f"Engine hours set on the page: {before:.1f} -> {times.hours:.1f}", flush=True)
        return True, None

    def engine_reset(self, what):
        """From the engine's Timers page: the flight time or the oil change (for every display, engine_times.py), or this
        flight's highest and lowest values (this display's)."""
        engine = self.data._engine
        resets = {"flight": engine.times.reset_flight, "oil_change": engine.times.oil_changed, "extremes": engine.reset_extremes}
        if not isinstance(what, str) or what not in resets:
            return
        print(f"Engine page reset: {what} (flight {engine.times.flight_ms / 60000:.0f} min, "
              f"engine {engine.times.hours:.1f} h)", flush=True)
        resets[what]()

    def choose_aircraft_settings(self, group, use, request_id):
        """Keep this display's speeds or the other's, for both, and answer the page"""
        speeds_kt = (self.data.airspeed, self.data.gps_speed)
        if group not in aircraft_settings.ALWAYS and aircraft_settings.is_airborne(speeds_kt):
            ok, reason = False, "Not while flying"
        else:
            ok, reason = self.speeds_share.choose(group, use, time.monotonic())
        self.data.aircraft = self.aircraft_settings.settings
        self.data.aircraft_save = {"id": request_id, "ok": ok, "reason": reason}

    async def orientation_keep(self):
        if await self.orientation.keep():
            print(f"Display orientation {self.orientation.saved} kept and saved", flush=True)

    async def orientation_revert(self):
        if await self.orientation.revert():
            print(f"Display orientation trial reverted to {self.orientation.saved}", flush=True)

    def service_qnh(self):
        """Send the QNH if qnh_state says one is due (a change by a person, or the keep-alive after 1000 ms +/- 20 ms of
        silence), and publish the state for the pages. Called after a change from the page and every
        QNH_SERVICE_PERIOD."""
        if self.data is None:
            return
        state = self.data._qnh
        now = time.monotonic()
        value = state.due(now)
        if value is not None:
            if DEBUG_QNH:
                print(f"sending QNH {value} on CAN")
            if self.can_bus is not None:
                try:
                    self.can_bus.send(self.pack_can_qnh_msg(value))
                except Exception as e:
                    self.qnh_send_errors.report(e, time.monotonic())
        if self.data.controller_state is None:
            self.data.controller_state = {}
        self.data.controller_state["qnh"] = state.value
        self.data.qnh_set = state.is_set
        self.data.qnh_mismatch = state.mismatch(now)

    def acknowledge_alarms(self):
        """The person at the page acknowledged the engine alarms: they stop flashing here and on the other displays
        (alarm_ack.py)"""
        channels = self.data._engine.acknowledge()
        if channels:
            print(f"Engine alarms acknowledged on the page: {alarm_names(channels)}", flush=True)
            self.data._ack.press(channels)
            self.service_ack()

    def service_ack(self):
        """Send what is due of it. Called as service_qnh()."""
        if self.data is None:
            return
        payload = self.data._ack.due(self.data.ms())
        if payload is not None and self.can_bus is not None:
            try:
                self.can_bus.send(can.Message(arbitration_id=self.data._ack.can_id, data=payload, is_extended_id=False))
            except Exception as e:
                self.ack_send_errors.report(e, time.monotonic())

    def service_live(self):
        """Keep the pitch offset and the bugs the same as the other displays' (live_values.py): use what they changed, see
        what was changed here, send what is due. Called as service_qnh()."""
        if self.data is None or self.aircraft_settings is None:
            return
        live, settings = self.data._live, self.aircraft_settings
        taken, self.data._live_taken = self.data._live_taken, 0
        attitude = settings.settings["attitude"]
        pitch = round(attitude["pitch_offset"] * 10)
        if not taken & (1 << live_values.PITCH) and pitch != live.value[live_values.PITCH]:     # changed here, or in the file
            live.change(live_values.PITCH, pitch, self.data.ms())
        pitch = live.get(live_values.PITCH)
        if pitch is not None and (pitch / 10, live.number) != (attitude["pitch_offset"], attitude["change"]):
            settings.set_pitch_offset(pitch / 10, live.number)
            self.data.aircraft = settings.settings
            self._schedule_pitch_offset_save()
        payload = live.due(self.data.ms())
        if payload is not None and self.can_bus is not None:
            try:
                self.can_bus.send(can.Message(arbitration_id=live.can_id, data=payload, is_extended_id=False))
            except Exception as e:
                self.live_send_errors.report(e, time.monotonic())
        self.data.bugs = {"altitude_bug": live.get(live_values.ALTITUDE), "heading_bug": live.get(live_values.HEADING)}

    def pack_can_qnh_msg(self, qnh):
        """ Pack the qnh value into a message for sending on the CAN bus.
        
        Args:
            qnh: QNH value in inHg × 100 format (e.g., 2992 = 29.92 inHg)
            
        Returns:
            can.Message: Packed CAN message ready to send
        """
        # Convert from inHg × 100 to hPa (qnh is in inHg × 100, so divide by conversion factor)
        qnh_hpa = round(qnh / QNH_TO_HPA_CONVERSION)
        # qnh is in inHg × 100, so qnh*QNH_ACCURACY_MULTIPLIER gives inHg × 400 for accuracy preservation
        qnh_message = struct.pack("<hhBBBB",
                                    qnh_hpa,
                                    int(qnh * QNH_ACCURACY_MULTIPLIER),
                                    0,0,0,0)
        message = can.Message(arbitration_id=CAN_MSG_ID.QNH.value,
                              data=qnh_message,
                              is_extended_id=False)
        if DEBUG_CAN:
            print(message)
        return message
    
# *****************************************************************************

# -----------------------------------------------------------------------------
# --- Asynchronous function to create the web and websocket servers         ---
# -----------------------------------------------------------------------------
# --- handler = the response handler to be used for the websocket serve     ---
# -----------------------------------------------------------------------------
async def create_servers(websocket_handler, display_settings_handler):
    """Create web server to handle requests for both the web page and the
        websocket"""

    # -------------------------------------------------------------------------
    # --- Create the web server                                             ---
    # -------------------------------------------------------------------------

    # Notes: using web as that is how aiohttp was imported
    # Create an application instance
    server = web.Application()

    # Ask browsers to check every page file with the server before using a cached copy (the ETag
    # answer is a short 304 when nothing changed). Without it a browser can keep an old module,
    # e.g. a new efis-display.js running with an old menuOverlay.mjs after a copy to the Pi.
    async def no_cache(request, response):
        response.headers['Cache-Control'] = 'no-cache'
    server.on_response_prepare.append(no_cache)

    # --- Add the routes used to respond to various requests
    # --- For the index file at '/' use the get_index response function
    # --- For /support/ just return the files from the directory
    # --- For /ws which is the web socket use the MyWebSocketResponse handler
    server.add_routes([web.get('/', get_index),
                       web.static('/support/','./support/'),
                       web.get('/ws', websocket_handler),
                       web.get('/display_settings', display_settings_handler)])

    # Create the application runner
    runner = web.AppRunner(server)

    # Start the application
    await runner.setup()

    # create the site
    site = web.TCPSite(runner)  # Try this so we listen on all addresses
    # The following should be used for the production version
    #site = web.TCPSite(runner, 'localhost', 8080)

    # Start the Site
    await site.start()

    print("aio-Server.py has started the web server.")

# -----------------------------------------------------------------------------
# --- handler for get_index                                                ---
# -----------------------------------------------------------------------------

async def get_index(request):
    """Return index.html file when the root directory is requested"""
    if request.path == '/':
        # Use __file__ to get path relative to script location for predictable behavior
        # This is more reliable than Path.cwd() which depends on where the script is run from
        script_dir = Path(__file__).parent
        index_path = script_dir / 'index.html'
        
        # Validate that the path is within the expected directory (security check)
        # Ensure the resolved path is still within the script directory
        try:
            resolved_path = index_path.resolve()
            script_dir_resolved = script_dir.resolve()
            if not str(resolved_path).startswith(str(script_dir_resolved)):
                if DEBUG:
                    print(f"Security warning: index.html path outside script directory: {resolved_path}")
                return web.Response(status=403, text="Access denied")
        except (OSError, ValueError) as e:
            if DEBUG:
                print(f"Error resolving path: {e}")
            return web.Response(status=500, text="Error resolving file path")
        
        # Check if file exists before trying to open it
        if not index_path.exists():
            if DEBUG:
                print(f"Warning: index.html not found at {index_path}")
            return web.Response(status=404, text="index.html not found")
        
        # Use context manager to ensure file is properly closed
        try:
            with open(index_path, 'r', encoding='utf-8') as index_file:
                index_content = index_file.read()
            return web.Response(text=index_content, content_type="text/html")
        except (IOError, OSError) as e:
            if DEBUG:
                print(f"Error reading index.html: {e}")
            return web.Response(status=500, text="Error reading index.html")
    return web.Response(status=404)




# -----------------------------------------------------------------------------
# --- CAN Message Processing Helper Functions                                 ---
# -----------------------------------------------------------------------------

def decode_field(data, name, raw, marker=MARKER_INT16, divisor=1):
    """The value of one field of a CAN message, or None when the module sent the invalid-data marker.

    The raw value is compared with the marker before any scaling, so a marker is never shown as 32767 or
    3276.7. The names of the fields that carry a marker are kept in data._markers (a field's entry is replaced
    by every frame, so the marker clears when a normal frame arrives); update_status() turns them into
    invalid instruments."""
    if raw == marker:
        data._markers.add(name)
        return None
    data._markers.discard(name)
    return raw / divisor if divisor != 1 else raw


def validate_message_length(msg, expected_length, message_name):
    """Validate CAN message data length
    
    Args:
        msg: CAN message object
        expected_length: Expected minimum data length in bytes
        message_name: Name of message type for error messages
        
    Returns:
        bool: True if valid, False otherwise
    """
    if len(msg.data) < expected_length:
        if DEBUG_CAN:
            print(f"Invalid data length for {message_name} message: {len(msg.data)} bytes, expected {expected_length}")
        return False
    return True

# -----------------------------------------------------------------------------
# --- Individual CAN Message Handler Functions                                ---
# -----------------------------------------------------------------------------

async def process_altitude_message(msg, data, last_received_times):
    """Process altitude/airspeed/VSI message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "altitude"):
        return False
    
    try:
        # struct.unpack for altitude is here - unpacks airspeed (h), altitude (l), vsi (h)
        (airspeed, altitude, vsi) = struct.unpack("<hlh", msg.data)
        data.airspeed = decode_field(data, "airspeed", airspeed)
        data.altitude = decode_field(data, "altitude", altitude, MARKER_INT32)
        data.vsi = decode_field(data, "vertical_speed", vsi)
        if DEBUG:
            print(data.vsi, data.airspeed)
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking altitude message: {e}")
        return False

async def process_static_pressure_message(msg, data, last_received_times):
    """Process static pressure and temperature message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "static pressure"):
        return False
    
    try:
        (static_pressure, temperature, differential_pressure, qnh_in_use, qnh_flags) = (
            struct.unpack("<hbhhB", msg.data)
        )
        # Bytes 5-7: the QNH the AIR module is using (inHg x 100, 0x7FFF = invalid) and its flags
        data._qnh.on_air_report(qnh_in_use, qnh_flags, time.monotonic())
        data.static_pressure = decode_field(data, "static_pressure", static_pressure)
        data.temperature = temperature
        data.differential_pressure = decode_field(data, "differential_pressure", differential_pressure)
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking static pressure message: {e}")
        return False

async def process_oat_message(msg, data, last_received_times):
    """Process OAT (Outside Air Temperature) message from MAX31865 RTD sensor"""
    if not validate_message_length(msg, 8, "OAT"):
        return False
    try:
        (oat_raw, humidity, tas_raw, _, _, _) = struct.unpack("<hBhBBB", msg.data)
        data.oat = decode_field(data, "oat", oat_raw, divisor=10.0)  # Convert from °C × 10 to °C
        # True airspeed, knots x 10, worked out by the AIR module: the marker without pitot, static or temperature.
        # 0 is standing still, but an AIR module from before 1.0.42 always sends 0: then there is none
        if tas_raw == MARKER_INT16 or (tas_raw <= 0 and (data.airspeed is None or data.airspeed >= TAS_ZERO_BELOW)):
            data.true_airspeed = None
        else:
            data.true_airspeed = max(tas_raw, 0) / 10.0
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking OAT message: {e}")
        return False

async def process_qnh_message(msg, data, last_received_times):
    """Process QNH message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "QNH"):
        return False
    
    try:
        (qnh_hpa, qnhx4, dummy_3, dummy_4, dummy_5, dummy_6) = (
            struct.unpack("<hhBBBB", msg.data))
        # qnhx4 is inHg × 400, divide by QNH_ACCURACY_MULTIPLIER to convert to inHg
        data.can_qnh = qnhx4 / QNH_ACCURACY_MULTIPLIER
        data.can_qnh_hpa = qnh_hpa
        # Any ID in the block 0x2C to 0x33 counts; the last frame heard wins (qnh_state.py)
        previous = data._qnh.value
        adopted = data._qnh.on_can(msg.arbitration_id, qnh_hpa, qnhx4, time.monotonic())
        if adopted is not None and adopted != previous:
            print(f"QNH {previous} -> {adopted} from CAN 0x{msg.arbitration_id:X}", flush=True)
        if DEBUG_JSON:
            print(data.can_qnh)
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking QNH message: {e}")
        return False

async def process_ahrs_orient_message(msg, data, last_received_times):
    """Process AHRS orientation message (roll, pitch, yaw)
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp
        
    Returns:
        bool: True if successful, False otherwise
    """
    if DEBUG_CAN:
        print("orient")
    
    if not validate_message_length(msg, 8, "AHRS orient"):
        return False
    
    try:
        (yaw, pitch, roll, turn_rate) = struct.unpack("<hhhh", msg.data)
        # Data received from Arduino already converted from sensor native frame (NWU)
        # to aircraft standard (NED). Only scaling needed here.
        # AHRS values are sent as 10x actual value, divide by AHRS_SCALING_FACTOR
        data.yaw = decode_field(data, "heading", yaw, divisor=AHRS_SCALING_FACTOR)
        data.pitch = decode_field(data, "pitch", pitch, divisor=AHRS_SCALING_FACTOR)
        data.roll = decode_field(data, "roll", roll, divisor=AHRS_SCALING_FACTOR)
        data.turn_rate = decode_field(data, "turn_rate", turn_rate, divisor=AHRS_SCALING_FACTOR)
        last_received_times[CAN_MSG_ID.AHRS_ORIENT.value] = time.monotonic()
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking AHRS orient message: {e}")
        return False

async def process_ahrs_accel_message(msg, data, last_received_times):
    """Process AHRS accelerometer message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp
        
    Returns:
        bool: True if successful, False otherwise
    """
    if DEBUG_CAN:
        print("accel")
    
    if not validate_message_length(msg, 8, "AHRS accel"):
        return False
    
    try:
        (accx, accy, accz, data.calib) = struct.unpack("<hhhh", msg.data)
        data.accx = decode_field(data, "accel_x", accx)
        data.accy = decode_field(data, "accel_y", accy)
        data.accz = decode_field(data, "accel_z", accz)
        last_received_times[CAN_MSG_ID.AHRS_ACCEL.value] = time.monotonic()
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking AHRS accel message: {e}")
        return False

async def process_gps1_message(msg, data, last_received_times):
    """Process GPS1 message (latitude, longitude)
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "GPS1"):
        return False
    
    try:
        (latitude, longitude) = struct.unpack("<ll", msg.data)
        #TODO: Check if we are carrying enough significant digits
        #       in the following calculations
        data.latitude = latitude  # / 10^6
        data.longitude = longitude  # / 10^6

        # Compute flight plan navigation if a plan is loaded
        if data._flight_plan is not None:
            nav = compute_navigation(latitude, longitude, data._flight_plan)
            if nav:
                data._dtk_true = nav['dtk']          # true degrees; update_status() converts to magnetic
                data._bearing_true = nav['bearing']
                data.xtrack = nav['xtrack']
                data.cdi_auto_nm = nav['cdi_auto_nm']
                data.dist = nav['dist']
                data.to_from = nav['to_from']
                data.wpt_id = nav['wpt_id']
                data.route_name = nav['route_name']
                # Keep active_leg and direct-to state in sync
                data.active_leg = data._flight_plan.active_leg
                data.direct_to_active = data._flight_plan.direct_to_active
                if DEBUG_NAV:
                    print(f"Nav: {nav['wpt_id']} DTK={nav['dtk']} "
                          f"BRG={nav['bearing']} XTK={nav['xtrack']} "
                          f"DST={nav['dist']} {nav['to_from']}")
            else:
                data._dtk_true = data._bearing_true = None
                data.dtk = data.bearing = data.xtrack = data.cdi_auto_nm = None
                data.dist = data.to_from = data.wpt_id = data.route_name = None

        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking GPS1 message: {e}")
        return False

async def process_gps2_message(msg, data, last_received_times):
    """Process GPS2 message (speed, altitude, track)
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "GPS2"):
        return False
    
    try:
        (data.gps_speed, data.gps_altitude, data.true_track, data.mag_track) = (
            struct.unpack("<hhhh", msg.data)
        )
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking GPS2 message: {e}")
        return False

async def process_gps3_message(msg, data, last_received_times):
    """Process GPS3 message (GPS status: fix quality, satellites, HDOP, VDOP)

    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)

    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "GPS3"):
        return False

    try:
        (fq, fq3d, sats, declination, hdop_raw, vdop_raw) = (
            struct.unpack("<BBBbhh", msg.data)
        )
        # byte 3: magnetic declination in whole degrees, East positive; 0x7F = not calculated yet
        # (modules before GPS_Module 1.0.9 sent 0 here, which reads as a declination of 0)
        data.gps_declination = None if declination == DECLINATION_UNKNOWN else declination
        data.gps_fix_quality = fq
        data.gps_fix_3d = fq3d
        data.gps_satellites = sats
        data.gps_hdop = round(hdop_raw / 100.0, 1)
        data.gps_vdop = round(vdop_raw / 100.0, 1)
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking GPS3 message: {e}")
        return False

async def process_magx_message(msg, data, last_received_times):
    """Process magnetometer X message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 4, "MAGX"):
        return False
    
    try:
        # keep only the first element of the tuple returned
        data.magx = struct.unpack("<f", msg.data)[0]
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking MAGX message: {e}")
        return False

async def process_magy_message(msg, data, last_received_times):
    """Process magnetometer Y message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 4, "MAGY"):
        return False
    
    try:
        # keep only the first element of the tuple returned
        data.magy = struct.unpack("<f", msg.data)[0]
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking MAGY message: {e}")
        return False

async def process_magz_message(msg, data, last_received_times):
    """Process magnetometer Z message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 4, "MAGZ"):
        return False
    
    try:
        # keep only the first element of the tuple returned
        data.magz = struct.unpack("<f", msg.data)[0]
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking MAGZ message: {e}")
        return False

def count_clock(data, now):
    """The clock counts on from the last GPS time with this computer's own timer, so it keeps running without the GPS
    (as the round display). There is no time until the first one from the GPS."""
    if data._gps_time is None:
        return
    gps_datetime, heard = data._gps_time
    t = gps_datetime + datetime.timedelta(seconds=max(0, now - heard))
    data.tm_year, data.tm_mon, data.tm_mday = t.year, t.month, t.day
    data.tm_hour, data.tm_min, data.tm_sec = t.hour, t.minute, t.second

async def process_time_sync_message(msg, data, last_received_times):
    """Process time sync message
    
    Args:
        msg: CAN message object
        data: AvionicsData instance to update
        last_received_times: Dictionary to update with receive timestamp (unused here)
        
    Returns:
        bool: True if successful, False otherwise
    """
    if not validate_message_length(msg, 8, "TIME_SYNC"):
        return False
    
    try:
        (year, month, day, hour, minute, second, _, _) = struct.unpack("<bbbbbbbb", msg.data)
        gps_datetime = datetime.datetime(2000 + year, month, day, hour, minute, min(second, 59), tzinfo=None)
        now = time.monotonic()
        data._gps_time = (gps_datetime, now)
        count_clock(data, now)
        if DEBUG_GPS_TIME:
            print(f"{gps_datetime}")
        return True
    except struct.error as e:
        if DEBUG_CAN:
            print(f"Error unpacking TIME_SYNC message: {e}")
        return False
    except (ValueError, TypeError) as e:
        if DEBUG_GPS_TIME:
            print(f"Error creating GPS datetime: {e}")
        return False

async def process_heartbeat_message(msg, data, last_received_times):
    """Process a module heartbeat (0x701 IMU, 0x702 AIR, 0x703 GPS, 0x704 backup display).

    The tracker keeps the state, sensors mask, version and uptime of each module.
    Returns True if it was a valid heartbeat."""
    return data._status.on_heartbeat(msg.arbitration_id, bytes(msg.data), time.monotonic())

async def process_rdac_message(msg, data, last_received_times):
    """Process an MGL RDAC XF frame (0x201 to 0x208, address 32). The RDAC sends these by itself; nothing asks
    for them. engine_data.py keeps the frames; monitor_status() works out the engine values.
    Returns True if it was a frame the engine page uses."""
    return data._engine.on_frame(msg.arbitration_id, bytes(msg.data), time.monotonic())

# -----------------------------------------------------------------------------
# --- CAN Message Handler Dispatch Table                                      ---
# -----------------------------------------------------------------------------

# Message handler dispatch table - maps CAN message IDs to handler functions
# Note: Some handlers require last_received_times parameter, handled in process_can_messages
async def process_speeds_answer(msg, data, last_received_times):
    """The backup display's copy of the speeds (0x466, 0x467), sent when the EFIS asked: kept for share_speeds()."""
    data._speeds_answers.append((msg.arbitration_id, bytes(msg.data)))
    return True


async def process_times_frame(msg, data, last_received_times):
    """Another display's engine hours, oil change and flight time (0x4A0 to 0x4A7, engine_times.py)."""
    if msg.arbitration_id != data._engine.times.can_id:
        data._engine.times.heard(bytes(msg.data), int((time.monotonic() - data._started) * 1000))
    return True


async def process_live_frame(msg, data, last_received_times):
    """Another display's pitch offset and bugs (0x498 to 0x49F, live_values.py); service_live() uses them."""
    if msg.arbitration_id != data._live.can_id:
        data._live_taken |= data._live.heard(bytes(msg.data), data.ms())
    return True


def alarm_names(channels):
    """The alarms of alarm_ack.py's bits, for the log"""
    return ", ".join(name if i is None else f"{name} {i + 1}" for bit, (name, i) in enumerate(alarm_ack.CHANNELS) if channels & (1 << bit))


async def process_ack_frame(msg, data, last_received_times):
    """The engine alarms were acknowledged on another display (0x4A8 to 0x4AF, alarm_ack.py)."""
    if msg.arbitration_id != data._ack.can_id:
        flashing = data._engine._alarms(flashing=True)
        channels = data._engine.acknowledge(alarm_ack.heard(bytes(msg.data))) & flashing
        if channels:                # (it is said twice)
            print(f"Engine alarms acknowledged on another display: {alarm_names(channels)}", flush=True)
    return True


async def process_settings_frame(msg, data, last_received_times):
    """The settings the displays share (0x480 to 0x497, settings_share.py): kept for share_speeds()."""
    data._settings_frames.append((msg.arbitration_id, bytes(msg.data)))
    return True


CAN_MESSAGE_HANDLERS = {
    CAN_MSG_ID.ALTITUDE_AIRSPEED_VSI.value: process_altitude_message,
    CAN_MSG_ID.OAT.value: process_oat_message,
    CAN_MSG_ID.STATIC_PRESSURE.value: process_static_pressure_message,
    **{qnh_id: process_qnh_message for qnh_id in range(qnh_state.ID_FIRST, qnh_state.ID_LAST + 1)},
    CAN_MSG_ID.AHRS_ORIENT.value: process_ahrs_orient_message,
    CAN_MSG_ID.AHRS_ACCEL.value: process_ahrs_accel_message,
    CAN_MSG_ID.GPS1.value: process_gps1_message,
    CAN_MSG_ID.GPS2.value: process_gps2_message,
    CAN_MSG_ID.GPS3.value: process_gps3_message,
    CAN_MSG_ID.MAGX.value: process_magx_message,
    CAN_MSG_ID.MAGY.value: process_magy_message,
    CAN_MSG_ID.MAGZ.value: process_magz_message,
    CAN_MSG_ID.TIME_SYNC.value: process_time_sync_message,
    CAN_MSG_ID.IMU_HEARTBEAT.value: process_heartbeat_message,
    CAN_MSG_ID.AIR_HEARTBEAT.value: process_heartbeat_message,
    CAN_MSG_ID.GPS_HEARTBEAT.value: process_heartbeat_message,
    CAN_MSG_ID.BACKUP_HEARTBEAT.value: process_heartbeat_message,
    **{rdac_id: process_rdac_message for rdac_id in engine_data.RDAC_IDS},
    **{answer_id: process_speeds_answer for answer_id in speeds_can.ANSWER_IDS},
    **{times_id: process_times_frame for times_id in range(engine_times.FIRST_ID, engine_times.LAST_ID + 1)},
    **{live_id: process_live_frame for live_id in range(live_values.ID_FIRST, live_values.ID_LAST + 1)},
    **{ack_id: process_ack_frame for ack_id in range(alarm_ack.ID_FIRST, alarm_ack.ID_LAST + 1)},
    **{settings_id: process_settings_frame for settings_id in range(settings_share.FIRST_ID, settings_share.LAST_ID + 1)},
}

# -----------------------------------------------------------------------------
# --- Asynchronous process to get a message from the CAN bus buffer and      ---
# --- process it.                                                           ---
# -----------------------------------------------------------------------------

async def process_can_messages(reader, data, last_received_times):
    """Process the CAN messages when they are received
    
    Args:
        reader: CAN bus AsyncBufferedReader
        data: AvionicsData instance to update with received data
        last_received_times: Dictionary mapping message IDs to last receive timestamp
    """
    while True:  # loop here forever - keep processing messages
        if DEBUG_CAN:
            print("Looking for CAN msg")
        
        try:
            msg = await reader.get_message()
        except Exception as e:
            # Handle errors reading from CAN bus (connection lost, bus error, etc.)
            if DEBUG_CAN:
                print(f"Error reading CAN message: {e}")
            # Wait a bit before retrying to avoid tight error loop
            await asyncio.sleep(0.1)
            continue
        
        if DEBUG_CAN:
            print("got msg")
        
        # Look up handler for this message type. Only the bus's own frames: 11 bit IDs with data (as the round display)
        own = not (msg.is_extended_id or msg.is_remote_frame)
        handler = CAN_MESSAGE_HANDLERS.get(msg.arbitration_id) if own else None
        
        if handler:
            try:
                # All handlers have the same signature: (msg, data, last_received_times)
                success = await handler(msg, data, last_received_times)
                
                # Update last received time for messages that don't update it themselves
                # (AHRS_ORIENT and AHRS_ACCEL update it in their handlers)
                if success and msg.arbitration_id not in [CAN_MSG_ID.AHRS_ORIENT.value, CAN_MSG_ID.AHRS_ACCEL.value]:
                    last_received_times[msg.arbitration_id] = time.monotonic()
            except Exception as e:
                if DEBUG_CAN:
                    print(f"Error processing CAN message 0x{msg.arbitration_id:02X}: {e}")
        else:
            if DEBUG_CAN:
                print(f"Unknown CAN message ID: 0x{msg.arbitration_id:02X}")
        
        await asyncio.sleep(0)  # let another process run
    
def to_magnetic(true_degrees, declination):
    """Convert true degrees to magnetic: magnetic = true - declination (declination East positive).
    None if either is unknown."""
    if true_degrees is None or declination is None:
        return None
    return round((true_degrees - declination) % 360, 1)


def apply_markers_to_valid(data, valid):
    """A field that carries the invalid-data marker makes its instrument invalid, whatever the heartbeat's
    sensor bits say."""
    for field in data._markers:
        valid[MARKER_INSTRUMENT[field]] = False


def update_status(data, last_received_times, now):
    """Judge the module heartbeats and data freshness and store the result in `data`.

    Fills data.modules, data.valid, data.data_lost, data.heading_status and data.system_state
    with facts only; the web page decides how to show them. Attitude and acceleration are
    cleared (None) when invalid, as the old timeout monitor did. Other values are cleared only
    when NULL_INVALID_VALUES is True.
    """
    count_clock(data, now)
    snapshot = data._status.evaluate(now, last_received_times)
    valid = snapshot["valid"]

    apply_markers_to_valid(data, valid)
    if not valid["heading"]:
        snapshot["heading"] = dict(snapshot["heading"], valid=False, suspect=False, gyro_seconds=None)

    data.modules = snapshot["modules"]
    data.valid = valid
    data.data_lost = snapshot["data_lost"]
    data.heading_status = snapshot["heading"]
    data.system_state = snapshot["system_state"]
    data._modules_ok_mask = snapshot["modules_ok_mask"]     # for the EFIS heartbeat, not sent to the page

    if not valid["attitude"]:
        data.pitch = None
        data.roll = None
    if not valid["heading"]:
        data.yaw = None
    if not valid["acceleration"]:
        data.accx = None
        data.accy = None
        data.accz = None

    if NULL_INVALID_VALUES:
        if not valid["airspeed"]:
            data.airspeed = None
        if not valid["altitude"]:
            data.altitude = None
        if not valid["vsi"]:
            data.vsi = None
        if not valid["static_pressure"]:
            data.static_pressure = None
        if not valid["differential_pressure"]:
            data.differential_pressure = None
        if not valid["oat"]:
            data.oat = None
        if not valid["turn_rate"]:
            data.turn_rate = None
        if not valid["gps_position"]:
            data.latitude = None
            data.longitude = None
            data.gps_speed = None
            data.gps_altitude = None
            data.true_track = None
            data.mag_track = None
            # the navigation worked out from the position
            data.xtrack = None
            data.cdi_auto_nm = None
            data.dist = None
            data.bearing = None
            data.to_from = None

    # The flight plan courses are worked out in true degrees but the HSI is magnetic, so the desired track and
    # bearing are sent as magnetic once the GPS module has told us the declination (ISSUES.md #15). Until then
    # there is no usable course, so the navigation that goes with it (cross-track, TO/FROM) is held back too.
    # (The leg's course does not depend on the position, but the bearing to the waypoint does.)
    data.dtk = to_magnetic(data._dtk_true, data.gps_declination)
    if NULL_INVALID_VALUES and not valid["gps_position"]:
        data.bearing = None
    else:
        data.bearing = to_magnetic(data._bearing_true, data.gps_declination)
    if data._dtk_true is not None and data.gps_declination is None:
        data.xtrack = None
        data.to_from = None
    return snapshot

def all_lost(data):
    """monitor_status() has stopped with an error: flag all flight and engine data as lost until it works again
    (without it a module that dies would keep its last values, flagged good)."""
    if data.valid is not None:
        data.valid = {name: False for name in data.valid}
    if data.data_lost is not None:
        data.data_lost = {name: True for name in data.data_lost}
    if data.heading_status is not None:
        data.heading_status = dict(data.heading_status, valid=False, suspect=False, gyro_seconds=None)
    data.system_state = 2
    data._modules_ok_mask = 0
    if data.engine is not None:
        data.engine = dict(data.engine, rdac=False, data_fault=True, alert_level=0, fuel_gal=None, fuel_gph=None)


async def monitor_status(data, last_received_times):
    """Evaluate module health and data freshness about every STATUS_UPDATE_PERIOD seconds.

    Replaces the old monitor_timeout(), which only handled the AHRS messages and ran
    without ever sleeping (ISSUES.md #2).

    Args:
        data: AvionicsData instance to update
        last_received_times: Dictionary mapping message IDs to last receive time
            (time.monotonic())
    """
    while True:
        now = time.monotonic()
        update_status(data, last_received_times, now)
        if data.aircraft is not None:
            data._engine.use(data.aircraft)     # the engine limits and sensors
        data.engine = data._engine.evaluate(now, None if data.static_pressure is None else data.static_pressure / 10)    # (hPa)
        await asyncio.sleep(STATUS_UPDATE_PERIOD)

async def send_efis_heartbeat(data, bus, heartbeat):
    """Send the EFIS heartbeat (CAN 0x700) every EFIS_HEARTBEAT_PERIOD seconds and publish the same facts in
    data.efis for the pages. The task stops when the server stops, which is what lets the backup display see
    that the EFIS has gone. A send that fails is counted and reported at most once every
    EFIS_HEARTBEAT_LOG_PERIOD seconds (nothing acknowledging the frame was once logged 18,000 times, ISSUES.md #14).

    Args:
        data: AvionicsData instance (_modules_ok_mask and clients are read, efis is written)
        bus: the python-can bus, or None (the facts are still published)
        heartbeat: efis_heartbeat.EfisHeartbeat
    """
    send_errors = RepeatedErrorReporter("EFIS heartbeat", EFIS_HEARTBEAT_LOG_PERIOD)
    while True:
        now = time.monotonic()
        controllers = (data.clients or {}).get("controller", 0)
        can_id, payload, facts = heartbeat.frame(data._modules_ok_mask, controllers, now)
        data.efis = facts
        if bus is not None:
            try:
                bus.send(can.Message(arbitration_id=can_id, data=payload, is_extended_id=False),
                         timeout=EFIS_HEARTBEAT_SEND_TIMEOUT)
            except (can.CanError, OSError) as error:
                send_errors.report(error, now)
        await asyncio.sleep(EFIS_HEARTBEAT_PERIOD)


def navigation_frames(data):
    """The active waypoint as nav_can.py's frames, or None: no plan, no position or no declination."""
    if not (data.valid or {}).get("gps_position"):
        return None
    scale = data.controller_state.get('cdi_scale', 'auto')      # the pilot's, or the automatic one, as the page
    if scale == 'auto':
        scale = data.cdi_auto_nm or 5.0
    return nav_can.frames(data.wpt_id, data.dist, to_magnetic(data._dtk_true, data.gps_declination),
                          to_magnetic(data._bearing_true, data.gps_declination), data.xtrack, scale, data.to_from)


async def send_navigation(data, bus):
    """Send the active waypoint to the round displays (nav_can.py)."""
    sender = nav_can.NavSender()
    send_errors = RepeatedErrorReporter("Waypoint send", EFIS_HEARTBEAT_LOG_PERIOD)
    while True:
        now = time.monotonic()
        for can_id, payload in sender.due(now, navigation_frames(data)):
            if bus is not None:
                try:
                    bus.send(can.Message(arbitration_id=can_id, data=payload, is_extended_id=False),
                             timeout=EFIS_HEARTBEAT_SEND_TIMEOUT)
                except (can.CanError, OSError) as error:
                    send_errors.report(error, now)
        await asyncio.sleep(NAV_SERVICE_PERIOD)


async def monitor_qnh(web_socket_response):
    """Every QNH_SERVICE_PERIOD seconds send the QNH if one is due (the keep-alive after silence, or a change waiting
    for the 20 ms guard) and publish qnh_set and qnh_mismatch for the pages. The same for the pitch offset and the bugs, and
    for an alarm acknowledged here."""
    while True:
        web_socket_response.service_qnh()
        web_socket_response.service_live()
        web_socket_response.service_ack()
        await asyncio.sleep(QNH_SERVICE_PERIOD)


async def restart_browser():
    """Stop the Pi's own browser, by its command line. That line is also its session's, so all of it goes and systemd
    starts it again (piefis-labwc.service: Restart=on-failure)."""
    process = await asyncio.create_subprocess_exec("pkill", "-KILL", "-f", "--", KIOSK_BROWSER)
    return await process.wait() == 0


async def monitor_page(web_socket_response):
    """Restart the Pi's own browser when its page has stopped drawing: a picture that stands still looks right. (The
    round display's watchdog does the same.) A page on another computer never counts: its messages are not read."""
    while True:
        await asyncio.sleep(PAGE_WATCH_PERIOD)
        if web_socket_response.page_watch.check(time.monotonic()):
            found = await restart_browser()
            print(f"The page has not drawn for {PAGE_SILENT_S} s: " +
                  ("restarting the browser" if found else "no browser found to restart"), flush=True)


async def monitor_orientation(data, orientation):
    """Apply the saved screen orientation at start, then every ORIENTATION_UPDATE_PERIOD seconds end a trial
    that ran out of time and publish the orientation facts for the pages (display_orientation.py)."""
    await orientation.start()
    while True:
        await orientation.tick()
        data.display = orientation.facts()
        await asyncio.sleep(ORIENTATION_UPDATE_PERIOD)


async def monitor_aircraft_settings(data, settings):
    """Publish the aircraft settings (airspeed limits) for the pages, reloading the file when it changes, so an
    edit over SSH shows within a few seconds (aircraft_settings.py)."""
    while True:
        settings.reload_if_changed()
        data.aircraft = settings.settings
        await asyncio.sleep(AIRCRAFT_SETTINGS_PERIOD)

async def share_speeds(data, bus, settings, web_socket_response=None):
    """Share the aircraft speeds and engine settings on CAN (speeds_can.py, PLAN.md item 28): keep them the same as the round display's,
    whichever they are changed on (SpeedsShare), and send them to the backup display the older way (SpeedsSharer), whose
    copy is taken for a group that is not in the file. A send that fails is counted and reported at most once every
    SPEEDS_LOG_PERIOD seconds."""
    sharer = speeds_can.SpeedsSharer()
    send_errors = RepeatedErrorReporter("Speeds send", SPEEDS_LOG_PERIOD)

    def send(can_id, payload):
        if bus is None:
            return
        try:
            bus.send(can.Message(arbitration_id=can_id, data=payload, is_extended_id=False),
                     timeout=EFIS_HEARTBEAT_SEND_TIMEOUT)
        except (can.CanError, OSError) as error:
            send_errors.report(error, time.monotonic())

    share = speeds_can.SpeedsShare(settings, send, {group: aircraft_settings.GROUPS[group][1] for group in speeds_can.GROUP_NUMBER})
    if web_socket_response is not None:
        web_socket_response.speeds_share = share
    times = data._engine.times
    if not data._times_read:        # (not when this task is started again: they have been counted on since)
        kept = engine_times.read()
        if kept is not None and not times.load(*kept):
            print(f"Engine hours not used, the file is wrong: {kept}", flush=True)
        print(f"Engine hours {times.hours:.1f}", flush=True)
        data._times_read = True
    while True:
        now = time.monotonic()
        payload = times.due(int((now - data._started) * 1000))
        if payload is not None:
            send(times.can_id, payload)
        if times.save:
            times.save = False
            try:
                await asyncio.to_thread(engine_times.write, times.kept())
            except OSError as error:
                print(f"Engine hours not saved: {error}", flush=True)
        while data._speeds_answers:
            answer = speeds_can.parse_answer(*data._speeds_answers.popleft())
            if answer is not None and settings.adopt(*answer):
                share.adopt(answer[0])
        if not settings.lock.locked():      # (a save is running in a thread: next time)
            while data._settings_frames:
                share.heard(*data._settings_frames.popleft(), now)
            share.service(now)
            data.aircraft = settings.settings
            data.aircraft_sharing = share.facts(now)
            if share.save_due(now):
                ok, reason = await asyncio.to_thread(settings.save)
                if not ok:
                    print(f"Aircraft settings from the bus not saved: {reason}", flush=True)
        if bus is not None:
            for can_id, payload in sharer.frames(settings.settings, settings.saved_groups, now):
                send(can_id, payload)
        await asyncio.sleep(SPEEDS_SERVICE_PERIOD)

# -----------------------------------------------------------------------------
# --- Send regular updates to the client using json                         ---
# -----------------------------------------------------------------------------
async def send_json(web_socket_response, data):
    """
    Coroutine to send the data object as json to the web socket handler.
    
    Continuously sends avionics data to connected websocket clients at a
    rate-limited interval. The send rate is controlled by JSON_UPDATE_RATE
    constant (default: 0.05 seconds = 20Hz).
    
    Args:
        web_socket_response (MyWebSocketResponse): The websocket response handler
            that contains the websocket connection
        data (AvionicsData): The avionics data object containing all sensor
            and flight data to be sent to clients
    
    Note:
        This function runs indefinitely until the program is stopped.
        It only sends data when a websocket connection exists and is not closed.
        The send rate is limited to prevent flooding the websocket connection.
    """

    while True: # Loop here forever
        clients = web_socket_response.clients
        if DEBUG:
            print("Json Loop")
            print(f"Display clients: {len(clients)}")
        # Send json data only when at least one WebSocket is open
        if clients:
            if DEBUG_JSON:
                print("Send Json")
                print("Json Send qnh = ",data.can_qnh)
                print("Json Alt = ", data.altitude)
            # A marker nulls its value the moment the frame arrives, but the validity is only re-evaluated every
            # STATUS_UPDATE_PERIOD: apply the markers again here so a page never gets a null value that is
            # still flagged valid (ISSUES.md #17).
            if data.valid is not None:
                apply_markers_to_valid(data, data.valid)
            d = {k: v for k, v in data.__dict__.items() if not k.startswith('_')}
            for knob in (UPPER_KNOB, LOWER_KNOB):         # null: not known, the page forgets the push
                if d[knob.pressed] and time.monotonic() - data._button_read[knob.pressed] >= KNOB_BUTTON_STALE_S:
                    d[knob.pressed] = None
            text = json.dumps(d)
            # Every client gets the same message. Each client's send is its own task with its own
            # timeout, and a client whose last send has not finished is skipped this time, so a
            # slow client can never hold up the Pi's own display (it is dropped after the timeout).
            for ws in clients:
                task = web_socket_response._send_tasks.get(ws)
                if task is not None and not task.done():
                    continue
                task = asyncio.create_task(send_to_client(web_socket_response, ws, text))
                web_socket_response._send_tasks[ws] = task
                task.add_done_callback(
                    lambda t, ws=ws: web_socket_response._send_tasks.pop(ws, None)
                    if web_socket_response._send_tasks.get(ws) is t else None)
        # Rate limit: wait before next send to prevent flooding the websocket
        await asyncio.sleep(JSON_UPDATE_RATE)


async def send_to_client(web_socket_response, web_socket, text):
    """Send one message to one client. A client that fails or cannot take the message within
    CLIENT_SEND_TIMEOUT is closed and forgotten; its page reconnects by itself."""
    try:
        await asyncio.wait_for(web_socket.send_str(text), CLIENT_SEND_TIMEOUT)
    except (asyncio.TimeoutError, ConnectionResetError, ConnectionAbortedError,
            aiohttp.ClientError, RuntimeError) as e:
        info = web_socket_response._clients.get(web_socket)
        if info is not None:        # (a client that already disconnected on its own is not news)
            print(f"Display {info['role']} from {info['remote']} dropped: {type(e).__name__}", flush=True)
        try:
            await web_socket.close()
        except Exception:    # already gone
            pass


# -----------------------------------------------------------------------------
# --- Monitor flight plan directory for new/changed .fpl files              ---
# -----------------------------------------------------------------------------
def clear_navigation(data):
    """No flight plan (the file was removed, or the newest one does not load): the plan and everything worked out
    from it go, so the HSI does not keep the last course, waypoint and CDI as if the plan were still flown."""
    data._flight_plan = None
    data.route_waypoints = None
    data.active_leg = None
    data.direct_to_active = False
    data._dtk_true = data._bearing_true = None
    data.dtk = data.bearing = data.xtrack = data.cdi_auto_nm = None
    data.dist = data.to_from = data.wpt_id = data.route_name = None


async def monitor_flight_plan(data):
    """Monitor ~/flightplans for new/changed .fpl files and load the newest. The active leg is kept over a restart."""
    fp = FlightPlan()
    kept = flightplan.read_leg()
    last_loaded_file = None     # the file tried last, loaded or not
    last_mtime = 0

    while True:
        try:
            if FLIGHTPLAN_DIR.exists():
                fpl_files = sorted(
                    FLIGHTPLAN_DIR.glob('*.fpl'),
                    key=lambda f: f.stat().st_mtime,
                    reverse=True
                )
                if fpl_files:
                    newest = fpl_files[0]
                    mtime = newest.stat().st_mtime
                    if newest != last_loaded_file or mtime != last_mtime:
                        # (a file that does not load is remembered as well, so it is not tried and logged again
                        # every few seconds: only when it changes)
                        last_loaded_file = newest
                        last_mtime = mtime
                        if fp.load(newest):
                            if flightplan.restore_leg(fp, mtime, kept):
                                print(f"Going on to {fp.active_waypoint_id} (leg {fp.active_leg}), as before the restart", flush=True)
                            data._flight_plan = fp
                            data.route_waypoints = [
                                {'id': w['id'], 'type': w['type']}
                                for w in fp.waypoints
                            ]
                            data.active_leg = fp.active_leg
                            data.direct_to_active = fp.direct_to_active
                        else:
                            clear_navigation(data)
                else:
                    if last_loaded_file is not None:
                        print("No flight plan files found")
                        clear_navigation(data)
                        last_loaded_file = None
                if data._flight_plan is not None:
                    latest = flightplan.leg_to_keep(fp, last_mtime, data.dist, data.gps_speed)
                    if latest != kept:
                        kept = latest
                        await asyncio.to_thread(flightplan.write_leg, kept)
        except Exception as e:
            print(f"Error checking flight plans: {e}")

        await asyncio.sleep(FLIGHTPLAN_POLL_INTERVAL)


def read_input(encoder, button, data, knob):
    """
    Read the rotary encoder position and button status and store them in the
    data object.

    Runs forever in its own thread, one per knob (start_knob_thread), not on the asyncio loop: the knob's I2C
    reads block, and when the knob stops answering each read can hang for about a second. On the
    loop that froze CAN, the status checks and the page (2026-11-15); here it only stops the knob.
    The values it stores (the attributes named in knob) are single attribute writes, which the loop
    reads when it builds the next message.

    Keyword arguments:
    encoder -- an adafruit rotaryio object
    button -- an adafruit digitalio object
    data -- an object in which the data can be stored
    knob -- UPPER_KNOB or LOWER_KNOB: its name in the log and the attributes of data to store in
    """
    last_encoder_position = None
    consecutive_rejects = 0
    error_count = 0
    press_started = None        # monotonic time the button was pressed, None while released
    hold_logged = False         # "still held" logged for this press
    failures = 0                # failed or slow reads in a row
    reported = False            # "knob not answering" logged for this run of failures
    while True:
        read_started = time.monotonic()
        try:
            new_encoder_position = -encoder.position
            if abs(new_encoder_position) >= ENCODER_MAX_PLAUSIBLE:
                # Corrupted I2C read (sign-bit glitch lands near +/-2^31).
                # Discard without touching the baseline.
                pass
            elif (last_encoder_position is None or
                  abs(new_encoder_position - last_encoder_position) < ENCODER_THRESHOLD):
                setattr(data, knob.position, new_encoder_position)
                last_encoder_position = new_encoder_position
                consecutive_rejects = 0
            else:
                # Plausible value but far from the baseline. One or two of
                # these are glitches; a steady stream means the baseline
                # itself is bad (poisoned by a corrupt read), so re-baseline.
                consecutive_rejects += 1
                if consecutive_rejects >= ENCODER_REBASELINE_COUNT:
                    print(f"{knob.name} re-baselined: {last_encoder_position} -> {new_encoder_position}", flush=True)
                    setattr(data, knob.position, new_encoder_position)
                    last_encoder_position = new_encoder_position
                    consecutive_rejects = 0
            pressed = not button.value
            data._button_read[knob.pressed] = time.monotonic()
            setattr(data, knob.pressed, pressed)
            setattr(data, knob.ok, True)    # a slow read is still good: the other knob may be holding the bus
            error_count = 0  # Reset error count on successful read
            read_time = time.monotonic() - read_started
            if read_time > KNOB_SLOW_READ_S:
                failures += 1
                if failures >= KNOB_FAILS_TO_REPORT and not reported:
                    print(f"{knob.name} not answering: {failures} slow reads in a row (last {read_time:.2f} s)", flush=True)
                    reported = True
            else:
                if reported:
                    print(f"{knob.name} answering again after {failures} failed or slow reads", flush=True)
                failures, reported = 0, False
            # Log long presses (to find what turns the brightness to full when nobody is at the knob: a 6 s hold
            # on the page does that). Short presses are not logged.
            now = time.monotonic()
            if pressed and press_started is None:
                press_started, hold_logged = now, False
            elif pressed and not hold_logged and now - press_started >= KNOB_HOLD_LOG_S:
                print(f"{knob.name}: button held {KNOB_HOLD_LOG_S:.0f} s (the page sets full brightness)", flush=True)
                hold_logged = True
            elif not pressed and press_started is not None:
                held = now - press_started
                if held >= KNOB_PRESS_LOG_S:
                    print(f"{knob.name}: button pressed for {held:.1f} s", flush=True)
                press_started = None
        except Exception as e:
            error_count += 1
            failures += 1
            if DEBUG and error_count % 100 == 0:  # Only print every 100 errors to avoid spam
                print(f"Error reading {knob.name}: {e}")
            if failures >= KNOB_FAILS_TO_REPORT and not reported:
                print(f"{knob.name} not answering: {failures} failed reads in a row, last: {e}", flush=True)
                reported = True
            if error_count >= KNOB_FAILS_TO_REPORT:
                setattr(data, knob.ok, False)
            # Keep the last known good values
            time.sleep(KNOB_DEAD_RETRY_INTERVAL if error_count >= KNOB_FAILS_TO_REPORT else KNOB_RETRY_INTERVAL)
            continue
        time.sleep(KNOB_RETRY_INTERVAL if failures else ENCODER_POLL_INTERVAL)


def start_knob_thread(encoder, button, data, knob):
    """Start read_input in a daemon thread (it ends with the process)."""
    thread = threading.Thread(target=read_input, args=(encoder, button, data, knob), name=knob.name, daemon=True)
    thread.start()
    return thread


def open_seesaw(knob):
    """
    Open the knob's seesaw board (a SAMD09) and return it. Raises the last error if it does not answer properly.

    The library resets the board by default. That is not a chip reset: the board's firmware stops its own tasks and
    starts them again, and one that did not come back answered 0xFF and then held both I2C wires low until its power
    was cut (2026-12-24). It starts fresh at power-up anyway, so it is only reset if it does not answer without.
    More in Electronics/Rotary_Encoder/ENCODER_NOTES.md.
    """
    error = None
    started = time.monotonic()
    for reset in (False, True):
        for attempt in range(KNOB_CONNECT_TRIES):
            if error is not None and time.monotonic() - started > KNOB_CONNECT_LIMIT_S:
                raise error
            try:
                return seesaw.Seesaw(I2C(ENCODER_I2C_BUS), knob.address, reset=reset and attempt == 0)
            except ValueError:
                raise               # nothing at this address: a reset can not reach it either
            except (OSError, RuntimeError) as e:    # RuntimeError: a wrong hardware ID
                error = e
                time.sleep(KNOB_CONNECT_INTERVAL)
        if not reset:
            print(f"{knob.name}: no good answer in {KNOB_CONNECT_TRIES} tries ({error}), resetting it", flush=True)
    raise error


def connect_to_rotary_encoder(knob):
    """
    Use Seesaw to connect to an adafruit rotary encoder and return the encoder
    and the button. Returns (None, None) if the encoder is not connected.
    
    Args:
        knob (Knob): UPPER_KNOB or LOWER_KNOB
        
    Returns:
        tuple: (encoder, button) or (None, None) if connection fails
    """
    # create seesaw connection to I2C
    #my_seesaw = seesaw.Seesaw(board.I2C(), addr)
    addr = knob.address
    print(f"connect_to_rotary_encoder(): {knob.name} bus={ENCODER_I2C_BUS} addr=0x{addr:02X}")
    try:
        my_seesaw = open_seesaw(knob)

        seesaw_product = (my_seesaw.get_version() >> 16) & 0xFFFF
        if DEBUG:
            print("Found product {}".format(seesaw_product))
        if seesaw_product != SEESAW_EXPECTED_PRODUCT_ID:
            print(f"Wrong firmware loaded?  Expected {SEESAW_EXPECTED_PRODUCT_ID}")

        my_seesaw.pin_mode(ENCODER_BUTTON_PIN, my_seesaw.INPUT_PULLUP)
        button = digitalio.DigitalIO(my_seesaw, 24)
        encoder = rotaryio.IncrementalEncoder(my_seesaw)

        return(encoder, button)
    except (OSError, ValueError, RuntimeError) as e:
        print(f"Warning: Could not connect to the {knob.name} at 0x{addr:02X}: {e}")
        print(f"Continuing without the {knob.name}.")
        return (None, None)

# -----------------------------------------------------------------------------
# --- Cleanup handlers for graceful shutdown                                 ---
# -----------------------------------------------------------------------------

# Global variables to hold CAN bus resources for cleanup
_can_bus = None
_can_notifier = None

def cleanup_can_resources():
    """Clean up CAN bus resources (notifier and bus)"""
    global _can_bus, _can_notifier
    
    notifier = _can_notifier
    bus = _can_bus
    
    # Clear globals first to prevent double cleanup
    _can_notifier = None
    _can_bus = None
    
    if notifier is not None:
        try:
            notifier.stop()
            if DEBUG_CAN:
                print("CAN notifier stopped")
        except Exception as e:
            if DEBUG_CAN:
                print(f"Error stopping CAN notifier: {e}")
    
    if bus is not None:
        try:
            bus.shutdown()
            if DEBUG_CAN:
                print("CAN bus closed")
        except Exception as e:
            if DEBUG_CAN:
                print(f"Error closing CAN bus: {e}")

# Global variable to store running tasks for cancellation
_running_tasks = None

# -----------------------------------------------------------------------------
# --- Main Loop - Called from the end of this file                          ---
# -----------------------------------------------------------------------------

async def keep_running(label, start, stopped=None):
    """Run a task that is to run for ever: one that stops with an error is logged, with the place, and started again.

    Args:
        label: its name in the log
        start: function that returns its coroutine
        stopped: optional function called when it stops, before it is started again
    """
    errors = {}         # the place and kind of an error -> its reporter: each is logged when it is new
    while True:
        try:
            await start()
            return
        except Exception as error:
            if stopped is not None:
                stopped()
            place = traceback.extract_tb(error.__traceback__)[-1]
            where = f"{type(error).__name__} at {os.path.basename(place.filename)}:{place.lineno} ({place.name})"
            if where not in errors:
                errors[where] = RepeatedErrorReporter(f"Task {label} stopped", TASK_LOG_PERIOD, "time(s)")
            errors[where].report(f"{where}: {error}", time.monotonic())
        await asyncio.sleep(TASK_RESTART_DELAY)


async def main():
    """
    The main function for the program declared as a coroutine so that it can
    be run asynchronously.
    """
    global _running_tasks
    
    # Set up async signal handlers for graceful shutdown
    loop = asyncio.get_event_loop()
    
    def shutdown_handler():
        """Async signal handler for graceful shutdown"""
        if DEBUG:
            print("Shutdown requested, cancelling tasks...")
        # Cancel all running tasks (they should be Task objects now)
        if _running_tasks is not None:
            for task in _running_tasks:
                # Check if it's a Task object (has .done() method)
                if hasattr(task, 'done') and not task.done():
                    task.cancel()
                    if DEBUG:
                        print(f"Cancelled task: {task.get_name()}")
        # Cleanup CAN resources
        cleanup_can_resources()
    
    # Register async signal handlers (works better with asyncio)
    try:
        loop.add_signal_handler(signal.SIGINT, shutdown_handler)
        loop.add_signal_handler(signal.SIGTERM, shutdown_handler)
    except (NotImplementedError, RuntimeError):
        # Windows or signal handler already registered, fall back to signal.signal
        def sync_handler(signum, frame):
            shutdown_handler()
        signal.signal(signal.SIGINT, sync_handler)
        signal.signal(signal.SIGTERM, sync_handler)
    
    # --- Initialize Variables
    knobs = []      # (encoder, button, knob) for each knob found

    # --- Create the instances of the encoder and button of each knob (one missing does not stop the other)
    if not DEBUG_DISABLE_ENCODER:
        # if DEBUG_DISABLE_ENCODER is False
        for knob in (UPPER_KNOB, LOWER_KNOB):
            (encoder, button) = connect_to_rotary_encoder(knob)
            if encoder is not None and button is not None:
                knobs.append((encoder, button, knob))

    # --- Create an instance of the AvionicsData class to store the data in
    # This object is used to store avionics data and is passed to:
    # - process_can_messages() to update data from CAN bus
    # - monitor_status() to check module heartbeats and stale data
    # - send_json() to send data to websocket clients
    # - read_input() to store encoder/button input (in its own thread)
    # - web_socket_response.data to make data accessible to websocket handler
    avionics_data = AvionicsData()

    # --- Create an instance of the MyWebSocketResponse Class
    # --- This allows us to access the websocket once it is instantiated using
    # --- the ws object of the handler in the send_json coroutine
    web_socket_response = MyWebSocketResponse()

    # --- Create the html and web socket servers and provide the web_socket
    # --- handler. Once the servers are started they will call
    # --- the MyWebSocketResponse.handler when ever a request comes in
    await create_servers(web_socket_response.handler, web_socket_response.get_display_settings)

    # -------------------------------------------------------------------------
    # --- create can bus interface
    # -------------------------------------------------------------------------

    reader = None
    bus = None
    if not DEBUG_DISABLE_CAN:
        bus = can.Bus(interface='socketcan', channel=CAN_CHANNEL, bitrate=CAN_BITRATE)
        # Store bus globally for cleanup handler
        global _can_bus, _can_notifier
        _can_bus = bus
        
        # create a buffered reader
        reader = can.AsyncBufferedReader()
        # create a listener on the can bus
        listeners = [reader]
        # get the event loop
        loop = asyncio.get_event_loop()
        # create a notifier to let us know when messages arrive
        # Store notifier globally for cleanup handler
        _can_notifier = can.Notifier(bus=bus, listeners=listeners, timeout=CAN_TIMEOUT,
                                     loop=loop)

        # --- update the web socket response handler so that it can communicate
        # --- with the CAN bus and see the avionics data

        web_socket_response.can_bus = bus
    
    web_socket_response.data = avionics_data

    # Screen orientation (portrait / landscape): the saved setting and the Menu's trial with a timed revert
    orientation = display_orientation.DisplayOrientation(display_orientation.run_wlr_randr)
    web_socket_response.orientation = orientation

    # Aircraft settings (airspeed limits) from aircraft_settings.json, or the defaults
    settings = aircraft_settings.AircraftSettings(log=lambda text: print(text, flush=True))
    web_socket_response.aircraft_settings = settings
    attitude = settings.settings["attitude"]
    avionics_data._live.load(round(attitude["pitch_offset"] * 10), attitude["change"])

    # The Pi page's display settings (Menu and Maintenance rows, CDI scale) from display_settings.json, or the
    # defaults; the CDI scale goes into controller_state so a reloaded page and the viewers start with it
    web_socket_response.display_settings = display_settings.DisplaySettings(log=lambda text: print(text, flush=True))
    avionics_data.controller_state = {'cdi_scale': web_socket_response.display_settings.settings['cdi_scale']}

    # -------------------------------------------------------------------------
    # --- create a dictionary to keep track of when CAN messages are
    # --- received. 
    # -------------------------------------------------------------------------

    last_received_times = {}

    # -------------------------------------------------------------------------

    # We should now be able to use the reader to get messages
    # Build the list of coroutines to run based on what's enabled: each is started again if it stops with an error
    heartbeat = efis_heartbeat.EfisHeartbeat(VERSION, time.monotonic())
    coroutines = [
        keep_running("status", lambda: monitor_status(avionics_data, last_received_times), lambda: all_lost(avionics_data)),
        keep_running("page data", lambda: send_json(web_socket_response, avionics_data)),
        keep_running("flight plan", lambda: monitor_flight_plan(avionics_data)),
        keep_running("orientation", lambda: monitor_orientation(avionics_data, orientation)),
        keep_running("aircraft settings", lambda: monitor_aircraft_settings(avionics_data, settings)),
        keep_running("shared settings", lambda: share_speeds(avionics_data, bus, settings, web_socket_response)),
        keep_running("QNH", lambda: monitor_qnh(web_socket_response)),
        keep_running("heartbeat", lambda: send_efis_heartbeat(avionics_data, bus, heartbeat)),
        keep_running("waypoint", lambda: send_navigation(avionics_data, bus)),
        keep_running("page watch", lambda: monitor_page(web_socket_response)),
    ]
    
    if not DEBUG_DISABLE_CAN and reader is not None:
        coroutines.append(keep_running("CAN", lambda: process_can_messages(reader, avionics_data, last_received_times)))
    
    # The knobs that were found: each has its own thread, not a coroutine (a stuck knob must not hold up the loop
    # or the other knob's reading)
    for (encoder, button, knob) in knobs:
        start_knob_thread(encoder, button, avionics_data, knob)
   
    # Create Task objects from coroutines so they can be cancelled
    tasks = [asyncio.create_task(coro) for coro in coroutines]
    
    # Store tasks globally so signal handler can cancel them
    global _running_tasks
    _running_tasks = tasks
    
    # Run all tasks concurrently - this will run indefinitely
    # Use try/finally to ensure cleanup happens even if tasks are cancelled
    try:
        await asyncio.gather(*tasks, return_exceptions=True)
    except (KeyboardInterrupt, asyncio.CancelledError):
        if DEBUG:
            print("Tasks cancelled, cleaning up...")
    finally:
        # Cancel any remaining tasks
        for task in tasks:
            if not task.done():
                task.cancel()
        # Wait for tasks to finish cancelling
        if tasks:
            await asyncio.gather(*tasks, return_exceptions=True)
        # Clean up CAN bus resources on shutdown
        cleanup_can_resources()
        _running_tasks = None

# -----------------------------------------------------------------------------
# --- This Python Script starts here.                                       ---
# --- main() is call using asyncio                                          ---
# -----------------------------------------------------------------------------

if __name__ == "__main__":

    asyncio.run(main())