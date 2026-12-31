"""The library in the list of mods (runtime/mod_catalog_source.c over a made-up library): the library's mods that are not
installed as Available rows, a library entry in parts folded into one row whose settings are its parts, and where every mod
came from (CatRow.source).

Builds tests/mod_catalog_source_check.c as tests/mod_catalog_card_test.py does.

    python tests/mod_catalog_avail_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod_catalog_card_test as card_test   # noqa: E402
from side_by_side import load_tests  # noqa: E402, F401

NEXUS = 'https://www.nexusmods.com/xenobladechroniclesx/mods/10'
BANANA = 'https://gamebanana.com/mods/651545'

# id kind enabled builtin over_limit group name author version description description_zh_hans
# group_name source part includes homepage library
LIB = [
    ['sky.all', 'romfs', '0', '0', '0', 'sky-pack', 'Sky Pack: Everything', 'Vela', '1.0', '', '',
     'Sky Pack', NEXUS, 'all', 'night,rain', '', ''],
    ['sky.night', 'romfs', '1', '0', '0', 'sky-pack', 'Sky Pack: Night', 'Vela', '1.0', '', '',
     'Sky Pack', NEXUS, 'night', '', '', ''],
    ['sky.rain', 'romfs', '0', '0', '0', 'sky-pack', 'Sky Pack: Rain', 'Vela', '1.0', '', '',
     'Sky Pack', NEXUS, 'rain', '', '', ''],
    ['pack.a', 'romfs', '0', '0', '0', 'other-pack', 'Other pack: A', 'Someone', '2', '', '',
     'Other pack', 'https://example.org/pack', 'a', '', '', ''],
    ['pack.b', 'romfs', '0', '0', '0', 'other-pack', 'Other pack: B', 'Someone', '2', '', '',
     'Other pack', 'https://example.org/pack', 'b', '', '', ''],
    ['classic.one', 'romfs', '1', '1', '0', 'classic', 'Classic: One', 'TechnoOerba', '1', '', '',
     'Classic', '', 'one', '', '', ''],
    ['classic.two', 'romfs', '0', '1', '0', 'classic', 'Classic: Two', 'TechnoOerba', '1', '', '',
     'Classic', '', 'two', '', '', ''],
    ['potato', 'romfs', '1', '0', '0', '', 'Potato', 'Scan', '1', 'A potato.', '',
     '', BANANA, '', '', BANANA, 'LUS1000H0.9'],
    ['by-hand', 'romfs', '0', '0', '0', '', 'By Hand', '', '', '', '', '', 'folder', '', '', '', ''],
    ['look-alike', 'romfs', '0', '0', '0', '', 'Look Alike', '', '', '', '', '',
     'https://nexusmods.com.example.org/x', '', '', '', ''],
    ['merged', 'romfs', '0', '0', '0', '', 'Merged', '', '', '', '', '', 'merge', '', '', '', ''],
    ['hello', '-', '0', '0', '0', '', 'Hello', 'Lib', '1.2', 'Says hello.\nSecond line.\nThird line.',
     'Says hello, translated.', '', '', '', '', BANANA, 'LS2097152'],
    ['far-pack', '-', '0', '0', '0', '', 'Far Pack', 'Far', '1', 'Get it there.', '', '', '', '', '', NEXUS, 'LM'],
    ['needs-hello', 'romfs', '1', '0', '0', '', 'Needs Hello', '', '1', '', '', '', 'folder', '', '', '', ''],
    ['not-listed', '-', '0', '0', '0', '', 'Not Listed', '', '', '', '', '', '', '', '', '', ''],
]


@unittest.skipUnless(card_test.clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogAvailTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.exe = card_test.build_source_check(Path(cls.build.name))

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
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(c.replace('\n', '\\n') for c in r) for r in LIB) + '\n',
                                           encoding='utf-8', newline='\n')
        for r in LIB:
            if r[1] != '-':
                (self.mods / r[0] / 'romfs').mkdir(parents=True)
        (self.mods / 'needs-hello' / 'mod.json').write_text('{"depends": ["hello"]}', encoding='utf-8')

    def write_lib(self, rows):
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(c.replace('\n', '\\n') for c in r) for r in rows) + '\n',
                                           encoding='utf-8', newline='\n')

    def run_check(self, lang, *cmds, env=None):
        cmd_file = self.mods.parent / 'commands.txt'
        cmd_file.write_text('\n'.join(cmds) + '\n', encoding='utf-8', newline='\n')
        r = subprocess.run([str(self.exe), str(self.mods), str(self.settings), lang, '@' + str(cmd_file)],
                           capture_output=True, text=True, encoding='utf-8', timeout=60, env=env)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn('timeout', r.stdout)
        return r.stdout

    rows = staticmethod(card_test.ModCatalogCardTest.rows)

    @staticmethod
    def parts(out, group):
        """The folded row's settings in the last listing: {key: (label, desc, stored, def, held_by)}."""
        got = {}
        for line in out.splitlines():
            if line.startswith('set ' + group + '|'):
                f = line[4:].split('|')
                got[f[1]] = (f[2], f[3], f[9], f[10], f[11][5:] if len(f) > 11 and f[11].startswith('held:') else '')
        return got

    # ---- entries in parts
    def test_a_row_of_parts_is_save_safe_when_every_part_is(self):
        safe = json.dumps({'saves_need': {'which': 'none'}})
        for part in ('all', 'night'):
            (self.mods / f'sky.{part}/mod.json').write_text(safe, encoding='utf-8')
        self.assertIn('facts sky-pack|||\n', self.run_check('en', 'facts'))
        (self.mods / 'sky.rain/mod.json').write_text(safe, encoding='utf-8')
        self.assertIn('facts sky-pack|||S\n', self.run_check('en', 'facts'))

    # ---- Available rows
    def test_available_row(self):
        rows = self.rows(self.run_check('en', 'rows'))
        h = rows['hello']
        self.assertIn('A', h['flags'])                  # Available
        self.assertIn('D', h['flags'])
        self.assertNotIn('R', h['flags'])               # nothing to remove
        self.assertEqual((h['name'], h['author'], h['version']), ('Hello', 'Lib', '1.2'))
        self.assertEqual(h['tagline'], 'Says hello.')
        self.assertEqual(h['points'], 'Second line.;Third line.')
        self.assertEqual(h['on'], '0')
        self.assertEqual(h['src'], '3')                 # GameBanana, from its homepage
        self.assertEqual(h['home'], BANANA)
        self.assertEqual(h['size'], '2097152')
        self.assertNotIn('not-listed', rows)            # not installed and not in the library: nowhere
        far = rows['far-pack']
        self.assertIn('A', far['flags'])
        self.assertIn('M', far['flags'])                # only its own page can give it
        self.assertEqual(far['src'], '2')

    def test_the_dump_waits_for_the_librarys_list(self):
        # the list comes over the network, some time after the first set of rows
        out = self.run_check('en', 'offline', 'late:1500', 'dump', env={**os.environ, 'XCX_CATALOG_DUMP': '1'})
        self.assertEqual(out.count('log catalog dump: '), 1, out)
        rows = [l[17:].split(' | ')[0] for l in out.splitlines() if l.startswith('log catalog row: ')]
        self.assertIn('hello', rows)      # not installed
        self.assertIn('potato', rows)
        self.assertNotIn("library's list could not be read", out)

    def test_the_dump_says_when_the_librarys_list_could_not_be_read(self):
        out = self.run_check('en', 'offline', 'dump', env={**os.environ, 'XCX_CATALOG_DUMP': '1'})
        said = "log catalog dump: the library's list could not be read; its mods that aren't installed are missing\n"
        self.assertEqual(out.count(said), 1, out)
        self.assertLess(out.index(said), out.index('log catalog dump: ', out.index(said) + len(said)))   # before the rows
        self.assertNotIn('log catalog row: hello |', out)

    def test_the_example_shows_only_while_installed(self):
        example = ['greeter', '-', '0', '0', '0', '', 'Greeter', 'XCX Recomp', '1.0', 'An example.', '', '', '', '', '', '', 'LS1']
        self.write_lib(LIB + [example])
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertNotIn('greeter', rows)
        self.assertIn('hello', rows)                    # anyone else's mod of any name does
        (self.mods / 'greeter' / 'romfs').mkdir(parents=True)
        self.write_lib(LIB + [['greeter', 'romfs', '1'] + example[3:]])
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertEqual(rows['greeter']['on'], '1')

    def test_available_translated_tagline_keeps_english(self):
        h = self.rows(self.run_check('zh-Hans', 'rows'))['hello']
        self.assertEqual(h['tagline'], 'Says hello, translated.')
        self.assertEqual(h['tagline_en'], 'Says hello.')

    def test_the_library_page_of_a_mod_that_is_not_installed(self):
        # its card from the library's index; the pictures it names are files of a folder that isn't here
        (self.mods / 'hello.page').write_text(json.dumps({
            'coop': 'local', 'depends': [{'id': 'potato'}],
            'card': {'category': 'gear', 'tags': ['one'], 'points': ['A point.'], 'cover': 'pictures/x.jpg',
                     'gallery': [{'file': 'a.jpg', 'caption': 'First'}, 'b.jpg'],
                     'text': {'zh-Hans': {'points': ['A point, translated.']}, 'de': {'tagline': 'Sagt hallo.'}}}}), encoding='utf-8')
        h = self.rows(self.run_check('en', 'rows'))['hello']
        self.assertEqual((h['cat'], h['tags'], h['points']), ('gear', 'one', 'A point.'))
        self.assertEqual((h['cover'], h['shots']), ('', ''))
        self.assertEqual((h['tagline'], h['tagline_en']), ('Says hello.', ''))
        self.assertIn('A', h['flags'])
        self.assertTrue(h['needs'].startswith('potato') and 'lamp' not in h['needs'], h['needs'])
        (self.mods / 'hello.requires').write_bytes(b'requires=potato\nrequires=lamp\n')   # the list's own word, each mod once
        needs = self.rows(self.run_check('en', 'rows'))['hello']['needs']
        self.assertEqual((needs.count('potato'), 'lamp' in needs), (1, True), needs)
        h = self.rows(self.run_check('zh-Hans', 'rows'))['hello']
        self.assertEqual((h['tagline'], h['tagline_en'], h['points']),
                         ('Says hello, translated.', 'Says hello.', 'A point, translated.'))
        h = self.rows(self.run_check('de', 'rows'))['hello']
        self.assertEqual((h['tagline'], h['tagline_en']), ('Sagt hallo.', 'Says hello.'))

    def test_an_installed_mod_without_a_page_shows_the_library_one(self):
        # potato came from a list without pages (or as a zip that has none), at the version the library has: no update
        # would bring the page, so the library's shows
        (self.mods / 'potato.page').write_text(json.dumps({
            'coop': 'local', 'card': {
                'category': 'gear', 'tags': ['one'], 'tagline': 'The page.', 'points': ['A point.'],
                'gallery': [{'file': 'a.jpg', 'caption': 'First'}, 'b.jpg'], 'text': {'fr': {'tagline': 'La page.'}}}}),
            encoding='utf-8')
        p = self.rows(self.run_check('en', 'rows'))['potato']
        self.assertEqual((p['cat'], p['tags'], p['tagline'], p['points']), ('gear', 'one', 'The page.', 'A point.'))
        self.assertEqual((p['cover'], p['shots']), ('', ''))
        self.assertNotIn('A', p['flags'])               # still installed, on, and removable
        self.assertIn('R', p['flags'])
        self.assertEqual((p['on'], p['version']), ('1', '0.9'))
        p = self.rows(self.run_check('fr', 'rows'))['potato']
        self.assertEqual((p['tagline'], p['tagline_en']), ('La page.', 'The page.'))
        # its own mod.json without a card (settings, say) still says the rest; with a card, the folder's is the page
        mine = self.mods / 'potato' / 'mod.json'
        mine.write_text('{"coop": "shared", "settings": {"card": 1}}', encoding='utf-8')
        p = self.rows(self.run_check('en', 'rows'))['potato']
        self.assertEqual((p['cat'], p['coop']), ('gear', '0'))
        mine.write_text('{"card": {"category": "audio", "tagline": "Mine."}}', encoding='utf-8')
        p = self.rows(self.run_check('en', 'rows'))['potato']
        self.assertEqual((p['cat'], p['tagline'], p['cover'], p['tags']), ('audio', 'Mine.', '', ''))

    def test_a_capability_is_no_mod_to_get(self):
        # one this game hasn't got, or has never heard of, takes a newer version of the game; one of a feature that is off keeps its name
        for needs, unmet in (('wasm-mods', 'needs'), ('answer-later', 'needs'), ('of-a-later-version', 'needs'), ('globe', 'globe'), ('install', 'install')):
            (self.mods / 'hello.unmet').write_text(needs)
            self.assertEqual(self.rows(self.run_check('en', 'rows'))['hello']['unmet'], unmet)
        for why, health in (('row-keys, wasm-mods', 'On, not loaded. It needs a newer version.'), ('globe', 'On, not loaded: needs globe')):
            r = self.rows(self.run_check('en', f'unmet:potato:{why}', 'rows'))['potato']
            self.assertEqual(r['health'], '2:' + health)
        # an author who lists them as mods
        for need, health in (('row-keys', '0:'), ('globe', '0:'), ('answer-later', '2:It needs a newer version.')):
            (self.mods / 'potato' / 'mod.json').write_text(json.dumps({'depends': [need]}), encoding='utf-8')
            r = self.rows(self.run_check('en', 'rows'))['potato']
            self.assertEqual((r['health'], r['needs']), (health, ''))

    def test_a_need_that_is_only_available_is_missing(self):
        n = self.rows(self.run_check('en', 'rows'))['needs-hello']
        self.assertEqual(n['needs'], 'hello()Hello=2')  # not installed, not "turned off"; the library's name for it
        self.assertEqual(n['health'][:2], '2:')

    # ---- an entry in parts is one row
    def test_a_part_newer_on_its_own_page(self):
        lib = self.mods / 'lib.tsv'
        rows = [line.split('\t') for line in lib.read_text(encoding='utf-8').splitlines()]
        for r in rows:
            r[16:] = ['W'] if r[0] == 'sky.rain' else r[16:]
        lib.write_text('\n'.join('\t'.join(r) for r in rows) + '\n', encoding='utf-8', newline='\n')
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertIn('W', rows['sky-pack']['flags'])   # the entry's row says so, and it is no update the game can fetch
        self.assertNotIn('U', rows['sky-pack']['flags'])
        self.assertNotIn('W', rows['other-pack']['flags'])

    def test_an_entry_with_one_part(self):
        lib = self.mods / 'lib.tsv'
        lib.write_text(''.join(line for line in lib.read_text(encoding='utf-8').splitlines(True) if not line.startswith('pack.b\t')),
                       encoding='utf-8', newline='\n')
        self.assertEqual(self.rows(self.run_check('en', 'rows'))['other-pack']['tagline'], '1 part, turned on or off by itself.')

    def test_parts_fold_into_one_row(self):
        out = self.run_check('en', 'rows')
        rows = self.rows(out)
        for part in ('sky.all', 'sky.night', 'sky.rain'):
            self.assertNotIn(part, rows)
        t = rows['sky-pack']
        self.assertEqual(t['name'], 'Sky Pack')          # the library's group name
        self.assertEqual(t['tagline'], '3 parts, each turned on or off by itself.')
        self.assertEqual(t['author'], 'Vela')
        self.assertIn('G', t['flags'])
        self.assertIn('R', t['flags'])
        self.assertIn('D', t['flags'])
        self.assertEqual(t['on'], '1')                  # a part is on
        self.assertEqual(t['parts'], '3')
        self.assertEqual(t['settings'], '3')
        self.assertEqual(t['src'], '2')
        self.assertEqual(t['cat'], 'other')
        parts = self.parts(out, 'sky-pack')
        self.assertEqual(parts['night'], ('Night', 'One part of Sky Pack.', 'b:1', 'b:0', ''))
        self.assertEqual(parts['rain'][0], 'Rain')
        self.assertEqual(parts['all'][2], 'b:0')
        out = self.run_check('en', 'names:sky.night,sky-pack,no-such')   # by its folder's id, for a job's messages
        self.assertIn('named sky.night 1 Sky Pack: Night', out)
        self.assertIn('part sky.night night back=sky.night row=1', out)
        self.assertIn('named sky-pack 1 Sky Pack', out)
        self.assertRegex(out, r'(?m)^named no-such 0 ?$')
        o = rows['other-pack']
        self.assertEqual(o['name'], 'Other pack')
        self.assertEqual(o['tagline'], '2 parts, each turned on or off by itself.')
        self.assertEqual(o['on'], '0')
        self.assertIn('classic.one', rows)              # built-in parts stay rows of their own
        self.assertIn('classic.two', rows)
        self.assertNotIn('classic', rows)

    def test_a_mod_that_needs_a_part(self):
        """a part has no row of its own: what needs one finds it in its entry's row, and it counts only while itself on"""
        def needs(*depends):
            (self.mods / 'needs-hello' / 'mod.json').write_text(json.dumps({'depends': list(depends)}), encoding='utf-8')
            r = self.rows(self.run_check('en', 'rows'))['needs-hello']
            return [int(n.rsplit('=', 1)[1]) for n in r['needs'].split(',')], int(r['health'].split(':')[0])
        met, off, wrong = 0, 1, 3
        self.assertEqual(needs('sky.night'), ([met], 0))
        self.assertEqual(needs('sky.rain')[0], [off])          # its entry is on, by another part
        self.assertEqual(needs('pack.a')[0], [off])
        self.assertEqual(needs({'id': 'sky.night', 'version': '>=2'})[0], [wrong])

    def test_all_part_holds_the_others(self):
        # a part that is on and includes others (library.ini "includes") holds them
        lib = [list(r) for r in LIB]
        lib[0][2] = '1'
        self.write_lib(lib)
        out = self.run_check('en', 'rows')
        parts = self.parts(out, 'sky-pack')
        self.assertEqual(parts['night'][4], 'all')
        self.assertEqual(parts['rain'][4], 'all')
        self.assertEqual(parts['all'][4], '')

    def test_the_part_the_switch_turns_on_is_marked(self):
        out = self.run_check('en', 'set:sky-pack:0', 'rows', 'set:sky-pack:1', 'rows')   # the same while all are off
        self.assertEqual(out.count('whole sky-pack|all\n'), 2)
        self.assertEqual(out.count('\nwhole '), 2)
        self.assertEqual({k: v[2] for k, v in self.parts(out, 'sky-pack').items()}, {'all': 'b:1', 'night': 'b:0', 'rain': 'b:0'})

    def test_available_entry_in_parts_and_long_line(self):
        long = ('Quality-of-life changes: every chance shown as a percentage, shorter waits at the counter, '
                'larger storage, stronger sensors, a longer day and more of whatever else you like.')
        lib = [r for r in LIB if r[5] != 'sky-pack']
        lib.append(['sky-pack', '-', '0', '0', '0', '', 'Sky Pack', 'Vela', '1.0', long, '', '', '', '',
                    '', NEXUS, 'LM', 'Night, Stars, Rain'])
        self.write_lib(lib)
        t = self.rows(self.run_check('en', 'rows'))['sky-pack']
        self.assertIn('A', t['flags'])
        self.assertIn('M', t['flags'])
        self.assertEqual(t['name'], 'Sky Pack')
        self.assertEqual(t['points'], 'Includes: Night, Stars, Rain.')   # the parts' names from the index
        tag = t['tagline']                              # a line too long for the list ends at a word, with "..."
        self.assertTrue(tag.endswith('...'), tag)
        self.assertLessEqual(len(tag.encode()), 160)
        self.assertTrue(long.startswith(tag[:-3]), tag)
        self.assertIn(long[len(tag) - 3], ' ,')

    def test_a_folded_rows_part_is_pending(self):
        out = self.run_check('en', 'rows', 'switch:sky.rain:1', 'rows')
        first, last = out.split('row sky-pack|')[1:]
        first, last = (self.rows('row sky-pack|' + o)['sky-pack'] for o in (first, last))
        self.assertEqual([('P' in r['flags'], r['on']) for r in (first, last)], [(False, '1'), (True, '1')])

    # ---- what waits for the next start (CatRow.waits: 1 its switch, 2 a setting read at start, 4 an update)
    PAGE = {'version': 2, 'id': 'options', 'title': 'Page', 'fields': [
        {'id': 'speed', 'label': 'Speed', 'type': 'bool', 'default': False, 'applies': 'next-start'},
        {'id': 'glow', 'label': 'Glow', 'type': 'bool', 'default': False}]}

    def waits(self, out, mod):
        """The row's waits at each listing of out."""
        return [int(re.search(r'\|waits=(\d+)\|', l)[1]) for l in out.splitlines() if l.startswith(f'row {mod}|')]

    def test_an_updated_mod_that_runs_waits(self):
        out = self.run_check('en', 'rows', 'update:potato:1', 'rows', 'switch:potato:0', 'rows', 'switch:potato:1', 'rows')
        # off, nothing of the update matters: only the switch waits; on again, the update still does
        self.assertEqual(self.waits(out, 'potato'), [0, 4, 1, 4])

    def test_a_new_load_order_waits(self):
        out = self.run_check('en', 'switch:potato:1', 'switch:by-hand:1', 'rows', 'order:start', 'order', 'order:reverse', 'order',
                             'order:reverse', 'order', 'switch:potato:0', 'rows', 'order', 'switch:potato:1', 'rows', 'order')
        self.assertEqual([l[-1] for l in out.splitlines() if l.startswith('order waits=')], list('01000'))

    def test_the_load_order_is_read_and_set(self):
        loads = lambda out: [l.split()[1:] for l in out.splitlines() if l.startswith('load')]
        out = self.run_check('en', 'switch:pack.a:1', 'switch:pack.b:1', 'order:start', 'load', 'place:pack.b,by-hand,no-such,pack.a',
                             'load', 'order', 'place:pack.a,pack.b', 'load', 'order')
        first, turned, back = loads(out)
        # the parts of a folded row have places of their own; what is off or not there is passed over, the others stay put
        self.assertLess(first.index('pack.a'), first.index('pack.b'))
        self.assertEqual(turned, [{'pack.a': 'pack.b', 'pack.b': 'pack.a'}.get(i, i) for i in first])
        self.assertEqual(back, first)
        self.assertEqual(out.count('placed 1\n'), 2)
        self.assertEqual([l[-1] for l in out.splitlines() if l.startswith('order waits=')], list('10'))   # as it was: nothing waits

    def test_a_mods_settings_page_is_given(self):
        (self.mods / 'potato/mod.json').write_text(json.dumps({'settings': self.PAGE}), encoding='utf-8')
        out = self.run_check('en', 'rows', 'settings:potato', 'settings:by-hand')
        self.assertIn('settings potato 1 2\n', out)
        self.assertIn('settings by-hand 0 0\n', out)

    def test_an_update_taken_back_waits_for_nothing(self):
        (self.mods / 'potato' / 'library.ini').write_text('version=0.9\n', encoding='utf-8', newline='\n')
        out = self.run_check('en', 'rows', 'update:potato:1', 'rows', 'update:potato:0.9', 'rows')
        self.assertEqual(self.waits(out, 'potato'), [0, 4, 0])

    def test_a_mod_updated_while_off_waits_for_nothing(self):
        out = self.run_check('en', 'rows', 'update:by-hand:2', 'rows', 'switch:by-hand:1', 'rows')
        self.assertEqual(self.waits(out, 'by-hand'), [0, 0, 1])

    def test_a_version_that_waits_and_one_that_is_kept(self):
        def library(letters):
            self.write_lib([[*(r + [''] * 17)[:16], letters, *(r + [''] * 18)[17:]] if r[0] in ('potato', 'sky.night') else r for r in LIB])
            return self.run_check('en', 'rows')
        out = library('Q')
        self.assertEqual(self.waits(out, 'potato'), [4 | 8])   # an update that can still be called off
        self.assertRegex(out, r'(?m)^versions potato\|[^>|]*>9\|0 $')
        self.assertRegex(out, r'(?m)^comes sky-pack\|night\|[^>|]*>9$')   # a part says so itself, and its entry's row has the bits
        self.assertEqual(self.waits(out, 'sky-pack'), [4 | 8])
        self.assertNotIn('versions sky-pack', out)
        out = library('BK')
        self.assertEqual(self.waits(out, 'potato'), [4 | 8 | 16])
        self.assertRegex(out, r'(?m)^versions potato\|[^>|]*>8\|1 8$')
        out = library('K')
        self.assertEqual(self.waits(out, 'potato'), [0])
        self.assertRegex(out, r'(?m)^versions potato\|([^>|]*)>\1\|1 8$')   # nothing waits: the one that is here

    def test_a_folded_rows_parts_wait(self):
        out = self.run_check('en', 'rows', 'update:sky.rain:2', 'rows', 'update:sky.night:2', 'rows')
        self.assertEqual(self.waits(out, 'sky-pack'), [0, 0, 4])   # rain is off, night is on
        # one part off and another on: the entry's own switch reads the same, both parts wait
        self.write_lib([[*r[:2], '1', *r[3:]] if r[0] == 'pack.a' else r for r in LIB])
        out = self.run_check('en', 'rows', 'switch:pack.a:0', 'switch:pack.b:1', 'rows')
        self.assertEqual(self.waits(out, 'other-pack'), [0, 1])

    def lua_mod(self, on, over='0'):
        self.write_lib(LIB + [['cam', 'lua', on, '0', over, '', 'Cam', 'Someone', '1', '', '', '', 'folder', '', '', '', '']])
        (self.mods / 'cam').mkdir()

    def test_a_script_mods_update(self):
        self.lua_mod('1')
        # one that runs and can start and stop in play: the new copy comes in at once
        out = self.run_check('en', 'lua:cam:1:', 'rows', 'update:cam:2', 'rows')
        self.assertEqual(self.waits(out, 'cam'), [0, 0])
        # one with a part that is read at start waits: loaded, stopped by a fault, refused at this start
        for status in (1, 4, 3):
            out = self.run_check('en', f'lua:cam:a{status}:why', 'rows', f'update:cam:{status + 10}', 'rows')
            # refused: another start with the same files changes nothing; with the update it may
            self.assertEqual(self.waits(out, 'cam'), [0, 4], status)

    def test_a_script_mod_that_never_loaded(self):
        self.lua_mod('0')
        out = self.run_check('en', 'lua:cam:2:', 'rows', 'update:cam:2', 'rows', 'switch:cam:1', 'rows')
        self.assertEqual(self.waits(out, 'cam'), [0, 0, 1])

    def test_a_script_mod_past_the_limit_waits_for_nothing(self):
        self.lua_mod('1', over='1')   # the next start doesn't run it either
        out = self.run_check('en', 'lua:cam:2:', 'rows', 'update:cam:2', 'rows')
        self.assertEqual(self.waits(out, 'cam'), [0, 0])

    def test_a_setting_read_at_start_waits(self):
        for mod, applies in (('potato', None), ('classic.one', 'load'), ('classic.one', 'area'), ('classic.one', 'live')):
            data = {'settings': self.PAGE}
            if applies:
                data['applies'] = applies
            (self.mods / mod / 'mod.json').write_text(json.dumps(data), encoding='utf-8')
            out = self.run_check('en', 'rows', f'pageput:{mod}:glow:1', 'rows', f'pageput:{mod}:speed:1', 'rows',
                                 f'pageput:{mod}:speed:0', 'rows', f'pageput:{mod}:glow:0')   # the next pass starts from the defaults
            self.assertEqual(out.count('pageput 1'), 4)
            self.assertEqual(self.waits(out, mod), [0, 0, 2, 0], (mod, applies))   # put back: nothing waits

    def test_a_switch_that_waits_for_a_load_needs_no_start(self):
        (self.mods / 'classic.one' / 'mod.json').write_text('{"applies": "load"}', encoding='utf-8')
        out = self.run_check('en', 'rows', 'switch:classic.one:0', 'rows')
        self.assertEqual(self.waits(out, 'classic.one'), [0, 0])
        self.assertIn('P', self.rows(out)['classic.one']['flags'])   # its badge still says Next load

    # ---- sources
    def test_sources(self):
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertEqual(rows['potato']['src'], '3')
        self.assertEqual(rows['potato']['home'], BANANA)
        self.assertEqual(rows['classic.one']['src'], '1')
        self.assertEqual(rows['by-hand']['src'], '0')
        self.assertEqual(rows['merged']['src'], '0')
        self.assertEqual(rows['look-alike']['src'], '4')   # not the site, only its name in the host: any other listing
        self.assertIn('V', rows['potato']['flags'])         # the library has an update for it
        self.assertEqual(rows['potato']['version'], '0.9')  # the installed copy's version, not the library's 1

    def test_the_library_is_a_source(self):
        git = 'https://github.com/someone/mod'
        more = [['ours', 'romfs', '0', '0', '0', '', 'Ours', '', '1', '', '', '', 'library', '', '', '', ''],
                ['listed', 'romfs', '0', '0', '0', '', 'Listed', '', '1', '', '', '', git, '', '', '', ''],
                ['copied', 'romfs', '0', '0', '0', '', 'Copied', '', '1', '', '', '', '', '', '', git, 'L'],
                ['to-get', '-', '0', '0', '0', '', 'To Get', '', '1', '', '', '', '', '', '', git, 'LS1'],
                ['bare', '-', '0', '0', '0', '', 'Bare', '', '1', '', '', '', '', '', '', '', 'LS1']]
        with open(self.mods / 'lib.tsv', 'a', encoding='utf-8', newline='\n') as f:
            for r in more:
                f.write('\t'.join(r) + '\n')
                if r[1] != '-':
                    (self.mods / r[0] / 'romfs').mkdir(parents=True)
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertEqual({r[0]: rows[r[0]]['src'] for r in more},
                         {'ours': '4', 'listed': '4', 'copied': '0', 'to-get': '4', 'bare': '4'})

    def test_a_mod_from_its_own_page_keeps_naming_it(self):
        """The library only lists it: installed, it is still from that page. A mod the library has the files of is the library's."""
        site = 'https://example.org/camera'
        more = [['camera', 'romfs', '0', '0', '0', '', 'Camera', '', '1', '', '', '', site, '', '', site, 'L'],
                ['lamp', 'romfs', '0', '0', '0', '', 'Lamp', '', '1', '', '', '', site, '', '', site, 'L'],
                ['by-me', 'romfs', '0', '0', '0', '', 'By Me', '', '1', '', '', '', 'folder', '', '', site, 'L']]
        with open(self.mods / 'lib.tsv', 'a', encoding='utf-8', newline='\n') as f:
            for r in more:
                f.write('\t'.join(r) + '\n')
                (self.mods / r[0] / 'romfs').mkdir(parents=True)
        for name in ('camera', 'by-me', 'other-pack', 'potato'):
            (self.mods / f'{name}.listed').write_text('')
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertEqual({k for k, r in rows.items() if 'O' in r['flags']}, {'camera', 'other-pack'})
        self.assertEqual(rows['camera']['home'], site)

    def test_a_part_in_cheats_puts_its_entry_there(self):
        (self.mods / 'pack.b' / 'mod.json').write_text('{"card": {"category": ["gear", "cheats"]}}', encoding='utf-8')
        out = self.run_check('en', 'rows')
        rows = self.rows(out)
        self.assertEqual(rows['other-pack']['cats'], 'other,cheats')
        named = [l for l in out.splitlines() if l.startswith('cheats ')]   # its page names the part
        self.assertEqual(len(named), 1, named)
        self.assertRegex(named[0], r'^cheats other-pack\|[^,]+$')
        self.assertNotIn('cheats', rows['sky-pack']['cats'])

    # ---- installing from a row
    def test_turning_an_available_row_on_installs_it(self):
        out = self.run_check('en', 'left', 'set:hello:1', 'rows', 'left')
        self.assertIn('set 0', out)
        h = self.rows(out)['hello']
        self.assertNotIn('A', h['flags'])               # installed now, and off
        self.assertIn('R', h['flags'])
        self.assertEqual(h['on'], '0')
        listed = [l.split()[1:] for l in out.splitlines() if l.startswith('listed')]
        self.assertEqual(listed, [['potato'], ['potato', 'hello']])   # what the library has again once it is removed

    def test_a_row_the_game_cannot_install(self):
        (self.mods / 'hello.unmet').write_text('globe')
        for mod in ('far-pack', 'hello'):                # only on its own page; needs what this game hasn't got
            out = self.run_check('en', f'set:{mod}:1', 'rows')
            self.assertIn('set -1', out)
            self.assertIn('A', self.rows(out)[mod]['flags'])

    def test_mods_past_the_list_are_counted(self):
        def left(n):
            self.write_lib([['m%03d' % i, 'romfs', '0', '0', '0', '', 'M', '', '', '', '', '', 'folder', '', '', '', ''] for i in range(n)])
            return next(l for l in self.run_check('en', 'left').splitlines() if l.startswith('left out '))
        self.assertEqual(left(1), 'left out 0')
        self.assertEqual(left(512), 'left out 0')

    # ---- an entry the game knows (mod_catalog_known.h, mod_catalog_withdrawn.h, mod_catalog_part_names.h)
    TWEAKS = [['tw.' + part, 'romfs', on, '0', '0', 'fhav6x-tweaks', 'Tweaks mod: ' + name, 'Fhav6X', '1.0', '', '', 'Tweaks mod', NEXUS,
               part, includes, '', ''] for part, name, on, includes in
              (('all', 'All tweaks', '0', 'probe,multiguns'), ('probe', 'Probe tweak', '1', ''), ('multiguns', 'More multiguns', '0', ''))]

    def known(self, **on):
        rows = [r[:2] + [on.get(r[13], r[2])] + r[3:] for r in self.TWEAKS]
        self.write_lib(LIB + rows)
        for r in rows:
            (self.mods / r[0] / 'romfs').mkdir(parents=True, exist_ok=True)
            (self.mods / r[0] / 'library.ini').write_text(f'group = fhav6x-tweaks\npart = {r[13]}\nsource = {NEXUS}\n', encoding='utf-8')

    def test_a_known_entry_has_our_card(self):
        self.known()
        out = self.run_check('fr', 'rows')
        t = self.rows(out)['fhav6x-tweaks']
        self.assertEqual((t['name'], t['cat'], t['points']), ('Retouches de Fhav6X', 'quality-of-life', 'P1;P2;P3'))
        self.assertEqual(self.parts(out, 'fhav6x-tweaks')['probe'][0], 'Sondes modifi\u00e9es')
        self.assertEqual(self.parts(out, 'fhav6x-tweaks')['multiguns'][0], 'More multiguns')   # no name of ours: the library's

    def test_a_part_no_longer_offered(self):
        self.known()
        out = self.run_check('en', 'part:fhav6x-tweaks:all:1', 'rows')
        self.assertIn('part -1', out)
        self.assertTrue(self.parts(out, 'fhav6x-tweaks')['all'][1].startswith('Old data.\\n\\n'))
        out = self.run_check('en', 'set:fhav6x-tweaks:0', 'set:fhav6x-tweaks:1', 'rows')   # not with the entry's switch either
        self.assertEqual({k: v[2] for k, v in self.parts(out, 'fhav6x-tweaks').items()}, {'all': 'b:0', 'probe': 'b:1', 'multiguns': 'b:1'})
        self.write_lib([r for r in LIB + [t[:2] + ['0'] + t[3:] for t in self.TWEAKS] if r[0] not in ('tw.probe', 'tw.multiguns')])
        self.assertIn('set -1', self.run_check('en', 'set:fhav6x-tweaks:1', 'rows'))   # the only part here: nothing goes on
        self.known(all='1')                             # on from an older version: it says so, and can be turned off
        out = self.run_check('en', 'rows')
        self.assertEqual(self.rows(out)['fhav6x-tweaks']['health'], '1:All tweaks: Old data: turn it off.')
        out = self.run_check('en', 'part:fhav6x-tweaks:all:0', 'rows')
        self.assertIn('part 0', out)
        self.assertEqual(self.rows(out)['fhav6x-tweaks']['health'], '0:')

    def test_what_a_known_entry_does_while_it_runs(self):
        self.known()
        def said(out):
            r = self.rows(out)['fhav6x-tweaks']
            return r['cats'], r['coop'], [l for l in out.splitlines() if l.startswith('cheats ')]
        self.assertEqual(said(self.run_check('en', 'rows')),
                         ('quality-of-life,cheats', '3', ['cheats fhav6x-tweaks|All tweaks, Probe tweak']))
        self.write_lib(LIB + [['fhav6x-tweaks', '-', '0', '0', '0', '', 'Tweaks mod', 'Fhav6X', '1.0', 'x', '', '', '', '', '', NEXUS, 'LM']])
        self.assertEqual(said(self.run_check('en', 'rows')),   # not installed: what the list offers
                         ('quality-of-life,cheats', '3', ['cheats fhav6x-tweaks|Probe tweak, Treasure sensor up']))

    def test_coop_never(self):
        (self.mods / 'by-hand' / 'mod.json').write_text('{"coop": "never"}', encoding='utf-8')
        (self.mods / 'look-alike' / 'library.ini').write_text('coop = never\n', encoding='utf-8')
        rows = self.rows(self.run_check('en', 'rows'))
        self.assertEqual([rows[m]['coop'] for m in ('by-hand', 'look-alike', 'potato')], ['3', '3', '2'])

    def test_coop_of_a_mod_from_a_file(self):
        """Nobody said how it does in co-op, so neither does its row: 2, unknown, and never 0, fine for everyone."""
        for source in ('zip', 'rar', '7z', 'archive'):
            (self.mods / 'by-hand' / 'library.ini').write_text(f'name = By hand\nkind = romfs\nsource = {source}\n', encoding='utf-8')
            self.assertEqual(self.rows(self.run_check('en', 'rows'))['by-hand']['coop'], '2', source)


if __name__ == '__main__':
    unittest.main()
