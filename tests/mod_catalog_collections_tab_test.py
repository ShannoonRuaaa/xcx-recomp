"""The mod catalog's Collections tab, headless: builds tests/mod_catalog_collections_tab_check.cpp with ImGui and the real model.

    python tests/mod_catalog_collections_tab_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

No game, window or GPU: a pad's buttons, keys and clicks go in, and the check reads the texts ImGui draws (ui_spy, added to a
copy of imgui_draw.cpp).
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from mods_priority_test import ROOT, clangxx

MODEL = ('ui_text.c', 'mod_catalog.c', 'mod_catalog_category.c', 'mod_catalog_query.c', 'mod_catalog_version.c', 'mod_catalog_deps.c',
         'mod_catalog_text.c', 'mod_catalog_saves.c', 'mod_catalog_collections.c', 'mod_catalog_collection_off.c', 'sha256.c',
         'mod_catalog_job.c', 'mod_catalog_need.c', 'mod_catalog_queue.c', 'mod_catalog_many.c', 'mod_zip.c', 'mod_carry_rows.c', 'mod_settings.c', 'platform/common.c')


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class CatalogCollectionsTabTest(unittest.TestCase):
    def test_the_tab(self):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        win = os.name == 'nt'
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            draw = (im / 'imgui_draw.cpp').read_text(encoding='utf-8')
            at = draw.index('void ImDrawList::AddText(ImFont* font, float font_size')
            body = draw.index('    // No need to strlen() here', at)
            draw = ('extern "C" void ui_spy(const char *b, const char *e, float x, float y);\n' + draw[:body] +
                    '    ui_spy(text_begin, text_end, pos.x, pos.y);\n' + draw[body:])
            (tmp / 'draw_spy.cpp').write_text(draw, encoding='utf-8')
            # ui/catalog_covers.h names these; the check loads no picture
            (tmp / 'vulkan').mkdir()
            (tmp / 'vulkan/vulkan.h').write_text(
                '#pragma once\ntypedef void *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer;\n', encoding='utf-8')
            c_files = [rt / name for name in (*MODEL, 'platform/win32.c' if win else 'platform/linux.c')]
            flags = [f'-I{rt}', f'-I{rt / "platform"}']
            if not win:   # linux.c's one SDL call, as tests/mod_catalog_collections_test.py does it
                (tmp / 'SDL3').mkdir()
                (tmp / 'SDL3/SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
                (tmp / 'sdl_stub.c').write_text('#include <SDL3/SDL_clipboard.h>\n'
                                                'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
                c_files.append(tmp / 'sdl_stub.c')
                flags.append(f'-I{tmp}')
            objs = []
            for f in c_files:
                objs.append(str(tmp / (f.name + '.o')))
                subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-w', *flags, '-c', str(f), '-o', objs[-1]], check=True)
            exe = tmp / ('collections_tab_check' + ('.exe' if win else ''))
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', f'-I{rt}', f'-I{im}', f'-I{tmp}',
                            str(ROOT / 'tests/mod_catalog_collections_tab_check.cpp'), str(rt / 'ui/catalog_kit.cpp'), str(rt / 'ui/catalog_saves.cpp'),
                            str(rt / 'ui/menu_look.cpp'), str(im / 'imgui.cpp'), str(tmp / 'draw_spy.cpp'),
                            str(im / 'imgui_tables.cpp'), str(im / 'imgui_widgets.cpp'), *objs, '-o', str(exe)] +
                           (['-static', '-lwinmm', '-lbcrypt'] if win else ['-lpthread', '-lm', '-ldl']), check=True)
            work = tmp / 'work'
            (work / 'pack/collections').mkdir(parents=True)
            r = subprocess.run([str(exe), work.as_posix()], capture_output=True, text=True, encoding='utf-8', timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertTrue(r.stdout.startswith('ok '), r.stdout)


if __name__ == '__main__':
    unittest.main()
