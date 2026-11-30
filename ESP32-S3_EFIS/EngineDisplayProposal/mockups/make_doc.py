"""Backup engine display proposal (Word). VERSION 1.0.0"""
import sys
from docx import Document
from docx.shared import Pt, Inches, RGBColor
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.oxml.ns import qn
from docx.oxml import OxmlElement

VERSION = "1.0.0"
IMG = sys.argv[1]
OUT = sys.argv[2]

doc = Document()
sec = doc.sections[0]
sec.page_width, sec.page_height = Inches(8.5), Inches(11)
for side in ('left_margin', 'right_margin', 'top_margin', 'bottom_margin'):
    setattr(sec, side, Inches(0.9))

st = doc.styles['Normal']; st.font.name = 'Arial'; st.font.size = Pt(10.5)
st.element.rPr.rFonts.set(qn('w:eastAsia'), 'Arial')
st.paragraph_format.space_after = Pt(5)
for name, size in (('Title', 24), ('Heading 1', 16), ('Heading 2', 12.5)):
    h = doc.styles[name]; h.font.name = 'Arial'; h.font.size = Pt(size); h.font.bold = True
    h.font.color.rgb = RGBColor(0x1F, 0x3A, 0x5F)
    h.element.rPr.rFonts.set(qn('w:asciiTheme'), '') if False else None
    rf = h.element.rPr.find(qn('w:rFonts'))
    if rf is None:
        rf = OxmlElement('w:rFonts'); h.element.rPr.append(rf)
    for a in ('w:ascii', 'w:hAnsi', 'w:eastAsia', 'w:cs'):
        rf.set(qn(a), 'Arial')
    for a in ('w:asciiTheme', 'w:hAnsiTheme', 'w:eastAsiaTheme', 'w:cstheme'):
        if rf.get(qn(a)) is not None: del rf.attrib[qn(a)]
    h.paragraph_format.space_before = Pt(14 if name != 'Title' else 0)
    h.paragraph_format.space_after = Pt(6)
    h.paragraph_format.keep_with_next = True

def p(text='', bold_lead=None, size=None, italic=False, align=None):
    para = doc.add_paragraph()
    if bold_lead:
        r = para.add_run(bold_lead); r.bold = True
        if size: r.font.size = Pt(size)
    r = para.add_run(text); r.italic = italic
    if size: r.font.size = Pt(size)
    if align: para.alignment = align
    return para

def bullet(text, bold_lead=None):
    para = doc.add_paragraph(style='List Bullet')
    if bold_lead:
        r = para.add_run(bold_lead); r.bold = True
    para.add_run(text)
    para.paragraph_format.space_after = Pt(2)
    return para

def shade(cell, hex_fill):
    tcPr = cell._tc.get_or_add_tcPr()
    sh = OxmlElement('w:shd'); sh.set(qn('w:val'), 'clear'); sh.set(qn('w:color'), 'auto'); sh.set(qn('w:fill'), hex_fill)
    tcPr.append(sh)

def table(headers, rows, widths, font=9):
    t = doc.add_table(rows=1, cols=len(headers))
    t.style = 'Table Grid'; t.alignment = WD_TABLE_ALIGNMENT.CENTER
    for i, h in enumerate(headers):
        c = t.rows[0].cells[i]; c.text = ''
        r = c.paragraphs[0].add_run(h); r.bold = True; r.font.size = Pt(font)
        shade(c, 'DCE6F0')
    trPr = t.rows[0]._tr.get_or_add_trPr()          # repeat the header row on each page
    th = OxmlElement('w:tblHeader'); th.set(qn('w:val'), 'true'); trPr.append(th)
    for row in rows:
        cells = t.add_row().cells
        for i, v in enumerate(row):
            cells[i].text = ''
            para = cells[i].paragraphs[0]
            if isinstance(v, tuple):          # (text, bold)
                r = para.add_run(v[0]); r.bold = v[1]
            else:
                r = para.add_run(str(v))
            r.font.size = Pt(font)
            para.paragraph_format.space_after = Pt(0)
    for row in t.rows:
        for i, w in enumerate(widths):
            row.cells[i].width = Inches(w)
    doc.add_paragraph().paragraph_format.space_after = Pt(2)
    return t

