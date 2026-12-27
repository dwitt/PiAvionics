"""Flight plan parser and navigation computer for Garmin FPL format."""

import os
import json
import math
import xml.etree.ElementTree as ET
from pathlib import Path

VERSION = "1.0.3"

# Earth radius in nautical miles (WGS84 mean radius)
EARTH_RADIUS_NM = 3440.065

# Garmin FPL XML namespace
FPL_NS = '{http://www8.garmin.com/xmlschemas/FlightPlan/v1}'

# Auto-sequence threshold — advance waypoint when FROM and closer than this
SEQUENCE_DISTANCE_NM = 2.0

# GPS lat/lon from CAN bus are integers scaled by 10^6
GPS_SCALE = 1_000_000

# Automatic VFR CDI scale (full-scale deflection, NM), as the G3X Touch with its internal GPS (Pilot's Guide
# 190-02472-00 Rev. B, CDI Scale Selection): 1.25 within 30 NM of any airport in the route, otherwise 5.00. Its
# 0.25 (approach legs) is left to the pilot: David's choice, our routes have no approaches.
CDI_SCALE_ENROUTE_NM = 5.0
CDI_SCALE_TERMINAL_NM = 1.25
CDI_TERMINAL_RANGE_NM = 30.0


# =============================================================================
# Navigation math — all great-circle on WGS84 sphere
# =============================================================================

def _to_rad(deg):
    return deg * math.pi / 180.0

def _to_deg(rad):
    return rad * 180.0 / math.pi

def haversine_distance(lat1, lon1, lat2, lon2):
    """Great-circle distance in NM between two points (decimal degrees)."""
    lat1, lon1, lat2, lon2 = map(_to_rad, (lat1, lon1, lat2, lon2))
    dlat = lat2 - lat1
    dlon = lon2 - lon1
    a = math.sin(dlat / 2) ** 2 + math.cos(lat1) * math.cos(lat2) * math.sin(dlon / 2) ** 2
    return 2 * EARTH_RADIUS_NM * math.asin(math.sqrt(a))

def initial_bearing(lat1, lon1, lat2, lon2):
    """Initial great-circle bearing from point 1 to point 2 (degrees 0-360)."""
    lat1, lon1, lat2, lon2 = map(_to_rad, (lat1, lon1, lat2, lon2))
    dlon = lon2 - lon1
    x = math.sin(dlon) * math.cos(lat2)
    y = math.cos(lat1) * math.sin(lat2) - math.sin(lat1) * math.cos(lat2) * math.cos(dlon)
    brg = _to_deg(math.atan2(x, y))
    return brg % 360

def cross_track_distance(lat, lon, lat1, lon1, lat2, lon2):
    """Cross-track distance in NM from current position to the great-circle
    path defined by (lat1,lon1) -> (lat2,lon2).

    Positive = right of course, negative = left of course.
    """
    d13 = haversine_distance(lat1, lon1, lat, lon) / EARTH_RADIUS_NM  # angular distance
    brg13 = _to_rad(initial_bearing(lat1, lon1, lat, lon))
    brg12 = _to_rad(initial_bearing(lat1, lon1, lat2, lon2))
    xt = math.asin(math.sin(d13) * math.sin(brg13 - brg12))
    return xt * EARTH_RADIUS_NM


# =============================================================================
# Flight Plan class
# =============================================================================

