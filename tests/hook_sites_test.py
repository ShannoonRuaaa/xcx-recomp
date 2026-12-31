"""The generator's hook modules (recomp/mod_state.py, recomp/regions.py, recomp/render_lists.py): every site a hook changes
is checked, and a patch that would drop a hook is refused (recomp/hook_checks.py, tools/cheats.py).

A hook module adds C at chosen addresses of one build. Its verified() compares an instruction word at each listed
address with the build's, so a hook on a moved or different instruction stops the generation instead of running.
These tests need no game files: a stand-in module answers each listed word, and every address a module's tables name
is asked for hook code; each address that gets some must be in the module's WORDS (for an entry hook: the function's
first instruction).
"""
import re
import sys
import unittest
from pathlib import Path
from types import ModuleType, SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'recomp'))

import avatar_beard  # noqa: E402
import avatar_hair  # noqa: E402
import battle_results  # noqa: E402
import battle_spoils  # noqa: E402
import dev_warp  # noqa: E402
import field  # noqa: E402
import battle_music  # noqa: E402
import stack_size  # noqa: E402
import squad_position  # noqa: E402
import cloth_step  # noqa: E402
import file_cancel  # noqa: E402
import grass_empty  # noqa: E402
import hook_checks  # noqa: E402
import render_lists  # noqa: E402
import mod_state  # noqa: E402
import enemy_index  # noqa: E402
import layout_files  # noqa: E402
import native_ui  # noqa: E402
import regions  # noqa: E402
import romfs_mods  # noqa: E402
import coop_hooks  # noqa: E402
import session_test  # noqa: E402
import tutorials  # noqa: E402

BASE = 0x7000000000


class FakeNso:
    def __init__(self, hooks):
        self.build_id = hooks.BUILD
        self.source_sha256 = hooks.SHA256


class FakeModule:
    """The verified build as far as a hook module looks: its identity and the listed words."""

    def __init__(self, hooks, words=None, name='main'):
        self.name, self.base, self.nso = name, BASE, FakeNso(hooks)
        self.words = dict(hooks.WORDS if words is None else words)

    def word(self, address):
        return self.words.get(address - BASE, 0xD503201F)   # nop where the module lists nothing


def addresses(hooks):
    """Every main offset a hook module's tables name (ints, dict keys and values, tuple items)."""
    found = set()

    def walk(v):
        if isinstance(v, bool):
            return
        if isinstance(v, int) and 0x1000 <= v < 0x2000000:
            found.add(v)
        elif isinstance(v, dict):
            for k, x in v.items():
                walk(k)
                walk(x)
        elif isinstance(v, (tuple, list, set, frozenset)):
            for x in v:
                walk(x)
    for name, v in vars(hooks).items():
        if name.isupper():
            walk(v)
    return found


