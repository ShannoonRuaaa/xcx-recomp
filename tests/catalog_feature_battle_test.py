"""Target Lines and Battle Spoils in the list of mods (runtime/catalog_feature_target_lines.c, catalog_feature_battle_spoils.c).
Both are mods with a folder; their declarations only say whether the code can run: greyed on other game builds.

    python tests/catalog_feature_battle_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from mod_catalog_card_test import ROOT, clang   # noqa: E402

FILES = ['runtime/catalog_feature_target_lines.c', 'runtime/catalog_feature_battle_spoils.c']


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class CatalogFeatureBattleTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('check' + ('.exe' if os.name == 'nt' else ''))
            rt = ROOT / 'runtime'
            subprocess.run([clang(), '-O1', f'-I{rt}', f'-I{rt / "platform"}', '-Wall', '-Wextra', '-Werror', 
                            '-Wno-bitwise-instead-of-logical', *([] if os.name == 'nt' else ['-D__builtin_cpu_supports(feature)=0']),
                            str(ROOT / 'tests/catalog_feature_battle_check.c'), *[str(ROOT / f) for f in FILES],
                            '-o', str(exe)], check=True)
            cls.out = subprocess.run([str(exe), 'target-lines', 'battle-spoils', 'no-such-mod'], capture_output=True, text=True,
                                     check=True, timeout=30).stdout

    def test_greyed_on_other_game_builds(self):
        self.assertEqual(self.out.split('\n'), [
            'target-lines hooks=1 0 ', 'target-lines hooks=0 2 needs 2.0.0',
            'battle-spoils hooks=1 0 ', 'battle-spoils hooks=0 2 needs 2.0.0', ''])


if __name__ == '__main__':
    unittest.main()
