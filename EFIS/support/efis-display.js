/*****************************************************************************
 * EFIS Display
 * This is the main module load by the index.html file.
 * The proram uses PixiJS to support the graphics display
 * 19-May-2025
 * Current PixiJS Version 8.6.6
 * version 0.2
 * 
 *****************************************************************************/
'use strict';

import { Application, Graphics, Text, TextStyle } from './pixi.mjs';
// Alternative imports for PixiJS to support minified code --------------------
//import { Application, Graphics } from './pixi.min.js';
//import { Application, Graphics, Container } from './pixi.min.mjs';

// Import of modules required for different aspects of the EFIS display -------
// Commented out various lines as part of update to newer PixiJS version

import { Ribbon } from './ribbon.mjs';  // Altitude Ribbon

import { AirspeedRibbon } from './airspeedRibbon.mjs';
import { VsiIndicator } from './vsi-indicator.mjs';
import { AttitudeIndicator } from './attitude-indicator.mjs';
import { SlipBallIndicator, slipAngle } from './slipBall.mjs';
import { HeadingIndicator } from './headingIndicator.mjs';
import { QNHDisplay } from './qnhdisplay.mjs'; //
import { SpeedDisplay, TAS } from './speedDisplay.mjs';
import { AltitudeDisplay } from './altitudeDisplay.mjs'
import { SelectedAltitudeDisplay } from './selectedAltitudeDisplay.mjs';
import { TempTimeDisplay, TEMP, TIME } from './tempTimeDisplay.mjs';
// import { calculateCharacterVerticalCentre } from './utilityFunctions.mjs';
import { UserInput } from './userInput.mjs';
import { HoldMessage } from './holdMessage.mjs';
import { LowerKnob, SharedItem } from './lowerKnob.mjs';
import { PitchOffset } from './pitchOffset.mjs';
import { SharedBug } from './sharedBug.mjs';
import { AirspeedWheel } from './airSpeedWheel.mjs';
import { AltitudeWheel } from './altitudeWheel.mjs';
import { Brightness } from './brightness.mjs';
import { TurnRateIndicator } from './turnRateIndicator.mjs';

import { SoftButtons } from './softButtons.mjs';
import { MenuOverlay } from './menuOverlay.mjs';
import { menuPages } from './menuPages.mjs';
import { HSI } from './hsi.mjs';
import { WindEstimate } from './windEstimate.mjs';
import { RouteOverlay } from './routeOverlay.mjs';
import { DisplayGuard, displayCover } from './displayGuard.mjs';
import { OrientationPanel } from './orientationPanel.mjs';
import { AirspeedLimitsPanel, AIRSPEED_LIMITS, V_SPEEDS } from './airspeedLimitsPanel.mjs';
import { ENGINE_SPEED, ENGINE_SENSORS } from './engineSpeedPages.mjs';
import { OIL_PRESSURE, OIL_P_SENDER, OIL_P_POINTS, OIL_TEMPERATURE, COLD_OIL, OIL_T_SENDER, OIL_T_POINTS } from './engineOilPages.mjs';
import { CYLINDER_LIMITS, EGT_PROBES, CHT_PROBES, LEAN_MODE } from './engineCylinderPages.mjs';
import { VOLTS, ALTERNATOR, AMPS, AMPS_SENSOR, MANIFOLD } from './engineElectricalPages.mjs';
import { FUEL } from './engineFuelPage.mjs';
import { TIMES, ENGINE_HOURS, hoursSetting, UNITS, CLOCK, localTime, hasLocalTime } from './engineTimesPages.mjs';
import { useUnits } from './units.mjs';
import { SettingsNotice } from './settingsNotice.mjs';
import { InstrumentStatus, describeModule, WARNING, CAUTION } from './instrumentStatus.mjs';
import { ModulePanel } from './modulePanel.mjs';
import { FailureFlag } from './failureFlag.mjs';
import { Annunciators } from './annunciators.mjs';
import { FAILURE_LOOK } from './failureLook.mjs';
import { EngineDisplay, ENGINE_TEST_DATA } from './engineDisplay.mjs';
import { engineView } from './engineView.mjs';
import { EnginePages } from './enginePages.mjs';
import { DisplaySettings, fetchSaved } from './displaySettings.mjs';



// ----------------------------------------------------------------------------

const VERSION = "0.8.87";

// The engine settings the displays share (aircraft_settings.py)
const ENGINE_GROUPS = ['engine_speed', 'oil_pressure', 'oil_temperature', 'oil_pressure_points', 'oil_temperature_points', 'cylinders', 'electrical', 'times', 'units', 'fuel'];

// Viewer mode: a page that is not the Pi's own display only watches. It sends
// nothing to the server, ignores the encoder, and shows the QNH and brightness
// the Pi's page reports in controller_state. The server enforces this too (it
// ignores commands from anything but the local browser).
//   ?view=1            force viewer mode
//   ?server=host:port  take the data from another EFIS server (implies viewer)
//   ?sharp=0           draw at 1x and let the browser enlarge it (the old way, for comparing)
//   ?pi=true           lay the page out at the size of the Pi's own screen, portrait (below)
//   ?pi=portrait       the same, portrait: 576 x 1024, canvases stacked
//   ?pi=landscape      the Pi's screen turned: 1024 x 576, canvases side by side
//   ?engine=1          the engine display over the HSI's canvas with fixed cruise values (PLAN.md item 26;
//                      the live engine page is chosen with the Menu's "Lower Display" row)
//   ?engine=live       the engine page with the server's engine data, whatever the Menu says
//   ?engine=alerts     the same with alerts
//   ?engine=top        the same with the RPM pointer at the top of its arc
//   ?engine=off        the same with the engine off (RPM 0, MAP 31)
// Plan: EFIS/docs/MULTI_CLIENT_PLAN.md
const pageParams = new URLSearchParams(location.search);
const serverOverride = pageParams.get('server');
const LOCAL_HOSTNAMES = ['localhost', '127.0.0.1', '[::1]'];
const VIEW_ONLY = pageParams.get('view') === '1' || serverOverride !== null
                  || !LOCAL_HOSTNAMES.includes(location.hostname);

// A reloaded controller page starts from the QNH and brightness the server last
// received (controller_state), instead of 29.92 / 100. Until the first message from
// the server has arrived the page sends nothing, so its defaults cannot overwrite them.
// The QNH is shared with the other devices on the CAN bus (EFIS/docs/QNH_PLAN.md): the server holds it,
// so after the first pass the page keeps following controller_state.qnh, except while the person is
// turning the dial. The page sends the QNH only when the person changes it.
var gotFirstMessage = false;
var lastMessageAt = Date.now();   // time (ms) the last message from the server arrived (logged with a long hold)
var restoredFromServer = false;
const KNOB_MESSAGE_GAP_MS = 500;  // no message for this long: a knob pushed before it is forgotten (as the round display)
var knobGap = false;              // the last message came after such a gap

// What the server's facts mean for the display: which instruments can be trusted and what to announce
const instrumentStatus = new InstrumentStatus();

var SEND_PERIOD = 1000;         // time in milliseconds between the brightness / ticker messages (no QNH in them)
var QNH_USER_HOLD = 1500;       // ms after the person's last turn during which a QNH from the server is not adopted
// last_qnh stores QNH in inHg × 100 format (e.g., 2992 = 29.92 inHg)
var last_qnh = 2992;            // default qnh (29.92 inHg × 100)
var last_brightness = null;     // force a brightness change of first pass
var send_timestamp = Date.now();        // time of the last message sent
var last_qnh_accept = 0;                // time (ms) the server was last told that the 29.92 of power-up is the QNH
var last_qnh_user_change = 0;           // time (ms) the person last changed the QNH on this page
var current_time_millis = Date.now();   // current time

// Turn rate spring-mass-damper filter variables
// Simulates mechanical gyroscope inertia: mass resists sudden changes,
// spring pulls toward actual value, damping prevents oscillation
var smoothedTurnRate = 0.0;     // Current displayed turn rate (position)
var turnRateVelocity = 0.0;     // Rate of change of displayed value
var turnRateSpring = 8.0;       // Spring constant - how strongly it tracks the input
var turnRateDamping = 4.5;      // Damping constant - slightly underdamped for realistic feel
                                // Critical damping = 2 * sqrt(spring) ≈ 5.66, using 4.5 for slight underdamp

// TEST: Set to true to sweep airspeed 0-200 for testing color bands
var TEST_AIRSPEED_SWEEP = false;
var testAirspeed = 0;
var testAirspeedDir = 1;

// ----------------------------------------------------------------------------
// --- Load Fonts                                                           ---
// ----------------------------------------------------------------------------

// Both Tahoma faces are loaded before any Text is made. Pixi draws a Text once and keeps the picture,
// so text made before its font has loaded (the HSI and the route overlay below) kept the fallback font.
// If a font fails to load, the page carries on with the fallback.
var tahoma_normal_font = new FontFace('Tahoma', 'url(support/Tahoma.ttf)', {weight: 400});
var tahoma_bold_font = new FontFace('Tahoma', 'url(support/Tahoma%20Bold.ttf)', {weight: 800});

try {
    const loadedFaces = await Promise.all([tahoma_normal_font.load(), tahoma_bold_font.load()]);
    for (const face of loadedFaces) document.fonts.add(face);
} catch (error) {
    console.log("Font loading failed, using the fallback font:", error);
}

// ----------------------------------------------------------------------------
// ---Create a Pixi Application                                             ---
// ----------------------------------------------------------------------------

// The Pi's screen is 720 x 1280 pixels with the compositor scaled 1.25 (labwc autostart,
// wlr-randr --scale=1.25), so the kiosk browser window is 576 x 1024 CSS pixels.
// ?pi=true or ?pi=portrait uses that size in any browser window, for an accurate view of the Pi's
// layout; ?pi=landscape uses the screen turned on its side (1024 x 576).
const PI_SCREEN_W = 576;
const PI_SCREEN_H = 1024;
const piParam = pageParams.get('pi');
const USE_PI_SIZE = piParam === 'true' || piParam === 'portrait' || piParam === 'landscape';
const PI_LANDSCAPE = piParam === 'landscape';