def no_borders(t):
    tbl = t._tbl; tblPr = tbl.tblPr
    b = OxmlElement('w:tblBorders')
    for e in ('top', 'left', 'bottom', 'right', 'insideH', 'insideV'):
        x = OxmlElement(f'w:{e}'); x.set(qn('w:val'), 'nil'); b.append(x)
    tblPr.append(b)

def images(items, width=3.05):
    """items: list of (file, caption); two per row"""
    for k in range(0, len(items), 2):
        pair = items[k:k + 2]
        t = doc.add_table(rows=2, cols=len(pair)); no_borders(t); t.alignment = WD_TABLE_ALIGNMENT.CENTER
        for i, (f, cap) in enumerate(pair):
            c = t.rows[0].cells[i]; c.paragraphs[0].alignment = WD_ALIGN_PARAGRAPH.CENTER
            c.paragraphs[0].add_run().add_picture(f'{IMG}/{f}', width=Inches(width))
            c2 = t.rows[1].cells[i]; c2.text = ''
            r = c2.paragraphs[0].add_run(cap); r.italic = True; r.font.size = Pt(8.5)
            c2.paragraphs[0].alignment = WD_ALIGN_PARAGRAPH.CENTER
        doc.add_paragraph().paragraph_format.space_after = Pt(0)

def image(f, cap, width):
    para = doc.add_paragraph(); para.alignment = WD_ALIGN_PARAGRAPH.CENTER
    para.add_run().add_picture(f'{IMG}/{f}', width=Inches(width))
    para.paragraph_format.keep_with_next = True
    c = doc.add_paragraph(); c.alignment = WD_ALIGN_PARAGRAPH.CENTER
    r = c.add_run(cap); r.italic = True; r.font.size = Pt(8.5)

#=============================================================================
doc.add_paragraph('Round Backup Engine Display', style='Title')
p('Proposal: a backup for the Blaze EMS-2 on the 2.1" round Qualia display', size=12)
p('30 November 2026  ·  Proposal 1.0  ·  For: David', size=9, italic=True)

doc.add_heading('1. Summary', 1)
p('This proposes a second round display, the same Adafruit Qualia ESP32-S3 and 2.1" 480 x 480 screen as the backup EFIS, '
  'running a sister firmware that backs up the MGL Blaze EMS-2. It reads the same RDAC XF frames from the CAN bus that the '
  'Blaze reads, so it is independent of the Blaze and of the Pi.')
bullet(' Everything your engine sends fits on one screen. You have no fuel quantity or fuel flow sender, and those take '
       'about a quarter of a GI 275 or Blaze screen. The rest (RPM, MAP, oil pressure, oil temperature, four EGTs, four CHTs, '
       'volts and amps) fits on one page, laid out the way the GI 275 lays out its round main page.', 'One display, one main page.')
bullet(' The same fonts, colours, boxes, edge boxes, red X failures, annunciation stack and knob scheme as the backup '
       'EFIS, so the two round displays look like one family.', 'Same style as the backup EFIS.')
bullet(' A cylinder page (all eight temperatures, the spreads and an optional lean mode) and a timers page (flight time, '
       'Hobbs, oil change countdown, this flight\'s extremes). The main page needs neither; any alert brings the main page back.',
       'Two optional extra pages.')
bullet(' Caution: black digits on amber. Alarm: white digits on red, flashing until the knob is pushed, with an '
       'annunciation. The same limits as the 4-line backup display (Protocol/engine_conversions.yaml).', 'Alerts as both instruments do it.')
image('01_main_cruise.png', 'Figure 1. The proposed main page in cruise (drawn with the display\'s own fonts and colours).', 3.4)

doc.add_heading('2. What there is to show', 1)
p('From the RDAC XF on the bus (frames 0x201 to 0x209) and your wiring plan. Limits are those already agreed in '
  'Protocol/engine_conversions.yaml and the 4-line backup display, converted to psi and °F (your choice of units).')
