"""A mod's page as it is painted (runtime/ui/screen_page.cpp), through tests/screen_page_check.cpp with Dear ImGui and no window: it is
16:9 in the middle of any picture and cut to it, texts are measured, cut and wrapped, a bad shape is left out
alone. No game files.

    python tests/screen_page_test.py    (needs clang++: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one)
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
from mods_priority_test import clangxx  # noqa: E402


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ScreenPage(unittest.TestCase):
    def test_check(self):
        im = ROOT / 'runtime' / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            exe = Path(tmp) / 'screen_page_check.exe'
            for part in ('wasm_draw', 'wasm_page'):
                c = subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-c', ROOT / 'runtime' / f'{part}.c', '-o', Path(tmp) / f'{part}.o'], capture_output=True, text=True)
                self.assertEqual(c.returncode, 0, c.stderr)
            c = subprocess.run([clangxx(), '-std=gnu++20', '-O0', '-w', f'-I{tmp}', f'-I{im}', f'-I{ROOT / "runtime"}', ROOT / 'tests' / 'screen_page_check.cpp',
                                ROOT / 'runtime' / 'ui' / 'screen_page.cpp', ROOT / 'runtime' / 'ui' / 'mod_box.cpp', im / 'imgui.cpp', im / 'imgui_draw.cpp', im / 'imgui_tables.cpp',
                                im / 'imgui_widgets.cpp', Path(tmp) / 'wasm_draw.o', Path(tmp) / 'wasm_page.o', '-o', exe] + (['-static'] if os.name == 'nt' else []), capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