// The layout (stacked or side by side) is chosen once at load, so reload when the window changes shape:
// the Pi's screen turning (Menu, Orientation) or a laptop window being resized.
const loadedLandscape = window.innerWidth > window.innerHeight;
if (!USE_PI_SIZE) {
    let reloadTimer = null;
    window.addEventListener('resize', () => {
        clearTimeout(reloadTimer);
        reloadTimer = setTimeout(() => {
            if ((window.innerWidth > window.innerHeight) !== loadedLandscape) reloadPage();
        }, 400);
    });
}

const screenW = USE_PI_SIZE ? (PI_LANDSCAPE ? PI_SCREEN_H : PI_SCREEN_W) : window.innerWidth;
const screenH = USE_PI_SIZE ? (PI_LANDSCAPE ? PI_SCREEN_W : PI_SCREEN_H) : window.innerHeight;

let width = screenW;
let height = screenH;

if (screenH > screenW) {
  // Portrait → top half
  height = screenH / 2;
} else {
  // Landscape → left half
  width = screenW / 2;
}
// Draw at the display's real pixel ratio (1.25 on the Pi, 2 on a retina laptop) so lines and text
// are not enlarged by the browser. The canvas keeps its width and height in CSS pixels
// (autoDensity); only the pixels drawn inside it are finer. ?sharp=0 goes back to drawing at 1x.
const SHARP_DRAWING = pageParams.get('sharp') !== '0';
const drawingOptions = SHARP_DRAWING ? { resolution: window.devicePixelRatio, autoDensity: true } : {};
// Antialiasing smooths the edges of angled lines; Pixi's default is off. Measured on the Pi 2026-11-13 with the
// Maintenance page Frame Rate readout (slow = frames over 20 ms in 10 s): off, 60 fps, 0 slow; PFD only, about 48 fps;
// HSI only, 48 fps, about 118 slow; both, 34 fps, about 221 slow. With the 30 fps cap below, both antialiased held
// 30 fps with 0 slow, except with the Route list open (28-29 fps, about 25 slow over 40 ms, so the PFD above it
// hitched); with the HSI not antialiased it held 30 and 0. So the defaults are: cap on, PFD antialiased, HSI not.
// Each canvas follows its Maintenance row, "PFD Antialias" and "HSI Antialias" (kept as display settings, below; reloads
// the page, since antialiasing can only be chosen when a canvas is made).
// "30 fps Cap" (Maintenance, on by default) draws on every other refresh of the 60 Hz screen, so every frame is on screen
// for the same time (at 48 fps some frames stay up twice as long as others). Data arrives at 10 to 20 a second, so
// 30 is still faster than the data. Pixi's own ticker.maxFPS is not used: it rounds the time between frames down
// to whole milliseconds, so two refreshes (33.3 ms) count as 33 ms, too short, and it waits for a third (20 fps).
// The Menu's display rows and the Maintenance rows are display settings (displaySettings.mjs): the Pi's own page
// keeps them on the Pi (the server's display_settings.json; the kiosk browser's storage is lost at every restart),
// read here before the canvases are made; a viewer keeps its own in its browser's storage.
const displaySettings = VIEW_ONLY
    ? new DisplaySettings({ storage: window.localStorage })
    : new DisplaySettings({ saved: await fetchSaved('/display_settings'), send: (cmd) => sendCommand(cmd) });
const PFD_ANTIALIAS = displaySettings.get('pfd_antialias');
const HSI_ANTIALIAS = displaySettings.get('hsi_antialias');
const FPS_CAP_30 = displaySettings.get('fps_cap_30');
// Slip/skid cue: the ball at the bottom, the trapezoid under the roll pointer, or both. Chosen with the
// Menu's "Slip Cue" row (each press steps to the next); takes effect at once.
// What the second canvas shows: the HSI or the engine page (PLAN.md item 26). The Menu's "Lower Display" row.
// With the HSI showing, an engine caution or alarm shows ENGINE in the annunciators.
let engineShown = displaySettings.get('lower_display') === 'engine';
// V-speed tags on the speed tape: the Menu's "V-Speed Tags" row
let vspeedTagsShown = displaySettings.get('vspeed_tags');
// Standard-rate bank marks on the bank arc: the Menu's "Std Rate Marks" row
let stdRateMarksShown = displaySettings.get('std_rate_marks');
const SLIP_CUES = { both: "Both", ball: "Ball", trapezoid: "Trapezoid" };
let slipCue = displaySettings.get('slip_cue');
// A setting that needs a reload (antialias, the cap): give the server a moment to take it before the page goes
const RELOAD_AFTER_SETTING_MS = 300;
function reloadSoon() {
    setTimeout(reloadPage, RELOAD_AFTER_SETTING_MS);
}
// Tell the server first, or it takes the silence for a page that has stopped drawing and restarts the browser
const RELOAD_AFTER_TELLING_MS = 100;
function reloadPage() {
    sendCommand({ reloading: true });
    setTimeout(() => location.reload(), RELOAD_AFTER_TELLING_MS);
}

const app = new Application();  // the applicaiton object available globally
await app.init({width: width,
                height: height,
                ...drawingOptions,
                antialias: PFD_ANTIALIAS
                }
);

// ----------------------------------------------------------------------------
// Create another application as a test
// This sets up a second canvas for display. This is just a test canvas
// TODO: Delete this section
// This will create a blank canvas that is black at the bottom or side of the
// screen.
const app2 = new Application();
await app2.init({width: width,
                height: height,
                ...drawingOptions,
                antialias: HSI_ANTIALIAS
                }
);

// ----------------------------------------------------------------------------
// --- Add the canvas that Pixi automatically created for you to the HTML   ---
// --- document                                                             ---
// ----------------------------------------------------------------------------
document.body.appendChild(app.canvas);
document.body.appendChild(app2.canvas);

// An error while drawing: log it on the Pi, cover the screens if it lasts, then load the page again
const displayGuard = new DisplayGuard({
    log: (text) => sendCommand({ log: text }),
    drawing: () => sendCommand({ drawing: true }),
    cover: displayCover([app.canvas, app2.canvas]),
    reload: reloadPage,
    lastReload: () => Number(sessionStorage.getItem('failedReload')) || null,
    setLastReload: (time) => sessionStorage.setItem('failedReload', time),
});
displayGuard.watch(app.ticker);
displayGuard.watch(app2.ticker);

// 30 fps cap: stop the two canvases' own tickers and drive both from one loop that draws on every other screen
// refresh. A frame is drawn when at least 25 ms have passed since the last one (more than one refresh of 16.7 ms,
// less than two of 33.3 ms), so it locks to every other refresh and does not drift.
if (FPS_CAP_30) {
    const CAP_MIN_GAP_MS = 25;
    let lastDrawn = 0;
    app.ticker.stop();
    app2.ticker.stop();
    const drawEveryOtherRefresh = (now) => {
        requestAnimationFrame(drawEveryOtherRefresh);
        if (now - lastDrawn < CAP_MIN_GAP_MS) return;
        lastDrawn = now;
        app.ticker.update(now);
        app2.ticker.update(now);
    };
    requestAnimationFrame(drawEveryOtherRefresh);
}
if (USE_PI_SIZE) {
    // Keep the Pi's arrangement whatever the window size: stacked (primary above the HSI) in portrait,
    // side by side in landscape
    document.body.style.display = 'flex';
    document.body.style.flexDirection = PI_LANDSCAPE ? 'row' : 'column';
    document.body.style.alignItems = 'flex-start';       // keep each canvas at its own size
    app.canvas.style.display = 'block';
    app2.canvas.style.display = 'block';
}

// "VIEW ONLY" tag in the bottom left corner of the second canvas (the top left holds the GPS box)
if (VIEW_ONLY) {
    const viewTag = new Text({
        text: "VIEW ONLY",
        style: new TextStyle({fontFamily: 'Tahoma', fontSize: 16, fontWeight: 'bold',
                              fill: 0xFFB000})
    });
    viewTag.anchor.set(0, 1);
    viewTag.position.set(6, app2.screen.height - 4);
    app2.stage.addChild(viewTag);
}

// --- HSI on the second canvas ---
// The rose is 75% of the smaller side of the canvas, but the heading box above it and the ground
// speed and waypoint lines below it need about 120 pixels of height between them, which matters on a
// short canvas (400 pixels tall on a Pi Touch Display 1 in portrait).
const HSI_TEXT_ROOM = 120;

// The GPS ground track is worked out from the velocity, so it is noisy when you move slowly (about 5 degrees at
// 2 knots, 1 degree at 10 knots for this chip's typical velocity accuracy). The track diamond is only drawn at or above this ground speed.
const TRACK_MIN_SPEED_KT = 10;
let hsiDiameter = Math.min(Math.min(app2.screen.width, app2.screen.height) * 0.75,
                           app2.screen.height - HSI_TEXT_ROOM);
hsi = new HSI(app2, app2.screen.width / 2, app2.screen.height / 2, hsiDiameter);
const windEstimate = new WindEstimate();      // the wind for the HSI's wind box (feature 7)
const hsiFlag = new FailureFlag(app2, app2.screen.width / 2 - hsiDiameter / 2,
                                app2.screen.height / 2 - hsiDiameter / 2, hsiDiameter, hsiDiameter, 'HDG');

// --- Route overlay and button ---
function sendCommand(cmd) {
    if (VIEW_ONLY) return false;
    if (myWebSocket && myWebSocket.readyState == 1) {
        myWebSocket.send("json" + JSON.stringify(cmd));
        return true;
    }
    return false;
}
let routeOverlay = new RouteOverlay(app2, sendCommand);
// the pilot's CDI scale choice (the HSI's scale box) goes to the server, which keeps it for reloads and viewers
hsi.onCdiScaleSelect = (choice) => sendCommand({cdi_scale: choice});

