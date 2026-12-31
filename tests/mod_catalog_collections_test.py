"""The mod catalog's collections (runtime/mod_catalog_collections.h) on the catalog's fixture: reading their files, the
catalog's own two, and what turning one on would do and does.

    python tests/mod_catalog_collections_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_collections_check.c, which includes the model's files, with the platform layer for the files.
menu_text there gives the real texts of runtime/ui_text.c. run_check builds the check of
tests/mod_catalog_collection_off_test.py too.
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
OWN = ('UI_CAT_SETS_', 'UI_CAT_SHELF_', 'UI_CAT_PLAN_', 'UI_CAT_COLL_')   # the texts of collections


def block():
    """{language table: {id: bytes}} of the texts of needs and collections."""
    taken = OWN + ('UI_CAT_NEED_', 'UI_CAT_CONFLICT', 'UI_CAT_VERSION_', 'UI_CAT_SETUP_', 'UI_CAT_P_')
    return {name: {k: v for k, v in entries.items() if k.startswith(taken)}
            for name, entries in tables().items() if name in LANGS}


class ModCatalogCollectionsTextTest(unittest.TestCase):
    def test_every_language_takes_the_same_arguments(self):
        texts = {name: {k: v for k, v in entries.items() if k.startswith(OWN)} for name, entries in block().items()}
        self.assertTrue(texts['text_en'])
        for name in LANGS[1:]:
            self.assertEqual(set(texts['text_en']), set(texts[name]), name)
            for key, value in texts['text_en'].items():
                self.assertEqual(re.findall(rb'%.', texts[name][key]), re.findall(rb'%.', value), f'{name} {key}')


def run_check(name, tmp, langs=LANGS[:1]):
    """Builds tests/<name>.c, which includes the model's files, and runs it on an empty folder; returns the finished process.
    menu_text there gives the texts of langs[text_language], the first unless the check sets another."""
    rt = ROOT / 'runtime'
    plat = 'win32' if os.name == 'nt' else 'linux'
    libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
    flags = ['-O1', f'-I{rt}', f'-I{rt / "platform"}']
    stub = []
    if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_page_test.py does it
        sdl = tmp / 'sdl'
        (sdl / 'SDL3').mkdir(parents=True)
        (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
            '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
        (sdl / 'sdl_stub.c').write_text(
            '#include <SDL3/SDL_clipboard.h>\n'
            'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
        stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
    texts = block()
    lines = [f'#define TEXT_LANGUAGES {len(langs)}', 'int text_language;', 'const char *menu_text(UiTextId id) {',
             '    switch (id) {']
    for key in texts['text_en']:
        words = ', '.join('"%s"' % ''.join('\\%03o' % b for b in texts[lang].get(key, b'')) for lang in langs)
        lines.append('    case %s: return (const char *[]){%s}[text_language];' % (key, words))
    lines += ['    default: return "?";', '    }', '}', '']
    Path(tmp, 'mod_catalog_collections_texts.h').write_text('\n'.join(lines), encoding='ascii')
    check = tmp / 'check.o'
    exe = tmp / (name + ('.exe' if os.name == 'nt' else ''))
    # the catalog's files warning-free; the runtime files they link with keep their own build's flags
    subprocess.run([clang(), *flags, '-Wall', '-Wextra', '-Werror', '-I', str(tmp), '-c',
                    str(ROOT / f'tests/{name}.c'), '-o', str(check)], check=True)
    subprocess.run([clang(), *flags, *stub, str(check), str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'),
                    *libs, '-o', str(exe)], check=True)
    work = tmp / 'work'
    work.mkdir()
    return subprocess.run([str(exe), work.as_posix()], capture_output=True, text=True, encoding='utf-8',
                          errors='replace', timeout=60)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogCollectionsTest(unittest.TestCase):
    def test_reading_and_turning_on(self):
        with tempfile.TemporaryDirectory() as tmp:
            r = run_check('mod_catalog_collections_check', Path(tmp))
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
