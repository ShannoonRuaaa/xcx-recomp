"""The text helpers the catalog's files share (runtime/mod_catalog_text.h): copies that keep whole characters, a list of names, capitals,
and the JSON reader with its limits.

    python tests/mod_catalog_text_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from coop_addon_test import clang

ROOT = Path(__file__).resolve().parent.parent


@unittest.skipUnless(clang(), 'clang is not installed')
class ModCatalogTextTest(unittest.TestCase):
    def test_helpers(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_text_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-std=gnu17', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-format-security', '-Wno-format-extra-args',
                            str(ROOT / 'tests/mod_catalog_text_check.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
