"""Ground from a heightfield: collision bodies, enemy navmesh tiles and drawn ground for land of our own, as map pieces.

A heightfield of our own (heights over the sea on a square grid, plus where it is ground) becomes:
  - collision: an error-bounded triangle mesh (a right-triangulated irregular network over the grid's corners), cut into
    square blocks, each block one static body in a region collision file; shipped as `bodies-<name>.bin`;
  - navmesh: 300 m tiles of convex polygons (3-6 vertices) from the same kind of mesh at ~4.7 m, flat parts merged
    into bigger polygons, walls (too steep) left out; both layers (A, B); shipped as tile pieces;
  - with --draw, the ground the player sees: the collision's triangles in a ground file (map_pieces.write_ground), drawn
    in a material of one of the game's prop groups by the pieces' ground line.
All are made through `tools/map_pieces.py make`, so the mod holds only our own records, shapes and tiles. Nothing of
the game's is copied: body and shape headers are written from our own field values (havok_tag.py, havok_mesh.py); the
game's files are read at build time on the player's own machine for type numbers, the body array, the navmesh tile
table and (zip) to check that the tiles round our land are plain sea squares, whose links our tiles answer.

  python tools/ground_builder.py build OUT --field FILE --game GAME [placement] [options]
      OUT: a work folder; the pieces go to OUT/ma9990.pieces (copy it to <mod>/romfs/map/ma9990.pieces).
      FILE: a heightfield as .npz: h (float32 [rows, cols], meters over the sea, rows by y, square), cell (meters),
      x0, y0 (the first texel's corner in the field plane) and optionally anchors ([n, 4]: x, y, radius, 0; named a0,
      a1, ... for --carve and --detail).
      GAME: the game's ma9990.winvhe, ma9990.winvda and map__mapcoli__<name>.wihkar (as for map_pieces.py), and for
      --draw ma9990.wismhd.
  python tools/ground_builder.py check OUT   validate a build offline (shapes read back, tile links, heights, paths)

Placement (field plane meters (fx, fy) -> game (x, z); game y = SEA_Y + height):
  --chart CX,CZ,C   turned by C degrees and mirrored, the field's origin at CX,CZ:
                    (x - CX, z - CZ) = (fx cos C + fy sin C, fx sin C - fy cos C)
  --window FX0,FY0,FX1,FY1 --at X,Z   only that window of the field, with the chart's turn, its center placed at X,Z
Sampling is bilinear between texel centers; ground is where the height is > 0 (land under the sea gets no collision
and no navmesh).
"""
import argparse
import collections
import heapq
import json
import math
import os
import struct
import sys
import time
import zipfile
import zlib

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import havok_mesh  # noqa: E402
import havok_tag  # noqa: E402
import map_pieces  # noqa: E402
import navmesh_tiles as NT  # noqa: E402

SEA_Y = -80.0
DRAW_FILE = 'ground.xgm'           # the drawn ground's file in the pieces folder
NAV_CELLS = 64                      # nav lattice cells a tile side (300 m / 64 = 4.69 m)
AREA0 = 10000.0                     # the map's first area, each way from its middle (wismhd t10 entry 0)
GRID0 = (-12000.0, -12000.0, 81, 81)   # the world grid: first tile corner x, z, cols, rows (a grow keeps the corner)
SQUARE = [(0, 3000), (3000, 3000), (3000, 0), (0, 0)]   # a plain sea tile's corners, its edges +z, +x, -z, -x
SQUARE_EDGE = {1: 0, 0: 1, 3: 2, 2: 3}                  # side -> that square's edge on it


# ---------------------------------------------------------------- heightfield

class Field:
    def __init__(self, h, cell, x0, y0, anchors=()):
        self.h = np.ascontiguousarray(h, np.float32)
        self.n = self.h.shape[0]
        self.cell, self.x0, self.y0 = float(cell), float(x0), float(y0)
        self.anchors = list(anchors)
        self.carves = []

    def anchor(self, name):
        for a in self.anchors:
            if a[0] == name:
                return a
        raise SystemExit('no anchor %s in the field (%s)' % (name, ', '.join(a[0] for a in self.anchors)))

    def sample(self, fx, fy):
        """Bilinear between texel centers, then our carves; -1000 off the field."""
        v = self.sample_raw(fx, fy)
        for c in self.carves:
            v = c.apply(np.asarray(fx, np.float64), np.asarray(fy, np.float64), v)
        return v

    def sample_raw(self, fx, fy):
        fx = (np.asarray(fx, np.float64) - self.x0) / self.cell - 0.5
        fy = (np.asarray(fy, np.float64) - self.y0) / self.cell - 0.5
        ok = (fx >= 0) & (fy >= 0) & (fx < self.n - 1) & (fy < self.n - 1)
        fxc, fyc = np.clip(fx, 0, self.n - 1.001), np.clip(fy, 0, self.n - 1.001)
        i, j = fxc.astype(np.int64), fyc.astype(np.int64)
        a, b = fxc - i, fyc - j
        H = self.h
        v = (H[j, i] * (1 - a) + H[j, i + 1] * a) * (1 - b) + (H[j + 1, i] * (1 - a) + H[j + 1, i + 1] * a) * b
        return np.where(ok, v, -1000.0)


def load_field(path):
    try:
        with open(path, 'rb') as f:
            z = np.load(f)
            if not isinstance(z, np.lib.npyio.NpzFile):
                raise ValueError('not a .npz file')
            for k in ('h', 'cell', 'x0', 'y0'):
                if k not in z:
                    raise ValueError('no "%s" in it' % k)
            with np.errstate(over='ignore'):
                h = np.asarray(z['h'], np.float32)      # (a height too big for it becomes inf, refused below)
            cell, x0, y0 = (float(z[k].item()) for k in ('cell', 'x0', 'y0'))
            A = np.asarray(z['anchors'], np.float64) if 'anchors' in z else np.zeros((0, 4))
    except (OSError, ValueError, TypeError, EOFError, zipfile.BadZipFile, zlib.error) as e:
        raise SystemExit('%s: not a heightfield this can read: %s' % (path, e))
    if h.ndim != 2 or h.shape[0] != h.shape[1] or h.shape[0] < 2:
        raise SystemExit('%s: "h" is %s, not a square grid of heights' % (path, 'x'.join(map(str, h.shape))))
    if not np.isfinite(h).all() or not cell > 0 or not np.isfinite([cell, x0, y0]).all():
        raise SystemExit('%s: heights, cell and corner must be finite numbers, and cell above 0' % path)
    if A.size and (A.ndim != 2 or A.shape[1] < 3 or not np.isfinite(A[:, :3]).all() or (A[:, 2] < 0).any()):
        raise SystemExit('%s: "anchors" must be rows of finite x, y, radius, 0' % path)
    anchors = [('a%d' % k, *map(float, a[:3])) for k, a in enumerate(A)] if A.size else []
    return Field(h, cell, x0, y0, anchors)


def numbers(opt, spec, fmt, least, most=None):
    """V1,V2,... of an option as finite floats, least to most of them; a wrong one stops with the format it takes."""
    try:
        v = [float(x) for x in spec.split(',')] if spec else []
    except ValueError:
        v = [math.nan]
    if not least <= len(v) <= (most or least) or not all(map(math.isfinite, v)):
        raise SystemExit('%s %s: expected %s, finite numbers' % (opt, spec, fmt))
    return v


def within(opt, v, lo, hi):
    """Stops unless lo <= v <= hi (a nan never is)."""
    if not lo <= v <= hi:
        raise SystemExit('%s %g: from %g to %g' % (opt, v, lo, hi))


def spec_values(opt, spec, fmt, least, most):
    """NAME:V1,V2,... of an option, as (NAME, [floats]); a wrong one stops with the format the option takes."""
    nm, _, v = spec.partition(':')
    if not nm:
        raise SystemExit('%s %s: expected %s' % (opt, spec, fmt))
    return nm, numbers(opt, spec[len(nm) + 1:], fmt, least, most)


class Slot:
    """A slot cut into the ground at an anchor: a corridor W wide and L long whose floor falls from the surface at its
    mouth to `depth` below it, ending in a square chamber C a side centered on the anchor, its floor flat. Walls are
    vertical. The door spot is on the chamber's floor, 3 m from its far wall, on the corridor's line."""
    def __init__(self, F, name, length, width, depth, chamber, bearing=None):
        _, ax, ay, _ = F.anchor(name)
        if bearing is None:          # toward the field's origin
            if math.hypot(ax, ay) < 1e-6:
                raise SystemExit('--carve %s: the anchor is at the field\'s origin; give a bearing' % name)
            d = np.array([-ax, -ay]) / math.hypot(ax, ay)
        else:
            d = np.array([math.cos(math.radians(bearing)), math.sin(math.radians(bearing))])
        self.name, self.d, self.n = name, d, np.array([-d[1], d[0]])
        self.L, self.W, self.depth, self.C = float(length), float(width), float(depth), float(chamber)
        self.E = np.array([ax, ay]) - d * (self.L + self.C / 2)
        self.top = float(F.sample_raw(*self.E))
        far = np.array([ax, ay]) + d * (self.C / 2)
        self.spot = far - d * 3.0
        self.door = far
        self.floor_end = self.top - self.depth

    def apply(self, fx, fy, v):
        u = (fx - self.E[0]) * self.d[0] + (fy - self.E[1]) * self.d[1]
        w = (fx - self.E[0]) * self.n[0] + (fy - self.E[1]) * self.n[1]
        corridor = (u >= 0) & (u <= self.L) & (np.abs(w) <= self.W / 2)
        chamber = (u >= self.L) & (u <= self.L + self.C) & (np.abs(w) <= self.C / 2)
        floor = np.where(chamber, self.floor_end, self.top - self.depth * np.clip(u / self.L, 0, 1))
        return np.where(corridor | chamber, np.minimum(v, floor), v)

    def box(self, margin=20.0):
        """Field-plane bounds of the slot plus a margin."""
        pts = [self.E + s * self.n * self.C / 2 + t * self.d * (self.L + self.C) for s in (-1, 1) for t in (0, 1)]
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        return min(xs) - margin, min(ys) - margin, max(xs) + margin, max(ys) + margin


