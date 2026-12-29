"""The drawing kit of our tutorials' pictures (tutorial/<page>.jpg in the mod's folder, tools/data/builtin-mods/<id>).

Everything is drawn here from plain shapes: nothing of the game's, no words, no buttons (the text's icons follow the
player's controller, a picture can't). 704 x 400 baseline JPEG, of which the tip window shows 396 rows, drawn at 4x.
Each tutorial has a script of its own beside this one; run it with the output folder:
    py tools/tutorial_pics/feats.py tools/data/builtin-mods/feats/tutorial
Numbers use Segoe UI Semibold, so the scripts run on Windows.
"""
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

S = 4
W, H = 704, 400
NAVY, PANEL, LINE = (14, 22, 42), (10, 14, 22), (70, 86, 110)
CYAN, ORANGE, WHITE, GRAY = (79, 221, 240), (224, 142, 72), (232, 237, 244), (96, 106, 122)
GOLD = (226, 184, 66)
LEVEL = [(232, 246, 255), (70, 168, 233), (172, 151, 42), (218, 92, 227), (225, 120, 72)]   # the tiers' colors


def save(p, name):
    im = p.im.resize((W, H), Image.LANCZOS)
    im.save(os.path.join(sys.argv[1], name), 'JPEG', quality=88, progressive=False, subsampling=0)


class P:
    def __init__(s):
        s.im = Image.new('RGB', (W * S, H * S), NAVY); s.d = ImageDraw.Draw(s.im)
        for k in range(4): s.circ(590, 120, 150 + k * 70, None, (20, 32, 58), 1.4)
    def q(s, *v): return [x * S for x in v]
    def rect(s, x, y, w, h, fill=None, line=None, t=1.5): s.d.rectangle(s.q(x, y, x + w, y + h), fill, line, int(t * S))
    def poly(s, pts, fill): s.d.polygon([(x * S, y * S) for x, y in pts], fill)
    def line(s, pts, c, t=2): s.d.line([(x * S, y * S) for x, y in pts], c, int(t * S), joint='curve')
    def circ(s, x, y, r, fill=None, line=None, t=2): s.d.ellipse(s.q(x - r, y - r, x + r, y + r), fill, line, int(t * S))
    def text(s, x, y, t, size, c=WHITE, bold=True, a='mm'):
        s.d.text((x * S, y * S), t, c, ImageFont.truetype('seguisb.ttf' if bold else 'segoeui.ttf', int(size * S)), anchor=a)
    def bar(s, x, y, w, c, h=8): s.d.rounded_rectangle(s.q(x, y, x + w, y + h), 4 * S, c)
    def arrow(s, x0, y0, x1, y1, c=CYAN, t=4):
        a = math.atan2(y1 - y0, x1 - x0); k = 11
        s.line([(x0, y0), (x1 - 6 * math.cos(a), y1 - 6 * math.sin(a))], c, t)
        s.poly([(x1, y1)] + [(x1 - k * math.cos(a + b), y1 - k * math.sin(a + b)) for b in (.55, -.55)], c)
    def beast(s, x, y, k, c):
        s.poly([(x - 24 * k, y + 14 * k), (x - 26 * k, y - 8 * k), (x - 34 * k, y - 24 * k), (x - 12 * k, y - 15 * k), (x + 12 * k, y - 15 * k), (x + 34 * k, y - 24 * k), (x + 26 * k, y - 8 * k), (x + 24 * k, y + 14 * k), (x, y + 24 * k)], c)
        for o in (-1, 1): s.poly([(x + o * 16 * k, y - 5 * k), (x + o * 5 * k, y + 1 * k), (x + o * 14 * k, y + 3 * k)], PANEL)
    def window(s, x, y, w, h):
        s.rect(x, y, w, h, PANEL); s.poly([(x, y), (x + 110, y), (x + 132, y + 22), (x, y + 22)], (44, 52, 66))
        s.line([(x, y + 23), (x + w, y + 23)], ORANGE, 1.4); s.line([(x, y + h), (x + w, y + h)], LINE, 3)
        s.bar(x + 14, y + 8, 62, (190, 198, 210), 7)


def mix(a, b, k): return tuple(int(x + (y - x) * k) for x, y in zip(a, b))


def chest(p, x, y, k, c):
    d = mix(c, (0, 0, 0), .35)
    p.rect(x - 34 * k, y - 6 * k, 68 * k, 34 * k, d)
    p.poly([(x - 34 * k, y - 8 * k), (x - 26 * k, y - 28 * k), (x + 26 * k, y - 28 * k), (x + 34 * k, y - 8 * k)], c)
    p.rect(x - 34 * k, y - 8 * k, 68 * k, 5 * k, mix(c, WHITE, .5))
    p.rect(x - 7 * k, y - 12 * k, 14 * k, 18 * k, mix(c, WHITE, .65))
