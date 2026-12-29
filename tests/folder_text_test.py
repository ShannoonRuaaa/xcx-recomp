"""The texts and the tutorial of a mod's folder (runtime/folder_text.c, folder_json.c, tutorials_mod.c; docs/mod-folders.md)
through tests/folder_text_check.c:

- our folders with a tutorial give the texts their files have, in every language of the game and the menu, before and after
  the game's own words can be read, and every page fits the game's tip window;
- every fallback, broken and oversized files, a word's percent sign in a format, a tutorial with missing parts;
- two threads reading while the language changes.

    python tests/folder_text_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one,
                                         unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CODES = ('en-US', 'en-GB', 'ja', 'fr', 'fr-CA', 'de', 'it', 'es', 'es-419', 'nl', 'pt', 'ko', 'zh-Hans', 'zh-Hant', 'xx')
# the language the game reads its text in, where it isn't the code itself: Dutch and Portuguese read the Spanish, one we
# don't know the English
GAME_LANG = {'en-US': 'en', 'en-GB': 'en', 'fr-CA': 'fr', 'es-419': 'es', 'nl': 'es', 'pt': 'es', 'xx': 'en'}
OURS = ROOT / 'tools' / 'data' / 'builtin-mods'
# what tests/folder_text_check.c puts in the game's tables, without its markup
GAME_WORDS = {'NLA': 'Word of NLA', 'TRAVEL': 'Word of travel', 'AWARDS': 'Word of awards'}
# how wide the game's own words are, in each language (en ja fr de it es ko zh-Hans zh-Hant; a CJK character is two)
LANGS = ('en', 'ja', 'fr', 'de', 'it', 'es', 'ko', 'zh-Hans', 'zh-Hant')
WIDTHS = {'NLA': (3, 6, 8, 3, 8, 17, 3, 3, 3), 'TRAVEL': (11, 16, 13, 13, 18, 12, 11, 8, 8), 'AWARDS': (12, 14, 8, 9, 7, 6, 11, 8, 8)}


def folder(mod):
    """A folder's mod.json, its texts by language and the English of the game's words in them."""
    texts = {f.stem: json.loads(f.read_text(encoding='utf-8')) for f in (OURS / mod / 'text').glob('*.json')}
    words = {k: v['en'] for k, v in texts.pop('words', {'words': {}})['words'].items()}
    return json.loads((OURS / mod / 'mod.json').read_text(encoding='utf-8')), {k: v['texts'] for k, v in texts.items()}, words


def filled(text, words):
    for k, v in words.items():
        text = text.replace('{%s}' % k, v)
    return text


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class FolderText(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                raise AssertionError('no clang (XCX_CLANG)')
            raise unittest.SkipTest('no clang')
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        tmp, rt = Path(cls.tmp.name), ROOT / 'runtime'
        flags = ['-O1', '-std=gnu17', '-D_GNU_SOURCE', f'-I{rt}', f'-I{rt / "platform"}']
        stub = []
        if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_page_test.py does it
            (tmp / 'sdl' / 'SDL3').mkdir(parents=True)
            (tmp / 'sdl' / 'SDL3' / 'SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (tmp / 'sdl' / 'sdl_stub.c').write_text('#include <SDL3/SDL_clipboard.h>\n'
                                                    'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = [f'-I{tmp / "sdl"}', str(tmp / 'sdl' / 'sdl_stub.c')]
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        cls.env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
        check, text = tmp / 'check.o', tmp / 'ui_text.o'
        # our files warning-free; the runtime files they link with keep their own build's flags. The menu's language is the
        # check's own, not the one of the PC's fonts.
        subprocess.run([cc, *flags, '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical', '-c',
                        str(ROOT / 'tests' / 'folder_text_check.c'), '-o', str(check)], check=True, env=cls.env)
        subprocess.run([cc, *flags, '-Dmenu_lang=ui_text_menu_lang', '-c', str(rt / 'ui_text.c'), '-o', str(text)], check=True, env=cls.env)
        cls.exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
        plat = 'win32' if os.name == 'nt' else 'linux'
        subprocess.run([cc, *flags, *stub, str(check), str(text), str(rt / 'feats_text.c'),
                        str(rt / 'platform' / f'{plat}.c'), str(rt / 'platform' / 'common.c'), *libs, '-o', str(cls.exe)],
                       check=True, env=cls.env)

    def run_check(self, *args):
        r = subprocess.run([str(self.exe), *args], capture_output=True, encoding='utf-8', errors='replace', timeout=60, env=self.env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

        return r.stdout

    def ours(self, mod, tutorial_id):
        manifest, texts, words = folder(mod)
        names = [manifest['tutorial']['title']] + [p['text'] for p in manifest['tutorial']['pages']]
        self.assertEqual(sorted(texts), sorted(LANGS))
        for code in CODES:
            with self.subTest(code):
                out = self.run_check('ours', OURS.as_posix(), code, mod)
                got = dict(x.split('\x1f') for x in out.split('\x1e')[:-1])
                self.assertEqual(got.pop('tutorial'), tutorial_id)   # the marks in the saves are kept under it
                mine = texts[GAME_LANG.get(code, code)]
                for i, name in enumerate(names):
                    self.assertEqual(got.pop(f'english {i}'), filled(mine[name], words))
                    self.assertEqual(got.pop(f'words {i}'), filled(mine[name], GAME_WORDS))
                self.assertGreaterEqual(len(got), 4)
                for key, value in got.items():   # every text the code asks for, in three languages of the menu
                    _, menu, name = key.split(' ')   # or the game's
                    menu = GAME_LANG.get(code, code) if menu == 'game' else menu
                    self.assertEqual(value, texts.get(menu, {}).get(name) or texts['en'][name], key)
                    if menu == 'zh-Hans':
                        self.assertIn(name, texts[menu])
        # the window holds three lines (one for the title) of 76 half-width characters
        for at, lang in enumerate(LANGS):
            wide = {k: 'W' * w[at] for k, w in WIDTHS.items()}
            for name in names:
                with self.subTest(lang=lang, name=name):
                    lines = filled(texts[lang][name], wide).split('\n')
                    self.assertLessEqual(len(lines), 1 if name == names[0] else 3)
                    self.assertLessEqual(max(sum(2 if ord(c) >= 0x800 else 1 for c in line) for line in lines), 76)
                    self.assertNotRegex(''.join(lines), '[{}]')

    def test_feats_folder(self):
        self.ours('feats', 'feats')

    def test_the_rest(self):
        with tempfile.TemporaryDirectory() as t:
            self.run_check('rest', Path(t).as_posix())


if __name__ == '__main__':
    unittest.main()
