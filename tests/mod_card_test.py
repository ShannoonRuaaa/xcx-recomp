"""What a mod says about itself in mod.json and mod.ini (docs/mod-catalog-cards.md), as runtime/mod_catalog_card.c reads it:
the card in English and translated, what is dropped and what the log says, and the health its needs and conflicts give it.

    python tests/mod_card_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RT = ROOT / 'runtime'


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


WEATHER = {
    'id': 'weather-core', 'name': 'Weather Core', 'version': '1.3.0', 'features': [],
    'card': {
        'author': 'Card Author',
        'tagline': 'Rain "and" snow \u2014 sky\nsecond \u202eline',
        'points': ['one', 'two', 'three', 'four', 'five', 'six', 'seven', 'eight', 'nine'],
        'category': ['visuals', 'audio', 'visuals', 'nope'],
        'tags': ['sky', 'Bad Tag', 'rain'],
        'library': True,
        'cover': 'card/cover.png',
        'icon': '../outside.png',
        'gallery': ['card/1.png', 'card/2.PNG', {'file': 'card/3.jpg', 'caption': 'Snow', 'text': {'fr': 'Neige'}}, 'card/4.webp'],
        'hue': 200,
        'links': {'docs': 'https://example.org/docs', 'source': 'http://example.org/src', 'support': 'https://x.org'},
        'video': 'https://example.org/video',
        'text': {'fr': {'name': 'Climat', 'tagline': 'Pluie et neige', 'points': ['Un']}, 'zh-Hans': {'tagline': 'Tiānqì'}},
        'later-key': {'nested': [1, 2, {'a': None}]},
    },
    'scope': 'save', 'coop': 'local', 'applies': 'area',
    'depends': [{'id': 'pose-kit', 'version': '>=1.2'}, 'missing-mod', {'id': 'Bad Id'},
                {'id': 'old-pose', 'version': '^1.2'}],
    'conflicts': ['old-weather'],
    'settings': {'version': 2, 'id': 'options', 'title': 'Weather', 'fields': []},
}


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.build.cleanup)
        cls.exe = Path(cls.build.name) / ('mod_card_check' + ('.exe' if os.name == 'nt' else ''))
        san = ['-static'] if os.name == 'nt' else ['-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
        files = ['card', 'category', 'paths', 'deps', 'version']
        subprocess.run([clang(), '-O1', '-std=gnu17', '-pthread', '-Wall', '-Wextra', '-Werror', *san, f'-I{RT}',
                        str(ROOT / 'tests/mod_card_check.c'), *[str(RT / f'mod_catalog_{f}.c') for f in files],
                        '-o', str(cls.exe)], check=True)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.mods = Path(tmp.name)

    def write(self, rel, text):
        p = self.mods / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(text if isinstance(text, bytes) else (text if isinstance(text, str) else json.dumps(text)).encode())
        return p

    def run_check(self, *args):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, encoding='utf-8', timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])
        return r.stdout

    def rows(self, lang, *ids):
        """{id: {key: text}} of the mods, in self.log what the log would say."""
        out = self.run_check('rows', self.mods, lang, *ids).splitlines()
        self.log = '\n'.join(l for l in out if l.startswith('log '))
        rows = {}
        for line in out:
            if line.startswith('row '):
                mod, *fields = line[4:].split('|')
                rows[mod] = dict(f.split('=', 1) for f in fields)
        return rows

    def card(self, lang='en', **mod):
        self.write('m/mod.json', mod)
        return self.rows(lang, 'm')['m']

    def raw(self, text):
        """The row of a mod.json given as text or bytes; None when it is refused as not JSON."""
        self.write('m/mod.json', text)
        row = self.rows('en', 'm')['m']
        return None if 'not JSON' in self.log else row

    def test_every_field(self):
        self.write('weather-core/mod.json', WEATHER)
        self.write('pose-kit/mod.json', {'name': 'Pose Kit', 'version': '1.3.0'})
        self.write('old-pose/mod.json', {'name': 'Old Pose', 'version': '1.0.0'})
        self.write('old-weather/mod.json', {'name': 'Old Weather', 'version': '0.9.0'})
        rows = self.rows('en', '+weather-core', 'pose-kit', 'old-pose', '+old-weather')
        w = rows['weather-core']
        self.assertEqual((w['name'], w['name_en'], w['author'], w['version']), ('Weather Core', '', 'Card Author', '1.3.0'))
        self.assertEqual(w['tagline'], 'Rain "and" snow \u2014 sky second line')   # escapes decoded, one line
        self.assertEqual(w['points'], 'one;two;three;four;five;six')
        self.assertIn('log weather-core: "points" holds more than 6; the rest left out', self.log)
        self.assertEqual(w['cat'], 'visuals')                   # the first of the list is the primary one
        self.assertEqual(w['cats'], 'other,visuals,audio')      # each once; an unknown id is Other
        self.assertIn('"category" "nope" is not one of the catalog\'s; shown under Other', self.log)
        self.assertEqual(w['tags'], 'sky,rain')
        self.assertIn('tag "Bad Tag" is not [a-z0-9-]', self.log)
        self.assertEqual((w['cover'], w['icon']), ('card/cover.png', ''))   # outside the folder: left out
        self.assertIn('"icon" "../outside.png" is not a picture in the mod\'s folder', self.log)
        self.assertEqual(w['shots'], 'card/1.png:,card/3.jpg:Snow')   # upper case and .webp left out
        self.assertIn('WebP pictures are not read', self.log)
        self.assertEqual(w['hue'], '200')
        self.assertEqual((w['docs'], w['source'], w['support']), ('https://example.org/docs', '', 'https://x.org'))
        self.assertIn('"links.source" is not an https link', self.log)
        self.assertEqual((w['video'], w['library']), ('https://example.org/video', '1'))
        self.assertEqual((w['scope'], w['coop'], w['applies']), ('1', '1', '1'))
        self.assertEqual(w['needs'], 'pose-kit(>=1.2)Pose Kit=1,missing-mod()missing-mod=2,old-pose(^1.2)Old Pose=3')
        self.assertIn('a "depends" entry has no valid mod id', self.log)
        self.assertEqual(w['conflicts'], 'old-weather()Old Weather=4')
        self.assertEqual(w['health'], '2:missing missing-mod')
        self.assertEqual(rows['old-weather']['health'], '1:clash Weather Core')   # said on both sides

    def test_another_language(self):
        self.write('weather-core/mod.json', WEATHER)
        w = self.rows('fr', 'weather-core')['weather-core']
        self.assertEqual((w['name'], w['name_en'], w['tagline'], w['points']), ('Climat', 'Weather Core', 'Pluie et neige', 'Un'))
        self.assertEqual(w['shots'], 'card/1.png:,card/3.jpg:Neige')
        w = self.rows('zh-Hans', 'weather-core')['weather-core']
        self.assertEqual((w['name'], w['tagline'], w['points']), ('Weather Core', 'Tiānqì', 'one;two;three;four;five;six'))   # English where it has none
        self.assertIn('card/3.jpg:Snow', w['shots'])
        swapped = dict(reversed(WEATHER.items()))   # the card before the name
        self.write('weather-core/mod.json', swapped)
        w = self.rows('fr', 'weather-core')['weather-core']
        self.assertEqual((w['name'], w['name_en']), ('Climat', 'Weather Core'))

    def test_a_plain_card(self):
        (self.mods / 'bare').mkdir()
        self.write('broken/mod.json', '{"name": "Broken", "card": {"tagline": "x"}')
        self.write('list/mod.json', '[1]')
        rows = self.rows('en', 'bare', 'broken', 'list')
        for mod, r in rows.items():
            self.assertEqual((r['name'], r['tagline'], r['cat'], r['health']), (mod, '', 'other', '0:'))
            self.assertEqual((r['scope'], r['coop'], r['applies']), ('0', '2', '0'))   # co-op: unknown, not "both"
            self.assertIn(int(r['hue']), range(360))
        self.assertEqual(re.findall(r'log (\S+): not JSON', self.log), ['broken', 'list'])

    def test_words(self):
        for word, want in (('shared', '0'), ('local', '1'), ('both', '2'), ('all', '2')):
            self.assertEqual(self.card(coop=word)['coop'], want, word)
            self.assertEqual(self.log, '' if want != '2' else f'log m: "coop" "{word}" is not one of its words; the default kept')
        for word, want in (('live', '0'), ('area', '1'), ('load', '2'), ('restart', '3'), ('next-start', '0')):
            self.assertEqual(self.card(applies=word)['applies'], want, word)
        for word, want in (('all', '0'), ('save', '1'), (1, '0')):
            self.assertEqual(self.card(scope=word)['scope'], want, word)

    def test_categories(self):
        ids = ['battle', 'exploration', 'story', 'characters', 'gear', 'visuals', 'audio', 'interface', 'quality-of-life', 'cheats',
               'online', 'classic', 'other']
        for i in ids:
            r = self.card(card={'category': i})
            self.assertEqual((r['cat'], r['cats'], self.log), (i, i, ''))
        for i, want in (('progress', 'story'), ('content', 'exploration')):
            self.assertEqual((self.card(card={'category': i})['cat'], self.log), (want, ''))
        page = (ROOT / 'docs/mod-catalog-cards.md').read_text(encoding='utf-8')
        self.assertEqual(re.findall(r'^\| `([a-z-]+)` \| [A-Z]', page, re.M), ids)   # the authors' page lists them all

    def test_limits(self):
        r = self.card(card={'tagline': 'a' * 159 + '\u00e9', 'hue': 360, 'tags': ['t%d' % i for i in range(9)],
                            'gallery': ['p/%d.png' % i for i in range(9)], 'author': 'n' * 65},
                      depends=['d%d' % i for i in range(17)], conflicts=[5, 'x'])
        self.assertEqual(r['tagline'], 'a' * 159)   # cut before the character that doesn't fit
        self.assertEqual(r['author'], 'n' * 64)
        self.assertNotEqual(r['hue'], '360')
        self.assertEqual((r['tags'].count('t'), r['shots'].count('png'), r['needs'].count('=')), (8, 8, 16))
        self.assertEqual(r['conflicts'], 'x()x=2')
        for line in ('"tagline" is longer than 160 bytes; cut', '"author" is longer than 64 bytes; cut', '"hue" is not a whole number 0-359',
                     '"tags" holds more than 8', '"gallery" holds more than 8 pictures', '"depends" lists more than 16',
                     'is neither an id nor {"id", "version"}'):
            self.assertIn(line, self.log)

    def test_wrong_kinds_drop_alone(self):
        r = self.card(name=5, scope=None, depends={}, card={'author': 1, 'points': 'x', 'category': 3, 'tags': 'x', 'library': 1, 'cover': [],
                      'gallery': {}, 'video': 'ftp://x', 'links': [], 'text': 1, 'hue': 'red', 'tagline': 'Still here'})
        self.assertEqual((r['name'], r['tagline'], r['needs'], r['video']), ('m', 'Still here', '', ''))
        self.assertEqual(self.card('fr', card={'text': {'fr': 3}, 'tagline': 'Hi'})['tagline'], 'Hi')

    def test_a_byte_order_mark(self):
        self.write('m/mod.json', '\ufeff{"name": "Marked"}')
        self.assertEqual(self.rows('en', 'm')['m']['name'], 'Marked')

    def test_mod_ini(self):
        self.write('cam/mod.ini', 'id=cam\napi=2\nlanguage=lua55-basic-v1\nversion=2.0.0\nname=Lua Camera\nrequires=pose-kit,lua-core\ncoop=local\n')
        self.write('pose-kit/mod.json', {'name': 'Pose Kit'})
        r = self.rows('en', 'cam', 'pose-kit')['cam']
        self.assertEqual((r['name'], r['version'], r['coop']), ('Lua Camera', '2.0.0', '1'))
        self.assertEqual(r['needs'], 'pose-kit()Pose Kit=1,lua-core()lua-core=2')
        self.write('cam/mod.json', {'name': 'From JSON', 'version': '3', 'coop': 'shared', 'depends': ['pose-kit']})   # mod.json goes first
        r = self.rows('en', 'cam', 'pose-kit')['cam']
        self.assertEqual((r['name'], r['version'], r['coop']), ('From JSON', '3', '0'))
        self.assertEqual(r['needs'], 'pose-kit()Pose Kit=1,lua-core()lua-core=2')

    def test_mod_ini_drops_nothing_in_silence(self):
        head = 'id=cam\napi=2\nlanguage=lua55-basic-v1\n'
        ids = ['needed-mod-%02d-' % i + 'x' * 50 for i in range(17)]
        self.write('cam/mod.ini', head + 'requires=' + ','.join(ids[:16]) + '\n')   # a line of over 1000 bytes
        r = self.rows('en', 'cam')['cam']
        self.assertEqual((re.findall(r'(?:^|,)([^(]*)\(', r['needs']), r['health'][0], self.log), (ids[:16], '2', ''))
        self.write('cam/mod.ini', head + 'requires=' + ','.join(ids) + '\n')
        self.assertEqual(self.rows('en', 'cam')['cam']['needs'].count('='), 16)
        self.assertIn('requires makes more than 16 needed mods; the rest left out', self.log)
        self.write('cam/mod.ini', head + 'requires=pose-kit,Bad Id,' + 'y' * 65 + '\nname=' + 'n' * 97 + '\nversion=' + '1' * 32 + '\ncoop=both')
        r = self.rows('en', 'cam')['cam']
        self.assertEqual((r['needs'], r['name'], r['version'], r['coop']), ('pose-kit()pose-kit=2', 'n' * 96, '', '2'))
        self.assertEqual(self.log.count('requires has an entry that is not a mod id'), 2)
        for line in ('name is longer than 96 bytes; cut', 'version is longer than 31 bytes; left out', 'coop is not shared, local or never'):
            self.assertIn('log cam: mod.ini: ' + line, self.log)
        self.write('cam/mod.ini', b'name=Ren\xe9\nversion=1.0.0\n')
        r = self.rows('en', 'cam')['cam']
        self.assertEqual((r['name'], r['version']), ('cam', '1.0.0'))
        self.assertIn('mod.ini: name is not UTF-8 text; left out', self.log)
        self.write('cam/mod.ini', 'name=A\u202eB\n')
        self.assertEqual(self.rows('en', 'cam')['cam']['name'], 'AB')

    def test_a_version_that_cannot_be_used_is_not_any_version(self):
        self.write('core/mod.json', {'name': 'Core', 'version': '1.0.0'})
        for version in (2, None, ['1'], '>=1, <2.00000000000000000000000000', 'latest', '1\u0000', '\u200b', '1\u200b2', '>=1\u202e'):
            with self.subTest(version):
                entry = [{'id': 'core', 'version': version}]
                self.write('a/mod.json', {'depends': entry})
                self.write('b/mod.json', {'conflicts': entry})
                rows = self.rows('en', '+core', 'a', '+b')
                self.assertRegex(rows['a']['needs'], r'^core\(.*\)Core=3$')
                self.assertRegex(rows['a']['health'], '^2:bad range Core')
                self.assertRegex(rows['b']['conflicts'], '=4$')
                self.assertEqual(rows['b']['health'], '1:clash Core')
                self.assertIn('log a: "depends": the "version" of core is not a version range of at most 31 bytes; it counts as not met', self.log)
                self.assertIn('log b: "conflicts": the "version" of core is not a version range of at most 31 bytes; it counts as every version', self.log)
        r = self.card(depends=[{'id': 5}, {'version': '1.0'}, {'id': 'core\u0000x'}, {'id': 'core', 'version': ''}])
        self.assertEqual(r['needs'], 'core()core=2')
        self.assertEqual(self.log.count('a "depends" entry has no valid mod id; left out'), 3)

    def test_a_mod_that_conflicts_with_itself(self):
        self.write('m/mod.json', {'conflicts': ['m', 'other']})
        self.assertEqual(self.rows('en', '+m')['m']['conflicts'], 'other()other=2')
        self.assertIn('"conflicts" names the mod itself; left out', self.log)

    def test_a_mod_without_a_version(self):
        self.write('core/mod.json', {'name': 'Core'})
        self.assertEqual(self.card(version=1.2)['version'], '')
        self.assertIn('"version" is not a string', self.log)
        self.assertEqual(self.card(version='1.2\u200b3')['version'], '')
        self.assertIn('"version" is not plain text of at most 31 bytes; left out', self.log)
        self.write('m/mod.json', {'depends': [{'id': 'core', 'version': '>=1.0'}]})
        self.assertEqual(self.rows('en', '+core', 'm')['m']['health'], '2:Core >=1.0, no version')
        self.assertEqual(self.card(version='1' * 32)['version'], '')
        self.assertIn('"version" is not plain text of at most 31 bytes; left out', self.log)

    def test_text_that_is_not_utf8(self):
        """The value is refused, its closing quote is seen, and the rest of the card stays."""
        for bad in (b'Ren\xe9', b'\xff', b'\x80', b'\xe9xy', b'\xc0\xaf', b'\xed\xa0\x80', b'\xf4\x90\x80\x80', b'\xe2\x80', b'a\\u0000b', b'\\ud800', b'\\udc00', b'\\ud800\\u0041'):
            with self.subTest(bad):
                r = self.raw(b'{"name": "' + bad + b'", "later": "' + bad + b'", "card": {"author": "' + bad + b'", "tagline": "Stays", '
                             b'"tags": ["' + bad + b'"], "cover": "card/a.png\\u0000", "links": {"docs": "https://x.org/' + bad + b'"}}}')
                self.assertEqual((r['name'], r['author'], r['tagline'], r['tags'], r['cover'], r['docs']), ('m', '', 'Stays', '', '', ''))
                for key in ('name', 'author'):
                    self.assertIn(f'"{key}" is not UTF-8 text', self.log)
                self.assertEqual(len(self.log.splitlines()), 5)

    def test_text_is_fit_to_show(self):
        r = self.card(name='A\u202eB\u200bC\u009bD', depends=[{'id': 'core', 'version': '>=1, <2'}],
                      card={'links': {'docs': 'https://x.org/\u202egpj.exe', 'source': 'https://x.org/a\nb'}, 'cover': 'a\nlog m: forged\u202e'})
        self.assertEqual((r['name'], r['needs'], r['docs'], r['source']), ('ABCD', 'core(>=1, <2)core=2', '', ''))
        self.assertEqual([l[:14] for l in self.log.splitlines()], ['log m: "links.', 'log m: "links.', 'log m: "cover"'])   # one line each
        self.assertIn('"a log m: forged" is not a picture', self.log)

    def test_numbers(self):
        long = '1' * 60 + '.' + '0' * 60 + 'e-5'
        for good in ('0', '-0', '10', '1.50', '1e5', '1E+5', '-1.5e-5', long):
            self.assertEqual((self.raw('{"logic": [%s], "name": "N"}' % good) or {}).get('name'), 'N', good)
        for bad in ('01', '+1', '1.2.3', '1-2', '1.', '.5', '1e', '-', '--1', '1e+', '0x1', 'NaN', '1..2'):
            self.assertIsNone(self.raw('{"logic": [%s], "name": "N"}' % bad), bad)
        for hue, want in (('359', '359'), ('2e2', '200'), ('1.5', None), ('-1', None), ('1e999', None), ('200.' + '0' * 40, None)):
            r = self.raw('{"card": {"hue": %s}}' % hue)
            if want:
                self.assertEqual((r['hue'], self.log), (want, ''))
            else:
                self.assertIn('"hue" is not a whole number 0-359; left out', self.log)

    def test_every_dropped_value_has_a_line(self):
        for mod, line in (({'name': 5}, '"name" is not a string'), ({'name': ''}, '"name" is empty'), ({'version': 2}, '"version" is not a string'), ({'scope': 1}, '"scope" is not a string'),
                          *(({'card': c}, l) for c, l in (
                              ({'links': {'docs': 1}}, '"links.docs" is not an https link'), ({'video': None}, '"video" is not an https link'),
                              ({'tags': ['a', 5]}, 'a "tags" entry is not a string'), ({'category': ['gear', 5]}, '"category" is not a string'),
                              ({'text': {'de': 'x'}}, '"text.de" is not an object'), ({'points': ['']}, '"points" is empty'), ({'author': ''}, '"author" is empty'),
                              ({'gallery': [{'file': 'a.png', 'text': {'de': 1}}]}, '"gallery.text" is not a string')))):
            with self.subTest(line):
                self.card(**mod)
                self.assertEqual(len(self.log.splitlines()), 1, self.log)
                self.assertIn(line, self.log)
        r = self.card(card={'category': [5, 'gear', 'audio'], 'tags': [5, 'a'], 'links': {'later': 1}})
        self.assertEqual((r['cat'], r['cats'], r['tags']), ('gear', 'gear,audio', 'a'))   # the first that is one is the primary

    def test_picture_paths(self):
        good = ['card/cover.png', 'a.jpg', 'console/com10.png', 'icon.png', 'a.con/b.nul.png', 'a_b-1/c.d.png', 'x' * 124 + '.png']
        bad = ['', '/a.png', '../a.png', 'a/../b.png', 'a//b.png', 'A.png', 'a b.png', 'a\\b.png', 'c:/a.png', 'a.jpeg', 'a.webp', 'png', 'con/a.png', 'a/nul.png', 'aux.jpg', 'a/com1.b.png', 'lpt9.x/a.png',
               'x' * 125 + '.png']
        self.assertEqual(self.run_check('paths', *good, *bad).split(), ['1'] * len(good) + ['0'] * len(bad))

    def test_the_authors_page(self):
        """The two whole examples of docs/mod-catalog-cards.md are read with nothing left out."""
        page = (ROOT / 'docs/mod-catalog-cards.md').read_text(encoding='utf-8')
        examples = [json.loads(b) for b in re.findall(r'```json\n(\{\n  "id".*?)```', page, re.S)]
        self.assertEqual([e['id'] for e in examples], ['quiet-nights', 'weather-front'])
        for e in examples:
            self.write(e['id'] + '/mod.json', e)
        rows = self.rows('fr', *[e['id'] for e in examples])
        self.assertEqual(self.log, '')
        w = rows['weather-front']
        self.assertEqual((w['cat'], w['applies'], w['needs']), ('exploration', '1', 'weather-core(>=1.2, <2)weather-core=2'))
        self.assertEqual(w['health'], '2:missing weather-core >=1.2 <2')
        self.assertTrue(w['tagline'].startswith('Des orages'))

    def test_the_cards_we_ship(self):
        """Each folder of tools/data/builtin-mods is read with nothing left out: what the card and mod.json say is in the row."""
        for f in sorted((ROOT / 'tools/data/builtin-mods').glob('*/mod.json')):
            doc = json.loads(f.read_text(encoding='utf-8'))
            card = doc.get('card')
            for lang in ('en', 'zh-Hans'):
                with self.subTest(f.parent.name, lang=lang):
                    self.write(f'{f.parent.name}/mod.json', f.read_bytes())
                    row = self.rows(lang, f.parent.name)[f.parent.name]
                    self.assertEqual(self.log, '')
                    if not card:
                        continue
                    text = {**card, **card.get('text', {}).get(lang, {})}
                    self.assertEqual((row['tagline'], row['points'], row['author']), (text['tagline'], ';'.join(text['points']), card['author']))
                    self.assertEqual((row['tags'].split(','), row['cover']), (card['tags'], card['cover']))
                    if 'hue' in card:   # without one the game picks a color from the id
                        self.assertEqual(int(row['hue']), card['hue'])
                    shots = [{'file': g} if isinstance(g, str) else g for g in card['gallery']]
                    self.assertEqual(row['shots'], ','.join(f"{g['file']}:{g.get('text', {}).get(lang, g.get('caption', ''))}" for g in shots))
                    cats = card['category'] if isinstance(card['category'], list) else [card['category']]
                    self.assertEqual((row['cat'], set(row['cats'].split(','))), (cats[0], set(cats)))

    def test_several_threads_at_once(self):
        """The rows, the menu and the updates read cards on threads of their own: no card may get another one's values."""
        ids = ['mod-%d' % i for i in range(4)]
        for i, mod in enumerate(ids):
            self.write(f'{mod}/mod.json', {**WEATHER, 'name': mod, 'version': f'{i}.0.0', 'depends': [f'need-{i}-{k}' for k in range(4 * i)],
                                           'conflicts': [f'clash-{i}'], 'coop': 'local' if i % 2 else 'shared'})
        self.assertEqual(self.run_check('threads', self.mods, *ids).splitlines(), [f'{mod}: 0 wrong' for mod in ids])

    def test_hostile_files(self):
        """Cut at every byte and with every byte changed to 19 others: read or refused, never past the end or a list's room."""
        mod = json.loads(json.dumps(WEATHER))
        mod['card']['tags'] = ['t%d' % i for i in range(9)]
        out = self.run_check('hostile', self.write('m/mod.json', json.dumps(mod, separators=(',', ':'))))
        read, refused = map(int, re.fullmatch(r'read (\d+) refused (\d+)\n', out).groups())
        self.assertGreater(read, 1000)
        self.assertGreater(refused, 1000)
        self.run_check('hostile-ini', self.write('m/mod.ini', 'id=m\nname=Caf\u00e9\r\nversion=1.0.0\n# x\ncoop=local\nrequires=' +
                                                 ','.join('n%d' % i for i in range(18)) + '\nname'))


if __name__ == '__main__':
    unittest.main()