class FlightPlan:
    """Parses Garmin FPL files and manages active route/waypoint state."""

    def __init__(self):
        self.route_name = None
        self.waypoints = []       # ordered route waypoints: [{id, type, lat, lon, alt}, ...]
        self.active_leg = 0       # index of active waypoint (target)
        self.direct_to_origin = None  # {'lat': float, 'lon': float} — GPS position at D→ activation
        self._filepath = None

    def load(self, filepath):
        """Load a Garmin FPL file. Handles UTF-8 and UTF-16 encoding."""
        filepath = Path(filepath)
        if not filepath.exists():
            print(f"Flight plan not found: {filepath}")
            return False

        # Read raw bytes to detect encoding
        raw = filepath.read_bytes()

        # UTF-16 BOM detection
        if raw[:2] in (b'\xff\xfe', b'\xfe\xff'):
            text = raw.decode('utf-16')
        else:
            text = raw.decode('utf-8')

        try:
            root = ET.fromstring(text)
        except ET.ParseError as e:
            print(f"Error parsing flight plan XML: {e}")
            return False

        # Build waypoint lookup from waypoint-table
        wpt_lookup = {}
        for wpt in root.findall(f'{FPL_NS}waypoint-table/{FPL_NS}waypoint'):
            wpt_id = wpt.findtext(f'{FPL_NS}identifier', '')
            wpt_type = wpt.findtext(f'{FPL_NS}type', '')
            lat_text = wpt.findtext(f'{FPL_NS}lat', '')
            lon_text = wpt.findtext(f'{FPL_NS}lon', '')
            alt_text = wpt.findtext(f'{FPL_NS}altitude-ft', '')

            if lat_text and lon_text:
                key = (wpt_id, wpt_type)
                wpt_lookup[key] = {
                    'id': wpt_id,
                    'type': wpt_type,
                    'lat': float(lat_text),
                    'lon': float(lon_text),
                    'alt': int(alt_text) if alt_text else None,
                }

        # Build ordered route from route-point elements
        route_el = root.find(f'{FPL_NS}route')
        if route_el is None:
            print("No route found in flight plan")
            return False

        self.route_name = route_el.findtext(f'{FPL_NS}route-name', 'Unknown')

        self.waypoints = []
        for rp in route_el.findall(f'{FPL_NS}route-point'):
            rp_id = rp.findtext(f'{FPL_NS}waypoint-identifier', '')
            rp_type = rp.findtext(f'{FPL_NS}waypoint-type', '')
            key = (rp_id, rp_type)
            if key in wpt_lookup:
                self.waypoints.append(wpt_lookup[key])
            else:
                print(f"Warning: route waypoint {rp_id} ({rp_type}) not in waypoint table")

        self.active_leg = min(1, len(self.waypoints) - 1)  # start targeting first waypoint after departure
        self.direct_to_origin = None  # a Direct-To belongs to the plan it was made in: a new or changed plan starts on its first leg
        self._filepath = filepath

        print(f"Loaded flight plan: {self.route_name} ({len(self.waypoints)} waypoints)")
        for i, wpt in enumerate(self.waypoints):
            marker = " <-- active" if i == self.active_leg else ""
            print(f"  {i}: {wpt['id']} ({wpt['type']}) "
                  f"{wpt['lat']:.6f}, {wpt['lon']:.6f}{marker}")
        return True

    def load_newest(self, directory):
        """Load the most recently modified .fpl file from a directory."""
        directory = Path(directory)
        if not directory.exists():
            print(f"Flight plans directory not found: {directory}")
            return False

        fpl_files = sorted(directory.glob('*.fpl'), key=lambda f: f.stat().st_mtime, reverse=True)
        if not fpl_files:
            print(f"No .fpl files found in {directory}")
            return False

        print(f"Found {len(fpl_files)} flight plan(s), loading newest: {fpl_files[0].name}")
        return self.load(fpl_files[0])

    @property
    def active_waypoint(self):
        """Return the current target waypoint dict, or None."""
        if 0 <= self.active_leg < len(self.waypoints):
            return self.waypoints[self.active_leg]
        return None

    @property
    def previous_waypoint(self):
        """Return the leg start point. When Direct-To is active, returns the
        captured GPS origin so XTE is computed from the activation point."""
        if self.direct_to_origin is not None:
            return self.direct_to_origin
        idx = self.active_leg - 1
        if 0 <= idx < len(self.waypoints):
            return self.waypoints[idx]
        return None

    @property
    def direct_to_active(self):
        """True when navigating Direct-To (origin captured)."""
        return self.direct_to_origin is not None

    @property
    def active_waypoint_id(self):
        wpt = self.active_waypoint
        return wpt['id'] if wpt else None

    def next_waypoint(self):
        """Advance to the next waypoint. Clears Direct-To. Returns True if advanced."""
        if self.active_leg < len(self.waypoints) - 1:
            self.active_leg += 1
            self.direct_to_origin = None  # revert to leg-by-leg
            print(f"Nav: sequenced to {self.active_waypoint_id} (leg {self.active_leg})")
            return True
        return False

    def prev_waypoint(self):
        """Go back to the previous waypoint. Returns True if changed."""
        if self.active_leg > 1:  # don't go before first leg
            self.active_leg -= 1
            self.direct_to_origin = None
            print(f"Nav: sequenced back to {self.active_waypoint_id} (leg {self.active_leg})")
            return True
        return False

    def activate_direct_to(self, waypoint_index, lat, lon):
        """Activate Direct-To: set target waypoint and capture origin position."""
        if 1 <= waypoint_index < len(self.waypoints):
            self.active_leg = waypoint_index
            self.direct_to_origin = {'lat': lat, 'lon': lon}
            print(f"Direct-To: {self.active_waypoint_id} from {lat:.6f}, {lon:.6f}")
            return True
        return False

    def cancel_direct_to(self):
        """Cancel Direct-To and revert to leg-by-leg navigation."""
        self.direct_to_origin = None
        print(f"Direct-To cancelled, leg mode to {self.active_waypoint_id}")

    def to_dict(self):
        """Return route data as a JSON-serializable dict."""
        return {
            'route_name': self.route_name,
            'active_leg': self.active_leg,
            'waypoints': [
                {'id': w['id'], 'type': w['type']}
                for w in self.waypoints
            ],
        }


