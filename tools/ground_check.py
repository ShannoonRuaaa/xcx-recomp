"""Offline checks of a ground_builder.py build (python tools/ground_builder.py check OUT).

  - collision: every added body's shape read back (havok_mesh.decode): triangle count, no section with the identity
    slot order (the game hangs on it), height against the heightfield at random ground points (max, 99th percentile);
  - navmesh: every tile of both layers parsed back: vertex counts, clockwise, convex, links inside a tile and between
    tiles answered, every polygon in a tree leaf; height at random points inside polygons against the heightfield;
  - paths: shortest polygon paths (A* over edge midpoints) between the report's test points, and their length against
    the straight line, to see that a wall that should force a detour does.
A problem is any of: a bad shape, tile or link; no walkable ground, or no navmesh on land; more than 1 % of the heights
off the field (off_by) by more than four times the build's tolerance and 0.25 m; a path with no way.
Writes OUT/check.json and prints a summary; exit 1 on any problem.
"""
import heapq
import json
import math
import os
import struct
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ground_builder as GB  # noqa: E402
import havok_mesh  # noqa: E402
import havok_tag  # noqa: E402
import navmesh_tiles as NT  # noqa: E402


def load_build(out):
    try:
        with open(os.path.join(out, 'report.json')) as f:
            rep = json.load(f)
    except (OSError, ValueError) as e:
        raise SystemExit('%s holds no finished build: %s' % (out, e))
    args = rep['args']
    F = GB.load_field(args['field'])
    # the build's carves, so heights compare with the carved ground
    GB.apply_carves(F, args.get('carve') or [], args.get('pad') or [], args.get('ramp') or [])
    P = GB.Placement(rep['placement']['A'], rep['placement']['t'])
    return rep, F, P


def check_collision(out, rep, F, P, rng):
    game = rep['args']['game']
    _, _, tg = havok_tag.load(GB.find_game(game, 'mapcoli/%s.wihkar' % rep['coli']))
    _, _, te = havok_tag.load(os.path.join(out, 'mapcoli', rep['coli'] + '.wihkar'))
    kb = te.bodies_item()
    n_game = tg.item(tg.bodies_item())[3]
    _, _, boff, bcnt = te.item(kb)
    tris, bad, identity = [], [], 0
    for i in range(n_game, bcnt):
        at = boff + havok_tag.BODY_SIZE * i
        shape = struct.unpack_from('<Q', te.data, at)[0]
        pos = struct.unpack_from('<3f', te.data, at + 48)
        _, _, so, _ = te.item(shape)
        t, tags, orders = havok_mesh.decode(te.data, so)
        identity += sum(1 for o in orders if o == (0, 1, 2, 3))
        for a, b, c in t:
            tris.append([[p[0] + pos[0], p[1] + pos[1], p[2] + pos[2]] for p in (a, b, c)])
    if identity:
        bad.append('%d sections have the identity slot order' % identity)
    T = np.asarray(tris, np.float64)                       # [n, 3, 3]
    # heights: rasterize each triangle's bounding box onto a 2 m test grid, keep the highest up-facing hit
    u, v = T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]
    n = np.cross(u, v)
    slope = np.hypot(n[:, 0], n[:, 2]) / np.maximum(np.abs(n[:, 1]), 1e-9)
    res = {'bodies': bcnt - n_game, 'triangles': len(tris)}
    for name, sel in (('walkable', slope <= 1.0), ('steep', slope > 1.0)):
        if sel.any():
            errs, off = height_errors(T[sel], F, P, rng, 40000, rep['window'])
            res[name] = {'triangles': int(sel.sum()), 'err_max': round(float(errs.max()), 3),
                         'err_p99': round(float(np.percentile(errs, 99)), 3), 'err_mean': round(float(errs.mean()), 3),
                         'off_p99': round(float(np.percentile(off, 99)), 3)}
    if 'walkable' not in res:
        bad.append('no walkable ground in the collision')
    else:
        bad += too_far('collision', res['walkable']['off_p99'], rep['args']['tol'])
    return res, bad


def too_far(what, p99, tol):
    most = 4 * tol + 0.25
    return [] if p99 <= most else ['%s heights: 99 %% within %.3f m of the field, not %.3f' % (what, p99, most)]


def off_by(y, field, corners):
    """How far heights y are from the field: from its height there, or from the range of its heights at the corners of
    the lattice cell, whichever is nearer. Between corners a mesh may go anywhere in that range, so a cliff or the drop at
    the window's edge counts as no error; a finer body (--detail) follows the field inside the cell."""
    lo, hi = np.min(corners, axis=0), np.max(corners, axis=0)
    return np.minimum(np.maximum(np.maximum(lo - y, y - hi), 0), np.abs(field - y))


