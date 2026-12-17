"""Every settings description in runtime/ui_text.c, in every language, fits the menu's description pane.

The pane (runtime/ui/option_rows.cpp desc_set) copies a description into 1024 bytes and then adds a note under it: "set
by environment variable XCX_..." when the environment fixes the row, or "after restart". A description that leaves
no room for the note loses it, and one over 1024 bytes shows nothing at all. Cyrillic letters take 2 bytes in UTF-8,
so a Russian text of the same length as its English one is about twice as long here. No game files.

    python tests/menu_text_test.py
"""
import os
import re
import shutil
import subprocess
import tempfile
import sys
import unittest
from functools import lru_cache
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import cfg_rows  # noqa: E402

PANE = 1024         # option_rows.cpp struct Desc


def key_room():
    """Bytes of the longest XCX_ name the environment note can show: a menu setting of the settings table
    (runtime/cfg_rows/, CFG_ROW lines)."""
    return 4 + max(len(key) for _, _, kind, key, *_ in cfg_rows.rows() if kind == 'ROW')

ESC = {'n': b'\n', 't': b'\t', '"': b'"', '\\': b'\\', "'": b"'", '0': b'\0'}


def c_string(body):
    """The bytes of one C string literal's body (UTF-8 source, C escapes)."""
    out, i = bytearray(), 0
    while i < len(body):
        ch = body[i]
        if ch != '\\':
            out += ch.encode('utf-8')
            i += 1
            continue
        e = body[i + 1]
        if e == 'x':
            m = re.match(r'[0-9a-fA-F]{1,2}', body[i + 2:])
            out.append(int(m.group(0), 16))
            i += 2 + len(m.group(0))
        elif e in ESC:
            out += ESC[e]
            i += 2
        else:
            raise ValueError(f'escape \\{e} not handled')
    return bytes(out)


def catalog_source():
    runtime = ROOT / 'runtime'
    return (runtime / 'ui_text.c').read_text(encoding='utf-8') + ''.join(
        path.read_text(encoding='utf-8') for path in sorted((runtime / 'i18n').glob('*.inc')))


@lru_cache(maxsize=1)
def tables():
    """{language table name: {UI_ id: bytes}} for the text_<lang>[] tables of ui_text.c."""
    src = catalog_source()
    out = {}
    for m in re.finditer(r'static const char \*const (text_\w+)\[UI_TEXT_COUNT\] = \{(.*?)\n\};', src, re.S):
        entries = {}
        # every "[UI_X] =" entry must be read to its end (string literals up to the comma): a comment or macro between
        # the pieces would otherwise cut a description short and the check would pass on too few bytes
        starts = len(re.findall(r'\[UI_\w+\]\s*=', m.group(2)))
        for e in re.finditer(r'\[(UI_\w+)\]\s*=\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', m.group(2)):
            entries[e.group(1)] = b''.join(c_string(s) for s in re.findall(r'"((?:[^"\\]|\\.)*)"', e.group(2)))
            rest = m.group(2)[e.end():].lstrip()
            if not (rest.startswith(',') or rest.startswith('[') or not rest):
                raise ValueError(f'{m.group(1)} {e.group(1)}: the value does not end after its string literals')
        if len(entries) != starts:
            raise ValueError(f'{m.group(1)}: {starts} entries, {len(entries)} read')
        out[m.group(1)] = entries
    return out


def text_ids():
    """({UiTextId name: value}, UI_TEXT_COUNT) from runtime/ui_text.h. A name set to another (UI_MENU_TITLE =
    UI_MENU_FIRST) shares its value; every other name takes the next one."""
    src = (ROOT / 'runtime' / 'ui_text.h').read_text(encoding='utf-8')
    src = re.sub(r'/\*.*?\*/', '', re.sub(r'//[^\n]*', '', src), flags=re.S)
    m = re.search(r'typedef enum\s*\{(.*?)\bUI_TEXT_COUNT\b', src, re.S)
    if not m:
        raise ValueError('ui_text.h: no enum ending in UI_TEXT_COUNT')
    value, nxt = {}, 0
    for entry in (e.strip() for e in m.group(1).split(',')):
        if not entry:
            continue
        e = re.fullmatch(r'(UI_\w+)(?:\s*=\s*(UI_\w+))?', entry)
        if not e:   # a number or an expression (= 5, = UI_X + 1): teach this parser before using one
            raise ValueError(f'ui_text.h: enum entry not understood: {entry}')
        if e.group(2):
            value[e.group(1)] = value[e.group(2)]
            nxt = value[e.group(2)] + 1
        else:
            value[e.group(1)] = nxt
            nxt += 1
    return value, nxt