class Pad:
    """A level pad at an anchor: a disk of radius R at one height, cut and filled, blended into the ground over a rim
    of width rim by a smoothstep of the distance (1 at the disk's edge, 0 at R + rim). The height (field units,
    above sea level) is the given one, or the mean of the ground over the disk, so cut and fill balance."""
    def __init__(self, F, name, radius, rim, height=None):
        _, ax, ay, _ = F.anchor(name)
        self.name, self.c, self.R, self.rim = name, np.array([ax, ay]), float(radius), float(rim)
        if height is None:
            g = np.arange(-self.R, self.R + 0.1, 2.0)
            X, Y = np.meshgrid(g, g)
            m = X ** 2 + Y ** 2 <= self.R ** 2
            hs = F.sample_raw(ax + X[m], ay + Y[m])
            if not (hs > 0).any():
                raise SystemExit('--pad %s: no ground under the pad; give its height' % name)
            height = float(np.mean(hs[hs > 0]))
        self.height = float(height)
        g = np.arange(-self.R, self.R + 0.1, 2.0)
        X, Y = np.meshgrid(g, g)
        m = X ** 2 + Y ** 2 <= self.R ** 2
        d = F.sample_raw(ax + X[m], ay + Y[m]) - self.height
        self.cut, self.fill = float(d[d > 0].sum() * 4), float(-d[d < 0].sum() * 4)   # m3 over the disk

    def apply(self, fx, fy, v):
        r = np.hypot(fx - self.c[0], fy - self.c[1])
        t = np.clip((r - self.R) / self.rim, 0, 1)
        t = t * t * (3 - 2 * t)
        return np.where(r <= self.R + self.rim, self.height * (1 - t) + v * t, v)


class Ramp:
    """A road from a pad's edge along a field-plane bearing (degrees, atan2(y, x)): WIDTH wide, rising or falling at
    SLOPE (whichever way the ground goes) from the pad's height until it meets the ground, cut and filled, with shoulders
    blended into the ground by a smoothstep over SHOULDER m each side. Applied after its pad."""
    def __init__(self, F, pad, bearing, width, slope, shoulder=8.0):
        self.name, self.pad, self.bearing = pad.name, pad, float(bearing)
        self.d = np.array([math.cos(math.radians(bearing)), math.sin(math.radians(bearing))])
        self.n = np.array([-self.d[1], self.d[0]])
        self.W, self.shoulder = float(width), float(shoulder)
        self.S = pad.c + self.d * pad.R                      # the start, on the pad's edge
        u = np.arange(0.0, 2000.0, 1.0)
        surf = F.sample_raw(self.S[0] + u * self.d[0], self.S[1] + u * self.d[1])
        sgn = -1.0 if surf[min(60, len(surf) - 1)] < pad.height else 1.0
        self.slope = sgn * float(slope)
        line = pad.height + self.slope * u
        met = np.nonzero((line - surf) * sgn >= 0)[0]          # the ramp reaches the ground
        met = met[met > 0]
        self.L = float(u[met[0]]) if len(met) else float(u[-1])
        self.top, self.end_h = pad.height, pad.height + self.slope * self.L

    def apply(self, fx, fy, v):
        u = (fx - self.S[0]) * self.d[0] + (fy - self.S[1]) * self.d[1]
        w = np.abs((fx - self.S[0]) * self.n[0] + (fy - self.S[1]) * self.n[1])
        h = self.top + self.slope * np.clip(u, 0, self.L)
        t = np.clip((w - self.W / 2) / self.shoulder, 0, 1)
        t = t * t * (3 - 2 * t)
        inside = (u >= -2.0) & (u <= self.L) & (w <= self.W / 2 + self.shoulder)
        return np.where(inside, h * (1 - t) + v * t, v)


class Placement:
    """Field plane -> game x, z: g = A f + t (A may mirror)."""
    def __init__(self, A, t):
        self.A = np.asarray(A, np.float64)
        self.t = np.asarray(t, np.float64)
        self.Ai = np.linalg.inv(self.A)
        self.mirror = np.linalg.det(self.A) < 0

    def to_game(self, fx, fy):
        return self.A[0, 0] * fx + self.A[0, 1] * fy + self.t[0], self.A[1, 0] * fx + self.A[1, 1] * fy + self.t[1]

    def to_field(self, gx, gz):
        dx, dz = np.asarray(gx) - self.t[0], np.asarray(gz) - self.t[1]
        return self.Ai[0, 0] * dx + self.Ai[0, 1] * dz, self.Ai[1, 0] * dx + self.Ai[1, 1] * dz


def chart_matrix(c_deg):
    c = math.radians(c_deg)
    return [[math.cos(c), math.sin(c)], [math.sin(c), -math.cos(c)]]


# ---------------------------------------------------------------- right-triangulated irregular network

