"""runtime/bdat_merge_serve.c with one mod's whole data table file (tests/bdat_merge_serve_check.c): the mod's own file is
served when it lacks nothing of the game's, else a merged one with that put back, once, and found again at the next start.
All tables here are made up (tests/bdat_merge_test.py).

    python tests/bdat_merge_serve_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
import bdat_merge_test as bm  # noqa: E402

KEY = 'bdat/common.bdat'


@unittest.skipUnless(bm.clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class Serve(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.built = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.built.name) / 'serve_check.exe'
        rt, inc = ROOT / 'runtime', Path(cls.built.name) / 'inc'
        inc.mkdir()
        # the check holds the game's file unpacked: the two functions of zstd are never used, only named
        (inc / 'zstd.h').write_text('#include <stddef.h>\nunsigned ZSTD_isError(size_t);\n'
                                    'size_t ZSTD_decompress(void *, size_t, const void *, size_t);\n')
        libs = ['-lwinmm', '-lbcrypt', '-lpdh', '-lpsapi', '-lshell32', '-lntdll', '-lws2_32'] if os.name == 'nt' else \
            ['-lpthread', '-lm', '-ldl']
        # sha256.c asks __builtin_cpu_supports("sha"), which Ubuntu 24.04's clang 18 doesn't know ("invalid cpu feature
        # string"); the release builds with its own newer clang. The check takes the C path there.
        stub = [] if os.name == 'nt' else ['-D__builtin_cpu_supports(feature)=0']
        # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through host.h)
        subprocess.run([bm.clang(), '-std=gnu11', '-O2', '-Wall', '-Werror', '-Wno-bitwise-instead-of-logical', *stub,
                        f'-I{inc}', f'-I{rt}',
                        str(ROOT / 'tests/bdat_merge_serve_check.c'),
                        *(str(rt / f) for f in ('bdat_merge.c', 'gimk_merge.c', 'sha256.c', 'platform/common.c',
                                                'platform/win32.c' if os.name == 'nt' else 'platform/linux.c')),
                        *libs, '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.built.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        (self.dir / 'profile').mkdir()
        self.game = bm.game()
        self.game[0].rows = [(0x1000 + r, r & 0xff, r % 999, r / 2, b'name%d' % (r % 3), r % 999) for r in range(80000)]
        # (more than a megabyte: a note is written from there on)
        self.put('game.bdat', self.game)

    def tearDown(self):
        self.tmp.cleanup()

    def put(self, name, tables):
        p = self.dir / name
        p.write_bytes(tables if isinstance(tables, bytes) else bm.write_file(tables))
        return p

    def ask(self, *args, game='game.bdat'):
        r = subprocess.run([str(self.exe), str(self.dir / 'profile'), str(self.dir / game) if game != '-' else '-', KEY,
                            *map(str, args)], capture_output=True, text=True, encoding='utf-8', timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def served(self, *args, **kw):
        lines = self.ask(*args, **kw)
        return Path(next(x for x in lines if x.startswith('served '))[7:]), lines

    def cache(self):
        d = self.dir / 'profile/bdat-merge'
        return sorted(p.name for p in d.iterdir()) if d.is_dir() else []

    def test_a_whole_file_that_lacks_nothing_is_served_as_it_is(self):
        m = bm.mod_of(self.game)
        bm.edit(m[0], 1, 1, 9)
        own = self.put('m.bdat', m)
        for _ in range(2):
            got, lines = self.served(f'm={own}')
            self.assertEqual(got, own)
            self.assertFalse([x for x in lines if x.startswith(('bdat merge', 'status'))], lines)
            self.assertEqual(self.cache(), ['bdat_common.bdat.quick'])   # only the note that says so
        bm.edit(m[1], 1, 1, 9)
        del m[1].rows[2]                                  # the file changes: looked at again
        self.put('m.bdat', m)
        self.assertNotEqual(self.served(f'm={own}')[0], own)

    def test_a_small_file_leaves_nothing_behind(self):
        self.put('game.bdat', bm.game())
        own = self.put('m.bdat', bm.mod_of(bm.game()))
        self.assertEqual(self.served(f'm={own}')[0], own)
        self.assertEqual(self.cache(), [])

    def test_what_a_lone_file_lacks_is_put_back(self):
        m = bm.mod_of(self.game)
        del m[0].rows[100:120]
        bm.edit(m[1], 0, 1, 7)
        own = self.put('m.bdat', m)
        got, lines = self.served(f'm={own}')
        self.assertNotEqual(got, own)
        out = bm.read_file(got.read_bytes())
        self.assertEqual((bm.keys(out[0]), out[1].rows[0][1]), (bm.keys(self.game[0]), 7))
        self.assertTrue(any("kept: m: table A0000001: its whole table lacks 20 of the game's 80000 rows" in x for x in lines), lines)
        self.assertEqual([x for x in lines if x.startswith('status')],
                         [f"status 0 {KEY}: m's tables put in, the game's own kept where the mod's are older or lack something (no other mod changes this file)"])
        again, lines = self.served(f'm={own}')
        self.assertEqual(again, got)
        self.assertTrue(any('inputs unchanged' in x for x in lines), lines)
        self.put('m.bdat', bm.mod_of(self.game))          # the mod's next version lacks nothing: the merge goes
        self.assertEqual(self.served(f'm={own}')[0], own)
        self.assertEqual(self.cache(), ['bdat_common.bdat.quick'])

    def test_a_declared_row_of_a_lone_file_goes_beside_the_games(self):
        g = [bm.Table(0xA0000009, [(0x88888888, 2), (0x99999999, 1)], [(100 + r, r) for r in range(12)], base=1)]
        self.put('game.bdat', g)                          # no keys: a row is its number, and the game has a row 11 now
        m = bm.mod_of(g)
        m[0].rows[10] = (777, 7)
        own = self.put('m.bdat', m)
        self.assertEqual(self.served(f'm={own}')[0], own)       # (a change of the game's row 11)
        got, lines = self.served(f'm={own}', '--id=A0000009:11')
        self.assertNotEqual(got, own)
        self.assertEqual(bm.read_file(got.read_bytes())[0].rows, g[0].rows + [(777, 7)])
        self.assertTrue(any("kept: m: table A0000009: its whole table lacks 1 of the game's 12 rows" in x for x in lines), lines)

    def test_a_lone_file_doesnt_wait_for_another_merge(self):
        m = bm.mod_of(self.game)
        bm.edit(m[0], 1, 1, 9)
        own = self.put('m.bdat', m)
        got, lines = self.served(f'm={own}', '--held')    # compared
        self.assertEqual((got, 'held 1' in lines), (own, True), lines)
        self.assertEqual(self.cache(), [])                # what a merge may be writing beside is left alone
        self.served(f'm={own}')
        self.assertEqual(self.cache(), ['bdat_common.bdat.quick'])
        got, lines = self.served(f'm={own}', '--held')    # found by its note
        self.assertEqual((got, 'held 1' in lines), (own, True), lines)
        del m[0].rows[100:120]
        self.put('m.bdat', m)
        merged = self.served(f'm={own}')[0]
        self.assertNotEqual(merged, own)
        got, lines = self.served(f'm={own}', '--held')    # a merge made before
        self.assertEqual((got, 'held 1' in lines), (merged, True), lines)

    def test_a_lone_file_beside_merges_of_the_same_file(self):
        a, b = bm.mod_of(self.game), bm.mod_of(self.game)
        bm.edit(a[0], 1, 1, 9)
        bm.edit(b[0], 2, 1, 9)
        own, other = self.put('a.bdat', a), self.put('b.bdat', b)
        lines = self.ask('--beside', '--times=30', f'a={own}', f'b={other}')
        self.assertEqual({x for x in lines if x.startswith('served ')}, {f'served {own}'})
        made, of = next(x for x in lines if x.startswith('ahead ')).split()[1::2]
        self.assertEqual(made, of, lines)

    def test_a_lone_files_merge_stays_beside_merges_made_ahead(self):
        a, b = bm.mod_of(self.game), bm.mod_of(self.game)
        del a[0].rows[100:120]                            # merged, so what is served is a file of the cache folder
        bm.edit(b[0], 2, 1, 9)
        own, other = self.put('a.bdat', a), self.put('b.bdat', b)
        merged = self.served(f'a={own}')[0]
        self.assertNotEqual(merged, own)
        lines = self.ask('--beside', '--times=30', f'a={own}', f'b={other}')
        self.assertEqual({Path(x[7:]) for x in lines if x.startswith('served ')}, {merged})
        self.assertFalse([x for x in lines if x.startswith('gone ')], lines)
        made, of = next(x for x in lines if x.startswith('ahead ')).split()[1::2]
        self.assertEqual(made, of, lines)
        self.assertTrue(merged.exists())                  # a merge made ahead deletes others, not what this run serves

    def test_what_cant_be_put_back_is_said_for_a_lone_mod_too(self):
        m = bm.mod_of(self.game)
        del m[1].rows[2]
        m[1].base += 1
        own = self.put('m.bdat', m)
        lines = self.ask(f'm={own}')
        self.assertTrue(any(x.startswith('status 1 ') and 'left out: m: table A0000002: its whole table is used without' in x
                            for x in lines), lines)
        self.assertEqual(self.ask('--check', f'm={own}'), ['check 1 '])   # no change of the mod's is left out

    def test_a_lone_file_with_an_older_versions_table_is_merged(self):
        was = bm.mod_of(self.game)                        # it lacks nothing: only a value is older
        bm.edit(was[1], 0, 1, 7)
        own = self.put('m.bdat', was)
        exe = Path(self.built.name) / 'merge_check.exe'
        subprocess.run([bm.clang(), '-O1', f'-I{ROOT / "runtime"}', str(ROOT / 'tests/bdat_merge_check.c'),
                        *(str(ROOT / 'runtime' / f) for f in ('bdat_merge.c', 'gimk_merge.c')), '-o', str(exe)], check=True)
        r = subprocess.run([str(exe), 'sums', f'101={own}', str(self.dir / 'game.bdat')], capture_output=True, text=True, check=True)
        table, _, total = r.stdout.strip().strip('{},').split(', ')
        self.assertEqual(self.served(f'm={own}')[0], own)       # its table is not on the list
        (self.dir / 'profile/bdat-merge/bdat_common.bdat.quick').unlink()      # (another list comes with another VERSION)
        got, lines = self.served(f'm={own}', f'--old={table[2:-1]}:{total[2:-3]}')
        self.assertNotEqual(got, own)
        self.assertEqual(bm.read_file(got.read_bytes())[1].rows, self.game[1].rows)

    def test_the_status_line_says_only_what_was_done(self):
        m = bm.mod_of(self.game)
        bm.edit(m[1], 0, 1, 7)
        own = self.put('m.bdat', m)                       # a mod whose numbers moved is merged also when it lacks nothing
        lines = self.ask('--numbers', f'm={own}')
        self.assertEqual([x for x in lines if x.startswith('status')],
                         [f"status 0 {KEY}: m's tables put in (no other mod changes this file)"])

    def test_files_that_go_as_they_are(self):
        own = self.put('m.bdat', b'not a table file')
        self.assertEqual(self.served(f'm={own}')[0], own)
        good = self.put('g.bdat', bm.mod_of(self.game))
        got, lines = self.served(f'm={good}', game='-')   # a file the game doesn't have
        self.assertEqual(got, good)
        self.assertFalse([x for x in lines if x.startswith(('bdat merge', 'status'))], lines)

    def test_a_mod_whose_numbers_moved_is_merged_all_the_same(self):
        own = self.put('m.bdat', bm.mod_of(self.game))
        self.assertNotEqual(self.served(f'm={own}', '--numbers')[0], own)


if __name__ == '__main__':
    unittest.main()