// "Route" button — lower right corner of HSI canvas, matching Menu button style
let routeBtnWidth = 90;
let routeBtnHeight = 38;
let routeBtnMargin = 1;
const routeBtn = new SoftButtons(app2, {
    addContainer() {
        routeOverlay.toggle();
        routeBtn.clearNotification();
    }
}, {
    x: app2.screen.width - routeBtnWidth - routeBtnMargin,
    y: app2.screen.height - 40 + routeBtnMargin,
    width: routeBtnWidth,
    height: routeBtnHeight + 2 * routeBtnMargin,
    text: "Route"
});
let _lastRouteLen = undefined;
let _lastActiveLeg = undefined;

// --- Engine page, over everything on the HSI's canvas when it is chosen (or ?engine=1, alerts, top or off:
// fixed values, to look at the layout) ---
const engineParam = pageParams.get('engine');
const engineDisplay = new EngineDisplay(app2, 0, 0, app2.screen.width, app2.screen.height);
// its three pages, worked by the lower knob; a touch on the page dots shows the next one, one on the
// annunciations acknowledges the alarms
const enginePages = new EnginePages((name) => sendCommand({ engine_reset: name }), () => sendCommand({ engine_ack: true }));
engineDisplay.onTouchDots = () => enginePages.touchDots(performance.now());
engineDisplay.onTouchAlerts = () => enginePages.touchAlerts(performance.now());
if (engineParam) engineShown = true;
showLowerDisplay();

// The HSI or the engine page on the second canvas. The HSI is hidden under the engine page so it is not drawn.
function showLowerDisplay() {
    engineDisplay.container.visible = engineShown;
    hsi.hsiContainer.visible = !engineShown;
    if (engineShown) routeOverlay.hide();
}

// Change between the two: the Menu's "Lower Display" row, and the lower knob held 3 s
function changeLowerDisplay() {
    engineShown = !engineShown;
    enginePages.toMain();
    displaySettings.set('lower_display', engineShown ? 'engine' : 'hsi');
    showLowerDisplay();
}

// The lower knob is held long enough to change them, and not let go yet: say so, over either (as the round display)
const holdMessage = new HoldMessage(app2);

// ----------------------------------------------------------------------------
// --- Create a new object to hold the data object coming from the websocket---
// ----------------------------------------------------------------------------

//TODO: Not sure if this can be deleted. Need to add a pause and see what happens
var dataObject = new Object();
dataObject.altitude = 0;
dataObject.airspeed = 0;
dataObject.pitch = 0;
dataObject.roll = 0;
dataObject.qnh = 29.92;
dataObject.vsi = 0;
dataObject.accy = 0;
dataObject.yaw = 0;
dataObject.position = 0;
dataObject.pressed = false;
dataObject.magx = 0.0;
dataObject.magy = 0.0;
dataObject.magz = 0.0;

// ----------------------------------------------------------------------------
// --- Connect to the websocket to receive the data from the can bus as     ---
// --- objects.                                                             ---
// ----------------------------------------------------------------------------

var webSocketURL = "ws://" + (serverOverride || location.host) + "/ws";
var myWebSocket;
var encoderRebasePending = false;       // set on every (re)connection, cleared by the first message
const WEBSOCKET_RECONNECT_MS = 1000;    // delay between reconnect attempts

function connectWebSocket() {
    myWebSocket = new WebSocket(webSocketURL);

    // listen for the 'open' event and respond with "ready"
    myWebSocket.addEventListener('open', function(event){
        // A new connection may mean a restarted server whose encoder position does not continue from the old one:
        // userInput takes the first position it gets as a new starting point (rebaseEncoder)
        encoderRebasePending = true;
        // Let the server know we are ready for data
        myWebSocket.send("ready")
    })

    myWebSocket.onmessage = RecieveWebSocketMessage;

    // Reconnect when the connection drops (e.g. the server restarts).
    // 'close' also fires when a connection attempt fails, so this one
    // handler retries until the server is back.
    myWebSocket.addEventListener('close', function(event){
        setTimeout(connectWebSocket, WEBSOCKET_RECONNECT_MS);
    })
}
connectWebSocket();

// ----------------------------------------------------------------------------
// --- Wait for the document to report the fonts are loaded then call setup ---
// ----------------------------------------------------------------------------

// declare global variables

var attitudeIndicator,
    altitudeWheel, 
    qnhDisplay, 
    altimeter_ribbon, 
    airspeedWheel,
    airspeedRibbon,
    vsiIndicator,
    slipBallIndicator,
    headingIndicator,
    speedDisplay,
    tasDisplay,
    altitudeDisplay,
    selectedAltitudeDisplay,
    pitchOffset,
    sharedBugs,
    oatDisplay,
    utcDisplay,
    localDisplay,
    brightness,
    egtGraph,
    chtGraph,
    userInput,
    lowerKnob,
    headingBugItem,
    softButtons,
    menuOverlay,
    orientationPanel,
    airspeedLimitsPanel,
    vspeedsPanel,
    clockPanel,
    enginePanels = [],
    settingsNotice,
    modulePanel,
    annunciators,
    asiFlag,
    altFlag,
    vsiFlag,
    attFlag,
    alignFlag,
    hdgFlag,
    turnFlag,
    asiCover,
    altCover,
    vsiCover,
    hsi,
    magnetometerCalibrate,
    turnRateIndicator,
    turnRateDebugText;

// call setup after the fonts are loaded and ready
    
document.fonts.ready.then(function() {
    setup();
});

// ----------------------------------------------------------------------------
// --- WebSocket message handler is assigned in connectWebSocket() above    ===
// ----------------------------------------------------------------------------

// ****************************************************************************
// *** END OF SCRIPT - We are event based from this point onward            ***
// ****************************************************************************


// ----------------------------------------------------------------------------
// --- Process messages received from the websocket connection              ---
// ----------------------------------------------------------------------------

function RecieveWebSocketMessage(event) {
    // parse the event.data into a data object
    // this will contain the data from the CAN bus
    dataObject = JSON.parse(event.data);
    gotFirstMessage = true;
    if (Date.now() - lastMessageAt >= KNOB_MESSAGE_GAP_MS) knobGap = true;
    lastMessageAt = Date.now();
    if (encoderRebasePending) {
        encoderRebasePending = false;
        if (typeof userInput !== 'undefined' && userInput) userInput.rebaseEncoder();
        if (typeof lowerKnob !== 'undefined' && lowerKnob) lowerKnob.rebaseEncoder();
    }
    instrumentStatus.messageReceived(Date.now());
}


/*****************************************************************************
 * @brief   The setup function is called create the objects that will be
 *          drawn on the canvas.
 *****************************************************************************/
