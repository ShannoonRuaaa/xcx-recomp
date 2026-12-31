"""Play time (runtime/playtime.c) with the real platform file of the system it runs on (linux.c or win32.c): the
Windows sharing lock leaves an unreadable counter alone and a damaged counter whose backup fails unchanged, an empty
damaged counter is kept as playtime.txt.bad before counting from zero, and --probe-playtime passes. No game files.

    python tests/playtime_test.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                         one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    # MSYS2 UCRT64 first on Windows: its clang links the UCRT and understands --gc-sections, which the other
    # clangs on a developer machine (MSVC, Swift) do not
    msys = 'C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None
    found = os.environ.get('XCX_CLANG') or (msys if msys and Path(msys).is_file() else None) or shutil.which('clang')
    return found if found and Path(found).is_file() else None


class PlayTime(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
            libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll', '-luser32', '-ladvapi32']
        else:
            libs = ['-lpthread', '-ldl', '-lm']
        with tempfile.TemporaryDirectory(prefix='xcx-playtime-') as temp:
            folder = Path(temp)
            exe = folder / ('playtime_read_check.exe' if os.name == 'nt' else 'playtime_read_check')
            # the rest of the game is left out: playtime_read_check.c includes the platform file and playtime.c and
            # stubs what they call into the runtime; unused functions are dropped by --gc-sections
            for opt in ('-O0', '-O2'):
                subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wno-unused-function', '-ffunction-sections',
                                '-fdata-sections', '-Wl,--gc-sections', '-I', str(ROOT / 'runtime'),
                                '-I', str(ROOT / 'runtime' / 'platform'),
                                str(ROOT / 'tests' / 'playtime_read_check.c'), '-o', str(exe), *libs],
                               check=True, env=env, cwd=ROOT)
                r = subprocess.run([str(exe), str(folder / 'data')], capture_output=True, text=True, timeout=30,
                                   env=env)
                print(opt, r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
