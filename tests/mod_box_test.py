"""A mod's box as it is painted (runtime/ui/mod_box.cpp), through tests/mod_box_check.cpp with Dear ImGui and no window: turned text keeps
its letters, a bad shape is left out alone and said for its mod, the box cuts what it holds. No game files.

    python tests/mod_box_test.py    (needs clang++: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one)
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
class ModBox(unittest.TestCase):
    def test_check(self):
        im = ROOT / 'runtime' / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            exe = Path(tmp) / 'mod_box_check.exe'
            c = subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-c', ROOT / 'runtime' / 'wasm_draw.c', '-o', Path(tmp) / 'draw.o'], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            c = subprocess.run([clangxx(), '-std=gnu++20', '-O0', '-w', f'-I{im}', f'-I{ROOT / "runtime"}', ROOT / 'tests' / 'mod_box_check.cpp',
                                ROOT / 'runtime' / 'ui' / 'mod_box.cpp', im / 'imgui.cpp', im / 'imgui_draw.cpp', im / 'imgui_tables.cpp',
                                im / 'imgui_widgets.cpp', Path(tmp) / 'draw.o', '-o', exe] + (['-static'] if os.name == 'nt' else []), capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
