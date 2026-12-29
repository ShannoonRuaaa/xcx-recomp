"""runtime/battle_spoils.c through tests/battle_spoils_check.c: the mod's switch at the start and on a change, which of the
window's calls the hooks answer, and the panel's list; and the mod's folder: its one text and the pictures the panel draws.
No game files.

    python tests/battle_spoils_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                           one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import json
import os
import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FOLDER = ROOT / 'tools' / 'data' / 'builtin-mods' / 'battle-spoils'


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class BattleSpoils(unittest.TestCase):
    def build_and_run(self, name, runs):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'battle_spoils'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / (name + ('.exe' if os.name == 'nt' else ''))
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opts in runs:
            # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through host.h)
            subprocess.run([cc, *opts, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical',
                            '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / (name + '.c')), '-o', str(exe)],
                           check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=60)
            print(opts[0], r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)

    def test_check(self):
        # another version than 2.0.0 gets no hooks
        self.build_and_run('battle_spoils_check', [(opt, f'-DGAME="{game}"') for opt, game in
                                                   (('-O0', '2.0.0'), ('-O2', '2.0.0'), ('-O2', '1.0.1'))])

    def test_sold_in_the_games_languages(self):
        said = {p.stem: json.loads(p.read_text(encoding='utf-8'))['texts']['sold'] for p in (FOLDER / 'text').glob('*.json')}
        latin = {'en': 'Sold', 'de': 'Verkauft', 'fr': 'Vendu', 'it': 'Venduto', 'es': 'Vendido'}
        self.assertEqual({k: v for k, v in said.items() if v.isascii()}, latin)
        self.assertEqual(sorted(set(said) - set(latin)), ['ja', 'ko', 'zh-Hans', 'zh-Hant'])

    def test_the_settings_page_and_the_code_agree(self):
        """Every option the page has is one the code reads, in its order, and the page's defaults are the code's."""
        code = (ROOT / 'runtime' / 'battle_spoils.c').read_text(encoding='utf-8')
        words = [re.findall(r'"(\w+)"', w) for w in re.findall(r'(?:times|items|gear)\[3\] = \{([^}]*)\}', code)]
        page = json.loads((FOLDER / 'mod.json').read_text(encoding='utf-8'))['settings']
        self.assertEqual([[o['id'] for o in f['options']] for f in page['fields']], words)
        self.assertEqual([(f['id'], f['default']) for f in page['fields']], [('time', 'normal'), ('items', 'all'), ('cards', 'all')])
        keys = {'title'}
        for f in page['fields']:
            self.assertIn(f'choice(mod, "{f["id"]}"', code)
            keys |= {f['id'], f['id'] + '.desc', *(f'{f["id"]}.{o["id"]}' for o in f['options'])}
        self.assertEqual(set(page['text']['zh-Hans']), keys)

    def test_the_panels_pictures(self):
        """Each piece the panel names is in the folder in the parts it draws, and painted from a spec that says so."""
        text = (ROOT / 'runtime' / 'ui' / 'spoils_panel.cpp').read_text(encoding='utf-8')
        pieces = re.findall(r'\{"(spoils_\w+)", UI_BLEND_\w+, (\d)\}', text)
        self.assertEqual(len(pieces), 10)
        want = {name + part + '.png' for name, n in pieces for part in (('',) if n == '1' else ('_l', '_m', '_r'))}
        self.assertEqual({p.name for p in (FOLDER / 'art').iterdir()}, want)
        for name, _ in pieces:
            self.assertIn('mod = "battle-spoils"', (ROOT / 'tools' / 'ui_paint' / 'pieces' / f'{name}.toml').read_text(encoding='utf-8'))
            self.assertFalse(list((ROOT / 'assets' / 'ui').glob(f'{name}*.png')))


if __name__ == '__main__':
    unittest.main()
