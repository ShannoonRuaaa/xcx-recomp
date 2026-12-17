"""tools/cheats.py register_leaks: a cheat that leaves a register set that a later cheat of the same file reads.

The cheats of one file share registers within a run (runtime/cheat_vm.c cheat_run), and an opcode 0 adds its offset
register to the address it writes. Max Funds once left the game data pointer in r0, so after a save loaded every
later cheat the interpreter runs (Hover, the item and Skell cheats) wrote its code to the wrong address (#243). The
built-in list must have no such leak; the synthetic cases pin down what counts as one.
"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import cheats  # noqa: E402

LIST = ROOT / 'tools/data/cheats/EC4ED46BBC4A9EBB.txt'
POINTER = ['58000000 01DC1408', '78000000 0001B5CC']   # r0 = [main + 0x1DC1408] + 0x1B5CC, as Max Funds does
CODE_WRITE = '04000000 002414F8 BD40942A'               # an instruction write with offset register 0


def leaks(text):
    return [(a.name, b.name, r) for a, b, r in cheats.register_leaks(cheats.parse(text, 'Test'))]


class BuiltIn(unittest.TestCase):
    def test_no_leaks(self):
        found = cheats.register_leaks(cheats.parse(LIST.read_text(encoding='utf-8'), 'Built-in'))
        self.assertEqual([], [f'r{r:X}: {a.name} -> {b.name}' for a, b, r in found])

    def test_max_funds_clears_r0(self):
        # the list as it was before the fix: Max Funds without its last line leaks r0 into Hover and the item cheats
        text = LIST.read_text(encoding='utf-8').replace('20000000\n40000000 00000000 00000000\n', '20000000\n', 1)
        found = {(a, b) for a, b, r in leaks(text) if r == 0}
        self.assertIn(('Max Funds', 'Hover on ZL, B Up, X Down (on foot)'), found)
        self.assertIn(('Max Funds', 'Change Item Quantity (hold ZL + ZR on an item)'), found)

    def test_a_static_register_has_one_cheat(self):
        # opcode C3 (C3000XXr): static register XX, + 0x80 to store it; they outlive a run and register_leaks does not
        # follow them, so two cheats of the list must not use the same one
        owner = {}
        for c in cheats.parse(LIST.read_text(encoding='utf-8'), 'Built-in'):
            for t, words in cheats.ops(c.words):
                if t == 0xC3:
                    i = words[0] >> 4 & 0x7F
                    self.assertEqual(owner.setdefault(i, c.name), c.name, f'static register {i:X}')
        self.assertEqual(owner, {0: 'Hover in 0.5 m Steps on ZL, B Up, X Down (on foot)'})


class Synthetic(unittest.TestCase):
    def test_left_set(self):
        text = '\n'.join(['[A]', *POINTER, '[B]', CODE_WRITE])
        self.assertEqual([('A', 'B', 0)], leaks(text))

    def test_cleared_at_the_end(self):
        text = '\n'.join(['[A]', *POINTER, '40000000 00000000 00000000', '[B]', CODE_WRITE])
        self.assertEqual([], leaks(text))

    def test_cleared_by_c1(self):
        # C1 in its clear form (x = 3): r0 = 0
        text = '\n'.join(['[A]', *POINTER, 'C1000030', '[B]', CODE_WRITE])
        self.assertEqual([], leaks(text))

    def test_written_inside_a_condition_only(self):
        # B loads r0 only while ZL is held; with ZL up its write uses what A left
        text = '\n'.join(['[A]', *POINTER, '[B]', '80000100', '40000000 00000000 00000000', '20000000', CODE_WRITE])
        self.assertEqual([('A', 'B', 0)], leaks(text))

    def test_written_and_used_inside_one_block(self):
        # B loads r0 and writes with it inside the same button block: its own value, not A's
        text = '\n'.join(['[A]', *POINTER, '[B]', '80000100', '40000000 00000000 00000000', CODE_WRITE, '20000000'])
        self.assertEqual([], leaks(text))

    def test_written_in_the_if_read_in_the_else(self):
        # the Else runs when the block's own load did not
        text = '\n'.join(['[A]', *POINTER, '[B]', '80000100', '40000000 00000000 00000000', '21000000', CODE_WRITE,
                          '20000000'])
        self.assertEqual([('A', 'B', 0)], leaks(text))

    def test_store_form_4_has_no_base(self):
        # A opcode, form 4 (region + offset): the base register (r0) is not used
        text = '\n'.join(['[A]', *POINTER, '[B]', '58010000 047BE280', 'A4100400 00001000'])
        self.assertEqual([], leaks(text))

    def test_cleared_inside_a_condition_only(self):
        # a clear that may not run leaves the register set
        text = '\n'.join(['[A]', *POINTER, '80000100', '40000000 00000000 00000000', '20000000', '[B]', CODE_WRITE])
        self.assertEqual([('A', 'B', 0)], leaks(text))

    def test_set_inside_a_condition(self):
        # a load that only runs when a pointer is set (Max Funds' 1 opcode) still counts
        text = '\n'.join(['[A]', '18060000 01DC1408 00000000 00000000', *POINTER, '20000000', '[B]', CODE_WRITE])
        self.assertEqual([('A', 'B', 0)], leaks(text))

    def test_later_cheat_writes_it_first(self):
        # B loads r0 itself before it uses it: nothing of A's reaches it
        text = '\n'.join(['[A]', *POINTER, '[B]', '40000000 00000000 00000000', CODE_WRITE])
        self.assertEqual([], leaks(text))

    def test_other_register(self):
        # r1 left set by A is read by B's store (A opcode: value register 1, base register F)
        text = '\n'.join(['[A]', '58010000 047BE280', '[B]', '580F0000 047BE288', 'A41F0000'])
        self.assertEqual([('A', 'B', 1)], leaks(text))

    def test_master_runs_first(self):
        # a master code runs before the others whatever its place in the file
        text = '\n'.join(['[B]', CODE_WRITE, '{Master}', *POINTER])
        self.assertEqual([('Master', 'B', 0)], leaks(text))

    def test_move_ignores_the_right_operand(self):
        # 9 opcode, operation 9 (move): rE = rF (Change Item Quantity); its right operand register, r0, is not read
        text = '\n'.join(['[A]', *POINTER, '[B]', '580F0000 047BE288', '989EF000'])
        self.assertEqual([], leaks(text))


if __name__ == '__main__':
    unittest.main()
