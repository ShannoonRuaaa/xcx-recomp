"""runtime/mod_status.c: the status lines under the mods' rows in the F1 Mods tab (docs/mod-status.md).

    python tests/mod_status_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_status_check.c (which includes runtime/mod_status.c) with runtime/ui_text.c and runs it. How the
Mods tab draws the lines is checked by tests/mods_library_test.py.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModStatusTest(unittest.TestCase):
    def test_lines(self):
        rt = ROOT / 'runtime'
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_status_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration',
                            f'-I{rt}', str(ROOT / 'tests/mod_status_check.c'), str(rt / 'ui_text.c'),
                            '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue(r.stdout.startswith('ok '), r.stdout)


if __name__ == '__main__':
    unittest.main()
