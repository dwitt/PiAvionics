"""A fake EFIS server for trying the page without the aircraft or the real modules.

Serves the EFIS page files and a websocket at /ws that sends the same JSON shape as aio_server.py, with
the module / validity facts of a chosen scenario (the failures in EFIS/docs/MODULE_STATUS_PLAN.md). The
screen orientation facts come from the real display_orientation.py with a pretend screen.

    python3 -m venv venv && venv/bin/pip install aiohttp          (once, anywhere with Python)
    venv/bin/python tests/fake_feed.py [--port 8097]
    open http://localhost:8097/?pi=true      (localhost is treated as the controller page;
                                              ?pi=landscape for the turned screen)

    curl 'localhost:8097/scenario?name=pitot'        choose a scenario (list: /scenario)
    curl 'localhost:8097/stall'  and  /resume        stop / restart the data (data link down)
    curl 'localhost:8097/control?airspeed=60'        fake airspeed (for the orientation lock)
    curl 'localhost:8097/settings?lower_display=engine'   a display setting for the next page load
                                              (display_settings.py, kept in a temp file; /settings lists them)

tests/page_shots.py drives a headless Chrome through the scenarios and saves a screenshot of each.
VERSION 1.8.7"""
import argparse
import asyncio
import copy
import json
import math
import os
import struct
import sys
import tempfile
import time

from aiohttp import web

HERE = os.path.dirname(os.path.abspath(__file__))
EFIS = os.path.abspath(os.path.join(HERE, ".."))
sys.path.insert(0, EFIS)
import display_orientation as display_orientation        # noqa: E402
import engine_data                                        # noqa: E402
import display_settings                                   # noqa: E402


def good_facts():
    """What the server sends when everything is healthy (module_status.py's facts)."""
    def module(sensors):
        return {"present": True, "missing": False, "state": 1, "version": "1.0.0", "uptime": 600,
                "age": 0.4, "restarted_age": None, "sensors": sensors}
    return {
        "modules": {
            "imu": module({"gyro_accel": True, "magnetometer": True, "calibration": True}),
            "air": module({"pitot": True, "aoa": True, "static": True, "oat": True}),
            "gps": module({"nmea": True, "fix": True}),
        },
        "valid": {"airspeed": True, "altitude": True, "vsi": True, "static_pressure": True,
                  "differential_pressure": True, "oat": True, "attitude": True, "heading": True,
                  "turn_rate": True, "acceleration": True, "gps_position": True},
        "data_lost": {"air_data": False, "raw_pressure": False, "oat": False, "attitude": False,
                      "acceleration": False, "gps_position": False, "gps_status": False},
        "heading_status": {"valid": True, "suspect": False, "gyro_seconds": None},
        "system_state": 1,
    }


def missing(facts, name):
    facts["modules"][name] = {"present": False, "missing": True, "state": None, "version": None,
                              "uptime": None, "age": None, "restarted_age": None, "sensors": None}


def pitot(f):
    f["modules"]["air"]["sensors"]["pitot"] = False
    f["valid"]["airspeed"] = f["valid"]["differential_pressure"] = False


def static(f):
    f["modules"]["air"]["sensors"]["static"] = False
    f["valid"]["altitude"] = f["valid"]["vsi"] = f["valid"]["static_pressure"] = False


def oat(f):
    f["modules"]["air"]["sensors"]["oat"] = False
    f["valid"]["oat"] = False


def aoa(f):
    f["modules"]["air"]["sensors"]["aoa"] = False


def att(f):
    f["modules"]["imu"]["sensors"]["gyro_accel"] = False
    for k in ("attitude", "heading", "turn_rate", "acceleration"):
        f["valid"][k] = False


def mag(f, seconds=40.0):
    f["modules"]["imu"]["sensors"]["magnetometer"] = False
    f["heading_status"] = {"valid": True, "suspect": True, "gyro_seconds": seconds}


def gps_lost(f):
    f["modules"]["gps"]["sensors"] = {"nmea": False, "fix": False}
    f["valid"]["gps_position"] = False


def gps_nofix(f):
    f["modules"]["gps"]["sensors"]["fix"] = False
    f["valid"]["gps_position"] = False
    f["data_lost"]["gps_position"] = True


def airmod(f):
    missing(f, "air")
    for k in ("airspeed", "altitude", "vsi", "static_pressure", "differential_pressure", "oat"):
        f["valid"][k] = False
    f["data_lost"]["air_data"] = f["data_lost"]["oat"] = f["data_lost"]["raw_pressure"] = True


