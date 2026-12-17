"""The Cheats tab's group rows (runtime/ui/menu.cpp kCheatGroups) against the built-in cheat list.

Each group row stands for cheats of tools/data/cheats/EC4ED46BBC4A9EBB.txt by name, so a renamed cheat would bring its
own row back silently. The group's row is drawn where its first cheat is, so the cheats come in list order and next to
each other, and no cheat is in two groups.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MENU = ROOT / 'runtime' / 'ui' / 'menu.cpp'
CHEATS = ROOT / 'tools' / 'data' / 'cheats' / 'EC4ED46BBC4A9EBB.txt'
TEXT = ROOT / 'runtime' / 'ui_text.c'


def groups():
    src = MENU.read_text(encoding='utf-8')
    table = re.search(r'kCheatGroups\[\] = \{(.*?)\n\};', src, re.S).group(1)
    out = []
    for m in re.finditer(r'\{"([^"]+)", (UI_\w+),\s*\{(.*?)\}\}', table, re.S):
        choices = re.findall(r'\{"([^"]+)", "([^"]+)"', m.group(3))
        out.append((m.group(1), m.group(2), choices))
    return out


def tables():
    """The bodies of runtime/ui_text.c's full tables, by name: English, Russian and Simplified Chinese."""
    src = TEXT.read_text(encoding='utf-8')
    out = {}
    for name in ('text_en', 'text_ru', 'text_zh_hans'):
        m = re.search(r'static const char \*const ' + name + r'\[UI_TEXT_COUNT\] = \{(.*?)\n\};', src, re.S)
        assert m, f'{name} not found in {TEXT}'
        out[name] = m.group(1)
    return out


def sections():
    """The cheat list's [Name] sections in order, labels and notes included."""
    return re.findall(r'^\[(.+)\]\s*$', CHEATS.read_text(encoding='utf-8'), re.M)


class Groups(unittest.TestCase):
    def test_table_parses(self):
        self.assertEqual(len(groups()), 11)
        for label, _, choices in groups():
            self.assertGreater(len(choices), 1, label)
            self.assertLessEqual(len(choices), 12, label)   # CHEAT_GROUP_MAX

    def test_names_in_the_cheat_list(self):
        names = set(sections())
        for label, _, choices in groups():
            for cheat, _ in choices:
                self.assertIn(cheat, names, f'{label}: {cheat}')

    def test_list_order_and_next_to_each_other(self):
        order = sections()
        for label, _, choices in groups():
            at = [order.index(cheat) for cheat, _ in choices]
            self.assertEqual(at, list(range(at[0], at[0] + len(at))), label)

    def test_no_cheat_in_two_groups(self):
        seen = {}
        for label, _, choices in groups():
            for cheat, _ in choices:
                self.assertNotIn(cheat, seen, f'{cheat} in {seen.get(cheat)} and {label}')
                seen[cheat] = label

    def test_shown_names_unique(self):
        for label, _, choices in groups():
            shown = [s for _, s in choices]
            self.assertEqual(len(shown), len(set(shown)), label)

    def test_texts_in_every_menu_language(self):
        # each group's description and the notes the rows add, in each of the menu's full tables
        ids = [desc for _, desc, _ in groups()] + [
            'UI_CHEATS_CLASH_NOTE', 'UI_CHEATS_CLASH_MORE', 'UI_CHEATS_GROUP_CLASH', 'UI_CHEATS_GROUP_NOTE',
            'UI_CHEATS_GROUP_NOW']
        for lang, body in tables().items():
            for i in ids:   # an entry starts a line or follows another one's comma; a commented-out one is missing
                self.assertRegex(body, rf'(?m)(^|,)[ \t]*\[{i}\] =', f'{lang}: {i}')

    def test_chinese_uses_the_tables_word_for_cheat(self):
        # The Simplified Chinese table's word for a cheat is the one its "Built-in cheats (%d)" and "Cheat files (%d)"
        # labels share; the clash and group texts must use it too, not another word
        body = tables()['text_zh_hans']

        def value(i):
            m = re.search(r'\[' + i + r'\] =\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', body)
            self.assertIsNotNone(m, i)
            return ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))

        a, b = (re.sub(r'\W*%d\W*', '', value(i)) for i in ('UI_CHEATS_LIST_BUILTIN', 'UI_CHEATS_LIST_FILES'))
        word = max((a[i:j] for i in range(len(a)) for j in range(i + 1, len(a) + 1) if a[i:j] in b), key=len)
        self.assertGreaterEqual(len(word), 2, (a, b))
        for i in ('UI_CHEATS_CLASH_NOTE', 'UI_CHEATS_GROUP_CLASH', 'UI_CHEATS_GROUP_NOTE', 'UI_CHEATS_GROUP_NOW'):
            self.assertIn(word, value(i), i)


if __name__ == '__main__':
    unittest.main()