class HookSites(unittest.TestCase):
    def check(self, hooks):
        mod = FakeModule(hooks)
        self.assertTrue(hooks.verified(mod))
        hooked = set()
        for a in addresses(hooks):
            entry_hook = hasattr(hooks, 'entry') and hooks.entry(mod, BASE + a)
            if entry_hook or (hasattr(hooks, 'after') and hooks.after(mod, BASE + a)):
                hooked.add(a)
            if hasattr(hooks, 'call'):
                w = hooks.WORDS.get(a)
                if w is not None and w >> 26 == 0x25:   # bl: the target it encodes
                    imm = w & 0x3FFFFFF
                    target = BASE + a + 4 * (imm - (1 << 26) if imm >> 25 else imm)
                else:
                    target = BASE + 0x100000
                try:
                    if hooks.call(mod, BASE + a, target):
                        hooked.add(a)
                except AssertionError:   # a call hook for another target: still a hooked site
                    hooked.add(a)
        self.assertTrue(hooked)
        unchecked = sorted(hex(a) for a in hooked - set(hooks.WORDS))
        self.assertEqual(unchecked, [], f'{hooks.__name__}: hooked sites without an expected instruction word')

    def mismatch(self, hooks):
        # any listed word that differs stops the generation; another build is left alone
        a = sorted(hooks.WORDS)[0]
        with self.assertRaises(ValueError):
            hooks.verified(FakeModule(hooks, {**hooks.WORDS, a: hooks.WORDS[a] ^ 1}))
        other = FakeModule(hooks)
        other.nso.build_id = '0' * 40
        self.assertFalse(hooks.verified(other))
        self.assertFalse(hooks.verified(FakeModule(hooks, name='subsdk0')))

    def test_avatar_hair(self):
        self.check(avatar_hair)
        self.mismatch(avatar_hair)
        self.refuses(avatar_hair, avatar_hair.WORDS)
        for site in (avatar_hair.AVT_READER, avatar_hair.ITEMS_DONE, avatar_hair.IBIND):   # an entry and two after sites
            self.assertIn(f'{site:#x}', hook_checks.refusal({site}))

    def test_avatar_beard(self):
        self.check(avatar_beard)
        self.mismatch(avatar_beard)
        self.refuses(avatar_beard, avatar_beard.WORDS)
        self.assertIn(f'{avatar_beard.LOADED:#x}', hook_checks.refusal({avatar_beard.LOADED}))

    def test_stack_size(self):
        self.check(stack_size)
        self.mismatch(stack_size)
        self.refuses(stack_size, stack_size.WORDS)
        self.assertIn(f'{stack_size.ADD_CHECK:#x}', hook_checks.refusal({stack_size.ADD_CHECK}))   # the compares too

    def test_cloth_step(self):
        self.check(cloth_step)
        self.mismatch(cloth_step)
        self.refuses(cloth_step, {*cloth_step.WORDS, *cloth_step.REPLACED})
        self.assertIn(f'{cloth_step.ENTRY:#x}', hook_checks.refusal({cloth_step.ENTRY}))
        self.assertIn(f'{0x26e178:#x}', hook_checks.refusal({0x26e178}))
        self.assertIn(f'{0x26dcd8:#x}', hook_checks.refusal({0x26dcd8}))
        self.assertIn(f'{0x266b28:#x}', hook_checks.refusal({0x266b28}))
        mod = FakeModule(cloth_step)
        self.assertEqual(cloth_step.entry(mod, BASE + cloth_step.ENTRY), cloth_step.HOOK)
        self.assertEqual(cloth_step.entry(mod, BASE + cloth_step.ENTRY + 4), '')

    def test_grass_empty(self):
        self.check(grass_empty)
        self.mismatch(grass_empty)
        self.refuses(grass_empty, {*grass_empty.WORDS, *(a for r in grass_empty.COPIED for a in r)})
        self.assertIn(f'{grass_empty.MISS:#x}', hook_checks.refusal({grass_empty.MISS}))
        mod = FakeModule(grass_empty)
        entry, end = BASE + grass_empty.ENTRY, BASE + grass_empty.MISS + 0x200
        self.assertEqual(grass_empty.edges(mod, entry, end),
                         tuple((BASE + a, BASE + b) for a, b in grass_empty.JUMPS))
        self.assertEqual(grass_empty.edges(mod, entry + 4, end), ())   # another function
        with self.assertRaises(ValueError):   # the loader cut short: a jump would leave the function
            grass_empty.edges(mod, entry, BASE + grass_empty.LOOP)
        for site in (grass_empty.BOUNDS, grass_empty.MISS):   # an empty block's slots, the probing one too: no marker
            hook = grass_empty.after(mod, BASE + site)
            self.assertIn(grass_empty.NEXT_RELOAD, hook)
            self.assertIn(f'goto L_{BASE + grass_empty.NEXT:x};', hook)
        self.assertIn(f'goto L_{BASE + grass_empty.LOOP:x};', grass_empty.after(mod, BASE + grass_empty.HIT))

    def test_battle_results(self):
        self.check(battle_results)
        self.mismatch(battle_results)

    def test_battle_spoils(self):
        self.check(battle_spoils)
        self.mismatch(battle_spoils)

    def test_field(self):
        self.check(field)
        self.mismatch(field)
        self.refuses(field, field.AFTER)
        # the cheats we ship rewrite the words before the site, and all of them still build
        rewritten = re.findall(r'(?m)^04000000 ([0-9A-F]{8}) ', (ROOT / 'tools/data/cheats/EC4ED46BBC4A9EBB.txt').read_text(encoding='utf-8'))
        self.assertIn('00084C44', rewritten)
        self.assertFalse(set(field.AFTER) & {int(a, 16) for a in rewritten})

    def test_dev_warp(self):
        self.check(dev_warp)
        self.mismatch(dev_warp)
        self.refuses(dev_warp, dev_warp.HOOKS)
        mod = FakeModule(dev_warp)
        self.assertEqual(dev_warp.entry(mod, BASE + dev_warp.FRAME), 'rt_dev_warp_frame(c);')
        self.assertEqual(dev_warp.entry(mod, BASE + dev_warp.CONSOLE), 'rt_dev_console_command(c);')
        self.assertEqual(dev_warp.entry(mod, BASE + dev_warp.LOAD_STEP), 'rt_dev_state_load(c);')
        self.assertEqual(dev_warp.entry(mod, BASE + dev_warp.CONSOLE + 4), '')

    def test_dev_warp_hooks_are_defined_and_the_console_line_is_a_test_line(self):
        """Each function the hooks call is defined in runtime/ (a typo would only fail at link time, in a full build), and
        the console's log line sits behind TEST_HOOKS_ON(), says the same thing a plan waits on, and has no game text."""
        text = (ROOT / 'runtime' / 'dev_warp.c').read_text(encoding='utf-8')
        state = (ROOT / 'runtime' / 'dev_state.c').read_text(encoding='utf-8')   # the load step's hook
        header = (ROOT / 'runtime' / 'cpu.h').read_text(encoding='utf-8')
        for hook in dev_warp.HOOKS.values():
            name = re.match(r'(\w+)\(c\);', hook).group(1)
            self.assertRegex(text + state, rf'(?m)^void {name}\(Cpu \*c\) \{{', name)
            self.assertIn(f'void {name}(Cpu *c);', header, name)
        body = text.split('void rt_dev_console_command(Cpu *c) {')[1].split('\n}\n')[0]
        self.assertRegex(body, r'^\s*if \(!TEST_HOOKS_ON\(\)\) return;')   # first: nothing else runs while the hooks are off
        self.assertEqual(re.findall(r'rt_log\("([^"]*)"', body), ['screen: barracks console opened'])
        self.assertIn('LD16(c->x[0] + 0x66) != 0) return;', body)   # one line per open: the command's first call only

    def test_battle_music(self):
        self.check(battle_music)
        self.mismatch(battle_music)

    def test_squad_position(self):
        self.check(squad_position)
        self.mismatch(squad_position)

    def test_file_cancel(self):
        self.check(file_cancel)
        self.mismatch(file_cancel)

    def test_mod_state(self):
        self.check(mod_state)
        self.mismatch(mod_state)

    def test_regions(self):
        self.check(regions)
        self.mismatch(regions)

    def test_session_test(self):
        self.check(session_test)
        self.mismatch(session_test)

    def test_tutorials(self):
        self.check(tutorials)
        self.mismatch(tutorials)
        self.refuses(tutorials, tutorials.WORDS)
        self.assertIn(f'{tutorials.OPEN_LIST:#x}', hook_checks.refusal({tutorials.OPEN_LIST}))

    def test_session_test_patch_guard(self):
        # a patch on the session test's first instruction would drop the hook; one elsewhere is fine
        table = SimpleNamespace(sites={'main': {session_test.SESSION_TEST: None}})
        with self.assertRaises(ValueError):
            session_test.validate_patches(table)
        self.assertIsNotNone(hook_checks.refusal([session_test.SESSION_TEST]))
        session_test.validate_patches(SimpleNamespace(sites={'main': {session_test.SESSION_TEST + 4: None}}))
        # the same for "connected?"
        with self.assertRaises(ValueError):
            session_test.validate_patches(SimpleNamespace(sites={'main': {session_test.CONNECTED: None}}))
        self.assertIn(f'{session_test.CONNECTED:#x}', hook_checks.refusal([session_test.CONNECTED]))
        session_test.validate_patches(SimpleNamespace(sites={'main': {session_test.CONNECTED + 4: None}}))

    def test_coop_hooks(self):
        self.check(coop_hooks)
        self.mismatch(coop_hooks)

    def test_coop_hooks_patch_guard(self):
        for site in [*coop_hooks.HOOKS, *coop_hooks.CALLS]:
            with self.assertRaises(ValueError):
                coop_hooks.validate_patches(SimpleNamespace(sites={'main': {site: None}}))
            self.assertIsNotNone(hook_checks.refusal([site]))
        coop_hooks.validate_patches(SimpleNamespace(sites={'main': {coop_hooks.UPDATE_CALL + 4: None}}))

    def test_coop_hooks_call(self):
        mod = SimpleNamespace(base=0x7000000000)
        site, target = mod.base + coop_hooks.UPDATE_CALL, mod.base + coop_hooks.UPDATE_TARGET
        self.assertEqual(coop_hooks.call(mod, site, target),
                         f'f_{target:x}(c); rt_coop_controller_update(c, c->x[19]);')
        self.assertIsNone(coop_hooks.call(mod, site + 4, target))
        for off, to in coop_hooks.LEFT_CALLS.items():
            self.assertEqual(coop_hooks.call(mod, mod.base + off, mod.base + to),
                             f'rt_coop_start_left(c); f_{mod.base + to:x}(c);')
        over = mod.base + coop_hooks.OVER_TARGET
        self.assertEqual(coop_hooks.call(mod, mod.base + coop_hooks.OVER_CALL, over),
                         f'if (!rt_coop_start_over(c)) f_{over:x}(c);')
        asked, end = mod.base + coop_hooks.ASKED_TARGET, mod.base + coop_hooks.END_TARGET
        self.assertEqual(coop_hooks.call(mod, mod.base + coop_hooks.ASKED_CALL, asked),
                         f'f_{asked:x}(c); rt_coop_spoils_asked(c);')
        self.assertEqual(coop_hooks.call(mod, mod.base + coop_hooks.END_CALL, end),
                         f'if (!rt_coop_battle_over(c)) f_{end:x}(c);')
        to = mod.base + coop_hooks.TO_TARGET
        self.assertEqual(coop_hooks.call(mod, mod.base + coop_hooks.TO_CALL, to),
                         f'f_{to:x}(c); rt_coop_record_station(c);')
        clear = mod.base + coop_hooks.CLEAR_TARGET
        self.assertEqual(coop_hooks.call(mod, mod.base + coop_hooks.CLEAR_CALL, clear),
                         f'rt_coop_spoils_closing(c); f_{clear:x}(c);')
        pause = mod.base + coop_hooks.SPOILS_TARGET
        for off in (coop_hooks.SPOILS_HOLD, coop_hooks.SPOILS_RELEASE):
            self.assertEqual(coop_hooks.call(mod, mod.base + off, pause),
                             f'if (!rt_coop_spoils_hold(c)) f_{pause:x}(c);')

    def test_regions_patch_guard(self):
        # a patch on any hooked site (a checked word, an entry, an after site, a hooked call) stops the generation
        class Table:
            def __init__(self, *offsets):
                self.sites = {'main': {o: None for o in offsets}}
        for off in (regions.SITE, regions.SEG_INIT, sorted(regions.SLOT_SITES)[0], sorted(regions.LOOP_SKIPS)[0],
                    sorted(regions.INTEL_COUNT_STORES)[0], regions.INTEL_FILL_CALL, regions.SET_LOAD,
                    regions.SET_ENTRIES[0], regions.SET_CURRENT_CALLS[0], regions.SET_ROW_CALLS[0], regions.BOOK_LIST,
                    regions.PANE_UI2_CALLS[0], regions.PANE_INDEX_CALLS[0],
                    regions.BOOK_MATCH, regions.BOOK_ZONE, regions.BOOK_LABEL):
            with self.assertRaises(ValueError, msg=hex(off)):
                regions.validate_patches(Table(off))
        regions.validate_patches(Table(0x100))   # elsewhere: fine
        regions.validate_patches(Table())

    def refuses(self, hooks, offsets):
        # a patch there would drop or break the hook: refused, naming the site
        hooks.validate_patches(SimpleNamespace(sites={'main': {0x1234: None}}))
        for off in sorted(offsets):
            hooks.validate_patches(SimpleNamespace(sites={'subsdk0': {off: None}}))
            with self.assertRaisesRegex(ValueError, rf'main\+{off:#x}'):
                hooks.validate_patches(SimpleNamespace(sites={'main': {off: None}}))

    def test_mod_state_refuses_patch_on_after_sites(self):
        self.refuses(mod_state, {*mod_state.AFTER, mod_state.CLAIM_STORE})
        # the entry hooks stay in front of a patched first instruction, so cheats there keep working
        mod_state.validate_patches(SimpleNamespace(sites={'main': dict.fromkeys(mod_state.ENTRIES)}))

    def test_romfs_mods_refuses_patch_on_list_loads(self):
        self.refuses(romfs_mods, romfs_mods.LISTS)

    def test_a_refused_cheat_is_left_out_alone(self):
        # tools/cheats.py itself; nso.py imports lz4, which this does not use and the runner does not have
        try:
            import lz4.block  # noqa: F401
        except ImportError:
            sys.modules['lz4'], sys.modules['lz4.block'] = ModuleType('lz4'), ModuleType('lz4.block')
        sys.path.insert(0, str(ROOT / 'tools'))
        import cheats
        bad, claim = cheats.Cheat('bad', False, 1), 0x561f78
        for kind, sites, states in (('code', {claim: [0]}, []), ('key', {claim: [0]}, []),
                                    ('mixed', {}, [{0x1234: [0]}, {claim: [0]}])):
            bad.kind, bad.sites, bad.states, bad.buttons, bad.writes = kind, sites, states, 4, {claim: 0}
            cheats.leave_out_refused(bad)
            self.assertEqual((bad.kind, bad.sites, bad.states, bad.buttons, bad.writes), ('unsupported', {}, [], 0, {}))
            self.assertIn(f'{claim:#x}', bad.note)
        good = cheats.Cheat('good', False, 1)
        good.kind, good.sites = 'code', {mod_state.FLAG_GET: [0]}
        cheats.leave_out_refused(good)
        self.assertEqual((good.kind, good.sites), ('code', {mod_state.FLAG_GET: [0]}))
        main = (ROOT / 'tools' / 'cheats.py').read_text(encoding='utf-8').split('def main()')[1]
        self.assertRegex(main, r'(?ms)^ +classify\(m, c, shared\)$.*?^ +leave_out_refused\(c\)$.*?sites\.append')   # before its sites are written

    def test_every_check_is_known_to_gen_and_hook_checks(self):
        self.assertIsNone(hook_checks.refusal({0x1234}))
        self.assertIsNone(hook_checks.refusal(set()))
        for off in (*mod_state.AFTER, *romfs_mods.LISTS):
            self.assertIn(f'{off:#x}', hook_checks.refusal({0x1234, off}))
        # every hook module with the check is called by gen.py and known to tools/cheats.py
        gen = (ROOT / 'recomp' / 'gen.py').read_text(encoding='utf-8')
        known = {m.__name__ for m in hook_checks.MODULES}
        for p in sorted((ROOT / 'recomp').glob('*.py')):
            if 'def validate_patches(table)' in p.read_text(encoding='utf-8'):
                self.assertIn(p.stem, known, 'recomp/hook_checks.py MODULES')
                self.assertIn(f'{p.stem}.validate_patches(table)', gen, 'recomp/gen.py main')

    def test_native_ui(self):
        self.check(native_ui)
        self.mismatch(native_ui)
        # each hooked entry and each guarded call is a checked word, and a patch on any of them is refused
        for _, _, entry, caller in native_ui.HOOKS:
            self.assertIn(entry, native_ui.WORDS)
            self.assertIn(caller - 4, native_ui.WORDS)
        self.assertIn(native_ui.SQUAD_INPUT_ONLINE - 4, native_ui.WORDS)
        # the busy window's on and off, called by the squad state hook. Their first word is the same as the next accessor's, so each
        # is checked with its tail branch too, and the branch must go where that function's method is (not the other one's)
        def branch(at, target):
            return 0x14000000 | (((target - at) >> 2) & 0x3ffffff)
        for fn, tail, method in ((0x40f1dc, 0x40f1e8, 0x9291e4), (0x40f1ec, 0x40f1f8, 0x929340)):
            self.assertIn(fn, native_ui.WORDS)
            self.assertEqual(native_ui.WORDS[tail], branch(tail, method), f'main+{tail:#x}')
        self.assertNotEqual(native_ui.WORDS[0x40f1e8], native_ui.WORDS[0x40f1f8])
        self.refuses(native_ui, native_ui.WORDS)

    def test_render_lists(self):
        self.check(render_lists)
        self.mismatch(render_lists)

    def test_layout_files(self):
        self.check(layout_files)
        self.mismatch(layout_files)
        self.refuses(layout_files, layout_files.HOOKS)

    def test_enemy_index(self):
        self.check(enemy_index)
        self.mismatch(enemy_index)
        self.refuses(enemy_index, enemy_index.WORDS)


if __name__ == '__main__':
    unittest.main()
