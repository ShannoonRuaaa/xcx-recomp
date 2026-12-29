"""NEW and UPDATED in the mod catalog: the record of the mods the player knows (runtime/mod_catalog_seen.c) and the tags
runtime/mod_catalog_source.c gives the rows by it, over made-up mod folders and a made-up library.

Builds tests/mod_catalog_source_check.c as tests/mod_catalog_card_test.py does.

    python tests/mod_catalog_seen_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
import mod_catalog_card_test as card_test   # noqa: E402
from side_by_side import load_tests   # noqa: E402, F401


def here(mod, version, library=''):
    """a mod in the mods folder (library: 'L' when the library lists it too)"""
    return [mod, 'romfs', '0', '0', '0', '', mod, 'Someone', version] + [''] * 7 + [library]


def listed(mod, version, library='LS1'):
    """a mod of the library that isn't here"""
    return [mod, '-'] + here(mod, version, library)[2:]


def part(name, version, group='pack'):
    return [f'{group}.{name}', 'romfs', '0', '0', '0', group, f'Pack: {name}', 'Someone', version, '', '', 'Pack', '', name, '', '', '']


def ours(mod, version):
    r = here(mod, version)
    r[3] = '1'
    return r


@unittest.skipUnless(card_test.clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogSeenTest(unittest.TestCase):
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
        self.record = self.settings / 'mod-catalog-seen.txt'

    def start(self, mods, *cmds, wants=0):
        """One start of the game with these mods; its output."""
        for r in mods:
            if r[1] != '-':
                (self.mods / r[0] / 'romfs').mkdir(parents=True, exist_ok=True)
        (self.mods / 'lib.tsv').write_text('\n'.join('\t'.join(r) for r in mods) + '\n', encoding='utf-8', newline='\n')
        cmd_file = self.mods.parent / 'commands.txt'
        cmd_file.write_text('\n'.join(cmds) + '\n', encoding='utf-8', newline='\n')
        r = subprocess.run([str(self.exe), str(self.mods), str(self.settings), 'en', '@' + str(cmd_file)],
                           capture_output=True, text=True, encoding='utf-8', timeout=60)
        self.assertEqual(r.returncode, wants, r.stdout + r.stderr)
        self.assertNotIn('timeout', r.stdout)
        return r.stdout

    def tags(self, out):
        """{id: 'NEW' or 'UPDATED'} of the last listing, without our features (tests/mod_catalog_feature_fake.c)"""
        rows = card_test.ModCatalogCardTest.rows(out)
        self.assertTrue(rows)
        self.assertFalse([k for k, r in rows.items() if 'N' in r['flags'] and 'Y' in r['flags']])
        return {k: 'NEW' if 'N' in r['flags'] else 'UPDATED' for k, r in rows.items() if set('NY') & set(r['flags'])}

    def visit(self, mods, *cmds, offline=False):
        """A start in which the player opens the catalog; the tags at its end."""
        return self.tags(self.start(mods, *['offline'] * offline, 'rows', 'show', *cmds, 'rows', 'quit'))

    # ---- NEW
    def test_nothing_is_new_at_the_first_visit(self):
        self.assertEqual(self.visit([here('lamp', '1'), ours('classic', '1'), listed('hello', '1')]), {})

    def test_what_comes_later_is_new(self):
        first = [here('lamp', '1'), listed('hello', '1')]
        self.visit(first)
        more = first + [here('by-hand', ''), ours('classic', '1'), listed('later', '1')]
        new = {'by-hand': 'NEW', 'classic': 'NEW', 'later': 'NEW'}
        self.assertEqual(self.visit(more), new)
        self.assertEqual(self.visit(more), new)   # closing the catalog takes nothing away
        self.assertEqual(self.visit(more, 'page:later'), {'by-hand': 'NEW', 'classic': 'NEW'})
        self.assertEqual(self.visit(more), {'by-hand': 'NEW', 'classic': 'NEW'})

    def test_before_the_first_visit_nothing_counts(self):
        """the rows are read for other things too (saves, co-op): the first visit is when the window opens"""
        self.assertEqual(self.tags(self.start([here('lamp', '1')], 'rows', 'quit')), {})
        self.assertFalse(self.record.exists())
        self.assertEqual(self.visit([here('lamp', '1'), here('more', '1')]), {})

    def test_the_librarys_list_comes_late(self):
        mods = [here('lamp', '1'), listed('hello', '1'), listed('far', '1', 'LM')]
        out = self.start(mods, 'offline', 'rows', 'show', 'list', 'rows', 'quit')
        self.assertIn('row hello|', out)
        self.assertEqual(self.tags(out), {})   # later in the same visit
        self.assertEqual(self.visit([*mods, listed('later', '1')]), {'later': 'NEW'})

    def test_the_librarys_list_comes_at_a_later_start(self):
        mods = [here('lamp', '1'), listed('hello', '1')]
        self.visit(mods, offline=True)
        self.assertEqual(self.visit([*mods, here('by-hand', '1')], offline=True), {'by-hand': 'NEW'})   # that rule holds without the list
        self.assertEqual(self.visit([*mods, here('by-hand', '1')]), {'by-hand': 'NEW'})
        self.assertEqual(self.visit([*mods, here('by-hand', '1'), listed('later', '1')]), {'by-hand': 'NEW', 'later': 'NEW'})
        self.assertEqual(self.visit([*mods, here('by-hand', '1'), listed('later', '1')], offline=True), {'by-hand': 'NEW'})

    def test_switching_it_is_enough(self):
        self.visit([here('lamp', '1'), listed('hello', '1')])
        mods = [here('lamp', '1'), listed('hello', '1'), listed('later', '1.2')]
        self.assertEqual(self.visit(mods), {'later': 'NEW'})
        self.assertEqual(self.visit(mods, 'install:later'), {'later': 'NEW'})   # the library put it there: not looked at yet
        self.assertEqual(self.visit([*mods[:2], here('later', '1.2', 'L')], 'set:later:1', 'page:later'), {})
        self.assertEqual(self.visit([*mods[:2], here('later', '1.2', 'L')]), {})
        self.assertEqual(self.visit([*mods[:2], here('later', '1.3', 'L')]), {'later': 'UPDATED'})

    def test_new_stays_new_when_it_updates(self):
        self.visit([here('lamp', '1')])
        self.assertEqual(self.visit([here('lamp', '1'), here('more', '1')]), {'more': 'NEW'})
        self.assertEqual(self.visit([here('lamp', '1'), here('more', '2')]), {'more': 'NEW'})
        self.assertEqual(self.visit([here('lamp', '1'), here('more', '2')], 'page:more'), {})

    # ---- UPDATED
    def test_updated_until_the_player_switches_it(self):
        self.visit([here('lamp', '1.9'), listed('hello', '1')])   # never switched: the version of the first visit counts
        self.assertEqual(self.visit([here('lamp', '1.10'), listed('hello', '2')]), {'lamp': 'UPDATED'})   # not one that isn't here
        self.assertEqual(self.visit([here('lamp', '2'), listed('hello', '2')]), {'lamp': 'UPDATED'})      # updated twice
        self.assertEqual(self.visit([here('lamp', '2'), listed('hello', '2')], 'page:lamp'), {})
        self.assertEqual(self.visit([here('lamp', '2.0.0'), listed('hello', '2')]), {})   # the same version
        self.assertEqual(self.visit([here('lamp', '2.1'), listed('hello', '2')]), {'lamp': 'UPDATED'})

    def test_updated_while_the_game_runs(self):
        out = self.start([here('lamp', '1')], 'rows', 'show', 'page:lamp', 'update:lamp:2', 'rows', 'page:lamp', 'rows', 'quit')
        first, then = out.split('\npage 0\n')[1].split('\npage 1\n')
        self.assertEqual((self.tags(first), self.tags(then)), ({'lamp': 'UPDATED'}, {}))

    def test_gone_back(self):
        self.visit([here('lamp', '2')], 'page:lamp')
        self.assertEqual(self.visit([here('lamp', '1')]), {})
        self.assertEqual(self.visit([here('lamp', '2')]), {})                 # seen before
        self.assertEqual(self.visit([here('lamp', '1')], 'page:lamp'), {})
        self.assertEqual(self.visit([here('lamp', '2')]), {'lamp': 'UPDATED'})   # since they looked at 1

    def test_removed_and_installed_again(self):
        self.visit([here('lamp', '1'), here('other', '1')])
        self.assertEqual(self.visit([here('other', '1')]), {})
        self.assertEqual(self.visit([here('lamp', '1'), here('other', '1')]), {})
        self.assertEqual(self.visit([listed('lamp', '2'), here('other', '1')]), {})
        self.assertEqual(self.visit([listed('lamp', '2'), here('other', '1')], 'install:lamp', 'set:lamp:1', 'page:lamp'), {})

    def test_no_version(self):
        self.visit([here('lamp', ''), here('odd', 'spring')])
        self.assertEqual(self.visit([here('lamp', ''), here('odd', 'spring')]), {})
        self.assertEqual(self.visit([here('lamp', '1'), here('odd', 'autumn')]), {})   # no order between them: never a guess
        self.assertEqual(self.visit([here('lamp', ''), here('odd', 'spring')], 'page:lamp'), {})

    def test_ours_that_moved_into_a_folder(self):
        self.visit([ours('classic', '1.0.0')])
        self.assertEqual(self.visit([ours('classic', '1')]), {})
        self.assertEqual(self.visit([ours('classic', '1.1')]), {'classic': 'UPDATED'})

    # ---- a mod in parts: one card
    def test_a_mod_in_parts(self):
        two = [part('a', '1.0'), part('b', '1.2')]
        self.visit([here('lamp', '1')])
        self.assertEqual(self.visit([here('lamp', '1'), *two]), {'pack': 'NEW'})
        self.assertEqual(self.visit([here('lamp', '1'), *two], 'page:pack'), {})
        self.assertEqual(self.visit([here('lamp', '1'), *two]), {})
        up = [part('a', '1.2'), part('b', '1.2')]   # the older of them, to what the other had: still an update
        self.assertEqual(self.visit([here('lamp', '1'), *up]), {'pack': 'UPDATED'})
        self.assertEqual(self.visit([here('lamp', '1'), *up], 'page:pack'), {})
        self.assertEqual(self.visit([here('lamp', '1'), *up, part('c', '1.2')]), {})   # one more part
        self.assertEqual(self.visit([here('lamp', '1'), part('b', '1.2')]), {})        # one less

    def test_a_mod_in_parts_known_before_it_was_here(self):
        self.visit([listed('pack', '1.0', 'LM'), here('lamp', '1')])
        self.assertEqual(self.visit([part('a', '1.0'), part('b', '1.0'), here('lamp', '1')]), {})
        self.assertEqual(self.visit([part('a', '1.0'), part('b', '1.1'), here('lamp', '1')]), {'pack': 'UPDATED'})

    # ---- the record
    def test_the_record_is_written_while_the_game_runs(self):
        out = self.start([here('lamp', '1')], 'rows', 'show', 'saved:lamp')   # no quit: the game may end in any way
        self.assertIn('saved 1', out)
        self.assertEqual([p.name for p in self.settings.iterdir()], ['mod-catalog-seen.txt'])
        self.assertRegex(self.record.read_text(encoding='utf-8'), r'^mods-seen 1 \d+ 0\n(.+\t.*\n)*lamp\t1\n')

    def test_a_damaged_record_starts_anew(self):
        mods = [here('lamp', '1'), here('other', '1')]
        self.visit(mods)
        good = self.record.read_bytes()
        self.assertEqual(self.visit([*mods, here('more', '1')]), {'more': 'NEW'})
        for bad in (b'', b'\0' * 200, b'133111222333\n', good[:-3], good[:good.rindex(b'lamp')], good + b'x', good + b'x\ty\n',
                    good.replace(b'\t', b' ', 1), good.replace(b'mods-seen 1', b'mods-seen 2'), good + good, good.replace(b'lamp', b'l' * 200),
                    re.sub(rb'1 \d+ 0', b'1 99999999999999 7', good)):
            with self.subTest(bad=bad[:40]):
                self.record.write_bytes(bad)
                self.assertEqual(self.visit([here('lamp', '2'), here('other', '1'), here('more', '1')]), {})
                self.assertEqual(self.visit([here('lamp', '2'), here('other', '1'), here('more', '2')]), {'more': 'UPDATED'})   # whole again
        self.record.write_bytes(good.replace(b'\n', b'\r\n'))   # saved by an editor: still the same
        self.assertEqual(self.visit([*mods, here('more', '1')]), {'more': 'NEW'})

    def test_a_record_that_cant_be_written(self):
        self.record.mkdir()
        self.assertEqual(self.visit([here('lamp', '1')], 'page:lamp'), {})
        self.assertTrue(self.record.is_dir())

    def test_the_window_and_the_end_of_the_game_tell_the_catalog(self):
        def body(path, start):
            return re.search(start + r'.*?\n\}', (ROOT / path).read_text(encoding='utf-8'), re.S).group(0)
        self.assertIn('cat_showing();', body('runtime/ui/catalog_window.cpp', r'\nvoid catalog_window_show\('))
        self.assertIn('cat_at_quit();', body('runtime/gfx_present.c', r'\nvoid gfx_window_closed\(void\) \{'))
        self.assertIn('cat_at_quit();', (ROOT / 'runtime/svc.c').read_text(encoding='utf-8'))   # the game's own quit


if __name__ == '__main__':
    unittest.main()