table(['Value', 'Source', 'Unit', 'Caution', 'Alarm', 'Status'], [
    ['RPM', 'RDAC RPM1/RPM2 (stator, Hall backup)', 'rpm', 'above 3800', 'above 4000', 'pulses per rev and tooth count to set'],
    ['Manifold pressure', 'RDAC XF MAP sensor', 'inHg', '–', '–', 'available'],
    ['Oil pressure', 'RDAC OIL P, VDO 360-001', 'psi', 'below 20', 'below 10', 'checked'],
    ['Oil temperature', 'RDAC OIL T, VDO 323-055', '°F', 'above 230', 'above 241', 'curve fitted, hot water check due'],
    ['EGT 1–4', 'RDAC TC1–TC4, type K', '°F', '–', 'above 1400', 'probes not yet chosen'],
    ['CHT 1–4', 'RDAC TC5–TC8, type K', '°F', 'above 421', 'above 450', 'checked'],
    ['Volts', 'RDAC supply', 'V', 'below 12.0 / above 14.8', 'below 11.0 / above 15.5', 'fitted'],
    ['Amps', 'RDAC CURR, MGL sensor', 'A', '–', '–', 'zero and gain to measure'],
    ['OAT', 'our AIR module (bus)', '°C', '–', '–', 'available'],
    ['Flight time, Hobbs', 'kept by the display', 'h', '–', '–', 'new'],
], [1.15, 1.95, 0.45, 1.05, 1.05, 1.35], font=8.5)
p('Not available: fuel quantity, fuel flow (so no fuel computer), fuel pressure, carb temperature. The Blaze cannot show '
  'these either with your wiring.', italic=True)

doc.add_heading('3. The Blaze EMS-2', 1)
p('From the Blaze EMS-2 Operating Manual 1.23 (73 pages, August 2025; your copy dated February 2026 is the older 1.08). '
  'The Blaze is a 3 1/8" instrument with a 2.6" 320 x 240 landscape screen, a knob and two softkeys. In your installation '
  'everything reaches it over CAN from the RDAC (your markup strikes out every direct input).')
doc.add_heading('Main screen', 2)
bullet(' RPM digits with a small horizontal colour bar and white needle; MAP or volts as small digits beside it.', 'Top strip:')
bullet(' two analog channels (for you OILP and OILT), each a grey label, a short red/yellow/green bar with a white needle, and '
       'right-aligned digits. More than two channels alternate every 2 s or by the knob.', 'Middle:')
bullet(' vertical EGT bars (left) and CHT bars (right), green, yellow above the caution, dashed red and yellow limit lines, '
       'a white tick at the highest value reached, cylinder numbers in the bars, the hottest highlighted (magenta EGT, cyan CHT), '
       'and the hottest EGT and CHT as large digits.', 'Bottom: the EGT/CHT bar graph,')
doc.add_heading('Other screens and features', 2)
bullet(' LOCAL, UTC, FLIGHT, HOBBS, MAINT countdown, 50-flight log.', 'Timers:')
bullet(' EGT and CHT lines for the last 160 s.', 'Trend graph:')
bullet(' lowest and highest values, a caution shown on yellow.', 'Min/max list:')
bullet(' relative-to-peak EGTs and the order they peaked.', 'Lean mode:')
bullet(' deviations from values captured when cruise starts.', 'Cruise mode:')
bullet(' RPM drop, 60 s.', 'Mag check:')
bullet(' caution = black digits on yellow, alarm = red background; an alarm output for a lamp (10 s power-up inhibit); '
       'a red X over the whole screen when the RDAC is lost. The manual describes no acknowledgement.', 'Alerts:')
images([('blaze_bars.png', 'Figure 2. Blaze EMS-2 analog bars and EGT/CHT section (manual p. 5).')], width=5.6)

doc.add_heading('4. The Garmin GI 275 EIS', 1)
p('From the GI 275 Pilot\'s Guide 190-02246-01 Rev. T, Section 3. The GI 275 is a 3 1/8" round instrument, the same shape '
  'as ours but larger, so it is the closest model for the layout.')
bullet(' MAP and RPM arcs at the top with large digits; fuel quantity at the bottom; only the middle band changes from page to page.',
       'Fixed frame:')
bullet(' cylinder bar graph on the left (green CHT and cyan EGT side by side, dashed red CHT line, hottest readouts above, '
       'an H box for "hottest"), and three or four horizontal strips on the right (oil P, oil T, carb T, fuel flow): a thin '
       'scale line, coloured bands, red end ticks, a white triangle pointer, a big value on the right.', 'Main page middle band:')
