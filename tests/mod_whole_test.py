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
        cls.exe = b / ('mod_whole_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall',
                        '-DFILE_PATCH_NO_SERVE', '-DXCX_MOD_PAGES_TESTING', '-I%s' % rt, '-I%s' % (rt / 'platform'),
                        str(ROOT / 'tests/mod_whole_check.c'),
                        *(str(rt / f) for f in ('mod_whole.c', 'mod_state.c', 'mod_ids.c', 'bdat_merge.c', 'gimk_merge.c', 'mod_in_play.c',
                                                'file_patch.c', 'mod_data_pages.c', 'mod_page.c', 'mod_settings.c',
                                                'platform/common.c', 'platform/%s.c' % plat)),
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
        """files: paths in romfs/, or in the mod's folder for those starting with 'variants/'"""
        d = self.mods / ('m%d' % len([p for p in self.mods.iterdir() if p.is_dir()]))
        d.mkdir()
        if manifest is not None:
            (d / 'mod.json').write_text(manifest if isinstance(manifest, str) else json.dumps(manifest))
        for rel, data in files.items():
            p = d / rel if rel.startswith('variants/') else d / 'romfs' / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data if isinstance(data, bytes) else (data if isinstance(data, str) else json.dumps(data)).encode())
        return d.name

    def run_check(self, *args, mounted=True, **more):
        env = dict(os.environ, XCX_MOD_DIR=str(self.mods), **more)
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

    # ---- capabilities (what a "requires" of them does: tests/mod_state_test.py)

    def test_check_mods_registers_the_creator_capabilities_as_the_build_has_them(self):
        """on in a build with the character creator's hooks, off in one without (docs/character-creator.md,
        docs/character-creator-beards.md)"""
        for name in ('creator-hairstyles', 'creator-facial-hair'):
            self.assertIn('log mods: capability %s on' % name, self.run_check('check-all'))
            self.assertIn('log mods: capability %s off' % name,
                          self.run_check('check-all', XCX_TEST_NO_CREATOR_HOOKS='1'))

    def test_check_mods_registers_the_pages_of_mods_as_the_build_has_them(self):
        """on in a build with the menu's hooks, off in one without (docs/mod-screens.md)"""
        self.assertIn('log mods: capability mod-screens on', self.run_check('check-all'))
        self.assertIn('log mods: capability mod-screens off', self.run_check('check-all', XCX_TEST_NO_MENU_HOOKS='1'))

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

    # ---- variants (docs/mod-settings.md, "Variants")

    PAGE = {'version': 2, 'id': 'options', 'title': 'Options', 'fields': [
        {'id': 'timer', 'type': 'enum', 'default': 'de', 'label': 'Timer', 'applies': 'next-start',
         'options': [{'id': 'de', 'label': 'DE'}, {'id': 'wiiu', 'label': 'Wii U'}]},
        {'id': 'scene', 'type': 'bool', 'default': False, 'label': 'Scene', 'applies': 'next-start'},
        {'id': 'live', 'type': 'bool', 'default': True, 'label': 'Live'},
        {'id': 'level', 'type': 'integer', 'min': 0, 'max': 3, 'default': 1, 'label': 'Level', 'applies': 'next-start'}]}

    def variant_mod(self, variants, whole=True, extra=None):
        return {'id': 'm', 'all_or_nothing': whole, 'settings': self.PAGE, 'variants': variants, **(extra or {})}

    def test_every_variant_is_looked_at_picked_or_not(self):
        """timer is "de", so the wiiu variant is not picked: its file that doesn't fit still refuses the mod"""
        files = {'bdat/common/a.json': {'patch': True, 'rows': []},
                 'variants/wiiu/bdat/common/a.json': '{"patch": true, "rows": [{"$id": "doesnt-fit"}]}'}
        v, _, why = self.judge(files, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/wiiu'}]))
        self.assertEqual((v, why), (2, 'romfs/bdat/common/: its row "x" is not in the game\'s table (with variant '
                                       'variants/wiiu)'))

    def test_each_variant_over_romfs(self):
        """each variant is merged with romfs/'s tables it has no copy of, and its own in place of romfs/'s"""
        files = {'bdat/common/a.json': {'patch': True, 'rows': []}, 'bdat/common/b.json': {'patch': True, 'rows': []},
                 'chr/thing.bin.xpatch': file_patch.make(GAME_FILE, GAME_FILE + b'more'),
                 'variants/wiiu/bdat/common/a.json': {'patch': True, 'rows': []},
                 'variants/scene/bdat/us/x/m.json': {'patch': True, 'rows': []}}
        v, _, why = self.judge(files, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/wiiu'},
                                                        {'when': 'scene=true', 'romfs': 'variants/scene'}]))
        self.assertEqual((v, why), (0, ''), self.out)
        self.assertEqual(sorted(self.tables()), ['table bdat/common.bdat 0 2', 'table bdat/common.bdat 0 2',
                                                 'table bdat/us/x.bdat 0 1'],
                         'romfs/ alone, then each variant over it: only the tables a variant has a file of')
        self.assertTrue(any('every file fits (5 files' in x for x in self.out), self.out)

    def test_a_file_of_romfs_is_told_once_whatever_the_variants(self):
        files = {'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x'), 'variants/a/chr/other.bin': b'a',
                 'variants/b/chr/other.bin': b'b'}
        v, _, why = self.judge(files, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/a'},
                                                        {'when': 'scene=true', 'romfs': 'variants/b'}]))
        self.assertEqual(v, 2)
        self.assertTrue(why.startswith('romfs/chr/thing.bin.xpatch: made from another copy'), why)
        self.assertNotIn('more file', why)
        self.assertNotIn('with variant', why)

    TOGETHER = {'id': 'm', 'all_or_nothing': True, 'settings': {'version': 2, 'id': 'options', 'title': 'Options', 'fields': [
        {'id': 'a', 'type': 'bool', 'default': True, 'label': 'A', 'applies': 'next-start'},
        {'id': 'b', 'type': 'bool', 'default': True, 'label': 'B', 'applies': 'next-start'},
        {'id': 'c', 'type': 'bool', 'default': True, 'label': 'C', 'applies': 'next-start'}]}}

    def test_the_variants_picked_together_are_looked_at_together(self):
        """each fits over romfs/ alone; picked at once their tables clash, so the mod is refused, naming both"""
        files = {'variants/a/bdat/common/a.json': '{"patch": true, "rows": [{"Id": "clash"}]}',
                 'variants/b/bdat/common/b.json': '{"patch": true, "rows": [{"Id": "clash"}]}',
                 'variants/c/chr/c.bin': b'c'}
        variants = [{'when': 'a=true', 'romfs': 'variants/a'}, {'when': 'b=true', 'romfs': 'variants/b'},
                    {'when': 'c=true', 'romfs': 'variants/c'}]
        v, _, why = self.judge(files, dict(self.TOGETHER, variants=variants))
        self.assertEqual((v, why), (2, 'romfs/bdat/common/: two of its tables add the same row (with variants '
                                       'variants/a and variants/b and variants/c)'))
        variants[1]['when'] = 'b=false'   # not picked now: each alone fits
        v, _, why = self.judge(files, dict(self.TOGETHER, variants=variants))
        self.assertEqual((v, why), (0, ''), self.out)

    def test_a_variant_patch_that_doesnt_fit(self):
        files = {'chr/thing.bin.xpatch': file_patch.make(GAME_FILE, GAME_FILE + b'more'),
                 'variants/wiiu/chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}
        v, _, why = self.judge(files, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/wiiu'}]))
        self.assertEqual(v, 2)
        self.assertTrue(why.startswith('romfs/chr/thing.bin.xpatch: made from another copy') and
                        why.endswith('(with variant variants/wiiu)'), why)

    def test_a_bad_variant_folder_refuses_the_mod(self):
        """for every mod, all or nothing or not, and without looking at the files"""
        for whole in (True, False):
            v, _, why = self.judge({}, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/gone'}], whole),
                                   mode='versions')
            self.assertEqual((v, why), (3, 'variant variants/gone: the mod has no such folder'), whole)

    def test_a_when_the_page_cant_answer_refuses_the_mod(self):
        cases = {
            'timer=pc': 'variant variants/v: when "timer=pc": field timer has no option pc',
            'gone=x': 'variant variants/v: when "gone=x": its settings page has no field gone',
            'live=true': 'variant variants/v: when "live=true": field live applies live; a variant is read at the start, '
                         'so its field says "applies": "next-start"',
            'scene=yes': 'variant variants/v: when "scene=yes": bool field scene takes =true or =false',
            'level=high': 'variant variants/v: when "level=high": integer field level can\'t pick a variant (a bool or an '
                       'enum can)',
        }
        for when, want in cases.items():
            v, _, why = self.judge({'variants/v/chr/x.bin': b'x'},
                                   self.variant_mod([{'when': when, 'romfs': 'variants/v'}], False), mode='versions')
            self.assertEqual((v, why), (3, want), when)
        v, _, why = self.judge({'variants/v/chr/x.bin': b'x'},
                               {'id': 'm', 'variants': [{'when': 'timer=wiiu', 'romfs': 'variants/v'}]}, mode='versions')
        self.assertEqual((v, why), (3, 'variant variants/v: when "timer=wiiu": its mod.json has no settings page'))

    def test_variants_this_build_cant_read_refuse_the_mod(self):
        cases = [
            ('"variants/v"', "its mod.json's variants: it is not a list"),
            ('[{"when": "timer", "romfs": "variants/v"}]', 'variant 1\'s when "timer" is not "<field>=<option>"'),
            ('[{"when": "timer=wiiu", "romfs": "../other"}]', 'variant 1\'s romfs "../other" is not a folder '
             'variants/<name> (lower case, at most 4 parts)'),
            ('[{"when": "timer=wiiu", "romfs": "romfs/v"}]', None),
            ('[{"when": "timer=wiiu", "romfs": "other/v"}]', None),   # installers keep variants/ alone (MOD_ROOT)
            ('[{"when": "timer=wiiu", "romfs": "variants"}]', None),
            ('[{"when": "timer=wiiu", "romfs": "variants/aux"}]', None),   # a Windows device name
            ('[{"when": "timer=wiiu", "romfs": "variants/com1.x"}]', None),
            ('[{"when": "timer=wiiu", "romfs": "Variants/V"}]', None),
            ('[{"when": "timer=wiiu", "romfs": "variants/v/"}]', None),
            ('[{"when": "timer=wiiu"}]', 'variant 1 needs both when and romfs'),
            ('[{"when": "timer=wiiu", "romfs": "variants/v", "files": 1}]',
             'variant 1 has "files", which is not when or romfs'),
            ('[%s]' % ', '.join(['{"when": "timer=wiiu", "romfs": "variants/v"}'] * 9), 'more than 8 variants'),
        ]
        for text, want in cases:
            manifest = '{"id": "m", "settings": %s, "variants": %s, "version": "1"}' % (json.dumps(self.PAGE), text)
            v, _, why = self.judge({'variants/v/chr/x.bin': b'x'}, manifest, mode='versions')
            self.assertEqual(v, 3, text)
            if want and not want.startswith('its'):
                want = "its mod.json's variants: " + want
            if want:
                self.assertEqual(why, want, text)
        eight = ', '.join('{"when": "timer=wiiu", "romfs": "variants/v%d"}' % i for i in range(8))
        manifest = '{"id": "m", "settings": %s, "variants": [%s]}' % (json.dumps(self.PAGE), eight)
        files = {'variants/v%d/chr/x%d.bin' % (i, i): b'x' for i in range(8)}
        self.assertEqual(self.judge(files, manifest, mode='versions'), (0, False, ''), 'eight variants are taken')
        ok = '[{"when": "timer=wiiu", "romfs": "variants/v", "x-note": "harder"}]'
        manifest = '{"id": "m", "settings": %s, "variants": %s}' % (json.dumps(self.PAGE), ok)
        self.assertEqual(self.judge({'variants/v/chr/x.bin': b'x'}, manifest, mode='versions'), (0, False, ''),
                         'x- keys are the author\'s own')

    def test_the_setting_values_a_table_merge_gets(self):
        """runtime/mod_state.c, mod_state_setting_values: the next-start fields as they started, each with every value it
        can hold; a live field gives none (docs/mod-settings.md, "Table values from a setting")"""
        page = json.loads(json.dumps(self.PAGE))
        page['fields'][3].update({'default': 3, 'min': -2, 'max': 9})
        name = self.mod({}, {'id': 'm', 'settings': page})
        got = [x for x in self.run_check('settings', name) if x.startswith('setting')]
        self.assertEqual(got, ['setting timer 0 0 1', 'setting timer=de 1 0 1', 'setting timer=wiiu 0 0 1',
                               'setting scene 0 0 1', 'setting scene=true 0 0 1', 'setting scene=false 1 0 1',
                               'setting level 3 -2 9', 'settings 7'])
        name = self.mod({}, {'id': 'm'})
        self.assertEqual(self.run_check('settings', name)[-1], 'settings 0', 'no page')
        page['fields'][0]['type'] = 'colour'   # a page version 2 refuses
        name = self.mod({}, {'id': 'm', 'settings': page})
        self.assertEqual(self.run_check('settings', name)[-1], 'settings 0', 'a refused page')
        v, _, why = self.judge({'variants/v/chr/x.bin': b'x'},
                               dict(self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/v'}], False),
                                    settings=page), mode='versions')
        self.assertEqual(v, 3)
        self.assertTrue(why.startswith('variant variants/v: when "timer=wiiu": its settings page is refused ('), why)

    def test_check_mods_lists_a_mod_with_variants(self):
        self.mod({'variants/v/chr/x.bin': b'x'}, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/v'}], False))
        self.mod({}, self.variant_mod([{'when': 'timer=wiiu', 'romfs': 'variants/gone'}], False))
        (self.mods / 'romfs-enabled.txt').write_text('m0\nm1\n')
        self.run_check('check-all')
        self.assertIn('ok: m0', self.out)
        self.assertIn('not applied: m1: a variant can\'t be used, so none of it is used: variant variants/gone: the mod '
                      'has no such folder', self.out)
        self.assertEqual(self.out[-1], 'exit 1')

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

    def test_a_mod_without_its_library(self):
        folder = self.mods / 'made'
        folder.mkdir(parents=True)
        (folder / 'mod.json').write_text('{"id": "made", "script": "main.wasm"}')
        (self.mods / 'romfs-enabled.txt').write_text('made\n')
        self.run_check('notice')
        self.assertIn('waits', self.out)
        self.assertIn('notice 1 made', self.out, 'told once it failed, however late')
        self.run_check('check-all')
        self.assertIn('not applied: made: its code is broken', self.out)
        self.assertEqual(self.out[-1], 'exit 1')
        self.run_check('check-all', 'unmade')
        self.assertIn("can't tell: made: its code is broken", self.out, 'never ok while nobody made it')
        self.assertEqual(self.out[-1], 'exit 2')

    def test_a_mod_without_its_library_that_does_not_fit(self):
        self.mod({'chr/thing.bin.xpatch': file_patch.make(OTHER_COPY, b'x')}, {'id': 'a', 'script': 'main.wasm', 'all_or_nothing': True})
        (self.mods / 'm0').rename(self.mods / 'made')   # the one whose library the check program answers for
        (self.mods / 'romfs-enabled.txt').write_text('made\n')
        self.run_check('check-all', 'unmade')
        self.assertTrue(any(x.startswith('not applied: made: all or nothing, and not all of it fits this game') for x in self.out), self.out)
        self.assertFalse(any(x.startswith("can't tell: made") for x in self.out), 'one verdict')
        self.assertEqual(self.out[-1], 'exit 1')

    def test_check_mods_all_fit(self):
        self.mod({'chr/thing.bin.xpatch': file_patch.make(GAME_FILE, b'y')}, {'id': 'a', 'all_or_nothing': True})
        (self.mods / 'romfs-enabled.txt').write_text('m0\n')
        self.run_check('check-all')
        self.assertEqual(self.out[-1], 'exit 0')


if __name__ == '__main__':
    unittest.main()