function setup() {

    let x = app.screen.width;       // canvas width
    let y = app.screen.height;      // canvas height

    //-------------------------------------------------------------------------
    // Objects are arranged back to front on the display. Create the
    // background objects first.
    // ------------------------------------------------------------------------

    //-------------------------------------------------------------------------
    // Create the Attitude indicator
    // It is centerally located on the screen.
    //-------------------------------------------------------------------------
    attitudeIndicator = new AttitudeIndicator(app);       
    
    //-------------------------------------------------------------------------
    // Create the altimeter display ribbon (vertical tape)
    //-------------------------------------------------------------------------
    altimeter_ribbon = new Ribbon(
        app,            // the current application to draw the ribbon on
        x-35, y/2,      // the location of the ribbon
        y-140, 90,      // the height and width of the ribbon
        true,           // right side if true
        100,            // Major interval size (units)
        4,              // number of major intervals in ribbon height
        5,              // number of minor devisions per major devision
        true,           // allow negative values if true
        undefined,      // colour_bar1 
        undefined,      // colour_bar2
        true);          // show adjustable setting bug if true
    
    //-------------------------------------------------------------------------
    // Create the current altitude display as a magnifier the as each of the
    // digits display as if they are on a wheel the rotate on a axis
    // parallel to the screen
    //-------------------------------------------------------------------------    
    altitudeWheel = new AltitudeWheel(app) //, 755, 240);
    // "ft" inside the foot of the tape, on its left (towards the attitude display), level with "kt"
    altitudeWheel.placeUnits(x - 125 + 4, y - 70 - 23 - 3);
    
    //------------------------------------------------------------------------- 
    // Create an qnh display, generally below the airspeed ribbon that
    // displays the current qnh value in inHg
    //------------------------------------------------------------------------- 

    qnhDisplay = new QNHDisplay(
        app,                        // the current application to draw on
        x - (35), y-140/2,          // the location of the display
        90, 25,                     // the width and heigh of the display
        8);                         // the box's corner radius

    //------------------------------------------------------------------------- 
    // Create an altitude display, generally above the altitude ribbon, that
    // can display various altitudes that are uses selected such as GPS,
    // Pressure or Density altitude
    //------------------------------------------------------------------------- 
    altitudeDisplay = new AltitudeDisplay(
        app,                    // the current appication to draw on
        x - (35), 140/2,        // location of the altitude display
        90, 25,                 // width and height of the box
        8);                     // radius of the box's top corners

    // Selected altitude (the altitude bug), under the GPS box and over the top of the tape. Its bottom is
    // 2 px less than a box height down, so the two boxes share one outline. The tape's bug parks below it.
    selectedAltitudeDisplay = new SelectedAltitudeDisplay(
        app,
        x - (35), 140/2 + 25 - 2,   // right edge and bottom of the box
        90, 25,                     // width and height of the box
        altimeter_ribbon,           // draws the bug
        altitudeDisplay);           // the box above (drawing order)
    altimeter_ribbon.bugTopInset = 25 - 2;

    // ------------------------------------------------------------------------
    // Create the airspeed ribbon to be displayed on the left side of the 
    // EFIS display area
    // The ribbon origin is it's center left unless the right side flag is
    // true
    // ------------------------------------------------------------------------

    airspeedRibbon = new AirspeedRibbon(
        app,            // the current application to draw the ribbon on
        0, y/2,         // the x and y location of the ribbon
        y-140, 90,      // height and width of the ribbon
        false,          // left side if false
        10,             // major interval size (units)
        8,              // number of major intervals in ribbon height
        2,              // number of minor intervals per major
        false);         // don't allow negative numbers.

    airspeedWheel = new AirspeedWheel(app, 12, y/2);
    // "kt" inside the foot of the tape, on its right (towards the attitude display), just above the OAT box
    // (its top is 23 pixels above the tape's foot)
    airspeedWheel.placeUnits(90 - 6, y - 70 - 23 - 3);
    
    //-------------------------------------------------------------------------
    // Create a speed display above the airspeed ribbon showing the Ground
    // Speed, and a square box below it, over the top of the tape, showing the
    // True Air Speed (as the selected altitude box on the right)
    //-------------------------------------------------------------------------
    speedDisplay = new SpeedDisplay(
        app,            // the current application to draw on
        0, 140/2,       // the x and y location of the display (lower left)
        90, 25,         // the width and height of the display
        8);             // the radius of the box's top corners

    // Its bottom is 2 px less than a box height down, so the two boxes share one outline (the GS box's: the
    // TAS box is drawn under it)
    tasDisplay = new SpeedDisplay(
        app,
        0, 140/2 + 25 - 2,  // left edge and bottom of the box
        90, 25,             // width and height of the box
        0,                  // square corners
        TAS);
    app.stage.setChildIndex(tasDisplay.container, app.stage.getChildIndex(speedDisplay.container));

    
    //-------------------------------------------------------------------------
    // The foot of the speed tape mirrors its top: the UTC box (rounded bottom corners) just below the tape and a
    // square OAT box over the bottom of the tape. Its bottom is 2 px below the tape, so the two boxes share one
    // outline (the UTC box's: the OAT box is drawn under it)
    //-------------------------------------------------------------------------
    utcDisplay = new TempTimeDisplay(
        app,
        0, y-140/2,         // left edge and top of the box
        90, 25,             // width and height of the box
        8,                  // the radius of the box's bottom corners
        TIME);
    oatDisplay = new TempTimeDisplay(
        app,
        0, y-140/2 - 25 + 2,    // left edge and top of the box
        90, 25,
        0,                      // square corners
        TEMP);
    app.stage.setChildIndex(oatDisplay.container, app.stage.getChildIndex(utcDisplay.container));
    // The local time, beside the brightness sign: only when the Clock page has made it another time than UTC
    localDisplay = new TempTimeDisplay(
        app,
        44, y-34,
        90, 25,
        8,
        TIME, "LCL",
        true);              // a box on its own: all four corners rounded
    localDisplay.container.visible = false;

    //-------------------------------------------------------------------------
    // Create a VSI Indicator
    // Position the indicators origin 35 pixels from the left edge of the
    // screen and vertically centered on the screen.
    // The VSI indicator is 35 pixels wide and 80 pixels tall.
    //-------------------------------------------------------------------------
    vsiIndicator = new VsiIndicator(
        app,            // the current application to draw on          
        x-35, y/2,      // the x and y location of the VSI indicator
        y-80, 35);      // the width and height of the VSI indicator

     var aircraft = new AircraftIndicator(app);
    // the knob moves the aircraft symbol up or down (G5 review feature 14); drawn over the symbol
    pitchOffset = new PitchOffset(app, aircraft, attitudeIndicator.pitchRatio, sendCommand);

    slipBallIndicator = new SlipBallIndicator(app);
    turnRateIndicator = new TurnRateIndicator(app, app.screen.width / 2, app.screen.height - 19);
    headingIndicator = new HeadingIndicator(app, x);//- 260);
    // the bugs, the same on every display
    sharedBugs = [
        new SharedBug('altitude_bug', () => selectedAltitudeDisplay.target, value => selectedAltitudeDisplay.setTarget(value), sendCommand),
        new SharedBug('heading_bug', () => headingIndicator.bugValue, value => { headingIndicator.bugValue = value; }, sendCommand),
    ];

    brightness = new Brightness(app);

    // ------------------------------------------------------------------------
    // The following is for an EMS display - Not currently being implemented
    // ------------------------------------------------------------------------
    // //egtGraph = new TemperatureGraph(app2, 0, 200, "EGT", 1100, 1500, 0, 1400, 1400);
    // //chtGraph = new TemperatureGraph(app2, 240, 200, "CHT", 100, 500, 200, 400, 450);
    //-------------------------------------------------------------------------

    // Two knobs (David, 2026-12-27): the upper one works the flight display, the lower one what is shown below it (the HSI or
    // the engine page). The heading bug is the lower one's while the HSI is showing,
    // else the upper one's.
    userInput = new UserInput(app);
    userInput.menu = menuPages;     // while a page of the Menu is open the upper knob works it
    menuPages.highlight = !VIEW_ONLY;
    headingBugItem = new SharedItem(headingIndicator);
    lowerKnob = new LowerKnob(headingBugItem.handle());
    userInput.reader.report = (text) => sendCommand({ log: text });     // knob jumps go to the Pi's log
    lowerKnob.reader.report = userInput.reader.report;
    // Either knob held 6 s, from anywhere: full brightness, left in edit mode on the upper knob so it can be turned down
    const fullBrightness = (knob) => {
        // logged on the Pi, to find what turns the brightness to full when nobody is at the knob (2026-11-14)
        const age = Date.now() - lastMessageAt;
        sendCommand({ log: knob + " held 6 s: full brightness (was " + brightness.value + ", last message " + age + " ms ago)" });
        brightness.value = 100;
        return brightness;
    };
    userInput.onLongHold = () => fullBrightness("Upper knob");
    lowerKnob.onLongHold = () => userInput.edit(fullBrightness("Lower knob"));
    lowerKnob.enginePages = enginePages;
    lowerKnob.onChangeScreen = changeLowerDisplay;
    lowerKnob.onHoldMessage = (shown) => holdMessage.show(shown);

    // Frame rate readout, bottom left of the HSI canvas (above the VIEW ONLY tag on a viewer), shown by the
    // Maintenance page "Frame Rate" row (kept in this browser's storage, so it survives a reload). Both canvases are drawn
    // in the same browser frame, so one count covers both: frames in the last second, and frames that took
    // more than 20 ms (a missed 60 Hz refresh) in the last 10 s; with the 30 fps cap, more than 40 ms (a missed
    // refresh after the two of a normal frame). AA says which canvases are antialiased; "cap 30" shows the cap.
    const SLOW_FRAME_MS = FPS_CAP_30 ? 40 : 20;
    const fpsText = new Text({
        text: "",
        style: new TextStyle({fontFamily: 'Tahoma', fontSize: 16, fill: 0xFFFFFF})
    });
    fpsText.anchor.set(0, 1);
    fpsText.position.set(6, app2.screen.height - (VIEW_ONLY ? 24 : 4));
    fpsText.visible = displaySettings.get('frame_rate_shown');
    app2.stage.addChild(fpsText);
    const frameTimes = [];      // time of each frame in the last second
    const slowFrames = [];      // time of each slow frame in the last 10 s
    app.ticker.add(ticker => {
        if (!fpsText.visible) return;
        const now = performance.now();
        frameTimes.push(now);
        while (now - frameTimes[0] > 1000) frameTimes.shift();
        if (ticker.deltaMS > SLOW_FRAME_MS) slowFrames.push(now);
        while (slowFrames.length > 0 && now - slowFrames[0] > 10000) slowFrames.shift();
    });
    setInterval(() => {
        if (fpsText.visible) {
            fpsText.text = frameTimes.length + " fps  slow " + slowFrames.length + "/10s  AA " +
                ([PFD_ANTIALIAS ? "PFD" : "", HSI_ANTIALIAS ? "HSI" : ""].filter(Boolean).join("+") || "off") +
                (FPS_CAP_30 ? "  cap 30" : "");
        }
    }, 500);

    // --- Maintenance page: test and display-tuning toggles, kept out of the pilot's Menu ---
    // Opened from the "Maintenance" row in the Menu. The Frame Rate, antialias and cap rows are display settings
    // (kept on the Pi for its own page, in the browser for a viewer), so viewers get the page too.
    const maintenanceDefs = [
        {
            label: "Airspeed Sweep",
            getState: () => TEST_AIRSPEED_SWEEP,
            setState: (val) => { TEST_AIRSPEED_SWEEP = val; },
        },
        {
            label: "Encoder Debug",
            getState: () => userInput.itemSelectorText
                ? userInput.itemSelectorText.visible : false,
            setState: (val) => { userInput.setDebugVisible(val); },
        },
        {
            label: "Frame Rate",
            getState: () => fpsText.visible,
            setState: (val) => {
                fpsText.visible = val;
                frameTimes.length = 0;
                slowFrames.length = 0;
                displaySettings.set('frame_rate_shown', val);
            },
        },
        {
            label: "PFD Antialias",
            getState: () => PFD_ANTIALIAS,
            setState: (val) => {
                if (val !== PFD_ANTIALIAS) {
                    displaySettings.set('pfd_antialias', val);
                    reloadSoon();               // antialiasing is chosen when the canvas is made
                }
            },
        },
        {
            label: "HSI Antialias",
            getState: () => HSI_ANTIALIAS,
            setState: (val) => {
                if (val !== HSI_ANTIALIAS) {
                    displaySettings.set('hsi_antialias', val);
                    reloadSoon();               // antialiasing is chosen when the canvas is made
                }
            },
        },
        {
            label: "30 fps Cap",
            getState: () => FPS_CAP_30,
            setState: (val) => {
                if (val !== FPS_CAP_30) {
                    displaySettings.set('fps_cap_30', val);
                    reloadSoon();               // the drawing loop is chosen when the page starts
                }
            },
        },
    ];
    const maintenanceOverlay = new MenuOverlay(app, maintenanceDefs, [], "Maintenance");

    // The Menu (David, 2026-12-05): Display, Aircraft, Modules, Maintenance. With all the rows on one page it was
    // taller than the portrait canvas (512 pixels), so the rows are grouped by what they are:
    //   "Display Setup": how this screen looks (Lower Display, Slip Cue, V-Speed Tags, Std Rate Marks, Orientation)
    //   "Aircraft": the aircraft's speeds (Airspeed Limits, V-Speeds), kept on the Pi and changed on the ground only
    // Screen orientation and the aircraft speeds can only be changed by the controller (the Pi's own page), so
    // viewers get neither the Orientation row nor the Aircraft page. The module status page is read only, so
    // viewers get it too.
    modulePanel = new ModulePanel(app);
    const displayDefs = [{
        label: "Lower Display",
        getValue: () => engineShown ? "Engine" : "HSI",
        action: changeLowerDisplay,
    }, {
        label: "Slip Cue",
        getValue: () => SLIP_CUES[slipCue],
        action: () => {
            const names = Object.keys(SLIP_CUES);
            slipCue = names[(names.indexOf(slipCue) + 1) % names.length];
            displaySettings.set('slip_cue', slipCue);
        },
    }, {
        label: "V-Speed Tags",
        getValue: () => vspeedTagsShown ? "On" : "Off",
        action: () => {
            vspeedTagsShown = !vspeedTagsShown;
            displaySettings.set('vspeed_tags', vspeedTagsShown);
        },
    }, {
        label: "Std Rate Marks",
        getValue: () => stdRateMarksShown ? "On" : "Off",
        action: () => {
            stdRateMarksShown = !stdRateMarksShown;
            displaySettings.set('std_rate_marks', stdRateMarksShown);
        },
    }];
    const aircraftDefs = [];
    if (!VIEW_ONLY) {
        orientationPanel = new OrientationPanel(app, sendCommand);
        displayDefs.push({
            label: "Orientation",
            getValue: () => {
                const o = dataObject.display && dataObject.display.orientation;
                return o ? o.replace('_', ' ') : '...';
            },
            action: () => orientationPanel.show(),
        });
        // The speeds that colour the speed tape, kept on the Pi; changed only on the ground
        airspeedLimitsPanel = new AirspeedLimitsPanel(app, sendCommand, AIRSPEED_LIMITS);
        aircraftDefs.push({
            label: "Airspeed Limits",
            getValue: () => speedsDiffer('airspeed') ? "Differ" : "",
            action: () => airspeedLimitsPanel.show(airspeedRibbon.limits),
        });
        vspeedsPanel = new AirspeedLimitsPanel(app, sendCommand, V_SPEEDS);
        aircraftDefs.push({
            label: "V-Speeds",
            getValue: () => speedsDiffer('vspeeds') ? "Differ" : "",
            action: () => vspeedsPanel.show(airspeedRibbon.vspeeds),
        });
        // The engine settings, in a menu of their own (as the round display's)
        const engineRow = (label, page) => {
            const panel = new AirspeedLimitsPanel(app, sendCommand, page);
            enginePanels.push(panel);
            return {
                label: label,
                getValue: () => speedsDiffer(page.group) ? "Differ" : "",
                action: () => panel.show(dataObject.aircraft && dataObject.aircraft[page.group]),
            };
        };
        // the points of a custom sender: only with the sender on Custom (settings: the group with the sender)
        const pointsRow = (page, settings) => {
            const row = engineRow("Custom Points", page);
            const used = () => speedsDiffer(page.group) ||
                (dataObject.aircraft && dataObject.aircraft[settings] && dataObject.aircraft[settings].sender === 'custom');
            return {
                label: row.label,
                getValue: () => used() ? row.getValue() : "Not used",
                action: () => { if (used()) row.action(); },
            };
        };
        const hoursPanel = new AirspeedLimitsPanel(app, sendCommand, ENGINE_HOURS);
        enginePanels.push(hoursPanel);
        const menuRow = (label, groups, rows) => {
            const overlay = new MenuOverlay(app, [], rows, label);
            return {
                label: label,
                getValue: () => groups.some(speedsDiffer) ? "Differ" : "",
                action: () => overlay.show(),
            };
        };
        aircraftDefs.push(menuRow("Engine", ENGINE_GROUPS, [
            menuRow("Engine Speed", ['engine_speed'], [
                engineRow("Limits", ENGINE_SPEED),
                engineRow("Sensors and Gauge", ENGINE_SENSORS),
            ]),
            menuRow("Oil Pressure", ['oil_pressure', 'oil_pressure_points'], [
                engineRow("Limits", OIL_PRESSURE),
                engineRow("Sender and Gauge", OIL_P_SENDER),
                pointsRow(OIL_P_POINTS, 'oil_pressure'),
            ]),
            menuRow("Oil Temperature", ['oil_temperature', 'oil_temperature_points'], [
                engineRow("Limits", OIL_TEMPERATURE),
                engineRow("Cold Oil", COLD_OIL),
                engineRow("Sender and Gauge", OIL_T_SENDER),
                pointsRow(OIL_T_POINTS, 'oil_temperature'),
            ]),
            menuRow("Cylinders", ['cylinders'], [
                engineRow("Limits", CYLINDER_LIMITS),
                engineRow("EGT Probes", EGT_PROBES),
                engineRow("CHT Probes", CHT_PROBES),
                engineRow("Lean Mode", LEAN_MODE),
            ]),
            menuRow("Volts, Amps, MAP", ['electrical'], [
                engineRow("Volts", VOLTS),
                engineRow("Alternator", ALTERNATOR),
                engineRow("Amps", AMPS),
                engineRow("Amps Sensor", AMPS_SENSOR),
                engineRow("Manifold Pressure", MANIFOLD),
            ]),
            engineRow("Fuel", FUEL),
            menuRow("Times", ['times'], [
                engineRow("Hours and Oil Change", TIMES),
                { label: "Set Engine Hours", getValue: () => "", action: () => hoursPanel.show(hoursSetting(dataObject.engine)) },
            ]),
            engineRow("Units", UNITS),
        ]));
        clockPanel = new AirspeedLimitsPanel(app, sendCommand, CLOCK);
        aircraftDefs.push({
            label: "Clock",
            getValue: () => speedsDiffer('clock') ? "Differ" : "",
            action: () => clockPanel.show(dataObject.aircraft && dataObject.aircraft.clock),
        });
    }
    const displayOverlay = new MenuOverlay(app, [], displayDefs, "Display Setup");
    const actionDefs = [{
        label: "Display",
        getValue: () => "",
        action: () => displayOverlay.show(),
    }];
    if (aircraftDefs.length > 0) {
        const aircraftOverlay = new MenuOverlay(app, [], aircraftDefs, "Aircraft");
        actionDefs.push({
            label: "Aircraft",
            getValue: () => "",
            action: () => aircraftOverlay.show(),
        });
    }
    actionDefs.push({
        label: "Modules",
        getValue: () => {
            let notOk = 0;
            for (const name of ['imu', 'air', 'gps']) {
                const modules = dataObject.modules;
                if (describeModule(name, modules ? modules[name] : undefined).level !== 'ok') notOk++;
            }
            return notOk === 0 ? 'all OK' : notOk + ' not OK';
        },
        action: () => modulePanel.show(),
    });
    actionDefs.push({
        label: "Maintenance",
        getValue: () => "",
        action: () => maintenanceOverlay.show(),
    });

    menuOverlay = new MenuOverlay(app, [], actionDefs, 'Menu', 'Close');

    const menuCallback = {
        addContainer() {
            menuOverlay.toggle();
        }
    };

    // Menu button — lower right corner, between ribbon bottom and canvas edge
    let btnMargin = 1;
    let btnHeight = 40 - 2 * btnMargin;  // 38px
    let btnWidth = 90;
    softButtons = new SoftButtons(app, menuCallback, {
        x: x - btnWidth - btnMargin,
        y: y - 40 + btnMargin,
        width: btnWidth,
        height: btnHeight
    });

    // Create debug text for turn rate (commented out - uncomment to debug)
    // let turnRateTextStyle = new TextStyle({
    //     fontFamily: 'Tahoma',
    //     fontSize: '20px',
    //     fill: "white",
    //     fontWeight: "normal"
    // });
    // turnRateDebugText = new Text({
    //     text: "TR: 0.0",
    //     style: turnRateTextStyle
    // });
    // turnRateDebugText.position.set(10, app.screen.height - 60);
    // app.stage.addChild(turnRateDebugText);

    // ------------------------------------------------------------------------
    // Failure flags (red X), covers for failed tapes and the annunciator strip.
    // They are created after the instruments so they are drawn over them.
    // The area of each tape is the area of its ribbon (see the ribbons above).
    // ------------------------------------------------------------------------
    const tapeTop = 70;                 // the ribbons start 70 pixels from the top ...
    const tapeHeight = y - 140;         // ... and are y - 140 pixels tall
    asiCover = createCover(app, 0, tapeTop, 90, tapeHeight);
    altCover = createCover(app, x - 125, tapeTop, 90, tapeHeight);
    vsiCover = createCover(app, x - 35, 40, 35, y - 80);

    asiFlag = new FailureFlag(app, 0, tapeTop, 90, tapeHeight, 'IAS');   // IAS, as the GI 275 (and the round backup EFIS)
    // the V-speeds listed over the failed speed tape, above the OAT box (it covers the tape's last 23 pixels)
    airspeedRibbon.createVSpeedList(app, 0, tapeTop + tapeHeight - 23);
    altFlag = new FailureFlag(app, x - 125, tapeTop, 90, tapeHeight, 'ALT');
    vsiFlag = new FailureFlag(app, x - 35, 40, 35, y - 80, '');
    attFlag = new FailureFlag(app, 90, tapeTop, x - 90 - 125, tapeHeight, 'ATT');
    alignFlag = new FailureFlag(app, 90, tapeTop, x - 90 - 125, tapeHeight, 'ALIGNING',
                                { cross: false, colour: FAILURE_LOOK.cautionColour });
    hdgFlag = new FailureFlag(app, x / 2 - 60, 0, 120, 40, 'HDG');
    turnFlag = new FailureFlag(app, x / 2 - 108, y - 19 - 8, 216, 16, '');

    // The annunciators stack upward from just above the slip/skid ball (ball centre is 50 pixels
    // from the bottom, ball and tube about 22 pixels tall)
    // The widest line may use the space between the two tapes (90 pixels on the left, 125 on the right).
    annunciators = new Annunciators(app, y - 50 - 22, x - 90 - 125);
    // ENGINE touched: the engine page, and its alarms are acknowledged
    annunciators.onTouch = (text) => {
        if (text !== 'ENGINE' || engineShown) return;
        changeLowerDisplay();
        sendCommand({ engine_ack: true });
    };

    // New speeds from the round display (speeds_can.py)
    settingsNotice = new SettingsNotice(app, x / 2, y / 2 + 60);

    // The upper knob's items, clockwise round the flight display from the QNH at the lower right, where it rests: a turn
    // clockwise moves the selection clockwise. The round display has the same order, with its time where the Menu is here
    userInput.registerCallback(qnhDisplay);
    userInput.registerCallback(softButtons);              // the Menu button: a push opens it
    userInput.registerCallback(brightness);
    // (the heading bug only while the lower knob cannot set it: the engine page is showing, or a knob has failed)
    userInput.registerCallback(headingBugItem.handle(),
        () => engineShown || dataObject.knob_ok === false || dataObject.qnh_knob_ok === false);
    userInput.registerCallback(pitchOffset);              // the aircraft symbol's pitch offset
    userInput.registerCallback(altitudeDisplay);
    userInput.registerCallback(selectedAltitudeDisplay);  // the altitude bug (was the tape and its pop-up box)

    app.ticker.add(delta => DisplayUpdateLoop(delta));
}