def imumod(f):
    missing(f, "imu")
    for k in ("attitude", "heading", "turn_rate", "acceleration"):
        f["valid"][k] = False
    f["data_lost"]["attitude"] = f["data_lost"]["acceleration"] = True


def restart(f):
    f["modules"]["gps"]["restarted_age"] = 2.0
    f["modules"]["gps"]["uptime"] = 2


def several(f):
    pitot(f)
    oat(f)
    mag(f)
    gps_lost(f)


SCENARIOS = {
    "ok": lambda f: None,
    "pitot": pitot, "static": static, "oat": oat, "aoa": aoa, "att": att,
    "mag": mag, "mag_blank": lambda f: mag(f, 301.0),
    "imu_cal": lambda f: f["modules"]["imu"]["sensors"].update({"calibration": False}),
    "gps_lost": gps_lost, "gps_nofix": gps_nofix,
    "airmod": airmod, "imumod": imumod, "restart": restart, "several": several, "gps_2d": lambda f: None, "gps_poor": lambda f: None,
    "slow": lambda f: None, "taxi_9kt": lambda f: None, "pitot_marker": pitot, "static_marker": static, "race_gyro": lambda f: None, "race_pitot": lambda f: None,
    "oat_marker": oat, "gyro_marker": att, "efis_nodisplay": lambda f: None,
    "all_air_imu": lambda f: (airmod(f), imumod(f)),
    "engine_alerts": lambda f: None, "engine_failed": lambda f: None, "engine_lost": lambda f: None, "engine_cold": lambda f: None,
}


def efis_facts(facts, scenario):
    """The server's own heartbeat as the real server would work it out from the module facts."""
    ok = {name: facts["modules"][name]["present"] and facts["modules"][name]["state"] == 1
          for name in ("air", "imu", "gps")}
    mask = (1 if ok["air"] else 0) | (2 if ok["imu"] else 0) | (4 if ok["gps"] else 0)
    state = 1 if mask == 7 else 2
    display = scenario != "efis_nodisplay"
    if display:
        mask |= 8
    else:
        state = 3
    return {"version": "1.6.1", "state": state, "mask": mask, "uptime": 3725, "display_clients": 1 if display else 0}


# Extra values a scenario changes in the data itself (not in the facts). With the modules sending invalid-data
# markers (AIR_Module 1.0.35, IMU_AHRS 1.0.16) the real server sends None for a failed value.
SCENARIO_DATA = {
    # the moment after a marker nulled a value but before the validity caught up: null values, flags still valid
    "race_gyro": {"pitch": None, "roll": None, "yaw": None, "turn_rate": None},
    "race_pitot": {"airspeed": None, "differential_pressure": None},
    "pitot_marker": {"airspeed": None, "differential_pressure": None},
    "static_marker": {"altitude": None, "vsi": None, "static_pressure": None},
    "oat_marker": {"oat": None},
    "gyro_marker": {"yaw": None, "pitch": None, "roll": None, "turn_rate": None,
                    "accx": None, "accy": None, "accz": None},
    # a receiver with no fix still reports its status: fix quality 0 and a few satellites
    "gps_nofix": {"gps_fix_quality": 0, "gps_fix_3d": 1, "gps_satellites": 3, "gps_hdop": 9.9, "gps_vdop": 9.9},
    "gps_2d": {"gps_fix_quality": 1, "gps_fix_3d": 2, "gps_satellites": 4, "gps_hdop": 2.4, "gps_vdop": 5.2},
    "gps_poor": {"gps_fix_quality": 1, "gps_fix_3d": 3, "gps_satellites": 5, "gps_hdop": 4.2, "gps_vdop": 6.1},
    "slow": {"gps_speed": 4, "true_track": 0, "mag_track": 0},
    "taxi_9kt": {"gps_speed": 9, "true_track": 92, "mag_track": 102},
}


# Engine facts: RDAC frames made from engine values (degrees F, psi, volts) and run through the server's own
# engine_data.py, so the page gets exactly what the real server would send. Every scenario has the cruise values
# except the engine_ ones.
ENGINE_CRUISE = {"egt": [1290, 1323, 1310, 1270], "cht": [355, 380, 348, 364], "oil_p": 44, "oil_t": 196,
                 "volts": 14.0, "rpm": 3200, "map": 24.5, "amps_raw": 3908}      # 3908: no current sensor
