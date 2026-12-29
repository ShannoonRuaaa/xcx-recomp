"""Our own mods as folders (docs/mod-folders.md).

- tools/check_mod_folders.py on a made-up folder: a good one passes, and each mistake it looks for is found.
- Every folder of ours in the new layout passes it, with the texts the runtime's code asks for.
- runtime/mod_switch.c through tests/mod_folders_check.c: a switch follows the enabled mods and the environment.
- The rows of the one-time copy (runtime/mod_carry.c) name settings that exist; the copy itself: tests/mod_carry_test.py.
The texts and tutorials: tests/folder_text_test.py.
Needs clang for the last part (XCX_CLANG, or on PATH).
"""
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import check_mod_folders as check  # noqa: E402


def jpeg(w=704, h=400, marker=0xC0):
    """As much of a JPEG as the check reads."""
    return b'\xff\xd8\xff\xe0' + struct.pack('>H', 4) + b'\0\0' + bytes([0xFF, marker]) + struct.pack('>HBHHB', 11, 8, h, w, 1) + b'\1\x11\0'


GOOD = {
    'mod.json': {'id': 'example.feature', 'version': '1', 'all_or_nothing': True, 'scope': 'all', 'coop': 'local', 'applies': 'live', 'features': ['example.feature'],
                 'tutorial': {'id': 'example', 'tab': 'combat', 'title': 'tut.title',
                              'pages': [{'picture': 'tutorial/1.jpg', 'text': 'tut.1'}]}},
    'library.ini': 'name = Example\nbuiltin = 1\ndefault = off\n',
    'README.md': '# Example\n', 'CHANGELOG.md': '## 1\n- First.\n',
    'text/en.json': {'format': 1, 'texts': {'counter': 'x%d of %s, 100%%', 'tut.title': 'Example', 'tut.1': 'Use {TRAVEL}.\nPress {BTN_A} at 50%.'}},
    'text/fr.json': {'format': 1, 'texts': {'counter': 'x%d sur %s, 100%%', 'tut.title': 'Exemple', 'tut.1': '{TRAVEL}, {BTN_A}, 50 % de plus'}},
    'text/words.json': {'format': 1, 'words': {'TRAVEL': {'table': 'A72ADBD0', 'row': 254, 'en': 'Fast Travel'}}},
    'tutorial/1.jpg': jpeg(),
}
for lang in check.GAME[3:] + ('ja',):   # the tutorial's texts are in the game's nine languages, the counter's in the menu's two
    GOOD[f'text/{lang}.json'] = {'format': 1, 'texts': {'tut.title': 'x', 'tut.1': 'x'}}
GOOD['text/zh-Hans.json']['texts']['counter'] = GOOD['text/fr.json']['texts']['counter']
USES = {'counter': ('%d %s', check.MENU)}


