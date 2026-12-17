"""Enemy navmesh tile parts ('NVPT', in map/ma9990.winvda): parse, write, the derived data, and checks. Our code.

A tile entry of the navmesh header (map/ma9990.winvhe: 16 bytes = 3, data offset, length, offset of the second part)
holds two parts: A (base height -80.6, detailed) and B (base -81.0, coarse). A part (offsets from its start):
  +0 'NVPT', +4 0x1013, +8 col u16, row u16, +12 max xyz (corner x + 300, 1500, corner z + 300), +24 min xyz (corner x,
  -1000, corner z), +36 0.1,
  +40 polygons (offset, count)     8 bytes: u8 vertex count (3-6), u8 kind (1 sea, 2 land in ours), u16 0, u32 data offset
  +48 vertices (offset 0x8c, count) u16 x, y, z in 0.1 m from the origin (+92)
  +56 polygon data (offset, bytes) n vertex ids (clockwise in x-z), (n - 2) slope ids (fan triangles (v0, vi, vi+1); 0 =
                                   flat), n links (u16 polygon, u16 flags: 0x4000 | its edge = this tile, 0xC000 | side
                                   << 4 | its edge = the next tile (side 0 +x, 1 +z, 2 -x, 3 -z), 0 = wall), n(n-1)/2
                                   bytes = ceil(4 x meters between the midpoints of each pair of edges, capped 255),
                                   padded to 2
  +64 pieces (offset, count)       a byte per polygon: its connected piece in the tile
  +72 box tree (offset, count)     16 bytes: u16 max xyz, min xyz (x, z in 0.1 m from the origin; y = (world y + 1000) x
                                   10, world based: vertex units find nothing), u16 first, u16 count (0x1000 = an inner
                                   node of 4 x 4 children listed from first; else count polygons from first)
  +80 list offset (u16s for the tree), +84 slopes offset, +88 count (8 bytes: -dy/dx, -dy/dz)
  +92 origin x, base y, origin z, 0.1
  +108 / +116 two (offset, count) lists the game has in some tiles with several pieces; ours leave them empty, as 1218
       of the game's own multi-piece tiles do.
Order in the file: header, vertices, pad 4, slopes, polygons, polygon data, pieces (pad 4), tree, list, pad to 1 KB.
"""
import math
import struct

UNIT = 0.1
TILE_M = 300.0
TILE = 3000                   # units a tile side
LAYER_BASE = (-80.6, -81.0)   # part A, part B
SIDE_D = {0: (1, 0), 1: (0, 1), 2: (-1, 0), 3: (0, -1)}
MAX_VERTS = 6


