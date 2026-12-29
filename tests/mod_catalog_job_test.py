"""What the mod catalog says about the library's jobs, updates, needs and mods from another site (
runtime/mod_catalog_job.h), and its texts in every menu language.

    python tests/mod_catalog_job_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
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


class ModCatalogJobTextTest(unittest.TestCase):
    def test_every_language_has_every_text_with_the_same_arguments(self):
        texts = {name: {k: v for k, v in entries.items() if k.startswith('UI_CAT_JOB_')}
                 for name, entries in tables().items() if name in LANGS}
        english = texts['text_en']
        self.assertTrue(english)
        header = (ROOT / 'runtime/ui_text.h').read_text(encoding='utf-8')
        self.assertEqual(set(english), set(re.findall(r'\b(UI_CAT_JOB_\w+)(?=,)', re.sub(r'//[^\n]*', '', header))))
        for name in LANGS[1:]:
            self.assertEqual(set(english), set(texts[name]), name)
            for key, value in texts[name].items():
                self.assertEqual(re.findall(rb'%.', value), re.findall(rb'%.', english[key]), f'{name} {key}')

    def test_the_page_makes_no_false_promises(self):
        source = (ROOT / 'runtime/ui_text.c').read_text(encoding='utf-8')
        self.assertNotIn('never downloads by itself', source)   # the library may well have it
        self.assertNotIn('in the library · see Changelog', source)   # the changelog shown is the installed copy's
        page = (ROOT / 'runtime/ui/catalog_page.cpp').read_text(encoding='utf-8')
        self.assertNotIn('last_message', page)   # the library's English goes through mod_catalog_job.c


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogJobTest(unittest.TestCase):
    def test_what_is_said(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_job_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-format-truncation', f'-I{ROOT / "runtime"}',
                            str(ROOT / 'tests/mod_catalog_job_check.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