class MenuText(unittest.TestCase):
    def test_runtime_selection(self):
        cc = os.environ.get('XCX_CLANG') or ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else 'clang')
        if not shutil.which(cc):
            self.skipTest('requires clang')
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / ('menu-check.exe' if os.name == 'nt' else 'menu-check')
            # Simulate a new setting with no translation in an otherwise complete catalog.
            src = (ROOT / 'runtime/ui_text.c').read_text(encoding='utf-8')
            before, ru = src.split('static const char *const text_ru[UI_TEXT_COUNT]', 1)
            ru, tail = ru.split('\n};', 1)
            ru, count = re.subn(r'\[UI_MENU_CONTINUE\]\s*=\s*"[^"]+",', '', ru, count=1)
            self.assertEqual(count, 1)
            fixture = Path(d) / 'partial.c'
            fixture.write_text(before + 'static const char *const text_ru[UI_TEXT_COUNT]' + ru + '\n};' + tail, encoding='utf-8')
            subprocess.run([cc, '-std=gnu11', '-I', 'runtime', '-I', 'tools/runtime-layout',
                            str(fixture), 'tests/menu_locale_check.c', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True)


    def test_descriptions_fit_the_pane(self):
        t = tables()
        self.assertIn('text_en', t)
        self.assertIn('text_ru', t)
        en = t['text_en']
        too_long = []
        KEY_ROOM = key_room()
        self.assertGreater(KEY_ROOM, 10)
        for name, entries in t.items():
            env = entries.get('UI_MENU_SET_BY_ENV', en['UI_MENU_SET_BY_ENV'])
            restart = entries.get('UI_MENU_AFTER_RESTART', en['UI_MENU_AFTER_RESTART'])
            note = 2 + max(len(env) + 1 + KEY_ROOM, len(restart))   # "\n\n" and the longer note
            for key, text in entries.items():
                if key.endswith('_DESC') and len(text) + note >= PANE:
                    too_long.append(f'{name} {key}: {len(text)} bytes, the pane leaves {PANE - 1 - note}')
        self.assertFalse(too_long, '\n'.join(too_long))

    def test_menu_texts_in_all_languages(self):
        # Keep the catalog and the live menu selector in sync, including the printf arguments.
        t = tables()
        meta = (ROOT / 'runtime/cfg_rows/game.inc').read_text(encoding='utf-8')
        codes = re.search(r'CFG_ROW\("MENU_LANG", "game", "", "([^"]+)"', meta).group(1).split('|')
        self.assertEqual({name for name, entries in t.items() if entries.get("UI_MENU_TITLE")}, {'text_' + c.lower().replace('-', '_') for c in codes})
        menu = (ROOT / 'runtime/ui/menu.cpp').read_text(encoding='utf-8')
        selector = re.search(r'UiTextId langs\[\] = \{UI_MENU_MENU_LANG_AUTO,(.*?)\};', menu, re.S)
        self.assertEqual(re.findall(r'UI_MENU_LANGNAME_(\w+)', selector.group(1)),
                         [c.upper().replace('-', '_') for c in codes])
        for lang, entries in t.items():
            for key, source in t['text_en'].items():
                if not entries.get(key):  # ui_text_in supplies the English format
                    continue
                places = rb'%[0-9.]*[dfsuX%]'
                self.assertEqual(re.findall(places, source), re.findall(places, entries.get(key, b'')), (lang, key))
                self.assertEqual(source.count(b'%'), entries.get(key, b'').count(b'%'), (lang, key))
        value, count = text_ids()
        self.assertGreater(count, 100)
        first = {}   # the name a failure shows for a value: the one the English table uses (an alias), else the first
        for name, v in value.items():
            if name in t['text_en'] or v not in first:
                first[v] = name
        # the language names come from the LANG_NAMES macro (through SWKBD), which tables() does not expand
        src = catalog_source()
        macro = re.search(r'#define LANG_NAMES \\\n(.*?[^\\])\n', src, re.S)
        self.assertTrue(macro, 'ui_text.c: no LANG_NAMES macro')
        lang_names = {value[k] for k in re.findall(r'\[(UI_\w+)\]\s*=', macro.group(1))}
        bodies = dict(re.findall(r'static const char \*const (text_\w+)\[UI_TEXT_COUNT\] = \{(.*?)\n\};', src, re.S))
        have = {}
        for name in t:
            unknown = sorted(k for k in t[name] if k not in value)
            self.assertFalse(unknown, f'{name} has id(s) the header does not define: {", ".join(unknown)}')
            have[name] = {value[k] for k in t[name] if t[name][k]}
            if re.search(r'\b(?:LANG_NAMES\b|SWKBD\()', bodies[name]):   # SWKBD(...) ends in LANG_NAMES
                have[name] |= lang_names
        menu = range(value['UI_MENU_FIRST'], value['UI_MENU_LAST_ID'] + 1)
        missing = [first[v] for v in menu if v not in have['text_en']]
        self.assertFalse(missing, f'English lacks menu id(s): {", ".join(missing)}')

    def test_mod_status_texts_fit_a_line(self):
        # runtime/mod_status.h: a status line is laid out into MOD_STATUS_TEXT (256) bytes; a text that does not fit
        # with its numbers at their longest (11 characters, -2147483648) would be cut mid-sentence
        for name, entries in tables().items():
            for key, text in entries.items():
                if key.startswith('UI_MODS_STATUS_'):
                    longest = len(re.sub(rb'%(?:[1-4]\$)?d', b'x' * 11, text.replace(b'%%', b'%')))
                    self.assertLess(longest, 256, f'{name} {key}: {longest} bytes laid out, at most 255')

    def test_battle_music_texts(self):
        t = tables()
        for name in ('text_en', 'text_ru'):
            for key in ('UI_MENU_BATTLE_MUSIC', 'UI_MENU_BATTLE_MUSIC_DESC', 'UI_MENU_BATTLE_MUSIC_BIG'):
                self.assertIn(key, t[name], f'{name} lacks {key}')

    def test_day_length_texts(self):
        t = tables()
        for name in ('text_en', 'text_ru'):
            for key in ('UI_MENU_DAY_NIGHT_GROUP', 'UI_MENU_DAY_LENGTH', 'UI_MENU_DAY_LENGTH_DESC', 'UI_MENU_DAY_ORIGINAL', 'UI_MENU_DAY_STOPPED',
                        'UI_MENU_DAY_STEP', 'UI_MENU_NEEDS_GAME_200', 'UI_MENU_DAY_NO_CLOCK'):
                self.assertIn(key, t[name], f'{name} lacks {key}')
            self.assertEqual(t[name]['UI_MENU_DAY_STEP'].count(b'%s'), 2, f'{name} UI_MENU_DAY_STEP takes two %s')
            self.assertEqual(t[name]['UI_MENU_DAY_STEP'].count(b'%'), 2, f'{name} UI_MENU_DAY_STEP has no other %')

    def test_dawn_dusk_texts(self):
        t = tables()
        for name in ('text_en', 'text_ru'):
            for key in ('UI_MENU_DAWN_DUSK', 'UI_MENU_DAWN_DUSK_DESC', 'UI_MENU_DAWN_DUSK_SMOOTHED', 'UI_MENU_DAWN_DUSK_EXTENDED',
                        'UI_MENU_DARK_NIGHTS', 'UI_MENU_DARK_NIGHTS_DESC', 'UI_MENU_DARK_NIGHTS_DARKER',
                        'UI_MENU_DARK_NIGHTS_DARKEST'):
                self.assertIn(key, t[name], f'{name} lacks {key}')

    def test_battle_results_texts(self):
        t = tables()
        for name in ('text_en', 'text_ru'):
            for key in ('UI_MENU_BATTLE_GROUP', 'UI_MENU_BATTLE_RESULTS', 'UI_MENU_BATTLE_RESULTS_DESC',
                        'UI_MENU_BATTLE_RESULTS_STREAMLINED'):
                self.assertIn(key, t[name], f'{name} lacks {key}')

    def test_battle_spoils_texts(self):
        t = tables()
        for name in ('text_en', 'text_ru', 'text_zh_hans'):
            for key in ('UI_MENU_BATTLE_SPOILS', 'UI_MENU_BATTLE_SPOILS_DESC',
                        'UI_MENU_BATTLE_SPOILS_STREAMLINED'):
                self.assertIn(key, t[name], f'{name} lacks {key}')


if __name__ == '__main__':
    unittest.main()
