"""runtime/mod_strict.c: a mod with a mod.json that numbers something it adds is left out (docs/mod-ids.md, "Only names
for what a mod adds"). The mods and the game's tables are made up; tests/mod_strict_check.c runs the real check on them.

    python tests/mod_strict_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT / 'tools'))
import file_patch  # noqa: E402
from bdat_merge_test import Table, clang, mm3, write_file  # noqa: E402
from gimk_merge_test import gimk  # noqa: E402

LOCATIONS, PLACE_NAMES, REWARDS = 0xD12FB959, 0xF05B0D47, 0xFA12D19B
REGION = {'table': 'SEG_TerminalZone@region:isle',
          'schema': [{'name': 'ID', 'type': 9}, {'name': 'flg_open', 'type': 2}, {'name': '<5BF33ED8>', 'type': 1},
                     {'name': '<70BAC821>', 'type': 2}]}


def game():
    """The game's tables the rules ask for, with rows of made-up values: 23 regions, 21 name conditions, 110 sites."""
    h = lambda s: mm3(s.encode())
    return [
        Table(h('FLD_FieldNameList'), [(h('ID'), 9), (h('name'), 2), (h('nameCondition'), 2), (h('flg'), 2), (h('zoneNo'), 2)],
              [(0x1000 + i, 1 + i, 1, 6144 + i, 1501) for i in range(23)]),
        Table(h('FLD_NameCondition'), [(h('ID'), 9), (h('a'), 2)], [(0x2000 + i, i) for i in range(21)]),
        Table(h('FnetVeinList'), [(h('ID'), 9), (0xBF16FE7D, 1), (0x3791D641, 1)], [(0x3000 + i, i, 0) for i in range(110)],
              base=0),
        Table(h('FLD_WeatherRefer'), [(h('ID'), 9), (h('zoneID'), 2)], [(0x4000 + i, r) for i, r in enumerate((1, 2, 80, 100))]),
        Table(h('SHP_Prices'), [(h('ID'), 9), (h('Price'), 3), (h('reward'), 2)], [(0x5000 + i, 100, 0) for i in range(4)]),
        Table(h('CHR_EnList'), [(h('ID'), 9), (h('ZoneID'), 1)], [(0x6000 + i, 2) for i in range(10)], base=0),
        Table(REWARDS, [(h('ID'), 9), (h('zone'), 1), (0x91C93FAD, 2)], [(0x7000 + i, 2, 1 + i) for i in range(4)]),
        Table(h('FLD_SePopList'), [(h('ID'), 9), (h('name'), 7), (h('a'), 2)], [(h('SE_1'), b'SE_1', 1)]),
        Table(h('npc_union'), [(h('ID'), 9), (h('unionID'), 7)], [(h('uni0001'), b'uni0001')]),
        Table(h('MNU_GuestNpc'), [(h('ID'), 9), (h('a'), 2)], [(h('look'), 1)]),
        Table(h('FLD_FormationList'), [(h('ID'), 9), (h('a'), 2)], [(0, 1), (0, 2), (h('l'), 3)]),   # keys repeat
        Table(0x06FBB0CF, [(h('ID'), 9), (h('a'), 2)], [(0x8000 + i, i) for i in range(5)]),   # beside the locations
        Table(LOCATIONS, [(h('ID'), 9), (h('name'), 7), (0x9759C6FA, 2)],
              [(h('FLD_ZONE01_%02d' % r), b'FLD_ZONE01_%02d' % r, r) for r in range(1, 6)]),
    ]


GAME_LABELS = [b'FLD_ZONE01_%02d' % r for r in range(1, 6)]
LOC_FIX = 'write "@label:<name>" and declare the row of that name in mod.json\'s "rows"'
ROW_FIX = ('give the row "$name": "<name>" and "@label:<name>" as its name, leave its key out, and '
           'declare that name in mod.json\'s "rows"')


def text():
    return [Table(PLACE_NAMES, [(0x8C7DD24D, 9), (mm3(b'name'), 7)], [(0x8000 + i, b'a place') for i in range(30)])]


def patch(*rows):
    return {'patch': True, 'rows': list(rows)}


def raster(*cells):
    """A region map with the game's regions, and cells (index, region) changed."""
    b = bytearray(b'zatr' + bytes(28) + bytes([2, 3, 11, 19] * 1000))
    for i, v in cells:
        b[32 + i] = v
    return bytes(b)


