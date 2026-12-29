"""The keyboard's way into the F1 menu: every key its pages read is passed on by both window layers, with Ctrl and Shift.

    python tests/menu_keys_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

A page's own test presses Dear ImGui's keys, so a key that the window never passes on works there and not in the game. This one
reads the keys from the pages' sources, then builds tests/menu_keys_check.cpp with runtime/ui/menu_win.cpp (on Windows) and
ui/menu_sdl.cpp and presses each in the window system's own words. No game, window or SDL library.
"""
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from mods_priority_test import ROOT, clangxx

# What ui/menu_sdl.cpp uses of SDL3, with SDL's own numbers for the letters' places
SDL = '''#pragma once
#include <stdint.h>
typedef uint32_t SDL_Keycode;
typedef uint16_t SDL_Keymod;
typedef struct SDL_Window SDL_Window;
enum SDL_Scancode { SDL_SCANCODE_A = 4, SDL_SCANCODE_E = 8, SDL_SCANCODE_M = 16, SDL_SCANCODE_Q = 20, SDL_SCANCODE_Z = 29,
%s, SDL_SCANCODE_COUNT = 512 };
enum { SDL_KMOD_SHIFT = 3, SDL_KMOD_CTRL = 0xc0, SDL_KMOD_ALT = 0x300 };
enum { SDL_BUTTON_LEFT = 1, SDL_BUTTON_MIDDLE, SDL_BUTTON_RIGHT };
enum { %s };
struct SDL_KeyboardEvent { SDL_Scancode scancode; SDL_Keycode key; SDL_Keymod mod; bool repeat; };
struct SDL_Event {
    uint32_t type;
    SDL_KeyboardEvent key;
    struct { const char *text; } text;
    struct { float x, y; } motion, wheel;
    struct { int button; float x, y; } button;
};
SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode, SDL_Keymod, bool);
'''


def keys_read():
    """The keys the menu's sources read, but the pad's: {name: file}."""
    out = {}
    for f in sorted((ROOT / 'runtime/ui').glob('*.cpp')):
        if f.name in ('menu_win.cpp', 'menu_sdl.cpp'):
            continue
        for name in re.findall(r'\bImGuiKey_(\w+)', f.read_text(encoding='utf-8')):
            if not re.match(r'Gamepad|NamedKey|None$|KeypadEnter$', name):   # both layers say Enter for the number pad's
                out.setdefault(name, f.name)
    return out


@unittest.skipUnless(clangxx(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class MenuKeysTest(unittest.TestCase):
    def check(self, *flags, headers=None):
        rt = ROOT / 'runtime'
        im = rt / 'third_party' / 'imgui'
        read = keys_read()
        self.assertGreater(len(read), 15, 'the sources are not read right')
        self.assertIn('F', read)
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / 'vulkan').mkdir()   # ui/menu.h names these
            (tmp / 'vulkan/vulkan.h').write_text(
                '#pragma once\ntypedef void *VkPhysicalDevice, *VkDevice, *VkQueue, *VkCommandBuffer, *VkInstance, *VkImage, *VkImageView, *VkSemaphore;\ntypedef int VkFormat, VkImageLayout;\n', encoding='utf-8')
            if headers:
                (tmp / 'SDL3').mkdir()
                (tmp / 'SDL3/SDL.h').write_text(headers, encoding='utf-8')
            exe = tmp / ('menu_keys_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clangxx(), '-std=gnu++17', '-O0', '-w', *flags, f'-I{tmp}', f'-I{rt}', f'-I{im}',
                            str(ROOT / 'tests/menu_keys_check.cpp'),
                            *[str(im / f'{n}.cpp') for n in ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets')],
                            '-o', str(exe)] + (['-static'] if os.name == 'nt' else []), check=True)
            r = subprocess.run([str(exe), *read], capture_output=True, text=True, encoding='utf-8', timeout=120)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    @unittest.skipUnless(os.name == 'nt', 'window messages are Windows only')
    def test_windows(self):
        self.check('-DWINDOW_MESSAGES')

    def test_sdl(self):
        text = (ROOT / 'runtime/ui/menu_sdl.cpp').read_text(encoding='utf-8') + (ROOT / 'tests/menu_keys_check.cpp').read_text(encoding='utf-8')
        places = sorted(set(re.findall(r'\bSDL_SCANCODE_\w+', text)) - {f'SDL_SCANCODE_{c}' for c in ('A', 'E', 'M', 'Q', 'Z', 'COUNT')})
        events = sorted(set(re.findall(r'\bSDL_EVENT_\w+', text)))
        header = SDL % (', '.join(f'{p} = {100 + i}' for i, p in enumerate(places)), ', '.join(f'{e} = {i + 1}' for i, e in enumerate(events)))
        self.check(headers=header)


if __name__ == '__main__':
    unittest.main()
