"""Whether the game has a file (runtime/rom_archive.c, rom_archive_has) as Setup answers it (installer/game_paths.py, GamePaths), on a
made-up archive index: names of every length, loose files in any case, and an index that can't be used.

    python tests/rom_archive_has_test.py
"""
import os
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]
from coop_addon_test import clang  # noqa: E402
from installer.game_paths import GamePaths, arh_hashes, xxh64  # noqa: E402

LOOSE = ['sts.arh', 'sts.ard', 'Movie/OP.usm', 'movie/ed.usm', 'zz.bin']


@unittest.skipUnless(clang(), 'clang is not installed')
class HasTest(unittest.TestCase):
    def test_against_setup(self):
        cc, rng = clang(), random.Random(1)
        env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            tmp = Path(tmp)
            (tmp / 'zstd.h').write_text('#include <stddef.h>\nsize_t ZSTD_decompress(void *, size_t, const void *, size_t);\nunsigned ZSTD_isError(size_t);\n')
            exe = tmp / 'has.exe'
            plat = 'win32' if os.name == 'nt' else 'linux'
            libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-lws2_32'] if os.name == 'nt' else ['-lpthread', '-ldl', '-lm']
            subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Werror', f'-I{tmp}', str(ROOT / 'tests' / 'rom_archive_has_check.c'), str(ROOT / 'runtime' / 'rom_archive.c'),
                            str(ROOT / 'runtime' / 'platform' / 'common.c'), str(ROOT / 'runtime' / 'platform' / f'{plat}.c'), *libs, '-o', str(exe)], check=True, env=env)
            inside = ['/'.join(''.join(rng.choice('abcxyz0189_.') for _ in range(rng.randint(1, 30))) for _ in range(rng.randint(1, 4))) for _ in range(3000)]
            rows = b''.join(struct.pack('<QII', xxh64(('/' + p).encode()), 16, 16) for p in inside)
            arh = struct.pack('<4sIII', b'arh2', len(inside), 16, 0) + rows
            (tmp / 'names.txt').write_text('\n'.join(LOOSE) + '\n')

            def ask(data, questions):
                (tmp / 'sts.arh').write_bytes(data)
                r = subprocess.run([str(exe), str(tmp), str(tmp / 'names.txt')], input=''.join(f'{a} {p}\n' for a, p in questions), capture_output=True,
                                   text=True, env=env, check=True)
                return r.stdout.split()
            setup = GamePaths([p for p in LOOSE if not p.startswith('sts')], arh_hashes(arh))
            paths = [*inside, *(p[:-1] for p in inside), *(p + 'x' for p in inside), *(p.lower() for p in LOOSE), 'movie', 'movie/op.usm/', 'q' * 1500]
            questions = [(a, p) for p in paths for a in (0, 1)]
            ready, *got = ask(arh, questions)
            self.assertEqual(ready, '01')
            want = [str(int(setup.in_archive(p) if a else p in setup)) for a, p in questions]
            # a path that ends in '/' is no file; Setup strips the '/'
            self.assertEqual([(q, g) for q, g, w in zip(questions, got, want) if g != w and not (q[1].endswith('/') and g == '0')], [])
            self.assertGreater(got.count('1'), 6000)
            self.assertEqual(len(got), len(questions))
            for bad in (b'', arh[:-1], b'arhX' + arh[4:]):
                self.assertEqual(ask(bad, [(0, inside[0]), (0, 'zz.bin')]), ['00', '0', '0'])


if __name__ == '__main__':
    unittest.main()
