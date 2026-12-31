"""The safe start (runtime/mod_safestart.h): after a crash at start that follows a change of the mods, the next start has
the last setup that worked, and "Put my changes back" undoes that; after two crashes, a start without mods. And a start
without mods (runtime/mod_boot.h). Also their menu texts.

    python tests/mod_safestart_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_safestart_check.c (which includes runtime/mod_safestart.c and runtime/mod_boot.c, with stubs for the game parts) with the
platform layer for the files, and runs it on a folder of its own.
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


class ModSafeStartTextTest(unittest.TestCase):
    def test_every_language_has_the_texts_with_the_same_arguments(self):
        for block, count in (('UI_CAT_SAFE_', 3), ('UI_MODS_SETTINGS_', 10),   # the second: the settings page, its notes too
                             ('UI_CAT_RESCUE_', 35)):   # a start without mods (runtime/mod_boot.h), the safe start
            t = {name: {k: v for k, v in entries.items() if k.startswith(block)}
                 for name, entries in tables().items() if name in LANGS}
            english = t['text_en']
            self.assertEqual(len(english), count)
            for name in LANGS[1:]:
                self.assertEqual(set(english), set(t[name]), name)
                for key, value in english.items():
                    self.assertEqual(re.findall(rb'%[sd]', t[name][key]), re.findall(rb'%[sd]', value), f'{name} {key}')

    def test_the_question_after_a_hang_has_its_texts(self):
        t = tables()
        for name in ('text_en', 'text_zh_hans'):
            self.assertEqual(sum(k.startswith('UI_CAT_HUNG_') for k in t[name]), 5, name)

    def test_the_answer_holds_for_every_kind_of_mod(self):
        # what was turned off may be data files only, so "Lua mods start with it" was not true of it
        for name, entries in tables().items():
            for key in ('UI_CAT_RESCUE_SAFE_UNDONE', 'UI_CAT_RESCUE_SAFE_UNDONE_PARTLY'):
                self.assertNotIn(b'Lua', entries.get(key, b''), f'{name} {key}')

    def test_a_note_about_stored_settings_fits_its_place(self):
        # ModView.save_note has 257 bytes; the copy's name is the mod's id (64 at most) and ".ini.bak9"
        for name, entries in tables().items():
            for key, value in entries.items():
                if key in ('UI_MODS_SETTINGS_SAVED_COPY', 'UI_MODS_SETTINGS_UNFIT', 'UI_MODS_SETTINGS_SAVE_FAILED'):
                    self.assertLess(len(value) + (73 if key.endswith('COPY') else 0), 257, f'{name} {key}')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModSafeStartTest(unittest.TestCase):
    def test_check(self):
        rt = ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        flags = ['-O1', f'-I{rt}', f'-I{rt / "platform"}']
        with tempfile.TemporaryDirectory() as tmp:
            stub = []
            if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_page_test.py does it
                sdl = Path(tmp) / 'sdl'
                (sdl / 'SDL3').mkdir(parents=True)
                (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
                    '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
                (sdl / 'sdl_stub.c').write_text(
                    '#include <SDL3/SDL_clipboard.h>\n'
                    'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
                stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
            check = Path(tmp) / 'check.o'
            exe = Path(tmp) / ('mod_safestart_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), *flags, '-Wall', '-Wextra', '-Werror', '-c',
                            str(ROOT / 'tests/mod_safestart_check.c'), '-o', str(check)], check=True)
            subprocess.run([clang(), *flags, *stub, str(check), str(rt / 'mod_start_keep.c'), str(rt / 'mod_mark.c'), str(rt / 'mod_journal.c'), str(rt / 'folder_json.c'), str(rt / f'platform/{plat}.c'),
                            str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
            work = Path(tmp) / 'work'
            work.mkdir()
            r = subprocess.run([str(exe), work.as_posix()], capture_output=True, text=True, encoding='utf-8',
                               errors='replace', timeout=300)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