class Checker(unittest.TestCase):
    def run_on(self, change=None, uses=USES, name='example.feature'):
        files = {k: json.loads(json.dumps(v)) if isinstance(v, dict) else v for k, v in GOOD.items()}
        if change:
            change(files)
        with tempfile.TemporaryDirectory() as t:
            top = Path(t) / name
            for rel, v in files.items():
                p = top / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(v if isinstance(v, bytes) else (json.dumps(v) if isinstance(v, dict) else v).encode('utf-8'))
            return check.Folder(top).check(uses)

    def test_good(self):
        self.assertEqual(self.run_on(), [])
        self.assertEqual(self.run_on(uses=None), [])

    def test_mistakes(self):
        def text(lang, name, v):
            return lambda f: f[f'text/{lang}.json']['texts'].__setitem__(name, v)

        def tut(key, v):
            return lambda f: f['mod.json']['tutorial'].__setitem__(key, v)
        cases = {
            'missing README': (lambda f: f.pop('README.md'), 'README.md: missing'),
            'other id': (lambda f: f['mod.json'].update(id='other'), '"id" is not'),
            'not all or nothing': (lambda f: f['mod.json'].pop('all_or_nothing'), '"all_or_nothing"'),
            'no co-op word': (lambda f: f['mod.json'].pop('coop'), '"coop" is one of'),
            'another scope': (lambda f: f['mod.json'].update(scope='world'), '"scope" is one of'),
            'stray file': (lambda f: f.update({'notes.txt': 'x'}), 'not a part of a mod folder'),
            'romfs in a source folder': (lambda f: f.update({'romfs/a.json': '{}'}), 'romfs: not a part'),
            'broken JSON': (lambda f: f.update({'text/fr.json': '{'}), 'fr.json:'),
            'key twice': (lambda f: f.update({'text/fr.json': '{"format": 1, "texts": {"a": "1", "a": "2"}}'}), 'twice'),
            'other format': (lambda f: f['text/fr.json'].update(format=2), '"format": 1'),
            'unknown language': (lambda f: f.update({'text/xx.json': f['text/fr.json']}), 'not <language>.json'),
            'no English': (lambda f: f.pop('text/en.json'), 'en.json: missing'),
            'text only in French': (text('fr', 'more', 'x'), 'is not in en.json'),
            'menu text missing in Chinese': (lambda f: f['text/zh-Hans.json']['texts'].pop('counter'), 'zh-Hans.json: "counter" is missing'),
            'tutorial text missing in Korean': (lambda f: f['text/ko.json']['texts'].pop('tut.1'), 'ko.json: "tut.1" is missing'),
            'a language missing': (lambda f: f.pop('text/it.json'), 'it.json: "tut.1" is missing'),
            'nothing asks': (text('en', 'more', 'x'), 'nothing asks for "more"'),
            'conversion swapped': (text('fr', 'counter', '%s x%d'), 'other % parts'),
            'conversion dropped': (text('en', 'counter', 'x%d'), 'other % parts'),
            'conversion %n': (text('fr', 'counter', 'x%d %s %n'), 'other % parts'),
            'conversion %*d': (text('fr', 'counter', 'x%*d %s'), 'other % parts'),
            'asked for, not there': (lambda f: [f[f'text/{x}.json']['texts'].pop('counter') for x in ('en', 'fr', 'zh-Hans')],
                                     'en.json: "counter" is missing'),
            'unknown game word': (text('fr', 'tut.1', '{NLA}'), '{NLA} is not in words.json'),
            'word without a row': (lambda f: f['text/words.json']['words']['TRAVEL'].pop('row'), 'needs "table"'),
            'number as an option id': (lambda f: f['mod.json'].update(settings={'id': 'options', 'fields': [
                {'id': 'size', 'options': [{'id': '150'}]}]}), '"150" is not an id'),
            'page key no reader has': (lambda f: f['mod.json'].update(settings={'version': 2, 'id': 'options', 'later': 1}), 'later" is not'),
            'field key no reader has': (lambda f: f['mod.json'].update(settings={'version': 2, 'id': 'options', 'fields': [
                {'id': 'size', 'later': ['x'], 'x-note': 'fine'}]}), 'later" is not'),
            'option key no reader has': (lambda f: f['mod.json'].update(settings={'version': 2, 'id': 'options', 'sections': [
                {'id': 's', 'fields': [{'id': 'size', 'options': [{'id': 'a', 'later': 1}]}]}]}), 'later" is not'),
            'control character': (text('fr', 'tut.title', 'a\1'), 'control character'),
            'tab': (tut('tab', 'other'), '"tab" is one of'),
            'no pages': (tut('pages', []), '1 to 8'),
            'title not a text': (tut('title', 'nope'), 'title: "nope"'),
            'four lines': (text('fr', 'tut.1', 'a\nb\nc\nd'), 'over 3 lines'),
            'picture missing': (lambda f: f.pop('tutorial/1.jpg'), 'no picture'),
            'picture size': (lambda f: f.update({'tutorial/1.jpg': jpeg(700)}), '704 x 400'),
            'picture progressive': (lambda f: f.update({'tutorial/1.jpg': jpeg(marker=0xC2)}), '704 x 400'),
        }
        for what, (change, want) in cases.items():
            with self.subTest(what):
                got = self.run_on(change)
                self.assertTrue(any(want in g for g in got), got)

    def test_asks_for_texts_but_has_none(self):
        def drop(f):
            f['mod.json'].pop('tutorial')
            for k in [k for k in f if k.startswith('text/')]:
                f.pop(k)
        self.assertTrue(self.run_on(drop))
        self.assertEqual(self.run_on(drop, uses=None), [])

    def test_used_texts(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / 'a.c').write_text('''static const FolderTextUse uses[N] = {
                [A] = {"counter", "%d %s"},   // a comment
                [B] = {"level-up", ""},
            };
            static FolderTexts texts = {"example.feature", FOLDER_TEXT_MENU, uses, N, NULL};''', encoding='utf-8')
            (Path(t) / 'b.c').write_text('''#define B_TEXTS(X) \\
                X(T_ONE, "one", "%d") \\
                X(T_TWO, "two", NULL)
            enum { B_TEXTS(FOLDER_TEXT_ID) T_COUNT };
            static const FolderTextUse b_uses[T_COUNT] = {B_TEXTS(FOLDER_TEXT_USE)};
            static FolderTexts b = {"example.b", FOLDER_TEXT_ROWS, b_uses, T_COUNT, NULL};''', encoding='utf-8')
            (Path(t) / 'c.h').write_text('#define C_TEXTS(X) \\\n    X(T_C, "three", "") \\\n    X(T_D, "four", "%s %d")\n', encoding='utf-8')
            (Path(t) / 'c.c').write_text('''#include "c.h"
            #include "not_here.h"
            static const FolderTextUse c_uses[] = {C_TEXTS(FOLDER_TEXT_USE)};
            static FolderTexts c = {"example.c", FOLDER_TEXT_ROWS, c_uses, 2, NULL};''', encoding='utf-8')
            got = check.used_texts(Path(t))
            self.assertEqual(got.pop('example.c'), {'three': ('', ('en',)), 'four': ('%s %d', ('en',))})   # a list in a header
            self.assertEqual(got.pop('example.b'), {'one': ('%d', ('en',)), 'two': (None, ('en',))})
            self.assertEqual(got,
                             {'example.feature': {'counter': ('%d %s', check.MENU), 'level-up': ('', check.MENU)}})


    def test_a_list_it_cannot_read(self):
        with tempfile.TemporaryDirectory() as t:
            (Path(t) / 'a.c').write_text('static const FolderTextUse uses[N] = {OTHER(FORM)};\n'
                                         'static FolderTexts x = {"example", FOLDER_TEXT_MENU, uses, N, NULL};', encoding='utf-8')
            with self.assertRaises(SystemExit):
                check.used_texts(Path(t))


