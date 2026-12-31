"""The co-op add-on's words on the game's squad screens, and the details screen's "in squad", fit the rows they borrow, in
every language.

runtime/coop_addon.c takes its texts from the text catalog (UI_COOP_* in runtime/ui_text.c and runtime/i18n/*.inc) and
the native UI adapter writes them into rows of the game's message tables, whose strings keep the byte length they have
in the language the game runs in (runtime/message_text.h, MESSAGE_ROWS_INIT: one length and hash per row and language).
A text longer than its row is not shown: the failure window falls back to the game's own message, a toast is dropped,
the label is left empty. This checks, for each catalog language and the game text file it sits beside, that every text
is there and fits, and that the passcode field's word has only characters its font can draw. No game files.

    python tests/coop_addon_text_test.py
"""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
from menu_text_test import c_string  # noqa: E402

# The game's text files, in the order of each row's strings in MESSAGE_ROWS_INIT.
FOLDERS = ['us', 'jp', 'fr', 'ge', 'it', 'sp', 'kr', 'cn', 'tw']
# The catalog language a game language reads (runtime/ui_text.c ui_text_lang) and the text file the game then shows.
# Dutch and Portuguese read the Spanish file. Russian is not a game language: the game then runs in English and the
# catalog is read in English too (runtime/ov_system.c ov_language), so the add-on has no Russian texts.
CATALOG = {'en': 'us', 'ja': 'jp', 'fr': 'fr', 'de': 'ge', 'it': 'it', 'es': 'sp', 'nl': 'sp', 'pt': 'sp',
           'ko': 'kr', 'zh-Hans': 'cn', 'zh-Hant': 'tw'}
ARRAYS = {'text_en': 'en', 'text_zh_hans': 'zh-Hans', 'text_ja': 'ja', 'text_fr': 'fr', 'text_de': 'de',
          'text_it': 'it', 'text_es': 'es', 'text_nl': 'nl', 'text_pt': 'pt', 'text_ko': 'ko', 'text_zh_hant': 'zh-Hant'}
POOL, TOAST, LABEL = (0, 1, 2), 3, 4      # the rows' order in MESSAGE_ROWS_INIT
FIELD_CHARS, FIELD_BYTES, LABEL_BYTES = 6, 24, 24   # host.h ONLINE_ADDON_FIELD_MAX, _FIELD_BYTES, _LABEL_BYTES
FIELD_TOAST_BYTES = 96  # MOD_ACT_TEXT, mod_events.h


def row_lengths():
    """Each borrowed row's byte length per game text file, from runtime/message_text.h."""
    text = (ROOT / 'runtime' / 'message_text.h').read_text(encoding='utf-8')
    init = text[text.index('#define MESSAGE_ROWS_INIT'):]
    init = init[:init.index('    }\n')]
    rows = []
    for part in re.split(r'\{MESSAGE_TABLE_\w+, 0x[0-9a-f]+, ', init)[1:]:
        lengths = [int(n) for n in re.findall(r'\{(\d+), 0x[0-9a-f]+ull\}', part)]
        rows.append(dict(zip(FOLDERS, lengths)))
    return rows


def catalog():
    """The UI_COOP_* texts of each catalog language, as bytes."""
    runtime = ROOT / 'runtime'
    source = (runtime / 'ui_text.c').read_text(encoding='utf-8') + ''.join(
        p.read_text(encoding='utf-8') for p in sorted((runtime / 'i18n').glob('*.inc')))
    out = {}
    for m in re.finditer(r'static const char \*const (text_\w+)\[UI_TEXT_COUNT\] = \{(.*?)\n\};', source, re.S):
        lang = ARRAYS.get(m.group(1))
        if lang:
            out[lang] = {k: c_string(v) for k, v in re.findall(r'\[(UI_COOP_\w+|UI_NATIVE_IN_SQUAD_LABEL)\] = "((?:[^"\\]|\\.)*)",',
                                                              m.group(2))}
    return out


