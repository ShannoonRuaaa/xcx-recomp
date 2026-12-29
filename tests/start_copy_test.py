"""plat_restart through tests/start_copy_check.c: the environment a restarted game gets, and on Linux
the same process running the program again. No game files.

    python tests/start_copy_test.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                            one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class StartCopy(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'start_copy'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('start_copy_check.exe' if os.name == 'nt' else 'start_copy_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
            plat = 'win32.c'
            libs = ['-lpdh', '-lbcrypt', '-lpsapi', '-lshell32', '-lwinmm', '-lntdll']
        else:
            plat = 'linux.c'
            libs = ['-lpthread', '-ldl', '-lm']
        for name in ('SC_NEW', 'SC_LAST'):
            env.pop(name, None)
        env.update(SC_CHANGED='before', SC_DROPPED='1', SC_KEPT='kept', SC_KEPT_LONGER='too')
        out = work / 'copy.txt'
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wno-unused-function', '-I', str(ROOT / 'runtime'),
                            str(ROOT / 'tests' / 'start_copy_check.c'), str(ROOT / 'runtime' / 'platform' / plat),
                            '-o', str(exe), *libs], check=True, env=env, cwd=ROOT)
            kept = ['SC_DROPPED=(none)', 'SC_KEPT=kept', 'SC_KEPT_LONGER=too']
            want = ['SC_NEW=a b', 'SC_CHANGED=after', *kept, 'SC_LAST=x=y', 'new process'] if os.name == 'nt' else \
                ['SC_NEW=(none)', 'SC_CHANGED=before', *kept, 'SC_LAST=(none)', 'same process']
            out.unlink(missing_ok=True)
            r = subprocess.run([str(exe), str(out)], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            end = time.monotonic() + 30
            while not out.exists() and time.monotonic() < end:
                time.sleep(0.02)
            self.assertTrue(out.exists(), 'the new run wrote nothing')
            self.assertEqual(out.read_text(encoding='utf-8').splitlines(), want)
            print(opt, 'the new run got its environment')


if __name__ == '__main__':
    unittest.main()
