"""runtime/mod_catalog_running.c through tests/mod_catalog_running_check.c: whether a mod in the catalog's Cheats category
runs, which keeps achievement unlocks as Casual (runtime/achievements.c), or one that is not for co-op, which keeps this
game out of every room (runtime/online_route.c). A first and a second category, off, left out by
the loader, waiting for the next start, turned off after the start, script mods and those switched in play, and that polling
reads no file. No game files.

    python tests/mod_catalog_running_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips
                                                without one, unless XCX_REQUIRE_CLANG=1 makes that a failure)
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod_catalog_card_test as card_test   # noqa: E402

ROOT = card_test.ROOT


class ModCatalogCheats(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = card_test.clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                raise RuntimeError('no clang (XCX_CLANG)')
            raise unittest.SkipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')
        cls.build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.build.cleanup)
        cls.exe = Path(cls.build.name) / ('check.exe' if os.name == 'nt' else 'check')
        rt = ROOT / 'runtime'
        subprocess.run([cc, '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Wno-missing-field-initializers',
                        '-Wno-bitwise-instead-of-logical', '-Werror=implicit-function-declaration', '-D_CRT_SECURE_NO_WARNINGS',
                        f'-I{rt}', str(ROOT / 'tests/mod_catalog_running_check.c'),
                        *[str(rt / f) for f in ('mod_catalog_running.c', 'mod_catalog_known.c', 'mod_catalog_card.c', 'mod_catalog_category.c', 'mod_catalog_query.c',
                                                'mod_catalog_paths.c', 'mod_catalog_version.c')],
                        '-o', str(cls.exe)], check=True)

    def check(self, what):
        r = subprocess.run([str(self.exe), what], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_cards(self):
        self.check('cards')

    def test_game_file_mods(self):
        self.check('data')

    def test_switched_on_during_play(self):
        self.check('waits')

    def test_lua_mods(self):
        self.check('lua')

    def test_lua_mod_not_started(self):
        self.check('lua-off')

    def test_scripts_started_and_stopped_in_play(self):
        self.check('lua-play')

    def test_a_card_that_cant_be_read(self):
        self.check('unread')

    def test_not_for_coop(self):
        for what in ('coop', 'coop-in-play', 'coop-waits', 'coop-lua', 'coop-lua-waits', 'coop-known', 'coop-by-hand', 'coop-unread'):
            with self.subTest(what):
                self.check(what)


if __name__ == '__main__':
    unittest.main()
