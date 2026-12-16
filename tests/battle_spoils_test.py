"""runtime/battle_spoils.c through tests/battle_spoils_check.c: the Battle spoils setting read at the start and on a change,
which of the window's calls the hooks answer, and the panel's list. No game files.

    python tests/battle_spoils_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                           one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class BattleSpoils(unittest.TestCase):
    def build_and_run(self, name, runs):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'battle_spoils'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / (name + ('.exe' if os.name == 'nt' else ''))
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opts in runs:
            # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through host.h)
            subprocess.run([cc, *opts, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical',
                            '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / (name + '.c')), '-o', str(exe)],
                           check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=60)
            print(opts[0], r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_check(self):
        # another version than 2.0.0 gets no hooks
        self.build_and_run('battle_spoils_check', [(opt, f'-DGAME="{game}"') for opt, game in
                                                   (('-O0', '2.0.0'), ('-O2', '2.0.0'), ('-O2', '1.0.1'))])


if __name__ == '__main__':
    unittest.main()
