"""The list of mods the game knows: the mod.json card reader (runtime/mod_catalog_card.c), the game's source
(runtime/mod_catalog_source.c) over made-up mod folders, its lines in the log (runtime/mod_catalog_dump.c), and search in
the menu language and English with Cyrillic case folding (runtime/mod_catalog_query.c).

    python tests/mod_catalog_card_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_source_check.c with the model's files, the settings pages (mod_page.c, mod_data_pages.c,
mod_settings.c) and the platform layer; the library, the data mods' lists and the menu texts are stubs the test feeds.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from side_by_side import load_tests  # noqa: F401

ROOT = Path(__file__).resolve().parent.parent

STATUS_FAULTED = 4   # runtime/mod_settings.h: MOD_LOADED=1, MOD_DISABLED, MOD_INCOMPATIBLE, MOD_FAULTED, MOD_STARTING


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


WEATHER = {
    'id': 'weather-core', 'version': '1', 'features': [],
    'card': {
        'author': 'Card Author',
        'tagline': 'Rain "and" snow \u2014 sky\nsecond \u202eline',
        'points': ['one', 'two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine'],
        'category': ['visuals', 'audio', 'visuals', 'nope'],
        'tags': ['sky', 'Bad Tag', 'rain'],
        'library': True,
        'cover': 'card/cover.png',
        'icon': '../outside.png',
        'shots': ['card/1.png', 'card/2.PNG', 'card/3.jpg', 'card/4.webp'],
        'hue': 200,
        'links': {'docs': 'https://example.org/docs', 'source': 'http://example.org/src', 'support': 'https://x.org'},
        'text': {'fr': {'tagline': 'Climat', 'points': ['Un']}, 'zh-Hans': {'tagline': 'Tiānqì'}},
        'later-key': {'nested': [1, 2, {'a': None}]},
    },
    'scope': 'save', 'coop': 'local', 'applies': 'area',
    'depends': [{'id': 'pose-kit', 'version': '>=1.2'}, 'missing-mod', {'id': 'Bad Id'},
                {'id': 'old-pose', 'version': '^1.2'}],
    'conflicts': ['old-weather'],
    'settings': {
        'version': 2, 'id': 'options', 'title': 'Weather', 'fields': [
            {'id': 'fov', 'type': 'integer', 'min': 60, 'max': 110, 'default': 80, 'label': 'Sky width',
             'description': 'How wide the sky is.', 'aliases': ['fov', 'zoom']},
            {'id': 'rain', 'type': 'bool', 'default': True, 'label': 'Rain', 'x-aliases': ['drops']},
            {'id': 'mode', 'type': 'enum', 'default': 'calm', 'label': 'Mode',
             'options': [{'id': 'calm', 'label': 'Calm'}, {'id': 'storm', 'label': 'Storm'}]},
        ],
        'text': {'fr': {'fov': 'Largeur du ciel', 'fov.aliases': ['champ'], 'mode.calm': 'Calme'}},
    },
}

# id kind enabled builtin over_limit group name author version description description_zh_hans
LIB = [
    ['weather-core', 'romfs', '1', '0', '0', '', 'Weather Core', 'Lib Author', '1.3.0', 'Weather for all.', 'Weather, translated.'],
    ['pose-kit', 'romfs', '0', '0', '0', '', 'Pose Kit', 'Poser', '1.3.0', 'Poses.\nMore text', ''],
    ['old-pose', 'romfs', '0', '0', '0', '', 'Old Pose', 'Poser', '1.0.0', '', ''],
    ['old-weather', 'romfs', '1', '0', '0', '', 'Old Weather', 'Someone', '0.9.0', '', ''],
    ['lua-camera', 'lua', '1', '0', '1', '', 'lua-camera', '', '', '', ''],
    ['json-lua', 'lua', '0', '0', '0', '', 'json-lua', '', '', '', ''],
    ['classic', 'romfs', '1', '1', '0', 'classic', 'Classic', 'TechnoOerba', '1.0.0', 'The classic look.', ''],
    ['classic-ui', 'romfs', '0', '1', '0', 'classic', 'Classic UI', 'TechnoOerba', '1.0.0', '', ''],
    ['broken-json', 'romfs', '0', '0', '0', '', 'Broken', 'X', '1.0.0', 'Plain card.', ''],
    ['not-here', '-', '0', '0', '0', '', 'Not Here', 'Y', '1.0.0', '', ''],
]


def build_source_check(out, extra=()):
    """tests/mod_catalog_source_check.c and the model's files built into the folder out, plus the files in extra
    (paths from the repository root); the program's path."""
    rt = ROOT / 'runtime'
    ext = '.exe' if os.name == 'nt' else ''
    plat = 'win32' if os.name == 'nt' else 'linux'
    libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
    stub = []
    if os.name != 'nt':   # linux.c's one SDL call, as tests/mod_page_test.py does it
        sdl = out / 'sdl'
        (sdl / 'SDL3').mkdir(parents=True)
        (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
            '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
        (sdl / 'sdl_stub.c').write_text(
            '#include <SDL3/SDL_clipboard.h>\nbool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
        stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
    exe = out / ('mod_catalog_source_check' + ext)
    files = ['mod_catalog_source.c', 'mod_in_play.c', 'mod_catalog_known.c', 'mod_catalog_attention.c',
             'mod_catalog.c', 'mod_catalog_card.c', 'mod_catalog_category.c', 'mod_catalog_query.c',
             'mod_catalog_features.c', 'mod_catalog_deps.c', 'mod_catalog_version.c', 'mod_catalog_paths.c',
             'mod_catalog_dump.c', 'mod_catalog_remote.c', 'mod_catalog_seen.c', 'sha256.c', 'mod_page.c', 'mod_data_pages.c', 'mod_settings.c',
             f'platform/{plat}.c', 'platform/common.c']
    subprocess.run([clang(), '-O1', '-std=gnu17', '-Wall', '-Wextra', '-Wno-missing-field-initializers',
                    '-Wno-sign-compare', '-Wno-bitwise-instead-of-logical', '-Werror=implicit-function-declaration', '-DXCX_MOD_PAGES_TESTING',
                    '-Wl,--wrap=calloc', '-Wl,--wrap=plat_cond_wait_ns',
                    *([] if os.name == 'nt' else ['-D__builtin_cpu_supports(feature)=0']),
                    f'-I{rt}', f'-I{rt / "platform"}', *stub, str(ROOT / 'tests/mod_catalog_source_check.c'),
                    *[str(ROOT / f) for f in extra],
                    *[str(rt / f) for f in files], *libs, '-o', str(exe)], check=True)
    return exe


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogCardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exe = build_source_check(Path(cls.build.name))

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.mods = Path(tmp.name) / 'mods'
        self.settings = Path(tmp.name) / 'mod-settings'
        self.mods.mkdir()
        self.settings.mkdir()
        (self.mods / 'lib.tsv').write_text(
            '\n'.join('\t'.join(c.replace('\n', '\\n') for c in r) for r in LIB) + '\n', encoding='utf-8', newline='\n')
        for r in LIB:
            if r[1] != '-':
                (self.mods / r[0]).mkdir()
                if r[1] == 'romfs':
                    (self.mods / r[0] / 'romfs').mkdir()
        self.write('weather-core/mod.json', json.dumps(WEATHER, ensure_ascii=True))
        self.write('lua-camera/mod.ini', 'id=lua-camera\napi=2\nlanguage=lua55-basic-v1\nversion=2.0.0\n'
                                         'name=Lua Camera\nrequires=pose-kit,lua-core\ncoop=local\n')
        self.write('json-lua/mod.json', '{"card": {"tagline": "Say \\"hi\\" \\\\ \\u00e9", "category": "nope"}, '
                                        '"name": "Json Lua", "script": "main.lua", "version": "3"}')
        self.write('broken-json/mod.json', '{"card": {"tagline": "x"}')
        self.write('classic/mod.json', '{"card": {"tagline": "Classic \\ud83d\\ude00 look", "hue": 400}}')

    def write(self, rel, text):
        p = self.mods / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding='utf-8', newline='\n')

    def run_check(self, lang, *cmds, extra=(), env=None):
        # the commands go in a UTF-8 file: Windows hands a program its arguments in the ANSI code page
        cmd_file = self.mods.parent / 'commands.txt'
        cmd_file.write_text('\n'.join([*extra, *cmds]) + '\n', encoding='utf-8', newline='\n')
        r = subprocess.run([str(self.exe), str(self.mods), str(self.settings), lang, '@' + str(cmd_file)],
                           capture_output=True, text=True, encoding='utf-8', timeout=60, env=env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn('timeout', r.stdout)
        return r.stdout

    @staticmethod
    def rows(out):
        rows = {}
        for line in out.splitlines():
            if line.startswith('row '):
                f = line[4:].split('|')
                d = {'name': f[1], 'author': f[2], 'version': f[3], 'tagline': f[4], 'tagline_en': f[5]}
                for x in f[6:]:
                    k, _, v = x.partition('=')
                    d[k] = v
                rows[f[0]] = d
        return rows

    @staticmethod
    def settings_of(out):
        return [l[4:].split('|') for l in out.splitlines() if l.startswith('set ')]

    FAULT = (f'lua:lua-camera:{STATUS_FAULTED}:script error at line 3', 'unmet:classic:globe')

    def test_more_than_256_mods(self):
        # every game-file mod that can be on has a row, and the ones that are off too
        with open(self.mods / 'lib.tsv', 'a', encoding='utf-8', newline='\n') as f:
            for i in range(300):
                r = list(next(r for r in LIB if r[1] == 'romfs'))
                r[0] = f'many-{i:03}'
                f.write('\t'.join(c.replace('\n', '\\n') for c in r) + '\n')
        for i in range(300):
            self.write(f'many-{i:03}/mod.json', json.dumps({'id': f'many-{i:03}', 'name': f'Many {i}'}))
        out = self.run_check('en', 'rows')
        rows = self.rows(out)
        self.assertEqual([i for i in range(300) if f'many-{i:03}' not in rows], [])
        self.assertNotIn('not shown', out)

    # ---- the card, in English
    def test_every_card_field(self):
        out = self.run_check('en', 'rows', extra=self.FAULT)
        rows = self.rows(out)
        w = rows['weather-core']
        self.assertEqual(w['name'], 'Weather Core')            # library.ini's name over mod.json's id
        self.assertEqual(w['author'], 'Card Author')            # the card's author over library.ini's
        self.assertEqual(w['version'], '1.3.0')
        self.assertEqual(w['tagline'], 'Rain "and" snow \u2014 sky second line')   # escapes decoded, one line
        self.assertEqual(w['tagline_en'], '')
        self.assertEqual(w['points'], 'one;two;three;four;five;six')
        self.assertIn('log mod catalog: weather-core: "points" holds more than 6; the rest left out', out)
        self.assertEqual(w['cat'], 'visuals')                   # the first of the list is the primary one
        self.assertEqual(w['cats'], 'visuals,other,audio')      # each once, the rest in the catalog's order; an unknown id is Other
        self.assertIn('"category" "nope" is not one of the catalog\'s; shown under Other', out)
        self.assertEqual(w['tags'], 'sky,rain')
        self.assertIn('tag "Bad Tag" is not [a-z0-9-]', out)
        self.assertEqual(w['cover'], 'card/cover.png')
        self.assertEqual(w['icon'], '')                         # outside the folder: the pattern shows
        self.assertIn('"icon" "../outside.png" is not a picture in the mod\'s folder', out)
        self.assertEqual(w['shots'], 'card/1.png,card/3.jpg')   # upper case and .webp (no decoder yet) dropped
        self.assertEqual(w['hue'], '200')
        self.assertEqual(w['docs'], 'https://example.org/docs')
        self.assertEqual(w['source'], '')                       # http: left out
        self.assertIn('"links.source" is not an https link', out)
        self.assertEqual(w['support'], 'https://x.org')
        self.assertIn('L', w['flags'])                          # library
        self.assertIn('D', w['flags'])
        self.assertIn('S', w['flags'])
        self.assertIn('R', w['flags'])
        self.assertEqual((w['scope'], w['coop']), ('1', '1'))
        self.assertEqual(w['applies'], '3')                     # area raised to restart: game files are read at start
        # states and reasons are cat_deps_apply's: off, not installed, too old
        self.assertEqual(w['needs'], 'pose-kit(>=1.2)Pose Kit=1,missing-mod()missing-mod=2,old-pose(^1.2)Old Pose=3')
        self.assertIn('a "depends" entry has no valid mod id', out)
        self.assertEqual(w['health'][:2], '2:')
        self.assertIn('Needs', w['health'])
        self.assertEqual(w['conflicts'], 'old-weather()Old Weather=4')
        self.assertEqual(w['rank'], '1')
        self.assertEqual(w['settings'], '3')
        self.assertEqual(w['maker'], '0')

    def test_what_only_our_mods_can_say(self):
        """The tutorial and the measured frame cost are read from our own folders alone; Save safe from anybody's."""
        said = {'card': {'perf': 'Small', 'perf_deck': 'Smaller', 'text': {'fr': {'perf': 'Faible'}}},
                'tutorial': {'id': 'x', 'pages': []}, 'saves_need': {'which': 'none'}}
        for mod in ('classic', 'old-weather'):
            self.write(f'{mod}/mod.json', json.dumps(said))
        out = self.run_check('en', 'facts')
        self.assertIn('facts classic|Small|Smaller|TS\n', out)
        self.assertIn('facts old-weather|||S\n', out)
        self.assertIn('facts classic|Faible|Smaller|TS\n', self.run_check('fr', 'facts'))

    # ---- "saves_need": what the mod says about the player's saves
    def saves(self, lang, *extra, **need):
        card = {'tagline': 'x'}
        if 'tr' in need:
            card['text'] = {'fr': {'saves_need': need.pop('tr')}}
        first = need.pop('card_first', False)
        parts = [('card', card), ('saves_need', need)]
        self.write('pose-kit/mod.json', json.dumps(dict(parts if first else parts[::-1])))
        self.log = self.run_check(lang, 'saves', 'rows', extra=extra)
        return [l[6:] for l in self.log.splitlines() if l.startswith('saves ')]

    def test_saves_need(self):
        self.assertEqual(self.saves('en', which='every', text='All of\nthem'), ['pose-kit|1|All of them'])
        self.assertEqual(self.saves('en', which='new'), ['pose-kit|2|'])
        self.assertEqual(self.saves('en', which='marked', flag='ours', text='Some'), ['pose-kit|3|Some'])

    def test_our_mods_say_it_as_their_pages_do(self):
        for folder in sorted((ROOT / 'tools/data/builtin-mods').iterdir()):
            page = (folder / 'README.md').read_text(encoding='utf-8')
            said = page.partition('<!-- turn-off -->')[2].lstrip().startswith('Your saves keep working')
            need = json.loads((folder / 'mod.json').read_text(encoding='utf-8')).get('saves_need')
            self.assertEqual(need == {'which': 'none'}, said, folder.name)

    def test_saves_need_translated(self):
        for first in (True, False):   # the card before the key or after it
            self.assertEqual(self.saves('fr', which='new', text='New ones', tr='Les nouvelles (\u00e9)', card_first=first),
                             ['pose-kit|2|Les nouvelles (\u00e9)'])
            self.assertEqual(self.saves('en', which='new', text='New ones', tr='Les nouvelles (\u00e9)', card_first=first),
                             ['pose-kit|2|New ones'])

    def test_saves_need_not_usable(self):
        for need in ({'which': 'some'}, {'text': 'x'}, {'which': 'marked'}, {'which': 'every', 'flag': 'ours'}):
            self.assertNotIn(True, [bool(int(l.split('|')[1])) for l in self.saves('en', **need)], need)
        self.assertEqual(self.saves('en', which='every', text='a' * 399), ['pose-kit|1|' + 'a' * 399])
        self.assertEqual(self.saves('en', which='every', text='a' * 400), ['pose-kit|1|'])   # never half a sentence
        self.assertIn('"saves_need.text" is longer than 399 bytes; left out', self.log)

    def test_saves_need_the_runtime_leaves_out(self):
        got = self.saves('en', 'snbad:pose-kit:its flag is not declared', which='marked', flag='nope', text='Some')
        self.assertEqual([l.split('|')[1] for l in got], ['0'])
        self.assertNotEqual(self.rows(self.log)['pose-kit']['fyi'], '')   # (the check's menu texts are stubs)
        self.saves('en', 'snbad:pose-kit:-', which='every')
        self.assertEqual(self.rows(self.log)['pose-kit']['fyi'], '')

    def test_name_from_mod_json_first(self):
        # mod.json's "name", then library.ini's, then the id
        self.write('pose-kit/mod.json', '{"name": "Pose Kit Deluxe"}')
        self.write('old-weather/mod.json', '{"name": ""}')
        rows = self.rows(self.run_check('en', 'rows', extra=self.FAULT))
        self.assertEqual(rows['pose-kit']['name'], 'Pose Kit Deluxe')
        self.assertEqual(rows['old-weather']['name'], 'Old Weather')
        self.assertIn('Pose Kit Deluxe', rows['weather-core']['needs'])

    def test_settings_texts_at_their_limits(self):
        # the longest texts a settings page allows reach the model whole: nothing is cut on the way to search
        words = [f'{i}' + 'a' * 31 for i in range(8)]
        page = {'version': 2, 'id': 'options', 'title': 'Long', 'fields': [
            {'id': 'pick', 'type': 'enum', 'default': 'one', 'label': 'L' * 96, 'description': 'D' * 400,
             'aliases': words,
             'options': [{'id': 'one', 'label': 'O' * 96}, {'id': 'two', 'label': 'Two'}]}],
            'text': {'fr': {'pick': 'é' * 96, 'pick.desc': 'à' * 400, 'pick.one': 'ô' * 96}}}
        self.write('pose-kit/mod.json', json.dumps({'settings': page}, ensure_ascii=False))
        out = self.run_check('fr', 'rows', extra=self.FAULT)
        s = [f for f in self.settings_of(out) if f[0] == 'pose-kit'][0]
        self.assertEqual((s[2], s[3], s[4], s[5]), ('é' * 96, 'à' * 400, ' '.join(words), 'ô' * 96))
        self.assertEqual((s[6], s[7]), ('L' * 96, 'D' * 400))

    def test_a_changed_setting_shows_at_once(self):
        # not only at the refresh every 3 s
        out = self.run_check('en', 'pageset:weather-core:fov:100', 'rows')
        self.assertIn('pageset 1 soon=1', out)
        self.assertEqual([f[5] for f in self.settings_of(out) if f[:2] == ['weather-core', 'fov']], ['100'])

    def test_an_option_named_aliases_is_no_search_word(self):
        page = {'version': 2, 'id': 'options', 'title': 'T', 'fields': [
            {'id': 'pick', 'type': 'enum', 'default': 'none', 'label': 'Pick',
             'options': [{'id': 'aliases', 'label': 'Other names'}, {'id': 'none', 'label': 'None'}]}],
            'text': {'fr': {'pick.aliases': 'Autres noms'}}}
        self.write('pose-kit/mod.json', json.dumps({'settings': page}))
        s = [f for f in self.settings_of(self.run_check('fr', 'rows')) if f[0] == 'pose-kit'][0]
        self.assertEqual((s[4], s[8]), ('', ''))

    def test_a_mod_whose_library_is_made(self):
        # as after a game update: on, and left out until the game has made the library of its .wasm
        BUILDING, UNBUILT, READY, ROOM = 8, 9, 10, 11
        WHY = 'its script can\'t be used: ' + 'a long reason with all of its words, ' * 7 + 'to the end'
        lib = [[*r[:2], '1', *r[3:]] if r[0] == 'json-lua' else r for r in LIB]
        lib = [[*r[:4], '0', *r[5:]] if r[0] == 'lua-camera' else r for r in lib]
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in lib) + '\n', encoding='utf-8', newline='\n')
        in_play = 0
        for manifest in ({'script': 'main.wasm', 'api': 2}, {'script': 'main.wasm', 'api': 2, 'rows': {}}):
            self.write('json-lua/mod.json', json.dumps(manifest))
            for view in ((), ('lua:json-lua:5:',), ('lua:json-lua:3:its library is missing',), ('lua:json-lua:a2:starts with the game',)):
                got = lambda n: self.rows(self.run_check('en', 'rows', extra=(*view, f'unmet:json-lua:{WHY}', f'unmet-is:{n}')))['json-lua']
                r = got(BUILDING)
                self.assertEqual((r['health'], r['making'], 'P' in r['flags']), ('0:', '1', False), (manifest, view))
                self.assertEqual(r['again'], '0')
                self.assertEqual(r['fyi'], 'being made ready')
                r = got(READY)
                self.assertEqual((r['health'], r['making'], r['applies'], 'P' in r['flags']), ('0:', '0', '3', True), (manifest, view))
                self.assertEqual(r['fyi'], 'from the next start')
                # it isn't for co-op and a room is on: nothing to restart for, unless it starts with the game
                r = got(ROOM)
                if r['applies'] == '3':
                    self.assertEqual((r['health'], 'P' in r['flags'], r['fyi']), ('0:', True, 'from the next start'), (manifest, view))
                    continue
                in_play += 1
                fault = '2:its library is missing' if ':3:' in ''.join(view) else '0:'   # a script that failed still says so
                self.assertEqual((r['health'], r['making'], 'P' in r['flags']), (fault, '0', False), (manifest, view))
                self.assertEqual(r['fyi'], 'after the co-op room')
                r = got(UNBUILT)
                self.assertEqual((r['making'], 'P' in r['flags']), ('0', False), (manifest, view))
                self.assertEqual((r['health'], r['again']), ('2:On, not loaded. ' + WHY, '1'))
        # files the game makes: how many parts are done
        r = self.rows(self.run_check('en', 'rows', extra=('unmet:json-lua:x', f'unmet-is:{BUILDING}', 'parts:3')))['json-lua']
        self.assertEqual((r['making'], r['fyi'], r['health']), ('2', 'made: 3 of 7', '0:'))
        # they are there, and its library is still being made: that takes seconds
        r = self.rows(self.run_check('en', 'rows', extra=('unmet:json-lua:x', f'unmet-is:{BUILDING}', 'parts:7')))['json-lua']
        self.assertEqual((r['making'], r['fyi'], r['health']), ('1', 'being made ready', '0:'))
        # off: when it would come in, for the questions asked before it is turned on. Nothing waits yet
        off = [[*r[:2], '0', *r[3:]] if r[0] == 'json-lua' else r for r in lib]
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in off) + '\n', encoding='utf-8', newline='\n')
        self.write('json-lua/mod.json', json.dumps({'script': 'main.wasm', 'api': 2}))
        for asked, applies in (('parts:0:next', '3'), ('parts:7', '0')):
            r = self.rows(self.run_check('en', 'rows', extra=('unmet:json-lua:x', asked)))['json-lua']
            self.assertEqual((r['on'], r['applies'], 'P' in r['flags']), ('0', applies, False), asked)
        self.write('json-lua/mod.json', json.dumps(manifest))
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in lib) + '\n', encoding='utf-8', newline='\n')
        # Try again asks for it once more, only where it could not be made
        out = self.run_check('en', 'again:json-lua', 'on', extra=('unmet:json-lua:x', f'unmet-is:{UNBUILT}')).splitlines()
        self.assertIn('again 0 0', out)
        self.assertIn('json-lua', [x for x in out if x.startswith('on')][0].split())
        self.assertIn('again -1 0', self.run_check('en', 'again:json-lua', extra=('unmet:json-lua:x', f'unmet-is:{BUILDING}')).splitlines())
        self.assertGreater(in_play, 0)
        # one script too many: the row says that, and that the rest of the mod waits for the next start
        over = [[*r[:4], '1', *r[5:]] if r[0] == 'json-lua' else r for r in lib]
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in over) + '\n', encoding='utf-8', newline='\n')
        r = self.rows(self.run_check('en', 'rows', extra=('unmet:json-lua:x', f'unmet-is:{READY}')))['json-lua']
        self.assertEqual((r['health'], r['fyi'], 'P' in r['flags']), ('1:On, but not running: only 64 script mods run at once', 'from the next start', True))
        # a part of a mod: the mod's row says it
        parts = [[*r[:2], '1', '0', *r[4:]] if r[0] == 'classic-ui' else r for r in lib]
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in parts) + '\n', encoding='utf-8', newline='\n')
        for n, making, fyi in ((BUILDING, '1', 'being made ready'), (READY, '0', 'from the next start')):
            r = self.rows(self.run_check('en', 'rows', extra=('unmet:classic-ui:x', f'unmet-is:{n}')))['classic']
            self.assertEqual((r['parts'], r['making'], r['fyi'], r['health']), ('1', making, fyi, '0:'))
        # one that could not be made: Try again is for that part alone, the parts that are off stay off
        two = [[*r[:2], '1' if r[0] == 'classic-ui' else '0', '0', *r[4:]] if r[5] == 'classic' else r for r in parts]
        two.append(['classic-more', 'romfs', '0', '0', '0', 'classic', 'Classic', 'X', '1.0.0', '', ''])
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in two) + '\n', encoding='utf-8', newline='\n')
        out = self.run_check('en', 'rows', 'on', 'again:classic', 'on', extra=('unmet:classic-ui:x', f'unmet-is:{UNBUILT}'))
        self.assertEqual(self.rows(out)['classic']['again'], '1')
        self.assertIn('again 0 0', out.splitlines())
        was, now = [x.split()[1:] for x in out.splitlines() if x.split(' ')[0] == 'on']
        self.assertEqual(was, now)
        self.assertNotIn('classic-more', now)
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in lib) + '\n', encoding='utf-8', newline='\n')
        self.write('lua-camera/mod.ini', 'id=lua-camera\napi=2\nlanguage=lua55-basic-v1\nversion=2.0.0\n')   # a package of its own
        r = self.rows(self.run_check('en', 'rows', extra=('lua:lua-camera:1:', 'unmet:lua-camera:x')))['lua-camera']
        self.assertEqual(r['health'], '0:')

    def test_a_mod_in_parts_goes_on_whole_or_not_at_all(self):
        lib = [[f'pack-{x}', 'romfs', '0', '0', '0', 'pack', f'Pack {x}', 'X', '1.0.0', '', ''] for x in 'abc']
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in lib) + '\n', encoding='utf-8', newline='\n')
        out = self.run_check('en', 'rows', 'full:pack-b', 'set:pack:1', 'on', 'full:', 'set:pack:1', 'on',
                             'stuck:pack-b', 'set:pack:0', 'on', 'stuck:', 'set:pack:0', 'on').splitlines()
        self.assertEqual([x.rstrip() for x in out if x in ('set -1', 'set 0') or x.split(' ')[0] == 'on'],
                         ['set -1', 'on', 'set 0', 'on pack-a pack-b pack-c', 'set -1', 'on pack-a pack-b pack-c', 'set 0', 'on'])

    def test_a_mod_json_over_1_mb_is_named_once(self):
        self.write('pose-kit/mod.json', json.dumps({'card': {'tagline': 'Too much'}, 'x-notes': 'x' * (1 << 20)}))
        out = self.run_check('en', 'rows', 'switch:old-pose:1', 'switch:old-pose:0', 'rows')
        self.assertEqual(self.rows(out)['pose-kit']['tagline'], 'Poses.')
        self.assertEqual(out.count('log mod catalog: pose-kit: mod.json is over 1 MB and not read\n'), 1, out)

    # ---- the thread that builds the rows
    def test_nobody_asks_nothing_wakes(self):
        out = self.run_check('en', 'rows', 'idle:5500', 'rows')
        self.assertIn('idle waits=0\n', out)
        first, _, second = out.partition('idle waits=')
        a, b = self.rows(first)['weather-core']['on'], self.rows(second)['weather-core']['on']
        self.assertEqual((a, b), ('1', '0'))   # and the next one to ask gets what changed meanwhile

    def test_without_memory_there_is_no_list(self):
        for n in range(1, 10):
            out = self.run_check('en', f'nomem:{n}', 'install')
            if 'rows 9\n' in out:
                break
            self.assertEqual(out, 'log mod catalog: out of memory; the list stays empty\nrows 0\n', n)
        self.assertGreaterEqual(n, 4)          # each of them was tried
        self.assertIn('rows 9\n', out)

    def test_rules_left_out_is_a_note(self):
        rows = self.rows(self.run_check('en', 'rows', extra=('rules-off:classic',)))
        self.assertEqual(rows['classic']['health'], '1:Its rules are off')

    def test_fallbacks_and_old_mods(self):
        rows = self.rows(self.run_check('en', 'rows', extra=self.FAULT))
        self.assertNotIn('not-here', rows)                     # in the library, not installed: not listed
        self.assertEqual(len(rows), 9)
        p = rows['pose-kit']                                    # no mod.json at all: a plain card from library.ini
        self.assertEqual((p['name'], p['author'], p['tagline'], p['cat']), ('Pose Kit', 'Poser', 'Poses.', 'other'))
        self.assertEqual((p['on'], p['rank'], p['flags']), ('0', '0', 'DR'))
        self.assertEqual(p['coop'], '2')                        # no "coop" declared: UNKNOWN (CAT_COOP_UNKNOWN), not BOTH
        self.assertEqual(rows['weather-core']['coop'], '1')   # declared local stays local
        b = rows['broken-json']                                 # not JSON: still listed, plain card
        self.assertEqual((b['name'], b['tagline']), ('Broken', 'Plain card.'))
        c = rows['lua-camera']                                  # mod.ini: name, version, requires as depends
        self.assertEqual(c['coop'], '1')                        # and its coop, when no mod.json gives one
        self.assertEqual((c['name'], c['version']), ('Lua Camera', '2.0.0'))
        self.assertEqual(c['needs'], 'pose-kit()Pose Kit=1,lua-core()lua-core=2')
        self.assertIn('U', c['flags'])
        # a missing need outranks the fault and the limit's note: blocked, and the reason says which
        self.assertEqual(c['health'][:2], '2:')
        self.assertIn('lua-core', c['health'])
        j = rows['json-lua']                                    # a Lua mod from mod.json alone
        self.assertEqual((j['name'], j['version'], j['tagline'], j['cat']), ('Json Lua', '3', 'Say "hi" \\ \u00e9', 'other'))
        self.assertEqual(rows['classic']['applies'], '3')       # built in, with game files: the next start
        self.assertEqual(rows['classic-ui']['applies'], '0')    # built in, only a feature's switch: at once
        k = rows['classic']                                     # built in: ours, never removable; its parts counted
        self.assertEqual((k['maker'], k['flags'], k['parts']), ('1', 'BD', '1'))
        self.assertEqual(k['tagline'], 'Classic \U0001F600 look')
        self.assertNotEqual(k['hue'], '400')                    # out of range: the hue from the id stays
        self.assertEqual(k['health'], '2:On, not loaded: needs globe')
        o = rows['old-weather']
        self.assertEqual(o['health'], '1:Conflicts with Weather Core')   # a note on both sides (mod_catalog_deps.c's text)
        self.assertEqual(o['rank'], '2')

    def test_merge_health_in_words(self):
        # a mod a higher one already contains is no attention, only the quiet note
        rows = self.rows(self.run_check('en', 'rows', extra=('tag:classic:4:adds nothing',)))
        self.assertEqual(rows['classic']['health'], '0:')
        self.assertEqual(rows['classic']['fyi'], 'A mod above it already makes every change it makes: nothing to do.')
        rows = self.rows(self.run_check('en', 'rows', extra=('tag:classic:1:2 left out',)))
        self.assertEqual(rows['classic']['health'], '1:Some of its changes are left out (2 left out).')

    # ---- values set alike are a quiet note, values set differently are attention until acknowledged
    SAME = 'lap:classic:weather-core:bdat/common.bdat:1A2B3C4D:FLD_Thing:5:0:11:11'
    DIFF = 'lap:classic:weather-core:bdat/common.bdat:5E6F7A8B::3:2:22:33'

    def test_values_set_alike_are_a_quiet_note(self):
        # (weather-core's own health is a missing dependency: its quiet note is checked, classic's health)
        rows = self.rows(self.run_check('en', 'rows', extra=(self.SAME,)))
        self.assertEqual(rows['classic']['health'], '0:')
        self.assertEqual(rows['classic']['fyi'], 'Makes some of the same changes as Weather Core: nothing to do.')
        # (by the catalog's name; a row built after this one in the very first build is named by its id until the next)
        self.assertIn(rows['weather-core']['fyi'], ['Makes some of the same changes as %s: nothing to do.' % n
                                                    for n in ('Classic', 'classic')])
        out = self.run_check('en', 'clashes:classic', extra=(self.SAME,))
        self.assertNotIn('clash ', out)
        # a mod a higher one already contains names it
        rows = self.rows(self.run_check('en', 'rows', extra=(self.SAME, 'tag:classic:4:adds nothing')))
        self.assertEqual(rows['classic']['fyi'], 'Weather Core already makes every change it makes: nothing to do.')

    def test_values_set_differently_are_attention_on_both(self):
        out = self.run_check('en', 'rows', 'clashes:classic', 'clashes:weather-core', extra=(self.DIFF,))
        rows = self.rows(out)
        self.assertEqual(rows['classic']['health'],
                         '1:Weather Core sets table 5E6F7A8B of common differently and wins (above it in Load order).')
        won = 'lap:weather-core:classic:bdat/common.bdat:5E6F7A8B::3:2:33:22'
        rows = self.rows(self.run_check('en', 'rows', extra=(won,)))
        self.assertEqual(rows['classic']['health'],
                         '1:Weather Core sets table 5E6F7A8B of common differently; this mod wins (above it in Load order).')
        self.assertIn('clash weather-core|table 5E6F7A8B of common|0|0|2|Weather Core', out)
        self.assertIn('clash classic|table 5E6F7A8B of common|1|0|2|Weather Core', out)
        # two tables: a count
        two = self.DIFF.replace('5E6F7A8B::', '0000ABCD:FLD_Other:')
        rows = self.rows(self.run_check('en', 'rows', extra=(self.DIFF, two)))
        self.assertEqual(rows['classic']['health'],
                         '1:Other mods set some of the same values differently (2): see Settings.')
        # a mod that is off has no attention
        rows = self.rows(self.run_check('en', 'switch:classic:0', 'rows', extra=(self.DIFF,)))
        self.assertEqual(rows['classic']['health'], '0:')

    def test_an_acknowledgement_fits_when_the_list_is_full(self):
        # the oldest whose mods don't clash now makes room; the first line's mods do
        line = '%s weather-core bdat/common.bdat %08X 0000000000000001 0000000000000001'
        full = [line % ('old-weather', 0x5E6F7A8B)] + [line % ('gone', i) for i in range(1, 512)]
        (self.settings / 'mod-catalog-acks.txt').write_text('\n'.join(full) + '\n', encoding='utf-8', newline='\n')
        out = self.run_check('en', 'ack:classic:0:1', 'rows', 'acks',
                             extra=(self.DIFF, self.DIFF.replace('classic', 'old-weather')))
        self.assertEqual(self.rows(out)['classic']['health'], '0:')
        kept = next(l for l in out.splitlines() if l.startswith('acks '))[5:].rstrip(';').split(';')
        self.assertEqual((kept[:2], len(kept)), ([full[0], full[2]], 512))
        self.assertIn('classic weather-core', kept[-1])

    def test_the_next_start_counts_before_the_restart(self):
        # turned on together, before a restart: checking, then who wins, by the merge made ahead
        out = self.run_check('en', 'next:1', 'rows', extra=(self.DIFF, 'ahead'))
        rows = self.rows(out)
        self.assertEqual((rows['classic']['health'], rows['classic']['unsure']), ('0:', '1'))
        self.assertEqual(rows['old-weather']['unsure'], '0')   # in no table: nothing to check
        out = self.run_check('en', 'next:1', 'next:2', 'rows', 'clashes:classic', 'ack:classic:0:1', extra=(self.DIFF, 'ahead'))
        rows = self.rows(out)
        self.assertEqual(rows['classic']['health'],
                         '1:Weather Core sets table 5E6F7A8B of common differently and wins (above it in Load order).')
        self.assertEqual(rows['classic']['unsure'], '0')
        self.assertIn('clash weather-core|table 5E6F7A8B of common|0|0|2|Weather Core', out)
        # let it win: the same after the restart, when it is this run's merge that says so
        rows = self.rows(self.run_check('en', 'rows', extra=(self.DIFF,)))
        self.assertEqual(rows['classic']['health'], '0:')
        # back as this run has it: nothing of the next start is left
        rows = self.rows(self.run_check('en', 'next:2', 'next:0', 'rows', extra=(self.DIFF, 'ahead')))
        self.assertEqual((rows['classic']['health'], rows['classic']['unsure']), ('0:', '0'))
        # data the merge didn't get to: at the next start
        rows = self.rows(self.run_check('en', 'next:2', 'rows', extra=('unknown:classic',)))
        self.assertEqual((rows['classic']['health'], rows['classic']['unsure']), ('0:', '2'))

    def test_no_merge_ahead_in_play(self):
        out = self.run_check('en', 'rows', 'in-play', extra=(self.DIFF,))
        self.assertIn("menu closed: the next start's tables were not asked for", out)
        self.assertIn("menu open: the next start's tables were asked for", out)

    def test_an_acknowledgement_quiets_both_and_comes_back_on_a_change(self):
        out = self.run_check('en', 'ack:classic:0:1', 'rows', 'clashes:weather-core', 'acks', extra=(self.DIFF,))
        self.assertIn('ack 1', out)
        rows = self.rows(out)
        self.assertEqual(rows['classic']['health'], '0:')
        self.assertIn('clash classic|table 5E6F7A8B of common|1|1|2|Weather Core', out)   # listed, acknowledged
        self.assertIn('acks classic weather-core bdat/common.bdat 5E6F7A8B 0000000000000022 0000000000000033;', out)
        # kept for the next start
        rows = self.rows(self.run_check('en', 'rows', extra=(self.DIFF,)))
        self.assertEqual(rows['classic']['health'], '0:')
        # the lower mod's values there change: attention again
        changed = self.DIFF.replace(':22:33', ':22:34')
        out = self.run_check('en', 'rows', 'clashes:classic', extra=(changed,))
        self.assertTrue(self.rows(out)['classic']['health'].startswith('1:Weather Core sets'))
        self.assertIn('clash weather-core|table 5E6F7A8B of common|0|0|2|Weather Core', out)
        # the higher one's too
        rows = self.rows(self.run_check('en', 'rows', extra=(self.DIFF.replace(':22:33', ':23:33'),)))
        self.assertEqual(rows['classic']['health'][:2], '1:')
        # the priority turns round: the other one wins now, so it is asked again
        swapped = 'lap:weather-core:classic:bdat/common.bdat:5E6F7A8B::3:2:33:22'
        rows = self.rows(self.run_check('en', 'rows', extra=(swapped,)))
        self.assertEqual(rows['classic']['health'][:2], '1:')
        # undo: attention again, the line gone from the file
        out = self.run_check('en', 'ack:classic:0:0', 'rows', 'acks', extra=(self.DIFF,))
        self.assertEqual(self.rows(out)['classic']['health'][:2], '1:')
        self.assertIn('acks \n', out)

    def test_settings_are_named_in_a_players_words(self):
        # our own words for the tables mods change most (SCL_SquadRewardList is 83590117), down to a column we
        # name (money, D47E2946) when every value set differently is in it; the table id only as the fallback
        table = 'lap:classic:weather-core:bdat/common.bdat:83590117::3:2:22:33'
        rows = self.rows(self.run_check('en', 'rows', extra=(table,)))
        self.assertEqual(rows['classic']['health'],
                         '1:Weather Core sets squad mission rewards differently and wins (above it in Load order).')
        out = self.run_check('en', 'rows', 'clashes:classic', extra=(table + ':D47E2946',))
        self.assertEqual(self.rows(out)['classic']['health'],
                         '1:Weather Core sets credits from squad missions differently and wins (above it in Load order).')
        self.assertIn('clash weather-core|credits from squad missions|0|0|2|Weather Core', out)
        # a column we don't name: the table's words; the JSON stem's name gives way to ours
        out = self.run_check('en', 'clashes:classic', extra=(table.replace('83590117:', '83590117:SCL_SquadRewardList')
                                                              + ':0BADC0DE',))
        self.assertIn('clash weather-core|squad mission rewards|0|0|2|Weather Core', out)
        # a "_ms" text table (MultiQuest_Title_ms, 7979EFA5)
        out = self.run_check('en', 'clashes:classic', extra=(table.replace('83590117', '7979EFA5'),))
        self.assertIn('clash weather-core|online missions (texts)|0|0|2|Weather Core', out)
        # in another menu language
        out = self.run_check('fr', 'clashes:classic', extra=(table + ':D47E2946',))
        self.assertIn('clash weather-core|crédits des missions|0|0|2|Weather Core', out)

    def test_parts_of_one_card_are_one_mod(self):
        # parts of one library group fold into one card: overlaps between them are the card's own business (no note,
        # no attention), a part's overlaps with other mods show on the card
        with open(self.mods / 'lib.tsv', 'a', encoding='utf-8', newline='\n') as f:
            for part, name in (('all', 'All tweaks'), ('more', 'More tweaks')):
                f.write('\t'.join(['tw.' + part, 'romfs', '1', '0', '0', 'tw', name, 'Tw', '1.0.0', '', '',
                                   'Tweaks', 'library', part]) + '\n')
                (self.mods / ('tw.' + part) / 'romfs').mkdir(parents=True)
        inner = 'lap:tw.more:tw.all:bdat/common.bdat:0000ABCD::0:4:1:2'
        alike = 'lap:tw.more:tw.all:bdat/common.bdat:0000ABCE::5:0:1:1'
        out = self.run_check('en', 'rows', 'clashes:tw', 'clashes:tw.more',
                             extra=(inner, alike, 'tag:tw.more:4:adds nothing'))
        rows = self.rows(out)
        self.assertIn('tw', rows)
        self.assertEqual(rows['tw']['health'], '0:')
        self.assertEqual(rows['tw']['fyi'], '')
        self.assertNotIn('clash ', out)
        # with another mod: on the card, by the part's name
        lap = 'lap:tw.more:weather-core:bdat/common.bdat:5E6F7A8B::3:2:22:33'
        out = self.run_check('en', 'rows', 'clashes:tw', extra=(inner, lap))
        self.assertEqual(self.rows(out)['tw']['health'], '1:More tweaks: Weather Core sets table 5E6F7A8B of common '
                                                         'differently and wins (above it in Load order).')
        self.assertEqual(out.count('clash '), 1)

    def test_lua_health(self):
        self.write('lua-camera/mod.ini', 'id=lua-camera\napi=2\nlanguage=lua55-basic-v1\nversion=2.0.0\n')
        rows = self.rows(self.run_check('en', 'rows', extra=self.FAULT))
        self.assertEqual(rows['lua-camera']['health'], '1:script error at line 3')
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertEqual(rows['lua-camera']['health'], '1:On, but not running: only 64 script mods run at once')

    def test_when_a_script_mod_switches(self):
        """By its files (mod_in_play.c), not by its card: at once, or from the next start with a part that only a start reads."""
        for more, want in (({}, '0'), ({'applies': 'area'}, '0'), ({'applies': 'restart'}, '0'),
                           ({'credits': [{'names': ['Ann']}], 'saves_need': {'which': 'none'}, 'positions': {'back': [1]}}, '0'), ({'regions': []}, '3'), ({'api': 1}, '3')):
            self.write('json-lua/mod.json', json.dumps({'script': 'main.lua', 'api': 2, 'card': {'author': 'Ann'}, **more}))
            for extra in ((), ('lua:json-lua:2:',)):
                self.assertEqual(self.rows(self.run_check('en', 'rows', extra=extra))['json-lua']['applies'], want, (extra, more))
        self.write('json-lua/mod.json', json.dumps({'script': 'main.lua', 'api': 2, 'card': {'author': 'Ann'}}))
        self.assertEqual(self.rows(self.run_check('en', 'rows', extra=('lua:json-lua:1:',)))['json-lua']['applies'], '0')   # it runs
        for status in 'a1', 'a2':   # a part only the running script knows of (a menu entry it registered), whatever its files say
            self.assertEqual(self.rows(self.run_check('en', 'rows', extra=(f'lua:json-lua:{status}:',)))['json-lua']['applies'], '3', status)
        self.write('json-lua/romfs/a.bin', 'x')
        self.assertEqual(self.rows(self.run_check('en', 'rows'))['json-lua']['applies'], '3')

    def test_when_a_mod_without_a_script_switches(self):
        """One that only draws, has a page or has rules comes and goes at once; with a part that only a start reads it waits."""
        (self.mods / 'pose-kit/romfs').rmdir()
        for more, want in (({'draw': 'main.wasm', 'requires': ['wasm-draw']}, '0'), ({'menu': {'screen': 'main.wasm'}, 'requires': ['mod-screens']}, '0'),
                           ({'logic': {}}, '0'), ({'draw': 'main.wasm', 'regions': []}, '3')):
            with self.subTest(more=more):
                self.write('pose-kit/mod.json', json.dumps(more))
                out = self.run_check('en', 'rows', 'switch:pose-kit:1', 'rows', env={**os.environ, 'NO_FILES': 'pose-kit'})
                off, on = (self.rows('row weather-core|' + r)['pose-kit'] for r in out.split('row weather-core|')[1:])
                self.assertEqual((off['applies'], on['on'], on['applies'], 'P' in on['flags'], on['waits']), (want, '1', want, want == '3', '1' if want == '3' else '0'))
        # a setting read at the start waits for one only while the mod is on
        self.write('pose-kit/mod.json', json.dumps({'logic': {}, 'settings': {'version': 2, 'id': 'options', 'title': 'T', 'fields': [
            {'id': 'size', 'type': 'integer', 'default': 1, 'min': 0, 'max': 9, 'label': 'Size', 'applies': 'next-start'}]}}))
        out = self.run_check('en', 'rows', 'pageset:pose-kit:size:2', 'rows', 'switch:pose-kit:1', 'rows', env={**os.environ, 'NO_FILES': 'pose-kit'})
        off, changed, on = (self.rows('row weather-core|' + r)['pose-kit']['waits'] for r in out.split('row weather-core|')[1:])
        self.assertEqual((off, changed), ('0', '0'))
        self.assertNotEqual(on, '0')
        self.write('pose-kit/mod.json', json.dumps({'draw': 'main.wasm'}))
        self.write('pose-kit/romfs/a.bin', 'x')
        self.assertEqual(self.rows(self.run_check('en', 'rows'))['pose-kit']['applies'], '3')

    def test_settings_in_english(self):
        sets = self.settings_of(self.run_check('en', 'rows'))
        # the last two: value and default as mod-settings/<folder>.ini writes them
        self.assertEqual(sets[0], ['weather-core', 'fov', 'Sky width', 'How wide the sky is.', 'fov zoom', '80', '', '', '',
                                   'i:80', 'i:80'])
        self.assertEqual(sets[1], ['weather-core', 'rain', 'Rain', '', 'drops', 'On', '', '', '', 'b:1', 'b:1'])
        self.assertEqual(sets[2], ['weather-core', 'mode', 'Mode', '', '', 'Calm', '', '', '', 'e:calm', 'e:calm'])
        (self.settings / 'weather-core.ini').write_text('version=1\nfov=i:95\nrain=b:0\nmode=e:storm\n', newline='\n')
        sets = self.settings_of(self.run_check('en', 'rows'))
        self.assertEqual([s[5:] for s in sets], [['95', '', '', '', 'i:95', 'i:80'], ['Off', '', '', '', 'b:0', 'b:1'],
                                                 ['Storm', '', '', '', 'e:storm', 'e:calm']])

    # ---- the menu in another language
    def test_menu_language_and_english_search(self):
        out = self.run_check('fr', 'rows', 'search:CLIMAT', 'search:weather for', 'search:FOV', 'search:CHAMP',
                             'search:sky width')
        w = self.rows(out)['weather-core']
        self.assertEqual(w['tagline'], 'Climat')
        self.assertEqual(w['tagline_en'], 'Rain "and" snow \u2014 sky second line')
        self.assertEqual(w['points'], 'Un')
        self.assertEqual(self.rows(out)['pose-kit']['tagline'], 'Poses.')   # no French text: English
        sets = self.settings_of(out)
        self.assertEqual(sets[0], ['weather-core', 'fov', 'Largeur du ciel', 'How wide the sky is.', 'champ', '80',
                                   'Sky width', '', 'fov zoom', 'i:80', 'i:80'])
        self.assertEqual(sets[1][5], 'Activé')
        self.assertEqual(sets[2][5], 'Calme')
        lines = out.splitlines()
        i = lines.index('search weather-core')
        self.assertEqual(lines[i + 1], 'settings')
        self.assertEqual(lines[i + 2], 'search')   # "weather for": library.ini's English text is not the card's
        self.assertEqual(lines[i + 4:i + 6], ['search weather-core', 'settings fov'])   # FOV: English alias, any case
        self.assertEqual(lines[i + 6:i + 8], ['search weather-core', 'settings fov'])   # CHAMP: French alias, folded
        self.assertEqual(lines[i + 8:i + 10], ['search weather-core', 'settings fov'])  # the English label

    def test_cyrillic_folding(self):
        out = self.run_check('en', 'has:Ёлка и ЕЖ:елка', 'has:Ёлка и ЕЖ:еж', 'has:Ёлка:ЁЛКА', 'has:АБВ:абг',
                             'has:abc:', 'has:Ab:aB', 'has:€uro€:€')
        self.assertEqual([l for l in out.splitlines() if l.startswith('has')],
                         ['has 1', 'has 1', 'has 1', 'has 0', 'has 0', 'has 1', 'has 1'])

    # ---- turned on or off after the start: pending
    def test_switched_after_the_start(self):
        out = self.run_check('en', 'rows', 'switch:pose-kit:1', 'rows', 'switch:pose-kit:0', 'rows')
        runs = out.split('row weather-core|')
        self.assertEqual(len(runs), 4, out)
        start, on, off = (self.rows('row weather-core|' + r) for r in runs[1:])
        self.assertEqual((start['pose-kit']['on'], 'P' in start['pose-kit']['flags']), ('0', False))
        self.assertEqual((on['pose-kit']['on'], 'P' in on['pose-kit']['flags']), ('1', True))   # waits for the next start
        self.assertEqual(on['weather-core']['needs'].split(',')[0], 'pose-kit(>=1.2)Pose Kit=0')
        self.assertEqual((off['pose-kit']['on'], 'P' in off['pose-kit']['flags']), ('0', False))   # back as it started
        self.assertEqual(off['weather-core']['needs'].split(',')[0], 'pose-kit(>=1.2)Pose Kit=1')

    # ---- XCX_CATALOG_DUMP=1
    def test_the_dump_lists_every_row_and_setting(self):
        out = self.run_check('en', 'dump', env={**os.environ, 'XCX_CATALOG_DUMP': '1'})
        self.assertIn('log catalog dump: 9 rows, 3 settings\n', out)
        rows = [l for l in out.splitlines() if l.startswith('log catalog row: ')]
        self.assertEqual(sorted(l[17:].split(' | ')[0] for l in rows), sorted(r[0] for r in LIB if r[1] != '-'))
        w = next(l for l in rows if l.startswith('log catalog row: weather-core | '))
        self.assertIn(' | Weather Core | Card Author | 1.3.0 | Rain ', w)
        self.assertIn(' | cat=visuals flags=', w)
        self.assertIn(' health=2 Needs missing-mod: not installed | needs=pose-kit>=1.2=1,missing-mod=2,old-pose^1.2=3 | ', w)
        self.assertTrue(w.endswith(' hue=200 | source=Imported'), w)
        self.assertIn('log catalog setting: weather-core.fov | Sky width | 80 | aliases=fov zoom', out.splitlines())

    def test_no_dump_and_no_list_unless_asked(self):
        env = {k: v for k, v in os.environ.items() if k != 'XCX_CATALOG_DUMP'}
        self.assertEqual(self.run_check('en', 'dump', env=env), 'dump off\n')


