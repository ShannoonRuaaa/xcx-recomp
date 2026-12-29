"""A mod's page in the mod catalog, headless: builds tests/mod_catalog_page_check.cpp with ImGui and runs it.

    python tests/mod_catalog_page_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

No game, window or GPU: a pad's buttons go in, and the check reads the texts ImGui draws (ui_spy, added to a copy of
imgui_draw.cpp).
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mods_priority_test import ROOT, clangxx


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class CatalogPageTest(unittest.TestCase):
    def test_the_page(self):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            draw = (im / 'imgui_draw.cpp').read_text(encoding='utf-8')
            at = draw.index('void ImDrawList::AddText(ImFont* font, float font_size')
            body = draw.index('    // No need to strlen() here', at)
            draw = ('extern "C" void ui_spy(const char *b, const char *e, float x, float y, int in_clip);\n' + draw[:body] +
                    '    ui_spy(text_begin, text_end, pos.x, pos.y, pos.y >= _CmdHeader.ClipRect.y - 1 && pos.y + 10 <= _CmdHeader.ClipRect.w);\n' + draw[body:])
            (tmp / 'draw_spy.cpp').write_text(draw, encoding='utf-8')
            # ui/catalog_covers.h names these; the check loads no picture
            (tmp / 'vulkan').mkdir()
            (tmp / 'vulkan/vulkan.h').write_text(
                '#pragma once\ntypedef void *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer;\ntypedef int VkFormat;\n', encoding='utf-8')
            objs = []
            for name in ('ui_text.c', 'mod_catalog_category.c', 'mod_catalog_query.c', 'mod_catalog_version.c', 'mod_catalog_media.c', 'mod_catalog_card.c', 'mod_catalog_deps.c', 'mod_catalog_text.c',
                         'mod_catalog_lua.c', 'mod_catalog_docs.c'):
                objs.append(str(tmp / (name + '.o')))
                subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-w', f'-I{rt}', '-c', str(rt / name), '-o', objs[-1]],
                               check=True)
            exe = tmp / ('page_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', f'-I{rt}', f'-I{im}', f'-I{tmp}',
                            str(ROOT / 'tests/mod_catalog_page_check.cpp'), str(rt / 'ui/catalog_kit.cpp'), str(rt / 'ui/catalog_attention.cpp'),
                            str(rt / 'ui/catalog_tutorial.cpp'), str(rt / 'ui/menu_look.cpp'), str(im / 'imgui.cpp'), str(tmp / 'draw_spy.cpp'),
                            str(im / 'imgui_tables.cpp'), str(im / 'imgui_widgets.cpp'), *objs, '-o', str(exe)] +
                           (['-static'] if os.name == 'nt' else []), check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, encoding='utf-8', timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue(r.stdout.startswith('ok '), r.stdout)


if __name__ == '__main__':
    unittest.main()