# =============================================================================
# The active leg over a restart of the server
# =============================================================================
# A plan starts on its first leg, but not when the server only restarted in flight: the leg (and a Direct-To's start) is
# kept in LEG_FILE for the file it belongs to. Slow and at the last waypoint the flight is over: then it is forgotten.
LEG_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "active_leg.json")
ARRIVED_KT = 30


def leg_to_keep(flight_plan, mtime, distance, speed):
    """What to keep of the plan in use (its file's time is mtime), {} when it has arrived. distance (NM) and speed (kt)
    are None when not known."""
    if (flight_plan.active_leg == len(flight_plan.waypoints) - 1 and distance is not None and speed is not None
            and distance < SEQUENCE_DISTANCE_NM and speed < ARRIVED_KT):
        return {}
    return {"file": Path(flight_plan._filepath).name, "mtime": mtime, "leg": flight_plan.active_leg,
            "direct_to": flight_plan.direct_to_origin}


def restore_leg(flight_plan, mtime, kept):
    """Go on with the kept leg if it is this file's (the same name and time). True if it was."""
    try:
        if (kept["file"], kept["mtime"]) != (Path(flight_plan._filepath).name, mtime):
            return False
        leg, origin = int(kept["leg"]), kept["direct_to"]
        if not 1 <= leg < len(flight_plan.waypoints):
            return False
        origin = None if origin is None else {"lat": float(origin["lat"]), "lon": float(origin["lon"])}
    except (KeyError, TypeError, ValueError):
        return False
    flight_plan.active_leg, flight_plan.direct_to_origin = leg, origin
    return True


def read_leg(path=None):
    try:
        with open(path or LEG_FILE) as f:
            kept = json.load(f)
        return kept if isinstance(kept, dict) else {}
    except (OSError, ValueError):
        return {}


def write_leg(kept, path=None):
    """Written so that a power cut leaves the old file or the new one."""
    path = path or LEG_FILE
    with open(path + ".tmp", "w") as f:
        json.dump(kept, f)
        f.flush()
        os.fsync(f.fileno())
    os.replace(path + ".tmp", path)


# =============================================================================
# Navigation computation
# =============================================================================