// ----------------------------------------------------------------------------
// --- Update called by ticker to update the display                        ---
// ----------------------------------------------------------------------------


function DisplayUpdateLoop(delta) {

    // Work out which instruments can be trusted from the server's facts. A value that cannot be
    // trusted never reaches its instrument: the instrument is hidden or blanked and a red X is
    // drawn over it (see instrumentStatus.mjs).
    instrumentStatus.update(dataObject, Date.now());
    const valid = instrumentStatus.valid;
    updateFailureDisplay(instrumentStatus);

    useUnits(dataObject.aircraft && dataObject.aircraft.units);

    // Data arrives in NED frame from Arduino, no corrections needed here
    if (valid.attitude) {
        attitudeIndicator.pitch = dataObject.pitch;
        attitudeIndicator.roll = dataObject.roll;
    }
    if (valid.acceleration) {
        attitudeIndicator.slip = slipBallIndicator.angle = slipAngle(dataObject.accy, dataObject.accz);
    }
    if (valid.altitude) {
        altitudeWheel.value = dataObject.altitude;
        // //qnhDisplay.value = globalThis.qnh; // dataObject.qnh; // Don't update from json
        altimeter_ribbon.value = dataObject.altitude;
    }
    // //vsiDisplay.value = dataObject.vsi;
    // //testAirspeedDisplay.value = dataObject.airspeed;
    if (TEST_AIRSPEED_SWEEP) {
        // TEST: Sweep airspeed 0→200→0 to verify color bands
        testAirspeed += testAirspeedDir * 0.3;
        if (testAirspeed >= 200) testAirspeedDir = -1;
        if (testAirspeed <= 0) testAirspeedDir = 1;
        airspeedWheel.value = testAirspeed;
        airspeedRibbon.value = testAirspeed;
    } else if (valid.airspeed) {
        airspeedWheel.value = dataObject.airspeed;
        airspeedRibbon.value = dataObject.airspeed;
    }
    // Airspeed limits kept on the Pi (aircraft_settings.py); the tape keeps its defaults until they arrive
    airspeedRibbon.setLimits(dataObject.aircraft && dataObject.aircraft.airspeed);
    const shownAirspeed = TEST_AIRSPEED_SWEEP ? testAirspeed : (valid.airspeed ? dataObject.airspeed : null);
    airspeedRibbon.updateTrend(shownAirspeed, Date.now() / 1000);
    airspeedWheel.alert = airspeedRibbon.overspeedLevel(shownAirspeed);
    // V-speed tags kept on the Pi too; with no airspeed they are listed at the foot of the tape instead
    airspeedRibbon.setVSpeeds(dataObject.aircraft && dataObject.aircraft.vspeeds);
    pitchOffset.fromServer(dataObject.aircraft && dataObject.aircraft.attitude);
    airspeedRibbon.updateTags(shownAirspeed, vspeedTagsShown);
    if (valid.vsi) {
        vsiIndicator.value = dataObject.vsi;
    }
    // Temporary test - uncomment to test VSI indicator
    // vsiIndicator.value = 500; // Test with 500 fpm climb

    // without them the first click of a bug that is not set does nothing
    headingIndicator.headingValid = valid.heading;
    selectedAltitudeDisplay.validity.altitude = valid.altitude;
    if (valid.heading) {
        headingIndicator.value = dataObject.yaw;
        hsi.heading = dataObject.yaw;
    }
    for (const bug of sharedBugs) bug.update(dataObject.bugs, performance.now());
    hsi.headingBug = headingIndicator.bugValue;     // one heading bug on both instruments, set on the PFD's box
    // What the HSI shows from the GPS (ground speed and track, cross track, TO/FROM, the waypoint readout)
    // is only shown while the GPS position can be trusted; otherwise it is hidden or shows ---
    hsi.gpsValid = valid.gps;
    // The compass rose is magnetic, so the track diamond uses the GPS module's magnetic track
    // (true track corrected with its WMM2025 declination), not the true track (ISSUES.md #15)
    const trackWorthDrawing = valid.gps && dataObject.gps_speed !== undefined && dataObject.gps_speed !== null &&
                              dataObject.gps_speed >= TRACK_MIN_SPEED_KT;
    hsi.trackUsable = trackWorthDrawing;
    if (trackWorthDrawing && dataObject.mag_track !== undefined && dataObject.mag_track !== null) {
        hsi.groundTrack = dataObject.mag_track;
    }
    // the same track on the PFD's heading tape (G5 2.1.5), under the same rules as the HSI's diamond
    headingIndicator.track = (trackWorthDrawing && dataObject.mag_track !== undefined) ? dataObject.mag_track : null;
    hsi.groundSpeed = (valid.gps && dataObject.gps_speed !== undefined) ? dataObject.gps_speed : null;
    // The wind: ground vector (GS, magnetic track) - air vector (TAS, magnetic heading), averaged; none without a
    // trusted magnetic heading (not gyro only), TAS and GPS (see windEstimate.mjs)
    hsi.wind = windEstimate.update({
        groundSpeed: dataObject.gps_speed,
        track: dataObject.mag_track,
        tas: tasDisplay.trueAirSpeedValue,
        heading: dataObject.yaw,
        inputsValid: valid.gps && valid.trueAirspeed && valid.heading && !instrumentStatus.heading.flag,
        turnRate: valid.turnRate ? dataObject.turn_rate : null,
        dt: delta.deltaMS / 1000.0,
    });

    // The GPS receiver's own status box (fix type, satellites, HDOP, VDOP) follows the module and its NMEA data
    if (valid.gpsStatus && dataObject.gps_fix_quality !== undefined) {
        hsi.gpsFixQuality = dataObject.gps_fix_quality;
        hsi.gpsFixType = dataObject.gps_fix_3d;
        hsi.gpsSatellites = dataObject.gps_satellites;
        hsi.gpsHdop = dataObject.gps_hdop;
        hsi.gpsVdop = dataObject.gps_vdop;
        hsi.gpsDeclination = dataObject.gps_declination;
    } else {
        hsi.gpsFixQuality = null;
        hsi.gpsFixType = null;
        hsi.gpsSatellites = null;
        hsi.gpsHdop = null;
        hsi.gpsVdop = null;
        hsi.gpsDeclination = null;
    }
    // the CDI's full scale: the server's automatic one, or the pilot's choice it keeps (before the deviation)
    hsi.cdiAutoScale = valid.gps ? dataObject.cdi_auto_nm : null;
    hsi.cdiScaleSetting = dataObject.controller_state ? dataObject.controller_state.cdi_scale : undefined;
    if (valid.gps && dataObject.xtrack !== undefined && dataObject.xtrack !== null) {
        hsi.courseDeviation = dataObject.xtrack;
    }
    hsi.toFrom = (valid.gps && dataObject.to_from !== undefined) ? dataObject.to_from : null;
    if (dataObject.dtk !== undefined && dataObject.dtk !== null) {
        hsi.desiredTrack = dataObject.dtk;
    } else {
        hsi.desiredTrack = null;
    }
    if (valid.gps && dataObject.dist !== undefined && dataObject.dist !== null) {
        hsi.waypointDistance = dataObject.dist;
    } else {
        hsi.waypointDistance = null;
    }
    // the bearing pointer: straight at the active waypoint (magnetic), only with a trusted GPS position
    hsi.bearing = (valid.gps && dataObject.bearing !== undefined) ? dataObject.bearing : null;
    if (valid.gps && dataObject.wpt_id !== undefined && dataObject.wpt_id !== null) {
        hsi.waypointId = dataObject.wpt_id;
    } else {
        hsi.waypointId = null;
    }
    if (dataObject.route_waypoints !== undefined) {
        routeOverlay.update(dataObject.route_waypoints, dataObject.active_leg, dataObject.direct_to_active);
        // Show notification dot when route loads/changes or active leg changes
        const routeLen = dataObject.route_waypoints ? dataObject.route_waypoints.length : 0;
        if (routeLen !== _lastRouteLen || dataObject.active_leg !== _lastActiveLeg) {
            if (routeLen > 0) routeBtn.showNotification();
            _lastRouteLen = routeLen;
            _lastActiveLeg = dataObject.active_leg;
        }
    }

    // Update turn rate using spring-mass-damper model (simulates gyro inertia)
    if (!valid.turnRate) {
        // start again from zero when the turn rate comes back
        smoothedTurnRate = 0.0;
        turnRateVelocity = 0.0;
    }
    else if (dataObject.turn_rate !== undefined && dataObject.turn_rate !== null) {
        // dt from PixiJS ticker (seconds)
        var dt = delta.deltaMS / 1000.0;

        // Spring-mass-damper: F = -spring*(position - target) - damping*velocity
        var acceleration = -turnRateSpring * (smoothedTurnRate - dataObject.turn_rate)
                           - turnRateDamping * turnRateVelocity;
        turnRateVelocity += acceleration * dt;
        smoothedTurnRate += turnRateVelocity * dt;

        // Update turn rate indicator bar
        turnRateIndicator.update(smoothedTurnRate);

        // Show both raw and filtered values for comparison (commented out - uncomment to debug)
        // turnRateDebugText.text = "TR Raw: " + dataObject.turn_rate.toFixed(2) +
        //                          " | Gyro: " + smoothedTurnRate.toFixed(2);
    }

    if (dataObject.gps_speed != null) {
        speedDisplay.groundSpeed = dataObject.gps_speed;
    }
    if (dataObject.true_airspeed != null) {
        tasDisplay.trueAirSpeed = dataObject.true_airspeed;
    }
    speedDisplay.validity.gs = valid.gps;
    speedDisplay.update();
    tasDisplay.validity.tas = valid.trueAirspeed;
    tasDisplay.update();
    // standard-rate bank marks on the bank arc from the TAS (G5 review feature 13)
    attitudeIndicator.standardRateTas = (stdRateMarksShown && valid.trueAirspeed) ? tasDisplay.trueAirSpeedValue : null;

    if (dataObject.oat != null) {
        oatDisplay.temperature = dataObject.oat;
    }
    // The server counts the clock on from the last GPS time; dashes before the first one, and with no server
    const clockKnown = instrumentStatus.linkOk && dataObject.tm_hour != null && dataObject.tm_min != null;
    const utc = { hour: clockKnown ? dataObject.tm_hour : null, minute: clockKnown ? dataObject.tm_min : null };
    utcDisplay.timeHour = utc.hour;
    utcDisplay.timeMinute = utc.minute;
    oatDisplay.validity.temperature = valid.oat;
    oatDisplay.update();
    utcDisplay.update();
    const clock = dataObject.aircraft && dataObject.aircraft.clock;
    localDisplay.container.visible = hasLocalTime(clock);
    if (localDisplay.container.visible) {
        const local = localTime(utc, clock);
        localDisplay.timeHour = local ? local.hour : null;
        localDisplay.timeMinute = local ? local.minute : null;
        localDisplay.update();
    }

    // (lean mode goes on while the HSI is showing)
    enginePages.update(dataObject.engine, dataObject.aircraft && dataObject.aircraft.cylinders, performance.now());
    if (engineShown) {
        const testData = engineParam && engineParam !== 'live';
        const view = testData ? (ENGINE_TEST_DATA[engineParam] || ENGINE_TEST_DATA.cruise)
                              : engineView(dataObject.engine, valid.oat ? dataObject.oat : null, dataObject.aircraft, utc);
        enginePages.alertCount = view.alerts.length;
        engineDisplay.update(view, Date.now(), enginePages.view(performance.now()));
    }

    altitudeDisplay.gpsAltitude = dataObject.gps_altitude;
    if (dataObject.static_pressure != null) {
        altitudeDisplay.staticPressure = dataObject.static_pressure;
    }
    if (dataObject.oat != null) {
        altitudeDisplay.temperature = dataObject.oat;
    }
    altitudeDisplay.validity.gps = valid.gps;
    altitudeDisplay.validity.pressure = valid.staticPressure;
    altitudeDisplay.validity.density = valid.densityAltitude;
    altitudeDisplay.update();

    // Altitude alerting on the selected altitude box (G5 2.1.3.2)
    selectedAltitudeDisplay.updateAlert(valid.altitude ? dataObject.altitude : null, Date.now() / 1000);

    //magnetometerCalibrate.plotPoint(dataObject.magx,dataObject.magy,dataObject.magz);
    
    // The server's orientation facts drive the choose / confirm / Keep panels (controller only)
    if (orientationPanel) orientationPanel.update(dataObject.display);

    // The airspeed limits page (when it is open): the ground rule, the server's answer to a save, and the round
    // display's speeds when they differ
    for (const panel of [airspeedLimitsPanel, vspeedsPanel, clockPanel, ...enginePanels]) {
        if (panel) {
            const group = panel.page.group;
            panel.update(valid.airspeed ? dataObject.airspeed : null,
                         valid.gps ? dataObject.gps_speed : null, dataObject.aircraft_save,
                         dataObject.aircraft && dataObject.aircraft[group],
                         dataObject.aircraft_sharing && dataObject.aircraft_sharing[group], dataObject.engine, utc);
        }
    }
    settingsNotice.update(dataObject.aircraft_sharing && dataObject.aircraft_sharing.notice, isAirborne(valid));

    // The module status page (when it is open)
    modulePanel.update(dataObject.modules, dataObject.efis);

    // Controller, first pass after a (re)load: adopt the server's remembered values
    if (!VIEW_ONLY && !restoredFromServer) {
        if (!gotFirstMessage) return;       // nothing to send until we know them
        const cs = dataObject.controller_state;
        if (cs && typeof cs.qnh === 'number') {
            qnhDisplay.value = cs.qnh;
            last_qnh = qnhDisplay.value;
        }
        if (cs && typeof cs.brightness === 'number') {
            brightness.value = cs.brightness;
            last_brightness = brightness.value;
        }
        restoredFromServer = true;
    }

    // Not set / baro mismatch look of the QNH (from the server's qnh_set and qnh_mismatch)
    qnhDisplay.setStatus(dataObject.qnh_set === false, dataObject.qnh_mismatch === true, Date.now() / 1000);

    // Viewer: show the Pi's QNH and brightness; do not run the encoder or send anything
    if (VIEW_ONLY) {
        const cs = dataObject.controller_state;
        if (cs && typeof cs.qnh === 'number') qnhDisplay.value = cs.qnh;
        if (cs && typeof cs.brightness === 'number') brightness.value = cs.brightness;
        return;
    }

    // QNH sync (long press while the QNH is being changed): only on the ground, where GPS altitude stands in for
    // field elevation; in the air the temperature error makes a GPS-matched setting differ from the area's QNH.
    qnhDisplay.syncTarget = groundQnhFromGps(valid);

    // // Process any change in the user input encoder
    // (the upper knob's values are the qnh_ ones: it was the QNH's only. It first: when it stops answering it leaves
    // what was being changed, and the lower one then works its items)
    const pushKnown = !knobGap && Date.now() - lastMessageAt < KNOB_MESSAGE_GAP_MS;
    knobGap = false;
    userInput.processState(dataObject.qnh_position, pushKnown ? dataObject.qnh_pressed : null, dataObject.qnh_knob_ok);
    lowerKnob.engineShown = engineShown;
    lowerKnob.standIn = dataObject.qnh_knob_ok === false ? userInput : null;
    lowerKnob.processState(dataObject.position, pushKnown ? dataObject.pressed : null, dataObject.knob_ok);

    current_time_millis = Date.now();

    // The pilot has been to the 29.92 of power-up and left it: that is the QNH (again until the server has it)
    if (qnhDisplay.accepted && current_time_millis > last_qnh_accept + SEND_PERIOD) {
        last_qnh_accept = current_time_millis;
        sendCommand({ qnh_accept: true });
    }

    // Follow the QNH the server holds (set from the bus or by another device), unless the person is turning the dial.
    // Set last_qnh when adopting so an adopted value is not sent back as if the person had changed it.
    const sharedQnh = dataObject.controller_state ? dataObject.controller_state.qnh : undefined;
    const qnhChanged = qnhDisplay.value != last_qnh;
    if (qnhChanged) last_qnh_user_change = current_time_millis;
    if (!qnhChanged && typeof sharedQnh === 'number' && sharedQnh != qnhDisplay.value &&
        current_time_millis > last_qnh_user_change + QNH_USER_HOLD) {
        qnhDisplay.value = sharedQnh;
        last_qnh = qnhDisplay.value;
    }

    // Send to python using the websocket and json. The QNH goes only when the person changes it; the rest
    // (brightness, ticker) also goes about once a second.
    if (qnhChanged ||
        current_time_millis > send_timestamp + SEND_PERIOD ||
        brightness.value != last_brightness) {

        last_qnh = qnhDisplay.value;
        last_brightness = brightness.value;
        send_timestamp = current_time_millis;

        // Extract values safely to avoid circular references
        // qnhValue is in inHg × 100 format (e.g., 2992 = 29.92 inHg)
        var qnhValue = 2992; // default value (29.92 inHg × 100)
        var tickerValue = 0;   // default value
        var brightnessValue = 100; // default value
        
        try {
            // Safely extract qnh value (qnhDisplay.value returns inHg × 100 format)
            if (qnhDisplay && typeof qnhDisplay.value === 'number') {
                qnhValue = qnhDisplay.value;
            }
            
            // Safely extract ticker value
            if (typeof delta === 'number') {
                tickerValue = delta;
            }
            
            // Safely extract brightness value
            if (brightness && typeof brightness.value === 'number') {
                brightnessValue = brightness.value;
            }
        } catch (e) {
            console.warn("Error extracting values:", e);
        }
        
        // Create a clean object with only primitive values
        // Note: qnh is in inHg × 100 format (e.g., 2992 = 29.92 inHg)
        var obj = {
            ticker: tickerValue,
            brightness: brightnessValue
        };
        if (qnhChanged) obj.qnh = qnhValue;

        try {
            var json = JSON.stringify(obj);
        } catch (error) {
            console.error("JSON.stringify error:", error);
            console.log("Object being serialized:", obj);
            // Fallback to a simple object if serialization fails
            // Note: qnh is in inHg × 100 format (2992 = 29.92 inHg)
            var json = JSON.stringify({ticker: 0, brightness: 100});
        }
        if (myWebSocket.readyState == 1) {
            myWebSocket.send("json" + json);}
    }

}

