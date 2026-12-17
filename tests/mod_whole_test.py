"""runtime/mod_whole.c: a mod whose mod.json says "all_or_nothing": true is used whole or not at all, and one that
names "game_versions" only on those game builds (docs/mod-all-or-nothing.md). The mods and the game's files are made
up; tests/mod_whole_check.c runs the real check on them, with the data table merge (bdat_merge_check) standing in:
the merge's own check mode is run on the game's files by xcx.exe --check-mods.

    python tests/mod_whole_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT / 'tools'))
import file_patch  # noqa: E402
from bdat_merge_test import clang  # noqa: E402
from gimk_merge_test import gimk  # noqa: E402

GAME_FILE = b'the game file as this version has it' * 20
OTHER_COPY = b'the game file as another version had it' * 20
LABELS = [b'FLD_ZONE01_%02d' % r for r in range(1, 6)]


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModWhole(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        b, rt = Path(cls.build.name), ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':   # linux.c's one SDL call, without an SDL3 package
            (b / 'sdl/SDL3').mkdir(parents=True)
            (b / 'sdl/SDL3/SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (b / 'sdl/stub.c').write_text('#include <SDL3/SDL_clipboard.h>\n'
                                          'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = ['-I%s' % (b / 'sdl'), str(b / 'sdl/stub.c')]
        cls.exe = b / ('mod_whole_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall',
                        '-DFILE_PATCH_NO_SERVE', '-I%s' % rt, '-I%s' % (rt / 'platform'), *stub,
                        str(ROOT / 'tests/mod_whole_check.c'),
                        *(str(rt / f) for f in ('mod_whole.c', 'mod_state.c', 'mod_ids.c', 'bdat_merge.c', 'gimk_merge.c',
                                                'file_patch.c', 'platform/common.c', 'platform/%s.c' % plat)),
                        *libs, '-o', str(cls.exe)], check=True)
        cls.game = b / 'game'
        (cls.game / 'chr').mkdir(parents=True)
        (cls.game / 'chr/thing.bin').write_bytes(GAME_FILE)
        (cls.game / 'gimmick/1501').mkdir(parents=True)
        (cls.game / 'gimmick/1501/arrangement_locationdata.gimk').write_bytes(
            gimk([(0, float(i), i) for i in range(5)], LABELS))

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.mods = Path(tmp.name)

    def mod(self, files, manifest):
        d = self.mods / ('m%d' % len([p for p in self.mods.iterdir() if p.is_dir()]))
        d.mkdir()
        if manifest is not None:
            (d / 'mod.json').write_text(manifest if isinstance(manifest, str) else json.dumps(manifest))
        for rel, data in files.items():
            p = d / 'romfs' / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data if isinstance(data, bytes) else (data if isinstance(data, str) else json.dumps(data)).encode())
        return d.name

    def run_check(self, *args, mounted=True):
        env = dict(os.environ, XCX_MOD_DIR=str(self.mods))
        env.pop('XCX_TEST_GAME', None)
        if mounted:
            env['XCX_TEST_GAME'] = str(self.game)
        r = subprocess.run([str(self.exe), *args], capture_output=True, text=True, env=env, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.out = r.stdout.splitlines()
        return self.out

    def judge(self, files, manifest, mounted=True, mode='whole'):
        """(verdict 0 used / 1 version / 2 a file doesn't fit, ask again later, why)"""
        name = self.mod(files, manifest)
        lines = self.run_check(mode, name, mounted=mounted)
        f = next(x for x in lines if x.startswith('mod ')).split(' ', 4)
        return int(f[2]), f[3] == '1', f[4] if len(f) > 4 else ''

    def tables(self):
        return [x for x in self.out if x.startswith('table ')]

    # ---- game_versions

    def test_game_versions(self):
        self.assertEqual(self.judge({}, {'id': 'm', 'game_versions': ['2.0.0']})[0], 0)
        self.assertEqual(self.judge({}, {'id': 'm', 'game_versions': ['1.0.1', '2.0.0']})[0], 0)
        v, _, why = self.judge({}, {'id': 'm', 'game_versions': ['1.0.1']})
        self.assertEqual((v, why), (1, '1.0.1'))   # the versions it names; the line adds this one
        self.assertEqual(self.judge({}, {'id': 'm', 'game_versions': []})[0], 0, 'an empty list: any')

    def test_game_versions_at_their_limits(self):
        eight = ['1.0.%d' % i for i in range(7)] + ['2.0.0']
        self.assertEqual(self.judge({}, {'id': 'm', 'game_versions': eight})[0], 0, 'eight versions')
        v, _, why = self.judge({}, {'id': 'm', 'game_versions': ['1.0.%d' % i for i in range(3)]})
        self.assertEqual((v, why), (1, '1.0.0, 1.0.1, 1.0.2'), 'three, none this one')
        for bad in (eight + ['3.0.0'], ['2.0'], ['2.0.0.0.0.00']):   # a ninth, too short, too long (12)
            self.assertEqual(self.judge({}, {'id': 'm', 'game_versions': bad})[:3:2], (1, ''), bad)

    def test_all_or_nothing_that_is_not_true_or_false_leaves_the_mod_out(self):
        for bad in ('1', '"true"', 'null'):
            v, _, why = self.judge({}, '{"id": "m", "all_or_nothing": %s, "version": "1"}' % bad, mode='versions')
            self.assertEqual((v, why), (2, "its mod.json's all_or_nothing is neither true nor false"), bad)

    def test_game_versions_that_are_not_a_list_leave_the_mod_out(self):
        for bad in ('"2.0.0"', '[1.4]', '["2.0.0", 3]', '["v2.0.0"]', '{"2.0.0": 1}'):
            v, _, why = self.judge({}, '{"id": "m", "game_versions": %s, "version": "1"}' % bad)
            self.assertEqual((v, why), (1, ''), bad)

    def test_game_versions_are_read_without_the_files(self):
        """a reader's question (files 0) still tells the version; an all-or-nothing mod is let in"""
        v, _, _ = self.judge({}, {'id': 'm', 'game_versions': ['1.0.1']}, mode='versions')
        self.assertEqual(v, 1)
        v, _, _ = self.judge({'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')},
                             {'id': 'm', 'all_or_nothing': True}, mode='versions')
        self.assertEqual(v, 0)

    def test_another_game_version_is_told_before_any_file(self):
        v, _, why = self.judge({'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')},
                               {'id': 'm', 'all_or_nothing': True, 'game_versions': ['1.0.1']})
        self.assertEqual((v, why), (1, '1.0.1'))

    # ---- file patches

    def test_a_file_patch_that_fits(self):
        files = {'chr/thing.bin.xpatch': file_patch.make(GAME_FILE, GAME_FILE + b'more')}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True}), (0, False, ''))
        self.assertTrue(any('every file fits' in x for x in self.out), self.out)

    def test_a_file_patch_made_from_another_copy_refuses_the_mod(self):
        files = {'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x'), 'chr/whole.bin': b'a whole file'}
        v, later, why = self.judge(files, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual((v, later), (2, False))
        self.assertTrue(why.startswith('romfs/chr/thing.bin.xpatch: made from another copy of the file'), why)

    def test_without_all_or_nothing_nothing_is_looked_at(self):
        files = {'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}
        self.assertEqual(self.judge(files, {'id': 'm'}), (0, False, ''))
        self.assertEqual(self.judge(files, None), (0, False, ''), 'no mod.json')
        self.assertEqual(self.judge(files, '{"id": "m", "all_or_nothing": false}'), (0, False, ''))

    def test_a_patch_of_a_file_the_game_lacks(self):
        files = {'chr/none.bin.xpatch': file_patch.make(GAME_FILE, b'x')}
        v, _, why = self.judge(files, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual((v, why), (2, 'romfs/chr/none.bin.xpatch: this game version has no such file'))

    def test_a_damaged_patch(self):
        good = bytearray(file_patch.make(GAME_FILE, GAME_FILE + b'more'))
        good[-1] ^= 0xFF
        v, _, why = self.judge({'chr/thing.bin.xpatch': bytes(good)}, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual(v, 2)
        self.assertIn('damaged', why)

    def test_a_patch_of_a_data_table(self):
        v, _, why = self.judge({'bdat/common.bdat.xpatch': b'XPAT'}, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual(v, 2)
        self.assertIn('merged from JSON tables instead', why)

    def test_before_the_game_is_mounted_it_is_asked_again(self):
        files = {'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True}, mounted=False), (0, True, ''))

    def test_the_first_file_by_name_and_how_many_more(self):
        files = {'chr/z.bin.xpatch': file_patch.make(OTHER_COPY, b'x'), 'chr/a.bin.xpatch': file_patch.make(OTHER_COPY, b'x'),
                 'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}
        v, _, why = self.judge(files, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual(v, 2)
        self.assertTrue(why.startswith('romfs/chr/a.bin.xpatch: '), why)
        self.assertTrue(why.endswith('(and 2 more files)'), why)

    # ---- data tables

    def test_each_data_file_is_merged_once_with_its_tables(self):
        files = {'bdat/common.bdat': b'a whole copy', 'bdat/common/SHP_Prices.json': {'patch': True, 'rows': []},
                 'bdat/common/CHR_EnList.json': {'patch': True, 'rows': []},
                 'bdat/us/common_ms/msg.json': {'patch': True, 'rows': []},
                 'zone/zone0001/isle.json': {'paint': []}}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True})[0], 0)
        self.assertEqual(sorted(self.tables()), ['table bdat/common.bdat 1 2', 'table bdat/us/common_ms.bdat 0 1',
                                                 'table zone/zone0001.atr 0 1'])

    def test_other_files_in_a_table_folder_are_passed_over(self):
        files = {'bdat/common/a.json': {'patch': True, 'rows': []}, 'bdat/common/b.txt': b'notes',
                 'bdat/common/c.json': {'patch': True, 'rows': []}}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True})[0], 0)
        self.assertEqual(self.tables(), ['table bdat/common.bdat 0 2'], 'one merge with both tables')

    def test_a_folder_inside_a_table_folder_is_its_own_file(self):
        files = {'bdat/common/a.json': {'patch': True, 'rows': []}, 'bdat/common/m/b.json': {'patch': True, 'rows': []},
                 'bdat/common/z.json': {'patch': True, 'rows': []}}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True})[0], 0)
        self.assertEqual(sorted(self.tables()), ['table bdat/common.bdat 0 2', 'table bdat/common/m.bdat 0 1'],
                         'each folder merged once')

    def test_another_merge_running_lets_the_mod_in_for_this_look(self):
        files = {'bdat/common/a.json': '{"patch": true, "rows": [], "x": "busy"}'}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True}),
                         (0, False, 'romfs/bdat/common/: another merge is running'), 'never waited for, never kept')

    def test_a_game_file_that_cant_be_read_lets_the_mod_in(self):
        files = {'bdat/common/a.json': '{"patch": true, "rows": [], "x": "cant-tell"}'}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True}),
                         (0, False, "romfs/bdat/common/: the game's copy can't be read"))
        self.assertTrue(any('couldn\'t be looked at' in x and 'the mod is let in' in x for x in self.out), self.out)

    def test_a_mod_without_files_is_not_looked_at(self):
        self.assertEqual(self.judge({}, {'id': 'm', 'all_or_nothing': True}, mounted=False), (0, False, ''))
        self.assertFalse(any('is all or nothing' in x for x in self.out), self.out)

    def test_a_verdict_is_kept_while_the_files_stay_the_same(self):
        files = {'bdat/common/a.json': {'patch': True, 'rows': []}}
        name = self.mod(files, {'id': 'm', 'all_or_nothing': True})
        self.run_check('whole', name, name)
        self.assertEqual(len(self.tables()), 1, 'the second look keeps the first answer')
        (self.mods / name / 'romfs/bdat/common/b.json').write_text('{"patch": true, "rows": []}')
        self.run_check('whole', name)
        self.assertEqual(self.tables(), ['table bdat/common.bdat 0 2'])

    def test_a_name_without_its_number_yet_is_not_told(self):
        """a declared name with no number (here: no hand-out at all, as for a mod turned on while the game runs, or a
        row named without an id before the first table open): the merge's refusal may be for that alone"""
        files = {'bdat/common/SHP_Prices.json': '{"patch": true, "rows": [{"$id": "doesnt-fit"}]}'}
        manifest = {'id': 'm', 'all_or_nothing': True, 'rows': [{'table': 'SHP_Prices', 'name': 'stall'}]}
        v, later, why = self.judge(files, manifest)
        self.assertEqual((v, later, why), (0, False, "romfs/bdat/common/: a name of the mod's has no number yet"))
        self.assertTrue(any('the mod is let in' in x for x in self.out), self.out)

    def test_a_change_the_merge_leaves_out_refuses_the_mod(self):
        files = {'bdat/common/SHP_Prices.json': '{"patch": true, "rows": [{"$id": "doesnt-fit"}]}'}
        v, _, why = self.judge(files, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual((v, why), (2, 'romfs/bdat/common/: its row "x" is not in the game\'s table'))

    # ---- placement records

    def test_records_that_fit(self):
        files = {'gimmick/1501/arrangement_locationdata/a.json': {'records': [{'label': 'FLD_ZONE01_02', 'x': 1.5}]}}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True})[0], 0, self.out)

    def test_records_of_a_label_the_game_lacks(self):
        files = {'gimmick/1501/arrangement_locationdata/a.json': {'records': [{'label': 'FLD_ZONE01_09', 'x': 1.5}]}}
        v, _, why = self.judge(files, {'id': 'm', 'all_or_nothing': True})
        self.assertEqual(v, 2, self.out)
        self.assertTrue(why.startswith('romfs/gimmick/1501/arrangement_locationdata/'), why)

    def test_records_of_a_zone_the_game_lacks_have_nothing_to_miss(self):
        files = {'gimmick/9999/arrangement_locationdata/a.json': {'records': [{'label': 'NEW', 'x': 1.5}]}}
        self.assertEqual(self.judge(files, {'id': 'm', 'all_or_nothing': True})[0], 0)

    # ---- the start notice and --check-mods

    def test_the_notice_once_per_build_and_set(self):
        bad = self.mod({'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}, {'id': 'a', 'all_or_nothing': True})
        good = self.mod({}, {'id': 'b', 'all_or_nothing': True})
        (self.mods / 'romfs-enabled.txt').write_text('%s\n%s\n' % (good, bad))
        self.run_check('notice')
        self.assertIn('before -1', self.out, 'not before the title screen')
        self.assertIn('notice 1 %s' % bad, self.out)
        self.run_check('notice')
        self.assertIn('notice 0 -', self.out, 'once')
        old = self.mod({}, {'id': 'c', 'game_versions': ['1.0.1']})
        (self.mods / 'romfs-enabled.txt').write_text('%s\n%s\n%s\n' % (good, bad, old))
        self.run_check('notice')
        self.assertIn('notice 2 %s' % bad, self.out, 'another set: again')
        (self.mods / 'romfs-enabled.txt').write_text('%s\n' % good)
        self.run_check('notice')
        self.assertIn('notice 0 -', self.out, 'none')
        (self.mods / 'romfs-enabled.txt').write_text('%s\n%s\n' % (good, bad))
        self.run_check('notice')
        self.assertIn('notice 1 %s' % bad, self.out, 'the same set again after one that fits: told again')

    def test_check_mods(self):
        self.mod({'chr/thing.bin.xpatch': file_patch.make(GAME_FILE, b'y')}, {'id': 'a', 'all_or_nothing': True})
        self.mod({}, {'id': 'b'})   # neither: not listed
        self.mod({'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}, {'id': 'c', 'all_or_nothing': True})
        self.mod({}, {'id': 'd', 'game_versions': ['1.0.1']})
        self.mod({'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}, {'id': 'e', 'all_or_nothing': True})
        (self.mods / 'romfs-enabled.txt').write_text('m0\nm1\nm2\nm3\n')   # m4 is off: not checked
        self.run_check('check-all')
        self.assertIn('builtins installed', self.out)
        self.assertIn('ok: m0', self.out)
        self.assertFalse(any('m1' in x for x in self.out if not x.startswith('log ')), self.out)
        self.assertTrue(any(x.startswith('not applied: m2: all or nothing, and not all of it fits this game, so none '
                                         'of it is used: romfs/chr/thing.bin.xpatch: ') for x in self.out), self.out)
        self.assertIn('not applied: m3: made for game version 1.0.1; this game is 2.0.0', self.out)
        self.assertFalse(any('m4' in x for x in self.out if not x.startswith('log ')), self.out)
        self.assertIn("check-mods: 3 mods checked on game version 2.0.0, 2 not applied, 0 can't tell (mods that are off "
                      "are not checked)", self.out)
        self.assertEqual(self.out[-1], 'exit 1')

    def test_check_mods_cant_tell(self):
        self.mod({'bdat/common/SHP_Prices.json': '{"patch": true, "rows": [{"$id": "doesnt-fit"}]}'},
                 {'id': 'a', 'all_or_nothing': True, 'rows': [{'table': 'SHP_Prices', 'name': 'stall'}]})
        (self.mods / 'romfs-enabled.txt').write_text('m0\n')
        self.run_check('check-all')
        self.assertIn("can't tell: m0: romfs/bdat/common/: a name of the mod's has no number yet", self.out)
        self.assertEqual(self.out[-1], 'exit 2')

    def test_check_mods_all_fit(self):
        self.mod({'chr/thing.bin.xpatch': file_patch.make(GAME_FILE, b'y')}, {'id': 'a', 'all_or_nothing': True})
        (self.mods / 'romfs-enabled.txt').write_text('m0\n')
        self.run_check('check-all')
        self.assertEqual(self.out[-1], 'exit 0')


if __name__ == '__main__':
    unittest.main()
