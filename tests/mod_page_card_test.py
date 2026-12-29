"""What only a mod's page shows of its mod.json: "credits", the measured frame cost, whether it has a tutorial and whether
saves work without it (runtime/mod_catalog_card.c); and how many of its pictures are loaded (runtime/mod_catalog_media.c).

    python tests/mod_page_card_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KB = 1 << 10
COVER, GALLERY = 0, 1


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class PageCardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='page_card_'))
        cls.addClassCleanup(shutil.rmtree, cls.tmp, ignore_errors=True)
        cls.exe = cls.tmp / ('check.exe' if os.name == 'nt' else 'check')
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Werror', f'-I{rt}', '-o', str(cls.exe),
                        str(ROOT / 'tests/mod_page_card_check.c'),
                        *(str(rt / f'mod_catalog_{f}.c') for f in ('card', 'category', 'paths', 'version', 'media'))], check=True)

    def run_check(self, *args):
        return subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding='utf-8',
                              check=True).stdout.splitlines()

    def read(self, what, mod, lang='en'):
        f = self.tmp / 'mod.json'
        f.write_text(mod if isinstance(mod, str) else json.dumps(mod), encoding='utf-8')
        return self.run_check(what, f, lang)

    def test_frame_cost(self):
        card = {'perf': 'Under 0.1 ms', 'perf_deck': 'Under 0.3 ms', 'text': {'fr': {'perf': 'Moins de 0,1 ms'}}}
        self.assertIn('perf Under 0.1 ms | Under 0.3 ms', self.read('card', {'card': card}))
        self.assertIn('perf Moins de 0,1 ms | Under 0.3 ms', self.read('card', {'card': card}, 'fr'))   # the rest in English
        got = self.read('card', {'card': {'perf': 5, 'perf_deck': 'x' * 2000}})   # not text; and cut to a line
        self.assertRegex('\n'.join(got), r'(?m)^perf  \| x{100,160}(\.\.\.|\u2026)?$')

    def test_tutorial(self):
        self.assertIn('tutorial 1', self.read('card', {'tutorial': {'pages': [{'text': 'one'}]}}))
        for other in ({}, {'tutorial': 'soon'}, {'card': {'tutorial': {}}}):
            self.assertIn('tutorial 0', self.read('card', other), other)

    def test_save_safe(self):
        self.assertIn('safe 1', self.read('card', {'saves_need': {'which': 'none', 'text': 'Nothing of it is in a save.'}}))
        for other in ({}, {'saves_need': {'which': 'all'}}, {'saves_need': {}}, {'saves_need': 'none'}, {'saves_need': ['none']},
                      {'saves_need': {'which': 'none', 'flag': 'x.met'}}, {'saves_need': {'which': 1}}):
            got = self.read('card', other)
            self.assertTrue('safe 0' in got and 'read 1' in got, (other, got))
        self.assertIn('safe 0', self.read('card', '{"saves_need": {"which": "none"}'))   # not JSON: nothing of it counts

    def test_credits(self):
        got = self.read('credits', {'credits': [
            {'group': 'Testers', 'names': ['Ann', 'Bo'], 'line': 'Played every boss', 'text': {'fr': 'A tout joué'}},
            {'group': 'translations', 'names': ['Cy']},
            {'group': 'Voice work', 'line': 'By friends', 'later': [1, {}]}]})
        self.assertEqual(got, ['read 1 groups 3', 'group 1 Testers | Played every boss | Ann, Bo', 'group 4 translations |  | Cy',
                               'group 0 Voice work | By friends | '])
        fr = self.read('credits', {'credits': [{'group': 'thanks', 'line': 'For all', 'text': {'fr': 'Pour tout (é)'}}]}, 'fr')
        self.assertIn('group 3 thanks | Pour tout (é) | ', fr)

    def test_credits_with_mistakes(self):
        got = self.read('credits', {'credits': [{'names': ['x']}, {'group': 'thanks'}, 5, {'group': 'art', 'names': ['A', 7] + ['B'] * 20}]})
        self.assertIn('read 1 groups 1', got)
        self.assertIn('group 5 art |  | A, ' + ', '.join(['B'] * 15), got)
        for words in ('has no "group"', 'no names and no line', 'names more than 16'):
            self.assertTrue(any(words in line for line in got), words)
        got = self.read('credits', {'credits': [{'group': f'g{i}', 'names': ['a']} for i in range(10)]})
        self.assertIn('read 1 groups 8', got)
        self.assertTrue(any('more than 8 groups' in line for line in got))

    def test_no_credits(self):
        self.assertEqual(self.read('credits', {'id': 'm'}), ['read 1 groups 0'])
        self.assertIn('read 1 groups 0', self.read('credits', {'credits': 'Ann'}))
        self.assertIn('read 0 groups 0', self.read('credits', '{"credits": [{"group": "art", "names": ["A"]}]'))

    def test_a_mods_pictures_together(self):
        big = f'{GALLERY}:{500 * KB}'   # eight are 4000 KB: 96 KB short of the 4 MB
        self.assertEqual(self.run_check('budget', f'{COVER}:{96 * KB}', *[big] * 8), ['budget 9'])       # exactly 4 MB
        self.assertEqual(self.run_check('budget', f'{COVER}:{96 * KB + 1}', *[big] * 8), ['budget 8'])   # one byte over
        # a missing file and one left out for its own size don't count
        self.assertEqual(self.run_check('budget', f'{COVER}:-1', f'{GALLERY}:{500 * KB + 1}', *[big] * 8), ['budget 10'])


if __name__ == '__main__':
    unittest.main()