class CoopAddonText(unittest.TestCase):
    def test_rows(self):
        rows = row_lengths()
        self.assertEqual(len(rows), 5)
        for row in rows:
            self.assertEqual(sorted(row), sorted(FOLDERS))

    def test_texts_fit(self):
        rows, texts = row_lengths(), catalog()
        self.assertEqual(sorted(texts), sorted(CATALOG))
        for lang, folder in CATALOG.items():
            t = texts[lang]
            with self.subTest(lang=lang):
                self.assertEqual(sorted(t), ['UI_COOP_COPIED', 'UI_COOP_ENDED', 'UI_COOP_KEPT_OUT',
                                             'UI_COOP_KEPT_OUT_TOAST', 'UI_COOP_PLAYERS', 'UI_COOP_PORT_BUSY',
                                             'UI_COOP_REMOVED', 'UI_COOP_RESTARTING', 'UI_COOP_SQUAD_FULL',
                                             'UI_COOP_YOURS', 'UI_NATIVE_IN_SQUAD_LABEL'])
                for key, value in t.items():
                    value.decode('utf-8')
                    self.assertTrue(value and b'\n' not in value, (key, value))
                # the failure window: any spare row takes it, so it fits the shortest one in that language
                for key in ('UI_COOP_SQUAD_FULL', 'UI_COOP_KEPT_OUT'):
                    self.assertLessEqual(len(t[key]), min(rows[k][folder] for k in POOL), key)
                # the port message: the failure window (a spare row) and the field toast, with the longest port in it
                busy = t['UI_COOP_PORT_BUSY'].replace(b'%u', b'65535')
                self.assertEqual(t['UI_COOP_PORT_BUSY'].count(b'%'), 1)
                self.assertLessEqual(len(busy), min(rows[k][folder] for k in POOL))
                self.assertLess(len(busy), FIELD_TOAST_BYTES)
                for key in ('UI_COOP_REMOVED', 'UI_COOP_ENDED', 'UI_COOP_KEPT_OUT_TOAST'):
                    self.assertLessEqual(len(t[key]), rows[TOAST][folder], key)
                # the toasts of a room made again are drawn on the field (mod_action_toast), with no row
                for key in ('UI_COOP_RESTARTING', 'UI_COOP_YOURS', 'UI_COOP_ENDED'):
                    self.assertLess(len(t[key]), FIELD_TOAST_BYTES, key)
                for key in ('UI_COOP_PLAYERS', 'UI_NATIVE_IN_SQUAD_LABEL'):   # the timer's label, in the same row
                    self.assertLessEqual(len(t[key]), min(rows[LABEL][folder], LABEL_BYTES), key)
                copied = t['UI_COOP_COPIED']
                self.assertLessEqual(len(copied.decode('utf-8')), FIELD_CHARS)
                self.assertLessEqual(len(copied), FIELD_BYTES)
                # the field draws with the game's numeral font: ASCII and Latin-1, nothing else (no kana, hangul, hanzi)
                self.assertTrue(all(0x20 <= ord(ch) < 0x7f or 0xa0 <= ord(ch) <= 0xff for ch in copied.decode('utf-8')),
                                copied)

    def test_field_toasts_have_their_glyphs(self):
        # The overlay's font holds CJK glyphs for the menu's language, and for the game's only the ids listed in
        # runtime/ui/menu.cpp fonts_up: a toast in the game's language draws as question marks without that.
        add_on = (ROOT / 'runtime' / 'coop_addon.c').read_text(encoding='utf-8')
        toasts = set()
        for call in re.findall(r'mod_action_toast\([^;]*;', add_on):
            toasts.update(re.findall(r'UI_\w+', call))
        self.assertIn('UI_COOP_RESTARTING', toasts)
        self.assertRegex(add_on, r'port_words\(port, words, sizeof words\);\s*mod_action_toast\(')
        toasts.add('UI_COOP_PORT_BUSY')
        menu = (ROOT / 'runtime' / 'ui' / 'menu.cpp').read_text(encoding='utf-8')
        listed = menu[menu.index('static const UiTextId entry[] = {'):]
        listed = listed[:listed.index('};')]
        for key in sorted(toasts):
            self.assertRegex(listed, rf'\b{key}\b')

    def test_english_is_ascii(self):
        for key, value in catalog()['en'].items():
            self.assertTrue(all(0x20 <= b < 0x7f for b in value), key)


if __name__ == '__main__':
    unittest.main()