def rtin(H, err_scale, force, block, max_l1, active_blocks):
    """Triangles over the lattice H [rows + 1, cols + 1] (rows, cols multiples of block, a power of 2): each block one
    square, split into right triangles while a hypotenuse midpoint's error (|height - mean of the hypotenuse's ends| x
    err_scale, propagated from finer levels, inf where forced) is over 1, or the hypotenuse is longer than max_l1
    (|dx| + |dy| lattice steps). Errors live on one lattice shared by every block, so neighboring blocks split their
    common sides alike: the mesh has no T-junctions, inside a block or between blocks.
    Returns int32 arrays (ax, ay, bx, by, cx, cy) of the triangles (a, b the hypotenuse, c the right angle)."""
    bys, bxs = np.nonzero(active_blocks)
    x0, y0 = bxs * block, bys * block
    x1, y1 = x0 + block, y0 + block
    lv = [np.stack([np.concatenate(v) for v in ((x0, x1), (y0, y1), (x1, x0), (y1, y0), (x1, x0), (y0, y1))])
          .astype(np.int32)]
    while True:              # down to the last level whose triangles have hypotenuse midpoints on the lattice
        ax, ay, bx, by, cx, cy = lv[-1]
        if (int(ax[0]) + int(cx[0])) % 2 or (int(ay[0]) + int(cy[0])) % 2:
            break            # its children's hypotenuses (a-c, c-b) have no midpoints
        mx, my = (ax + bx) // 2, (ay + by) // 2
        lv.append(np.concatenate([np.stack([ax, ay, cx, cy, mx, my]), np.stack([cx, cy, bx, by, mx, my])], axis=1))
    E = np.zeros(H.shape, np.float32)
    top = lv[0]
    for k in range(len(lv) - 1, -1, -1):
        ax, ay, bx, by, cx, cy = lv[k]
        lv[k] = None         # each level is needed once, finest first; only the top one again for the splits
        mx, my = (ax + bx) // 2, (ay + by) // 2
        e = np.abs(H[my, mx] - 0.5 * (H[ay, ax] + H[by, bx])) * err_scale[my, mx]
        e = np.where(force[my, mx], np.float32(np.inf), e).astype(np.float32)
        if k < len(lv) - 1:
            e = np.maximum(e, np.maximum(E[(ay + cy) // 2, (ax + cx) // 2], E[(by + cy) // 2, (bx + cx) // 2]))
        np.maximum.at(E, (my, mx), e)
    out = []
    cur = top
    while cur.shape[1]:
        ax, ay, bx, by, cx, cy = cur
        if (int(ax[0]) + int(bx[0])) % 2 or (int(ay[0]) + int(by[0])) % 2:
            out.append(cur)
            break
        mx, my = (ax + bx) // 2, (ay + by) // 2
        split = (E[my, mx] > 1.0) | ((np.abs(ax - bx) + np.abs(ay - by)) > max_l1)
        out.append(cur[:, ~split])
        s = cur[:, split]
        ax, ay, bx, by, cx, cy = s
        mx, my = (ax + bx) // 2, (ay + by) // 2
        cur = np.concatenate([np.stack([ax, ay, cx, cy, mx, my]), np.stack([cx, cy, bx, by, mx, my])], axis=1)
    return np.concatenate(out, axis=1)


def near(mask, steps):
    """mask grown by steps lattice points, each step to the 4 neighbors."""
    m = mask.copy()
    for _ in range(steps):
        g = m.copy()
        g[1:, :] |= m[:-1, :]
        g[:-1, :] |= m[1:, :]
        g[:, 1:] |= m[:, :-1]
        g[:, :-1] |= m[:, 1:]
        m = g
    return m


def edge_of(mask):
    """Points of the mask with a 4-neighbor outside it, and points outside with one inside."""
    e = np.zeros_like(mask)
    for sl_a, sl_b in (((slice(1, None), slice(None)), (slice(None, -1), slice(None))),
                       ((slice(None), slice(1, None)), (slice(None), slice(None, -1)))):
        d = mask[sl_a] != mask[sl_b]
        e[sl_a] |= d
        e[sl_b] |= d
    return e


def anchor_mask(gx, gz, anchors_game, pad):
    m = np.zeros(np.broadcast(gx, gz).shape, bool)
    for x, z, r in anchors_game:
        m |= (gx - x) ** 2 + (gz - z) ** 2 < (r + pad) ** 2
    return m


# ---------------------------------------------------------------- collision

def ground_lattice(F, P, window, a, pad=0):
    """The ground in a field window on its corner lattice, pad blocks of sea added on every side, and its triangles:
    the mesh the party walks, which the drawn ground shares. Returns a Namespace: B (block side), i0, j0 (the lattice's
    first field corner), nbx, nby (blocks), H (heights), GX, GZ (game x, z), force, squares (the detail squares), T (the
    land triangles, detail squares left out)."""
    fx0, fy0, fx1, fy1 = window
    B = a.body_cells
    i0 = int(math.floor((fx0 - F.x0) / F.cell)) - pad * B
    j0 = int(math.floor((fy0 - F.y0) / F.cell)) - pad * B
    ni = int(math.ceil((fx1 - F.x0) / F.cell)) - i0 + pad * B
    nj = int(math.ceil((fy1 - F.y0) / F.cell)) - j0 + pad * B
    nbx, nby = -(-ni // B), -(-nj // B)
    I, J = np.meshgrid(np.arange(nbx * B + 1), np.arange(nby * B + 1))
    FX = F.x0 + (i0 + I) * F.cell
    FY = F.y0 + (j0 + J) * F.cell
    H = F.sample(FX, FY).astype(np.float32)
    inwin = (FX >= fx0) & (FX <= fx1) & (FY >= fy0) & (FY <= fy1)
    H = np.where(inwin, H, np.minimum(H, -1.0)).astype(np.float32)   # the window ends in a drop to the sea
    ground = H > 0
    GX, GZ = P.to_game(FX, FY)
    scale = np.full(H.shape, 1.0 / a.tol, np.float32)
    anc = [(*P.to_game(x, y), r) for _, x, y, r in F.anchors]
    scale[anchor_mask(GX, GZ, anc, 150)] = 1.0 / a.fine_tol
    force = near(edge_of(ground), 1)
    # detail squares (per anchor): the coarse mesh is refined to single cells there and those cells are left out; a
    # fine body of their own takes the square
    squares = []
    for name, k, dtol, S in a.detail_t:
        _, x, y, _ = F.anchor(name)
        ci = int(round((x - F.x0) / F.cell)) - i0 - S // 2
        cj = int(round((y - F.y0) / F.cell)) - j0 - S // 2
        if ci < 1 or cj < 1 or ci + S >= H.shape[1] - 1 or cj + S >= H.shape[0] - 1:
            raise SystemExit('detail square of %s leaves the window' % name)
        force[cj - 1:cj + S + 2, ci - 1:ci + S + 2] = True
        squares.append((name, ci, cj, k, dtol, S))
    act = near(ground, 1)[:-1, :-1].reshape(nby, B, nbx, B).any(axis=(1, 3))
    T = rtin(H, scale, force, B, a.max_leg_cells * 2, act)
    ax, ay, bx, by, cx, cy = T
    hmax = np.maximum(np.maximum(H[ay, ax], H[by, bx]), H[cy, cx])
    keep = hmax > 0
    for _, ci, cj, _, _, S in squares:
        inside = np.ones(T.shape[1], bool)
        for xs, ys in ((ax, ay), (bx, by), (cx, cy)):
            inside &= (xs >= ci) & (xs <= ci + S) & (ys >= cj) & (ys <= cj + S)
        keep &= ~inside
    return argparse.Namespace(B=B, i0=i0, j0=j0, nbx=nbx, nby=nby, H=H, GX=GX, GZ=GZ, force=force, squares=squares,
                              T=T[:, keep])


def detail_lattice(F, P, g, square, max_leg_cells):
    """A detail square of lattice g on its own finer one: (its corner lattice's game x, its z, its heights, the land
    triangles)."""
    _, ci, cj, k, dtol, S = square
    n = S * k
    I2, J2 = np.meshgrid(np.arange(n + 1), np.arange(n + 1))
    fx = F.x0 + (g.i0 + ci) * F.cell + I2 * (F.cell / k)
    fy = F.y0 + (g.j0 + cj) * F.cell + J2 * (F.cell / k)
    H2 = F.sample(fx, fy).astype(np.float32)
    g2 = H2 > 0
    steep = np.zeros(H2.shape, bool)
    step = F.cell / k
    dzs = np.abs(np.diff(H2, axis=0)) > step
    dxs = np.abs(np.diff(H2, axis=1)) > step
    steep[1:, :] |= dzs
    steep[:-1, :] |= dzs
    steep[:, 1:] |= dxs
    steep[:, :-1] |= dxs
    T2 = rtin(H2, np.full(H2.shape, 1.0 / dtol, np.float32), near(steep | edge_of(g2), 1), n,
              max_leg_cells * k * 2, np.ones((1, 1), bool))
    x2, y2 = T2[0::2], T2[1::2]
    T2 = T2[:, H2[y2, x2].max(axis=0) > 0]
    GX2, GZ2 = P.to_game(fx, fy)
    return GX2, GZ2, H2, T2


def build_collision(F, P, window, a):
    """Triangles (game space) of the ground in a field window, cut into blocks. Returns [(corner x, z, tris local)],
    stats."""
    g = ground_lattice(F, P, window, a)
    B, i0, j0, nbx, nby, H, GX, GZ, T = g.B, g.i0, g.j0, g.nbx, g.nby, g.H, g.GX, g.GZ, g.T
    ax, ay, bx, by, cx, cy = T
    blk = (ay // B) * nbx + (ax // B)          # a triangle lies in one block (the block squares are the top level)
    groups = collections.defaultdict(list)
    for k in range(T.shape[1]):
        groups[int(blk[k])].append(k)
    Y = SEA_Y + H
    bodies = []
    for b, ks in sorted(groups.items()):
        bi, bj = b % nbx, b // nbx
        ox, oz = P.to_game(F.x0 + (i0 + bi * B) * F.cell, F.y0 + (j0 + bj * B) * F.cell)
        ox, oz = float(round(ox)), float(round(oz))
        tris = []
        for k in ks:
            pts = []
            for (px, py) in ((ax[k], ay[k]), (bx[k], by[k]), (cx[k], cy[k])):
                pts.append((float(GX[py, px]) - ox, float(Y[py, px]), float(GZ[py, px]) - oz))
            # faces up in game space: normal (b - a) x (c - a) has y > 0
            p0, p1, p2 = pts
            ny = (p1[2] - p0[2]) * (p2[0] - p0[0]) - (p1[0] - p0[0]) * (p2[2] - p0[2])
            if ny < 0:
                pts = [p0, p2, p1]
            tris.append(tuple(pts))
        bodies.append((ox, oz, tris))
    detail = []
    for square in g.squares:
        name, _, _, k, dtol, S = square
        GX2, GZ2, H2, T2 = detail_lattice(F, P, g, square, a.max_leg_cells)
        ox, oz = GX2[0, 0], GZ2[0, 0]
        ox, oz = float(round(ox)), float(round(oz))
        Y2 = SEA_Y + H2
        tris = []
        for kk in range(T2.shape[1]):
            pts = [(float(GX2[T2[2 * v + 1, kk], T2[2 * v, kk]]) - ox, float(Y2[T2[2 * v + 1, kk], T2[2 * v, kk]]),
                    float(GZ2[T2[2 * v + 1, kk], T2[2 * v, kk]]) - oz) for v in range(3)]
            p0, p1, p2 = pts
            if (p1[2] - p0[2]) * (p2[0] - p0[0]) - (p1[0] - p0[0]) * (p2[2] - p0[2]) < 0:
                pts = [p0, p2, p1]
            tris.append(tuple(pts))
        bodies.append((ox, oz, tris))
        detail.append({'anchor': name, 'cell_m': F.cell / k, 'tol': dtol, 'side_m': S * F.cell,
                       'triangles': len(tris)})
    return bodies, {'triangles': int(T.shape[1]) + sum(d['triangles'] for d in detail), 'bodies': len(bodies),
                    'lattice': [int(nbx * B), int(nby * B)], 'detail': detail}


# ---------------------------------------------------------------- the drawn ground

def sea_distance(ground, most):
    """Distance in cells from each lattice point to the nearest ground point, exact up to most (farther: inf)."""
    n = int(math.ceil(most))
    cols = np.arange(ground.shape[1])
    last = np.maximum.accumulate(np.where(ground, cols, -10 ** 6), axis=1)
    nxt = np.minimum.accumulate(np.where(ground, cols, 10 ** 6)[:, ::-1], axis=1)[:, ::-1]
    row = np.minimum(cols - last, nxt - cols).astype(np.float32) ** 2     # along the rows first
    out = row.copy()
    for k in range(1, n + 1):
        np.minimum(out[k:], row[:-k] + k * k, out=out[k:])
        np.minimum(out[:-k], row[k:] + k * k, out=out[:-k])
    d = np.sqrt(out)
    return np.where(d <= most, d, np.inf)


def grid_normals(GX, GZ, H):
    """Unit normals (up) of heights H over a lattice of game x, z (turned and mirrored as it may be)."""
    hj, hi = np.gradient(H.astype(np.float64))
    xj, xi = np.gradient(GX)
    zj, zi = np.gradient(GZ)
    det = xi * zj - xj * zi
    hx = (hi * zj - hj * zi) / det
    hz = (hj * xi - hi * xj) / det
    n = np.stack([-hx, np.ones_like(hx), -hz], axis=-1)
    return n / np.linalg.norm(n, axis=-1, keepdims=True)


def s8(v):
    return np.clip(np.rint(np.asarray(v) * 127), -127, 127).astype(np.int8)


def draw_parts(T):
    """Lattice triangles T in parts a drawn tile can hold, halved at the middle of their longer side until they do."""
    if 3 * T.shape[1] <= map_pieces.GROUND_MAX_INDICES:     # (and so no more vertices than that)
        return [T]
    x, y = T[0] + T[2] + T[4], T[1] + T[3] + T[5]
    c = x if np.ptp(x) >= np.ptp(y) else y
    mid = np.median(c)
    low = c < mid if (c < mid).any() else c <= mid
    return draw_parts(T[:, low]) + draw_parts(T[:, ~low])


def draw_tile(GX, GZ, H, N, T, origin, uv_m):
    """One tile of a ground file from lattice triangles T: (origin, vertices, indices). Texture coordinates run with
    the game's x and z, uv_m meters a unit, so tiles and grounds meet without a seam."""
    corners = np.concatenate([T[[1, 0]], T[[3, 2]], T[[5, 4]]], axis=1)          # y, x: all a, then all b, then all c
    ids = corners[0].astype(np.int64) * GX.shape[1] + corners[1]
    used, inv = np.unique(ids, return_inverse=True)
    j, i = used // GX.shape[1], used % GX.shape[1]
    x, z, y, n = GX[j, i] - origin[0], GZ[j, i] - origin[2], H[j, i] + SEA_Y - origin[1], N[j, i]
    tri = inv.reshape(3, -1)
    pa, pb, pc = ((x[t], z[t]) for t in tri)
    up = (pb[1] - pa[1]) * (pc[0] - pa[0]) - (pb[0] - pa[0]) * (pc[1] - pa[1])   # y of (b - a) x (c - a)
    tri = np.where(up < 0, tri[[0, 2, 1]], tri)
    t = np.stack([1 - n[:, 0] ** 2, -n[:, 0] * n[:, 1], -n[:, 0] * n[:, 2]], axis=-1)    # +x laid on the surface
    t /= np.maximum(np.linalg.norm(t, axis=-1, keepdims=True), 1e-9)
    v = np.zeros(len(used), np.dtype([('p', '<f4', 3), ('uv', '<f4', 2), ('n', 'i1', 4), ('t', 'i1', 4)]))
    v['p'] = np.stack([x, y, z], axis=-1)
    base = [math.floor(origin[0] / uv_m), math.floor(origin[2] / uv_m)]   # whole repeats off, for the float's sake
    v['uv'] = np.stack([(x + origin[0]) / uv_m - base[0], (z + origin[2]) / uv_m - base[1]], axis=-1)
    v['n'][:, :3] = s8(n)
    v['t'][:, :3] = s8(t)
    v['t'][:, 3] = 127
    return origin, v.tobytes(), tri.T.astype('<u2').tobytes()


def build_draw(F, P, window, a):
    """The ground as a ground file draws it (map_pieces.write_ground): the collision's own triangles, and with --shelf,
    round the land, a shelf of sea floor falling to its depth over its width (for a coast with water drawn over it).
    Returns (file bytes, the spot the pieces line gives it, stats)."""
    wide, deep = a.shelf_t
    cells = wide / F.cell
    g = ground_lattice(F, P, window, a, pad=int(math.ceil(cells / a.body_cells)) if wide else 0)
    ground = g.H > 0
    D = np.maximum(g.H, -deep)               # the field's own sea floor, no deeper than the shelf's
    T = g.T
    if wide:
        d = sea_distance(ground, cells)
        t = np.clip(d / cells, 0, 1)
        D = np.where(ground, g.H, np.minimum(D, -deep * t * t * (3 - 2 * t))).astype(np.float32)
        act = np.isfinite(d)
        act = (act[:-1, :-1] | act[1:, :-1] | act[:-1, 1:] | act[1:, 1:]).reshape(g.nby, g.B, g.nbx, g.B).any(axis=(1, 3))
        S = rtin(D, np.where(ground, 0, np.float32(1.0)), g.force, g.B, a.max_leg_cells * 2, act)
        # the coast is at full detail in both meshes, so the land's triangles and these share its edges exactly
        ys, xs = S[1::2], S[0::2]
        S = S[:, ~ground[ys, xs].any(axis=0) & np.isfinite(d[ys, xs]).any(axis=0)]
        shelf = S.shape[1]
        T = np.concatenate([T, S], axis=1)
    else:
        shelf = 0
    N = grid_normals(g.GX, g.GZ, D)
    cx, cz = (float(round(v)) for v in P.to_game((window[0] + window[2]) / 2, (window[1] + window[3]) / 2))
    blk = (np.minimum(np.minimum(T[1], T[3]), T[5]) // g.B) * g.nbx + np.minimum(np.minimum(T[0], T[2]), T[4]) // g.B
    tiles = []
    for b in np.unique(blk):
        j, i = int(b) // g.nbx * g.B, int(b) % g.nbx * g.B
        at = (float(round(float(g.GX[j, i]))), SEA_Y, float(round(float(g.GZ[j, i]))))
        tiles += [draw_tile(g.GX, g.GZ, D, N, t, at, a.draw_t[2]) for t in draw_parts(T[:, blk == b])]
    for square in g.squares:
        GX2, GZ2, H2, T2 = detail_lattice(F, P, g, square, a.max_leg_cells)
        if T2.shape[1]:
            at = (float(round(float(GX2[0, 0]))), SEA_Y, float(round(float(GZ2[0, 0]))))
            D2 = np.maximum(H2, -deep)
            N2 = grid_normals(GX2, GZ2, D2)
            tiles += [draw_tile(GX2, GZ2, D2, N2, t, at, a.draw_t[2]) for t in draw_parts(T2)]
    if len(tiles) > map_pieces.GROUND_MAX_TILES:
        raise SystemExit('%d drawn tiles (at most %d): use a bigger --body-cells' % (
            len(tiles), map_pieces.GROUND_MAX_TILES))
    spot = (cx, SEA_Y, cz)
    blob = map_pieces.write_ground([(tuple(o[q] - spot[q] for q in range(3)), v, ix) for o, v, ix in tiles], a.draw_t[3])
    return blob, spot, {'tiles': len(tiles), 'triangles': sum(len(t[2]) for t in tiles) // 6, 'shelf_triangles': shelf,
                        'vertices': sum(len(t[1]) for t in tiles) // map_pieces.GROUND_VERT, 'bytes': len(blob)}


# ---------------------------------------------------------------- navmesh

def nav_tiles_of(F, P, window, margin, grid):
    gx0, gz0, gcols, grows = grid
    fx0, fy0, fx1, fy1 = window
    cs = [P.to_game(x, y) for x in (fx0, fx1) for y in (fy0, fy1)]
    xs, zs = [c[0] for c in cs], [c[1] for c in cs]
    c0 = int((min(xs) - gx0) // 300) - margin
    c1 = int((max(xs) - gx0) // 300) + margin
    r0 = int((min(zs) - gz0) // 300) - margin
    r1 = int((max(zs) - gz0) // 300) + margin
    if c0 < 0 or r0 < 0 or c1 >= gcols or r1 >= grows:
        raise SystemExit('the navmesh block (cols %d-%d, rows %d-%d) leaves the grid' % (c0, c1, r0, r1))
    return c0, c1, r0, r1


def lattice_units(n):
    """Lattice index (from the block's first tile corner) -> 0.1 m units, exact at tile corners."""
    q, r = np.divmod(n, NAV_CELLS)
    return q * NT.TILE + np.round(r * (NT.TILE / NAV_CELLS)).astype(np.int64)


def cross2(o, a, b):
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])


def fan_rotation(pts):
    """A start vertex whose fan triangles all have area, else None."""
    n = len(pts)
    for r in range(n):
        if all(cross2(pts[r], pts[(r + j) % n], pts[(r + j + 1) % n]) != 0 for j in range(1, n - 1)):
            return r
    return None


def convex_cw(pts):
    """Clockwise in x (right) - z (up) means every turn has cross <= 0; collinear points are allowed."""
    n = len(pts)
    return all(cross2(pts[j], pts[(j + 1) % n], pts[(j + 2) % n]) <= 0 for j in range(n))


def merge_tile(polys, P2):
    """Greedy merge of a tile's polygons (lists of lattice vertex ids, clockwise, same kind only) into convex polygons
    of at most 6 vertices, longest shared edge first. P2: vertex id -> (x, z) lattice integers."""
    alive = {i: (list(v), k) for i, (v, k) in enumerate(polys)}
    owner = {}
    for i, (v, _) in alive.items():
        for j in range(len(v)):
            owner[(v[j], v[(j + 1) % len(v)])] = i
    heap = []

    def push(i):
        v, k = alive[i]
        for j in range(len(v)):
            u, w = v[j], v[(j + 1) % len(v)]
            o = owner.get((w, u))
            if o is not None and o != i and alive[o][1] == k:
                a, b = P2[u], P2[w]
                heapq.heappush(heap, (-((a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2), i, o, u, w))
    for i in list(alive):
        push(i)
    nid = len(polys)
    while heap:
        _, i, o, u, w = heapq.heappop(heap)
        if i not in alive or o not in alive or owner.get((u, w)) != i or owner.get((w, u)) != o:
            continue
        p, k = alive[i]
        q, _ = alive[o]
        if len(p) + len(q) - 2 > NT.MAX_VERTS:
            continue
        s = p.index(w)
        pr = p[s:] + p[:s]                  # w ... u
        t = q.index(u)
        qr = q[t:] + q[:t]                  # u ... w
        m = pr + qr[1:-1]
        if len(set(m)) != len(m):
            continue
        pts = [P2[x] for x in m]
        if not convex_cw(pts):
            continue
        r = fan_rotation(pts)
        if r is None:
            continue
        m = m[r:] + m[:r]
        for x in (i, o):
            v = alive.pop(x)[0]
            for j in range(len(v)):
                owner.pop((v[j], v[(j + 1) % len(v)]), None)
        alive[nid] = (m, k)
        for j in range(len(m)):
            owner[(m[j], m[(j + 1) % len(m)])] = nid
        push(nid)
        nid += 1
    return list(alive.values())


SLOT_FINE = 4                        # carved slots' nav lattice: 4 x finer (1.17 m cells)


def fine_nav(F, P, window, a, grid, c0, r0, c, r, W, N, P2, extra, tile_polys):
    """One tile a carved slot crosses, at a lattice SLOT_FINE x finer: full detail over the slot (so its floor's
    triangles don't touch the walls and the corridor joins the outside), the error bound elsewhere. Points on the
    tile's border are only the coarse lattice's (all of them, as the coarse pass forces there), and nothing within 4
    fine cells of the border is refined, so no fine point lands on an edge a neighbor shares. Coarse-lattice points
    keep the coarse ids (W wide); the others get ids past the coarse lattice, their geometry in extra."""
    K = SLOT_FINE
    Nf = N * K
    i = np.arange(Nf + 1)
    I, J = np.meshgrid(i, i)
    UXf = c * NT.TILE + np.round(I * (NT.TILE / Nf)).astype(np.int64)
    UZf = r * NT.TILE + np.round(J * (NT.TILE / Nf)).astype(np.int64)
    GX = grid[0] + c0 * 300.0 + UXf * 0.1
    GZ = grid[1] + r0 * 300.0 + UZf * 0.1
    FX, FY = P.to_field(GX, GZ)
    Hf = F.sample(FX, FY)
    inwin = (FX >= window[0]) & (FX <= window[2]) & (FY >= window[1]) & (FY <= window[3])
    Hf = np.where(inwin, Hf, -1000.0)
    ground = Hf > 0
    Yf = np.where(ground, SEA_Y + Hf, NT.LAYER_BASE[0]).astype(np.float32)
    step = NT.TILE_M / Nf
    gy = np.zeros(Yf.shape, bool)
    dz = np.abs(np.diff(Yf, axis=0)) > a.max_slope * step
    dx = np.abs(np.diff(Yf, axis=1)) > a.max_slope * step
    gy[1:, :] |= dz
    gy[:-1, :] |= dz
    gy[:, 1:] |= dx
    gy[:, :-1] |= dx
    inslot = np.zeros(Yf.shape, bool)
    for sl in [c for c in F.carves if isinstance(c, Slot)]:   # the slot's outline plus 6 m, along its axis
        along = (FX - sl.E[0]) * sl.d[0] + (FY - sl.E[1]) * sl.d[1]
        across = np.abs((FX - sl.E[0]) * sl.n[0] + (FY - sl.E[1]) * sl.n[1])
        half = np.where(along < sl.L, sl.W / 2, sl.C / 2) + 6.0
        inslot |= (along >= -6.0) & (along <= sl.L + sl.C + 6.0) & (across <= half)
    # outside the slot only the coarse lattice's points, by the coarse pass's rules (error bound, walls and the coast
    # at full coarse detail), so the rest of the tile stays as light as its neighbors
    coarse = (I % K == 0) & (J % K == 0)
    wall = near(gy | edge_of(ground), 1)
    force = inslot & (ground | wall) | ~inslot & coarse & near(wall, K)
    scale = np.full(Yf.shape, 1.0 / a.nav_tol, np.float32)
    scale[~inslot & ~coarse] = 0
    rim = np.zeros(Yf.shape, bool)
    rim[:5, :] = rim[-5:, :] = rim[:, :5] = rim[:, -5:] = True
    scale[rim] = 0
    force[rim] = False
    force[0, ::K] = force[-1, ::K] = force[::K, 0] = force[::K, -1] = True
    T = rtin(Yf, scale, force, Nf, 2 * Nf, np.ones((1, 1), bool))
    ax, ay, bx, by, cx, cy = T

    def P3(x, y):
        return np.stack([UXf[y, x] * 0.1, Yf[y, x], UZf[y, x] * 0.1])
    pa, pb, pc = P3(ax, ay), P3(bx, by), P3(cx, cy)
    u, v = pb - pa, pc - pa
    n = np.stack([u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]])
    slope = np.hypot(n[0], n[2]) / np.maximum(np.abs(n[1]), 1e-9)
    keep = slope <= a.max_slope
    land = ground[ay, ax] | ground[by, bx] | ground[cy, cx]
    T, land = T[:, keep], land[keep]
    base_id = (1 << 40) + (r * 4096 + c) * (Nf + 1) ** 2   # past any coarse id

    def ident(x, y):
        if x % K == 0 and y % K == 0:
            return (r * N + y // K) * W + c * N + x // K
        if x in (0, Nf) or y in (0, Nf):
            raise SystemExit('slot tile %s: a fine point on the tile border' % ((c, r),))
        return base_id + y * (Nf + 1) + x
    for k in range(T.shape[1]):
        pts = [(int(T[0, k]), int(T[1, k])), (int(T[2, k]), int(T[3, k])), (int(T[4, k]), int(T[5, k]))]
        if cross2(*pts) > 0:                 # clockwise in x-z
            pts = [pts[0], pts[2], pts[1]]
        ids = [ident(x, y) for x, y in pts]
        for (x, y), q in zip(pts, ids):
            P2[q] = (int(UXf[y, x]), int(UZf[y, x]))
            if q >= 1 << 40:
                extra[q] = (int(UXf[y, x]), int(UZf[y, x]), float(Yf[y, x]))
        tile_polys[(c, r)].append((ids, 2 if land[k] else 1))


def nav_block(F, P, window, a):
    """The navmesh block's tiles: first and last column, first and last row."""
    c0, c1, r0, r1 = nav_tiles_of(F, P, window, a.nav_margin, a.grid_t)
    if tuple(a.grid_t[:2]) == GRID0[:2] and c0 <= GRID0[2] and r0 <= GRID0[3] and not a.zip:
        # the game's tiles in and round the block link into the cells' old polygons: only --zip's plain sea squares on
        # the block's edge answer them
        raise SystemExit('the navmesh block (cols %d-%d, rows %d-%d) meets the world grid\'s tiles: give --zip' % (
            c0, c1, r0, r1))
    return c0, c1, r0, r1


def build_nav(F, P, window, a, game_nav):
    t0 = time.time()
    grid = a.grid_t
    c0, c1, r0, r1 = nav_block(F, P, window, a)
    game_cells = check_zip_neighbours(game_nav, c0, c1, r0, r1) if a.zip else set()
    nc, nr = c1 - c0 + 1, r1 - r0 + 1
    N = NAV_CELLS
    UX, UZ = lattice_units(np.arange(nc * N + 1)), lattice_units(np.arange(nr * N + 1))   # by column, by row
    GX = (grid[0] + c0 * 300.0 + UX * 0.1)[None, :]
    GZ = (grid[1] + r0 * 300.0 + UZ * 0.1)[:, None]
    FX, FY = P.to_field(GX, GZ)
    Hf = F.sample(FX, FY)
    inwin = (FX >= window[0]) & (FX <= window[2]) & (FY >= window[1]) & (FY <= window[3])
    del FX, FY
    Hf = np.where(inwin, Hf, -1000.0)
    del inwin
    ground = Hf > 0
    Yw = np.where(ground, SEA_Y + Hf, NT.LAYER_BASE[0]).astype(np.float32)
    # walls: lattice points next to a step steeper than max_slope; the coast; forced to full detail
    step = NT.TILE_M / N
    gy = np.zeros(Yw.shape, bool)
    dz = np.abs(np.diff(Yw, axis=0)) > a.max_slope * step
    dx = np.abs(np.diff(Yw, axis=1)) > a.max_slope * step
    gy[1:, :] |= dz
    gy[:-1, :] |= dz
    gy[:, 1:] |= dx
    gy[:, :-1] |= dx
    force = near(gy | edge_of(ground), 1)
    anc = [(*P.to_game(x, y), r) for _, x, y, r in F.anchors]
    scale = np.full(Yw.shape, 1.0 / a.nav_tol, np.float32)
    scale[anchor_mask(GX, GZ, anc, 50)] = 1.0 / a.fine_tol
    for nm, _, _, S in getattr(a, 'detail_t', []):
        _, x, y, _ = F.anchor(nm)
        force |= anchor_mask(GX, GZ, [(*P.to_game(x, y), S * F.cell / 2)], 0)
    if a.zip:
        # the outer ring stays plain sea squares (it answers the game's own sea tiles round it)
        ring = np.zeros(Yw.shape, bool)
        ring[:N + 1, :] = ring[-N - 1:, :] = True
        ring[:, :N + 1] = ring[:, -N - 1:] = True
        if (ground & ring).any():
            raise SystemExit('ground reaches the outer ring of tiles: widen --nav-margin')
    # tiles a carved slot crosses get a finer lattice (fine_nav); their borders stay at full coarse detail here and
    # there, so the neighbors' edges match point for point
    slot_tiles = set()
    for sl in [c for c in F.carves if isinstance(c, Slot)]:
        bx0, by0, bx1, by1 = sl.box(10.0)
        corners = [P.to_game(fx, fy) for fx, fy in ((bx0, by0), (bx0, by1), (bx1, by0), (bx1, by1))]
        cs = [int((gx - grid[0]) // 300) - c0 for gx, _ in corners]
        rs = [int((gz - grid[1]) // 300) - r0 for _, gz in corners]
        slot_tiles |= {(c, r) for c in range(min(cs), max(cs) + 1) for r in range(min(rs), max(rs) + 1)}
    slot_tiles = {t for t in slot_tiles if 0 <= t[0] < nc and 0 <= t[1] < nr}
    for c, r in slot_tiles:
        force[r * N:(r + 1) * N + 1, c * N] = True
        force[r * N:(r + 1) * N + 1, (c + 1) * N] = True
        force[r * N, c * N:(c + 1) * N + 1] = True
        force[(r + 1) * N, c * N:(c + 1) * N + 1] = True
    active = np.ones((nr, nc), bool)
    if not a.zip:       # only tiles near ground (open sea far off the coast gets no navmesh)
        has = ground[:-1, :-1].reshape(nr, N, nc, N).any(axis=(1, 3))
        active = has.copy()
        for _ in range(a.sea_tiles):
            g = active.copy()
            g[1:, :] |= active[:-1, :]
            g[:-1, :] |= active[1:, :]
            g[:, 1:] |= active[:, :-1]
            g[:, :-1] |= active[:, 1:]
            active = g
    T = rtin(Yw, scale, force, N, 2 * N, active)
    ax, ay, bx, by, cx, cy = T
    # walkable: the triangle's plane no steeper than max_slope (sea triangles are flat)
    def P3(x, y):
        return np.stack([UX[x] * 0.1, Yw[y, x], UZ[y] * 0.1])
    pa, pb, pc = P3(ax, ay), P3(bx, by), P3(cx, cy)
    u, v = pb - pa, pc - pa
    n = np.stack([u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]])
    slope = np.hypot(n[0], n[2]) / np.maximum(np.abs(n[1]), 1e-9)
    keep = slope <= a.max_slope
    land = ground[ay, ax] | ground[by, bx] | ground[cy, cx]
    T, land = T[:, keep], land[keep]
    ntri = T.shape[1]
    ax, ay, bx, by, cx, cy = T
    W = nc * N + 1
    vid = lambda x, y: y * W + x            # noqa: E731
    P2 = {}
    tile_polys = collections.defaultdict(list)
    tcol = np.minimum(np.minimum(ax, bx), cx) // N
    trow = np.minimum(np.minimum(ay, by), cy) // N
    extra = {}                               # fine lattice points: id -> (UX, UZ, Y) in the block's units
    for (c, r) in sorted(slot_tiles):
        if active[r, c]:
            fine_nav(F, P, window, a, grid, c0, r0, c, r, W, N, P2, extra, tile_polys)
    for k in range(ntri):
        if (int(tcol[k]), int(trow[k])) in slot_tiles:
            continue
        pts = [(int(ax[k]), int(ay[k])), (int(bx[k]), int(by[k])), (int(cx[k]), int(cy[k]))]
        if cross2(*pts) > 0:                 # clockwise in x-z
            pts = [pts[0], pts[2], pts[1]]
        ids = [vid(x, y) for x, y in pts]
        for (x, y), i in zip(pts, ids):
            P2[i] = (int(UX[x]), int(UZ[y]))      # merge geometry in the units the tile stores
        tile_polys[(int(tcol[k]), int(trow[k]))].append((ids, 2 if land[k] else 1))
    merged = {t: merge_tile(ps, P2) for t, ps in tile_polys.items()}
    # drop small pieces (rock tops, slivers): connected over the whole block
    flat = [(t, v, k) for t, ps in merged.items() for v, k in ps]
    owner = {}
    for i, (_, v, _) in enumerate(flat):
        for j in range(len(v)):
            owner[(v[j], v[(j + 1) % len(v)])] = i
    par = list(range(len(flat)))

    def f(x):
        while par[x] != x:
            par[x] = par[par[x]]
            x = par[x]
        return x
    for (u_, w_), i in owner.items():
        o = owner.get((w_, u_))
        if o is not None:
            par[f(i)] = f(o)
    area = collections.Counter()
    for i, (_, v, _) in enumerate(flat):
        pts = [P2[x] for x in v]
        area[f(i)] += -sum(pts[j][0] * pts[(j + 1) % len(v)][1] - pts[(j + 1) % len(v)][0] * pts[j][1]
                          for j in range(len(v))) / 2 * NT.UNIT ** 2
    keep_i = [i for i in range(len(flat)) if area[f(i)] >= a.min_piece_m2]
    dropped = len(flat) - len(keep_i)
    tiles = collections.defaultdict(list)
    for i in keep_i:
        t, v, k = flat[i]
        tiles[t].append((v, k))
    # outer ring (zip): each tile one square with the plain sea tile's vertex order
    if a.zip:
        for c in range(nc):
            for r in range(nr):
                if c in (0, nc - 1) or r in (0, nr - 1):
                    ps = tiles.get((c, r), [])
                    if len(ps) != 1 or len(ps[0][0]) != 4 or ps[0][1] != 1:
                        raise SystemExit('outer tile %s is not one sea square: widen --nav-margin' % ((c, r),))
                    sq = [vid(c * N + (N if ux else 0), r * N + (N if uz else 0)) for ux, uz in SQUARE]
                    if set(sq) != set(ps[0][0]):
                        raise SystemExit('outer tile %s: the square is not the tile' % ((c, r),))
                    tiles[(c, r)] = [(sq, 1)]
    # links
    index = {}
    for t, ps in tiles.items():
        for k, (v, _) in enumerate(ps):
            for j in range(len(v)):
                index[(v[j], v[(j + 1) % len(v)])] = (t, k, j)
    game_links = 0
    parts = {}
    for layer, base in enumerate(NT.LAYER_BASE):
        parts[layer] = {}
        for (c, r) in [(c, r) for c in range(nc) for r in range(nr) if active[r, c]]:
            ps = tiles.get((c, r), [])
            gc, gr = c0 + c, r0 + r
            verts, vmap, polys = [], {}, []
            for k, (v, kind) in enumerate(ps):
                idx, links = [], []
                for j, x in enumerate(v):
                    if x not in vmap:
                        if x in extra:
                            ux_, uz_, yv = extra[x]
                        else:
                            px, py = x % W, x // W
                            ux_, uz_, yv = UX[px], UZ[py], float(Yw[py, px])
                        lx = int(ux_ - c * NT.TILE)
                        lz = int(uz_ - r * NT.TILE)
                        yy = 0 if kind == 1 and yv <= NT.LAYER_BASE[0] else (
                            max(0, min(65535, int(round((yv - base) / NT.UNIT)))))
                        vmap[x] = len(verts)
                        verts.append((lx, yy, lz))
                    idx.append(vmap[x])
                    o = index.get((v[(j + 1) % len(v)], x))
                    if o is None:
                        side = None
                        if a.zip and len(v) == 4 and (c in (0, nc - 1) or r in (0, nr - 1)):
                            side = {0: 1, 1: 0, 2: 3, 3: 2}[j]          # the square's edge j faces this side
                            dc, dr = NT.SIDE_D[side]
                            if (gc + dc, gr + dr) in game_cells:     # (elsewhere the edge is a wall, as the game's)
                                links.append((0, 0xC000 | side << 4 | SQUARE_EDGE[(side + 2) % 4]))
                                game_links += 1
                                continue
                        links.append((0, 0))
                        continue
                    (ot, ok, oj) = o
                    if ot == (c, r):
                        links.append((ok, 0x4000 | oj))
                    else:
                        s = [s for s in range(4) if (c + NT.SIDE_D[s][0], r + NT.SIDE_D[s][1]) == ot][0]
                        links.append((ok, 0xC000 | s << 4 | oj))
                polys.append({'idx': tuple(idx), 'kind': kind, 'links': links})
            frame = NT.tile_frame(gc, gr, grid[0], grid[1], base)
            if layer == 1:      # the game's B parts sit 0.5 m off the tile corner
                b_, o_ = frame
                frame = (b_, (o_[0] + 0.5, base, o_[2] + 0.5, NT.UNIT))
            parts[layer][(gc, gr)] = NT.make_part(gc, gr, frame, verts, polys)
    npoly = [len(tiles.get((c, r), [])) for c in range(nc) for r in range(nr) if active[r, c]]
    stats = {'tiles': int(active.sum()), 'cols': [c0, c1], 'rows': [r0, r1], 'triangles_walkable': ntri,
             'polygons': sum(npoly), 'polygons_max_tile': max(npoly),
             'polygons_land': sum(k == 2 for ps in tiles.values() for _, k in ps), 'pieces_dropped_polys': dropped,
             'links_to_game': game_links // 2, 'seconds': round(time.time() - t0, 1)}
    return parts, stats


def check_zip_neighbours(game_nav, c0, c1, r0, r1):
    """The tiles round the block must be the game's plain sea squares (read from the player's own file), so their
    links into our outer squares are right. Returns their cells: the sides of the block our squares link out of."""
    h, d = game_nav
    found = set()
    toff, _, cells, cols, rows = nav_layout(h)
    for c in range(c0 - 1, c1 + 2):
        for r in range(r0 - 1, r1 + 2):
            if c0 <= c <= c1 and r0 <= r <= r1:
                continue
            if (c in (c0 - 1, c1 + 1)) and (r in (r0 - 1, r1 + 1)):
                continue        # corners touch no side
            if not (0 <= c < cols and 0 <= r < rows):
                continue        # past the game's grid: no game tile there
            t = struct.unpack_from('<H', h, cells + 2 * (r * cols + c))[0]
            if not t:
                continue        # no navmesh there
            found.add((c, r))
            e = struct.unpack_from('<4I', h, toff + 16 * (t - 1))
            for po, ln in ((e[1], e[3]), (e[1] + e[3], e[2] - e[3])):
                p = NT.parse(d[po:po + ln])
                if len(p['polys']) != 1 or [(v[0], v[2]) for v in p['verts']] != SQUARE or \
                        tuple(p['polys'][0]['idx']) != (0, 1, 2, 3):
                    raise SystemExit('game tile (%d, %d) next to the block is not plain sea: move the land' % (c, r))
    return found


# ---------------------------------------------------------------- output

def find_game(game, name):
    if not os.path.isdir(game):
        raise SystemExit('--game %s: no such folder' % game)
    for cand in (name, 'map__' + name.replace('/', '__'), name.split('/')[-1]):
        for f in os.listdir(game):
            if f.lower() == cand.lower():
                return os.path.join(game, f)
    raise SystemExit('%s not found in %s' % (name, game))


def nav_layout(h):
    """Grid 0 in a nav header, as the header gives it: (tile table offset, tile entries, cell table offset, cols,
    rows). A cell is a u16, row * cols + col, naming a 1-based tile entry (0: no tile); an entry is 4 u32 (kind, data
    offset, size, size of layer A)."""
    ntile, toff = map_pieces.table_at(h, 'tile')
    go = map_pieces.table_at(h, 'grid')[1]
    cols, rows = struct.unpack_from('<II', h, go)
    return toff, ntile, u32(h, go + 36), cols, rows


def u32(b, o):
    return struct.unpack_from('<I', b, o)[0]


def nav_header(game_h, dlen, parts, grid):
    """The game's nav header (grid 0 grown to the grid's size when that is bigger, as map_pieces' grow line builds it)
    with our tiles' entries pointing past the game's data end (dlen bytes), and the chunk of our tiles that goes
    there: (header, chunk, dlen). A cell with no entry gets a new one, the tile table then moved to the header's end
    with them appended; map_pieces make turns that into the grow line, the added entries and the cells set."""
    h = bytearray(game_h)
    if (grid[2], grid[3]) != nav_layout(game_h)[3:]:
        h = map_pieces.nav_grow(game_h, grid[2], grid[3])
        if h is None:
            raise SystemExit("ma9990.winvhe: grid 0 can't be grown in this game's navmesh header")
    toff, ntile, cells, cols, rows = nav_layout(h)
    entries = [h[toff + 16 * k:toff + 16 * k + 16] for k in range(ntile)]
    chunk = bytearray()
    for (c, r) in sorted(parts[0]):
        pa, pb = parts[0][(c, r)], parts[1][(c, r)]
        chunk += b'\0' * ((-(dlen + len(chunk))) % 64)
        off = dlen + len(chunk)
        chunk += pa + pb
        cell = cells + 2 * (r * cols + c)
        t = struct.unpack_from('<H', h, cell)[0]
        if not t:
            entries.append(b'')
            t = len(entries)
            if t > 0xffff:
                raise SystemExit('more navmesh tiles than a cell can name (65535)')
            struct.pack_into('<H', h, cell, t)
        entries[t - 1] = struct.pack('<4I', 3, off, len(pa) + len(pb), len(pa))
    if len(entries) > ntile:
        h += bytes(-len(h) % 16)
        struct.pack_into('<II', h, 8, len(h), len(entries))
        h += b''.join(entries)
    else:
        h[toff:toff + 16 * ntile] = b''.join(entries)
    return h, chunk, dlen


def write_outputs(out, game, coli_name, bodies, parts, grid, draw=None):
    os.makedirs(out, exist_ok=True)
    res = {}
    # collision: the game's file + our bodies (map_pieces make turns the edit into bodies-<name>.bin)
    src = find_game(game, 'mapcoli/%s.wihkar' % coli_name)
    raw, ents, t = havok_tag.load(src)
    blocks = []
    for ox, oz, tris in bodies:
        blob, items, _ = havok_mesh.build(tris)
        blocks.append((blob, items, (ox, 0.0, oz)))
    edited = havok_tag.add_bodies(raw, ents, t, blocks)
    coli_dir = os.path.join(out, 'mapcoli')
    os.makedirs(coli_dir, exist_ok=True)
    cp = os.path.join(coli_dir, coli_name + '.wihkar')
    with open(cp, 'wb') as f:
        f.write(edited)
    res['coli'] = cp
    res['shapes_bytes'] = sum(len(b[0]) for b in blocks)
    game_h = open(find_game(game, 'ma9990.winvhe'), 'rb').read()
    h, chunk, dlen = nav_header(game_h, os.path.getsize(find_game(game, 'ma9990.winvda')), parts, grid)
    nav_dir = os.path.join(out, 'nav')
    chunks = os.path.join(nav_dir, 'chunks')
    os.makedirs(chunks, exist_ok=True)
    for old in os.listdir(chunks):
        os.remove(os.path.join(chunks, old))
    with open(os.path.join(chunks, 'chunk-%d.bin' % dlen), 'wb') as f:
        f.write(chunk)
    with open(os.path.join(nav_dir, 'ma9990.winvhe'), 'wb') as f:
        f.write(h)
    res['nav_bytes'] = len(chunk)
    if draw:      # the ground file and its pieces line
        blob, spot, (group, material, _, _) = draw
        os.makedirs(os.path.join(out, 'draw'), exist_ok=True)
        with open(os.path.join(out, 'draw', DRAW_FILE), 'wb') as f:
            f.write(blob)
        res['lines'] = os.path.join(out, 'draw', 'lines.txt')
        with open(res['lines'], 'w', encoding='ascii', newline='\n') as f:
            f.write('ground wismhd group %d %d %s %.1f %.1f %.1f\n' % (group, material, DRAW_FILE, *spot))
    return res


def make_pieces(out, game, coli_name, lines=None):
    import subprocess
    pieces = os.path.join(out, 'ma9990.pieces')
    cmd = [sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'map_pieces.py'), 'make', pieces,
           '--game', game, '--coli', os.path.join(out, 'mapcoli', coli_name + '.wihkar'),
           '--nav', os.path.join(out, 'nav', 'ma9990.winvhe'), os.path.join(out, 'nav', 'chunks')]
    if lines:
        cmd += ['--place', lines]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('map_pieces make failed:\n' + r.stdout + r.stderr)
    return pieces, r.stdout


# ---------------------------------------------------------------- main

def parse_args(argv):
    # a value that starts with a minus (--grid -12000,...) is one for argparse only as --grid=-12000,...
    argv, out = list(argv), []
    while argv:
        x = argv.pop(0)
        if x in ('--chart', '--window', '--at', '--grid', '--turn') and argv and argv[0][:1] == '-' and \
                argv[0][1:2] in set('0123456789.'):
            x += '=' + argv.pop(0)
        out.append(x)
    argv = out
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    b = sub.add_parser('build')
    b.add_argument('out')
    b.add_argument('--field', required=True)
    b.add_argument('--game', required=True)
    b.add_argument('--chart', help='CX,CZ,C degrees')
    b.add_argument('--window', help='FX0,FY0,FX1,FY1 field meters')
    b.add_argument('--at', help='X,Z: where the window center goes (with --window)')
    b.add_argument('--turn', type=float, default=0.0, help='the turn C in degrees for --window placements')
    b.add_argument('--coli', default='ma00a_grd', help='the collision file the bodies go in')
    b.add_argument('--tol', type=float, default=0.5, help='collision height error bound, m')
    b.add_argument('--fine-tol', type=float, default=0.15, help='collision height error bound near anchors, m')
    b.add_argument('--body-cells', type=int, default=128, help='body block side in field cells (power of 2)')
    b.add_argument('--max-leg-cells', type=int, default=8, help='longest collision triangle hypotenuse, |dx| + |dy| in field cells')
    b.add_argument('--nav-tol', type=float, default=0.5)
    b.add_argument('--max-slope', type=float, default=0.6, help='steepest walkable slope (rise over run)')
    b.add_argument('--min-piece-m2', type=float, default=2000.0)
    b.add_argument('--nav-margin', type=int, default=2, help='tiles of sea round the land')
    b.add_argument('--sea-tiles', type=int, default=1, help='without --zip: tiles of sea kept beyond the ground')
    b.add_argument('--grid', default='%g,%g,%d,%d' % GRID0,
                   help='X0,Z0,COLS,ROWS: grid 0, grown to COLS x ROWS (up to 255 x 255) for land past the world grid; '
                        'the corner stays the game\'s')
    b.add_argument('--zip', action='store_true', help='answer the game sea tiles round the block (inside grid 0)')
    b.add_argument('--detail', action='append', default=[], metavar='ANCHOR[:FACTOR,TOL,SQUARE]',
                   help='finer collision at an anchor: lattice / FACTOR (8), error bound TOL m (0.05), a square of '
                        'SQUARE field cells (32) as a body of its own; the navmesh there at full detail')
    b.add_argument('--carve', action='append', default=[], metavar='ANCHOR:LENGTH,WIDTH,DEPTH,CHAMBER[,BEARING]',
                   help='cut a slot into the ground at an anchor (Slot); the door spot goes in report.json')
    b.add_argument('--pad', action='append', default=[], metavar='ANCHOR:RADIUS,RIM[,HEIGHT]',
                   help='level the ground at an anchor (Pad): a disk at HEIGHT (default: the mean over the disk, so cut '
                        'and fill balance) blended over RIM m; its height and volumes go in report.json')
    b.add_argument('--ramp', action='append', default=[], metavar='ANCHOR:BEARING,WIDTH,SLOPE[,SHOULDER]',
                   help='a road from the pad at ANCHOR along a field-plane bearing (atan2(y, x), degrees) down or up '
                        'to the ground (Ramp); shoulders of SHOULDER m (8)')
    b.add_argument('--draw', metavar='GROUP:MATERIAL[,UV,DISTANCE]',
                   help="also draw the ground, in a material of one of the game's prop groups: UV meters a texture unit "
                        '(100), drawn to DISTANCE m (8000)')
    b.add_argument('--shelf', metavar='WIDTH,DEPTH',
                   help='with --draw: also draw sea floor round the land, falling DEPTH m over WIDTH m (off: where the '
                        "game draws no water, as 40 km out, the floor would show bare)")
    b.add_argument('--path', action='append', default=[], metavar='NAME:FX,FY:FX,FY',
                   help='a test path in field meters, checked offline (check) and kept in report.json')
    c = sub.add_parser('check')
    c.add_argument('out')
    return ap.parse_args(argv)


def apply_carves(F, carve=(), pad=(), ramp=()):
    """The --pad, --ramp and --carve specs onto F, in the one order build and check both use: pads, then each ramp
    from its pad, then slots (a slot cuts into a pad or a ramp). Each is made from the field as it was (sample_raw)."""
    for spec in pad:
        nm, v = spec_values('--pad', spec, 'ANCHOR:RADIUS,RIM[,HEIGHT]', 2, 3)
        for k, what in enumerate(('RADIUS', 'RIM')):
            within('--pad %s: %s' % (spec, what), v[k], 0.1, 5000)
        F.carves.append(Pad(F, nm, *v))
    for spec in ramp:
        nm, v = spec_values('--ramp', spec, 'ANCHOR:BEARING,WIDTH,SLOPE[,SHOULDER]', 3, 4)
        for what, x, lo, hi in zip(('WIDTH', 'SLOPE', 'SHOULDER'), v[1:], (0.1, 0.001, 0.1), (1000, 10, 1000)):
            within('--ramp %s: %s' % (spec, what), x, lo, hi)
        pads = [c for c in F.carves if isinstance(c, Pad) and c.name == nm]
        if not pads:
            raise SystemExit('--ramp %s: no --pad at that anchor' % nm)
        F.carves.append(Ramp(F, pads[0], *v))
    for spec in carve:
        nm, v = spec_values('--carve', spec, 'ANCHOR:LENGTH,WIDTH,DEPTH,CHAMBER[,BEARING]', 4, 5)
        for what, x in zip(('LENGTH', 'WIDTH', 'DEPTH', 'CHAMBER'), v):
            within('--carve %s: %s' % (spec, what), x, 0.1, 5000)
        F.carves.append(Slot(F, nm, *v))


def placement_of(a, F):
    if a.chart and (a.window or a.at):
        raise SystemExit('--chart places the whole field: give it, or --window and --at, not both')
    if a.chart:
        cx, cz, cdeg = numbers('--chart', a.chart, 'CX,CZ,C', 3)
        window = (F.x0, F.y0, F.x0 + F.n * F.cell, F.y0 + F.n * F.cell)
        return Placement(chart_matrix(cdeg), (cx, cz)), window
    if not (a.window and a.at):
        raise SystemExit('give --chart, or --window and --at')
    window = tuple(numbers('--window', a.window, 'FX0,FY0,FX1,FY1', 4))
    if not (window[0] < window[2] and window[1] < window[3]):
        raise SystemExit('--window %s: FX0 below FX1 and FY0 below FY1' % a.window)
    gx, gz = numbers('--at', a.at, 'X,Z', 2)
    A = np.asarray(chart_matrix(a.turn))
    mc = A @ np.array([(window[0] + window[2]) / 2, (window[1] + window[3]) / 2])
    return Placement(A, (gx - mc[0], gz - mc[1])), window


def land_reach(F, P, window):
    """How far the land in the window goes from the middle of the map, in x or z (m); stops when there is none."""
    i = np.arange(F.n) + 0.5
    fx, fy = F.x0 + i * F.cell, F.y0 + i * F.cell
    fx, fy = fx[(fx >= window[0]) & (fx <= window[2])], fy[(fy >= window[1]) & (fy <= window[3])]
    far = 0.0
    for y in fy:                  # (row by row: a big field's points would be gigabytes at once)
        x = fx[F.sample(fx, np.full(fx.shape, y)) > 0]
        if len(x):
            gx, gz = P.to_game(x, np.full(x.shape, y))
            far = max(far, float(np.abs(gx).max()), float(np.abs(gz).max()))
    if not far:
        raise SystemExit('no ground (heights above 0) in the window')
    return far


def clear_build(out, coli):
    """Removes an earlier build's results from OUT, so a build that stops never leaves them to ship: the pieces folder's
    pieces.txt first (without it the game reads none of the folder), then the pieces it names, then the navmesh, drawn
    ground and collision files (also the last build's, when it went into another collision file than `coli`). Other
    files stay."""
    pieces, nav, colis = os.path.join(out, 'ma9990.pieces'), os.path.join(out, 'nav'), {coli}
    try:
        with open(os.path.join(out, 'report.json')) as f:
            last = json.load(f)['coli']
        if not set(last) - map_pieces.COLI_CHARS:
            colis.add(last)
    except (OSError, ValueError, KeyError, TypeError):
        pass
    named = map_pieces.named_before(pieces)
    chunks = os.path.join(nav, 'chunks')
    for path in [os.path.join(pieces, 'pieces.txt')] + [os.path.join(pieces, f) for f in sorted(named)] + \
            [os.path.join(out, 'mapcoli', f + '.wihkar') for f in sorted(colis)] + [os.path.join(nav, 'ma9990.winvhe')] + \
            [os.path.join(chunks, f) for f in (os.listdir(chunks) if os.path.isdir(chunks) else ())] + \
            [os.path.join(out, 'draw', f) for f in (DRAW_FILE, 'lines.txt')] + \
            [os.path.join(out, f) for f in ('report.json', 'check.json')]:
        if os.path.isfile(path):
            os.remove(path)


def cmd_build(a):
    t0 = time.time()
    a.field, a.game, a.out = os.path.abspath(a.field), os.path.abspath(a.game), os.path.abspath(a.out)
    # every option checked before any work, so a typo stops at once rather than after the build
    if not 0 < len(a.coli) < 33 or set(a.coli) - map_pieces.COLI_CHARS:
        raise SystemExit('--coli %s: a collision file name (lower-case letters, digits, _; up to 32)' % a.coli)
    for opt, lo, hi in (('tol', 0.001, 100), ('fine_tol', 0.001, 100), ('nav_tol', 0.001, 100), ('max_slope', 0.01, 10),
                        ('min_piece_m2', 0, 1e9), ('max_leg_cells', 1, 1024), ('nav_margin', 0, 100),
                        ('sea_tiles', 0, 100), ('turn', -360, 360)):
        within('--' + opt.replace('_', '-'), getattr(a, opt), lo, hi)
    if not 2 <= a.body_cells <= 1024 or a.body_cells & (a.body_cells - 1):
        raise SystemExit('--body-cells %d: a power of 2 from 2 to 1024' % a.body_cells)
    paths = []
    for spec in a.path:
        nm, _, rest = spec.partition(':')
        ends = [tuple(numbers('--path', q, 'NAME:FX,FY:FX,FY', 2)) for q in rest.split(':')]
        if not nm or len(ends) != 2:
            raise SystemExit('--path %s: expected NAME:FX,FY:FX,FY' % spec)
        paths.append((nm, ends))
    try:
        gx0, gz0, gc, gr = a.grid.split(',')
        a.grid_t = (float(gx0), float(gz0), int(gc), int(gr))
    except ValueError:
        raise SystemExit('--grid %s: expected X0,Z0,COLS,ROWS' % a.grid)
    a.detail_t = []
    for spec in a.detail:
        nm, vals = spec_values('--detail', spec, 'ANCHOR[:FACTOR,TOL,SQUARE]', 0, 3)
        vals += [8, 0.05, 32][len(vals):]
        k, sq = int(vals[0]), int(vals[2])
        if not 1 <= k <= 64 or k & (k - 1) or not 2 <= sq <= 1024 or sq & (sq - 1) or not 0.001 <= vals[1] <= 100:
            raise SystemExit('--detail %s: FACTOR a power of 2 up to 64, TOL 0.001 to 100, SQUARE a power of 2 from 2 to '
                             '1024' % spec)
        a.detail_t.append((nm, k, vals[1], sq))
    a.draw_t, a.shelf_t = None, (0.0, 40.0)     # no shelf; the land's edge goes at most 40 m under the sea
    if a.shelf is not None and a.draw is None:
        raise SystemExit('--shelf %s: only with --draw' % a.shelf)
    if a.draw is not None:
        group, v = spec_values('--draw', a.draw, 'GROUP:MATERIAL[,UV,DISTANCE]', 1, 3)
        v += [None, 100.0, 8000.0][len(v):]
        lo, hi = map_pieces.GROUND_DRAW
        if not (group.isascii() and group.isdigit() and 0 <= v[0] <= 0xffff and v[0] == int(v[0]) and
                0.1 <= v[1] <= 1e5 and lo <= v[2] <= hi):
            raise SystemExit('--draw %s: a prop group and a material number, UV 0.1 to 100000 m, DISTANCE %g to %g m' % (
                a.draw, lo, hi))
        a.draw_t = (int(group), int(v[0]), v[1], v[2])
    if a.shelf is not None:
        a.shelf_t = tuple(numbers('--shelf', a.shelf, 'WIDTH,DEPTH', 2))
        within('--shelf %s: WIDTH' % a.shelf, a.shelf_t[0], 0.1, 5000)
        within('--shelf %s: DEPTH' % a.shelf, a.shelf_t[1], 1, 1000)
    if a.draw is not None:
        n = map_pieces.table_at(map_pieces.readb(find_game(a.game, 'ma9990.wismhd')), 'group')[0]    # (make needs it too)
        if a.draw_t[0] >= n:
            raise SystemExit('--draw %s: the map has prop groups 0 to %d' % (a.draw, n - 1))
    F = load_field(a.field)
    for nm, *_ in a.detail_t:
        F.anchor(nm)
    apply_carves(F, a.carve, a.pad, a.ramp)
    P, window = placement_of(a, F)
    if a.grid_t[:2] != GRID0[:2] or not (GRID0[2] <= a.grid_t[2] <= map_pieces.NAV_GROW_MAX and
                                         GRID0[3] <= a.grid_t[3] <= map_pieces.NAV_GROW_MAX):
        raise SystemExit('--grid %s: grid 0, the corner %g,%g, from %d x %d up to %d x %d' % (
            a.grid, GRID0[0], GRID0[1], GRID0[2], GRID0[3], map_pieces.NAV_GROW_MAX, map_pieces.NAV_GROW_MAX))
    nav_block(F, P, window, a)      # (stops when the navmesh can't go there)
    far = land_reach(F, P, window)
    for name in ('ma9990.winvhe', 'ma9990.winvda', 'mapcoli/%s.wihkar' % a.coli):
        find_game(a.game, name)
    clear_build(a.out, a.coli)
    bodies, cstats = build_collision(F, P, window, a)
    t1 = time.time()
    nav_h = open(find_game(a.game, 'ma9990.winvhe'), 'rb').read()
    nav_d = open(find_game(a.game, 'ma9990.winvda'), 'rb').read() if a.zip else None
    parts, nstats = build_nav(F, P, window, a, (nav_h, nav_d))
    del nav_d
    draw = dstats = None
    if a.draw_t:
        blob, spot, dstats = build_draw(F, P, window, a)
        draw = (blob, spot, a.draw_t)
    t2 = time.time()
    res = write_outputs(a.out, a.game, a.coli, bodies, parts, a.grid_t, draw)
    pieces, log = make_pieces(a.out, a.game, a.coli, res.get('lines'))
    t3 = time.time()
    report = {'field': os.path.basename(a.field), 'window': window, 'placement': {'A': P.A.tolist(), 't': P.t.tolist()},
              'collision': dict(cstats, seconds=round(t1 - t0, 1), shapes_bytes=res['shapes_bytes']),
              'nav': dict(nstats, bytes=res['nav_bytes']), 'pieces': pieces, 'coli': a.coli,
              'write_seconds': round(t3 - t2, 1),
              'args': {k: v for k, v in vars(a).items() if k not in ('cmd',)}}
    if dstats:
        report['draw'] = dstats
    report['carves'] = []      # each carve in field meters, and its key points in game x, z (y) as placed
    for c in F.carves:
        def g(p):
            x, z = P.to_game(float(p[0]), float(p[1]))
            return [round(float(x), 2), round(float(z), 2)]
        if isinstance(c, Pad):
            report['carves'].append({
                'kind': 'pad', 'anchor': c.name, 'center_field': [round(float(v), 2) for v in c.c],
                'radius': c.R, 'rim': c.rim, 'height_field': round(c.height, 3), 'pad_y': round(SEA_Y + c.height, 2),
                'center_game': g(c.c) + [round(SEA_Y + c.height, 2)],
                'cut_m3': round(c.cut), 'fill_m3': round(c.fill),
                'shape': 'h = pad*(1-t) + ground*t, t = smoothstep(clamp((r - radius) / rim, 0, 1)), r = field-plane '
                         'distance from center_field (meters); r > radius + rim: ground unchanged'})
            continue
        if isinstance(c, Ramp):
            report['carves'].append({
                'kind': 'ramp', 'anchor': c.name, 'bearing': c.bearing, 'dir_field': [round(float(v), 5) for v in c.d],
                'start_field': [round(float(v), 2) for v in c.S], 'width': c.W, 'shoulder': c.shoulder,
                'slope': c.slope, 'length': c.L, 'start_y': round(SEA_Y + c.top, 2), 'end_y': round(SEA_Y + c.end_h, 2),
                'start_game': g(c.S) + [round(SEA_Y + c.top, 2)],
                'end_game': g(c.S + c.d * c.L) + [round(SEA_Y + c.end_h, 2)],
                'shape': 'u = (p - start)·dir, w = |(p - start)·(-dir.y, dir.x)|; where -2 <= u <= length and '
                         'w <= width/2 + shoulder: h = r*(1-t) + h_before*t, '
                         'r = start_height + slope*clamp(u, 0, length), '
                         't = smoothstep(clamp((w - width/2) / shoulder, 0, 1)); applied after the pad, before slots'})
            continue
        report['carves'].append({'kind': 'slot',
            'anchor': c.name, 'length': c.L, 'width': c.W, 'depth': c.depth, 'chamber': c.C,
            'dir_field': [round(float(v), 5) for v in c.d], 'mouth_field': [round(float(v), 2) for v in c.E],
            'surface_at_mouth': round(c.top, 2), 'floor_y': round(SEA_Y + c.floor_end, 2),
            'door_spot_field': [round(float(v), 2) for v in c.spot], 'door_wall_field': [round(float(v), 2) for v in c.door],
            'door_spot_game': g(c.spot) + [round(SEA_Y + c.floor_end, 2)], 'door_wall_game': g(c.door)})
    report['paths'] = []
    for nm, (p0, p1) in paths:
        ends = [P.to_game(*q) for q in (p0, p1)]
        report['paths'].append((nm, [round(float(ends[0][0]), 1), round(float(ends[0][1]), 1)],
                                [round(float(ends[1][0]), 1), round(float(ends[1][1]), 1)]))
    with open(os.path.join(a.out, 'report.json'), 'w') as f:
        json.dump(report, f, indent=1)
    print(json.dumps({k: report[k] for k in ('collision', 'nav', 'draw') if k in report}, indent=1))
    print(log.strip().splitlines()[-1] if log.strip() else '')
    if not nstats['polygons_land']:
        print('note: no navmesh on the land, so enemies can\'t walk there: it is all steeper than --max-slope or in pieces '
              'smaller than --min-piece-m2')
    if far > AREA0:
        print('note: the land goes %.1f km from the middle of the map, and the game keeps collision only to about 10.5 km '
              'until a mod makes the map\'s first area bigger: docs/map-mods.md, "Land far from the middle"' % (far / 1000))


def main(argv=None):
    a = parse_args(argv if argv is not None else sys.argv[1:])
    if a.cmd == 'build':
        cmd_build(a)
    else:
        import ground_check
        sys.exit(ground_check.main(a.out))


if __name__ == '__main__':
    main()