// ----------------------------------------------------------------------------
// --- QNH from GPS altitude, on the ground only                             ---
// ----------------------------------------------------------------------------

const QNH_SYNC_MAX_AIRSPEED_KT = 35;    // on the ground: airspeed below this (or, without airspeed, GS below the next)
const QNH_SYNC_MAX_GS_KT = 30;
const QNH_SYNC_MAX_VDOP = 2.5;          // GPS vertical quality needed
const QNH_SYNC_MIN = 2800;              // inHg x 100, the QNH range; a result outside it means bad data
const QNH_SYNC_MAX = 3100;

/**
 * The QNH (inHg x 100) that makes the altitude read the GPS altitude, or null when a sync is not allowed: in the
 * air, without a 3D fix with VDOP up to QNH_SYNC_MAX_VDOP, or without static pressure. Same formula as the AIR
 * module (AIR_Module.ino): h = 145442.16 * ((QNH / 2992)^0.190263 - (P / 1013.25)^0.190263), solved for QNH.
 */
function groundQnhFromGps(valid) {
    let onGround;
    if (valid.airspeed && typeof dataObject.airspeed === 'number') {
        onGround = dataObject.airspeed < QNH_SYNC_MAX_AIRSPEED_KT;
    } else {
        onGround = valid.gps && typeof dataObject.gps_speed === 'number' && dataObject.gps_speed < QNH_SYNC_MAX_GS_KT;
    }
    if (!onGround) return null;
    if (!valid.gps || !valid.staticPressure || dataObject.gps_fix_3d !== 3) return null;
    if (typeof dataObject.gps_vdop !== 'number' || dataObject.gps_vdop > QNH_SYNC_MAX_VDOP) return null;
    if (typeof dataObject.gps_altitude !== 'number' || typeof dataObject.static_pressure !== 'number') return null;

    const pressureHpa = dataObject.static_pressure / 10;       // sent as hPa x 10
    const k = 0.190263;
    const qnh = 2992 * Math.pow(dataObject.gps_altitude / 145442.16 + Math.pow(pressureHpa / 1013.25, k), 1 / k);
    const rounded = Math.round(qnh);
    return (rounded >= QNH_SYNC_MIN && rounded <= QNH_SYNC_MAX) ? rounded : null;
}