def field_height(F, P, window, gx, gz):
    """The field's height at game points, as the build sees it (dropping to the sea past the window)."""
    fx, fy = P.to_field(gx, gz)
    h = F.sample(fx, fy)
    e = 1e-6       # (a point on the window's edge may come back from game space a rounding step outside it)
    inwin = (fx >= window[0] - e) & (fx <= window[2] + e) & (fy >= window[1] - e) & (fy <= window[3] + e)
    return np.where(inwin, h, np.minimum(h, -1.0))


def height_errors(T, F, P, rng, nsamp, window):
    """At random points on the triangles (field ground there): |mesh height - field height|, and off_by for the field's
    cells."""
    pick = rng.integers(0, len(T), nsamp)
    w = rng.random((nsamp, 3))
    w = -np.log(w)
    w /= w.sum(axis=1, keepdims=True)
    pts = (T[pick] * w[:, :, None]).sum(axis=1)            # uniform-ish points inside triangles
    hf = field_height(F, P, window, pts[:, 0], pts[:, 2])
    on = hf > -2
    if not on.any():
        return np.zeros(1), np.zeros(1)
    pts = pts[on]
    fx, fy = P.to_field(pts[:, 0], pts[:, 2])
    i, j = np.floor((fx - F.x0) / F.cell), np.floor((fy - F.y0) / F.cell)
    cs = [GB.SEA_Y + field_height(F, P, window, *P.to_game(F.x0 + (i + di) * F.cell, F.y0 + (j + dj) * F.cell))
          for di in (0, 1) for dj in (0, 1)]
    field = GB.SEA_Y + hf[on]
    return np.abs(field - pts[:, 1]), off_by(pts[:, 1], field, cs)


def read_tiles(out, rep):
    nav = os.path.join(out, 'nav')
    h = open(os.path.join(nav, 'ma9990.winvhe'), 'rb').read()
    ch = [f for f in os.listdir(os.path.join(nav, 'chunks'))][0]
    base = int(ch.split('-')[1].split('.')[0])
    d = open(os.path.join(nav, 'chunks', ch), 'rb').read()
    toff, _, cells, cols, rows = GB.nav_layout(h)
    c0, c1 = rep['nav']['cols']
    r0, r1 = rep['nav']['rows']
    parts, game = ({}, {}), set()
    for c in range(c0 - 1, c1 + 2):
        for r in range(r0 - 1, r1 + 2):
            if 0 <= c < cols and 0 <= r < rows and not (c0 <= c <= c1 and r0 <= r <= r1) and \
                    struct.unpack_from('<H', h, cells + 2 * (r * cols + c))[0]:
                game.add((c, r))           # the game's tiles round the block
    for c in range(c0, c1 + 1):
        for r in range(r0, r1 + 1):
            t = struct.unpack_from('<H', h, cells + 2 * (r * cols + c))[0]
            if not t:
                continue
            e = struct.unpack_from('<4I', h, toff + 16 * (t - 1))
            if e[1] < base:
                continue        # the game's own tile (outside the block's land)
            o = e[1] - base
            parts[0][(c, r)] = NT.parse(d[o:o + e[3]])
            parts[1][(c, r)] = NT.parse(d[o + e[3]:o + e[2]])
    return parts, game


def check_nav(parts, game, rep, F, P, rng):
    bad = []
    for layer in (0, 1):
        for t, p in parts[layer].items():
            bad += ['%s %s: %s' % ('AB'[layer], t, m) for m in NT.check_part(p)]
        for m in NT.check_cross(parts[layer]):
            if 'not built' not in m:
                bad.append('%s %s' % ('AB'[layer], m))
        for t, p in parts[layer].items():       # links out of the block: to the game's own sea tiles only
            for i, q in enumerate(p['polys']):
                for j, (_, fl) in enumerate(q['links']):
                    s = (fl >> 4) & 3
                    o = (t[0] + NT.SIDE_D[s][0], t[1] + NT.SIDE_D[s][1])
                    if fl & 0xC000 == 0xC000 and o not in parts[layer] and not (rep['args']['zip'] and o in game):
                        bad.append('%s %s poly %d edge %d links to a tile that is not there' % ('AB'[layer], t, i, j))
    # heights in layer A at random points inside polygons (fan triangles) against the field
    pts, kinds, step = [], {1: 0, 2: 0}, NT.TILE / GB.NAV_CELLS
    for (c, r), p in parts[0].items():
        ox, oy, oz, _ = p['origin']
        V = np.asarray(p['verts'], np.float64)
        for q in p['polys']:
            kinds[q['kind']] = kinds.get(q['kind'], 0) + 1
            if q['kind'] != 2:
                continue
            idx = q['idx']
            j = 1 + rng.integers(0, len(idx) - 2)
            tri = V[[idx[0], idx[j], idx[j + 1]]]
            w = -np.log(rng.random(3))
            w /= w.sum()
            pt = (tri * w[:, None]).sum(axis=0)
            pts.append([ox + pt[0] * 0.1, oy + pt[1] * 0.1, oz + pt[2] * 0.1] +
                       [o + (math.floor(v / step) + d) * step * 0.1 for d in (0, 1) for o, v in ((ox, pt[0]), (oz, pt[2]))])
    if not kinds[2]:
        bad.append('no navmesh on the land')
    errs = off = np.zeros(1)
    if pts:
        x, y, z, x0, z0, x1, z1 = np.asarray(pts).T
        hf = field_height(F, P, rep['window'], x, z)
        on = hf > 0.5
        if on.any():
            cs = [GB.SEA_Y + field_height(F, P, rep['window'], cx[on], cz[on]) for cx in (x0, x1) for cz in (z0, z1)]
            field = GB.SEA_Y + hf[on]
            errs, off = np.abs(field - y[on]), off_by(y[on], field, cs)
    p99 = float(np.percentile(off, 99))
    bad += too_far('navmesh', p99, rep['args']['nav_tol'])
    return {'tiles': len(parts[0]), 'polygons': sum(len(p['polys']) for p in parts[0].values()),
            'polygons_max_tile': max((len(p['polys']) for p in parts[0].values()), default=0), 'kinds': kinds,
            'height_err_p99': round(float(np.percentile(errs, 99)), 3), 'height_err_max': round(float(errs.max()), 3),
            'height_off_p99': round(p99, 3)}, bad


