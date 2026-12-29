"""Draws the Feats tutorial's pictures (kit.py says how)."""
import math

from kit import *


def medal(p, x, y, r, level, dim=False):   # a hexagon medal in the tier's color, as the Feats screen's
    c = (52, 60, 76) if dim else LEVEL[level]
    def hexa(rr): return [(x + rr * math.cos(math.pi / 6 + a * math.pi / 3), y + rr * math.sin(math.pi / 6 + a * math.pi / 3)) for a in range(6)]
    p.poly(hexa(r), c); p.poly(hexa(r * .84), PANEL); p.poly(hexa(r * .72), mix(PANEL, c, .75))


def sign(p, x, y, k, kind, c):
    if kind == 'chain':
        for o in (-11, 11): p.d.rounded_rectangle(p.q(x + (o - 15) * k, y - 9 * k, x + (o + 15) * k, y + 9 * k), int(9 * k * S), None, c, int(5 * k * S))
    elif kind == 'road':
        p.line([(x - 22 * k, y + 18 * k), (x - 6 * k, y + 4 * k), (x + 4 * k, y + 10 * k), (x + 16 * k, y - 10 * k)], c, 5 * k)
        p.circ(x + 18 * k, y - 15 * k, 7 * k, c)
    elif kind == 'beast': p.beast(x, y + 2 * k, .72 * k, c)
    elif kind == 'chest': chest(p, x, y, .6 * k, c)
    elif kind == 'bolt': p.poly([(x + 6 * k, y - 24 * k), (x - 14 * k, y + 4 * k), (x - 1 * k, y + 4 * k), (x - 6 * k, y + 24 * k), (x + 15 * k, y - 6 * k), (x + 2 * k, y - 6 * k)], c)
    else: p.circ(x, y, 15 * k, None, c, 4 * k); p.circ(x, y, 5 * k, c)


KINDS = ['beast', 'road', 'bolt', 'chain', 'chest']   # two sections: the game's own three, then a feature's two
LV, NUM, PART = (4, 2, 1, 3, 1), ('264', '742', '38', '64', '3'), (1, .16, .31, .3, .25)


def record(p, i, x, y, k):   # one of the screen's cards: the number first, its sign and tier small, a bar to the next tier
    w, h, lv = 196 * k, 156 * k, LV[i]
    p.rect(x, y, w, h, PANEL); p.poly([(x + w - 12 * k, y + h), (x + w, y + h - 12 * k), (x + w, y + h)], NAVY)
    p.text(x + 14 * k, y + 50 * k, NUM[i], 64 * k, a='lm')
    medal(p, x + w - 26 * k, y + 28 * k, 17 * k, lv)
    sign(p, x + 34 * k, y + 108 * k, .72 * k, KINDS[i], mix(PANEL, CYAN, .85))
    p.rect(x + 14 * k, y + h - 16 * k, w - 28 * k, 6 * k, (42, 48, 60))
    p.rect(x + 14 * k, y + h - 16 * k, (w - 28 * k) * PART[i], 6 * k, LEVEL[min(lv + 1, 4)])


def wall(p, x, y, k):   # the sections, a short bar for each heading's words
    for s in range(2):
        p.bar(x, y + s * 186 * k, (70, 96)[s] * k, mix(PANEL, CYAN, .85), 8 * k)
        p.line([(x + (84, 110)[s] * k, y + (s * 186 + 4) * k), (x + 616 * k, y + (s * 186 + 4) * k)], (50, 62, 86), 1.5)
    for i in range(5): record(p, i, x + (i % 3) * 210 * k, y + (18 + (i // 3) * 186) * k, k)


p = P()   # 1: the records
wall(p, 60, 24, .95)
save(p, '1.jpg')

p = P()   # 2: four tiers, the card
for i in range(4):
    x = 106 + i * 164
    medal(p, x, 272, 62, i + 1)
    p.text(x, 271, str(i + 1), 46)
    if i: p.arrow(x - 102, 272, x - 66, 272, WHITE, 4)
p.rect(40, 44, 420, 92, (32, 39, 47)); p.poly([(459, 44), (492, 44), (459, 136)], (32, 39, 47)); p.rect(40, 44, 10, 92, GOLD)
p.text(68, 88, '25', 66, a='lm'); p.bar(164, 70, 190, WHITE, 11); p.bar(164, 100, 80, CYAN, 9); p.bar(400, 101, 40, GOLD, 8)
save(p, '2.jpg')

p = P()   # 3: the cursor on a record, its window
wall(p, 30, 92, .58)
x, y, w, h = 27, 99.5, 120, 97
p.d.rectangle(p.q(x, y, x + w, y + h), None, (44, 255, 255), int(3 * S))
p.poly([(114, 136), (140, 136), (137, 145), (111, 145)], ORANGE)   # the NEW mark, without its word
p.window(424, 48, 250, 300)
p.text(440, 112, '264', 58, a='lm'); p.bar(440, 152, 150, GRAY, 8); p.rect(440, 174, 218, 6, LEVEL[4])
for i in range(4):
    y = 208 + i * 34
    medal(p, 450, y, 12, i + 1)
    p.bar(474, y - 4, 60, WHITE, 8); p.bar(602, y - 4, 56, CYAN, 8)
save(p, '3.jpg')
