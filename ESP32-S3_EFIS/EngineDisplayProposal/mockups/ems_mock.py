"""Mock-ups of the proposed round backup engine display (480 x 480), drawn
with the BackupEFIS fonts and colours (gfx.py). VERSION 1.0.0"""
import math
from gfx import *

VERSION = "1.0.0"
F7, F12, F18, B12, B18 = 'FreeSans7pt7b', 'FreeSans12pt7b', 'FreeSans18pt7b', 'FreeSansBold12pt7b', 'FreeSansBold18pt7b'
RULE = (70, 70, 74)
# Layout: top band (arcs), middle band (cylinders | oil), bottom row (volts, flight time, amps), annunciations
ARC_CY, ARC_R = 142, 80
RULE1, RULE2 = 184, 362
ROW_TOP, ROW_BOT = 370, 402
PILL_Y, DOTS_Y = 420, 471
EGT_BAR = hexc(0xBBBBBB)      # EGT bars in the tape grey (no colour zones below the red line)

# Limits in display units (Protocol/engine_conversions.yaml thresholds, converted to psi and F)
RPM = dict(lo=0, hi=4400, bands=[(800, 3800, GREEN), (3800, 4000, YELLOW)], red=4000)
MAP = dict(lo=10, hi=32, bands=[], red=None)
OILP = dict(lo=0, hi=80, bands=[(0, 10, RED), (10, 20, YELLOW), (20, 80, GREEN)])
OILT = dict(lo=100, hi=260, bands=[(160, 230, GREEN), (230, 241, YELLOW), (241, 260, RED)])
CHT_LO, CHT_RED, CHT_CAUTION = 100, 450, 421
EGT_LO, EGT_RED = 700, 1400

def deg(s, x, y, colour):
    """the degree sign: a small circle, as the sketch draws it"""
    s.d.ellipse([x - 2, y - 2, x + 2, y + 2], outline=colour)

#-----------------------------------------------------------------------------
# Arc gauge (RPM, MAP), as the GI 275's top band, in the EFIS colours
#-----------------------------------------------------------------------------
A0, A1 = 200, 340        # PIL angles (clockwise from 3 o'clock): 200 = lower left, 340 = lower right, over the top

def arc_xy(cx, cy, r, a):
    return cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a))

