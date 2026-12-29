"""runtime/mod_tutorials.c through tests/mod_tutorials_check.c: whose tutorial is read, that one opens once in a save and only on a
calm field, a second waits for the first, and a mod turned on in play has its turn. The game's side is simulated. No game files.

    python tests/mod_tutorials_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one, unless
                                           XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from tutorials_test import ROOT, clang


class ModTutorials(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        with tempfile.TemporaryDirectory() as t:
            tmp, rt = Path(t), ROOT / 'runtime'
            for name in ('ours', 'ours-rules', 'rules', 'none', 'starts'):
                (tmp / 'mods' / name).mkdir(parents=True)
                (tmp / 'mods' / name / 'mod.json').write_text(json.dumps({'id': name} | ({} if name == 'none' else {'tutorial': {}}) |
                                                                         ({'features': ['ours']} if name == 'ours' else {})), encoding='utf-8')
            stub = []
            if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_page_test.py does it
                (tmp / 'SDL3').mkdir()
                (tmp / 'SDL3' / 'SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
                (tmp / 'sdl_stub.c').write_text('#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
                stub = [f'-I{tmp}', str(tmp / 'sdl_stub.c')]
            libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
            env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
            exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
            subprocess.run([cc, '-O1', '-std=gnu17', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Wno-bitwise-instead-of-logical',
                            f'-I{rt}', f'-I{rt / "platform"}', *stub, str(ROOT / 'tests' / 'mod_tutorials_check.c'),
                            str(rt / 'platform' / ('win32.c' if os.name == 'nt' else 'linux.c')), str(rt / 'platform' / 'common.c'), *libs, '-o', str(exe)],
                           check=True, env=env)
            r = subprocess.run([str(exe), str(tmp / 'mods')], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