class CatalogDumpSwitchTest(unittest.TestCase):
    """The switch reaches the dump: the boot calls it, and XCX_CATALOG_DUMP is a test key (which turns the hooks on)."""

    def test_the_boot_calls_it_once_the_mods_folder_is_ready(self):
        boot = (ROOT / 'runtime/boot.c').read_text(encoding='utf-8')
        body = boot[boot.index('void rt_boot(void) {'):]
        body = re.sub(r'//.*', '', body[:body.index('\n}\n')])
        call = re.search(r'if \(TEST_HOOKS_ON\(\)\) \{[^}]*\bcat_dump_start\(\);', body)
        self.assertIsNotNone(call)
        # the capabilities too: a mod that needs one would seem to need a newer game
        for before in ('builtin_mods_install();', 'mod_carry_run();', 'mod_capabilities_publish();'):
            self.assertLess(body.index(before), call.start(), before)

    def test_it_is_a_test_key(self):
        rows = (ROOT / 'runtime/cfg_rows/test_mod_catalog.inc').read_text(encoding='utf-8')
        self.assertRegex(rows, r'(?m)^CFG_KEY\("CATALOG_DUMP"\)')
        self.assertIn('test_key_set("XCX_CATALOG_DUMP")', (ROOT / 'runtime/mod_catalog_dump.c').read_text(encoding='utf-8'))

    def test_a_plain_start_never_turns_the_list_on(self):
        """It takes about 23 MB and a thread: the mods tab, the dump, the safe start's box and the question about a save, each once
        it is up."""
        calls = [p.name for p in sorted((ROOT / 'runtime').rglob('*.c*'))
                 if 'cat_source_install();' in p.read_text(encoding='utf-8')]
        self.assertEqual(sorted(calls), ['catalog_safestart.cpp', 'catalog_window.cpp', 'mod_catalog_dump.c', 'saves_ask.cpp'])
        for name, start, before in (('catalog_safestart', 'bool catalog_safestart_draw(', 'if (!kit::box_begin('),
                                    ('saves_ask', 'bool saves_ask_tick(', 'if (!saves_need_asking(')):
            box = (ROOT / f'runtime/ui/{name}.cpp').read_text(encoding='utf-8')
            box = box[box.index(start):]
            self.assertLess(box.index(before), box.index('cat_source_install();'))


if __name__ == '__main__':
    unittest.main()
