"""runtime/mod_screen.c through tests/mod_screen_check.c: which mods get a row in the game's menu and why the others don't, what of the pad
reaches a page, and that a page that faults, never ends or is left behind gives the menu and the pad back at once. No game files.

    python tests/mod_screen_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one, unless
                                        XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from wasm_draw_test import clang

ROOT = Path(__file__).resolve().parent.parent


class ModScreen(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        needs = ['mod-screens']
        row = {'list': 'intel', 'label': 'A', 'screen': 'main.wasm'}
        mods = {   # the mod.json, and what its .wasm holds: the library mod_screen_check.c plays
            'a': ({'menu': {**row, 'label': '{row}'}, 'requires': needs}, 'a'), 'b': ({'menu': {**row, 'label': '{gone}'}, 'requires': needs}, 'x'),
            'c': ({'menu': row, 'requires': needs}, 'a'), 'no-page': ({'menu': {**row, 'label': 'Plain'}, 'requires': needs}, 'n'), 'none': ({'name': 'No page'}, 'a'),
            'no-file': ({'menu': row, 'requires': needs}, None), 'bad-list': ({'menu': {**row, 'list': 'party'}, 'requires': needs}, 'a'),
            'bad-label': ({'menu': {**row, 'label': ''}, 'requires': needs}, 'a'), 'bad-file': ({'menu': {**row, 'screen': '../a.wasm'}, 'requires': needs}, 'a'),
            'no-needs': ({'menu': row, 'requires': ['wasm-mods']}, 'a'), 'bad-kind': ({'menu': 'main.wasm', 'requires': needs}, 'a')}
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            for name, (manifest, wasm) in mods.items():
                folder = Path(tmp) / 'mods' / name
                folder.mkdir(parents=True)
                (folder / 'mod.json').write_text(json.dumps(manifest))
                if wasm:
                    (folder / 'main.wasm').write_text(wasm)
            exe = Path(tmp) / 'check.exe'
            env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
            subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all', '-fsanitize-trap=undefined',
                            '-I', ROOT / 'runtime', ROOT / 'tests' / 'mod_screen_check.c', '-o', exe], check=True, env=env)
            r = subprocess.run([exe, Path(tmp) / 'mods'], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
