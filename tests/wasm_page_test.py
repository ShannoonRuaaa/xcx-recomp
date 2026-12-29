"""runtime/wasm_page.c through tests/wasm_page_check.c: what a page of a mod may hold: names and their parts, not-a-numbers, wild sizes, broken
texts, unknown names and random bytes. No game files.

    python tests/wasm_page_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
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


class WasmPage(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'wasm_page'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('wasm_page_check.exe' if os.name == 'nt' else 'wasm_page_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all', '-fsanitize-trap=undefined',
                            '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'wasm_page_check.c'), '-o', str(exe)],
                           check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=120)
            print(opt, r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
