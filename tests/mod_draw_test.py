"""runtime/mod_draw.c through tests/mod_draw_check.c: which mods get a box and why the others don't, that only the library that was
built is loaded, when a mod is asked, one that is stopped, and where the boxes go. No game files.

    python tests/mod_draw_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one)
"""
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXT = 'dll' if os.name == 'nt' else 'so'


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or shutil.which('clang') or ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def sha(b):
    return hashlib.sha256(b).hexdigest()


def make(root, folder, wasm, library=None, **json_more):
    d = root / 'mods' / folder
    d.mkdir(parents=True)
    (d / 'mod.json').write_text(json.dumps({'id': folder, 'draw': 'main.wasm', 'requires': ['mod-rules', 'wasm-draw'], **json_more}))
    if wasm is not None:
        (d / 'main.wasm').write_bytes(wasm)
    if library is not None:
        name = sha(b'key of ' + library) + '.' + EXT
        (root / 'mods-built' / name).write_bytes(library)
        note(root, wasm, {'library': name, 'sha256': sha(library), 'builder': 'this one'})


def note(root, wasm, what):
    (root / 'mods-built' / f'{sha(wasm)}.{EXT}.json').write_text(json.dumps(what))


class ModDraw(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as t:
            root = Path(t)
            (root / 'mods-built').mkdir()
            for folder, letter in (('a', b'a'), ('b', b'b'), ('loops', b'l'), ('old', b'o')):
                make(root, folder, b'wasm ' + letter, letter, **({'logic': {}} if folder == 'a' else {}))
            make(root, 'same-as-a', b'wasm a')
            make(root, 'no-requires', b'1', requires=['mod-rules', 'wasm-mods'])
            make(root, 'bad-name', b'2', draw='../a/main.wasm')
            make(root, 'gone', None)
            make(root, 'not-built', b'3')
            make(root, 'other-library', b'4', b'x')
            (root / 'mods-built' / f'{sha(b"key of x")}.{EXT}').write_bytes(b'a')
            make(root, 'bad-note', b'5')
            note(root, b'5', ['library'])
            make(root, 'far-note', b'6')
            note(root, b'6', {'library': '../' * 21 + 'a.' + EXT, 'sha256': sha(b'a'), 'builder': 'this one'})
            make(root, 'older-builder', b'7', b'y')
            note(root, b'7', {'library': f'{sha(b"key of y")}.{EXT}', 'sha256': sha(b'y'), 'builder': 'another'})
            (root / 'mods' / 'plain').mkdir()
            (root / 'mods' / 'plain' / 'mod.json').write_text('{"id": "plain"}')
            exe = root / 'check.exe'
            env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
            subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical', '-I', ROOT / 'runtime',
                            ROOT / 'tests' / 'mod_draw_check.c', ROOT / 'runtime' / 'sha256.c', '-o', exe], check=True, env=env)
            r = subprocess.run([exe, root.as_posix()], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