// ----------------------------------------------------------------------------
// --- Failure display                                                       ---
// ----------------------------------------------------------------------------

/**
 * Create a hidden rectangle that blanks a failed tape (airspeed, altitude)
 */
function createCover(app, x, y, width, height) {
    const cover = new Graphics();
    cover.rect(x, y, width, height);
    cover.fill({ color: FAILURE_LOOK.coverColour });
    cover.visible = false;
    app.stage.addChild(cover);
    return cover;
}

/** True while a group of the aircraft's speeds is not the same as the round display's (speeds_can.py) */
function speedsDiffer(group) {
    return !!(dataObject.aircraft_sharing && dataObject.aircraft_sharing[group]);
}

/** Above 30 kt by the airspeed or the GPS (as airspeedLimitsPanel.mjs) */
function isAirborne(valid) {
    return (valid.airspeed && dataObject.airspeed > 30) || (valid.gps && dataObject.gps_speed > 30);
}

/**
 * Show the failure flags, blank the failed instruments and draw the annunciators
 * @param {InstrumentStatus} status what can be trusted and what to announce
 */
function updateFailureDisplay(status) {
    const valid = status.valid;

    attitudeIndicator.failed = !valid.attitude;
    attitudeIndicator.slipSkidGraphics.visible = valid.attitude && valid.acceleration && slipCue !== 'ball';
    attFlag.shown = !valid.attitude && !status.aligning;
    alignFlag.shown = status.aligning;      // the IMU is starting: not a failure (G5 1.3)

    asiCover.visible = !valid.airspeed;
    airspeedWheel.visible = valid.airspeed;
    asiFlag.shown = !valid.airspeed;
    altCover.visible = !valid.altitude;
    altitudeWheel.visible = valid.altitude;
    altFlag.shown = !valid.altitude;

    vsiIndicator.container.visible = valid.vsi;
    vsiCover.visible = !valid.vsi;
    vsiFlag.shown = !valid.vsi;

    turnRateIndicator.container.visible = valid.turnRate;
    turnFlag.shown = !valid.turnRate && !status.aligning;

    slipBallIndicator.container.visible = valid.acceleration && slipCue !== 'trapezoid';

    // heading: the gyro-only heading stays visible but dimmed under its X, then is blanked
    const heading = status.heading;
    headingIndicator.headingContainer.visible = heading.show;
    headingIndicator.headingContainer.alpha = heading.dim ? FAILURE_LOOK.headingDimAlpha : 1.0;
    hdgFlag.shown = heading.flag;
    hsi.setHeadingDisplay(heading.show, heading.dim ? FAILURE_LOOK.headingDimAlpha : 1.0);
    hsiFlag.shown = heading.flag;

    // With the HSI showing, an engine alarm is a red ENGINE and a caution, a failed sender or the RDAC lost an amber
    // one (the round display's EFIS page does the same); the engine page shows the details. The red one flashes until
    // the alarms are acknowledged
    const annunciations = status.annunciations.slice();
    const engine = dataObject.engine;
    if (!engineShown && engine) {
        if (engine.alert_level == 2) {
            const firstCaution = annunciations.findIndex((item) => item.level === CAUTION);
            annunciations.splice(firstCaution < 0 ? annunciations.length : firstCaution, 0,
                                 { text: 'ENGINE', level: WARNING, flash: !!engine.unacknowledged });
        } else if (engine.alert_level == 1 || engine.data_fault) {
            annunciations.push({ text: 'ENGINE', level: CAUTION });
        }
    }
    // The speeds were changed here and on the round display while apart: to be chosen in the Menu, on the ground
    if (['airspeed', 'vspeeds', ...ENGINE_GROUPS].some(speedsDiffer) && !isAirborne(valid)) {
        annunciations.push({ text: 'SETTINGS DIFFER', level: CAUTION });
    }
    annunciators.update(annunciations, Date.now());
}