class Graph:
    """Polygons of layer A as a graph: nodes are edge midpoints, joined inside each polygon."""
    def __init__(self, parts):
        self.poly = {}
        for t, p in parts.items():
            ox, _, oz, _ = p['origin']
            for i, q in enumerate(p['polys']):
                pts = [(ox + p['verts'][k][0] * 0.1, oz + p['verts'][k][2] * 0.1) for k in q['idx']]
                nb = []
                for j, (n, fl) in enumerate(q['links']):
                    if fl & 0xC000 == 0x4000:
                        nb.append((j, (t, n)))
                    elif fl & 0xC000 == 0xC000:
                        s = (fl >> 4) & 3
                        o = (t[0] + NT.SIDE_D[s][0], t[1] + NT.SIDE_D[s][1])
                        if o in parts:
                            nb.append((j, (o, n)))
                self.poly[(t, i)] = (pts, nb)

    def find(self, x, z):
        for k, (pts, _) in self.poly.items():
            n = len(pts)
            if all(GB.cross2(pts[j], pts[(j + 1) % n], (x, z)) <= 1e-6 for j in range(n)):
                return k
        return None

    def path(self, a, b, points=False):
        s, g = self.find(*a), self.find(*b)
        if s is None or g is None:
            return None
        dist = {s: 0.0}
        at = {s: a}
        prev = {s: None}
        pq = [(math.dist(a, b), 0.0, s)]
        while pq:
            _, d0, k = heapq.heappop(pq)
            if k == g:
                if points:
                    pts, x = [b], k
                    while x is not None:
                        pts.append(at[x])
                        x = prev[x]
                    return d0 + math.dist(at[k], b), pts[::-1]
                return d0 + math.dist(at[k], b)
            if d0 > dist.get(k, 1e18):
                continue
            pts, nb = self.poly[k]
            for j, o in nb:
                m = ((pts[j][0] + pts[(j + 1) % len(pts)][0]) / 2, (pts[j][1] + pts[(j + 1) % len(pts)][1]) / 2)
                nd = d0 + math.dist(at[k], m)
                if nd < dist.get(o, 1e18):
                    dist[o] = nd
                    at[o] = m
                    prev[o] = k
                    heapq.heappush(pq, (nd + math.dist(m, b), nd, o))
        return (float('inf'), []) if points else float('inf')


def main(out):
    rng = np.random.default_rng(7)
    rep, F, P = load_build(out)
    res, bad = {}, []
    res['collision'], b = check_collision(out, rep, F, P, rng)
    bad += b
    parts, game = read_tiles(out, rep)
    res['nav'], b = check_nav(parts, game, rep, F, P, rng)
    bad += b
    G = Graph(parts[0])
    res['paths'] = []
    for name, a, b2 in rep.get('paths', []):
        L = G.path(tuple(a), tuple(b2))
        res['paths'].append({'name': name, 'from': a, 'to': b2, 'straight': round(math.dist(a, b2), 1),
                             'path': None if L is None or math.isinf(L) else round(L, 1)})
        if L is None or math.isinf(L):
            bad.append('path %s: %s' % (name, 'no navmesh under an end of it' if L is None else 'no way between its ends'))
    res['problems'] = bad[:200]
    res['problem_count'] = len(bad)
    json.dump(res, open(os.path.join(out, 'check.json'), 'w'), indent=1)
    print(json.dumps({k: v for k, v in res.items() if k != 'problems'}, indent=1))
    for m in bad[:20]:
        print('PROBLEM', m)
    return 1 if bad else 0
