"""runtime/squad_position.c (Party AI Positioning) through tests/squad_position_check.c, on fighters made there. No game files.

    python tests/squad_position_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                            one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import json
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class SquadPosition(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'squad_position'
        work.mkdir(parents=True, exist_ok=True)
        mods = work / 'mods'
        (mods / 'positioning').mkdir(parents=True, exist_ok=True)
        mod = json.loads((ROOT / 'tools/data/builtin-mods/positioning/mod.json').read_text(encoding='utf-8'))   # the one that ships
        mod['card']['back'] = [1]   # "back" elsewhere in the file isn't the list
        (mods / 'positioning' / 'mod.json').write_text(json.dumps(mod), encoding='utf-8')
        # two mods that name the same art: the one that wins counts; the list of the other is past the first 64 KB of its file
        for name, more in (('wins', {'positions': {'side': [2000]}}),
                           ('big', {'x': 'a' * 70000, 'positions': {'back': [2000, 2001]}})):
            (mods / name).mkdir(exist_ok=True)
            (mods / name / 'mod.json').write_text(json.dumps({'id': name, **more}), encoding='utf-8')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            exe = work / ('check.exe' if os.name == 'nt' else 'check')
            r = subprocess.run([cc, '-std=gnu17', opt, '-Wall', '-Werror', '-Wno-unused-function', f'-DMODS_DIR="{mods.as_posix()}"',
                                '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'squad_position_check.c'), '-o', str(exe),
                                *([] if os.name == 'nt' else ['-lm'])], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stderr[-4000:])
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            print(opt, r.stdout.strip())
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
