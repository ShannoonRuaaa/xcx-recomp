"""When --mod-catalog opens the catalog (runtime/mod_catalog_ask.h): once, at the title screen, after any other box there.

    python tests/mod_catalog_ask_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_ask_check.c (which includes runtime/mod_catalog_ask.c) with the platform layer for the environment.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mod_catalog_test import ROOT, clang


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class CatalogAskTest(unittest.TestCase):
    def test_when_it_opens(self):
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
            exe = Path(tmp) / ('mod_catalog_ask_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), *flags, '-Wall', '-Wextra', '-Werror', '-c',
                            str(ROOT / 'tests/mod_catalog_ask_check.c'), '-o', str(check)], check=True)
            subprocess.run([clang(), *flags, *stub, str(check), str(rt / f'platform/{plat}.c'),
                            str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8',
                               errors='replace', timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('all good', r.stdout)

    def test_the_window_turns_the_list_on_itself(self):
        """The option opens the window without a look at F1 > Mods, which is what turns the list of mods on otherwise."""
        text = (ROOT / 'runtime/ui/catalog_window.cpp').read_text(encoding='utf-8')
        body = text[text.index('\nvoid catalog_window_show(bool'):]
        self.assertIn('    cat_source_install();', body[:body.index('\n}\n')])


if __name__ == '__main__':
    unittest.main()
