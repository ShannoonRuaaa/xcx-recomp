"""runtime/grass_bend.c: the trail the party leaves in the grass (no game files).

Builds tests/grass_bend_check.c with the trail alone (GRASS_BEND_CORE_ONLY) and runs it, and checks that
runtime/shaders/grass_bend.glsl reads the inputs where grass_bend.c puts them. Needs clang (XCX_CLANG, else clang on
PATH, else MSYS2).
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RT = ROOT / 'runtime'


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class GrassBendTest(unittest.TestCase):
    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_trail(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('grass_bend_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-DGRASS_BEND_CORE_ONLY',
                            f'-I{RT}', str(ROOT / 'tests/grass_bend_check.c'), str(RT / 'grass_bend.c'), '-o', str(exe),
                            *([] if os.name == 'nt' else ['-lm'])], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_shader_layout(self):
        header = (RT / 'grass_bend.h').read_text(encoding='utf-8')
        movers = int(re.search(r'GRASS_BEND_MOVERS = (\d+)', header)[1])
        pieces = int(re.search(r'GRASS_BEND_TRAIL = (\d+)', header)[1])
        base = int(re.search(r'#define SUPPORT_BASE (\d+)u', (RT / 'vk_exec_draw.c').read_text(encoding='utf-8'))[1])
        glsl = (RT / 'shaders/grass_bend.glsl').read_text(encoding='utf-8')
        got = [(n, int(o), int(c or 1)) for o, n, c in
               re.findall(r'layout\(offset = (\d+)\) vec4 (gb_\w+)(?:\[(\d+)\])?;', glsl)]
        self.assertEqual(got, [('gb_push', base, 1), ('gb_mover', base + 16, movers),
                               ('gb_trail_n', base + 16 + 16 * movers, 1),
                               ('gb_trail', base + 32 + 16 * movers, 2 * pieces)])
        self.assertEqual([int(n) for n in re.findall(r'i < (\d+); i\+\+', glsl)], [movers, pieces])


if __name__ == '__main__':
    unittest.main()
