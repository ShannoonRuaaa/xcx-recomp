"""What the mod catalog remembers of a collection that was turned on, which mods turning it off turns off, and what it says
afterwards (runtime/mod_catalog_collection_off.h, cat_collection_done_text): the note and its file, mods turned off since, files that
are missing, damaged or newer, and the two result lines in every menu language.

    python tests/mod_catalog_collection_off_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_collection_off_check.c as tests/mod_catalog_collections_test.py builds its own.
"""
import re
import tempfile
import unittest
from pathlib import Path

import mod_catalog_collections_test as collections
from mod_catalog_test import clang


class ModCatalogCollectionOffTextTest(unittest.TestCase):
    def test_every_language_takes_the_same_arguments(self):
        texts = {name: {k: v for k, v in entries.items() if k.startswith('UI_CAT_COLL_')}
                 for name, entries in collections.block().items()}
        self.assertEqual(len(texts['text_en']), 19)
        for name in collections.LANGS[1:]:
            self.assertEqual(set(texts['text_en']), set(texts[name]), name)
            for key, value in texts['text_en'].items():
                self.assertEqual(re.findall(rb'%.', texts[name][key]), re.findall(rb'%.', value), f'{name} {key}')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogCollectionOffTest(unittest.TestCase):
    def test_notes_off_and_result(self):
        with tempfile.TemporaryDirectory() as tmp:
            r = collections.run_check('mod_catalog_collection_off_check', Path(tmp), collections.LANGS)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
