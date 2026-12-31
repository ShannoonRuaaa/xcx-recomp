"""The restart bar on F1 > Mods: when a restart starts to wait, starts or fails, the page goes to its top once and the
cursor to the bar's button, since the rows that ask for a restart are at the page's end; not when the page just opened.

    python tests/catalog_restart_bar_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/catalog_restart_bar_check.cpp (runtime/ui/catalog_restart.cpp) with ImGui and runs it. No game, window or GPU.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mods_priority_test import ROOT, clangxx


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class RestartBarTest(unittest.TestCase):
    def test_the_answer_is_in_view(self):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:   # Windows may still hold the .exe
            tmp = Path(tmp)
            (tmp / 'vulkan').mkdir()   # ui/catalog_covers.h names these
            (tmp / 'vulkan/vulkan.h').write_text(
                '#pragma once\ntypedef void *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer;\n', encoding='utf-8')
            text = tmp / 'ui_text.o'
            subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-w', f'-I{rt}', '-c', str(rt / 'ui_text.c'),
                            '-o', str(text)], check=True)
            exe = tmp / ('catalog_restart_bar_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', f'-I{rt}', f'-I{im}', f'-I{tmp}',
                            str(ROOT / 'tests/catalog_restart_bar_check.cpp'), str(rt / 'ui/menu_look.cpp'),
                            *[str(im / f'{n}.cpp') for n in ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets')],
                            str(text), '-o', str(exe)] + (['-static'] if os.name == 'nt' else []), check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