bullet(' amps and volts as digits beside two fuel "beakers".', 'Bottom:')
bullet(' AUX (data boxes), CHT/EGT (full width, monitor / lean assist / normalisation), Flight Summary (timers, maximums, '
       'lean data), Fuel (estimate, endurance, range, efficiency).', 'Other pages:')
bullet(' the gauge itself turns black-on-yellow (caution) or white-on-red (warning); a flashing W or C triangle in the top '
       'left; push the knob to acknowledge, which jumps to the page with the problem; the gauge flashes 5 s more to show which it '
       'is; colours stay until back in range.', 'Alerts:')
images([('gi275_main.png', 'Figure 3. GI 275 EIS main page (Pilot\'s Guide, Section 3).'),
        ('gi275_cht.png', 'Figure 4. GI 275 CHT/EGT page, monitor mode, 4 cylinders.')], width=2.7)

doc.add_heading('5. Comparison', 1)
Y, N = 'Yes', '–'
table(['Feature', 'Blaze EMS-2', 'GI 275 EIS', 'Proposed backup'], [
    ['Screen', '2.6" 320x240 rectangle', '3 1/8" round', '2.1" 480x480 round'],
    ['RPM', 'digits + small bar', 'arc + digits', 'arc + digits (GI 275 style)'],
    ['MAP', 'small digits', 'arc + digits', 'arc + digits'],
    ['Oil pressure / temperature', 'bar + digits (alternating pairs)', 'strip + digits', 'strip + digits, both always shown'],
    ['EGT / CHT', 'separate EGT and CHT bar groups', 'pairs of bars per cylinder', 'pairs per cylinder, one shared red line'],
    ['Hottest cylinder', 'highlighted number, big digits', 'H box, digits above', 'number boxed, EGT and CHT boxes'],
    ['Highest value reached', 'white tick on each bar', 'Flight Summary page', 'white tick on each bar + timers page'],
    ['Volts / amps', 'digits or bar', 'digits', 'digits (edge boxes)'],
    ['Fuel quantity / flow / computer', 'yes (needs senders)', 'yes (needs senders)', N + ' (no senders)'],
    ['Timers, Hobbs, maintenance', 'yes', 'yes', 'yes (page 3)'],
    ['Min / max', 'list', 'Flight Summary', 'page 3'],
    ['Lean assist', 'yes', 'yes', 'optional (page 2)'],
    ['Cruise / normalisation', 'yes', 'yes', N + ' (not proposed)'],
    ['Trend graph', 'yes', N, N + ' (not proposed)'],
    ['Mag check', 'yes', N, N + ' (single ignition)'],
    ['Caution display', 'black on yellow', 'black on yellow', 'black on amber (EFIS colour)'],
    ['Alarm display', 'red background', 'white on red, flashing', 'white on red, flashing'],
    ['Acknowledge', N, 'push the knob', 'push the knob (as the 4-line backup)'],
    ['Alert list', N, 'W / C triangle, Messages', 'annunciation stack (as the backup EFIS)'],
    ['Power-up inhibit', '10 s (alarm output)', '–', '10 s (as the 4-line backup)'],
    ['Engine data lost', 'red X over everything', 'red X per gauge', 'red X + NO ENGINE DATA'],
    ['One sensor failed', 'out-of-range value', 'red X', 'red X on that gauge or bar, amber annunciation'],
    ['Aural alerts', N, 'yes', N + ' (no speaker)'],
], [1.75, 1.6, 1.55, 2.0], font=8.5)

doc.add_heading('6. The proposed display', 1)
doc.add_heading('Main page', 2)
p('Three bands, like the GI 275, with the backup EFIS\'s look:')
bullet(' two arcs over the top of the circle, where the backup EFIS has its bank arc. White scale line, the EFIS green, yellow '
       'and red bands, red line at 4000 rpm, white pointer. The values are in black boxes with white outlines, like the EFIS '
       'airspeed and altitude pointer boxes, in the same bold digits.', 'Top: MAP and RPM.')
