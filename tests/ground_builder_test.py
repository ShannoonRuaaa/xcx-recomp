"""tools/ground_builder.py on a made-up heightfield (no game files): the collision mesh has no cracks and its shapes
read back exactly with the game's slot orders, the navmesh tiles pass every structural check (vertex counts, winding,
convexity, links answered inside and between tiles, tree coverage), a wall makes the shortest path go round it, and the
drawn ground is the collision's own triangles, with and without a shelf of sea floor round it.

python tests/ground_builder_test.py -v   (needs numpy)
"""
import argparse
import collections
import math
import os
import struct
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
import ground_builder as GB  # noqa: E402
import ground_check as GC  # noqa: E402
import havok_mesh  # noqa: E402
import map_pieces  # noqa: E402
import navmesh_tiles as NT  # noqa: E402


def made_up_field():
    """1.8 km square at 7 m: a dome, a steep ridge across most of it (one end open), a pit below the sea."""
    n, cell = 256, 7.0
    c = (np.arange(n) + 0.5) * cell - n * cell / 2
    X, Y = np.meshgrid(c, c)
    h = 60 + 80 * np.exp(-((X - 300) ** 2 + (Y - 200) ** 2) / 300.0 ** 2)
    ridge = (np.abs(Y) < 25) & (X < 450)
    h = np.where(ridge, h + 120, h)
    h = np.where(np.hypot(X + 500, Y + 500) < 120, -30.0, h)
    edge = np.maximum(np.abs(X), np.abs(Y))
    h = np.where(edge > 800, -5.0, h)
    return GB.Field(h.astype(np.float32), cell, -n * cell / 2, -n * cell / 2, [('camp', -300.0, 300.0, 60.0)])


def args(**kw):
    a = argparse.Namespace(tol=0.5, fine_tol=0.15, body_cells=64, max_leg_cells=8, nav_tol=0.5, max_slope=0.6,
                           min_piece_m2=2000.0, nav_margin=1, sea_tiles=1, zip=False, detail_t=[],
                           grid_t=(-2100.0, -2100.0, 14, 14), draw_t=(1, 0, 50.0, 8000.0), shelf_t=(0.0, 40.0))
    for k, v in kw.items():
        setattr(a, k, v)
    return a


class GroundBuilderTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.F = made_up_field()
        cls.P = GB.Placement(GB.chart_matrix(28.8), (0.0, 0.0))     # mirrored, like the chart
        cls.win = (cls.F.x0, cls.F.y0, cls.F.x0 + cls.F.n * cls.F.cell, cls.F.y0 + cls.F.n * cls.F.cell)

    def test_chart_mapping(self):
        P = GB.Placement(GB.chart_matrix(28.8), (40000.0, 0.0))
        x, z = P.to_game(-883.0, 3542.0)        # a point of the field, turned and mirrored onto the game's x, z
        self.assertAlmostEqual(float(x), 40933, delta=1)
        self.assertAlmostEqual(float(z), -3529, delta=1)
        fx, fy = P.to_field(x, z)
        self.assertAlmostEqual(float(fx), -883.0, places=3)
        self.assertAlmostEqual(float(fy), 3542.0, places=3)

    def test_collision(self):
        bodies, st = GB.build_collision(self.F, self.P, self.win, args())
        self.assertGreater(st['triangles'], 100)
        # no cracks: every edge of the mesh in at most two triangles, and the corners of one never on another's edge
        edges = collections.Counter()
        verts = set()
        for ox, oz, tris in bodies:
            for t in tris:
                pts = [(round(p[0] + ox, 2), round(p[2] + oz, 2)) for p in t]
                verts.update(pts)
                for i in range(3):
                    edges[frozenset((pts[i], pts[(i + 1) % 3]))] += 1
        self.assertLessEqual(max(edges.values()), 2)
        open_edges = [tuple(e) for e, k in edges.items() if k == 1]
        for a, b in open_edges[:2000]:
            for v in verts:
                if v in (a, b):
                    continue
                cr = (b[0] - a[0]) * (v[1] - a[1]) - (b[1] - a[1]) * (v[0] - a[0])
                if abs(cr) < 1e-3 and min(a[0], b[0]) < v[0] < max(a[0], b[0]):
                    self.fail('T-junction at %s on %s-%s' % (v, a, b))
        # every triangle faces up; the shapes read back exactly, never with the identity slot order
        for ox, oz, tris in bodies[:3]:
            for p0, p1, p2 in tris:
                ny = (p1[2] - p0[2]) * (p2[0] - p0[0]) - (p1[0] - p0[0]) * (p2[2] - p0[2])
                self.assertGreaterEqual(ny, 0)
            blob, items, _ = havok_mesh.build(tris)
            back, tags, orders = havok_mesh.decode(blob)
            self.assertNotIn((0, 1, 2, 3), orders)
            q = lambda t: tuple(sorted(tuple(round(c * 512) for c in p) for p in t))   # noqa: E731
            self.assertEqual(sorted(map(q, back)), sorted(map(q, (u for t in tris for u in havok_mesh._split(t)))))
            self.assertEqual(blob[24:29], bytes([7, 2, 4, 0, blob[28]]))

    def drawn(self, a):
        """The drawn ground's triangles in game space (corners to the centimeter), through the ground file."""
        blob, spot, st = GB.build_draw(self.F, self.P, self.win, a)
        draw, tiles = map_pieces.read_ground('ground.xgm', blob)
        self.assertEqual((draw, len(tiles)), (8000.0, st['tiles']))
        out = []
        for at, nv, va, ni, ia in tiles:
            v = np.frombuffer(blob, np.dtype([('p', '<f4', 3), ('uv', '<f4', 2), ('n', 'i1', 4), ('t', 'i1', 4)]), nv, va)
            p = v['p'].astype(np.float64) + at + spot
            for q, axis in ((0, 0), (1, 2)):           # a texture unit every 50 m of game x and z, whole repeats aside
                off = v['uv'][:, q] - p[:, axis] / 50.0
                self.assertLess(np.abs(off - np.round(off)).max(), 1e-3)
                self.assertLess(np.ptp(np.round(off)), 1)
            n, t = v['n'][:, :3] / 127.0, v['t'][:, :3] / 127.0
            self.assertLess(np.abs(np.linalg.norm(n, axis=1) - 1).max(), 0.02)
            self.assertLess(np.abs((n * t).sum(axis=1)).max(), 0.03)
            self.assertGreater(v['n'][:, 1].min(), 0)
            ix = np.frombuffer(blob, '<u2', ni, ia).reshape(-1, 3)
            self.assertEqual(len(np.unique(ix)), nv)
            a_, b_, c_ = p[ix[:, 0]], p[ix[:, 1]], p[ix[:, 2]]
            self.assertGreater(np.cross(b_ - a_, c_ - a_)[:, 1].min(), 0)      # counter-clockwise from above
            out += [tuple(map(tuple, np.round(tri, 2))) for tri in p[ix]]
        self.assertEqual(len(out), st['triangles'])
        return out, st

    def no_cracks(self, tris):
        edges, heights = collections.Counter(), {}
        for t in tris:
            for i in range(3):
                edges[frozenset((t[i], t[(i + 1) % 3]))] += 1
                self.assertEqual(heights.setdefault((t[i][0], t[i][2]), t[i][1]), t[i][1])    # one height a spot
        self.assertLessEqual(max(edges.values()), 2)
        V = np.array([(x, z) for x, z in heights])
        for e in (e for e, k in edges.items() if k == 1):
            (ax, _, az), (bx, _, bz) = e
            d = np.array([bx - ax, bz - az])
            w = V - (ax, az)
            along = (w @ d) / (d @ d)
            off = np.abs(w[:, 0] * d[1] - w[:, 1] * d[0]) / np.linalg.norm(d)
            self.assertFalse(((along > 1e-4) & (along < 1 - 1e-4) & (off < 0.02)).any(), 'T-junction on %s' % (tuple(e),))

    def test_drawn_ground(self):
        bodies, _ = GB.build_collision(self.F, self.P, self.win, args())
        q = lambda t: tuple(sorted(tuple(round(float(c), 1) for c in p) for p in t))   # noqa: E731
        walked = collections.Counter(q([(p[0] + ox, p[1], p[2] + oz) for p in t]) for ox, oz, tris in bodies for t in tris)
        land, st = self.drawn(args())
        self.assertEqual(st['shelf_triangles'], 0)
        self.no_cracks(land)
        drawn = collections.Counter(q(t) for t in land)
        self.assertEqual(sum(drawn.values()), sum(walked.values()))
        # the same triangles: centers within a rounding step (a corner's decimeter may round either way)
        mid = lambda c: np.array(sorted(tuple(np.mean(t, axis=0)) for t in c.elements()))   # noqa: E731
        got, want = mid(drawn), mid(walked)
        self.assertLess(np.abs(got.sum(axis=0) - want.sum(axis=0)).max() / len(want), 0.02)
        near = [np.abs(want - m).max(axis=1).min() for m in got[::7]]
        self.assertLess(max(near), 0.11)

    def test_shelf(self):
        land, _ = self.drawn(args())
        tris, st = self.drawn(args(shelf_t=(100.0, 20.0)))
        self.assertGreater(st['shelf_triangles'], 100)
        self.assertEqual(len(tris), len(land) + st['shelf_triangles'])
        self.no_cracks(tris)                                        # the shelf meets the land edge on edge
        ys = [p[1] for t in tris for p in t]
        self.assertGreaterEqual(min(ys), GB.SEA_Y - 20.01)

    def test_draw_option_checks(self):
        base = ['build', 'out', '--field', 'f', '--game', 'g', '--chart', '0,0,0']
        for more, why in ((['--shelf', '400,40'], 'only with --draw'), (['--draw', 'x:1'], 'a prop group'),
                          (['--draw='], '--draw'),
                          (['--draw', '38:1,100,50'], 'a prop group'), (['--draw', '38:nan'], 'finite'),
                          (['--draw', '38:inf'], 'finite'), (['--draw', '38:70000'], 'a prop group'),
                          (['--draw', '\u00b2:1'], 'a prop group'), (['--draw', '38:1', '--shelf', '0,40'], 'WIDTH'),
                          (['--draw', '38:1', '--shelf', 'a'], 'expected')):
            with self.assertRaises(SystemExit) as e:
                GB.main(base + more)
            self.assertIn(why, str(e.exception))
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, 'ma9990.wismhd'), 'wb') as f:
                f.write(struct.pack('<60I', *[95 if k == 8 else 0 for k in range(60)]))
            with self.assertRaises(SystemExit) as e:
                GB.main(['build', 'out', '--field', 'f', '--game', tmp, '--chart', '0,0,0', '--draw', '95:1'])
            self.assertIn('the map has prop groups 0 to 94', str(e.exception))

    def test_nav(self):
        parts, st = GB.build_nav(self.F, self.P, self.win, args(), None)
        self.assertGreater(st['polygons'], 50)
        for layer in (0, 1):
            parsed = {t: NT.parse(b) for t, b in parts[layer].items()}
            for t, p in parsed.items():
                self.assertEqual(NT.check_part(p), [], t)
                self.assertEqual(NT.write(p), parts[layer][t])
            self.assertEqual(NT.check_cross(parsed), [])
        # the ridge: from one side to the other the path goes round its open end
        A = {t: NT.parse(b) for t, b in parts[0].items()}
        G = GC.Graph(A)
        a = self.P.to_game(0.0, -150.0)
        b = self.P.to_game(0.0, 150.0)
        a, b = (float(a[0]), float(a[1])), (float(b[0]), float(b[1]))
        L = G.path(a, b)
        self.assertIsNotNone(L)
        self.assertGreater(L, 2.5 * math.dist(a, b))
        self.assertLess(L, 1e9)

    def test_carved_slot(self):
        F = made_up_field()
        slot = GB.Slot(F, 'camp', 60, 8, 20, 16)
        F.carves.append(slot)
        bodies, st = GB.build_collision(F, self.P, self.win, args(detail_t=[('camp', 8, 0.05, 32)]))
        self.assertEqual(len(st['detail']), 1)
        ox, oz, tris = bodies[-1]
        sx, sz = (float(v) for v in self.P.to_game(*slot.spot))
        want = GB.SEA_Y + slot.floor_end
        hits = []
        for p0, p1, p2 in tris:
            a, b, c = [(p[0] + ox, p[2] + oz) for p in (p0, p1, p2)]
            d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
            if abs(d) < 1e-9:
                continue
            l1 = ((b[1] - c[1]) * (sx - c[0]) + (c[0] - b[0]) * (sz - c[1])) / d
            l2 = ((c[1] - a[1]) * (sx - c[0]) + (a[0] - c[0]) * (sz - c[1])) / d
            if min(l1, l2, 1 - l1 - l2) >= -1e-9:
                hits.append(l1 * p0[1] + l2 * p1[1] + (1 - l1 - l2) * p2[1])
        self.assertTrue(hits, 'no floor under the door spot')
        self.assertAlmostEqual(min(hits), want, delta=0.1)
        self.assertGreater(float(F.sample_raw(*slot.spot)) + GB.SEA_Y - want, 15)   # the ground stands over it
        # nav: the slot's tiles get the finer lattice, so an enemy can walk from outside the mouth to the door spot
        parts, _ = GB.build_nav(F, self.P, self.win, args(), None)
        parsed = {t: NT.parse(b) for t, b in parts[0].items()}
        for p in parsed.values():
            self.assertEqual(NT.check_part(p), [])
        self.assertEqual(NT.check_cross(parsed), [])
        G = GC.Graph(parsed)
        out = tuple(float(v) for v in self.P.to_game(*(slot.E - slot.d * 30)))
        L = G.path(out, (sx, sz))
        self.assertIsNotNone(L, 'no nav path into the slot')
        self.assertLess(L, 1.3 * math.dist(out, (sx, sz)))

    def test_pad(self):
        F = made_up_field()
        pad = GB.Pad(F, 'camp', 40, 20)
        self.assertAlmostEqual(pad.cut, pad.fill, delta=0.02 * max(pad.cut, 1.0))   # the mean height: they balance
        F.carves.append(pad)
        cx, cy = pad.c
        for r, t in ((0, 0), (20, 1), (39, 2), (39, 4)):
            self.assertAlmostEqual(float(F.sample(cx + r * math.cos(t), cy + r * math.sin(t))), pad.height, places=4)
        far = (cx + 61, cy)
        self.assertEqual(float(F.sample(*far)), float(F.sample_raw(*far)))     # past the rim: the ground as it was

    def test_ramp(self):
        F = made_up_field()
        pad = GB.Pad(F, 'camp', 40, 20)
        F.carves.append(pad)
        ramp = GB.Ramp(F, pad, 30.0, 10, 0.3)
        F.carves.append(ramp)
        self.assertEqual(abs(ramp.slope), 0.3)
        for u in (0.0, ramp.L / 2, ramp.L - 0.5):
            p = ramp.S + ramp.d * u
            self.assertAlmostEqual(float(F.sample(*p)), pad.height + ramp.slope * u, places=3)
            q = p + ramp.n * 4.9          # still on the road, just inside its edge
            self.assertAlmostEqual(float(F.sample(*q)), pad.height + ramp.slope * u, places=3)

    def test_carve_order(self):
        # build and check set carves up through one function: pads, ramps from their pads, then slots, whatever the
        # order of the options
        F = made_up_field()
        GB.apply_carves(F, carve=['camp:60,8,20,16,200'], pad=['camp:40,20'], ramp=['camp:30,10,0.3'])
        self.assertEqual([type(c) for c in F.carves], [GB.Pad, GB.Ramp, GB.Slot])
        self.assertIs(F.carves[1].pad, F.carves[0])
        with self.assertRaises(SystemExit):
            GB.apply_carves(made_up_field(), ramp=['camp:30,10,0.3'])

    def test_bad_inputs(self):
        # a wrong spec or field stops with a message before any work, never a traceback or a silent hole
        for spec in ('camp', 'camp:40', 'camp:40,x', 'camp:1,2:3', ':40,20'):
            with self.assertRaises(SystemExit):
                GB.apply_carves(made_up_field(), pad=[spec])
        F = made_up_field()
        F.anchors.append(('sea', -860.0, -860.0, 10.0))      # in the sea ring: no ground for a pad's mean
        with self.assertRaises(SystemExit):
            GB.apply_carves(F, pad=['sea:10,10'])
        F.anchors.append(('origin', 0.0, 0.0, 10.0))
        with self.assertRaises(SystemExit):
            GB.apply_carves(F, carve=['origin:60,8,20,16'])  # toward the origin, from the origin: give a bearing
        with tempfile.TemporaryDirectory() as d:
            for name, h, cell in (('wide', np.zeros((4, 6), np.float32), 7.0), ('nan', np.full((4, 4), np.nan), 7.0),
                                  ('cell', np.zeros((4, 4), np.float32), 0.0)):
                p = os.path.join(d, name + '.npz')
                np.savez(p, h=h, cell=cell, x0=0.0, y0=0.0)
                with self.assertRaises(SystemExit):
                    GB.load_field(p)

    def test_option_checks(self):
        # every wrong number stops with a message that names the option, before the field is built
        with tempfile.TemporaryDirectory() as d:
            field = os.path.join(d, 'f.npz')
            np.savez(field, h=self.F.h, cell=self.F.cell, x0=self.F.x0, y0=self.F.y0, anchors=[[0.0, 0.0, 10.0, 0.0]])
            base = ['build', os.path.join(d, 'out'), '--game', d, '--field', field]
            chart = ['--chart', '-1000,0,0', '--zip']
            for more in (['--tol', 'nan'], ['--fine-tol', 'nan'], ['--nav-tol', '0'], ['--max-slope', 'nan'],
                         ['--min-piece-m2', 'nan'], ['--min-piece-m2', '-1'], ['--max-leg-cells', '0'],
                         ['--nav-margin', '-1'], ['--sea-tiles', '1000000000'], ['--body-cells', '1048576'],
                         ['--body-cells', '3'], ['--turn', 'inf'], ['--pad', 'a0:nan,10'], ['--pad', 'a0:1e6,10'],
                         ['--pad', 'a0:10,0'], ['--pad', 'a0:10,10,nan'], ['--pad', 'a0:10,10', '--ramp', 'a0:0,10,nan'],
                         ['--pad', 'a0:10,10', '--ramp', 'a0:0,10,0.3,0'], ['--carve', 'a0:-5,8,20,16,0'],
                         ['--detail', 'a0:nan'], ['--detail', 'a0:8,nan'], ['--detail', 'a0:8,0.05,1e9'],
                         ['--detail', 'a9'], ['--path', 'p:0,0:nan,1'], ['--path', 'p:0,0'], ['--grid', '-12000,-12000,80,81'],
                         ['--grid', '-12000,-12000,x,81'], ['--grid', '-12000,-12000,256,81']):
                with self.assertRaises(SystemExit) as e:
                    GB.main(base + chart + more)
                self.assertIn('no anchor a9' if more[-1] == 'a9' else more[-2], str(e.exception))
            for place, why in ((['--chart', '0,0'], '--chart'), (['--chart', '0,0,nan'], '--chart'),
                               (['--chart', 'a,b,c'], '--chart'), (['--window', '0,0,10', '--at', '0,0'], '--window'),
                               (['--window', '10,0,0,10', '--at', '0,0'], '--window'),
                               (['--window', '0,0,10,10', '--at', '0'], '--at'), ([], '--chart'),
                               (['--window', '-520,-520,-480,-480', '--at', '-1000,0', '--zip'], 'no ground'),
                               (['--chart', '0,0,0', '--window', '0,0,10,10'], 'not both'),
                               (['--chart', '0,0,0'], 'give --zip'), (['--chart', '90000,0,0'], 'leaves the grid')):
                with self.assertRaises(SystemExit) as e:
                    GB.main(base + place)
                self.assertIn(why, str(e.exception))
            for name, z in (('text', None), ('anchors', {'anchors': [[0.0, 0.0]]}), ('nan', {'anchors': [[0.0, math.nan, 1.0, 0.0]]})):
                p = os.path.join(d, name + '.npz')
                if z is None:
                    with open(p, 'w') as f:
                        f.write('not a heightfield')
                else:
                    np.savez(p, h=self.F.h, cell=7.0, x0=0.0, y0=0.0, **z)
                with self.assertRaises(SystemExit):
                    GB.load_field(p)
            good = dict(h=self.F.h, cell=7.0, x0=0.0, y0=0.0)
            for name, z in (('cells', {'cell': [7.0, 7.0]}), ('word', {'cell': 'seven'}), ('words', {'h': [['a', 'b']] * 2}),
                            ('objects', {'h': np.array([[None] * 2] * 2)}), ('huge', {'h': np.full((4, 4), 1e300)})):
                np.savez(os.path.join(d, name + '.npz'), **dict(good, **z))
                with self.assertRaises(SystemExit):
                    GB.load_field(os.path.join(d, name + '.npz'))
            with open(field, 'rb') as f:
                data = f.read()
            with open(os.path.join(d, 'cut.npz'), 'wb') as f:
                f.write(data[:len(data) // 2])
            for name in ('cut.npz', 'missing.npz'):
                with self.assertRaises(SystemExit):
                    GB.load_field(os.path.join(d, name))
            with self.assertRaises(SystemExit) as e:
                GB.find_game(os.path.join(d, 'nowhere'), 'ma9990.winvhe')
            self.assertIn('--game', str(e.exception))

    def test_clear_build(self):
        # an earlier build's results go before the next one starts, other files stay
        with tempfile.TemporaryDirectory() as d:
            pieces = os.path.join(d, 'ma9990.pieces')
            os.makedirs(pieces)
            for name, text in (('pieces.txt', 'xcx-map-pieces 1\nbodies mapcoli/ma00a_grd b.bin 4\n'), ('b.bin', 'data'),
                               ('mine.txt', 'kept')):
                with open(os.path.join(pieces, name), 'w') as f:
                    f.write(text)
            for name in ('report.json', 'check.json', 'land.txt'):
                with open(os.path.join(d, name), 'w') as f:
                    f.write('{}')
            os.makedirs(os.path.join(d, 'nav', 'chunks'))
            os.makedirs(os.path.join(d, 'mapcoli'))
            os.makedirs(os.path.join(d, 'draw'))
            with open(os.path.join(d, 'report.json'), 'w') as f:
                f.write('{"coli": "ma02a_grd"}')           # the last build went into another collision file
            made = ['nav/ma9990.winvhe', 'nav/chunks/chunk-8.bin', 'mapcoli/ma00a_grd.wihkar', 'mapcoli/ma02a_grd.wihkar',
                    'draw/ground.xgm', 'draw/lines.txt']
            for name in made + ['mapcoli/mine.wihkar']:
                open(os.path.join(d, name), 'w').close()
            GB.clear_build(d, 'ma00a_grd')
            self.assertEqual(os.listdir(pieces), ['mine.txt'])
            self.assertEqual([n for n in made if os.path.exists(os.path.join(d, n))], [])
            self.assertEqual(sorted(os.listdir(d)), ['draw', 'land.txt', 'ma9990.pieces', 'mapcoli', 'nav'])
            self.assertTrue(os.path.exists(os.path.join(d, 'mapcoli', 'mine.wihkar')))
            GB.clear_build(d, 'ma00a_grd')      # and nothing to clear is fine

    def test_zip_links(self):
        # the outer squares link only to tiles the game has; toward a cell with none their edge is a wall
        a = args(zip=True, nav_margin=2)
        c0, c1, r0, r1 = GB.nav_block(self.F, self.P, self.win, a)
        game = {(c0 - 1, r) for r in range(r0, r1)}        # the game's tiles on one side, the last row's missing
        real = GB.check_zip_neighbours
        GB.check_zip_neighbours = lambda *_: game
        try:
            parts, st = GB.build_nav(self.F, self.P, self.win, a, None)
        finally:
            GB.check_zip_neighbours = real
        self.assertEqual(st['links_to_game'], r1 - r0)
        rep = {'nav': st, 'args': {'zip': True, 'nav_tol': 0.5}, 'window': self.win}
        parsed = tuple({t: NT.parse(b) for t, b in parts[k].items()} for k in (0, 1))
        rng = np.random.default_rng(7)
        self.assertEqual(GC.check_nav(parsed, game, rep, self.F, self.P, rng)[1], [])
        bad = GC.check_nav(parsed, set(), rep, self.F, self.P, rng)[1]     # a link to a cell with no tile is a problem
        self.assertEqual(len(bad), 2 * (r1 - r0))
        self.assertIn('links to a tile that is not there', bad[0])

    def test_check_fails_wrong_builds(self):
        parts, st = GB.build_nav(self.F, self.P, self.win, args(), None)
        parsed = tuple({t: NT.parse(b) for t, b in parts[k].items()} for k in (0, 1))
        rep = {'nav': st, 'args': {'zip': False, 'nav_tol': 0.5}, 'window': self.win}
        rng = np.random.default_rng(7)
        self.assertEqual(GC.check_nav(parsed, set(), rep, self.F, self.P, rng)[1], [])
        high = made_up_field()
        high.h = high.h + 25
        bad = GC.check_nav(parsed, set(), rep, high, self.P, rng)[1]       # built from another field
        self.assertEqual(len(bad), 1)
        self.assertIn('navmesh heights', bad[0])
        for p in [p for k in (0, 1) for p in parsed[k].values()]:
            p['polys'] = []
            p['tree'] = []
        self.assertIn('no navmesh on the land', GC.check_nav(parsed, set(), rep, self.F, self.P, rng)[1])

    def test_check_passes_steep_land(self):
        # cliffs, a window that cuts through high land, on cell lines and turned, a fine tolerance and a finer body on
        # ridges narrower than a cell are no errors; the same land 6 m off is one
        n = 128
        def land(cell):
            c = (np.arange(n) + 0.5) * cell - n * cell / 2
            return np.meshgrid(c, c)
        X, Y = land(7.0)
        steps = np.where((np.floor(X / 60) + np.floor(Y / 60)) % 2 > 0, 50.0, 10.0)
        wide = land(30.0)[0]
        ridges = 60 + 17 * (np.arange(n) % 2) * np.ones((n, 1))
        for h, cell, size, turn, kw in (
                (np.full((n, n), 6.0), 7.0, 250, 28.8, {}), (steps, 7.0, 250, 28.8, {}),
                (steps, 7.0, 250, 28.8, {'max_slope': 1.5}), (10 + 5 * np.sin(X / 40), 7.0, 300, 28.8, {'nav_tol': 0.01, 'tol': 0.01}),
                (15 + wide / 300, 30.0, 600, 33.0, {}), (15 + wide / 300, 30.0, 600, 45.0, {}),
                (ridges, 30.0, 600, 28.8, {'detail_t': [('top', 8, 0.05, 16)]})):
            F, win, a = GB.Field(h, cell, -n * cell / 2, -n * cell / 2), (-size, -size, size, size), args(**kw)
            F.anchors.append(('top', 0.0, 0.0, 10.0))
            P = GB.Placement(GB.chart_matrix(turn), (0.0, 0.0))
            bodies, _ = GB.build_collision(F, P, win, a)
            T = np.array([[[p[0] + ox, p[1], p[2] + oz] for p in t] for ox, oz, tris in bodies for t in tris])
            u, v = T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]
            m = np.cross(u, v)
            T = T[np.hypot(m[:, 0], m[:, 2]) <= np.abs(m[:, 1])]
            parts, st = GB.build_nav(F, P, win, a, None)
            parsed = tuple({t: NT.parse(b) for t, b in parts[k].items()} for k in (0, 1))
            rep = {'nav': st, 'args': {'zip': False, 'nav_tol': a.nav_tol}, 'window': win}
            for up, good in ((0, True), (6, False)):
                G = GB.Field(h + up, cell, F.x0, F.y0)
                rng = np.random.default_rng(7)
                off = np.percentile(GC.height_errors(T, G, P, rng, 20000, win)[1], 99)
                self.assertEqual(GC.too_far('collision', off, a.tol) == [], good, (kw, turn, up, off))
                self.assertEqual(GC.check_nav(parsed, set(), rep, G, P, rng)[1] == [], good, (kw, turn, up))

    def test_grown_grid_pieces(self):
        # land past the game's grid: the header grows grid 0, a cell with no tile gets a new entry, and map_pieces
        # make turns the edit into a grow line and the cells set; verify accepts the pieces. map_overlay_test's
        # made-up game (a 2 x 2 grid, cell (1, 1) empty) stands in for the player's files.
        import pathlib
        import subprocess
        import map_overlay_test as MO
        with tempfile.TemporaryDirectory() as d:
            d = pathlib.Path(d)
            g = MO.Game(d / 'game')
            parts = ({(0, 0): b'A' * 1024, (1, 1): b'M' * 1024, (2, 1): b'N' * 1024},
                     {(0, 0): b'a' * 1024, (1, 1): b'm' * 1024, (2, 1): b'n' * 1024})
            h, chunk, dlen = GB.nav_header(g.vh, len(g.vd), parts, (0.0, 0.0, 3, 2))
            toff, ntile, cells, cols, rows = GB.nav_layout(h)
            self.assertEqual((cols, rows, ntile), (3, 2, 5))               # 3 game entries + 2 new ones
            cell = lambda c, r: struct.unpack_from('<H', h, cells + 2 * (r * cols + c))[0]   # noqa: E731
            self.assertEqual([cell(0, 0), cell(1, 1), cell(2, 1)], [1, 4, 5])
            for c, r, t in ((0, 0, 1), (1, 1, 4), (2, 1, 5)):
                kind, off, size, first = struct.unpack_from('<4I', h, toff + 16 * (t - 1))
                self.assertEqual((kind, size, first), (3, 2048, 1024))
                self.assertEqual(chunk[off - dlen:off - dlen + 1], parts[0][(c, r)][:1])
            (d / 'nav' / 'chunks').mkdir(parents=True)
            (d / 'nav' / 'vh').write_bytes(h)
            (d / 'nav' / 'chunks' / ('chunk-%d.bin' % dlen)).write_bytes(chunk)
            tool = [sys.executable, os.path.join(os.path.dirname(GB.__file__), 'map_pieces.py')]
            nav = ['--game', str(g.dir), '--nav', str(d / 'nav' / 'vh'), str(d / 'nav' / 'chunks')]
            pieces = d / 'mod' / 'ma9990.pieces'
            r = subprocess.run(tool + ['make', str(pieces)] + nav, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('grow winvhe grid 0 3 2', (pieces / 'pieces.txt').read_text())
            r = subprocess.run(tool + ['verify', str(pieces)] + nav, capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            # the game's own size: no grow, the tile table rewritten in place where no cell needs a new entry
            h0, _, _ = GB.nav_header(g.vh, len(g.vd), ({(0, 0): b'A' * 8}, {(0, 0): b'a' * 8}), (0.0, 0.0, 2, 2))
            self.assertEqual(len(h0), len(g.vh))

    def test_part_round_trip(self):
        verts = [(0, 0, 3000), (3000, 0, 3000), (3000, 0, 0), (0, 0, 0)]
        polys = [{'idx': (0, 1, 2, 3), 'kind': 1, 'links': [(0, 0)] * 4}]
        b = NT.make_part(3, 4, NT.tile_frame(3, 4, -12000, -12000, -80.6), verts, polys)
        p = NT.parse(b)
        self.assertEqual(NT.check_part(p), [])
        self.assertEqual(NT.write(p), b)
        self.assertEqual(p['tree'][0][1], 9194)       # world-based box height: (-80.6 + 1000) x 10


if __name__ == '__main__':
    unittest.main()