def arc_gauge(s, cx, cy, r, g, value, label, text, unit, state='normal'):
    ang = lambda v: A0 + (A1 - A0) * (min(max(v, g['lo']), g['hi']) - g['lo']) / (g['hi'] - g['lo'])
    box = [cx - r, cy - r, cx + r, cy + r]
    s.d.arc(box, A0, A1, fill=WHITE, width=2)                         # the scale line
    for lo, hi, col in g['bands']:                                     # colour bands just outside it
        s.d.arc([cx - r - 9, cy - r - 9, cx + r + 9, cy + r + 9], ang(lo), ang(hi), fill=col, width=8)
    if g.get('red'):
        a = ang(g['red'])
        s.line([arc_xy(cx, cy, r - 2, a), arc_xy(cx, cy, r + 13, a)], RED, 4)
    if value is not None:                                              # white pointer inside the line
        a = math.radians(ang(value))
        tip = (cx + (r - 3) * math.cos(a), cy + (r - 3) * math.sin(a))
        bx, by = cx + (r - 17) * math.cos(a), cy + (r - 17) * math.sin(a)
        px, py = -math.sin(a) * 7, math.cos(a) * 7
        pc = {'normal': WHITE, 'caution': AMBER, 'alarm': WARN}[state]
        s.d.polygon([tip, (bx + px, by + py), (bx - px, by - py)], fill=pc, outline=BLACK)
    s.text_centre(cx, cy - 26, label, F7, TAPE_GREY)
    # the value in a pointer box (white outline, as the EFIS airspeed and altitude boxes)
    w = 104
    fill, digits = {'normal': (BLACK, WHITE), 'caution': (AMBER, BLACK), 'alarm': (RED, WHITE)}[state]
    s.rbox(cx - w // 2, cy - 18, cx + w // 2, cy + 18, outline=WHITE, fill=fill, r=4, width=2)
    s.text_mid(cx - 8, cy, text, B18, digits)
    s.text(cx + w // 2 - 4 - font(F7).advance(unit), cy + 13, unit, F7, digits if state != 'normal' else TAPE_GREY)

#-----------------------------------------------------------------------------
# Horizontal strip gauge (oil pressure, oil temperature)
#-----------------------------------------------------------------------------
def strip_gauge(s, x0, x1, y, g, value, label, text, unit, state='normal', failed=False, flash_off=False):
    X = lambda v: x0 + (x1 - x0) * (min(max(v, g['lo']), g['hi']) - g['lo']) / (g['hi'] - g['lo'])
    s.text(x0, y - 22, label, F7, TAPE_GREY)
    s.rect(x0, y, x1, y + 1, WHITE)                                    # the scale line
    for lo, hi, col in g['bands']:
        s.rect(int(X(lo)), y + 3, int(X(hi)), y + 10, col)
    s.rect(x0, y - 4, x0 + 1, y + 10, WHITE); s.rect(x1 - 1, y - 4, x1, y + 10, WHITE)   # end ticks
    vx0 = x1 + 10
    if failed:
        s.text(vx0 + 8, y + 12, '---', F18, WHITE)
        s.line([(x0, y - 12), (x1, y + 14)], FAIL_X, 3); s.line([(x0, y + 14), (x1, y - 12)], FAIL_X, 3)
        return
    xv = X(value)
    pc = {'normal': WHITE, 'caution': AMBER, 'alarm': WARN}[state]
    s.d.polygon([(xv, y - 1), (xv - 7, y - 13), (xv + 7, y - 13)], fill=pc, outline=BLACK)
    # the value: plain white normally; black on amber (caution) or white on red (alarm), as the EFIS Vne box
    w = 78
    if state != 'normal':
        s.rbox(vx0, y - 24, vx0 + w, y + 12, outline=None, fill=AMBER if state == 'caution' else RED, r=4)
    digits = BLACK if state == 'caution' else WHITE
    if not flash_off:
        s.text_right(vx0 + w - 4, y + 7, text, B18, digits)
    s.text_right(vx0 + w - 4, y + 25, unit, F7, TAPE_GREY)

#-----------------------------------------------------------------------------
# Cylinder bars: EGT (grey) and CHT (green) side by side for each cylinder.
# The scales are set so the EGT red line (1400 F) and the CHT red line
# (450 F) are at the same height: one dashed red line serves both.
#-----------------------------------------------------------------------------
def cylinder_bars(s, x0, x1, top, bottom, egt, cht, egt_max, cht_max, failed=(), bar_w=15, gap=3, numbers_y=None, hot_cht=None):
    red_y = top + 10
    Ycht = lambda v: bottom - (bottom - red_y) * (v - CHT_LO) / (CHT_RED - CHT_LO)
    Yegt = lambda v: bottom - (bottom - red_y) * (v - EGT_LO) / (EGT_RED - EGT_LO)
    n = len(egt); pair = (x1 - x0) / n
    for x in range(x0, x1, 8):                                          # dashed red line
        s.rect(x, red_y, x + 4, red_y + 1, RED)
    yc = int(Ycht(CHT_CAUTION))
    for x in range(x0 + 4, x1, 8):                                      # dashed yellow CHT caution line
        s.rect(x, yc, x + 2, yc, YELLOW)
    for i in range(n):
        px = int(x0 + i * pair + (pair - 2 * bar_w - gap) / 2)
        cx = px + bar_w + gap
        if i in failed:
            s.rect(px, red_y + 2, cx + bar_w, bottom, COVER)
            s.line([(px, red_y + 4), (cx + bar_w, bottom)], FAIL_X, 3); s.line([(px, bottom), (cx + bar_w, red_y + 4)], FAIL_X, 3)
        else:
            s.rect(px, int(Yegt(egt[i])), px + bar_w - 1, bottom, EGT_BAR)
            c = cht[i]
            col = RED if c >= CHT_RED else YELLOW if c >= CHT_CAUTION else GREEN
            s.rect(cx, int(Ycht(c)), cx + bar_w - 1, bottom, col)
            # white tick at the highest value reached this flight (as the Blaze)
            s.rect(px, int(Yegt(egt_max[i])) - 3, px + bar_w - 1, int(Yegt(egt_max[i])) - 2, WHITE)
            s.rect(cx, int(Ycht(cht_max[i])) - 3, cx + bar_w - 1, int(Ycht(cht_max[i])) - 2, WHITE)
        if numbers_y:
            mid = (px + cx + bar_w) // 2
            if hot_cht == i:
                s.rbox(mid - 9, numbers_y - 15, mid + 9, numbers_y + 3, outline=None, fill=GREEN, r=3)
                s.text_centre(mid, numbers_y, str(i + 1), B12, BLACK)
            else:
                s.text_centre(mid, numbers_y, str(i + 1), F12, TAPE_GREY)
    s.rect(x0, bottom + 1, x1, bottom + 1, WHITE)

def small_box(s, x0, y0, x1, y1, label, value, label_col=TAPE_GREY, value_col=WHITE, cyl=None, fill=BLACK, outline=GREY, unit=None):
    s.rbox(x0, y0, x1, y1, outline=outline, fill=fill)
    base = (y0 + y1) // 2 + 8
    s.text(x0 + 5, (y0 + y1) // 2 + 4, label, F7, label_col)
    right = x1 - 5
    if unit:
        right -= font(F7).advance(unit) + 2
        s.text(right + 2, (y0 + y1) // 2 + 4, unit, F7, label_col)
    if cyl is not None:      # the cylinder number in a small box after the label
        lx = x0 + 7 + font(F7).advance(label)
        s.rbox(lx, y0 + 8, lx + 11, y1 - 8, outline=label_col, fill=fill, r=2)
        s.text_mid(lx + 6, (y0 + y1) // 2, str(cyl), F7, label_col)
    s.text_right(right, base, value, F12, value_col)

def edge_box(s, left, top, bottom, inner, outline=GREY, fill=BLACK, width=1):
    """a box running off the edge of the circle (as the EFIS QNH and heading bug boxes)"""
    r = 6
    pts_fill = []
    for y in range(top, bottom + 1):
        hw = int(math.sqrt(max(0, 240 * 240 - (y - 240) ** 2)))
        fc = min(y - top, bottom - y)
        inset = r - int(math.sqrt(max(0, r * r - (r - fc) ** 2))) if fc < r else 0
        if left:
            e, end = 240 - hw, inner - inset
            s.rect(e, y, end, y, outline if y in (top, bottom) else fill)
            s.rect(end - width + 1, y, end, y, outline)
        else:
            e, start = 240 + hw - 1, inner + inset
            s.rect(start, y, e, y, outline if y in (top, bottom) else fill)
            s.rect(start, y, start + width - 1, y, outline)

def pill(s, cy, text, colour, flash=False):
    f = font(B12); w = f.advance(text) + 18
    s.rbox(240 - w // 2, cy - 12, 240 + w // 2, cy + 12, outline=colour, fill=BLACK if not flash else colour, r=6, width=2)
    s.text_mid(240, cy, text, B12, colour if not flash else (WHITE if colour == WARN else BLACK))

def page_dots(s, page, pages=3, y=DOTS_Y):
    for i in range(pages):
        x = 240 + (i - (pages - 1) / 2) * 14
        if i == page: s.d.ellipse([x - 4, y - 4, x + 4, y + 4], fill=WHITE)
        else: s.d.ellipse([x - 4, y - 4, x + 4, y + 4], outline=TAPE_GREY)

#-----------------------------------------------------------------------------
# Page 1: the main page
#-----------------------------------------------------------------------------
CRUISE = dict(rpm=3200, map=24.6, oilp=42, oilt=195, egt=[1290, 1325, 1310, 1270], cht=[355, 372, 348, 364],
              egt_max=[1335, 1362, 1351, 1318], cht_max=[388, 404, 381, 396], volts=14.1, amps=6, flt='1:12', oat=14)

def main_page(path, v=CRUISE, oilp_state='normal', oilt_state='normal', rpm_state='normal', pills=(), failed_cyl=(),
              volts_state='normal', flash_off=False):
    s = Screen()
    # top band: MAP and RPM arcs
    arc_gauge(s, 148, ARC_CY, ARC_R, MAP, v['map'], 'MAP', f"{v['map']:.1f}", 'IN')
    arc_gauge(s, 332, ARC_CY, ARC_R, RPM, v['rpm'], 'RPM', f"{v['rpm']}", '', rpm_state)
    s.rect(24, RULE1, 456, RULE1, RULE)
    # middle left: hottest EGT and CHT, and the bars
    he = max(range(4), key=lambda i: v['egt'][i] if i not in failed_cyl else -1)
    hc = max(range(4), key=lambda i: v['cht'][i] if i not in failed_cyl else -1)
    small_box(s, 16, 192, 123, 222, 'EGT', str(v['egt'][he]), cyl=he + 1)
    c = v['cht'][hc]
    cfill, cdig, clab = (RED, WHITE, WHITE) if c >= CHT_RED else (AMBER, BLACK, BLACK) if c >= CHT_CAUTION else (BLACK, WHITE, TAPE_GREY)
    small_box(s, 129, 192, 234, 222, 'CHT', str(c), cyl=hc + 1, fill=cfill, value_col=cdig, label_col=clab,
              outline=GREY if cfill == BLACK else cfill)
    cylinder_bars(s, 30, 230, 232, 326, v['egt'], v['cht'], v['egt_max'], v['cht_max'], failed=failed_cyl,
                  numbers_y=350, hot_cht=hc)
    s.rect(240, 192, 240, 354, RULE)
    # middle right: oil pressure and oil temperature
    strip_gauge(s, 252, 362, 230, OILP, v['oilp'], 'OIL P', str(v['oilp']), 'PSI', oilp_state, flash_off=flash_off)
    strip_gauge(s, 252, 362, 316, OILT, v['oilt'], 'OIL T', str(v['oilt']), '', oilt_state)
    deg(s, 437, 334, TAPE_GREY); s.text(441, 341, 'F', F7, TAPE_GREY)
    s.rect(24, RULE2, 456, RULE2, RULE)
    # bottom row: volts, flight time, amps (the EFIS bottom row boxes)
    top, bot = ROW_TOP, ROW_BOT
    vfill, vdig = {'normal': (BLACK, WHITE), 'caution': (AMBER, BLACK), 'alarm': (RED, WHITE)}[volts_state]
    edge_box(s, True, top, bot, 150, fill=vfill)
    s.text_right(130, bot - 8, f"{v['volts']:.1f}", F12, vdig); s.text(133, bot - 12, 'V', F7, vdig if volts_state != 'normal' else TAPE_GREY)
    s.rbox(158, top, 322, bot)
    s.text(164, bot - 12, 'FLT', F7, TAPE_GREY); s.text_right(316, bot - 8, v['flt'], F12, WHITE)
    edge_box(s, False, top, bot, 330)
    s.text_right(400, bot - 8, f"{v['amps']:+d}", F12, WHITE); s.text(403, bot - 12, 'A', F7, TAPE_GREY)
    # annunciations (as the EFIS stack)
    for i, (t, c, fl) in enumerate(pills):
        pill(s, PILL_Y + i * 26, t, c, fl)
    if not pills:
        s.text_centre(240, PILL_Y + 4, f"OAT {v['oat']}", F7, TAPE_GREY)
    page_dots(s, 0)
    s.finish(path)

def lost_page(path):
    """RDAC lost: every value is gone (the Blaze and the EFIS both draw a red X)"""
    s = Screen()
    arc_gauge(s, 148, ARC_CY, ARC_R, MAP, None, 'MAP', '---', 'IN')
    arc_gauge(s, 332, ARC_CY, ARC_R, RPM, None, 'RPM', '----', '')
    s.rect(24, RULE1, 456, RULE1, RULE); s.rect(24, RULE2, 456, RULE2, RULE)
    s.rect(14, RULE1 + 4, 466, RULE2 - 4, COVER)
    s.line([(40, RULE1 + 8), (440, RULE2 - 8)], FAIL_X, 4); s.line([(40, RULE2 - 8), (440, RULE1 + 8)], FAIL_X, 4)
    f = font(B12); t = 'ENGINE DATA'; w = f.advance(t) + 20
    s.rbox(240 - w // 2, 259, 240 + w // 2, 287, outline=FAIL_X, fill=BLACK, r=4, width=2)
    s.text_mid(240, 273, t, B12, hexc(0xFF4A3F))
    top, bot = ROW_TOP, ROW_BOT
    edge_box(s, True, top, bot, 150); s.text_right(130, bot - 8, '--.-', F12, WHITE); s.text(133, bot - 12, 'V', F7, TAPE_GREY)
    s.rbox(158, top, 322, bot); s.text(164, bot - 12, 'FLT', F7, TAPE_GREY); s.text_right(316, bot - 8, '1:12', F12, WHITE)
    edge_box(s, False, top, bot, 330); s.text_right(400, bot - 8, '---', F12, WHITE); s.text(403, bot - 12, 'A', F7, TAPE_GREY)
    pill(s, PILL_Y, 'NO ENGINE DATA', WARN)
    page_dots(s, 0)
    s.finish(path)

#-----------------------------------------------------------------------------
# Page 2: cylinders (every EGT and CHT, the spreads, lean mode)
#-----------------------------------------------------------------------------
def cylinder_page(path, v=CRUISE, lean=False):
    s = Screen()
    arc_gauge(s, 148, ARC_CY, ARC_R, MAP, v['map'], 'MAP', f"{v['map']:.1f}", 'IN')
    arc_gauge(s, 332, ARC_CY, ARC_R, RPM, v['rpm'], 'RPM', f"{v['rpm']}", '')
    s.rect(24, RULE1, 456, RULE1, RULE)
    x0, x1 = 74, 414
    pair = (x1 - x0) / 4
    BAR_TOP, BAR_BOT, NUM_Y, CHT_Y = 226, 302, 321, 344
    he = max(range(4), key=lambda i: v['egt'][i]); hc = max(range(4), key=lambda i: v['cht'][i])
    peaks = [1352, 1371, 1346, 1338]; order = [2, 1, 3, 4]     # lean mode sample: peak EGT and the order each peaked
    mids = [int(x0 + i * pair + pair / 2) for i in range(4)]
    # EGT row above the bars
    s.text(28, 210, 'EGT', F7, TAPE_GREY)
    for i, mid in enumerate(mids):
        if lean:
            t = f"{v['egt'][i] - peaks[i]:+d}"
            if order[i] == 1:            # first to peak: black on white
                s.rbox(mid - 30, 192, mid + 30, 218, outline=None, fill=WHITE, r=4); s.text_mid(mid, 205, t, B12, BLACK)
            elif order[i] == 4:          # last to peak: white outline
                s.rbox(mid - 30, 192, mid + 30, 218, outline=WHITE, fill=None, r=4); s.text_mid(mid, 205, t, B12, WHITE)
            else:
                s.text_mid(mid, 205, t, F12, WHITE)
        elif i == he:                    # hottest: black on the EGT grey
            s.rbox(mid - 30, 192, mid + 30, 218, outline=None, fill=EGT_BAR, r=4); s.text_mid(mid, 205, str(v['egt'][i]), B12, BLACK)
        else:
            s.text_mid(mid, 205, str(v['egt'][i]), F12, WHITE)
    cylinder_bars(s, x0, x1, BAR_TOP, BAR_BOT, v['egt'], v['cht'], v['egt_max'], v['cht_max'], bar_w=26, gap=6)
    if lean:   # the peak of each EGT: a short cyan line above its bar
        red_y = BAR_TOP + 10
        for i in range(4):
            px = int(x0 + i * pair + (pair - 2 * 26 - 6) / 2)
            y = int(BAR_BOT - (BAR_BOT - red_y) * (peaks[i] - EGT_LO) / (EGT_RED - EGT_LO))
            s.rect(px - 3, y - 6, px + 28, y - 5, CYAN)
    for i, mid in enumerate(mids):       # cylinder numbers under the bars
        s.text_centre(mid, NUM_Y, str(i + 1), F12, TAPE_GREY)
    # CHT row below
    s.text(34, CHT_Y + 4, 'CHT', F7, TAPE_GREY)
    for i, mid in enumerate(mids):
        if i == hc:
            s.rbox(mid - 26, CHT_Y - 12, mid + 26, CHT_Y + 12, outline=None, fill=GREEN, r=4); s.text_mid(mid, CHT_Y, str(v['cht'][i]), B12, BLACK)
        else:
            s.text_mid(mid, CHT_Y, str(v['cht'][i]), F12, WHITE)
    # bottom row: spreads, or the lean status
    top, bot = ROW_TOP, ROW_BOT
    if lean:
        s.rbox(118, top, 362, bot, outline=CYAN, width=2)
        s.text_mid(240, (top + bot) // 2, 'LAST PEAK   -33', B12, CYAN)
        s.text_centre(240, PILL_Y + 4, 'PUSH: START AGAIN', F7, CYAN)
    else:
        # the spreads (hottest minus coolest) in one box
        s.rbox(104, top, 376, bot)
        y = bot - 9
        s.text(112, y - 4, 'SPREAD', F7, TAPE_GREY)
        s.text(198, y - 4, 'EGT', F7, TAPE_GREY); s.text_right(262, y, str(max(v['egt']) - min(v['egt'])), F12, WHITE)
        s.text(290, y - 4, 'CHT', F7, TAPE_GREY); s.text_right(366, y, str(max(v['cht']) - min(v['cht'])), F12, WHITE)
        s.text_centre(240, PILL_Y + 4, 'MONITOR    PUSH: LEAN MODE', F7, TAPE_GREY)
    page_dots(s, 1)
    s.finish(path)

#-----------------------------------------------------------------------------
# Page 3: timers and the highest and lowest values of this flight
#-----------------------------------------------------------------------------
def timers_page(path, v=CRUISE):
    s = Screen()
    arc_gauge(s, 148, ARC_CY, ARC_R, MAP, v['map'], 'MAP', f"{v['map']:.1f}", 'IN')
    arc_gauge(s, 332, ARC_CY, ARC_R, RPM, v['rpm'], 'RPM', f"{v['rpm']}", '')
    s.rect(24, RULE1, 456, RULE1, RULE)
    rows = [('FLIGHT', '1:12'), ('HOBBS', '86.4'), ('ENGINE', '91.7'), ('OIL CHG', '13.6'), ('UTC', '14:32Z')]
    y = 198
    for name, val in rows:
        s.rbox(38, y, 230, y + 28)
        s.text(44, y + 18, name, F7, TAPE_GREY)
        s.text_right(224, y + 22, val, F12, CYAN if name == 'OIL CHG' else WHITE)
        y += 33
    s.text(250, 210, 'THIS FLIGHT', F7, TAPE_GREY)
    rows = [('RPM', 'MAX', '3410'), ('OIL P', 'MIN', '38'), ('OIL T', 'MAX', '204'), ('CHT 2', 'MAX', '404'),
            ('EGT 2', 'MAX', '1362'), ('VOLTS', 'MIN', '13.8')]
    y = 214
    for name, kind, val in rows:
        s.text(250, y + 18, name, F7, TAPE_GREY); s.text(310, y + 18, kind, F7, TAPE_GREY)
        s.text_right(440, y + 21, val, F12, WHITE)
        s.rect(250, y + 25, 440, y + 25, RULE)
        y += 25
    s.text_centre(240, 386, 'OIL CHG: hours to the next oil change', F7, TAPE_GREY)
    s.text_centre(240, PILL_Y + 4, 'HOLD: RESET THIS FLIGHT', F7, TAPE_GREY)
    page_dots(s, 2)
    s.finish(path)

if __name__ == '__main__':
    import sys
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    main_page(f'{out}/01_main_cruise.png')
    hot = dict(CRUISE, oilp=8, oilt=233, cht=[388, 431, 379, 402], cht_max=[392, 431, 381, 404])
    main_page(f'{out}/02_main_alerts.png', hot, oilp_state='alarm', oilt_state='caution',
              pills=[('OIL PRESS', WARN, True), ('OIL TEMP', AMBER, False)])
    main_page(f'{out}/03_main_failed_probe.png', CRUISE, failed_cyl=(2,), pills=[('CHT 3 PROBE', AMBER, False)])
    lost_page(f'{out}/04_engine_data_lost.png')
    cylinder_page(f'{out}/05_cylinders.png')
    cylinder_page(f'{out}/06_lean.png', dict(CRUISE, egt=[1319, 1338, 1305, 1296]), lean=True)
    timers_page(f'{out}/07_timers.png')
    print('done')
