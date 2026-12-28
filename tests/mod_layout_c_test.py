"""The game reads the layout of a player's archive (runtime/mod_layout.c) as Setup does (installer/mod_layout.py): every
archive tests/mods_archive_test.py plans, and thousands made up from the parts such archives have, are planned by both
and must come out the same. The three differences that are meant are in same().

    python tests/mod_layout_c_test.py        (XCX_LAYOUT_ARCHIVES=100000 for more made-up archives than 4000)
"""
import os
import random
import subprocess
import sys
import unittest
import unittest.mock
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'installer'), str(ROOT / 'tests')]
import mods_archive_test  # noqa: E402
from coop_addon_test import clang  # noqa: E402
from mods_archive_test import mod_layout  # noqa: E402

ERRORS = ['', 'archive.empty', 'mods.zip_no_romfs', 'inner', 'layout.several', 'mods.zip_other_game', 'mods.zip_duplicate', 'clash']
HOW = ['romfs', 'loader', 'matched', 'data']
DIR, SKIP, EXEFS, DOC, OUTSIDE, IN_ROOT, GAME, TABLE, PLACEMENT, PIECE, PATCH, PAINT, CHART, NEW = range(14)


class LayoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                raise AssertionError('no clang (XCX_CLANG)')
            raise unittest.SkipTest('no clang')
        work = ROOT / 'build' / 'test' / 'mod_layout_c'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('mod_layout_c.exe' if os.name == 'nt' else 'mod_layout_c')
        r = subprocess.run([cc, '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-o', str(exe),
                            str(ROOT / 'tests' / 'mod_layout_c_check.c'), str(ROOT / 'runtime' / 'mod_layout.c')],
                           capture_output=True, text=True)
        if r.returncode:
            raise AssertionError(r.stdout + r.stderr)
        cls.p = subprocess.Popen([str(exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    @classmethod
    def tearDownClass(cls):
        cls.p.stdin.close()
        cls.p.wait(10)
        cls.p.stdout.close()

    def plan_c(self, members, game, top=None):
        """The C plan as {'error', 'detail', 'choices', 'how', 'matched', 'look', 'top', 'what': {i: kind}, 'pick': {i: target}}."""
        ask = ['any' if top is None else f'top {top}', *(f'{"d" if m.type == "dir" else "f"} {m.name}' for m in members), '', '']
        self.p.stdin.write('\n'.join(ask).encode())
        self.p.stdin.flush()
        out = {'choices': [], 'what': {}, 'pick': {}}
        while True:
            line = self.p.stdout.readline().decode()
            self.assertTrue(line, 'the check ended')
            line = line[:-1]
            if not line:
                return out
            key, _, rest = line.partition(' ')
            if key == '?':
                yes = game.in_archive(rest[2:]) if rest[0] == '1' else rest[2:] in game
                self.p.stdin.write(b'1\n' if yes else b'0\n')
                self.p.stdin.flush()
            elif key == 'error':
                n, _, out['detail'] = rest.partition(' ')
                out['error'] = ERRORS[int(n)]
            elif key == 'choice':
                out['choices'].append(rest)
            elif key in ('what', 'pick'):
                n, _, value = rest.partition(' ')
                out[key][int(n)] = int(value) if key == 'what' else value
            else:
                out[key] = rest if key == 'top' else int(rest)

    def same(self, members, game, top=None):
        """Both plans of one archive agree; returns what they said."""
        got = self.plan_c(members, game, top)
        names = [m.name for m in members]
        try:
            p = mod_layout.plan(members, game, top)
        except mod_layout.LayoutError as e:
            if e.id == 'mods.zip_script':   # the third difference: only Setup refuses a script mod. The rest is still the same
                with unittest.mock.patch.object(mod_layout, 'refuse_script_mod', lambda *a, **k: None):
                    self.same(members, game, top)
                return e.id
            files = [m.name for m in members if m.type == 'file']
            if got['error'] in ('mods.zip_no_romfs', 'inner') and top is None and files:
                # nothing is placed by its folders or its files: Setup's error, if another, is about its guess
                if e.id != 'mods.zip_no_romfs':
                    self.assertFalse(mod_layout.from_romfs(files) or mod_layout.from_data(files) or mod_layout.top_scores(files, game), names)
                return 'inner' if got['error'] == 'inner' else e.id if e.id == 'mods.zip_no_romfs' else 'guessed'
            self.assertEqual(got['error'], e.id, names)
            self.assertEqual(got['choices'], e.params.get('tops', []), names)
            if e.id == 'mods.zip_other_game':
                self.assertEqual(got['detail'], e.params['title'])
            return e.id
        if p.how == 'guessed':   # the first difference: the game knows its files, so it does not guess
            self.assertIn(got['error'], ('mods.zip_no_romfs', 'inner'), names)
            return 'guessed'
        targets = [f'romfs/{g}'.lower() for g in p.files.values()] + [g.lower() for g in p.root_files.values()]
        clash = any(t.startswith(o + '/') for t in targets for o in targets) if len(targets) < 100 else False
        if clash:   # the second: a file where another needs a folder is found before anything is written
            self.assertEqual(got['error'], 'clash', names)
            return 'clash'
        self.assertEqual(got['error'], '', (names, got))
        self.assertEqual((HOW[got['how']], got['matched'], got['top']), (p.how, p.matched, p.top), names)
        self.assertEqual({names[i]: t for i, t in got['pick'].items()},
                         {**{n: f'romfs/{g}' for n, g in p.files.items()}, **p.root_files}, names)
        kinds = {}
        for i, what in got['what'].items():
            kinds.setdefault(what, []).append(names[i])
        self.assertEqual(sorted(kinds.get(IN_ROOT, [])), sorted(p.root_files), names)
        left = [(n, why) for k, why in ((EXEFS, 'exefs'), (DOC, 'doc'), (OUTSIDE, 'outside')) for n in kinds.get(k, [])]
        self.assertEqual(sorted(left), sorted(p.left_out), names)
        # (Setup's lines may name one file twice: a patch among the map's pieces, which the game takes as a piece)
        patches = [g for g in p.file_patches if g not in p.map_pieces]
        for kind, theirs in ((TABLE, p.tables), (PLACEMENT, p.placements), (PIECE, p.map_pieces), (PATCH, patches),
                             (PAINT, p.paint_files), (CHART, p.chart_files), (NEW, p.new_files)):
            self.assertEqual(sorted(p.files[n] for n in kinds.get(kind, [])), sorted(theirs), (kind, names))
        self.assertEqual(bool(got['look']), mod_layout.needs_confirm(p), names)
        return p.how

    def test_every_archive_of_setups_test(self):
        asked, plan = [], mod_layout.plan

        def note(members, game=None, top=None, scripted=None):
            asked.append((list(members), game, top))
            return plan(members, game, top, scripted)
        mod_layout.plan = note
        try:
            names = [t for t in ('PlanTest', 'ManualTest', 'PartsTest') if hasattr(mods_archive_test, t)]
            suite = unittest.TestSuite(unittest.defaultTestLoader.loadTestsFromTestCase(getattr(mods_archive_test, t)) for t in names)
            with open(os.devnull, 'w') as null:
                result = unittest.TextTestRunner(stream=null).run(suite)
        finally:
            mod_layout.plan = plan
        self.assertTrue(result.wasSuccessful(), result.failures + result.errors)
        # without the game's files Setup guesses; an entry the reader refuses never comes here
        known = [a for a in asked if a[1] and all(m.safe and m.type in ('file', 'dir') and not m.encrypted for m in a[0])]
        said = {}
        for members, game, top in known:
            how = self.same(members, game, top)
            said[how] = said.get(how, 0) + 1
        print(f'{len(known)} of {len(asked)} archives of mods_archive_test.py: {said}')
        self.assertGreaterEqual(len(known), 35)

    PARTS = ['bdat', 'Bdat', 'common', 'us', 'romfs', 'RomFS', 'mod', 'exefs', 'My Mod', 'my mod', 'Мод', 'мод', 'lite', 'chr', 'np', 'zone', 'zone0001',
             'chart', 'gimmick', '1501', 'arrangement_itempopdata', 'map', 'ma9990.pieces', 'cheats', 'Cheats', 'pictures', 'atmosphere', 'contents',
             '0100453019AA8000', '0100000000010000', 'text', 'script', 'jp', 'movie']
    LEAVES = ['common.bdat', 'COMMON.bdat', 'common_ms.bdat', 'a.wimdo', 'new.wimdo', 'T.json', 'mod.json', 'Mod.JSON', 'readme.txt', 'README.md',
              'readme.ZH-hans.md', 'README.example.md', 'preview.png', 'chart.json', 'arrangement_itempopdata.gimk', 'arrangement_itempopdata.gimk.xpatch',
              'tev.sb.xpatch', 'common.bdat.xpatch', 'op.usm.xpatch', 'op.usm', 'pieces.txt', 'inner.zip', 'LICENSE', '.txt', 'main.npdm', 'romfs', 'exefs',
              'mod', 'bdat', 'main.lua', 'mod.ini', 'Ж.bin', 'ж.bin', 'Ü.bin', 'ü.bin', '.json']
    WHOLE = ['bdat/common.bdat', 'bdat/us/common_ms.bdat', 'chr/np/a.wimdo', 'bdat/common/T.json', 'gimmick/1501/arrangement_itempopdata/a.json',
             'gimmick/1501/arrangement_itempopdata.gimk.xpatch', 'map/ma9990.pieces/pieces.txt', 'zone/zone0001/a.json', 'zone/chart.json',
             'zone/chart/a.json', 'script/jp/tev.sb.xpatch', 'movie/op.usm', 'movie/op.usm.xpatch', 'cheats/a.txt', 'mod.json', 'README.md']

    def test_made_up_archives(self):
        rng = random.Random(10)
        game = mods_archive_test.game('bdat/common.bdat', 'bdat/us/common_ms.bdat', 'chr/np/a.wimdo', 'gimmick/1501/arrangement_itempopdata.gimk',
                                      'map/ma9990.wismhd', 'zone/zone0001.atr', 'script/jp/tev.sb')
        game.loose.add('movie/op.usm')
        said = {}
        for _ in range(int(os.environ.get('XCX_LAYOUT_ARCHIVES', '4000'))):
            tops = ['/'.join(rng.choice(self.PARTS) for _ in range(rng.choice((0, 1, 1, 2)))) for _ in range(rng.choice((1, 1, 1, 2, 3)))]
            names = []
            for _ in range(rng.choice((1, 2, 3, 5, 9))):
                kind = rng.random()
                if kind < 0.55:
                    rest = rng.choice(self.WHOLE)
                    if kind < 0.08:
                        rest = rest.upper()
                else:
                    rest = '/'.join([*(rng.choice(self.PARTS) for _ in range(rng.choice((0, 0, 1, 2)))), rng.choice(self.LEAVES)])
                top = rng.choice(tops)
                if rng.random() < 0.3:
                    top = (top + '/' if top else '') + 'romfs'
                name = (top + '/' if top else '') + rest
                if name not in names or rng.random() < 0.02:
                    names.append(name)
            members = mods_archive_test.members(*names, *(t + '/' for t in tops if t and rng.random() < 0.3))
            how = self.same(members, game)
            said[how] = said.get(how, 0) + 1
            if how == 'layout.several':   # and with the player's answer
                for top in self.plan_c(members, game)['choices']:
                    self.same(members, game, top)
        print(f'made up: {said}')
        self.assertLessEqual({'romfs', 'loader', 'matched', 'data', 'guessed', 'clash', 'mods.zip_script', *ERRORS[1:7]} - {'archive.empty', 'inner'}, set(said))

    def test_letters_that_differ_only_in_case(self):
        G = mods_archive_test.game('bdat/common.bdat')
        for a, b in (('Ж', 'ж'), ('Ё', 'ё'), ('Ü', 'ü'), ('Ž', 'ž'), ('Š', 'š'), ('Σ', 'σ'), ('Ґ', 'ґ'), ('Ÿ', 'ÿ')):
            got = self.plan_c(mods_archive_test.members(f'romfs/{a}.bin', f'romfs/{b}.bin'), G)
            self.assertEqual(got['error'], 'mods.zip_duplicate', a)
        got = self.plan_c(mods_archive_test.members('romfs/×.bin', 'romfs/÷.bin', 'romfs/и.bin', 'romfs/й.bin'), G)
        self.assertEqual(got['error'], '')

    def test_an_archive_in_an_archive(self):
        G = mods_archive_test.game('bdat/common.bdat')
        got = self.plan_c(mods_archive_test.members('mod/', 'mod/Mod v2.7z', 'mod/readme.txt'), G)
        self.assertEqual((got['error'], got['detail']), ('inner', 'mod/Mod v2.7z'))

    def test_many_files(self):
        import time
        files = [f'My Mod v2/chr/pc/pc{i:05d}/tex{j}.wismt' for i in range(20000) for j in range(5)]
        G = mods_archive_test.game()
        G.loose.update(f.split('/', 1)[1] for f in files[:50])
        start = time.perf_counter()
        got = self.plan_c(mods_archive_test.members(*files), G)
        print(f'100000 files, every question asked over the pipe: {time.perf_counter() - start:.1f} s')
        self.assertEqual((got['error'], got['top'], got['matched'], len(got['pick'])), ('', 'My Mod v2', 50, 100000))


    def test_many_placement_files(self):
        """100,000 placement records in 1,000 folders, and a patch of every other folder's file: the ones with records are unused."""
        made = [f'gimmick/{z}/arrangement_{k:03d}' for z in range(10) for k in range(200)]
        G = mods_archive_test.game(*(f'{m}.gimk' for m in made))
        files = [f'Mod/romfs/{m}/r{i:03d}.json' for m in made[::2] for i in range(100)]
        files += [f'Mod/romfs/{m}.gimk.xpatch' for m in made]
        got = self.plan_c(mods_archive_test.members(*files), G)
        self.assertEqual(got['error'], '')
        kinds = [got['what'][i] for i in range(len(files))]
        self.assertEqual(kinds[:-len(made)], [PLACEMENT] * 100000)
        self.assertEqual(kinds[-len(made):], [NEW, PATCH] * 1000)


if __name__ == '__main__':
    unittest.main()