class Ours(unittest.TestCase):
    def test_folders(self):
        uses = check.used_texts()
        wrong = [w for f in check.ours() for w in check.Folder(f).check(uses.get(f.name))]
        self.assertEqual(wrong, [])
        self.assertEqual(sorted(set(uses) - {f.name for f in check.ours()}), [], 'code asks for texts of a mod without a folder')

    def test_carry_rows(self):
        """Each old setting of the one-time copy exists, and takes every value the row names."""
        rows = {}
        for f in (ROOT / 'runtime' / 'cfg_rows').glob('*.inc'):
            src = f.read_text(encoding='utf-8')
            rows.update({'XCX_' + k: v for k, v in re.findall(r'CFG_ROW\("(\w+)",\s*"[^"]*",\s*"[^"]*",\s*"([^"]*)"', src)})
            rows.update({'XCX_' + k: '' for k in re.findall(r'CFG_INI\("(\w+)"', src)})
        src = (ROOT / 'runtime' / 'mod_carry_rows.c').read_text(encoding='utf-8')
        found = re.findall(r'^    \{"([^"]+)", "([^"]+)", (NULL|"[^"]*"), (?:NULL|"[^"]*")\}', src, re.M)
        self.assertEqual(len(found), 2)
        for mod, key, on in found:
            self.assertIn(key, rows, mod)
            if on != 'NULL' and rows[key] != 'bool':
                for v in on.strip('"').split('|'):
                    self.assertIn(v, rows[key].split('|'), f'{mod}: {key}')


def clang():
    env = os.environ.get('XCX_CLANG', '')
    found = (shutil.which(env) if env else None) or env or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


@unittest.skipUnless(clang(), 'needs clang')
class Runtime(unittest.TestCase):
    def test_c(self):
        with tempfile.TemporaryDirectory() as t:
            exe = Path(t) / 'check.exe'
            # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through cpu.h)
            subprocess.run([clang(), '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical',
                            '-I', str(ROOT / 'runtime'), '-o', str(exe),
                            str(ROOT / 'tests' / 'mod_folders_check.c')], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
