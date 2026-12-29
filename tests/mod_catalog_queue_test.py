"""A mod installed with everything it needs: what comes with it, the installs one after the other, and the texts in every menu
language (runtime/mod_catalog_need.h, mod_catalog_queue.h).

    python tests/mod_catalog_queue_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from menu_text_test import tables
from mod_catalog_test import ROOT, clang


class ModCatalogQueueTextTest(unittest.TestCase):
    def test_english_has_every_text_and_translations_have_the_same_arguments(self):
        texts = {name: {k: v for k, v in entries.items() if k.startswith('UI_CAT_QUEUE_')} for name, entries in tables().items()
                 if name in ('text_en', 'text_zh_hans')}
        header = (ROOT / 'runtime/ui_text.h').read_text(encoding='utf-8')
        self.assertEqual(set(texts['text_en']), set(re.findall(r'\b(UI_CAT_QUEUE_\w+)(?=,)', re.sub(r'//[^\n]*', '', header))))
        for name, entries in texts.items():
            self.assertLessEqual(set(entries), set(texts['text_en']), name)   # one without a translation shows in English
            for key, value in entries.items():
                self.assertEqual(re.findall(rb'%.', value), re.findall(rb'%.', texts['text_en'][key]), f'{name} {key}')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogQueueTest(unittest.TestCase):
    def test_plans_and_queue(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_queue_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-format-truncation', f'-I{ROOT / "runtime"}',
                            str(ROOT / 'tests/mod_catalog_queue_check.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
