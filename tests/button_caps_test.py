"""The button caps in the F1 menu's hints, headless: they follow Button Icon Type, the bindings and the device in use.

    python tests/button_caps_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/button_caps_check.cpp with runtime/ui/button_caps.cpp, menu_look.cpp and ImGui and runs it. No game, window or GPU.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mods_priority_test import ROOT, clangxx


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ButtonCapsTest(unittest.TestCase):
    def test_the_caps_follow_the_button_icon_settings(self):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'vulkan').mkdir()   # ui/game_font.h names these
            (tmp / 'vulkan/vulkan.h').write_text(
                '#pragma once\ntypedef void *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer; typedef int VkFormat;\n', encoding='utf-8')
            exe = tmp / ('button_caps_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', f'-I{rt}', f'-I{im}', f'-I{tmp}',
                            str(ROOT / 'tests/button_caps_check.cpp'), str(rt / 'ui/button_caps.cpp'),
                            str(rt / 'ui/menu_look.cpp'), *[str(im / f'{n}.cpp') for n in
                                                            ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets')],
                            '-o', str(exe)] + (['-static'] if os.name == 'nt' else []), check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
