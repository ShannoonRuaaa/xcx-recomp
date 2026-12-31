"""runtime/cloth_step.c through tests/cloth_step_test.c: fixed-30 Hz cloth stepping, accumulator transitions,
exceptional-dt and flag bypasses, and local bone matrix interpolation on a mock guest skeleton. No game files.

    python tests/cloth_step_test.py     (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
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


class ClothStep(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'cloth_step'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('cloth_step_test.exe' if os.name == 'nt' else 'cloth_step_test')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-DCLOTH_STEP_TEST',
                            '-I', str(ROOT / 'runtime'),
                            str(ROOT / 'tests' / 'cloth_step_test.c'),
                            str(ROOT / 'runtime' / 'cloth_step.c'),
                            '-o', str(exe), '-lm'], check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            print(opt, r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
