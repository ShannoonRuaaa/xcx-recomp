"""The mod catalog's restart bar: its model (runtime/mod_catalog_restart.h) on rows and seams of its own, and
its texts in every menu language.

    python tests/mod_catalog_restart_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from menu_text_test import tables
from mod_catalog_test import ROOT, clang

LANGS = ('text_en', 'text_zh_hans')


def block():
    """{language table: {id: bytes}} of the restart bar's texts."""
    return {name: {k: v for k, v in entries.items() if k.startswith('UI_CAT_RESTART_')}
            for name, entries in tables().items() if name in LANGS}


class ModCatalogRestartTextTest(unittest.TestCase):
    def test_every_language_has_every_text_with_the_same_arguments(self):
        texts = block()
        english = texts['text_en']
        self.assertTrue(english)
        for name in LANGS[1:]:
            self.assertLessEqual(set(english), set(texts[name]), name)
            for key, value in texts[name].items():
                self.assertIn(key, english, name)
                self.assertEqual(re.findall(rb'%[sd]', value), re.findall(rb'%[sd]', english[key]), f'{name} {key}')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogRestartTest(unittest.TestCase):
    def test_pending_rows_restart_and_the_wait_for_a_save(self):
        rt = ROOT / 'runtime'
        flags = ['-O1', f'-I{rt}', f'-I{rt / "platform"}', '-Wall', '-Wextra', '-Werror']
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_restart_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), *flags, str(ROOT / 'tests/mod_catalog_restart_check.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