def compute_navigation(lat_raw, lon_raw, flight_plan):
    """Compute navigation data from GPS position and active flight plan.

    Args:
        lat_raw: latitude from CAN bus (integer, ×10^6)
        lon_raw: longitude from CAN bus (integer, ×10^6)
        flight_plan: FlightPlan instance with loaded route

    Returns:
        dict with dtk, bearing, xtrack, dist, to_from, wpt_id, route_name, cdi_auto_nm
        or None if computation not possible
    """
    wpt = flight_plan.active_waypoint
    prev = flight_plan.previous_waypoint
    if wpt is None:
        return None

    # Convert CAN integer lat/lon to decimal degrees
    lat = lat_raw / GPS_SCALE
    lon = lon_raw / GPS_SCALE

    # Bearing and distance from current position to active waypoint
    brg = initial_bearing(lat, lon, wpt['lat'], wpt['lon'])
    dist = haversine_distance(lat, lon, wpt['lat'], wpt['lon'])

    # Desired track (course of the leg)
    if prev is not None:
        dtk = initial_bearing(prev['lat'], prev['lon'], wpt['lat'], wpt['lon'])
        xtrack = cross_track_distance(lat, lon, prev['lat'], prev['lon'],
                                       wpt['lat'], wpt['lon'])
    else:
        # No previous waypoint (direct-to) — DTK is bearing to waypoint
        dtk = brg
        xtrack = 0.0

    # TO/FROM: if bearing to waypoint is within 90° of DTK, we're heading TO
    angle_diff = (brg - dtk + 180) % 360 - 180  # normalise to -180..+180
    to_from = 'TO' if abs(angle_diff) < 90 else 'FROM'

    # Auto-sequencing
    if to_from == 'FROM' and dist < SEQUENCE_DISTANCE_NM:
        if flight_plan.next_waypoint():
            # Recompute with new active waypoint
            return compute_navigation(lat_raw, lon_raw, flight_plan)

    return {
        'dtk': round(dtk, 1),
        'bearing': round(brg, 1),
        'xtrack': round(xtrack, 2),
        'dist': round(dist, 1),
        'to_from': to_from,
        'wpt_id': flight_plan.active_waypoint_id,
        'route_name': flight_plan.route_name,
        'cdi_auto_nm': auto_cdi_scale(lat, lon, flight_plan),
    }


def auto_cdi_scale(lat, lon, flight_plan):
    """The automatic CDI full scale (NM) at this position: terminal within CDI_TERMINAL_RANGE_NM of any airport in
    the route, otherwise en route."""
    for w in flight_plan.waypoints:
        if w['type'] == 'AIRPORT' and haversine_distance(lat, lon, w['lat'], w['lon']) <= CDI_TERMINAL_RANGE_NM:
            return CDI_SCALE_TERMINAL_NM
    return CDI_SCALE_ENROUTE_NM


# =============================================================================
# Standalone test
# =============================================================================

if __name__ == '__main__':
    import sys

    if len(sys.argv) < 2:
        print("Usage: python flightplan.py <file.fpl> [lat_deg lon_deg]")
        print("  e.g. python flightplan.py ForeFlight.fpl 43.13 -80.34")
        sys.exit(1)

    fp = FlightPlan()
    if not fp.load(sys.argv[1]):
        sys.exit(1)

    # If lat/lon provided, compute navigation
    if len(sys.argv) >= 4:
        test_lat = float(sys.argv[2])
        test_lon = float(sys.argv[3])
        # Simulate CAN format (×10^6)
        lat_can = int(test_lat * GPS_SCALE)
        lon_can = int(test_lon * GPS_SCALE)

        print(f"\nPosition: {test_lat:.6f}, {test_lon:.6f}")
        nav = compute_navigation(lat_can, lon_can, fp)
        if nav:
            print(f"  Active WPT:  {nav['wpt_id']}")
            print(f"  DTK:         {nav['dtk']}°")
            print(f"  Bearing:     {nav['bearing']}°")
            print(f"  Distance:    {nav['dist']} NM")
            print(f"  X-Track:     {nav['xtrack']} NM")
            print(f"  TO/FROM:     {nav['to_from']}")
    else:
        # Just show distances between waypoints
        print("\nLeg distances:")
        for i in range(1, len(fp.waypoints)):
            w1 = fp.waypoints[i - 1]
            w2 = fp.waypoints[i]
            d = haversine_distance(w1['lat'], w1['lon'], w2['lat'], w2['lon'])
            brg = initial_bearing(w1['lat'], w1['lon'], w2['lat'], w2['lon'])
            print(f"  {w1['id']} → {w2['id']}: {d:.1f} NM, {brg:.0f}°")
