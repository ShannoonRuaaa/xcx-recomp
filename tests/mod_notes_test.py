"""Notes for a mod's author (runtime/mod_notes.c and mod_catalog_notes.c): what is wrong in a mod's mod.json, mod.ini or
script, on which line, and what the game does because of it.

    python tests/mod_notes_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

tests/mod_notes_check.c reads made-up mod folders through the files the game uses and asks the game's own readers of the
card and the settings page beside them, so a note that costs the whole file is held against the card's reader.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from collections import namedtuple
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RT = ROOT / 'runtime'
SOURCES = ['mod_notes', 'mod_catalog_notes', 'mod_catalog_card', 'mod_catalog_paths', 'mod_catalog_version', 'mod_catalog_category', 'mod_page', 'mod_was', 'folder_json', 'ui_text', 'wasm_check']
Note = namedtuple('Note', 'severity code effect file line col times key a b fix place text')


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


def settings(field, version=2):
    return {'settings': {'version': version, 'id': 'options', 'title': 'Reef', 'fields': [field]}}


BOOL = {'id': 'rain', 'type': 'bool', 'default': True, 'label': 'Rain'}
INI = 'id=reef\napi=2\nlanguage=lua55-basic-v1\nversion=1.0.0\n'


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class NotesTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='notes_'))
        cls.addClassCleanup(shutil.rmtree, cls.tmp, ignore_errors=True)
        cls.exe = cls.tmp / ('notes_check.exe' if os.name == 'nt' else 'notes_check')
        plat, libs = ('win32', ['-lwinmm', '-lbcrypt']) if os.name == 'nt' else ('linux', ['-lpthread', '-lm', '-ldl'])
        san = [] if os.name == 'nt' else ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(clang()).parent) + os.pathsep + env.get('PATH', '')
        cls.env = env
        subprocess.run([clang(), '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Wno-sign-compare', '-Wno-missing-field-initializers', *san, f'-I{RT}',
                        f'-I{RT / "platform"}', str(ROOT / 'tests/mod_notes_check.c'), *(str(RT / f'{s}.c') for s in SOURCES),
                        str(RT / f'platform/{plat}.c'), str(RT / 'platform/common.c'), *libs, '-o', str(cls.exe)],
                       check=True, env=env)

    def setUp(self):
        self.mods = Path(tempfile.mkdtemp(dir=self.tmp))

    def run_check(self, *args, mods=None):
        r = subprocess.run([str(self.exe), str(mods or self.mods), *map(str, args)], capture_output=True, encoding='utf-8',
                           env=self.env, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout[-3000:] + r.stderr[-3000:])
        return r.stdout.splitlines()

    def read(self, *folders, mods=None, lang='en'):
        """{folder: (card, page, notes)}"""
        out, now = {}, None
        for line in self.run_check(lang, *folders, mods=mods):
            if line.startswith('mod '):
                m = re.fullmatch(r'mod (\S+) card=(-?\d) page=(-?\d) more=(\d+)', line)
                now = out[m[1]] = (int(m[2]), int(m[3]), [])
            else:
                f = line.split('\t')[1:]
                now[2].append(Note(*f)._replace(line=int(f[4]), col=int(f[5]), times=int(f[6])))
        return out

    def notes(self, text=None, ini=None, script='return {}', lang='en', name='reef'):
        d = self.mods / name
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir()
        for file, data in (('mod.json', text), ('mod.ini', ini), ('main.wasm' if 'main.wasm' in str(text) else 'main.lua', script)):
            if isinstance(data, dict):
                data = json.dumps(data, indent=1, ensure_ascii=False)
            if data is not None:
                (d / file).write_bytes(data.encode('utf-8') if isinstance(data, str) else data)
        self.card, self.page, notes = self.read(name, lang=lang)[name]
        return notes

    def one(self, *a, **k):
        n = self.notes(*a, **k)
        self.assertEqual(len(n), 1, n)
        return n[0]

    def test_our_own_mods_have_none(self):
        for mods in (ROOT / 'tools/data/builtin-mods', ROOT / 'examples/mods'):
            folders = sorted(d.name for d in mods.iterdir() if d.is_dir())
            self.assertTrue(folders)
            for name, (_, _, notes) in self.read(*folders, mods=mods).items():
                if (mods / name / 'main.c').is_file():   # an example's source: its author builds the .wasm (docs/wasm-mods.md)
                    notes = [n for n in notes if (n.code, n.a) != ('script-missing', 'main.wasm')]
                if mods.name == 'builtin-mods':   # what we measured: the page shows it for our own mods alone
                    notes = [n for n in notes if (n.code, n.a) not in (('unknown-key', 'perf'), ('unknown-key', 'perf_deck'))]
                self.assertEqual(notes, [], name)

    def test_broken_json(self):
        # text, code, line, column, words of the sentence
        cases = [
            ('', 'json-empty', 0, 0, 'empty'),
            ('[]', 'json-top', 1, 1, 'start with {'),
            ('{\n "name": "Reef"\n "version": "1.0.0"\n}', 'json-comma', 3, 2, 'comma is missing before this'),
            ('{\n "name": "Reef",\n}', 'json-last-comma', 2, 16, 'comma has nothing after it'),
            ('{"card": {"points": ["a", "b",]}}', 'json-last-comma', 1, 30, 'before the ]'),
            ('{\n name: "Reef"\n}', 'json-key', 2, 2, 'key in double quotes'),
            ('{\n "name" "Reef"\n}', 'json-colon', 2, 2, '"name" has no :'),
            ('{\n "name": Reef\n}', 'json-value', 2, 10, 'value should be here'),
            ("{\n \"name\": 'Reef'\n}", 'json-value', 2, 10, 'double quotes'),
            ('{\n "name": "Reef,\n "version": "1"\n}', 'json-quote', 2, 10, 'no closing double quote'),
            ('{\n "name": "a\tb"\n}', 'json-control', 2, 12, 'tab'),
            ('{\n "name": "C:\\mods"\n}', 'json-escape', 2, 13, "\\m isn't an escape"),
            ('{\n "name": "a\\u12zz"\n}', 'json-escape', 2, 12, '\\u12zz'),
            ('{\n // my mod\n "name": "Reef"\n}', 'json-comment', 2, 2, 'no comments'),
            ('{\n "card": {\n  "tagline": "x"\n', 'json-open', 2, 10, 'The { on this line is never closed'),
            ('{"name": "Reef"}\n}', 'json-after', 2, 1, 'after the last }'),
            ('{\r\n "name": "Reef"\r\n "version": "1"\r\n}', 'json-comma', 3, 2, 'comma'),
            ('\ufeff{\n "name": \u0420\n}', 'json-value', 2, 10, 'value should be here'),
            ('{"a": ' + '[' * 70 + ']' * 70 + '}', 'json-deep', 1, 71, '32 levels'),
            ('{"name": "a\0b"}', 'file-nul', 0, 0, 'plain text'),
            ('{"name": "' + 'a' * (1 << 20) + '"}', 'file-big', 0, 0, '1 MB'),
        ]
        for text, code, line, col, words in cases:
            with self.subTest(text[:40]):
                n = [x for x in self.notes(text) if x.effect == 'file']
                self.assertEqual([(x.severity, x.code, x.line, x.col) for x in n], [('2', code, line, col)])
                self.assertIn(words, n[0].text)
                self.assertIn("the mod's own card doesn't show", n[0].text)
                if code != 'file-big':   # the check reads the file whole; the game stops at the size (mod_page.c)
                    self.assertNotEqual(self.card, 1)

    def test_a_broken_file_whose_script_runs(self):
        """The Lua host finds its keys without reading the rest (mod_package.c json_manifest): the note says so, and only then."""
        text = '{"id": "reef", "api": 2, "coop": "shared", "script": "main.lua",}'
        n = self.one(text)
        self.assertEqual((n.severity, n.code, n.effect), ('2', 'json-last-comma', 'all-but-script'))
        self.assertIn("runs all the same, but without the mod's card, settings page", n.text)
        self.assertEqual(self.one('{"name": "a" "script": "main.lua"}').effect, 'all-but-script')   # broken before the key
        for a, b in (('main.lua', 'Main.lua'), ('main.lua', 'main.txt'), ('"reef"', '"other"'), ('2', '3'), ('2', '"2"'), ('shared', 'both'), ('"script"', '"scrip"')):
            with self.subTest(b):
                self.assertEqual(self.one(text.replace(a, b)).effect, 'file')
        self.assertEqual(self.one(text, script=None).effect, 'file')
        self.assertEqual(self.one(text + ' ' * 65536).effect, 'file')

    def test_unknown_and_misplaced_keys(self):
        n = self.one('{\n "name": "Reef",\n "card": {\n  "taglin": "x"\n }\n}')
        self.assertEqual((n.code, n.effect, n.line, n.col, n.key, n.a, n.fix), ('misspelled-key', 'none', 4, 3, 'card', 'taglin', 'tagline'))
        self.assertEqual(n.place, 'mod.json, line 4: card')
        self.assertIn('Did you mean "tagline"? The game skips it.', n.text)
        n = self.one({'name': 'Reef', 'wallpaper': 1})
        self.assertEqual((n.code, n.effect, n.fix), ('unknown-key', 'none', ''))
        self.assertEqual(self.one({'tagline': 'x'}).code, 'key-belongs-in-card')
        self.assertEqual(self.one({'card': {'depends': []}}).code, 'key-not-in-card')
        self.assertEqual(self.notes({'x-made-with': 'notes', 'card': {'x-draft': 1}}), [])
        n = self.one('{"name": "A",\n"name": "B"}')
        self.assertEqual((n.code, n.line, n.text), ('key-twice', 2, '"name" is here twice.'))
        n = self.one({'card': {'text': {'zh-hans': {'tagline': 'x'}}}})
        self.assertEqual((n.code, n.a, n.fix), ('misspelled-key', 'zh-hans', 'zh-Hans'))

    def test_the_keys_of_the_mods_page(self):
        self.assertEqual(self.notes({'saves_need': {'which': 'none'},
                                     'credits': [{'group': 'testers', 'names': ['Ann'], 'line': 'All of it', 'text': {'fr': 'Tout'}}]}), [])
        n = self.one({'credits': [{'names': ['Ann']}]})
        self.assertEqual((n.code, n.effect), ('key-missing', 'entry'))
        self.assertEqual(self.one({'credits': [{'group': 'art', 'names': ['A'] * 17}]}).effect, 'cut')
        n = self.one({'saves_need': {'which': 'never'}})
        self.assertEqual((n.code, n.effect), ('unknown-word', 'saves'))
        self.assertEqual(self.notes({'flags': [{'name': 'camp-save', 'type': 1}],
                                     'saves_need': {'which': 'marked', 'flag': 'camp-save', 'text': 'a' * 399},
                                     'card': {'text': {'fr': {'saves_need': 'b' * 399}}}}), [])
        self.assertEqual(self.one({'saves_need': {'which': 'every', 'text': 'a' * 400}}).effect, 'value')
        # a word of our own folders (docs/mod-folders.md): the page shows nothing of it for another mod, and the author hears it
        self.assertEqual(self.one({'card': {'perf_deck': '0.1 ms'}}).code, 'unknown-key')
        self.assertEqual(self.notes({'tutorial': {'tab': 'menu'}}), [])   # any mod may have one; the game's log says what is wrong in it

    def test_an_unknown_key_says_what_it_costs(self):
        """Inside "logic" the game drops every rule for one unknown part, "x-" too, and on the settings page the page."""
        logic = {'values': {'kills': {}}, 'rules': [{'on': 'enemy.defeated', 'do': ['add kills 1']}]}
        self.assertEqual(self.notes({'logic': logic}), [])
        for extra in ({**logic, 'rule': []}, {**logic, 'x-note': 1}, {**logic, 'rules': [{**logic['rules'][0], 'x-why': 'a'}]}):
            n = self.one({'logic': extra})
            self.assertEqual((n.severity, n.effect), ('2', 'rules'))
            self.assertIn("All of the mod's rules are left out.", n.text)
        n = self.one(settings({**BOOL, 'lable': 'x'}))
        self.assertEqual((n.effect, n.fix, self.page), ('settings', 'label', -1))
        self.assertIn('settings page is left out', n.text)
        n = self.one(settings({'id': 'rain', 'type': 'bool', 'default': True, 'lable': 'Rain'}))   # said once, not missing as well
        self.assertEqual((n.code, n.fix, self.page), ('misspelled-key', 'label', -1))
        n = self.one(settings({**BOOL, 'lable': 'x'}, version=1))   # an old page lets it pass
        self.assertEqual((n.effect, n.fix, self.page), ('none', 'label', 1))
        self.assertEqual(self.notes(settings({**BOOL, 'x-note': 'mine'})), [])
        self.assertEqual(self.page, 1)

    def test_types_ranges_and_cuts(self):
        cases = [
            ({'card': {'tagline': 5}}, 'wrong-type', 'text in double quotes'),
            ({'card': {'points': {'a': 1}}}, 'wrong-type', 'list in [ ]'),
            ({'card': {'tagline': 'x' * 161}}, 'too-long', 'longer than 160 bytes'),
            ({'card': {'points': ['a'] * 7}}, 'too-many', 'than the 6 it may have'),
            ({'card': {'tags': ['a%d' % i for i in range(9)]}}, 'too-many', 'than the 8'),
            ({'card': {'tags': ['Big Tag']}}, 'bad-tag', 'Big Tag'),
            ({'card': {'links': {'docs': 'http://example.org'}}}, 'bad-link', 'https://'),
            ({'card': {'cover': '../cover.png'}}, 'bad-picture', '.png or .jpg'),
            ({'card': {'cover': 'cover.webp'}}, 'webp-picture', 'WebP'),
            ({'coop': 'sharde'}, 'unknown-word', 'Did you mean "shared"?'),
            ({'depends': ['Bad Id']}, 'bad-id', 'Bad Id'),
            (settings({**BOOL, 'default': 1}), 'wrong-type', 'true or false'),
            (settings({'id': 'size', 'type': 'integer', 'min': 0, 'default': 1, 'label': 'Size'}), 'key-missing', '"max" is missing'),
        ]
        for data, code, words in cases:
            with self.subTest(str(data)[:60]):
                n = self.one(data)
                self.assertEqual(n.code, code)
                self.assertIn(words, n.text)
                self.assertGreater(n.line, 0)

    def test_limits_are_the_games(self):
        """The rule table's sizes are the readers': at the limit nothing is said and nothing is cut."""
        def define(name, file):
            return int(re.search(rf'#define {name} (\d+)', (RT / file).read_text(encoding='utf-8'))[1])
        line, points, tags, tag, shots, link = (define('CAT_' + k, 'mod_catalog.h') for k in ('LINE', 'POINTS', 'TAGS', 'TAG', 'SHOTS', 'LINK'))
        full = {'card': {'tagline': 'x' * (line - 1), 'points': ['p' * (line - 1)] * points, 'tags': [f'{i}'.ljust(tag - 1, 'a') for i in range(tags)],
                         'gallery': [f'card/{i}.png' for i in range(shots)], 'links': {'docs': 'https://' + 'a' * (link - 1 - 8)}}}
        self.assertEqual(self.notes(full), [])
        for key, value in (('tagline', 'x' * line), ('points', ['p'] * (points + 1)), ('tags', [f'a{i}' for i in range(tags + 1)]), ('tags', ['a' * tag]),
                           ('gallery', [f'card/{i}.png' for i in range(shots + 1)]), ('links', {'docs': 'https://' + 'a' * (link - 8)})):
            with self.subTest(key):
                self.one({'card': {**full['card'], key: value}})
        self.assertEqual(define('MOD_SOURCE_LIMIT', 'mod_internal.h'), 65536)   # mod_catalog_notes.c script_state

    def test_events_and_actions(self):
        """A name the game doesn't have loses all rules (mod_rules.c, events_of and action); what an action says after it is that file's business."""
        def rule(**r):
            return {'logic': {'values': {'n': {}}, 'rules': [{'on': 'enemy.defeated', 'do': ['add n 1'], **r}]}}
        for r in ({}, {'on': ['save.loaded', 'city.entered']}, {'do': ['  set n 1']}, {'else': ['toast hello n'], 'if': ['n >= 3']}, {'do': ['give 1:2 x y z']}):
            with self.subTest(r):
                self.assertEqual(self.notes(rule(**r)), [])
        for r, key, a, fix in (({'on': 'enemy.defeat'}, 'on', 'enemy.defeat', 'enemy.defeated'), ({'on': ['save.loaded', 'sun.set']}, 'on[1]', 'sun.set', ''),
                               ({'do': ['adds n 1']}, 'do[0]', 'adds', ''), ({'else': ['tost hello']}, 'else[0]', 'tost', 'toast'), ({'do': ['Add n 1']}, 'do[0]', 'Add n 1', ''),
                               ({'do': ['== n 1']}, 'do[0]', '== n 1', ''), ({'do': ['jump ' + 'n' * 600]}, 'do[0]', 'jump', ''), ({'do': [' ']}, 'do[0]', ' ', '')):
            with self.subTest(r):
                n = self.one(rule(**r))
                self.assertEqual((n.code, n.effect, n.key, n.a, n.fix), ('unknown-word', 'rules', 'logic.rules[0].' + key, a, fix))
        self.assertEqual(self.one(rule(do=[''])).code, 'empty-text')

    def test_the_cards_own_rules(self):
        """What mod_catalog_card.c refuses besides: names Windows keeps for a device, texts that are no text, words of co-op."""
        for path in ('card/con.png', 'aux/a.png', 'com1.x.jpg', 'card//a.png'):
            with self.subTest(path):
                self.assertEqual(self.one({'card': {'cover': path}}).code, 'bad-picture')
        self.assertEqual(self.notes({'card': {'cover': 'card/console.png'}}), [])
        for text in ('\\ud800', 'a\\u0000b'):
            with self.subTest(text):
                n = self.one('{"card": {"tagline": "%s", "hue": 3}}' % text)
                self.assertEqual((n.code, n.effect, n.key), ('json-escape', 'value', 'card.tagline'))
        self.assertEqual(self.one('{"card": {"hue": 012}}').effect, 'file')
        self.assertEqual(self.one({'coop': 'both'}).code, 'unknown-word')
        self.assertEqual(self.notes({'coop': 'never'}), [])
        self.assertEqual(self.notes({'coop': 'never', 'script': 'main.lua', 'version': '1.0.0'}), [])
        self.assertEqual(self.one('{"id": "reef", "api": 2, "coop": "never", "script": "main.lua",}').effect, 'all-but-script')
        self.assertEqual(self.notes({'depends': [f'm{i}' for i in range(16)]}), [])
        self.assertEqual(self.one({'depends': [f'm{i}' for i in range(17)]}).code, 'too-many')

    def test_a_long_folder_name_needs_an_id(self):
        """The mod state keeps 63 bytes of an id (mod_state.c, manifest_read)."""
        flags = {'flags': [{'name': 'seen'}]}
        n = self.one(flags, name='r' * 64)
        self.assertEqual((n.code, n.effect, n.a, n.line), ('key-missing', 'names', 'id', 1))
        self.assertEqual(self.notes({'id': 'reef', **flags}, name='r' * 64), [])
        self.assertEqual(self.notes(flags, name='r' * 63), [])
        self.assertEqual(self.notes({'name': 'Reef'}, name='r' * 64), [])   # nothing to lose

    def test_keys_written_with_an_escape(self):
        """Some readers compare a key as it is written (mod_state.c, mod_rules.c, mod_package.c), the card's and the page's read it."""
        n = self.one('{"fl\\u0061gs": [{"name": "seen"}]}')
        self.assertEqual((n.code, n.effect, n.fix), ('misspelled-key', 'none', 'flags'))
        n = self.one('{"flags": [{"name": "seen", "\\u0074ype": 1}]}')
        self.assertEqual((n.code, n.key, n.fix), ('misspelled-key', 'flags[0]', 'type'))
        self.assertEqual(self.one('{"scr\\u0069pt": "main.lua"}').code, 'misspelled-key')
        self.assertEqual(self.one('{"script": "main.lua", "co\\u006fp": "local"}').code, 'misspelled-key')
        for good in ('{"c\\u0061rd": {"tagl\\u0069ne": "x"}}', '{"co\\u006fp": "local"}', json.dumps(settings(BOOL)).replace('label', 'l\\u0061bel')):
            with self.subTest(good):
                self.assertEqual(self.notes(good), [])

    def test_api_without_a_script(self):
        for value in ('"2"', 'true', 'null', '3', '[2]'):
            with self.subTest(value):
                self.assertEqual([(x.severity, x.effect) for x in self.notes('{"api": %s}' % value)], [('1', 'value')])
        self.assertEqual(self.notes({'api': 2}), [])

    def test_an_id_that_is_not_the_folder(self):
        """The mod works, but its flags and rules go by the id, and of two mods with the same one only the first has them (mod_rules.c, refresh)."""
        n = self.one({'id': 'template', 'name': 'Reef'})
        self.assertEqual((n.severity, n.code, n.effect, n.key, n.a, n.fix), ('0', 'id-not-folder', 'none', 'id', 'template', 'reef'))
        self.assertIn("That works, but two mods that are on can't share an id.", n.text)
        self.assertNotIn('skips', n.text)
        self.assertEqual(self.notes({'id': 'reef'}), [])
        self.assertEqual(self.one({'id': 'Template'}).code, 'bad-id')

    def test_old_names(self):
        """"was" (mod_was.c): a mistake costs its entry, never the page; what only the page can tell is the reader's own answer."""
        def was(entry, key='rain', **top):
            return {**settings(BOOL), 'was': {'settings': {key: entry}, **top}}
        full = {'key': 'wet', 'values': {str(i): i % 2 == 0 for i in range(16)}}
        for good in (['wet'], ['wet', 'damp'], [full], ['a' * 64], [f'n{i}' for i in range(8)], ['rain'], []):
            with self.subTest(good):
                self.assertEqual(self.notes(was(good)), [])
        for entry, code, effect, key in (
                ('wet', 'wrong-type', 'entry', 'was.settings.rain'), (['Wet'], 'bad-id', 'entry', 'was.settings.rain[0]'), (['a' * 65], 'bad-id', 'entry', 'was.settings.rain[0]'),
                ([{'values': {}}], 'key-missing', 'entry', 'was.settings.rain[0]'), ([3], 'wrong-type', 'entry', 'was.settings.rain[0]'),
                ([f'n{i}' for i in range(9)], 'too-many', 'cut', 'was.settings.rain'), ([{'key': 'wet', 'values': []}], 'wrong-type', 'entry', 'was.settings.rain[0].values'),
                ([{'key': 'wet', 'values': {**full['values'], 'x': True}}], 'too-many', 'cut', 'was.settings.rain[0].values.x'),
                ([{'key': 'wet', 'values': {'on': 'yes'}}], 'old-name-skipped', 'entry', 'was.settings.rain'), (['wet', 'wet'], 'old-name-skipped', 'entry', 'was.settings.rain')):
            with self.subTest(entry):
                n = self.one(was(entry))
                self.assertEqual((n.severity, n.code, n.effect, n.key), ('1', code, effect, key))
                self.assertEqual(self.page, 1)
        n = self.one(was(['wet'], key='snow'))
        self.assertEqual((n.code, n.key), ('old-name-skipped', 'was.settings.snow'))
        self.assertIn('no such setting', n.text)
        self.assertEqual(self.one(was(['wet'], setings={})).code, 'misspelled-key')
        self.assertEqual(self.one({**settings(BOOL), 'was': []}).code, 'wrong-type')

    def test_scripts(self):
        lua = {'script': 'main.lua', 'version': '1.0.0'}
        self.assertEqual(self.notes(lua), [])
        for data, script, code, words in (
                (lua, None, 'script-missing', "main.lua isn't in the mod's folder"),
                (lua, 'x' * 65537, 'script-big', 'larger than 64 KB'),
                (lua, b'\x1bLua', 'script-compiled', 'compiled Lua'),
                ({'script': 'Main.txt'}, 'x', 'bad-script-name', 'ends in .lua or .wasm'),
                ({**lua, 'api': 3}, 'x', 'out-of-range', 'from 1 to 2'),
                ({**lua, 'id': 'other'}, 'x', 'id-not-folder', '"reef"'),
                ({**lua, 'coop': 'host'}, 'x', 'unknown-word', 'shared')):
            with self.subTest(code):
                n = self.one(data, script=script)
                self.assertEqual((n.code, n.effect, n.severity), (code, 'script', '2'))
                self.assertIn(words, n.text)
                self.assertIn("The script doesn't run.", n.text)
        wasm = {'script': 'main.wasm', 'version': '1.0.0', 'requires': ['wasm-mods']}   # the whole mod goes with it (mod_check_test.py)
        for script, code, words in ((None, 'script-missing', "main.wasm isn't in the mod's folder"), (b'\0' * ((1 << 20) + 1), 'script-big', 'larger than 1 MB'),
                                    ('hello', 'wasm-file', 'The game can\'t use this .wasm file: this is not a WebAssembly 1.0 module. ')):
            with self.subTest(code):
                n = self.one(wasm, script=script)
                self.assertEqual((n.code, n.effect, n.severity), (code, 'mod', '2'))
                self.assertIn(words, n.text)
                self.assertIn("The mod isn't used.", n.text)
        n = [x for x in self.notes(json.dumps(lua) + ' ' * 65536)]
        self.assertEqual([(x.code, x.effect) for x in n], [('file-big', 'script')])

    def test_mod_ini(self):
        self.assertEqual(self.notes(ini='# mine\r\n' + INI.replace('\n', '\r\n')), [])
        for ini, code, line in ((INI + 'autor=me\n', 'unknown-key', 5), (INI + 'nmae=Reef\n', 'misspelled-key', 5), (INI + 'Reef\n', 'ini-line', 5),
                                (INI.replace('api=2', 'api=3'), 'unknown-word', 2), (INI.replace('id=reef', 'id=wall'), 'id-not-folder', 1),
                                (INI.replace('version=1.0.0', 'version=1'), 'bad-version', 4), (INI.replace('version=1.0.0\n', ''), 'key-missing', 0),
                                (INI + 'requires=a,b,a\n', 'key-twice', 5), (INI + 'requires=a,\n', 'bad-id', 5), ('\ufeff' + INI, None, 0)):
            with self.subTest(ini[-20:]):
                n = self.notes(ini=ini)
                self.assertTrue(n and all((x.effect, x.file) == ('script', '1') for x in n), n)
                if code:
                    self.assertEqual([(x.code, x.line) for x in n], [(code, line)])

    def test_byte_order_mark(self):
        """Every reader of mod.json steps over it, so nothing is lost here; versions before that refuse the file's names. In
        mod.ini the Lua host refuses it."""
        for data in ('{"name": "Reef"}', '{"flags": [{"name": "a"}]}'):
            n = self.one('\ufeff' + data)
            self.assertEqual((n.code, n.effect, n.severity), ('file-bom', 'none', '0'))
            self.assertIn('This version reads it, but older ones', n.text)
        n = [x for x in self.notes(ini='\ufeff' + INI) if x.code == 'file-bom']
        self.assertEqual([(x.effect, x.severity) for x in n], [('script', '2')])
        self.assertNotIn('This version reads it', n[0].text)

    def test_the_page_reader_has_the_last_word(self):
        """What the table has no rule for still says that the page is gone, and why."""
        n = self.one(settings({'id': 'mode', 'type': 'enum', 'default': 'wild', 'label': 'Mode',
                               'options': [{'id': 'calm', 'label': 'Calm'}, {'id': 'storm', 'label': 'Storm'}]}))
        self.assertEqual((n.code, n.effect, self.page), ('settings-refused', 'settings', -1))
        self.assertIn('wild', n.text)

    def test_hostile_files(self):
        """A bounded list of short, plain lines, whatever the file holds."""
        many = {'card': {f'\x01%n%s{i}' + 'k' * 5000: i for i in range(300)}}
        for text in (json.dumps(many), '{"card": {"tags": [' + ','.join(['"\\u001b[31m"'] * 5000) + ']}}',
                     '{' + '"a": {' * 40, '{"settings": {"fields": [' + '{"a":' * 30, b'{"name": "\xff\xfe\xc3"}', b'\x00' * 100, b'\xff' * 5000):
            n = self.notes(text)
            self.assertTrue(0 < len(n) <= 32)
            for x in n:
                self.assertTrue(len(x.place) < 220 and len(x.text) < 900)
                self.assertIsNone(re.search(r'[\x00-\x1f\x7f]', x.place + x.text))
        self.notes(json.dumps(many))
        self.assertIn('more=', self.run_check('en', 'reef')[0])
        d = self.mods / 'reef'
        lines = self.run_check('en', '../reef', 'Reef', '')
        self.assertFalse([x for x in lines if x.startswith('note')])
        self.assertTrue(d.is_dir())

    def test_agrees_with_the_games_readers(self):
        """Files changed at random: a "file" note exactly when the card's reader gives up, a "settings" note only when the
        page's does, and bytes after the end never matter."""
        folders = []
        for src in [*(ROOT / 'tools/data/builtin-mods').iterdir(), ROOT / 'examples/mods/hello', ROOT / 'examples/mods/template']:
            shutil.copytree(src, self.mods / src.name)
            folders.append(src.name)
        self.assertIn('fuzz 0 bad', self.run_check('fuzz', 11, 400, *folders)[-1])

    def test_every_language_has_the_texts(self):
        text = (RT / 'ui_text.c').read_text(encoding='utf-8')
        ids = re.findall(r'^    (UI_CAT_(?:NOTE|CHECK)_\w+),', (RT / 'ui_text.h').read_text(encoding='utf-8'), re.M)
        self.assertGreater(len(ids), 60)
        for i in ids:
            found = re.findall(rf'\[{i}\] = "(.*)",\n', text)
            self.assertEqual(len(found), 2, i)   # English and Chinese
            self.assertEqual(len({tuple(re.findall('%.', f)) for f in found}), 1, i)   # the same %s in the same order
        en, zh = (self.one({'card': {'taglin': 'x'}}, lang=lang) for lang in ('en', 'zh-Hans'))
        self.assertIn('tagline', zh.text)
        if os.name == 'nt':   # the menus stay English where the system has no Chinese font, as in the Linux test container
            self.assertNotEqual(en.text, zh.text)
            self.assertNotEqual(en.place, zh.place)


if __name__ == '__main__':
    unittest.main()
