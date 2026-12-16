"""runtime/bdat_merge.c's world raster combine (bdat_raster_combine, bdat_raster_paint) on made-up rasters, one case per
rule of docs/region-paint.md: runs and their regions, priority between mods, a mod's whole copy and its paint files,
the raster's edge, region names, and files that are left out. No game data: the rasters are written here.

    python tests/region_paint_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import math
import os
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
W, H = 12, 8


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def raster(cells=None, w=W, h=H):
    """A raster as the game's: 'zatr', u32 16, 16, 0, 16, u16 width, u16 height, u32 8, 0, then a byte per cell."""
    if cells is None:
        cells = bytes((r * 7 + c) % 3 + 1 for r in range(h) for c in range(w))   # regions 1..3, a made-up pattern
    return b'zatr' + struct.pack('<IIIIHHII', 16, 16, 0, 16, w, h, 8, 0) + bytes(cells)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class RegionPaint(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)
        exe = cls.dir / ('bdat_merge_check' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-Wall', '-Werror', f'-I{rt}', str(ROOT / 'tests/bdat_merge_check.c'),
                        str(rt / 'bdat_merge.c'), str(rt / 'gimk_merge.c'), '-o', str(exe)], check=True)
        cls.cmd = [str(exe)]
        cls.game = raster()

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def put(self, name, data):
        p = self.dir / name
        p.write_bytes(data if isinstance(data, bytes) else data.encode())
        return str(p)

    def combine(self, *mods, names=None, ids=None, game=None, expect=0):
        """mods: (mod, [files]) highest priority first; a file is ('stem', paint dict or text) or raster bytes.
        ids: {mod: [entries]}, the numbers handed out as the game gives them (docs/mod-ids.md).
        Returns (cells as a list of rows, notes, names asked)."""
        game = self.game if game is None else game
        args = self.cmd + ['paint', self.put('game.atr', game), str(self.dir / 'out.atr')]
        if ids is not None:
            args.append('--ids=' + self.put('ids.json', json.dumps(ids)))
        for k, v in (names or {}).items():
            args.append('@%s=%d' % (k, v))
        for mod, files in mods:
            for f in files:
                if isinstance(f, bytes):
                    args.append('%s=%s' % (mod, self.put('%s.atr' % mod, f)))
                else:
                    stem, paint = f
                    text = paint if isinstance(paint, str) else json.dumps(paint)
                    sub = self.dir / mod
                    sub.mkdir(exist_ok=True)
                    args.append('%s=%s' % (mod, self.put('%s/%s.json' % (mod, stem), text)))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, expect, r.stdout + r.stderr)
        lines = r.stdout.splitlines()
        notes = [x[5:] for x in lines if x.startswith('note ')]
        asked = [x[5:] for x in lines if x.startswith('name ')]
        if expect:
            return None, lines, asked
        out = (self.dir / 'out.atr').read_bytes()
        self.assertEqual(out[:32], game[:32])
        w, h = struct.unpack_from('<HH', game, 20)
        return [list(out[32 + r * w:32 + (r + 1) * w]) for r in range(h)], notes, asked

    def game_rows(self):
        return [list(self.game[32 + r * W:32 + (r + 1) * W]) for r in range(H)]

    def has(self, notes, *parts):
        self.assertTrue(any(all(p in n for p in parts) for n in notes), '%s not in %s' % (parts, notes))

    # ---- runs

    def test_runs_paint_their_cells(self):
        cells, notes, _ = self.combine(('reef', [('land', {'runs': [[2, 3, 4, 24], [5, 0, 1, 25]]})]))
        want = self.game_rows()
        want[2][3:7] = [24] * 4
        want[5][0] = 25
        self.assertEqual(cells, want)
        self.has(notes, 'raster: reef: 5 cell(s) painted')

    def test_region_zero_and_255(self):
        cells, _, _ = self.combine(('m', [('a', {'runs': [[0, 0, 1, 0], [0, 1, 1, 255]]})]))
        self.assertEqual(cells[0][:2], [0, 255])

    def test_empty_runs_paint_nothing(self):
        cells, notes, _ = self.combine(('m', [('a', {'runs': []})]))
        self.assertEqual(cells, self.game_rows())
        self.has(notes, 'raster: m: 0 cell(s) painted')

    def test_whole_row(self):
        cells, _, _ = self.combine(('m', [('a', {'runs': [[7, 0, W, 30]]})]))
        self.assertEqual(cells[7], [30] * W)
        self.assertEqual(cells[6], self.game_rows()[6])

    def test_size_from_the_header(self):
        game = raster(bytes(40 * 3), 40, 3)
        cells, _, _ = self.combine(('m', [('a', {'runs': [[2, 39, 1, 9]], 'size': [40, 3]})]), game=game)
        self.assertEqual(cells[2][39], 9)
        self.assertEqual(sum(map(sum, cells)), 9)

    # ---- the raster's edge

    def test_run_past_the_row_end_is_cut(self):
        cells, notes, _ = self.combine(('m', [('a', {'runs': [[1, 9, 10, 40]]})]))
        self.assertEqual(cells[1][9:], [40] * 3)
        self.assertEqual(cells[2], self.game_rows()[2])   # never wraps onto the next row
        self.has(notes, 'left out: m: 1 run(s) or parts of runs past the raster\'s edge')
        self.has(notes, 'raster: m: 3 cell(s) painted')

    def test_run_outside_is_left_out(self):
        cells, notes, _ = self.combine(('m', [('a', {'runs': [[H, 0, 1, 40], [0, W, 1, 40], [0, 0, 1, 41]]})]))
        self.assertEqual(cells[0][0], 41)
        self.has(notes, 'left out: m: 2 run(s)')

    def test_huge_len_does_not_overflow(self):
        cells, _, _ = self.combine(('m', [('a', {'runs': [[3, 11, 2147483647, 42]]})]))
        self.assertEqual(cells[3][11], 42)
        self.assertEqual(cells[4], self.game_rows()[4])

    # ---- priority

    def test_higher_mod_wins(self):
        cells, notes, _ = self.combine(('high', [('a', {'runs': [[1, 0, 4, 50]]})]),
                                       ('low', [('a', {'runs': [[1, 2, 4, 60]]})]))
        self.assertEqual(cells[1][:6], [50, 50, 50, 50, 60, 60])
        self.has(notes, 'raster: high: 4 cell(s) painted')
        self.has(notes, 'raster: low: 2 cell(s) painted')
        self.has(notes, 'left out: low: 2 of its raster cells')

    def test_same_region_is_not_lost(self):
        _, notes, _ = self.combine(('high', [('a', {'runs': [[1, 0, 4, 50]]})]),
                                   ('low', [('a', {'runs': [[1, 2, 4, 50]]})]))
        self.assertFalse(any('of its raster cells' in n for n in notes), notes)

    def test_paint_files_in_name_order(self):
        cells, _, _ = self.combine(('m', [('b-top', {'runs': [[0, 0, 2, 71]]}), ('a-base', {'runs': [[0, 0, 4, 70]]})]))
        self.assertEqual(cells[0][:4], [71, 71, 70, 70])
        # name order ignores case, so it is the same on every file system
        cells, _, _ = self.combine(('m', [('B-top', {'runs': [[0, 0, 2, 71]]}), ('a-base', {'runs': [[0, 0, 4, 70]]})]))
        self.assertEqual(cells[0][:4], [71, 71, 70, 70])

    def test_whole_copy_then_paint(self):
        rows = self.game_rows()
        rows[4][0:6] = [80] * 6
        whole = raster(bytes(sum(rows, [])))
        cells, notes, _ = self.combine(('high', [('a', {'runs': [[4, 4, 4, 81]]})]),
                                       ('low', [whole, ('a', {'runs': [[4, 0, 1, 82]]})]))
        self.assertEqual(cells[4][:8], [82, 80, 80, 80, 81, 81, 81, 81])
        self.has(notes, 'raster: low: 4 cell(s) painted')
        self.has(notes, 'left out: low: 2 of its raster cells')

    def test_two_whole_copies(self):
        a, b = self.game_rows(), self.game_rows()
        a[0][0], b[0][0], b[0][1] = 90, 91, 92
        cells, _, _ = self.combine(('high', [raster(bytes(sum(a, [])))]), ('low', [raster(bytes(sum(b, [])))]))
        self.assertEqual(cells[0][:2], [90, 92])

    def test_whole_copy_of_another_size_is_left_out(self):
        cells, notes, _ = self.combine(('m', [raster(bytes(4), 2, 2), ('a', {'runs': [[0, 0, 1, 7]]})]))
        self.has(notes, 'left out: m: its raster is not the game\'s size or layout')
        self.assertEqual(cells[0][0], 7)   # its paint still counts

    # ---- region names

    def test_names_need_mod_ids(self):
        cells, notes, asked = self.combine(('m', [('a', {'runs': [[0, 0, 3, '@region:ashen-reef']]}),
                                                  ('b', {'runs': [[1, 0, 1, 44]]})]), expect=0)
        self.assertEqual(cells[0], self.game_rows()[0])
        self.assertEqual(cells[1][0], 44)
        self.has(notes, 'left out: m: paint file a.json: run 1: it names region ashen-reef', 'mod ids')
        self.assertEqual(asked, [])

    def test_names_get_their_numbers(self):
        cells, _, asked = self.combine(('top', [('a', {'runs': [[0, 0, 1, 1]]})]),
                                       ('m', [('a', {'runs': [[0, 0, 3, '@region:ashen-reef']]})]),
                                       names={'ashen-reef': 120})
        self.assertEqual(cells[0][:3], [1, 120, 120])
        self.assertIn('1 ashen-reef', asked)   # asked for the mod at index 1

    def test_numbers_given_to_the_mod(self):
        # where mods are given numbers, a paint file's and a whole copy's own numbers become the given ones
        rows = self.game_rows()
        rows[6][0] = 24
        cells, _, _ = self.combine(('m', [raster(bytes(sum(rows, []))), ('a', {'runs': [[5, 0, 2, 24], [5, 2, 1, 7]]})]),
                                   names={'#24': 30})
        self.assertEqual(cells[5][:3], [30, 30, 7])   # 7 has no given number: kept
        self.assertEqual(cells[6][0], 30)

    def test_name_without_a_number(self):
        cells, notes, _ = self.combine(('m', [('a', {'runs': [[0, 0, 1, 5], [0, 1, 1, '@region:nope']]})]),
                                       names={'other': 3}, expect=2)
        self.has(notes, 'unmergeable')

    def test_name_past_255(self):
        _, notes, _ = self.combine(('m', [('a', {'runs': [[0, 0, 1, '@region:big']]}), ('b', {'runs': []})]),
                                   names={'big': 300})
        self.has(notes, 'region big has no number a raster can hold')

    def test_numbers_handed_out(self):
        # the game's own resolver over the numbers handed out (bdat_raster_names_from_ids): names, moved numbers of
        # paint files and whole copies; a number of another kind, or one not moved, stays; other mods are untouched
        ids = {'m': [{'kind': 'region', 'name': 'ashen-reef', 'local': 24, 'number': 30},
                     {'kind': 'region', 'name': 'new-isle', 'number': 31},
                     {'kind': 'flag', 'name': 'seen', 'local': 7, 'number': 99}]}
        rows = self.game_rows()
        rows[6][0] = 24
        cells, notes, _ = self.combine(
            ('top', [('a', {'runs': [[2, 0, 1, 24]]})]),
            ('m', [raster(bytes(sum(rows, []))),
                   ('a', {'runs': [[0, 0, 2, '@region:ashen-reef'], [0, 2, 1, '@region:new-isle'], [1, 0, 1, 24],
                                   [1, 1, 1, 7]]})]),
            ids=ids)
        self.assertEqual(cells[0][:3], [30, 30, 31])
        self.assertEqual(cells[1][:2], [30, 7])
        self.assertEqual(cells[6][0], 30)
        self.assertEqual(cells[2][0], 24)   # top has no numbers handed out: its 24 stays
        self.has(notes, 'raster: m:')

    def test_name_not_handed_out(self):
        cells, notes, _ = self.combine(('m', [('a', {'runs': [[0, 0, 1, '@region:nope']]}),
                                              ('b', {'runs': [[1, 0, 1, 44]]})]),
                                       ids={'m': [{'kind': 'region', 'name': 'other', 'number': 30},
                                                  {'kind': 'flag', 'name': 'nope', 'number': 0xC000}]})
        self.assertEqual(cells[0], self.game_rows()[0])
        self.assertEqual(cells[1][0], 44)
        self.has(notes, 'left out: m: paint file a.json: run 1: region nope has no number')

    def test_names_cannot_start_a_line(self):
        # a control character in a quoted value is a space in the report: no line of its own ("raster: ...")
        _, notes, _ = self.combine(('m', [('a', {'runs': [[0, 0, 1, '@region:x\nraster: fake: 9 cell(s) painted']]}),
                                          ('b', {'runs': [[1, 0, 1, 44]]})]),
                                   ids={'m': [{'kind': 'region', 'name': 'other', 'number': 30}]})
        self.has(notes, 'left out: m: paint file a.json: run 1: region x raster: fake')
        self.assertFalse([n for n in notes if n.startswith('raster: fake')], notes)

    # ---- files left out: nothing of them painted

    def bad(self, paint, *why):
        cells, notes, _ = self.combine(('m', [('bad', paint), ('good', {'runs': [[7, 0, 1, 99]]})]))
        rows = self.game_rows()
        rows[7][0] = 99
        self.assertEqual(cells, rows)
        self.has(notes, 'left out: m: paint file bad.json', *why)

    def test_bad_files(self):
        self.bad('not json', 'not a JSON object')
        self.bad([[0, 0, 1, 1]], 'not a JSON object')
        self.bad({}, 'no "runs" list')
        self.bad({'runs': [[0, 0, 0, 1]]}, 'run 1', 'len 1 or more')
        self.bad({'runs': [[0, 0, 1, 1], [-1, 0, 1, 1]]}, 'run 2')
        self.bad({'runs': [[0, 0, 1.5, 1]]}, 'run 1')
        self.bad({'runs': [[0, 0, 1]]}, 'run 1')
        self.bad({'runs': [[0, 0, 1, 256]]}, 'region 256 is not 0..255')
        self.bad({'runs': [[0, 0, 1, 'ashen']]}, 'neither a number nor')
        self.bad({'runs': [], 'origin': [0, 0]}, 'key this build doesn\'t know: "origin"')
        self.bad({'runs': [], 'size': [2000, 2000]}, 'for a 2000x2000 raster, and this one is 12x8')
        self.bad({'runs': [], 'size': [12]}, '"size" is not [width, height]')
        self.bad('{"runs": [], "runs": [[0, 0, 1, 1]]}', 'it has "runs" twice')
        self.bad({'runs': [], 'pad': 'x' * (64 << 20)}, 'bigger than 64 MiB')

    def chart(self, text):
        r = subprocess.run(self.cmd + ['chart', self.put('chart.json', text)], capture_output=True, text=True)
        self.assertIn(r.returncode, (0, 2), r.stdout + r.stderr)
        return r.stdout.strip()

    def test_chart_manifest(self):
        ok = {'origin': [29600, -10400.5], 'cell': 10, 'size': [2080, 2080]}
        self.assertEqual(self.chart(json.dumps(ok)), 'chart 29600 -10400.5 10 2080 2080')
        self.assertEqual(self.chart(json.dumps(dict(ok, cell=1, size=[4096, 4096]))),
                         'chart 29600 -10400.5 1 4096 4096')
        for bad in ('not json', '[]', json.dumps(dict(ok, extra=1)), json.dumps({'origin': [0, 0], 'cell': 10}),
                    '{"origin": [0, 0], "origin": [1, 1], "size": [2, 2]}', json.dumps(dict(ok, origin=[0])),
                    json.dumps(dict(ok, origin=['0', 0])), json.dumps(dict(ok, cell=0)),
                    json.dumps(dict(ok, cell=1001)),
                    json.dumps(dict(ok, cell=2.5)), json.dumps(dict(ok, size=[0, 5])),
                    json.dumps(dict(ok, size=[16385, 1])), json.dumps(dict(ok, size=[5, -1])), ' ' * 5000):
            self.assertTrue(self.chart(bad).startswith('unmergeable '), bad[:80])
        for bad in ('{"origin": [1e400, 0], "cell": 10, "size": [5, 5]}', json.dumps(dict(ok, origin=[0, 2e9])),
                    json.dumps(dict(ok, origin=[99999999999999999999999, 0]))):
            self.assertIn('origin is not a finite', self.chart(bad), bad)
        self.assertIn('more than 16777216', self.chart(json.dumps(dict(ok, size=[16384, 1025]))))
        self.assertEqual(self.chart(json.dumps(dict(ok, size=[16384, 1024]))), 'chart 29600 -10400.5 10 16384 1024')

    def test_a_bad_file_paints_nothing_at_all(self):
        cells, _, _ = self.combine(('m', [('bad', {'runs': [[0, 0, 4, 66], [0, 0, 0, 1]]})]), expect=2)

    def test_game_raster_not_read(self):
        _, lines, _ = self.combine(('m', [('a', {'runs': []})]), game=b'nope' + bytes(40), expect=2)
        self.has(lines, 'not one this reads')
        _, lines, _ = self.combine(('m', [('a', {'runs': []})]), game=raster(bytes(10), W, H), expect=2)
        self.has(lines, 'not one this reads')


