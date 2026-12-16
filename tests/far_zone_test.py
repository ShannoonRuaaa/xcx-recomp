"""runtime/far_zone.c: map regions past the world raster from a mod's chart (docs/region-paint.md, "Past the world
raster"). tests/far_zone_check.c runs the real file with the rest of the runtime stubbed out, on mods made up here."""
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
from region_paint_test import clang  # noqa: E402

CHART = {'origin': [30000, -100], 'cell': 10, 'size': [100, 50]}   # x 30000..31000, z -100..400


def run(row, col, n, region):
    return [row, col, n, region]


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class FarZone(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        b, rt = Path(cls.build.name), ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':   # linux.c's one SDL call, without an SDL3 package
            (b / 'sdl/SDL3').mkdir(parents=True)
            (b / 'sdl/SDL3/SDL_clipboard.h').write_text('#include <stdbool.h>\n'
                                                        'bool SDL_SetClipboardText(const char *t);\n')
            (b / 'sdl/stub.c').write_text('#include <SDL3/SDL_clipboard.h>\n'
                                          'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = ['-I%s' % (b / 'sdl'), str(b / 'sdl/stub.c')]
        cls.exe = b / ('far_zone_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-I%s' % rt, '-I%s' % (rt / 'platform'), *stub,
                        str(ROOT / 'tests/far_zone_check.c'),
                        *(str(rt / f) for f in ('bdat_merge.c', 'gimk_merge.c', 'platform/common.c',
                                                'platform/%s.c' % plat)),
                        *libs, '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.mods = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def mod(self, name, chart=None, paint=None, zone='zone', folder='chart', manifest='chart.json'):
        """A mod folder: zone/chart.json (a dict, text, or None for none) and zone/chart/<stem>.json paint files."""
        z = self.mods / name / 'romfs' / zone
        z.mkdir(parents=True, exist_ok=True)
        if chart is not None:
            (z / manifest).write_text(chart if isinstance(chart, str) else json.dumps(chart))
        for stem, runs in (paint or {}).items():
            (z / folder).mkdir(exist_ok=True)
            (z / folder / ('%s.json' % stem)).write_text(json.dumps({'runs': runs}))

    def ask(self, mods, *points, ids=None, unknown=(), prepare=False, **extra):
        env = dict(os.environ, XCX_MOD_DIR=str(self.mods), XCX_TEST_MODS=','.join(mods),
                   XCX_TEST_IDS=','.join('%s:%s=%d' % k for k in (ids or [])),
                   XCX_TEST_UNKNOWN=','.join(map(str, unknown)), **extra)
        r = subprocess.run([str(self.exe), *(['prepare'] if prepare else []), *points], capture_output=True, text=True,
                           env=env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        lines = r.stdout.splitlines()
        # every line is a log line, an answer to a point asked, or the last one: a log line with a newline in it
        # would show here as a line of its own
        for line in lines:
            self.assertTrue(line.startswith(('log ', 'built ', 'prepared')) or line.split(' ', 1)[0] in points, line)
        answers = {}
        for line in lines:
            if not line.startswith(('log ', 'built ', 'prepared')):
                p, rest = line.split(' ', 1)
                answers[p] = int(rest.split()[1]) if rest.startswith('region') else None
        log = [x[4:] for x in lines if x.startswith('log ')]
        self.prepared = [x for x in lines if x.startswith('prepared')]
        built = int(lines[-1].split()[1])
        return answers, log, built

    def has(self, log, *parts):
        self.assertTrue(any(all(p in line for p in parts) for line in log), '%s not in\n%s' % (parts, '\n'.join(log)))

    # ---- the hook

    def test_inside_the_world_raster_is_never_asked(self):
        self.mod('m', CHART, {'a': [run(0, 0, 100, 30)]})
        a, log, built = self.ask(['m'], '0,0', '9999,-9999', '-10004,0', 'nan')
        self.assertEqual(a, {'0,0': None, '9999,-9999': None, '-10004,0': None, 'nan': None})
        self.assertEqual(built, 0)   # no lookup past the raster: nothing read
        self.assertEqual(log, [])

    def test_no_mods_and_no_chart(self):
        a, log, built = self.ask([], '30005,-95')
        self.assertEqual((a['30005,-95'], built), (None, 1))
        self.mod('plain')   # a mod with no chart
        a, log, _ = self.ask(['plain'], '30005,-95')
        self.assertIsNone(a['30005,-95'])
        self.assertEqual([x for x in log if 'chart' in x], [])

    def test_one_mod_floor_rule(self):
        self.mod('m', CHART, {'a': [run(0, 0, 2, 30), run(1, 5, 1, 31)]})
        a, log, built = self.ask(['m'], '30000,-100', '30019.9,-90.1', '30020,-100', '30055,-85', '29999.9,-100',
                                 '31000,-100', '30005,400')
        self.assertEqual(a, {'30000,-100': 30, '30019.9,-90.1': 30, '30020,-100': None, '30055,-85': 31,
                             '29999.9,-100': None, '31000,-100': None, '30005,400': None})
        self.has(log, 'chart of mod m: 100x50 cells of 10 m from (30000.0, -100.0)')
        self.has(log, 'chart ready, 3 of 5000 cell(s) painted by 1 mod(s)')

    def test_each_region_logged_once(self):
        self.mod('m', CHART, {'a': [run(0, 0, 2, 30)]})
        _, log, _ = self.ask(['m'], '30005,-95', '30015,-95', '30005,-95', '30500,0', '30500,0')
        self.assertEqual(len([x for x in log if 'region 30' in x]), 1)
        self.assertEqual(len([x for x in log if 'not painted' in x]), 1)

    def test_region_not_set_up_this_boot(self):
        self.mod('m', CHART, {'a': [run(0, 0, 1, 30), run(0, 1, 1, 2)]})
        a, log, _ = self.ask(['m'], '30005,-95', '30015,-95', unknown=[30])
        self.assertEqual(a, {'30005,-95': None, '30015,-95': 2})
        self.has(log, 'region 30 (not set up this boot')

    def test_paint_order_by_stem_in_one_mod(self):
        # "ice" before "ice-2" (names without .json), as on the world raster: ice-2 paints last
        # and letter case aside: "b" before "Ice" (a case-sensitive order would put it after and let it win col 1)
        self.mod('m', CHART, {'ice-2': [run(0, 0, 1, 31)], 'Ice': [run(0, 0, 2, 30)], 'b': [run(0, 0, 2, 32)]})
        a, _, _ = self.ask(['m'], '30005,-95', '30015,-95')
        self.assertEqual(a, {'30005,-95': 31, '30015,-95': 30})

    def test_three_mods(self):
        # top: a broken manifest, so its runs (for its own place) are left out; middle: no manifest, paints on the
        # chart in use; bottom: the manifest in use
        self.mod('top', '{"origin": [0, 0], "cell": 10, "size": [100, 50.5]}', {'a': [run(0, 0, 3, 40)]})
        self.mod('mid', None, {'a': [run(0, 1, 1, 41)]})
        self.mod('low', CHART, {'a': [run(0, 0, 3, 42)]})
        a, log, _ = self.ask(['top', 'mid', 'low'], '30005,-95', '30015,-95', '30025,-95')
        self.assertEqual(a, {'30005,-95': 42, '30015,-95': 41, '30025,-95': 42})
        self.has(log, 'mod top: left out of the chart: its zone/chart.json')
        self.has(log, 'mod top: left out of the chart: its own zone/chart.json is not a manifest')
        self.has(log, 'chart of mod low')
        self.has(log, 'chart: mid: 1 cell(s) painted')
        self.has(log, 'chart: low: 2 cell(s) painted')
        self.has(log, 'left out: low: 1 of its chart cells: a mod higher in priority paints them')

    def test_broken_manifest_below_the_one_in_use(self):
        self.mod('top', CHART, {'a': [run(0, 0, 1, 30)]})
        self.mod('low', '{"origin": [0, 0]}', {'a': [run(0, 1, 1, 50)]})
        a, log, _ = self.ask(['top', 'low'], '30005,-95', '30015,-95')
        self.assertEqual(a, {'30005,-95': 30, '30015,-95': None})
        self.has(log, 'mod low: left out of the chart: its own zone/chart.json is not a manifest')

    def test_a_file_that_cannot_be_read_is_left_out_alone(self):
        self.mod('m', CHART, {'a': [run(0, 0, 1, 30)]})
        (self.mods / 'm/romfs/zone/chart/empty.json').write_bytes(b'')
        a, log, _ = self.ask(['m'], '30005,-95')
        self.assertEqual(a['30005,-95'], 30)
        self.has(log, 'left out: m: paint file empty.json: it can\'t be read')

    def test_built_at_the_world_load(self):
        # far_setup's call: the chart is built before any lookup, and a lookup then only reads it
        self.mod('m', CHART, {'a': [run(0, 0, 1, 30)]})
        a, log, built = self.ask(['m'], '30005,-95', prepare=True)
        self.assertEqual(self.prepared, ['prepared, built 1'])
        self.assertEqual((a['30005,-95'], built), (30, 1))
        self.assertEqual(len([x for x in log if 'chart ready' in x]), 1)

    def test_no_chart_when_the_mods_list_changed(self):
        # the regions are the ones the game started with: a chart from another list could paint numbers they don't
        # hold, so there is none this boot, with a line
        self.mod('m', CHART, {'a': [run(0, 0, 1, 30)]})
        a, log, built = self.ask(['m'], '30005,-95', prepare=True, XCX_TEST_CHANGED='1')
        self.assertEqual((a['30005,-95'], built), (None, 1))
        self.has(log, 'no chart this boot: the mods list changed since the game started')
        self.assertEqual([x for x in log if 'chart ready' in x], [])

    def test_switched_off(self):
        self.mod('m', CHART, {'a': [run(0, 0, 1, 30)]})
        a, log, built = self.ask(['m'], '30005,-95', prepare=True, XCX_FAR_ZONE='0')
        self.assertEqual(self.prepared, ['prepared, built 0'])
        self.assertEqual((a['30005,-95'], built, log), (None, 0, []))
        a, _, _ = self.ask(['m'], '30005,-95', XCX_FAR_ZONE='off')   # only "0" turns it off, as region_tables
        self.assertEqual(a['30005,-95'], 30)

    def test_paint_files_past_the_first_256(self):
        # the first 256 in name order are read and used, as on the world raster; the 257th is left out with its line
        runs = {'p%03d' % k: [run(0, 0, 1, 30)] for k in range(256)}
        runs['p256'] = [run(0, 1, 1, 31)]
        self.mod('m', CHART, runs)
        a, log, _ = self.ask(['m'], '30005,-95', '30015,-95')
        self.assertEqual(a, {'30005,-95': 30, '30015,-95': None})
        self.has(log, 'left out: m: paint files past its first 256')

    def test_unreadable_files_do_not_count_toward_256(self):
        # as on the world raster: files that can't be read are left out first, then the first 256 read are used, so
        # the 257th file paints when one before it is empty (read_paint reads it, or it would not be named here)
        runs = {'p%03d' % k: [run(0, 0, 1, 30)] for k in range(256)}
        runs['p256'] = [run(0, 1, 1, 31)]
        self.mod('m', CHART, runs)
        (self.mods / 'm/romfs/zone/chart/p000.json').write_bytes(b'')
        a, log, _ = self.ask(['m'], '30005,-95', '30015,-95')
        self.assertEqual(a, {'30005,-95': 30, '30015,-95': 31})
        self.has(log, 'left out: m: paint file p000.json: it can\'t be read')
        self.assertFalse(any('past its first 256' in x for x in log))

    def test_lower_mod_with_another_chart(self):
        self.mod('top', CHART, {'a': [run(0, 0, 1, 30)]})
        self.mod('other', dict(CHART, origin=[-31000, -100]), {'a': [run(0, 1, 1, 50)]})
        self.mod('same', dict(CHART), {'a': [run(0, 2, 1, 51)]})
        a, log, _ = self.ask(['top', 'other', 'same'], '30005,-95', '30015,-95', '30025,-95')
        self.assertEqual(a, {'30005,-95': 30, '30015,-95': None, '30025,-95': 51})
        self.has(log, 'mod other: left out of the chart: its own zone/chart.json is not the one in use')

    def test_region_names_from_mod_ids(self):
        # by the mod's folder (mod_ids_of), and a file with a name that has no number paints nothing at all
        self.mod('glacier-v2', CHART, {'a': [run(0, 0, 1, '@region:ice')],
                                       'b': [run(0, 1, 1, 30), run(0, 1, 1, '@region:none')]})
        a, log, _ = self.ask(['glacier-v2'], '30005,-95', '30015,-95', ids=[('glacier-v2', 'ice', 77)])
        self.assertEqual(a, {'30005,-95': 77, '30015,-95': None})
        self.has(log, 'left out: glacier-v2: paint file b.json: run 2: region none has no number')

    def test_bad_paint_file_and_control_characters(self):
        self.mod('m', CHART, {'a': [run(0, 0, 1, 30)]})
        (self.mods / 'm/romfs/zone/chart/b.json').write_text('{"runs": [], "x\\nregions: fake": 1}')
        a, log, _ = self.ask(['m'], '30005,-95')
        self.assertEqual(a['30005,-95'], 30)
        self.has(log, 'left out: m: paint file b.json', 'x regions: fake')   # on the same line


if __name__ == '__main__':
    unittest.main()
