"""Draws the Kill chain tutorial's pictures (kit.py says how)."""
import math

from kit import *


def counter(p, x, y, n, level, k=1.0, lit=False):   # our own counter: the slanted box, the number, the bar
    w, h, sl = 168 * k, 60 * k, 15 * k
    c = LEVEL[level]
    q = [(x, y + h), (x + sl, y), (x + w, y), (x + w, y + h)]
    p.poly(q, mix(PANEL, c, .3) if lit else (14, 17, 26))
    if lit: p.line(q + [q[0], q[1]], c, 3 * k)
    p.bar(x + sl + 10 * k, y + 10 * k, 34 * k, (126, 219, 229), 6 * k)
    p.text(x + w - 12 * k, y + h * .52, str(n), 44 * k, c, a='rm')
    p.rect(x + sl, y + h + 5 * k, w - sl, 5 * k, (60, 66, 80))
    nxt = {0: (0, 5), 1: (5, 10), 2: (10, 20), 3: (20, 35), 4: (35, 35)}[level]
    f = 1 if level == 4 else (n - nxt[0]) / (nxt[1] - nxt[0])
    p.rect(x + sl, y + h + 5 * k, (w - sl) * max(f, .01), 5 * k, c)


def bug(p, x, y, k, c):   # another family: rounder, with legs
    for o in (-1, 1):
        for j in (-12, 2, 16): p.line([(x + o * 14 * k, y + j * k), (x + o * 36 * k, y + (j + (6 if j > 0 else -8)) * k)], c, 5 * k)
    p.circ(x, y + 2 * k, 23 * k, c)
    p.circ(x, y - 20 * k, 12 * k, c)
    for o in (-1, 1): p.circ(x + o * 5 * k, y - 22 * k, 3 * k, PANEL)


def reticle(p, x, y, r, c=WHITE):
    p.circ(x, y, r, None, c, 2.5)
    for a in range(4):
        co, s_ = math.cos(a * math.pi / 2), math.sin(a * math.pi / 2)
        p.line([(x + (r - 12) * co, y + (r - 12) * s_), (x + (r + 14) * co, y + (r + 14) * s_)], c, 4)


def link(p, x0, x1, y, c):   # a piece of chain between two
    n = 3
    s = (x1 - x0) / n
    for i in range(n):
        p.d.rounded_rectangle(p.q(x0 + i * s - 3, y - 7, x0 + (i + 1) * s + 3, y + 7), 7 * S, None, c, int(3.4 * S))


p = P()   # 1: one family in a row, the counter below the minimap
for i in range(5):
    x = 60 + i * 92
    if i: link(p, x - 64, x - 28, 196, CYAN)
    p.beast(x, 196, .86, ROSE)
    p.check(x, 252, 10)
p.rect(508, 40, 160, 148, (18, 30, 48), LINE, 2)
p.circ(588, 114, 58, (22, 44, 62), (60, 92, 118), 2)
p.poly([(588, 94), (602, 130), (588, 121), (574, 130)], CYAN)
counter(p, 500, 222, 5, 1, 1.0)
save(p, '1.jpg')

p = P()   # 2: longer, better odds
for i, n in enumerate((5, 10, 20, 35)):
    x, hgt, c = 60 + i * 152, 52 + i * 46, LEVEL[i + 1]
    p.rect(x, 300 - hgt, 124, hgt, mix(PANEL, c, .42), c, 2.5)
    p.text(x + 62, 334, str(n), 34, c)
    chest(p, x + 62, 300 - hgt - 34, .92, (BRONZE, SILVER, SILVER, GOLD)[i])
p.line([(40, 301), (664, 301)], LINE, 3)
save(p, '2.jpg')

p = P()   # 3: the cue: a target of the family lights the counter, another family does not
p.line([(352, 44), (352, 352)], LINE, 2)
p.beast(176, 126, 1.5, ROSE); reticle(p, 176, 126, 70, CYAN)
counter(p, 84, 250, 12, 2, 1.1, True); p.check(298, 284, 14)
bug(p, 528, 126, 1.5, (150, 132, 206)); reticle(p, 528, 126, 70, GRAY)
counter(p, 436, 250, 12, 2, 1.1); p.cross(650, 284, 12, ROSE)
save(p, '3.jpg')

p = P()   # 4: what ends it, and what keeps it
def tile(x, y, w=136, h=136, on=False): p.rect(x, y, w, h, (38, 46, 62) if on else PANEL, CYAN if on else LINE, 2.5 if on else 1.5)
xs = [32, 200, 368, 536]
for x in xs: tile(x, 40); p.cross(x + 118, 58, 9, ROSE, 4)
p.circ(100, 108, 38, None, CYAN, 3); p.poly([(100, 84), (118, 122), (100, 113), (82, 122)], CYAN)            # travel
for o in (-32, 32): p.line([(100 + o * .98, 148), (100 + o * 1.4, 148)], CYAN, 4)
for bx, bh in ((228, 46), (250, 74), (272, 58), (294, 36)): p.rect(bx, 154 - bh, 18, bh, (150, 168, 192))   # the city
p.line([(220, 154), (318, 154)], WHITE, 3)
p.rect(412, 76, 48, 80, (64, 76, 98), WHITE, 2.5); p.circ(450, 118, 4, ORANGE); p.arrow(384, 118, 430, 118, ORANGE, 5)   # a door
p.person(584, 130, 1.0, GRAY); p.person(624, 130, 1.0, GRAY); p.line([(566, 160), (642, 160)], ROSE, 4)     # the party down
tile(140, 222, 424, 134, True)
p.poly([(152, 344), (230, 262), (282, 318), (318, 284), (352, 344)], (34, 78, 84))
p.poly([(352, 344), (420, 290), (470, 252), (552, 344)], (110, 84, 52))
for y in range(234, 344, 18): p.line([(352, y), (352, y + 9)], WHITE, 2.5)
p.person(252, 304, 1.05, CYAN); p.arrow(290, 308, 426, 308, WHITE, 5); p.check(530, 250, 13)
save(p, '4.jpg')