bullet(' the hottest EGT and CHT in small boxes (grey outline, grey label, white value, cylinder number), then four pairs of '
       'bars: EGT in the tape grey, CHT in the EFIS green, turning amber and red at the limits. The EGT and CHT scales are set so '
       'that the EGT red line (1400 °F) and the CHT red line (450 °F) are at the same height, so one dashed red line serves both. '
       'A white tick shows the highest value this flight; the hottest CHT\'s number is boxed in green.', 'Middle left: cylinders.')
bullet(' oil pressure and oil temperature, the two you care most about, as large strips with big values.', 'Middle right: oil.')
bullet(' volts and amps in edge boxes running off the circle (like the QNH and heading bug boxes) and the flight time between '
       'them (like the OAT, TRK and UTC boxes).', 'Bottom row.')
bullet(' the annunciation stack (up to 3, newest flashing 5 s) as on the backup EFIS; OAT when it is empty; page dots.',
       'Bottom:')

doc.add_heading('Alerts and failures', 2)
p('Rules as the 4-line backup display already uses them: a caution turns the value black on amber and its pointer amber; '
  'an alarm turns it white on red and flashes it until the knob is pushed (a repeat alarm counts as new); each adds an '
  'annunciation; nothing alerts for 10 s after power-up; the low oil pressure alarm only counts with the engine running '
  '(once the RPM source is set up). A failed sender (open or shorted) gets dashes and a red X; if the RDAC stops sending for '
  '1 s, every engine value is crossed out with NO ENGINE DATA, as the Blaze does.')
images([('02_main_alerts.png', 'Figure 5. Oil pressure alarm (red, flashing) and oil temperature and CHT 2 cautions (amber).'),
        ('03_main_failed_probe.png', 'Figure 6. CHT 3 probe failed: red X on its bars, amber annunciation.'),
        ('04_engine_data_lost.png', 'Figure 7. The RDAC has stopped sending: everything crossed out.')], width=2.9)

doc.add_heading('Optional pages', 2)
p('MAP and RPM stay at the top of every page, as on the GI 275. Turning the knob changes page; any alert returns to the main page.')
bullet(' every EGT (top row) and CHT (bottom row) as numbers, the hottest reversed out, bigger bars, the EGT and CHT spreads. '
       'A push starts lean mode: each EGT\'s peak is marked and the values change to the difference from peak, the first to peak '
       'reversed out and the last outlined. Lean mode is only worth having if you lean the AeroVee in flight; it can be left out.',
       'Page 2, cylinders:')
bullet(' flight time, Hobbs, engine hours, an oil change countdown, UTC, and this flight\'s highest RPM, oil T, CHT and EGT '
       'and lowest oil P and volts. A long press resets this flight\'s values.', 'Page 3, timers:')
images([('05_cylinders.png', 'Figure 8. Page 2: cylinders, monitor mode.'),
        ('06_lean.png', 'Figure 9. Page 2 in lean mode, after the last peak.'),
        ('07_timers.png', 'Figure 10. Page 3: timers and this flight\'s extremes.')], width=2.9)

doc.add_heading('Controls', 2)
table(['Knob', 'Action'], [
    ['Turn', 'next or previous page (main, cylinders, timers); back to the main page after 10 s untouched, as the EFIS knob goes home'],
    ['Push', 'acknowledge the alarms; with none, the page\'s own action (lean mode on page 2)'],
    ['Long press (1 s)', 'page 3: reset this flight\'s values'],
], [1.4, 5.5])

doc.add_heading('Style: where each element comes from', 2)
table(['Engine display element', 'Taken from the backup EFIS'], [
    ['Fonts', 'FreeSans 7 and 12 pt, FreeSans Bold 12 and 18 pt (the same files)'],
    ['RPM and MAP value boxes', 'airspeed / altitude pointer boxes (black, white outline, bold digits)'],
    ['Small value boxes', 'GS, TAS, OAT, TRK, UTC boxes (black, 6 px corners, grey outline, grey label)'],
    ['Volts and amps boxes', 'QNH and heading bug edge boxes running off the circle'],
    ['Colour bands', 'airspeed strip colours: green 08A040, yellow E0C820, red'],
    ['Labels and tick colour', 'tape grey BBBBBB'],
    ['Caution / alarm colours', 'amber FFB000 annunciations / red, white on red as the Vne airspeed box'],
    ['Failures', 'red X and cover colour, labelled box, dashes'],
    ['Annunciations', 'the stack of rounded labels at the bottom'],
    ['Knob', 'the same seesaw knob, home after 10 s'],
], [2.2, 4.7])
image('efis_photo.png', 'Figure 11. The backup EFIS today (camera photo), for comparison with Figure 1.', 2.6)

