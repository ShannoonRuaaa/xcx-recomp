"""The mods folder on F1 > Mods, headless: its path, opening it (or why not), and reading it again when asked, never by itself.

    python tests/mods_folder_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mods_folder_check.cpp with runtime/ui/catalog_folder.cpp and ImGui and runs it. No game, window or GPU.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mods_priority_test import ROOT, clangxx


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModsFolderTest(unittest.TestCase):
    def test_path_open_and_look(self):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'vulkan').mkdir()   # ui/catalog_covers.h names these
            (tmp / 'vulkan/vulkan.h').write_text(
                '#pragma once\ntypedef void *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer;\n', encoding='utf-8')
            text = tmp / 'ui_text.o'
            subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-w', f'-I{rt}', '-c', str(rt / 'ui_text.c'),
                            '-o', str(text)], check=True)
            exe = tmp / ('mods_folder_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', f'-I{rt}', f'-I{im}', f'-I{tmp}',
                            str(ROOT / 'tests/mods_folder_check.cpp'), str(rt / 'ui/catalog_folder.cpp'),
                            *[str(im / f'{n}.cpp') for n in ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets')],
                            str(text), '-o', str(exe)] + (['-static'] if os.name == 'nt' else []), check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
