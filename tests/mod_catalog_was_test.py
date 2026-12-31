"""Setups from before a mod renamed its settings ("was" in mod.json): a profile gives the settings
as the mod has them now, and keeps the names it has.

    python tests/mod_catalog_was_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_was_check.c with the catalog's model, the settings files and the reader of old names. No game needed.
"""
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from mod_catalog_test import ROOT, clang

RT = ROOT / 'runtime'
WAS = {'speed': ['pace', 'rate'], 'mode.fast': ['quick'], 'camera': [{'key': 'free-camera', 'values': {'false': 'fixed', 'true': 'free'}}]}


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class CatalogWasTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = Path(tempfile.mkdtemp(prefix='cat_was_'))
        cls.addClassCleanup(shutil.rmtree, cls.build, ignore_errors=True)
        cls.exe = cls.build / ('check.exe' if os.name == 'nt' else 'check')
        plat, libs, stub, san = 'win32', ['-lwinmm', '-lbcrypt'], [], []
        if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_page_test.py does it
            plat, libs, san = 'linux', ['-lpthread', '-lm', '-ldl'], ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
            (cls.build / 'SDL3').mkdir()
            (cls.build / 'SDL3/SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (cls.build / 'stub.c').write_text('#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = [f'-I{cls.build}', str(cls.build / 'stub.c')]
        flags = [clang(), '-O1', *san, f'-I{RT}', f'-I{RT / "platform"}']
        check = cls.build / 'check.o'
        subprocess.run([*flags, '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-c', str(ROOT / 'tests/mod_catalog_was_check.c'), '-o', str(check)], check=True)
        rest = ('mod_catalog_text.c', 'mod_was.c', 'folder_json.c', 'sha256.c', 'mod_zip.c', 'mod_carry_rows.c',
                'mod_settings.c', f'platform/{plat}.c', 'platform/common.c')
        subprocess.run([*flags, '-w', str(check), *stub, *[str(RT / f) for f in rest], *libs, '-o', str(cls.exe)], check=True)

    def use(self, settings, was=WAS):
        """({key: value} the apply would set, how many could not be) with each setting once and the setup unchanged"""
        with tempfile.TemporaryDirectory(dir=self.build) as tmp:
            tmp = Path(tmp)
            (tmp / 'mods/tailwind').mkdir(parents=True)
            (tmp / 'mod-settings').mkdir()
            (tmp / 'mods/tailwind/mod.json').write_text(json.dumps({'id': 'tailwind', 'was': {'settings': was}} if was else {'id': 'tailwind'}))
            file = tmp / 'old.json'
            setup = {'format': 1, 'name': 'Old', 'mods': [{'id': 'tailwind', 'on': True, 'settings': settings}]}
            file.write_text(json.dumps(setup))
            r = subprocess.run([str(self.exe), str(tmp / 'mods'), str(tmp / 'mod-settings'), str(file)], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        lines = [x.split(' ') for x in r.stdout.splitlines()]
        sets = [x[1:] for x in lines if x[0] == 'set']
        self.assertEqual(sorted(sets), sorted([x[1], x[3]] for x in lines if x[0] == 'diff'), 'the diff says what the apply does')
        self.assertEqual(len(dict(sets)), len(sets))
        self.assertIn(['same', '1'], lines)
        return dict(sets), int(next(x[1] for x in lines if x[0] == 'failed'))

    def test_old_names(self):
        old = {'pace': 'i:3', 'mode': 'e:quick', 'free-camera': 'b:1', 'on': 'b:0'}
        self.assertEqual(self.use(old), ({'speed': 'i:3', 'mode': 'e:fast', 'camera': 'e:free', 'on': 'b:0'}, 0))

    def test_without_old_names_they_are_gone(self):
        self.assertEqual(self.use({'pace': 'i:3', 'on': 'b:0'}, was=None), ({'on': 'b:0'}, 1))

    def test_todays_names_need_no_old_ones(self):
        self.assertEqual(self.use({'speed': 'i:3', 'mode': 'e:fast'}), ({'speed': 'i:3', 'mode': 'e:fast'}, 0))

    def test_which_name_wins(self):
        self.assertEqual(self.use({'pace': 'i:3', 'speed': 'i:7', 'rate': 'i:1'}), ({'speed': 'i:7'}, 0))
        self.assertEqual(self.use({'rate': 'i:1', 'pace': 'i:3'}), ({'speed': 'i:3'}, 0))
        self.assertEqual(self.use({'pace': 'i:3', 'rate': 'i:1'}), ({'speed': 'i:3'}, 0))
        self.assertEqual(self.use({'rate': 'i:1'}), ({'speed': 'i:1'}, 0))

    def test_a_value_without_a_place_is_said(self):
        self.assertEqual(self.use({'pace': 'e:three', 'on': 'b:0'}), ({'on': 'b:0'}, 1))
        self.assertEqual(self.use({'nothing': 'i:3', 'pace': 'i:3'}), ({'speed': 'i:3'}, 1))

    def test_range_and_split(self):
        self.assertEqual(self.use({'pace': 'i:99'}), ({'speed': 'i:10'}, 0))
        self.assertEqual(self.use({'speed': 'i:-4'}, was={'speed': ['speed']}), ({'speed': 'i:0'}, 0))
        both = {'camera': [{'key': 'look', 'values': {'true': 'free'}}], 'on': ['look']}
        self.assertEqual(self.use({'look': 'b:0'}, was={**both, 'camera': [{'key': 'look', 'values': {'false': 'free'}}]}),
                         ({'camera': 'e:free', 'on': 'b:0'}, 0))


if __name__ == '__main__':
    unittest.main()