doc.add_heading('7. Hardware and software', 1)
bullet(' a second Qualia ESP32-S3 with the 2.1" round display and a knob, in the same case. Both round displays need the 3.3 V '
       'CAN transceiver on the ESP32\'s TWAI pins that is already planned for the backup EFIS.', 'Hardware:')
bullet(' a sister sketch built from the backup EFIS tabs (CAN input, instrument status, knob, box and failure drawing), '
       'plus a new engine tab ported from the 4-line backup display, which already has the RDAC decoding, conversions, '
       'limits and alarm rules. engine_conversions.yaml stays the single source for both.', 'Software:')
bullet(' there is no sky to shade, which is what limits the EFIS to 20 frames a second, and the RDAC sends at 2 to 5 '
       'frames a second, so 20 frames a second is easy.', 'Speed:')
bullet(' kept in the ESP32\'s flash (as the pitch offset is), written every few minutes and at landing. The Blaze stays the '
       'official Hobbs; ours is a cross-check.', 'Hobbs and engine hours:')
bullet(' if both round displays run one firmware with an EFIS role and an engine role, either unit can be switched to '
       'the other role if one fails. It costs little once the shared code is split out, and could come later.', 'Option, reversion:')

doc.add_heading('8. Proposed order of work', 1)
for i, t in enumerate([
    'Split the shared drawing and CAN code out of BackupEFIS so a second sketch can use it.',
    'Engine data: port the RDAC decoding, conversions and limits from Backup_Display, fed from the CAN bridge as now.',
    'Main page in steps: arcs, oil strips, cylinder bars, bottom row, each checked on the display.',
    'Alerts and failures, tested by fault injection as the EFIS failures were.',
    'Page 3 (timers), then page 2 (cylinders, then lean mode if wanted).',
    'Real CAN through the TWAI transceiver once you have one; then RPM and amps once their calibrations are set.'], 1):
    para = doc.add_paragraph(style='List Number'); para.add_run(t); para.paragraph_format.space_after = Pt(2)

doc.add_heading('9. Decisions for you', 1)
for lead, t in [
    ('Second display or one switchable unit? ', 'I recommend a second display, so engine and attitude are both up at once.'),
    ('EGT and CHT colours. ', 'Proposed EGT grey and CHT green, because cyan (settings) and magenta (GPS) already mean something '
     'on the EFIS. The Blaze uses magenta EGT and cyan CHT; the GI 275 cyan EGT and green CHT.'),
    ('Pages 2 and 3? ', 'Both, one, or the main page only.'),
    ('Lean mode? ', 'Only if you lean the AeroVee in flight.'),
    ('Timers. ', 'Hobbs, engine hours and the oil change countdown duplicate the Blaze. Keep them as a cross-check, or drop them.'),
    ('Scale ranges and green bands. ', 'Proposed: RPM 0–4400 (green 800–3800), oil P 0–80 psi (green from 20), oil T 100–260 °F '
     '(green 160–230), CHT 100–450 °F, EGT 700–1400 °F to the red line. No bands on MAP.'),
    ('Units. ', 'psi and °F as on the 4-line backup; a setting can follow.')]:
    bullet(t, lead)

doc.add_heading('Sources', 1)
for t in ['MGL Avionics, Blaze EMS-2 Operating Manual 1.23 (and your markup of it).',
          'Garmin, GI 275 Pilot\'s Guide 190-02246-01 Rev. T, Section 3 Engine Indication System and Appendix A.',
          'Protocol/engine_conversions.yaml 1.1.2; Sensors/Backup_Display (engine pages and alarm rules); RESUME.md wiring plan.',
          'ESP32-S3_EFIS/BackupEFIS 1.0.89 (fonts, colours, layout). Sample images drawn with its own bitmap fonts and colours.']:
    bullet(t)

doc.save(OUT)
print('saved', OUT)