def parse(b):
    w = struct.unpack_from('<23I', b, 0)
    if b[:4] != b'NVPT':
        raise ValueError('not a navmesh part')
    p = {'col': w[2] & 0xffff, 'row': w[2] >> 16, 'origin': struct.unpack_from('<4f', b, 92),
         'bounds': struct.unpack_from('<6f', b, 12), 'extra': bytes(b[108:140])}
    p['verts'] = [struct.unpack_from('<3H', b, w[12] + 6 * i) for i in range(w[13])]
    p['slopes'] = [struct.unpack_from('<2f', b, w[21] + 8 * i) for i in range(w[22])]
    polys = []
    for i in range(w[11]):
        n, k, _, po = struct.unpack_from('<BBHI', b, w[10] + 8 * i)
        idx = struct.unpack_from('<%dH' % n, b, po)
        sl = struct.unpack_from('<%dH' % (n - 2), b, po + 2 * n)
        L = struct.unpack_from('<%dH' % (2 * n), b, po + 2 * n + 2 * (n - 2))
        q = po + 2 * n + 2 * (n - 2) + 4 * n
        polys.append({'n': n, 'kind': k, 'idx': idx, 'slope': sl,
                      'links': [(L[2 * j], L[2 * j + 1]) for j in range(n)],
                      'pairs': bytes(b[q:q + n * (n - 1) // 2 + (n * (n - 1) // 2) % 2])})
    p['polys'] = polys
    p['pieces'] = (w[17], bytes(b[w[16]:w[16] + w[11]]))
    p['tree'] = [struct.unpack_from('<8H', b, w[18] + 16 * i) for i in range(w[19])]
    end = 0
    for t in p['tree']:
        end = max(end, t[6] + (t[7] >> 8 if t[7] >= 0x100 else t[7]))   # inner: children << 8
    p['list'] = struct.unpack_from('<%dH' % end, b, w[20])
    return p


def _pad(buf, a):
    buf += b'\0' * (-len(buf) % a)


def write(p):
    b = bytearray(0x8c)
    for v in p['verts']:
        b += struct.pack('<3H', *v)
    _pad(b, 4)
    o_sl = len(b)
    for s in p['slopes']:
        b += struct.pack('<2f', *s)
    o_po = len(b)
    b += b'\0' * (8 * len(p['polys']))
    o_pd = len(b)
    for i, q in enumerate(p['polys']):
        n = q['n']
        struct.pack_into('<BBHI', b, o_po + 8 * i, n, q['kind'], 0, len(b))
        b += struct.pack('<%dH' % n, *q['idx']) + struct.pack('<%dH' % (n - 2), *q['slope'])
        for l in q['links']:
            b += struct.pack('<2H', *l)
        b += q['pairs']
        _pad(b, 2)
    _pad(b, 4)
    pd_size = len(b) - o_pd
    o_pc = len(b)
    b += p['pieces'][1]
    _pad(b, 4)
    o_tr = len(b)
    for t in p['tree']:
        b += struct.pack('<8H', *t)
    o_li = len(b)
    b += struct.pack('<%dH' % len(p['list']), *p['list'])
    _pad(b, 1024)
    struct.pack_into('<4sI', b, 0, b'NVPT', 0x1013)
    struct.pack_into('<2H', b, 8, p['col'], p['row'])
    struct.pack_into('<6f', b, 12, *p['bounds'])
    struct.pack_into('<f', b, 36, UNIT)
    struct.pack_into('<13I', b, 40, o_po, len(p['polys']), 0x8c, len(p['verts']), o_pd, pd_size,
                     o_pc, p['pieces'][0], o_tr, len(p['tree']), o_li, o_sl, len(p['slopes']))
    struct.pack_into('<4f', b, 92, *p['origin'])
    b[108:140] = p.get('extra', bytes(32))
    return bytes(b)


def tile_frame(col, row, grid_x0, grid_z0, base):
    """Bounds and origin of the tile at (col, row) of a grid whose first tile's corner is (grid_x0, grid_z0)."""
    cx, cz = grid_x0 + col * TILE_M, grid_z0 + row * TILE_M
    return (cx + TILE_M, 1500.0, cz + TILE_M, cx, -1000.0, cz), (cx, base, cz, UNIT)


# ---- derived data: a part from vertices, polygons (idx, kind) and links alone ----

def pairs(verts, idx):
    n = len(idx)
    mids = [((verts[idx[j]][0] + verts[idx[(j + 1) % n]][0]) / 2, (verts[idx[j]][2] + verts[idx[(j + 1) % n]][2]) / 2)
            for j in range(n)]
    out = bytearray()
    for a in range(n):
        for c in range(a + 1, n):
            out.append(min(255, math.ceil(4 * math.dist(mids[a], mids[c]) * UNIT - 1e-9)))
    if len(out) % 2:
        out.append(0)
    return bytes(out)


def slopes(verts, polys):
    """Fan triangles' (-dy/dx, -dy/dz); flat ones share entry 0. Returns (table, per-polygon id tuples)."""
    table, ids, seen = [(0.0, 0.0)], [], {}
    for q in polys:
        idx, mine = q['idx'], []
        for j in range(1, len(idx) - 1):
            a, b, c = verts[idx[0]], verts[idx[j]], verts[idx[j + 1]]
            ux, uy, uz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
            vx, vy, vz = c[0] - a[0], c[1] - a[1], c[2] - a[2]
            nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx
            if ny == 0 or (nx == 0 and nz == 0):
                mine.append(0)
                continue
            s = (nx / ny, nz / ny)
            if s not in seen:
                seen[s] = len(table)
                table.append(s)
            mine.append(seen[s])
        ids.append(tuple(mine))
    return table, ids


def pieces(polys):
    n = len(polys)
    par = list(range(n))

    def f(a):
        while par[a] != a:
            par[a] = par[par[a]]
            a = par[a]
        return a
    for i, q in enumerate(polys):
        for nb, fl in q['links']:
            if fl & 0xC000 == 0x4000:
                par[f(i)] = f(nb)
    ids, out = {}, bytearray()
    for i in range(n):
        out.append(ids.setdefault(f(i), len(ids)))
    if len(ids) > 255:
        raise ValueError('more than 255 pieces in a tile')
    return len(ids), bytes(out)


def tree(verts, polys, base, leaf_max=12, depth_max=3):
    """Root over the tile, 4 x 4 cells, busy cells split 4 x 4 again (as the game's tiles). Box heights are world
    based: (y + 1000) x 10 = (base + 1000) x 10 + vertex y."""
    yb = round((base + 1000) * 10)
    boxes = []
    for q in polys:
        xs = [verts[i][0] for i in q['idx']]
        ys = [verts[i][1] for i in q['idx']]
        zs = [verts[i][2] for i in q['idx']]
        boxes.append((min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))
    nodes, lst, pending = [], [], []

    def add(x0, x1, z0, z1, ps, depth):
        nodes.append(None)
        pending.append((len(nodes) - 1, x0, x1, z0, z1, ps, depth))
        return len(nodes) - 1
    add(0, TILE, 0, TILE, list(range(len(polys))), 0)
    k = 0
    while k < len(pending):
        ni, x0, x1, z0, z1, ps, depth = pending[k]
        k += 1
        ylo = yb + min(boxes[i][2] for i in ps) if ps else yb
        yhi = yb + max(boxes[i][3] for i in ps) if ps else yb
        box = (min(TILE, int(x1) + 4), yhi, min(TILE, int(z1) + 4), max(0, int(x0)), ylo, max(0, int(z0)))
        if len(ps) > leaf_max and depth < depth_max:
            first = len(lst)
            lst.extend([0] * 16)
            nodes[ni] = box + (first, 0x1000)
            s, t = (x1 - x0) / 4, (z1 - z0) / 4
            for i in range(4):
                for j in range(4):
                    cx0, cx1, cz0, cz1 = x0 + s * i, x0 + s * (i + 1), z0 + t * j, z0 + t * (j + 1)
                    sub = [p for p in ps if boxes[p][0] <= cx1 and boxes[p][1] >= cx0 and boxes[p][4] <= cz1
                           and boxes[p][5] >= cz0]
                    lst[first + 4 * i + j] = add(cx0, cx1, cz0, cz1, sub, depth + 1)
        else:
            nodes[ni] = box + (len(lst), len(ps))
            lst.extend(ps)
    return nodes, lst


def make_part(col, row, frame, verts, polys):
    """A whole part from vertices (u16 x, y, z), polygons ({'idx', 'kind', 'links'}) and the tile frame."""
    bounds, origin = frame
    table, ids = slopes(verts, polys)
    for q, sl in zip(polys, ids):
        q['n'] = len(q['idx'])
        q['slope'] = sl
        q['pairs'] = pairs(verts, q['idx'])
    nodes, lst = tree(verts, polys, origin[1])
    return write({'col': col, 'row': row, 'bounds': bounds, 'origin': origin, 'verts': verts, 'slopes': table,
                  'polys': polys, 'pieces': pieces(polys), 'tree': nodes, 'list': lst})


# ---- checks ----

def check_part(p):
    """Problems inside one part: vertex counts, winding, convexity, internal links, tree coverage."""
    bad = []
    V = p['verts']
    for i, q in enumerate(p['polys']):
        n = q['n']
        if not 3 <= n <= MAX_VERTS:
            bad.append('poly %d has %d vertices' % (i, n))
        pts = [V[k] for k in q['idx']]
        area = sum(pts[j][0] * pts[(j + 1) % n][2] - pts[(j + 1) % n][0] * pts[j][2] for j in range(n))
        if area >= 0:
            bad.append('poly %d is not clockwise' % i)
        for j in range(n):
            a, b, c = pts[j], pts[(j + 1) % n], pts[(j + 2) % n]
            if (b[0] - a[0]) * (c[2] - b[2]) - (b[2] - a[2]) * (c[0] - b[0]) > 0:
                bad.append('poly %d is not convex at %d' % (i, j))
        for j, (nb, fl) in enumerate(q['links']):
            if fl & 0xC000 == 0x4000:
                e = fl & 0xF
                if nb >= len(p['polys']) or p['polys'][nb]['links'][e] != (i, 0x4000 | j):
                    bad.append('poly %d edge %d: link %d/%d has no partner' % (i, j, nb, e))
                else:
                    r = p['polys'][nb]
                    a, b = V[q['idx'][j]], V[q['idx'][(j + 1) % n]]
                    c, d = V[r['idx'][e]], V[r['idx'][(e + 1) % r['n']]]
                    if (a[0], a[2]) != (d[0], d[2]) or (b[0], b[2]) != (c[0], c[2]):
                        bad.append('poly %d edge %d: linked edge does not match' % (i, j))
    seen = set()
    for t in p['tree']:
        if t[7] < 0x100:
            seen.update(p['list'][t[6]:t[6] + t[7]])
    if seen != set(range(len(p['polys']))):
        bad.append('%d polygons are in no tree leaf' % (len(p['polys']) - len(seen & set(range(len(p['polys']))))))
    return bad


def check_cross(parts):
    """Links between tiles: parts {(col, row): parsed part} of one layer. Every 0xC000 link has its partner back."""
    bad = []
    for (c, r), p in parts.items():
        V = p['verts']
        for i, q in enumerate(p['polys']):
            for j, (nb, fl) in enumerate(q['links']):
                if fl & 0xC000 != 0xC000:
                    continue
                s, e = (fl >> 4) & 3, fl & 0xF
                o = parts.get((c + SIDE_D[s][0], r + SIDE_D[s][1]))
                if o is None:
                    bad.append('%s poly %d edge %d links to a tile that is not built' % ((c, r), i, j))
                    continue
                if nb >= len(o['polys']) or o['polys'][nb]['links'][e] != (i, 0xC000 | ((s + 2) % 4) << 4 | j):
                    bad.append('%s poly %d edge %d: cross link has no partner' % ((c, r), i, j))
    return bad
