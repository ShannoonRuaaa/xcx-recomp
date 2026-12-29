"""What's new in an update, from the mod's CHANGELOG.md in the library, before it is installed (runtime/mod_catalog_news.h).

    python tests/mod_catalog_news_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mod_catalog_test import ROOT, clang


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogNewsTest(unittest.TestCase):
    def test_what_is_new(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_news_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-w', f'-I{ROOT / "runtime"}', str(ROOT / 'tests/mod_catalog_news_check.c'),
                            str(ROOT / 'runtime/sha256.c'), str(ROOT / 'runtime/mod_catalog_text.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
