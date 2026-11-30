"""Pixel-exact mock-up renderer for the 480x480 round Qualia display, using the
sketch's own Adafruit GFX bitmap fonts and colours."""
import re, math
from PIL import Image, ImageDraw

FONT_DIR = '/Users/david/Documents/Projects/PiAvionics/ESP32-S3_EFIS/BackupEFIS'
EXTRA = '/Users/david/Documents/Arduino/libraries/Adafruit_GFX_Library/Fonts'

def hexc(v): return ((v >> 16) & 255, (v >> 8) & 255, v & 255)
WHITE = hexc(0xFFFFFF); BLACK = (0, 0, 0); GREY = hexc(0xA0A0A0); TAPE_GREY = hexc(0xBBBBBB)
CYAN = hexc(0x20E0D0); MAGENTA = hexc(0xFF6AFF); GREEN = hexc(0x08A040); YELLOW = hexc(0xE0C820)
RED = hexc(0xFF0000); WARN = hexc(0xFF3B30); AMBER = hexc(0xFFB000); DARK = hexc(0x202020)
COVER = hexc(0x1A1C20); BRIGHT_GREEN = hexc(0x00FF00); FAIL_X = hexc(0xCC2219)

class Font:
    def __init__(self, name):
        import os
        p = os.path.join(FONT_DIR, name + '.h')
        if not os.path.exists(p): p = os.path.join(EXTRA, name + '.h')
        s = open(p).read()
        bm = s[s.index('Bitmaps[]'):]; bm = bm[bm.index('{') + 1: bm.index('}')]
        self.bitmap = [int(x, 16) for x in re.findall(r'0x[0-9A-Fa-f]+', bm)]
        gl = s[s.index('Glyphs[]'):]; gl = gl[gl.index('{') + 1: gl.index('};')]
        self.glyphs = [tuple(int(v) for v in g.split(',')) for g in re.findall(r'\{\s*([-\d\s,]+?)\s*\}', gl)]
        tail = re.search(r'Glyphs,\s*(0x[0-9A-Fa-f]+|\d+),\s*(0x[0-9A-Fa-f]+|\d+),\s*(\d+)', s)
        self.first = int(tail.group(1), 0); self.last = int(tail.group(2), 0); self.yadv = int(tail.group(3))
    def glyph(self, c):
        i = ord(c) - self.first
        return self.glyphs[i] if 0 <= i < len(self.glyphs) else None
    def advance(self, text):
        return sum((self.glyph(c) or (0, 0, 0, 0, 0, 0))[3] for c in text)
    def bounds(self, text):
        """(x0, y0, x1, y1) of the inked pixels relative to the cursor (baseline)"""
        x = 0; xs = []; ys = []
        for c in text:
            g = self.glyph(c)
            if not g: continue
            off, w, h, adv, dx, dy = g
            if w and h:
                xs += [x + dx, x + dx + w - 1]; ys += [dy, dy + h - 1]
            x += adv
        return (min(xs), min(ys), max(xs), max(ys)) if xs else (0, 0, 0, 0)

FONTS = {}
def font(name):
    if name not in FONTS: FONTS[name] = Font(name)
    return FONTS[name]

class Screen:
    def __init__(self):
        self.img = Image.new('RGB', (480, 480), BLACK)
        self.d = ImageDraw.Draw(self.img)
        self.px = self.img.load()
    def text(self, x, y, s, fnt, colour, bold=False):
        """Draw at cursor x, baseline y (as GFX print)"""
        f = font(fnt)
        for c in s:
            g = f.glyph(c)
            if not g: continue
            off, w, h, adv, dx, dy = g
            bit = 0
            for yy in range(h):
                for xx in range(w):
                    if f.bitmap[off + (bit >> 3)] & (0x80 >> (bit & 7)):
                        for b in ((0, 1) if bold else (0,)):
                            X, Y = x + dx + xx + b, y + dy + yy
                            if 0 <= X < 480 and 0 <= Y < 480: self.px[X, Y] = colour
                    bit += 1
            x += adv
        return x
    def text_right(self, right, y, s, fnt, colour, bold=False):
        return self.text(right - font(fnt).advance(s), y, s, fnt, colour, bold)
    def text_centre(self, cx, y, s, fnt, colour, bold=False):
        x0, _, x1, _ = font(fnt).bounds(s)
        return self.text(cx - (x1 - x0 + 1) // 2 - x0, y, s, fnt, colour, bold)
    def text_mid(self, cx, cy, s, fnt, colour, bold=False):
        """Centred both ways on the inked pixels"""
        x0, y0, x1, y1 = font(fnt).bounds(s)
        return self.text(cx - (x1 - x0 + 1) // 2 - x0, cy - (y1 - y0 + 1) // 2 - y0, s, fnt, colour, bold)
    def rbox(self, x0, y0, x1, y1, outline=GREY, fill=BLACK, r=6, width=1):
        self.d.rounded_rectangle([x0, y0, x1, y1], radius=r, fill=fill, outline=outline, width=width)
    def rect(self, x0, y0, x1, y1, fill):
        self.d.rectangle([x0, y0, x1, y1], fill=fill)
    def line(self, pts, colour, width=1):
        self.d.line(pts, fill=colour, width=width)
    def finish(self, path, scale=1):
        # black outside the visible circle, then a faint bezel ring for the document
        mask = Image.new('L', (480, 480), 0)
        ImageDraw.Draw(mask).ellipse([0, 0, 479, 479], fill=255)
        out = Image.new('RGB', (480, 480), (0, 0, 0))
        out.paste(self.img, (0, 0), mask)
        pad = 24
        canvas = Image.new('RGB', (480 + 2 * pad, 480 + 2 * pad), (255, 255, 255))
        cd = ImageDraw.Draw(canvas)
        cd.ellipse([pad - 14, pad - 14, pad + 479 + 14, pad + 479 + 14], fill=(40, 40, 44))
        cd.ellipse([pad - 4, pad - 4, pad + 479 + 4, pad + 479 + 4], fill=(10, 10, 10))
        canvas.paste(out, (pad, pad), mask)
        if scale != 1:
            canvas = canvas.resize((canvas.width * scale, canvas.height * scale), Image.NEAREST)
        canvas.save(path)
