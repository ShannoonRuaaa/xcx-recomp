"""Kill Chain (tools/data/builtin-mods/kill-chain): its script is the one its source makes, it asks only for what the build has, and it goes through
the checks a player's PC makes. Its rules are in tests/mod_rules_test.py, its drawing in tests/mod_wasm_test.py, its folder in tests/mod_folders_test.py. No game files.

    python tests/kill_chain_test.py    (XCX_WASM_CC=<zig, the version tools/wasm_mod/make_ours.py names> compiles main.c again and compares every
                                        byte; XCX_REQUIRE_ZIG=1 makes its absence a failure. XCX_CLANG=<clang> for the check of the module)
"""
import json
import os
import re
import shutil
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools' / 'wasm_mod'))
import build_mod   # noqa: E402
import make_ours   # noqa: E402

MOD = ROOT / 'tools/data/builtin-mods/kill-chain'
ZIG = os.environ.get('XCX_WASM_CC', '')


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class KillChain(unittest.TestCase):
    def test_made_of_its_source(self):
        """Every script of ours: main.c and main.wasm are the pair that was made, found without a compiler."""
        self.assertIn('kill-chain', make_ours.ours())
        for mod in make_ours.ours():
            self.assertIsNone(make_ours.stale(mod))

    def test_a_changed_source_is_found(self):
        made = json.loads(make_ours.MADE.read_text(encoding='utf-8'))
        self.assertIn('main.c was changed', make_ours.stale('kill-chain', {'kill-chain': {**made['kill-chain'], 'main.c': '0'}}))
        self.assertIn('not the file', make_ours.stale('kill-chain', {'kill-chain': {**made['kill-chain'], 'main.wasm': '0'}}))
        self.assertIn('not in', make_ours.stale('kill-chain', {}))

    def test_no_compiler(self):
        self.assertFalse(make_ours.is_ours('no-such-zig'))
        self.assertFalse(make_ours.is_ours(sys.executable))

    def test_the_same_bytes_again(self):
        if not (ZIG and make_ours.is_ours(ZIG)):
            if os.environ.get('XCX_REQUIRE_ZIG'):
                self.fail(f'no zig {make_ours.VERSION} (XCX_WASM_CC)')
            self.skipTest(f'no zig {make_ours.VERSION}')
        for mod in make_ours.ours():
            self.assertEqual(make_ours.compiled(mod, ZIG), (make_ours.MODS / mod / 'main.wasm').read_bytes(), mod)

    def test_the_game_takes_the_module(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        self.assertEqual(build_mod.check((MOD / 'main.wasm').read_bytes(), cc)[:4], b'\0asm')

    def test_the_counter_has_the_levels_of_the_rules(self):
        levels = re.search(r'LEVELS\[\] = \{(.*)\};', (MOD / 'main.c').read_text(encoding='utf-8')).group(1)
        m = json.loads((MOD / 'mod.json').read_text(encoding='utf-8'))
        self.assertEqual([[int(a), int(b)] for a, b in re.findall(r'\{(\d+), (\d+)\}', levels)], m['logic']['tables']['levels'])
        gold = [r for r in m['logic']['rules'] if 'feat-add top 1' in r['do']]   # its second record counts at the top level
        self.assertEqual([r['if'] for r in gold], [['event.rank == 1', f"chain >= {m['logic']['tables']['levels'][-1][0]}"]])

    def test_it_names_what_it_needs(self):
        m = json.loads((MOD / 'mod.json').read_text(encoding='utf-8'))
        self.assertEqual((m['id'], m['draw'], m['coop'], m['scope']), ('kill-chain', 'main.wasm', 'local', 'save'))
        self.assertLessEqual({'answer-chest-bonus', 'chest-events', 'mod-rules', 'mod-tutorials', 'wasm-draw', 'wasm-mods'}, set(m['requires']))
        self.assertNotIn('features', m)   # nothing of it is in xcx.exe


if __name__ == '__main__':
    unittest.main()