ENGINE_SCENARIOS = {
    "engine_alerts": {**ENGINE_CRUISE, "cht": [355, 434, 348, 364], "oil_p": 8, "oil_t": 233, "volts": 11.8},
    "engine_failed": {**ENGINE_CRUISE, "oil_t": None, "egt": [1290, 1323, 1310, None]},     # None: an open sender
    "engine_lost": None,                                                                     # no RDAC frames
    "engine_cold": {**ENGINE_CRUISE, "oil_t": 50, "oil_p": 85},     # a cold start: oil P HI (not failed)
}
COLD_JUNCTION_C = 20


def engine_frames(values):
    def raw(ohms, pullup):
        return engine_data.ADC_FULL_SCALE if ohms is None else round(engine_data.ADC_FULL_SCALE * ohms / (ohms + pullup))

    def oil_t_ohms(f):
        if f is None:
            return None
        low, high = 15.0, 40000.0                  # the sender's resistance falls as it warms: halve the range
        for _ in range(60):
            mid = (low + high) / 2
            if engine_data.oil_temp_c(mid)[0] > (f - 32) / 1.8:
                low = mid
            else:
                high = mid
        return mid

    a, b, c = engine_data.OILP_CURVES["vdo_5"][0]
    p = values["oil_p"] / 14.5038
    tc = [0x7FFF if f is None else round((f - 32) / 1.8) - COLD_JUNCTION_C for f in values["egt"] + values["cht"]]
    return {
        engine_data.ID_TC_1_4: struct.pack("<hhhh", *tc[:4]),
        engine_data.ID_TC_5_8: struct.pack("<hhhh", *tc[4:]),
        engine_data.ID_ANALOG: struct.pack("<HHHH", raw(oil_t_ohms(values["oil_t"]), engine_data.OILT_PULLUP_OHM),
                                           raw(a * p * p + b * p + c, engine_data.OILP_PULLUP_OHM), 3908, 3908),
        engine_data.ID_SUPPLY: struct.pack("<hH", COLD_JUNCTION_C, round(values["volts"] * engine_data.SUPPLY_COUNTS_PER_VOLT)),
        engine_data.ID_FUEL_FLOW: struct.pack("<HHHH", values.get("flow", 0), 0, 0, 0),
        engine_data.ID_FUEL: struct.pack("<HHHH", 3908, 3908, values.get("level", 3908), 3908),
        engine_data.ID_RPM_MAP: struct.pack("<H", round(values["rpm"] * engine_data.aircraft_settings.DEFAULT_ENGINE_SPEED["pulses_1"])) +
                               struct.pack("<H", 50000 + round(values["rpm"] * 24 - 50000) // 10) +     # RPM 2: 24 pulses
                               struct.pack("<HH", round((values["map"] - engine_data.MAP_INHG_AT_0) / engine_data.MAP_INHG_PER_COUNT), values["amps_raw"]),
    }


def engine_facts(values, cylinders=None, electrical=None, fuel=None, hours=86.4):
    engine = engine_data.EngineData(0.0)
    settings = engine_data.aircraft_settings.defaults()
    settings["cylinders"].update(cylinders or {})
    settings["electrical"].update(electrical or {})
    settings["fuel"].update(fuel or {})
    engine.times.load(round(hours * 3600), 0, 750)
    engine.use(settings)
    frames = engine_frames(values) if values is not None else {}
    for t in (20.0, 21.5, 23.0):                    # past the 10 s inhibit, and a failed sender counts after 1 s
        for can_id, data in frames.items():
            engine.on_frame(can_id, data, t)
        facts = engine.evaluate(t, 992.3)
    facts["running_s"] = 47 * 60.0
    if values is not None:
        facts.update(max_rpm=3420, min_oil_p_bar=2.62, max_oil_t_c=97.5, min_volts=13.6)
    return facts


# The aircraft's speeds, on the ground: changed here and on the round display while apart, and new ones from there
_SPEEDS = {"airspeed": {"vso": 35, "vs1": 40, "vfe": 87, "vno": 105, "vne": 171},
           "vspeeds": {"vr": 52, "vx": 70, "vy": 74, "vg": 61}, "attitude": {"pitch_offset": 0.0},
           **{group: engine_data.aircraft_settings.GROUPS[group][0] for group in (
               "engine_speed", "oil_pressure", "oil_temperature", "oil_pressure_points", "oil_temperature_points", "cylinders", "electrical", "times", "units",
               "fuel", "clock")}}
SCENARIOS["speeds_differ"] = SCENARIOS["speeds_notice"] = lambda facts: None
SCENARIO_DATA["speeds_differ"] = {"airspeed": 0, "gps_speed": 0, "aircraft": _SPEEDS, "aircraft_sharing": {
    "notice": None, "vspeeds": None,
    "airspeed": {"other": "ROUND DISPLAY 1", "theirs": dict(_SPEEDS["airspeed"], vno=112)}}}
SCENARIO_DATA["speeds_notice"] = {"airspeed": 0, "gps_speed": 0, "aircraft": _SPEEDS, "aircraft_sharing": {
    "notice": {"id": 1, "group": "airspeed", "from": "ROUND DISPLAY 1"}, "vspeeds": None, "airspeed": None}}

# The engine speed settings: the usual ones, changed ones, and changed here and on the round display while apart
_ENGINE = dict(_SPEEDS["engine_speed"], low_alarm=700, low_caution=1200, green_from=2000, high_caution=3000, high_alarm=None,
               gauge_bottom=500, gauge_top=5000, pulses_2=24)
for _name in ("engine_set", "engine_changed", "engine_differ", "engine_notice"):
    SCENARIOS[_name] = lambda facts: None
    SCENARIO_DATA[_name] = {"airspeed": 0, "gps_speed": 0, "aircraft": _SPEEDS, "aircraft_sharing": {
        "notice": None, "airspeed": None, "vspeeds": None, "engine_speed": None}}
SCENARIO_DATA["engine_changed"]["aircraft"] = dict(_SPEEDS, engine_speed=_ENGINE)
SCENARIO_DATA["engine_differ"]["aircraft_sharing"]["engine_speed"] = {"other": "ROUND DISPLAY 1", "theirs": _ENGINE}
SCENARIO_DATA["engine_notice"]["aircraft_sharing"]["notice"] = {"id": 2, "group": "engine_speed", "from": "ROUND DISPLAY 1"}

# The same for the oil settings (with custom senders, so that their points can be opened)
_OIL_P = dict(_SPEEDS["oil_pressure"], low_caution=2.07, high_caution=4.14, high_alarm=4.83, gauge_top=6.89, sender="custom")
_OIL_T = dict(_SPEEDS["oil_temperature"], takeoff_below=None, running_below=65.5, gauge_bottom=26.5, sender="custom")
for _name in ("oil_changed", "oil_differ"):
    SCENARIOS[_name] = lambda facts: None
    SCENARIO_DATA[_name] = {"airspeed": 0, "gps_speed": 0, "aircraft": dict(_SPEEDS, oil_pressure=_OIL_P, oil_temperature=_OIL_T),
                            "aircraft_sharing": {"notice": None}}
SCENARIO_DATA["oil_differ"]["aircraft_sharing"].update({
    "oil_pressure": {"other": "ROUND DISPLAY 1", "theirs": _SPEEDS["oil_pressure"]},
    "oil_temperature": {"other": "ROUND DISPLAY 1", "theirs": _SPEEDS["oil_temperature"]},
    "oil_pressure_points": {"other": "ROUND DISPLAY 1", "theirs": dict(_SPEEDS["oil_pressure_points"], ohms_3=110.5, bar_3=2.69)}})

# The cylinders: one CHT probe on each head; the same with no EGT 4 probe, an EGT caution and no alarms but the CHT's;
# type J CHT probes; and changed here and on the round display while apart
_HEADS = {"cht_probes": "one_per_head"}
_CYLINDERS = {
    "cyl_heads": _HEADS,
    "cyl_off": dict(_HEADS, egt_tc_4=None, egt_high_caution=718.5, egt_high_alarm=None),
    "cyl_type_j": {"cht_type": "J", "cht_tc_3": None},
    "cyl_differ": {},
}
for _name, _change in _CYLINDERS.items():
    SCENARIOS[_name] = lambda facts: None
    SCENARIO_DATA[_name] = {"airspeed": 0, "gps_speed": 0, "aircraft": dict(_SPEEDS, cylinders=dict(_SPEEDS["cylinders"], **_change)),
                            "aircraft_sharing": {"notice": None}}
SCENARIO_DATA["cyl_differ"]["aircraft_sharing"]["cylinders"] = {"other": "ROUND DISPLAY 1", "theirs": dict(
    _SPEEDS["cylinders"], egt_high_caution=732, cht_high_alarm=None, egt_tc_1=3, egt_tc_3=1, cht_probes="one_per_head", lean_drop=11)}

# The volts, amps and manifold pressure: the current sensor set, with amps, volts and pressure in their cautions and alarms;
# the engine stopped with a load on the sensor; and changed here and on the round display while apart
_SENSOR = {"amps_zero": 2046, "amps_scale": 14.65}
_ELECTRICAL = {
    "elec_alerts": (dict(ENGINE_CRUISE, volts=12.6, map=31.2, amps_raw=1236), dict(_SENSOR, amps_low_alarm=-10, amps_low_caution=-5,
                    amps_high_caution=15, amps_high_alarm=20, map_high_caution=30, map_high_alarm=35, map_gauge_top=40)),
    "elec_stopped": (dict(ENGINE_CRUISE, volts=12.2, rpm=0, oil_p=0, map=29.23, amps_raw=1636), {"amps_zero": 2046}),
    "elec_differ": (ENGINE_CRUISE, {}),
}
for _name, (_values, _change) in _ELECTRICAL.items():
    SCENARIOS[_name] = lambda facts: None
    SCENARIO_DATA[_name] = {"airspeed": 0, "gps_speed": 0, "aircraft": dict(_SPEEDS, electrical=dict(_SPEEDS["electrical"], **_change)),
                            "aircraft_sharing": {"notice": None}}
SCENARIO_DATA["elec_differ"]["aircraft_sharing"]["electrical"] = {"other": "ROUND DISPLAY 1", "theirs": dict(
    _SPEEDS["electrical"], **_SENSOR, volts_low_alarm=None, volts_correction=0.2, alternator_below=13.2, amps_low_caution=-5,
    amps_direction="reversed", map_high_caution=30, map_correction=-0.07)}

# The times, units, fuel and clock: a fuel level sender and flow sender with the other units and a local time; an oil change
# that is late, on a local time ahead of UTC; and all of them changed here and on the round display while apart
_FUEL = {"level_input": 1, "number_empty": 300, "number_full": 3100, "flow_pulses": 68000}
_UNITS = {"temperature": "F", "oil_pressure": "bar", "manifold_pressure": "hPa"}
_FUEL_VALUES = dict(ENGINE_CRUISE, level=2210, flow=278)
_OTHERS = {
    "fuel_units": {"fuel": dict(_SPEEDS["fuel"], **_FUEL), "units": _UNITS, "clock": {"utc_offset": -5, "daylight_saving": "on"}},
    "fuel_level": {"fuel": dict(_SPEEDS["fuel"], level_input=1), "times": {"count_above": 500, "oil_change_every": 10},
                   "clock": {"utc_offset": 9.5, "daylight_saving": "off"}},
    "times_differ": {},
}
for _name, _change in _OTHERS.items():
    SCENARIOS[_name] = lambda facts: None
    SCENARIO_DATA[_name] = {"airspeed": 0, "gps_speed": 0, "tm_hour": 14, "tm_min": 27, "aircraft": dict(_SPEEDS, **_change),
                            "aircraft_sharing": {"notice": None}}
SCENARIO_DATA["times_differ"]["aircraft_sharing"].update({
    "times": {"other": "ROUND DISPLAY 1", "theirs": {"count_above": 800, "oil_change_every": 30}},
    "units": {"other": "ROUND DISPLAY 1", "theirs": _UNITS},
    "fuel": {"other": "ROUND DISPLAY 1", "theirs": dict(_SPEEDS["fuel"], **_FUEL)},
    "clock": {"other": "ROUND DISPLAY 1", "theirs": {"utc_offset": -5, "daylight_saving": "on"}}})

ENGINE_FACTS = {name: engine_facts(values) for name, values in ENGINE_SCENARIOS.items()}
ENGINE_FACTS.update({name: engine_facts(ENGINE_CRUISE, change) for name, change in _CYLINDERS.items()})
ENGINE_FACTS.update({name: engine_facts(values, None, change) for name, (values, change) in _ELECTRICAL.items()})
ENGINE_FACTS["fuel_units"] = engine_facts(_FUEL_VALUES, fuel=_FUEL)
ENGINE_FACTS["fuel_level"] = engine_facts(_FUEL_VALUES, fuel={"level_input": 1})
ENGINE_FACTS["cruise"] = engine_facts(ENGINE_CRUISE)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8097)
    args = parser.parse_args()

    state = {"scenario": "ok", "stalled": False, "airspeed": 112.0}
    saved = os.path.join(tempfile.mkdtemp(prefix="efis_orientation_"), "display_orientation.json")

    async def fake_runner(transform):
        print(f"(pretend screen rotated: wlr-randr --transform {transform})", flush=True)
        return True
    orientation = display_orientation.DisplayOrientation(fake_runner, saved)
    settings = display_settings.DisplaySettings(os.path.join(os.path.dirname(saved), "display_settings.json"))

    def message():
        facts = good_facts()
        SCENARIOS[state["scenario"]](facts)
        data = {
            "altitude": 2400, "airspeed": state["airspeed"], "vsi": 150, "pitch": 3.0, "roll": 8.0,
            "yaw": 90, "accy": 20, "accz": 981, "turn_rate": 1.5, "oat": 22, "true_airspeed": 118.0, "static_pressure": 9420,
            "differential_pressure": 620, "gps_speed": 112, "gps_altitude": 2410, "true_track": 92, "mag_track": 102,
            "gps_fix_quality": 2, "gps_fix_3d": 3, "gps_declination": -10, "gps_satellites": 11, "gps_hdop": 0.9, "gps_vdop": 1.2,
            # navigation to a waypoint (computed by the real server from the flight plan and GPS position)
            "wpt_id": "CYFD", "dist": 12.3, "dtk": 92, "xtrack": 0.4, "to_from": "TO",
            "controller_state": None, "display": orientation.facts(), "position": 0, "pressed": False,
        }
        data.update(facts)
        data["efis"] = efis_facts(facts, state["scenario"])
        data.update(SCENARIO_DATA.get(state["scenario"], {}))
        data["engine"] = ENGINE_FACTS.get(state["scenario"], ENGINE_FACTS["cruise"])
        return data

    async def ws_handler(request):
        ws = web.WebSocketResponse()
        await ws.prepare(request)

        async def sender():
            while not ws.closed:
                await orientation.tick()
                if not state["stalled"]:
                    try:
                        await ws.send_str(json.dumps(message()))
                    except ConnectionResetError:
                        return
                await asyncio.sleep(0.1)
        task = asyncio.create_task(sender())
        async for msg in ws:
            if msg.type == web.WSMsgType.TEXT and msg.data.startswith("json"):
                command = json.loads(msg.data[4:])
                if "orientation_request" in command:
                    print("orientation:", await orientation.request(command["orientation_request"],
                                                                    (state["airspeed"], None)), flush=True)
                if command.get("orientation_keep"):
                    await orientation.keep()
                if command.get("orientation_revert"):
                    await orientation.revert()
                setting = command.get("display_setting")
                if isinstance(setting, dict):
                    print("display setting:", setting, settings.change(setting.get("name"), setting.get("value")),
                          flush=True)
        task.cancel()
        return ws

    async def scenario(request):
        name = request.query.get("name")
        if name in SCENARIOS:
            state["scenario"] = name
        return web.Response(text=f"scenario: {state['scenario']}\nchoices: {', '.join(SCENARIOS)}\n")

    async def stall(request):
        state["stalled"] = True
        return web.Response(text="stalled")

    async def resume(request):
        state["stalled"] = False
        return web.Response(text="resumed")

    async def control(request):
        if "airspeed" in request.query:
            state["airspeed"] = float(request.query["airspeed"])
        return web.Response(text="ok")

    async def get_settings(request):
        return web.json_response(settings.settings)

    async def set_settings(request):
        results = {name: settings.change(name, json.loads(value) if value in ("true", "false") else value)
                   for name, value in request.query.items()}
        return web.Response(text=f"{results}\n{settings.settings}\n")

    async def index(request):
        return web.FileResponse(os.path.join(EFIS, "index.html"))

    async def pixi(request):
        # the Pi's copy script renames support/pixi-v8.6.6.mjs to support/pixi.mjs
        return web.FileResponse(os.path.join(EFIS, "support", "pixi-v8.6.6.mjs"))

    app = web.Application()
    app.add_routes([web.get("/", index), web.get("/ws", ws_handler), web.get("/scenario", scenario),
                    web.get("/stall", stall), web.get("/resume", resume), web.get("/control", control),
                    web.get("/support/pixi.mjs", pixi), web.get("/display_settings", get_settings),
                    web.get("/settings", set_settings),
                    web.static("/support", os.path.join(EFIS, "support"))])
    print(f"fake EFIS feed on http://localhost:{args.port}/  (scenarios: {', '.join(SCENARIOS)})", flush=True)
    web.run_app(app, host="127.0.0.1", port=args.port, print=None)


if __name__ == "__main__":
    main()
