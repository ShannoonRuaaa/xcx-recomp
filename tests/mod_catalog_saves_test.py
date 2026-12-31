"""What the mod catalog says and asks about saves that need a mod (runtime/mod_catalog_saves.h): the count, when turning
mods on or off asks, and the words in every menu language.

    python tests/mod_catalog_saves_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_saves_check.c with the texts of runtime/ui_text.c.
"""
import json
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from menu_text_test import tables
from mod_catalog_test import ROOT, clang

LANGS = {'en': 'text_en', 'zh-Hans': 'text_zh_hans'}


def block():
    return {name: {k: v for k, v in entries.items() if k.startswith(('UI_CAT_SN_', 'UI_CAT_NEED_', 'UI_CAT_CONFLICT', 'UI_CAT_VERSION_'))}
            for name, entries in tables().items() if name in LANGS.values()}


class ModCatalogSavesTextTest(unittest.TestCase):
    def test_every_language_takes_the_same_arguments(self):
        texts = block()
        for key, value in texts['text_en'].items():
            self.assertEqual(re.findall(rb'%.', texts['text_zh_hans'].get(key, b'?')), re.findall(rb'%.', value), key)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogSavesTest(unittest.TestCase):
    def test_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            lines = ['const char *menu_text(UiTextId id) {']
            for lang, table in LANGS.items():
                lines += [f'    if (!strcmp(lang, "{lang}")) switch (id) {{']
                for key, value in block()[table].items():
                    lines.append('    case %s: return "%s";' % (key, ''.join('\\%03o' % b for b in value)))
                lines += ['    default: break;', '    }']
            lines += ['    return "?";', '}', '']
            Path(tmp, 'mod_catalog_saves_texts.h').write_text('\n'.join(lines), encoding='ascii')
            exe = Path(tmp) / ('mod_catalog_saves_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', '-I', tmp,
                            str(ROOT / 'tests/mod_catalog_saves_check.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', errors='replace', timeout=30)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)

    def test_what_placed_files_say(self):
        """The mod.json an install has just placed, or the one that waits for the next start, in the menu's language."""
        with tempfile.TemporaryDirectory() as tmp:
            exe, mods = Path(tmp) / ('placed_check' + ('.exe' if os.name == 'nt' else '')), Path(tmp) / 'mods'
            plat, libs = ('win32', ['-lws2_32', '-lbcrypt', '-lshell32', '-lole32', '-luser32', '-ladvapi32', '-lwinmm']) if os.name == 'nt' else ('linux', ['-lpthread', '-ldl', '-lm'])
            subprocess.run([clang(), '-O1', '-Wall', '-Werror', '-Wno-format-truncation', f'-I{ROOT / "runtime"}',
                            *(str(ROOT / p) for p in ('tests/mod_catalog_placed_check.c', 'runtime/mod_catalog_placed.c', 'runtime/mod_read.c',
                                                      'runtime/platform/common.c', f'runtime/platform/{plat}.c')), *libs, '-o', str(exe)], check=True)

            def put(where, text):
                (mods / where).mkdir(parents=True, exist_ok=True)
                (mods / where / 'mod.json').write_text(text if isinstance(text, str) else json.dumps(text), encoding='utf-8')

            def says(*args):
                r = subprocess.run([str(exe), str(mods), *args], capture_output=True, text=True, encoding='utf-8', timeout=30, check=True)
                return r.stdout.rstrip('\r\n')

            camp = {'id': 'camp', 'saves_need': {'which': 'every', 'text': 'Camps\tstay.'}, 'card': {'text': {'zh-Hans': {'saves_need': 'In Chinese.'}, 'en': {'saves_need': 'Not read.'}}}}
            put('camp', camp)
            self.assertEqual(says('en', 'camp'), '1 Camps stay.')
            self.assertEqual(says('zh-Hans', 'camp'), '1 In Chinese.')
            self.assertEqual(says('en', 'camp', 'bad'), '0 Camps stay.')      # the runtime can't keep that promise
            self.assertEqual(says('en', 'camp', 'refused'), '0 Camps stay.')
            put('.queue/ready/camp', {'saves_need': {'which': 'new'}, 'card': {}})
            put('.queue/back/camp', {'id': 'camp', 'card': {}})
            self.assertEqual(says('en', 'camp', 'waits'), '2 ')
            self.assertEqual(says('en', 'camp', 'back'), '0 ')
            self.assertEqual(says('en', 'camp'), '1 Camps stay.')
            for need, want in (({'which': 'marked', 'flag': 'own'}, '3 '), ({'which': 'marked'}, '0 '), ({'which': 'every', 'flag': 'own'}, '0 '),
                               ({'which': 'none'}, '0 '), ({'which': 'every', 'text': 'x' * 400}, '1 '), ({'which': 'every', 'text': 'x' * 399}, '1 ' + 'x' * 399),
                               ('every', '0 ')):
                put('camp', {'saves_need': need, 'card': {}})
                self.assertEqual(says('en', 'camp'), want, need)
            put('camp', {'saves_need': {'which': 'every', 'text': 'Camps.'}})
            self.assertEqual(says('zh-Hans', 'camp'), 'no card 1 Camps.')   # the library's page may have it in Chinese
            put('camp', 'not JSON')
            self.assertEqual(says('en', 'camp'), '-')
            self.assertEqual(says('en', 'nobody'), '-')


if __name__ == '__main__':
    unittest.main()