class AuthorTool(unittest.TestCase):
    """tools/region_paint.py: the game's cell rule, polygons, masks and --into."""

    @classmethod
    def setUpClass(cls):
        import importlib.util
        spec = importlib.util.spec_from_file_location('region_paint', ROOT / 'tools/region_paint.py')
        cls.rp = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cls.rp)
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_cell_rule_rounds_toward_zero(self):
        g = self.rp.Grid('world')
        self.assertEqual([g.col(x) for x in (-25, -20, -19.9, -10.5, -10, -9.9, 0, 9.9, 10, 19.9, 20)],
                         [998, 998, 999, 999, 999, 1000, 1000, 1000, 1001, 1001, 1002])
        self.assertEqual((g.col(-1e9), g.col(1e9)), (0, 1999))   # clamped to the edge, as the game does
        self.assertEqual([g.x_of(c) for c in (998, 999, 1000, 1001)], [-25.0, -15.0, 0.0, 15.0])
        for c in range(990, 1010):   # every cell's center lies in that cell
            self.assertEqual(g.col(g.x_of(c)), c)

    def poly(self, pts):
        p = self.dir / 'poly.json'
        p.write_text(json.dumps(pts))
        return p

    def run_tool(self, *args):
        out = self.dir / 'p.json'
        self.rp.main([args[0], str(out), *args[1:]])
        return json.loads(out.read_text()), out

    def test_polygon(self):
        # a square from x 100..140, z -40..-10: centers 105..135 (4 columns) and -35..-15 (3 rows)
        paint, _ = self.run_tool('polygon', '--region', '24', '--points', '100,-40 140,-40 140,-10 100,-10')
        self.assertEqual(paint['size'], [2000, 2000])
        self.assertEqual(paint['runs'], [[997, 1010, 4, 24], [998, 1010, 4, 24], [999, 1010, 4, 24]])

    def test_chart_grid(self):
        # a chart from its manifest: cells of 20 m from (30000, -100), floor rule
        man = self.dir / 'chart.json'
        man.write_text('{"origin": [30000, -100], "cell": 20, "size": [50, 10]}')
        g = self.rp.Grid(None, str(man))
        self.assertEqual([g.col(x) for x in (29990, 30000, 30019.9, 30020, 30999)], [0, 0, 0, 1, 49])
        self.assertEqual([g.row(z) for z in (-100, -80.1, -80, 99)], [0, 0, 1, 9])
        self.assertEqual((g.x_of(0), g.z_of(1)), (30010.0, -70.0))
        paint, _ = self.run_tool('polygon', '--region', '7', '--chart', str(man), '--points',
                                 '30040,-100 30100,-100 30100,-60 30040,-60')
        self.assertEqual(paint['size'], [50, 10])
        self.assertEqual(paint['runs'], [[0, 2, 3, 7], [1, 2, 3, 7]])
        # the runtime's rules (bdat_merge_check chart in RegionPaint.test_chart_manifest): each of these is refused
        for bad in ('"size": [50, 10], "extra": 1', '"size": [50, 10.0]', '"size": [16384, 1025]', '"size": [0, 10]',
                    '"size": [true, 10]', '"size": [50]'):
            man.write_text('{"origin": [30000, -100], "cell": 20, %s}' % bad)
            with self.assertRaises(SystemExit, msg=bad):
                self.rp.Grid(None, str(man))
        for bad in ('20, "cell": 20', '20, "pad": "%s"' % ('x' * 5000)):   # a key twice; a long file
            man.write_text('{"origin": [30000, -100], "size": [50, 10], "cell": %s}' % bad)
            with self.assertRaises(SystemExit, msg=bad[:40]):
                self.rp.Grid(None, str(man))
        for raw in (b'{"origin": [0, 0], "cell": 20, "size": [50, 10]',
                    b'{"origin": [0, 0], "cell": 20, "size": [50, \xff]}'):
            man.write_bytes(raw)
            with self.assertRaises(SystemExit, msg=raw):
                self.rp.Grid(None, str(man))
        man.write_text('{"origin": [2e9, -100], "cell": 20, "size": [50, 10]}')
        with self.assertRaises(SystemExit):
            self.rp.Grid(None, str(man))
        for bad in ('2.5', '0', '1001', 'true'):
            man.write_text('{"origin": [30000, -100], "cell": %s, "size": [50, 10]}' % bad)
            with self.assertRaises(SystemExit, msg=bad):
                self.rp.Grid(None, str(man))

    def test_chart_mask_glacier_form(self):
        # the glacier's path: mask pixel -> bake (7 m pixels from -7168) -> chart (turned 28.8 deg, mirrored, moved to
        # (40000, 0)), composed into one affine and painted on a chart by its floor rule
        man = self.dir / 'glacier.json'
        man.write_text('{"origin": [29600, -10400], "cell": 10, "size": [2080, 2080]}')
        c, s = math.cos(math.radians(28.8)), math.sin(math.radians(28.8))
        off = 1024   # this 16 x 16 mask is pixels 1024..1039 of the 2048-pixel bake
        bx0 = by0 = -7168.0 + 7 * off
        A, B, C = 7 * c, 7 * s, c * bx0 + s * by0 + 40000
        D, E, F = 7 * s, -7 * c, s * bx0 - c * by0
        img = bytearray(16 * 16)
        for py in range(8, 11):
            for px in range(5, 8):   # a 3 x 3 block of land: 21 m across, whatever the turn
                img[py * 16 + px] = 255
        pgm = self.dir / 'glacier.pgm'
        pgm.write_bytes(b'P5 16 16 255\n' + bytes(img))
        paint, _ = self.run_tool('mask', '--region', '9', '--chart', str(man), '--image', str(pgm),
                                 '--affine', ','.join(repr(v) for v in (A, B, C, D, E, F)))
        got = {(r, col) for r, col0, n, v in paint['runs'] for col in range(col0, col0 + n)}
        # expected: the cells whose center maps back (the affine's inverse) onto a land pixel
        det = A * E - B * D
        want = set()
        for r in range(2080):
            z = -10400 + (r + 0.5) * 10
            if abs(z - (D * 6.5 + E * 9.5 + F)) > 40:
                continue
            for col in range(2080):
                x = 29600 + (col + 0.5) * 10
                if abs(x - (A * 6.5 + B * 9.5 + C)) > 40:
                    continue
                px = (E * (x - C) - B * (z - F)) / det
                py = (-D * (x - C) + A * (z - F)) / det
                if 5 <= px < 8 and 8 <= py < 11:
                    want.add((r, col))
        self.assertEqual(got, want)
        # the block's middle texel lands in the chart cell under it
        tx, tz = A * 6.5 + B * 9.5 + C, D * 6.5 + E * 9.5 + F
        self.assertIn((math.floor((tz + 10400) / 10), math.floor((tx - 29600) / 10)), got)

    def test_polygon_into_and_names(self):
        _, first = self.run_tool('polygon', '--region', '24', '--points', '0,0 100,0 100,30 0,30')
        paint, _ = self.run_tool('polygon', '--region', '@region:reef', '--into', str(first), '--points',
                                 '50,0 100,0 100,30 50,30')
        self.assertIn([1001, 1001, 4, 24], paint['runs'])
        self.assertIn([1001, 1005, 5, '@region:reef'], paint['runs'])

    def test_output_folders_are_made(self):
        # a fresh mod folder: romfs/zone/zone0001 does not exist yet
        out = self.dir / 'newmod' / 'romfs' / 'zone' / 'zone0001' / 'land.json'
        self.assertFalse(out.parent.exists())
        self.rp.main(['polygon', str(out), '--region', '24', '--points', '100,-40 140,-40 140,-10 100,-10'])
        self.assertEqual(json.loads(out.read_text())['runs'],
                         [[997, 1010, 4, 24], [998, 1010, 4, 24], [999, 1010, 4, 24]])

    def test_mask(self):
        # a 4 x 2 gray image, 20 m pixels from x 200, z 300: the right half is land
        pgm = self.dir / 'm.pgm'
        pgm.write_bytes(b'P5 4 2 255\n' + bytes([0, 0, 255, 255, 0, 0, 255, 255]))
        paint, _ = self.run_tool('mask', '--region', '7', '--image', str(pgm), '--affine', '20,0,200,0,20,300')
        # land: x 240..280, z 300..340: cell centers 245..275 (cols 1024..1027), 305..335 (rows 1030..1033)
        self.assertEqual(paint['runs'], [[r, 1024, 4, 7] for r in range(1030, 1034)])

    def test_mask_rotated_and_mirrored(self):
        # An L-shaped mask (8 x 8 pixels of 20 m), mirrored and turned by 28.8 degrees as a bake's land mask is placed
        # on a chart: x = s (cos c px + sin c py) + X0, z = s (sin c px - cos c py) + Z0. That matrix is its own
        # inverse up to s^2, so the test finds each cell's pixel without the tool's code; the L's arms tell a mirrored
        # placement from a turned one.
        c, sc, x0, z0 = math.radians(28.8), 20.0, 100.0, 200.0
        land = lambda px, py: 0 <= px < 8 and 0 <= py < 8 and (px < 2 or py >= 6)
        pgm = self.dir / 'l.pgm'
        pgm.write_bytes(b'P5 8 8 255' + bytes([10]) + bytes(255 if land(px, py) else 0 for py in range(8) for px in range(8)))
        affine = [sc * math.cos(c), sc * math.sin(c), x0, sc * math.sin(c), -sc * math.cos(c), z0]
        paint, _ = self.run_tool('mask', '--region', '9', '--image', str(pgm), '--affine', ','.join(map(repr, affine)))
        got = {(r, col) for r, col0, n, v in paint['runs'] for col in range(col0, col0 + n)}
        g = self.rp.Grid(None)
        want = set()
        for r in range(g.row(z0 - 300), g.row(z0 + 300) + 1):
            for col in range(g.col(x0 - 300), g.col(x0 + 300) + 1):
                dx, dz = g.x_of(col) - x0, g.z_of(r) - z0
                px = (math.cos(c) * dx + math.sin(c) * dz) / sc
                py = (math.sin(c) * dx - math.cos(c) * dz) / sc
                if land(math.floor(px), math.floor(py)):
                    want.add((r, col))
        self.assertGreater(len(want), 80)   # 28 land pixels of 400 m2: some 110 cells
        self.assertEqual(got, want)
        self.assertTrue(all(v == 9 for *_, v in paint['runs']))

    def test_bad_inputs(self):
        def refused(*args, text):
            with self.assertRaises(SystemExit) as e:
                self.run_tool(*args)
            self.assertIn(text, str(e.exception))
        refused('polygon', '--region', '7', '--points', '0,0 inf,0 0,10', text='finite')
        pgm = self.dir / 'short.pgm'
        pgm.write_bytes(b'P5 4 2 255' + bytes([10]) + bytes(5))
        refused('mask', '--region', '7', '--image', str(pgm), '--affine', '20,0,0,0,20,0', text='shorter than')
        pgm.write_bytes(b'P5 4 2')
        refused('mask', '--region', '7', '--image', str(pgm), '--affine', '20,0,0,0,20,0', text='header')
        pgm.write_bytes(b'P5 4 2 65535' + bytes([10]) + bytes(16))
        refused('mask', '--region', '7', '--image', str(pgm), '--affine', '20,0,0,0,20,0', text='8-bit')
        pgm.write_bytes(b'P5 4 2 255' + bytes([10]) + bytes(8))
        refused('mask', '--region', '7', '--image', str(pgm), '--affine', '20,0,0,0,20,0', '--channel', '1',
                text='1 channel')
        refused('mask', '--region', '7', '--image', str(pgm), '--affine', 'nan,0,0,0,20,0', text='finite')

    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_tool_output_through_the_combine(self):
        paint, path = self.run_tool('polygon', '--region', '33', '--polygon',
                                    str(self.poly([[-1000, -1000], [-990, -1000], [-990, -990], [-1000, -990]])))
        RegionPaint.setUpClass()
        try:
            t = RegionPaint('test_runs_paint_their_cells')
            game = raster(bytes(2000 * 2000), 2000, 2000)
            cells, notes, _ = t.combine(('m', [('land', path.read_text())]), game=game)
            self.assertEqual(cells[901][901], 33)   # x, z -995: column and row trunc(-995 / 10) + 1000 = 901
            self.assertEqual(sum(v for line in cells for v in line), 33)
        finally:
            RegionPaint.tearDownClass()


if __name__ == '__main__':
    unittest.main()
