"""Which copies of the save are removed (runtime/save_copies.h): the oldest, never the new one or a folder of the player's.
Usage: python tests/save_copies_test.py"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def clang():
    return os.environ.get('XCX_CLANG') or shutil.which('clang')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class SaveCopiesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.exe = Path(cls.tmp.name) / 'check.exe'
        subprocess.run([clang(), '-Wall', '-Wextra', '-Werror', f'-I{ROOT / "runtime"}', str(ROOT / 'tests/save_copies_check.c'),
                        '-o', str(cls.exe)], check=True)

    def gone(self, keep, new, *others):
        r = subprocess.run([str(self.exe), str(keep), new, *others, new], capture_output=True, text=True, check=True)
        return r.stdout.splitlines()

    def test_the_oldest_go(self):
        old = [f'2026010{i}-120000' for i in range(1, 6)]
        self.assertEqual(self.gone(3, '20260106-120000', *old[3:]), [])
        self.assertEqual(self.gone(3, '20260106-120000', *reversed(old)), old[:3])

    def test_the_new_one_stays_when_the_clock_was_set_back(self):
        later = ['20990101-000000', '20990102-000000', '20990103-000000']
        self.assertEqual(self.gone(3, '20260106-120000', *later), later[:1])
        self.assertEqual(self.gone(0, '20260106-120000', *later), later)

    def test_a_folder_of_the_players_stays_and_does_not_count(self):
        own = ['2025 before the boss', '20250101-120000 old', '20250101', '20250101_120000', 'part', '']
        self.assertEqual(self.gone(3, '20260106-120000', *own, '20260101-120000', '20260102-120000'), [])
        self.assertEqual(self.gone(1, '20260106-120000', *own, '20260101-120000'), ['20260101-120000'])


if __name__ == '__main__':
    unittest.main()