// ----------------------------------------------------------------------------
// --- Aircraft Indicator                                        ---
// ----------------------------------------------------------------------------

function AircraftIndicator(app){

    let displayWidth = app.screen.width;
    let displayHeight = app.screen.height;

    let px4 = displayWidth/40;
    let px2 = displayWidth/25;  // offset to inside of large mark
    let px3 = displayWidth/30;

    // The wings run from the gap at the centre (1.5 * px4) out to px1. The wing used to end at
    // displayWidth/7; the wings are now shortened by WING_SHORTEN (a trial: 0.25 first, then 0.33,
    // about 5 pixels shorter again on the Pi's portrait canvas).
    const WING_SHORTEN = 0.33;
    const wingInner = 1.5 * px4;
    let px1 = wingInner + (displayWidth/7 - wingInner) * (1 - WING_SHORTEN); // outside of large mark

    let py1 = displayHeight/8;  // Not Used
    let py2 = displayHeight/40; // height of verticals

    let aircraftGraphics = new Graphics();

    aircraftGraphics.strokeStyle = {
        alignment: 0.5,
        alpha: 1,
        cap: "round",
        join: "round",
        color: 0x000000,
        width: 8,
    }

    // 90 on left
    aircraftGraphics.moveTo(-px1 , 0);
    aircraftGraphics.lineTo(-1.5 * px4, 0);
    aircraftGraphics.lineTo(-1.5 * px4, py2);

    // 90 on right
    aircraftGraphics.moveTo(px1,0);//2 * px4 , 0);
    aircraftGraphics.lineTo(1.5 * px4, 0);
    aircraftGraphics.lineTo(1.5 * px4, py2);

    aircraftGraphics.stroke();

    // draw yellow foreground
    aircraftGraphics.strokeStyle = {
        alignment: 0.5,
        alpha: 1,
        cap: "round",
        join: "round",
        color: 0xFFFF00,
        width: 4,
    }

    aircraftGraphics.moveTo(-px1 , 0);
    aircraftGraphics.lineTo(-1.5 * px4, 0);
    aircraftGraphics.lineTo(-1.5 * px4, py2);

    aircraftGraphics.moveTo(px1, 0);
    aircraftGraphics.lineTo(1.5 * px4, 0);
    aircraftGraphics.lineTo(1.5 * px4, py2);

    aircraftGraphics.stroke();

    // draw yellow Dot
    aircraftGraphics.strokeStyle = {
        alignment: 0.0,
        alpha: 1,
        cap: "round",
        join: "round",
        color: 0x000000,
        width: 2,
    }
    aircraftGraphics.fillStyle = {
        alpha: 1,
        color: 0xFFFF00,
    }

    aircraftGraphics.circle(0,0,3);

    aircraftGraphics.stroke();
    aircraftGraphics.fill();

    aircraftGraphics.x = displayWidth/2;
    aircraftGraphics.y = displayHeight/2;

    app.stage.addChild(aircraftGraphics);

    // for the pitch offset (pitchOffset.mjs): the symbol, its size, and its knob outline
    this.graphics = aircraftGraphics;
    this.halfWidth = px1;
    this.depth = py2;

    // The symbol's shape in cyan, `edge` px wider than its black edge all round, to draw under it: the knob's
    // selected / editing line, tight round the wings and the dot
    this.outline = (edge) => {
        const outline = new Graphics();
        outline.moveTo(-px1, 0);
        outline.lineTo(-1.5 * px4, 0);
        outline.lineTo(-1.5 * px4, py2);
        outline.moveTo(px1, 0);
        outline.lineTo(1.5 * px4, 0);
        outline.lineTo(1.5 * px4, py2);
        outline.stroke({ width: 8 + 2 * edge, color: 0x00FFFF, cap: "round", join: "round" });
        outline.circle(0, 0, 5 + edge).fill({ color: 0x00FFFF });   // the dot: radius 3 and a 2 px black edge
        return outline;
    };

}