def zones(rows=31, last=100):
    """A zone table: rows of 1620 bytes that start with their region."""
    b = bytearray(b'SPT ' + struct.pack('<3I', 1, 1, 0) + b'WIFO' + struct.pack('<HHII', 6, rows, 16 + 1620 * rows, 0))
    for i in range(rows):
        b += struct.pack('<I', last if i == rows - 1 else i % 24) + bytes(1616)
    return bytes(b)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModStrict(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        b, rt = Path(cls.build.name), ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        cls.exe = b / ('mod_strict_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-I%s' % rt, '-I%s' % (rt / 'platform'),
                        str(ROOT / 'tests/mod_strict_check.c'),
                        *(str(rt / f) for f in ('mod_strict.c', 'mod_state.c', 'mod_ids.c', 'bdat_merge.c', 'gimk_merge.c',
                                                'mod_settings.c', 'mod_in_play.c', 'platform/common.c', 'platform/%s.c' % plat)),
                        *libs, '-o', str(cls.exe)], check=True)
        cls.game = b / 'game'
        (cls.game / 'bdat/us').mkdir(parents=True)
        (cls.game / 'bdat/common.bdat').write_bytes(write_file(game()))
        (cls.game / 'bdat/us/common_ms.bdat').write_bytes(write_file(text()))
        (cls.game / 'gimmick/1501').mkdir(parents=True)
        (cls.game / 'gimmick/1501/arrangement_locationdata.gimk').write_bytes(
            gimk([(0, float(i), i) for i in range(5)], GAME_LABELS))

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.mods = Path(tmp.name)

    def look(self, files, manifest='{"id": "m"}', mounted=True):
        """A mod of these files ({path in romfs: bytes, text or a JSON object}) checked:
        (left out, why, ask again later, how many game files were read)."""
        d = self.mods / ('m%d' % len(list(self.mods.iterdir())))
        d.mkdir()
        if manifest is not None:
            (d / 'mod.json').write_text(manifest if isinstance(manifest, str) else json.dumps(manifest))
        for rel, data in files.items():
            p = d / 'romfs' / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data if isinstance(data, bytes) else (data if isinstance(data, str) else json.dumps(data)).encode())
        env = dict(os.environ, XCX_MOD_DIR=str(self.mods))
        env.pop('XCX_TEST_GAME', None)
        if mounted:
            env['XCX_TEST_GAME'] = str(self.game)
        r = subprocess.run([str(self.exe), d.name], capture_output=True, text=True, env=env, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        lines = r.stdout.splitlines()
        f = next(x for x in lines if x.startswith('mod ')).split(' ', 4)
        self.said = [x for x in lines if x.startswith('log ')]
        return f[2] == '1', f[4] if len(f) > 4 else '', f[3] == '1', int(lines[-1].split()[1])

    def refused_with(self, files, line, manifest='{"id": "m"}'):
        """refused, with exactly this line"""
        bad, why, _, _ = self.look(files, manifest)
        self.assertEqual((bad, why), (True, line))
        self.assertFalse(self.look(files, None)[0])

    def refused(self, files, *parts, manifest='{"id": "m"}'):
        bad, why, _, _ = self.look(files, manifest)
        self.assertTrue(bad, 'loaded: %s' % files)
        for p in parts:
            self.assertIn(p, why)
        # the same files without a mod.json: an older mod, never left out
        self.assertFalse(self.look(files, None)[0])

    def loads(self, files, manifest='{"id": "m"}'):
        bad, why, _, reads = self.look(files, manifest)
        self.assertFalse(bad, why)
        return reads

    # ---- mod.json

    def test_numbers_in_mod_json(self):
        cases = [
            ({'regions': [{'name': 'isle', 'id': 24}]}, 'region "isle": leave "id" out'),
            ({'regions': [24]}, 'region 24 has a number and no name'),
            ({'regions': [20]}, '"game": 20'),
            ({'regions': [{'name': 'harbor', 'id': 20}]}, 'region "harbor": write "game": 20 instead of "id"'),
            ({'flags': [{'name': 'a', 'type': 1}, {'name': 'b', 'type': 1, 'id': 49153}]}, 'flag "b": leave "id" out'),
            ({'rewards': [{'name': 'r', 'index': 32768}]}, 'reward "r": leave "index" out'),
            ({'rows': [{'table': 'FLD_NameCondition', 'name': 'c', 'id': 22}]}, 'row "c": leave "id" out'),
            ({'rows': [{'table': 'FLD_NameCondition', 'name': 'c', 'refs': ['FLD_FieldNameList.nameCondition']}]},
             'row "c": leave "refs" out'),
            ({'sites': [{'name': 's', 'id': 110}]}, 'site "s": leave "id" out'),
        ]
        for m, why in cases:
            bad, said, _, _ = self.look({}, dict(m, id='m'))
            self.assertTrue(bad, m)
            self.assertTrue(said.startswith('mod.json: '), said)
            self.assertIn(why, said)

    def test_a_look_at_mod_json_says_nothing_in_the_log(self):
        # the hand-out and the mod state read the file too, and say what they leave out
        self.loads({}, {'id': 'm', 'flags': [{'name': 'a', 'type': 1}, {'name': 'a', 'type': 1}],
                        'regions': [{'name': 'isle', 'set': 'Not A Name'}]})
        self.assertEqual(self.said, [])

    def test_a_mod_json_that_cannot_be_read_is_still_one(self):
        self.assertTrue(self.look({'zone/zone0001.atr': raster((5, 30))}, '')[0])
        self.assertFalse(self.look({'zone/zone0001.atr': raster((5, 19))}, '')[0])

    def test_a_long_path_keeps_the_fix(self):
        _, why, _, _ = self.look({'bdat/%s/%s.json' % ('d' * 60, 'T' * 60): {'table': 'SEG_TerminalZone24', 'schema': [],
                                                                          'rows': []}})
        self.assertTrue(why.startswith('romfs/...'), why)
        self.assertIn('write "table": "SEG_TerminalZone@region:<name>"', why)

    def test_a_variants_files_are_looked_at_too(self):
        """every variant the mod.json declares, picked or not (docs/mod-settings.md, "Variants")"""
        bad = {'../variants/v/bdat/common/FLD_FieldNameList.json': patch({'ID': 'new_one', 'name': 31})}
        manifest = {'id': 'm', 'variants': [{'when': 'timer=wiiu', 'romfs': 'variants/v'}]}
        self.refused(bad, 'variants/v/bdat/common/FLD_FieldNameList.json: ', 'added row 31 by number', manifest=manifest)
        self.loads(bad, {'id': 'm'})   # a folder no variant names is not the mod's

    def test_names_in_mod_json(self):
        self.loads({}, {'id': 'm', 'version': '1', 'requires': [], 'features': ['x'],
                        'regions': [{'name': 'isle', 'after': 'primordia'}, {'name': 'harbor', 'game': 20}],
                        'flags': [{'name': 'a', 'type': 1}], 'rewards': [{'name': 'r'}],
                        'rows': [{'table': 'FLD_NameCondition', 'name': 'c'}], 'sites': [{'name': 's'}]})

    # ---- data tables

    def test_a_names_only_region_mod_loads_without_reading_the_game(self):
        reads = self.loads({
            'bdat/common/FLD_FieldNameList.json': patch({'$name': 'isle', 'name': '@row:name', 'zoneNo': 1501,
                                                         'nameCondition': '@row:cond', 'flg': '@flag:seen'}),
            'bdat/common/FLD_WeatherRefer.json': patch({'$key': 'weather', 'zoneID': '@region:isle'},
                                                       {'ID': 'm/sound', 'zoneID': '@region:isle'},
                                                       {'$of': 'other/weather', 'zoneID': '@region:isle'}),
            'bdat/common/SEG_TerminalZone-isle.json': dict(REGION, rows=[
                {'$name': 'hex/1', 'ID': 'h1', 'flg_open': '@flag:hex', '<5BF33ED8>': 0, '<70BAC821>': 0},
                {'ID': 'h2', 'flg_open': 0, '<5BF33ED8>': 0, '<70BAC821>': 0}]),
            'bdat/us/common_ms/F05B0D47.json': patch({'$name': 'name', 'name': 'Isle'}),
            'zone/zone0001/isle.json': {'runs': [[1, 2, 3, '@region:isle'], [1, 9, 1, 19]]},
            'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [{'enemies': [['@row:en', 100]]}]},
        }, {'id': 'm', 'regions': [{'name': 'isle'}]})
        self.assertEqual(reads, 0)

    def test_numbers_in_known_columns(self):
        cases = [
            ('FLD_WeatherRefer', {'zoneID': 24}, 'row 0, zoneID: region 24 by number; write "@region:<name>"'),
            ('CHR_EnList', {'ZoneID': 255}, 'region 255 by number'),
            ('FLD_FieldNameList', {'flg': 0xC000}, 'flg: flag 49152 by number; write "@flag:<name>"'),
            ('FLD_FieldNameList', {'flg': 0xFE18}, 'flag 65048 by number'),
            ('FLD_FieldNameList', {'nameCondition': 22}, 'added row 22 by number; write "@row:<name>"'),
            ('FLD_FieldNameList', {'name': 31}, 'added row 31 by number'),
            ('FnetVeinList', {'<3791D641>': 110}, 'FrontierNav site 110 by number; write "@site:<name>"'),
            ('FA12D19B', {'<91C93FAD>': 0x8000}, 'reward 32768 by number; write "@reward:<name>"'),
        ]
        for table, cells, why in cases:
            self.refused({'bdat/common/%s.json' % table: patch(dict({'ID': 'new_one'}, **cells))},
                         'romfs/bdat/common/%s.json: ' % table, why)

    def test_numbers_of_the_games_things_in_the_same_columns(self):
        self.loads({
            'bdat/common/FLD_WeatherRefer.json': patch({'$key': 'a', 'zoneID': 2}, {'$key': 'b', 'zoneID': 80},
                                                       {'$key': 'c', 'zoneID': 100}, {'$key': 'd', 'zoneID': 1501}),
            'bdat/common/FLD_FieldNameList.json': patch({'$id': 2, 'nameCondition': 21, 'name': 30, 'flg': 6145},
                                                        {'$id': 3, 'flg': 0xFFFF}),
            'bdat/common/FnetVeinList.json': patch({'$id': 109, '<3791D641>': 108}),
            'bdat/common/FA12D19B.json': patch({'$id': 1, '<91C93FAD>': 300}),
            # how far the story is, in columns named like flags: 60000 as "no limit"
            'bdat/common/DRP_ItemTable.json': patch({'$id': 1, 'S_FLG_MIN': 1001, 'S_FLG_MAX': 60000}),
            'bdat/common/22C7CCA1.json': patch({'$id': 1, 'flag': 60000}),
            # a price and a squad reward above 0xC000 are no flags: only the known flag columns are looked at
            'bdat/common/SHP_Prices.json': patch({'$id': 1, 'Price': 50000, 'reward': 0xC100}),
            'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [{'enemies': [[9, 100]]}]},
            'zone/zone0001/cells.json': {'runs': [[1, 2, 3, 19], [1, 2, 3, 100]]},
        })

    # ---- keys written by hand

    WEATHER = 'bdat/common/FLD_WeatherRefer.json'

    def test_a_key_written_by_hand(self):
        at = 'romfs/' + self.WEATHER + ': row 0: a key written by hand (%s); '
        new = 'write "$key": "<name>" instead'
        for key, shown, fix in (('weather', '"weather"', new), ('<00ABCDEF>', '"<00ABCDEF>"', new), (77, '"77"', new),
                                ('M/weather', '"M/weather"', new),   # no mod's id has capitals
                                ('isle/caf\u00e9', '"isle/caf??"', new), ('', '""', new), ('a b/c', '"a b/c"', new),
                                ('other/w', '"other/w"', new + ', or "$of": "other/w" for a row the mod other adds'),
                                ('m/', '"m/"', new), ('/w', '"/w"', new), ('a\nb\u00e9', '"a?b??"', new)):
            self.refused_with({self.WEATHER: patch({'ID': key, 'zoneID': 1})}, at % shown + fix)
        self.refused_with({self.WEATHER: patch({'zoneID': 1, '<DBEA0DF4>': 'weather'})}, at % '"weather"' + new)
        # beside a name, also in a text table, whose key column has another name
        self.refused_with({'bdat/common/FLD_NameCondition.json': patch({'$key': 'x', 'a': 1}, {'$name': 'c', 'ID': 'cond'})},
                          'romfs/bdat/common/FLD_NameCondition.json: row 1: a key written by hand ("cond"); leave it out, '
                          'it is made of the row\'s "$name"')
        # rows others point at need a number, so a "$name"
        for path, cells in (('us/common_ms/F05B0D47', {'<8C7DD24D>': 'isle', 'name': 'Isle'}),
                            ('common/FLD_FieldNameList', {'ID': 'isle', 'zoneNo': 1501}),
                            ('common/FLD_NameCondition', {'ID': 'isle', 'a': 1}),
                            ('common/06FBB0CF', {'ID': 'isle'})):   # beside the locations
            self.refused({'bdat/%s.json' % path: patch(cells)},
                         'a key written by hand ("isle"); write "$name": "<name>" instead')

    def test_the_longest_line_is_whole(self):
        key = 'x' * 20 + '/' + 'y' * 19
        _, why, _, _ = self.look({self.WEATHER: patch({'ID': key, 'zoneID': 1})})
        self.assertTrue(why.endswith('"$of": "%s" for a row the mod %s adds' % (key, 'x' * 20)), why)
        _, why, _, _ = self.look({self.WEATHER: patch({'ID': key + 'y', 'zoneID': 1})})   # cut: no "$of" to copy
        self.assertTrue(why.endswith('write "$key": "<name>" instead'), why)

    def test_keys_that_are_fine(self):
        h = lambda x: mm3(x.encode())
        self.loads({self.WEATHER: patch({'ID': 'm/weather', 'zoneID': 1},        # the one made of a name
                                        {'ID': '<%08X>' % 0x4001, 'zoneID': 2},   # the game's rows, edited
                                        {'ID': 0x4002, 'zoneID': 2}, {'$id': 1, 'ID': 'any', 'zoneID': 1}),
                    # a label, as text, hash or number, and where any column holds the key's text
                    'bdat/common/FLD_SePopList.json': patch({'ID': 'SE_2', 'name': 'SE_2'}, {'name': 'SE_3'},
                                                            {'ID': '<%08X>' % h('SE_4'), 'name': 'SE_4'},
                                                            {'ID': h('SE_5'), 'name': 'SE_5'}),
                    'bdat/common/npc_union.json': patch({'ID': 'uni0002', 'unionID': 'uni0002'}),
                    'bdat/us/common_ms/F05B0D47.json': patch({'<8C7DD24D>': 'Isle', 'name': 'Isle'}),
                    'bdat/common/MNU_GuestNpc.json': patch({'ID': 'my_look', 'a': 1}),     # found by its key
                    'bdat/common/FLD_FormationList.json': patch({'ID': 'land', 'a': 1}),   # its keys repeat
                    'bdat/common/own.json': {'table': 'MyTable', 'schema': [{'name': 'ID', 'type': 9}],
                                             'rows': [{'ID': 'mine'}]}})
        self.loads({self.WEATHER: patch({'ID': 'isle-mod/weather', 'zoneID': 1})}, '{"id": "isle-mod"}')
        self.refused({self.WEATHER: patch({'ID': 'm/weather', 'zoneID': 1})}, 'a key written by hand',
                     manifest='{"id": "isle-mod"}')
        # a mod.json that can't be read: no id to tell its keys by
        self.assertFalse(self.look({self.WEATHER: patch({'ID': 'weather', 'zoneID': 1})}, '{')[0])

    def test_a_key_of_another_label(self):
        self.refused_with({'bdat/common/FLD_SePopList.json': patch({'ID': 'mine', 'name': 'SE_2'})},
                          'romfs/bdat/common/FLD_SePopList.json: row 0: a key written by hand ("mine"); leave it out, it is '
                          "made of the row's name")
        self.refused({'bdat/common/npc_union.json': patch({'ID': 'mine', 'unionID': 'uni0002'})},
                     "leave it out, it is made of the row's unionID")
        self.refused({'bdat/common/FLD_SePopList.json': patch({'ID': 'mine', 'name': '', 'a': 4})},
                     'give the row its "name" instead')
        self.refused({'bdat/common/FLD_SePopList.json': patch({'ID': 'isle/se', 'a': 4})},   # no label to make one of
                     'give the row its "name" instead, the key is made of it, or "$of": "isle/se" for a row the mod isle adds')
        # a column given twice: the last one is the row's
        twice = '{"patch": true, "rows": [{"ID": "mine", "name": "mine", "name": "SE_2"}]}'
        self.refused({'bdat/common/FLD_SePopList.json': twice}, "leave it out, it is made of the row's name")
        # the label of another row of the file: that row, edited
        self.loads({'bdat/common/FLD_SePopList.json': patch({'name': 'SE_9', 'a': 1}, {'ID': 'SE_9', 'a': 5})})

    def test_a_file_the_merge_leaves_out_is_the_merges_to_refuse(self):
        for more in ({'table': 'FLD_WeatherRefer'}, {'schema': [{'name': 'ID', 'type': 9}]}):
            self.loads({self.WEATHER: dict(patch({'ID': 'weather', 'zoneID': 1}), **more)})

    def test_keys_before_the_games_files_are_mounted(self):
        bad = {self.WEATHER: patch({'ID': 'weather', 'zoneID': 1})}
        refused, _, later, _ = self.look(bad, mounted=False)
        self.assertEqual((refused, later), (False, True))   # asked again
        ok = {self.WEATHER: patch({'ID': 'm/weather', 'zoneID': 1}, {'$key': 'x', 'zoneID': 1})}
        self.assertEqual(self.look(ok, mounted=False)[2:], (False, 0))

    def test_rows_added_by_number(self):
        self.refused({'bdat/common/FLD_NameCondition.json': patch({'$id': 22, 'a': 1})},
                     'adds row 22 by number; give the row a "$name"')
        # a whole JSON table with a row past the game's, and a whole copy of the file
        t = game()[1]
        t.rows.append((0x9999, 5))
        rows = [{'$id': t.base + i, 'ID': '<%08X>' % k, 'a': v} for i, (k, v) in enumerate(t.rows)]
        whole = {'schema': [{'name': 'ID', 'type': 9}, {'name': 'a', 'type': 2}], 'rows': rows}
        self.refused({'bdat/common/FLD_NameCondition.json': whole}, 'adds row 22 by number; add rows with "patch": true')
        g = game()
        g[1] = t
        self.refused({'bdat/common.bdat': write_file(g)}, 'romfs/bdat/common.bdat: adds row 22 of table 7A058ADA')
        # the same table with the game's rows edited, and one without its last rows
        rows[3]['a'] = 77
        self.loads({'bdat/common/FLD_NameCondition.json': dict(whole, rows=rows[:21])})
        self.loads({'bdat/common/FLD_NameCondition.json': dict(whole, rows=rows[:15])})

    def test_a_whole_copy_that_edits_the_games_rows_loads(self):
        g = game()
        g[4].rows[0] = (g[4].rows[0][0], 50000, 0xC200)
        g[1].rows.pop()
        self.loads({'bdat/common.bdat': write_file(g)})
        # a number in an edited row past the first: a flag column, then a region's
        g[0].rows[7] = g[0].rows[7][:3] + (0xC005,) + g[0].rows[7][4:]
        self.refused({'bdat/common.bdat': write_file(g)}, 'row 8, <BC943D14>: flag 49157 by number')
        g[0].rows[7] = g[0].rows[7][:3] + (6151,) + g[0].rows[7][4:]
        g[3].rows[0] = (g[3].rows[0][0], 24)
        self.refused({'bdat/common.bdat': write_file(g)}, 'row 1, <8C44DF98>: region 24 by number', '(table FC830E48)')
        g = game() + [Table(mm3(b'SEG_TerminalZone24'), [(0x11, 9)], [(1,)])]
        self.refused({'bdat/common.bdat': write_file(g)}, 'in a whole copy; ship the table as JSON')

    def test_tables_of_the_mods_own(self):
        row = {'ID': 'h1', 'flg_open': 0, '<5BF33ED8>': 1, '<70BAC821>': 7}
        self.refused({'bdat/common/hex.json': dict(REGION, table='SEG_TerminalZone24', rows=[row])},
                     'write "table": "SEG_TerminalZone@region:<name>"')
        self.refused({'bdat/common/hex.json': dict(REGION, rows=[dict(row, **{'$id': 1})])},
                     'its rows are numbered ("$id"); leave "$id" out')
        self.refused({'bdat/common/mine.json': dict(REGION, table='MyOwnTable', rows=[dict(row, **{'$id': 1})])},
                     'its rows are numbered')
        # the number of a row only a mod can have added, in a column of the hexagon tables of every region
        self.refused({'bdat/common/hex.json': dict(REGION, rows=[dict(row, flg_open=0xC005)])}, 'flag 49157 by number')
        self.loads({'bdat/common/hex.json': dict(REGION, rows=[row, dict(row, **{'$name': 'hex/2', 'ID': 'h2'})])})
        # a region of the game's the mod takes over: its table's name is the game's number
        self.loads({'bdat/common/hex.json': dict(REGION, table='SEG_TerminalZone20', rows=[row])})

    def test_region_sets_by_number(self):
        fix = 'write "set": "<name>" on its region in mod.json and put the set\'s files in romfs/gimmick/@<name>/'
        schema = [{'name': 'ID', 'type': 9}, {'name': 'Set', 'type': 2}]
        for table in ('FLD_RegionSet@region:isle', 'FLD_RegionSet24', 'FLD_RegionSet20'):
            for row in ({'$id': 1, 'ID': 's', 'Set': 20240}, {'ID': 's', 'Set': 20240}):
                self.refused_with({'bdat/common/set.json': {'table': table, 'schema': schema, 'rows': [row]}},
                                  'romfs/bdat/common/set.json: a region set by number (FLD_RegionSet); ' + fix)
        # named by its file, and in a whole copy; told by the name alone, before the game's files are there
        self.refused_with({'bdat/common/FLD_RegionSet24.json': {'schema': schema, 'rows': [{'ID': 's', 'Set': 20240}]}},
                          'romfs/bdat/common/FLD_RegionSet24.json: a region set by number (FLD_RegionSet); ' + fix)
        whole = {'bdat/common.bdat': write_file(game() + [Table(mm3(b'FLD_RegionSet24'), [(0x11, 9), (mm3(b'Set'), 2)],
                                                                [(1, 20240)])])}
        line = 'romfs/bdat/common.bdat: a region set by number (FLD_RegionSet); ' + fix + ' (a whole copy)'
        self.refused_with(whole, line)
        self.assertEqual(self.look(whole, mounted=False)[:3], (True, line, False))
        # its folder, JSON records or a whole file
        for folder in ('20000', '20240', '32767', '59999'):
            for f in ('arrangement_itempopdata/points.json', 'arrangement_itempopdata.gimk'):
                self.refused_with({'gimmick/%s/%s' % (folder, f): b'SPT ' if f.endswith('.gimk') else
                                   {'records': [{'label': 'a', 'zone': 1501}]}},
                                  'romfs/gimmick/%s/%s: a region set by number (gimmick/%s/); %s' % (folder, f, folder,
                                                                                                    fix))
        for folder in ('1501', '10000', '19999', '60000', '020240'):   # the game's zones, and no set's folder
            self.loads({'gimmick/%s/arrangement_itempopdata/points.json' % folder:
                        {'records': [{'label': 'a', 'zone': 1501}]}})
        # an older mod, without a mod.json, keeps its numbered set
        self.assertFalse(self.look({'bdat/common/set.json': {'table': 'FLD_RegionSet24', 'schema': schema,
                                                             'rows': [{'$id': 1, 'ID': 's', 'Set': 20240}]},
                                    'gimmick/20240/arrangement_itempopdata.gimk': b'SPT '}, None)[0])

    def test_a_region_set_by_name(self):
        lists = {'table': 'Litemlist@set:ashen', 'schema': [{'name': '<DBEA0DF4>', 'type': 9},
                                                             {'name': '<DBAF43F0>', 'type': 7},
                                                             {'name': '<44F6C2ED>', 'type': 2}],
                 'rows': [{'<DBEA0DF4>': 'pt1', '<DBAF43F0>': 'pt1', '<44F6C2ED>': 27},
                          {'<DBEA0DF4>': 'pt2', '<DBAF43F0>': 'pt2', '<44F6C2ED>': 27}]}
        files = {'bdat/common/Litemlist-ashen.json': lists,
                 'gimmick/@ashen/arrangement_itempopdata/points.json': {'records': [
                     {'label': 'pt1', 'x': 1, 'y': 2, 'z': 3, 'size': [1, 0.1, 0], 'kind': 1, 'type': 4},
                     {'label': 'LI_A001', 'zone': 1501, 'x': 1, 'y': 2, 'z': 3, 'size': [1, 0.1, 0], 'kind': 1,
                      'type': 4}]}}
        manifest = {'id': 'm', 'regions': [{'name': 'isle', 'set': 'ashen'}]}
        self.assertEqual(self.loads(files, manifest), 0)
        # the set's own list is a table of the mod's own: no row numbers
        numbered = dict(lists, rows=[dict(r, **{'$id': i + 1}) for i, r in enumerate(lists['rows'])])
        self.refused(dict(files, **{'bdat/common/Litemlist-ashen.json': numbered}), 'its rows are numbered ("$id")',
                     manifest=json.dumps(manifest))
        # a whole placement file in the set's folder
        self.refused_with({'gimmick/@ashen/arrangement_itempopdata.gimk': b'SPT '},
                          'romfs/gimmick/@ashen/arrangement_itempopdata.gimk: a whole file in a region set; write its '
                          'records as JSON in arrangement_itempopdata/', manifest=json.dumps(manifest))
        self.refused_with({'gimmick/@ashen/arrangement_itempopdata.gimk.xpatch': b'XPAT'},
                          'romfs/gimmick/@ashen/arrangement_itempopdata.gimk.xpatch: a patch of a placement file in a '
                          'region set; write its records as JSON in arrangement_itempopdata/',
                          manifest=json.dumps(manifest))
        # its list by the number the set was handed: another start or mod may give that number another set
        by_number = 'its table is named by a region set\'s number; write "table": "Litemlist@set:<name>"'
        self.refused_with({'bdat/common/x.json': dict(lists, table='Litemlist20005')},
                          'romfs/bdat/common/x.json: ' + by_number, manifest=json.dumps(manifest))
        self.refused_with({'bdat/common/Litemlist20005.json': {k: v for k, v in lists.items() if k != 'table'}},
                          'romfs/bdat/common/Litemlist20005.json: ' + by_number, manifest=json.dumps(manifest))

    # ---- labels of new locations

    def test_a_new_location_with_its_label_written_by_hand(self):
        rows = json.dumps({'id': 'm', 'rows': [{'table': 'FLD_Location', 'name': 'loc/shore'}],
                           'regions': [{'name': 'isle', 'set': 'ashen'}]})
        table = 'romfs/bdat/common/FLD_Location.json: row 0: a new location with its label written by hand '
        # a row added by "$name", or by a key the game's table doesn't have
        for row in ({'$name': 'loc/shore', 'ID': 'my_place', 'name': 'my_place'},
                    {'$name': 'loc/shore', 'ID': '@label:loc/shore', 'name': 'my_place'},
                    {'ID': 'my_place', 'name': 'my_place'}, {'ID': 'my_place'},
                    {'$name': 'loc/shore', 'name': 'my_place'}, {'name': 'my_place'}):   # (its key is its label)
            self.refused_with({'bdat/common/FLD_Location.json': patch(row)}, table + '("my_place"); ' + ROW_FIX, rows)
        self.refused_with({'bdat/common/FLD_Location.json': patch({'$id': 2}, {'ID': 'FLD_ZONE01_03'},
                                                                  {'ID': '<12345678>', 'name': 'x'})},
                          table.replace('row 0', 'row 2') + '("<12345678>"); ' + ROW_FIX, rows)
        # the table named by its hash, and a key given as a number
        self.refused_with({'bdat/common/D12FB959.json': patch({'$name': 'loc/shore', 'ID': 'my_place'})},
                          table.replace('FLD_Location', 'D12FB959') + '("my_place"); ' + ROW_FIX, rows)
        self.refused_with({'bdat/common/FLD_Location.json': patch({'ID': 0x12345678})},
                          table[:-1] + '; ' + ROW_FIX, rows)
        # a box with a label that is no location of the game's: in a zone, in a region set (the game has no file
        # there), and in a zone of the game's without a location file
        box = {'x': 1, 'y': 2, 'z': 3, 'size': [5, 5, 0], 'kind': 2, 'type': 5}
        for folder, label in (('1501', 'MY_PLACE'), ('1501', 'FLD_ZONE01_06'), ('@ashen', 'MY_PLACE'),
                              ('1502', 'MY_PLACE')):
            path = 'gimmick/%s/arrangement_locationdata/a.json' % folder
            self.refused_with({path: {'records': [dict(box, label='@label:loc/shore'), dict(box, label=label)]}},
                              'romfs/%s: record 2: a new location with its label written by hand ("%s"); %s'
                              % (path, label, LOC_FIX), rows)
        # another mod's location changed ("$of") is no new one: what its row may not give is the merge's to say
        self.loads({'bdat/common/FLD_Location.json': patch({'$of': 'o/k', 'name': 'A place'}, {'$of': 'o/k', 'ID': 'x'})},
                   rows)
        # the game's locations edited, by "$id" or by key, and boxes added under their labels
        self.loads({'bdat/common/FLD_Location.json': patch({'$id': 2, 'name': 'renamed'},
                                                           {'ID': 'FLD_ZONE01_03', 'name': 'FLD_ZONE01_03'},
                                                           {'ID': '<%08X>' % mm3(b'FLD_ZONE01_04'), 'name': 'x'}),
                    'gimmick/1501/arrangement_locationdata/a.json': {'records': [
                        dict(box, label='FLD_ZONE01_05'), {'label': 'FLD_ZONE01_01', 'index': 0, 'x': 7}]}}, rows)
        # three records: the hand label after two of the game's in the same zone file; none at all
        path = 'gimmick/1501/arrangement_locationdata/a.json'
        self.refused_with({path: {'records': [dict(box, label='FLD_ZONE01_05'), dict(box, label='FLD_ZONE01_01'),
                                              dict(box, label='MY_PLACE')]}},
                          'romfs/%s: record 3: a new location with its label written by hand ("MY_PLACE"); %s'
                          % (path, LOC_FIX), rows)
        self.loads({path: {'records': []}}, rows)
        # a key of "@label:" with a name written by hand, and a label shown with its odd bytes as '?'
        self.refused_with({'bdat/common/FLD_Location.json': patch({'ID': '@label:loc/shore', 'name': 'my_place'})},
                          table + '("my_place"); ' + ROW_FIX, rows)
        self.refused_with({'bdat/common/FLD_Location.json': patch({'$name': 'loc/shore', 'ID': 'my\nplace\u00e9'})},
                          table + '("my?place??"); ' + ROW_FIX, rows)
        # a box for a location of the game's outside its zone's file: in a set, and in another zone
        self.loads({'gimmick/@ashen/arrangement_locationdata/a.json': {'records': [dict(box, label='FLD_ZONE01_01')]},
                    'gimmick/1502/arrangement_locationdata/a.json': {'records': [dict(box, label='FLD_ZONE01_02')]}},
                   rows)
        # a new location by name: neither the game's table nor its location file is read
        named = {'bdat/common/FLD_Location.json': patch({'$name': 'loc/shore', 'ID': '@label:loc/shore',
                                                         'name': '@label:loc/shore'}),
                 'gimmick/1501/arrangement_locationdata/a.json': {'records': [dict(box, label='@label:loc/shore')]},
                 'gimmick/@ashen/arrangement_locationdata/a.json': {'records': [dict(box, label='@label:loc/shore')]}}
        self.assertEqual(self.loads(named, rows), 0)
        named['bdat/common/FLD_Location.json'] = patch({'$name': 'loc/shore', 'name': '@label:loc/shore'})
        self.assertEqual(self.loads(named, rows), 0)
        self.loads({'bdat/common/FLD_Location.json': patch({'name': 'FLD_ZONE01_03'})}, rows)   # the game's
        # rows past the game's in a whole copy are rows by number
        g = game()
        g[-1].rows.append((mm3(b'my_place'), b'my_place', 6))
        self.refused({'bdat/common.bdat': write_file(g)}, 'adds row 6 of table D12FB959', manifest=rows)

    def test_new_location_labels_before_the_games_files_are_mounted(self):
        box = {'label': 'MY_PLACE', 'x': 1, 'y': 2, 'z': 3, 'size': [5, 5, 0], 'kind': 2, 'type': 5}
        manifest = json.dumps({'id': 'm', 'regions': [{'name': 'isle', 'set': 'ashen'}]})
        table, records = 'bdat/common/FLD_Location.json', 'arrangement_locationdata/a.json'
        for files, refused in (({table: patch({'ID': 'my_place', 'name': 'my_place'})}, False),
                               ({'gimmick/1501/' + records: {'records': [box]}}, False),
                               ({'gimmick/@ashen/' + records: {'records': [box]}}, False),   # the game's table
                               ({table: patch({'$name': 'p', 'ID': 'my_place'})}, True)):
            bad, _, later, _ = self.look(files, manifest, mounted=False)
            self.assertEqual((bad, later), (refused, not refused), files)

    # ---- the other files

    def test_the_region_map(self):
        self.refused({'zone/zone0001.atr': raster((5, 24))}, 'romfs/zone/zone0001.atr: holds region 24 by number')
        mine, theirs = raster(*((i, 31) for i in range(40, 60))), raster()
        self.refused({'zone/zone0001.atr.xpatch': file_patch.make(theirs, mine)}, 'holds region 31 by number')
        self.refused({'zone/zone0001/isle.json': {'runs': [[1, 2, 3, 2], [1, 2, 3, 24]]}},
                     'run 2: region 24 by number; write "@region:<name>"')
        # a chart's paint files (zone/chart/, runtime/far_zone.c) are paint files too; a folder below is not one
        self.refused({'zone/chart/ice.json': {'runs': [[1, 2, 3, 30]]}},
                     'run 1: region 30 by number; write "@region:<name>"')
        self.loads({'zone/chart/ice.json': {'runs': [[1, 2, 3, '@region:ice']]}})
        self.loads({'zone/chart/old/ice.json': {'runs': [[1, 2, 3, 30]]}})
        # cells moved between the game's own regions
        moved = raster(*((i, 4) for i in range(40, 60)))
        self.loads({'zone/zone0001.atr': moved})
        self.loads({'zone/zone0001.atr.xpatch': file_patch.make(theirs, moved)})
        # a name's number before a region's cells doesn't end the look
        marked = bytearray(mine)
        at = marked.index(bytes([31]) * 20) - 16
        marked[at:at + 4] = bytes.fromhex('F1A60001')
        self.refused({'zone/zone0001.atr.xpatch': file_patch.make(theirs, bytes(marked), {'F1A60001': '@flag:a'})},
                     'holds region 31 by number')

    def test_the_zone_table(self):
        self.refused({'gimmick/world_info.bin': zones(last=24)}, 'a row for region 24')
        self.refused({'gimmick/world_info.bin': zones(rows=32)}, 'adds rows')
        self.refused({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), zones(rows=32))}, 'adds rows')
        # the same rows, a game row's region changed to a mod's: whole and patched
        self.refused({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), zones(last=24))}, 'a row for region 24')
        marked = bytearray(zones(last=24))
        marked[4:8] = bytes.fromhex('F1A60001')
        self.refused({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), bytes(marked), {'F1A60001': '@flag:a'})},
                     'a row for region 24')
        self.loads({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), zones(last=90))})
        edited = bytearray(zones())
        edited[100:120] = b'gimmick/1501/other.x'
        self.loads({'gimmick/world_info.bin': bytes(edited)})
        self.loads({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), bytes(edited))})

    def test_whole_placement_files(self):
        for folder in ('@ashen', '@a.b-c_d'):
            self.refused_with({'gimmick/%s/arrangement_itempopdata.gimk' % folder: b'SPT '},
                              'romfs/gimmick/%s/arrangement_itempopdata.gimk: a whole file in a region set; write its '
                              'records as JSON in arrangement_itempopdata/' % folder)
        for folder in ('1501', '10000', '19999', '60000'):   # the game's zones
            self.loads({'gimmick/%s/arrangement_itempopdata.gimk' % folder: b'SPT '})
        self.loads({'gimmick/@ashen/arrangement_itempopdata/points.json': {'records': []}})

    def test_an_added_enemy_by_number(self):
        self.refused({'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [
            {'enemies': [[3, 50]]}, {'enemies': [[4, 50], [10, 50]]}]}},
            'group 2: added enemy row 10 by number; write "@row:<name>"')

    def test_files_of_other_kinds_and_broken_ones_are_let_through(self):
        self.assertEqual(self.loads({'map/ma9990.pieces/pieces.txt': 'xcx-map-pieces 1\n', 'chr/np/x.wimdo': b'24',
                                     'script/a.sb': b'x', 'bdat/common/Broken.json': '{"rows": [',
                                     'bdat/other.bdat': b'not a table file'}), 0)

    # ---- what the line says

    def test_the_first_file_by_name_and_how_many_more(self):
        bad = patch({'ID': 'x', 'zoneID': 24})
        _, why, _, _ = self.look({'zone/zone0001.atr': raster((1, 30)), 'bdat/common/FLD_WeatherRefer.json': bad,
                                  'bdat/common/FLD_ZoneEnvSe.json': bad})
        self.assertTrue(why.startswith('romfs/bdat/common/FLD_WeatherRefer.json: '), why)
        self.assertTrue(why.endswith('(and 2 more files)'), why)

    def test_before_the_games_files_are_mounted(self):
        # what needs the game's tables waits; what doesn't is refused at once
        bad, _, later, _ = self.look({'bdat/common/FLD_NameCondition.json': patch({'$id': 22, 'a': 1})}, mounted=False)
        self.assertEqual((bad, later), (False, True))
        bad, _, later, _ = self.look({'bdat/common/FLD_WeatherRefer.json': patch({'ID': 'x', 'zoneID': 24})}, mounted=False)
        self.assertEqual((bad, later), (True, False))

    def test_text_in_many_languages(self):
        files = {'bdat/%s/common_ms/F05B0D47.json' % f: patch({'$id': 3, 'name': 'x'})
                 for f in ('us', 'jp', 'fr', 'ge', 'it', 'sp')}
        files['bdat/common/FLD_FieldNameList.json'] = patch({'$id': 1, 'name': 5})
        for f in ('jp', 'fr', 'ge', 'it', 'sp'):
            (self.game / 'bdat' / f).mkdir(exist_ok=True)
            (self.game / 'bdat' / f / 'common_ms.bdat').write_bytes(write_file(text()))
        # seven of the game's files, four of them kept at a time: the English one, which two of the mod's files need, may
        # be read again, as the folders' order (the file system's) has it
        self.assertIn(self.loads(files), (7, 8))


if __name__ == '__main__':
    unittest.main()
