"""Mods that change places at the next start (runtime/mod_journal.h): the new version of one that runs, and one that goes back to the
version it had before. The process ends at every change to the disk, in the run that asks and in the start that does it, and the next
start always finds the old or the new version whole.

    python tests/mod_journal_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import contextlib
import json
import os
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]

import mod_library_keep_test as keep  # noqa: E402
from installer import mods  # noqa: E402
from mod_library_keep_test import WORK, hosted, put, tree  # noqa: E402
from side_by_side import load_tests  # noqa: E402, F401

NAMES = ('core', 'pack')
CUT_OFF_PARTS = 4   # damaged_after_a_cut_off_start starts the check thousands of times: in parts that run side by side


@contextlib.contextmanager
def unreadable(path):
    """The file is there and can be replaced, but not read."""
    if os.name == 'nt':
        icacls = lambda *a: subprocess.run(['icacls', str(path), *a], check=True, capture_output=True)
        icacls('/deny', '*S-1-1-0:(RD)')
    else:
        path.chmod(0)
        if os.access(path, os.R_OK):
            raise unittest.SkipTest('root reads everything')
    try:
        yield
    finally:
        if os.name == 'nt':
            icacls('/remove:d', '*S-1-1-0')
        else:
            path.chmod(0o644)


@unittest.skipUnless(keep.base.clang(), 'clang is not installed')
class Journal(keep.Game):
    """The library's own tests are not run again: only what is below."""

    def version(self, at):
        files = tree(self.root / at)
        if not files:
            return None
        self.assertEqual(sorted(files), ['README.md', 'mod.json'], at)   # whole
        v = files['README.md'].decode()[8:]
        self.assertIn(f'"{v}"', files['mod.json'].decode(), at)
        return v

    def now(self):
        """{mod: (its version, the version before)}"""
        return {i: (self.version(i), self.version(f'.versions/{i}')) for i in NAMES}

    def lib_has(self, version):
        self.library(*(hosted(i, version) for i in NAMES))

    def have(self, *versions):
        """Installs the versions one after the other, with the mods off, then turns them on."""
        shutil.rmtree(self.root)
        self.root.mkdir()
        for v in versions:
            self.lib_has(v)
            self.run_game('start-set ' + ','.join(NAMES))
        self.run_game(';'.join(f'switch-on {i}' for i in NAMES))

    def start_with(self, how='swap', steps='waits', **env):
        """A start of the game that begins (swap) or only finishes (finish) changes; its lines about the mods."""
        self.out = self.run_game(steps, XCX_TEST_START=how, **env)
        return [line for line in self.out if line.startswith('waits ')]

    def left(self):
        """{mod: why its waiting version was left out} (MOD_JOURNAL_...)"""
        return {line.split()[1]: int(line.split()[2]) for line in self.out if line.startswith('left ')}

    def until_the_end(self, prepare, run):
        """run(XCX_TEST_BREAK) on what prepare() leaves, ending at the nth change to the disk, until it gets to its end."""
        for n in range(1, 300):
            prepare()
            run(f'kill:{n}')
            ended = any(line.startswith(('after ', 'waits ')) for line in self.out)
            yield n
            if ended:
                self.assertGreater(n, 3)
                return
        self.fail('never got to its end')

    def test_an_update_of_a_running_mod_waits(self):
        self.have('1.0')
        self.lib_has('1.1')
        got = self.start_with(steps='start-set core,pack;waits')
        self.assertEqual(got, [f'waits {i} 1.0 11.1 0 0 on 1' for i in NAMES])   # 1.0 runs, 1.1 waits, no update offered
        self.assertEqual(self.now(), dict.fromkeys(NAMES, ('1.0', None)))
        self.assertIn('last pack 2 0', self.out)
        self.start_with('finish')   # a run that begins nothing
        self.assertEqual(self.now(), dict.fromkeys(NAMES, ('1.0', None)))
        self.assertEqual(self.start_with(), [f'waits {i} 1.1 0 11.0 0 on 1' for i in NAMES])
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.1', '1.0')), []))

    def test_off_or_not_started_yet_it_changes_at_once(self):
        self.have('1.0')
        self.lib_has('1.1')
        self.run_game('start-set core,pack')
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.1', '1.0')), []))
        self.run_game('back core')
        self.assertEqual(self.now(), {'core': ('1.0', '1.1'), 'pack': ('1.1', '1.0')})
        self.run_game('back core')   # and forward again
        self.assertEqual(self.now()['core'], ('1.1', '1.0'))

    def test_a_newer_one_takes_the_place_of_one_that_waits(self):
        self.have('1.0')
        self.lib_has('1.1')
        self.start_with(steps='start-set core,pack')
        self.lib_has('1.2')
        self.assertEqual(self.start_with('finish', 'listed core;waits'), [f'waits {i} 1.0 11.1 0 1 on 1' for i in NAMES])
        self.start_with('finish', 'install core')
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), ({'core': ('1.2', '1.0'), 'pack': ('1.1', '1.0')}, []))

    def test_going_back_while_an_update_waits_and_calling_it_off(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack;back core;waits')
        self.assertIn('waits core 1.1 21.0 0 0 on 1', self.out)
        self.start_with('finish', 'unwait core;unwait pack')
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.1', '1.0')), []))
        self.start_with(steps='back core')
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), ({'core': ('1.0', '1.1'), 'pack': ('1.1', '1.0')}, []))

    def test_a_removed_mod_does_not_come_back(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack;remove core')
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), ({'core': (None, None), 'pack': ('1.2', '1.1')}, []))

    def test_a_file_that_is_open_puts_it_off_for_the_whole_group(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        before = self.now()
        for name in NAMES:
            self.start_with(XCX_TEST_BREAK=f'busy:{name}')
            self.assertEqual(self.now(), before, name)
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.2', '1.1')), []))

    def test_every_rename_that_is_refused(self):
        for n in range(1, 12):
            for more in ('', '+'):
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps='start-set core,pack')
                self.start_with(XCX_TEST_BREAK=f'fail:{n}{more}')
                self.start_with()
                with self.subTest(n=n, more=more):
                    self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.2', '1.1')), []))

    def test_what_the_player_changed_is_kept_for_them(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        put(self.root / 'core', {'notes.txt': b'my work'})   # while it waits: another copy than the one the update was for
        mine = tree(self.root / 'core')
        self.start_with()
        self.assertEqual((tree(self.root / 'core'), self.version('pack'), self.leftovers(), self.kept()), (mine, '1.1', [], []))
        # a folder by hand, replaced on a yes
        self.have('1.0')
        shutil.rmtree(self.root / 'core')
        put(self.root / 'core', WORK)
        self.start_with(steps='install core;replace core')
        self.assertEqual(tree(self.root / 'core'), WORK)
        self.start_with()
        self.assertEqual((self.version('core'), self.kept(), self.version('.versions/core')), ('1.0', [WORK], None))

    def test_the_one_that_ran_in_the_last_good_start_stays_the_version_before(self):
        self.have('1.0')
        for name in ('mod.json', 'README.md'):   # written at the same moment, both have the same mark: only core ran in the good start
            at = (self.root / 'core' / name).stat()
            os.utime(self.root / 'pack' / name, ns=(at.st_atime_ns, at.st_mtime_ns))
        marks = dict(line.split()[1:] for line in self.run_game('mark core;mark pack') if line.startswith('mark '))
        self.assertEqual(marks['core'], marks['pack'])
        good = 'core ' + marks['core']
        for version in ('1.1', '1.2'):
            self.lib_has(version)
            self.start_with(steps='start-set core,pack', XCX_TEST_GOOD=good)
            self.start_with(XCX_TEST_GOOD=good)
        self.assertEqual((self.now(), self.leftovers()), ({'core': ('1.2', '1.0'), 'pack': ('1.2', '1.1')}, []))

    def test_too_many_bytes_of_versions(self):
        """The oldest goes first, never one of the group that just changed, and never a copy the player changed."""
        self.have('1.0')
        old = self.root / '.versions/older'
        shutil.copytree(self.root / 'core', old)
        (self.root / '.versions/kept.txt').write_bytes(b'older\n')
        self.lib_has('1.1')
        self.start_with(steps='start-set core,pack')
        self.start_with(XCX_TEST_VERSIONS_MAX='1')
        self.assertEqual((self.now(), old.exists(), self.kept()), (dict.fromkeys(NAMES, ('1.1', '1.0')), False, []))
        self.assertEqual(sorted((self.root / '.versions/kept.txt').read_text().split()), sorted(NAMES))
        # both by hand, replaced on a yes: they go to .previous, whatever the size
        self.have('1.0')
        for name in NAMES:
            put(self.root / name, {'notes.txt': name.encode()})
        mine = [tree(self.root / name) for name in NAMES]
        self.lib_has('1.1')
        self.start_with(steps='start-set core,pack;start-yes;start-yes')
        self.start_with(XCX_TEST_VERSIONS_MAX='1')
        self.assertEqual({i: self.version(i) for i in NAMES}, dict.fromkeys(NAMES, '1.1'))
        self.assertCountEqual(self.kept(), mine)
        # one changed where it is kept, which is the oldest when there is too much
        self.have('1.0', '1.1')
        put(self.root / '.versions/pack', {'notes.txt': b'my work'})
        mine = tree(self.root / '.versions/pack')
        self.lib_has('1.2')
        self.start_with(steps='start-set core')
        self.start_with(XCX_TEST_VERSIONS_MAX='1')
        self.assertEqual((self.now()['core'], self.version('pack'), self.kept()), (('1.2', '1.1'), '1.1', [mine]))
        self.assertFalse((self.root / '.versions/pack').exists())

    def everywhere(self):
        """What each mod folder holds, wherever below mods/ one can be."""
        places = [self.root / at for at in ('', '.previous', '.versions', '.versions/.out', '.queue/ready', '.queue/back')]
        return [tree(p) for at in places if at.is_dir() for p in at.iterdir() if p.is_dir()]

    def test_a_kept_version_the_player_changed_is_never_deleted(self):
        """Whatever takes its place or removes the mod, it goes to .previous."""
        ways = {'an update at a start': lambda: (self.start_with(steps='start-set core,pack'), self.start_with()),
                'an update at once': lambda: self.run_game('start-set core,pack'),
                'back at a start': lambda: (self.start_with(steps='back pack'), self.start_with()),
                'back at once': lambda: self.run_game('back pack'),
                'removed': lambda: self.run_game('remove pack'),
                'removed while it is on its way back': lambda: self.start_with(steps='back pack;remove pack')}
        for name, do in ways.items():
            self.have('1.0', '1.1')
            put(self.root / '.versions/pack', {'notes.txt': b'my work'})
            mine = tree(self.root / '.versions/pack')
            self.lib_has('1.2')
            do()
            with self.subTest(name):
                self.assertEqual(self.kept(), [mine])
                self.assertEqual(self.version('pack'), None if 'removed' in name else '1.2' if 'update' in name else '1.1')

    def test_the_players_copy_whose_move_is_refused(self):
        """The change is done but for that: another start moves it, and an update before then does not delete it."""
        for later in ('a start', 'an update'):
            refused = 0
            for n in range(1, 14):
                self.have('1.0')
                put(self.root / 'core', {'notes.txt': b'my work'})
                mine = tree(self.root / 'core')
                self.lib_has('1.1')
                self.start_with(steps='install core;replace core')
                self.start_with(XCX_TEST_BREAK=f'fail:{n}')
                refused += (self.root / '.versions/core/notes.txt').exists()
                with self.subTest(n=n, later=later):
                    self.assertIn(mine, self.everywhere())
                    if later == 'a start':
                        self.start_with()
                        self.assertEqual((self.version('core'), self.kept(), self.leftovers()), ('1.1', [mine], []))
                        self.assertFalse((self.root / '.queue/journal.txt').exists())
                    else:
                        self.lib_has('1.2')
                        self.start_with('finish', 'install core')
                        self.start_with()
                        self.start_with()
                        self.assertIn(mine, self.everywhere())
            self.assertGreater(refused, 0)

    def test_a_done_change_of_which_one_mod_is_removed_since(self):
        """Its line stayed: calling off the other one's still finds nothing to undo."""
        for how in ('by hand', 'in the library'):
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            self.start_with(steps='start-set core,pack')
            self.start_with(XCX_TEST_BREAK='kept:journal.txt')
            if how == 'by hand':
                shutil.rmtree(self.root / 'core')
            else:
                self.run_game('remove core', XCX_TEST_BREAK='full:journal.txt')
            self.run_game('unwait pack')
            with self.subTest(how):
                self.assertEqual((self.version('core'), self.now()['pack']), (None, ('1.2', '1.1')))

    def test_what_too_many_bytes_leave_alone(self):
        """The version before of a mod that waits in another group, any while the journal is unreadable, and one that can't be read."""
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='install pack')   # it waits: its version before stays while core changes at once
        self.run_game('switch-off core')
        self.run_game('install core', XCX_TEST_VERSIONS_MAX='1')
        self.assertEqual(self.now(), {'core': ('1.2', '1.1'), 'pack': ('1.1', '1.0')})
        for what in ('.queue/journal.txt', '.versions/pack/library.ini'):
            self.have('1.0', '1.1')
            self.run_game('switch-off core')
            self.lib_has('1.2')
            at = self.root / what
            if not at.exists():
                put(self.root, {what: b'xcx mod journal 1\n'})
            with unreadable(at):
                self.run_game('install core', XCX_TEST_VERSIONS_MAX='1')
            with self.subTest(what):
                self.assertEqual((self.version('core'), self.version('.versions/pack'), self.kept()), ('1.2', '1.0', []))

    def test_a_removal_that_is_refused_takes_nothing(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        self.start_with('finish', 'remove core', XCX_TEST_BREAK='busy:core')
        self.assertEqual(self.now(), dict.fromkeys(NAMES, ('1.1', '1.0')))
        self.start_with()
        self.assertEqual(self.now(), dict.fromkeys(NAMES, ('1.2', '1.1')))

    def test_a_done_change_whose_line_stays_is_not_undone(self):
        """The journal could not be written after the change: calling off what waits, or another version, finds nothing to undo."""
        for steps in ('unwait core', 'start-set core,pack'):
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            self.start_with(steps='start-set core,pack')
            self.start_with(steps=steps, XCX_TEST_BREAK='kept:journal.txt')
            self.assertEqual(self.now(), dict.fromkeys(NAMES, ('1.2', '1.1')), steps)
            self.start_with()
            self.start()   # a download that found no place is the library's to clear
            self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.2', '1.1')), []), steps)

    def test_a_line_without_a_mark(self):
        """The copy could not be read when the update was put aside, and the start ended after that copy left its place."""
        def prepare():
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            self.start_with(steps='start-set core,pack')
            at = self.root / '.queue/journal.txt'
            lines = [line.split() for line in at.read_text().splitlines()]
            at.write_bytes(b''.join(' '.join([*w[:3], '0', w[4]] if len(w) == 5 and w[1] == 'update' else w).encode() + b'\n' for w in lines))
        for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
            self.start_with()
            self.start()
            with self.subTest(kill=n):
                self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.2', '1.1')), []))

    # ---- the process ends anywhere

    def test_killed_while_the_update_is_put_aside(self):
        def prepare():
            self.have('1.0', '1.1')
            self.lib_has('1.2')
        for n in self.until_the_end(prepare, lambda b: self.start_with(steps='start-set core,pack', XCX_TEST_BREAK=b)):
            self.start()   # the library's own cleanup of a half download
            self.start_with()
            with self.subTest(kill=n):
                self.assertIn(self.now(), (dict.fromkeys(NAMES, ('1.1', '1.0')), dict.fromkeys(NAMES, ('1.2', '1.1'))))
                self.assertEqual((self.leftovers(), self.kept()), ([], []))

    def test_killed_while_they_change_places(self):
        for how in ('swap', 'finish'):
            def prepare():
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps='start-set core,pack')
            for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
                between = {i: [v for v in (self.version(i), self.version(f'.queue/ready/{i}')) if v] for i in NAMES}
                self.start_with(how)
                with self.subTest(kill=n, how=how):
                    self.assertTrue(all(between.values()), between)   # never both gone
                    new = dict.fromkeys(NAMES, ('1.2', '1.1'))
                    self.assertIn(self.now(), (new,) if how == 'swap' else (new, dict.fromkeys(NAMES, ('1.1', '1.0'))))
                    self.start_with()
                    self.start()
                    self.assertEqual((self.now(), self.leftovers(), self.kept()), (new, [], []))

    def test_killed_twice(self):
        for first in (2, 4, 6):
            def prepare():
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps='start-set core,pack')
                self.start_with(XCX_TEST_BREAK=f'kill:{first}')
            for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
                self.start_with()
                self.start()
                with self.subTest(first=first, kill=n):
                    self.assertEqual((self.now(), self.leftovers(), self.kept()), (dict.fromkeys(NAMES, ('1.2', '1.1')), [], []))

    def test_killed_while_it_goes_back(self):
        old, new = {'core': ('1.1', '1.0'), 'pack': ('1.1', '1.0')}, {'core': ('1.0', '1.1'), 'pack': ('1.1', '1.0')}
        def asked():
            self.have('1.0', '1.1')
            self.start_with(steps='back core')
        for n in self.until_the_end(lambda: self.have('1.0', '1.1'), lambda b: self.start_with(steps='back core;waits', XCX_TEST_BREAK=b)):
            self.start_with()
            self.start()
            with self.subTest(asking=n):
                self.assertIn(self.now(), (old, new))
                self.assertEqual((self.leftovers(), self.kept()), ([], []))
        for n in self.until_the_end(asked, lambda b: self.start_with(XCX_TEST_BREAK=b)):
            self.start_with()
            self.start()
            with self.subTest(changing=n):
                self.assertEqual((self.now(), self.leftovers(), self.kept()), (new, [], []))

    def test_a_name_that_leads_elsewhere(self):
        out = self.root.parent / 'elsewhere'
        shutil.rmtree(out, ignore_errors=True)
        put(out, WORK)
        self.have('1.0', '1.1')
        before = self.now()
        for bad in ('../elsewhere', '..\\elsewhere', 'con', 'C:x', '.previous'):
            (self.root / '.queue').mkdir(exist_ok=True)
            (self.root / '.queue/journal.txt').write_text(f'xcx mod journal 1\n1 update 0 0 {bad}\n2 back 0 0 {bad}\n', encoding='utf-8')
            self.start_with(steps=f'back {bad};unwait {bad};waits')
            with self.subTest(bad=bad):
                self.assertEqual((tree(out), self.now(), self.leftovers()), (WORK, before, []))

    # ---- the copy a line is for

    def ways(self):
        """What somebody does to mods/core outside the game: (its name, the doing, the version there after it)."""
        def copy():   # another copy of the version that ran, with times of its own
            files = tree(self.root / 'core')
            shutil.rmtree(self.root / 'core')
            put(self.root / 'core', files)
            for p in (self.root / 'core').rglob('*'):
                os.utime(p, (1e9, 1e9))
        def newer():
            shutil.rmtree(self.root / 'core')
            put(self.root / 'core', {'mod.json': b'{"logic": {}, "version": "1.3"}', 'README.md': b'read me 1.3'})
        def setup():
            mods.remove(self.dest, 'core')
        return (('removed', lambda: shutil.rmtree(self.root / 'core'), None), ('removed by Setup', setup, None), ('copied', copy, '1.1'), ('newer', newer, '1.3'))

    def test_what_waits_for_a_copy_that_is_gone_is_dropped(self):
        for steps in ('start-set core,pack', 'back core'):
            for how in ('swap', 'finish'):
                for name, do, after in self.ways():
                    self.have('1.0', '1.1')
                    self.lib_has('1.2')
                    self.start_with(steps=steps)
                    do()
                    self.start_with(how)
                    with self.subTest(steps=steps, how=how, way=name):
                        self.assertEqual((self.now(), self.leftovers(), self.kept()), ({'core': (after, '1.0'), 'pack': ('1.1', '1.0')}, [], []))
                        self.start_with()
                        self.start()
                        self.assertEqual((self.version('core'), self.version('pack'), self.leftovers()), (after, '1.1', []))

    def test_removed_after_a_start_that_was_cut_off(self):
        def prepare():
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            self.start_with(steps='start-set core,pack')
        for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
            there = (self.root / 'core').is_dir()   # else the start had just taken it out of its place
            shutil.rmtree(self.root / 'core', ignore_errors=True)
            self.start_with()
            self.start_with()
            self.start()
            with self.subTest(kill=n, there=there):
                self.assertEqual(self.version('core'), None if there else '1.2')
                self.assertIn(self.version('pack'), ('1.1', '1.2'))
                self.assertEqual((self.leftovers(), self.kept()), ([], []))

    def test_killed_while_it_is_dropped(self):
        for steps in ('start-set core,pack', 'back core'):
            def prepare():
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps=steps)
                shutil.rmtree(self.root / 'core')
            for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
                self.start_with()
                self.start()
                with self.subTest(steps=steps, kill=n):
                    self.assertEqual((self.now(), self.leftovers()), ({'core': (None, '1.0'), 'pack': ('1.1', '1.0')}, []))

    def test_a_removal_that_could_not_clear_what_waits(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        self.start_with('finish', 'remove core', XCX_TEST_BREAK='full:journal.txt')
        self.assertTrue((self.root / '.queue/ready/core').is_dir())
        self.start_with()
        self.assertEqual((self.version('core'), self.version('pack'), self.leftovers()), (None, '1.1', []))

    # ---- its place in the load order

    def test_it_keeps_its_place_in_the_list(self):
        order = b'# mine first\ncore\n# then\nother\npack\n#pack\nlast\n'
        at = self.root / 'romfs-enabled.txt'
        def prepare():
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            at.write_bytes(order)
            self.start_with(steps='start-set core,pack')
        for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
            self.start_with()
            with self.subTest(kill=n):
                self.assertEqual((self.version('core'), at.read_bytes()), ('1.2', order))
        self.start_with(steps='back core')
        self.start_with()
        self.assertEqual((self.version('core'), at.read_bytes()), ('1.1', order))
        off = order.replace(b'\ncore\n', b'\n#core\n').replace(b'other\npack\n', b'other\n')
        at.write_bytes(off)
        self.run_game('start-set core,pack')   # off, so at once
        self.run_game('back core')
        self.assertEqual((self.version('core'), self.version('pack'), at.read_bytes()), ('1.1', '1.2', off))

    # ---- files that are not what was put there

    def test_a_damaged_version_is_not_put_in(self):
        for steps, at, after in (('start-set core,pack', 'ready', '1.0'), ('back core', 'back', None)):
            for cut in ('README.md', 'library.ini'):
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps=steps)
                p = self.root / '.queue' / at / 'core' / cut
                p.write_bytes(b'\0' * p.stat().st_size)   # what a power cut leaves
                self.start_with()
                with self.subTest(steps=steps, cut=cut):
                    self.assertEqual((self.now(), self.leftovers()), ({'core': ('1.1', after), 'pack': ('1.1', '1.0')}, []))
                    self.assertEqual(len(self.kept()), steps == 'back core')   # a version from before may hold the player's work
                    self.assertEqual(self.left(), {'core': 1} | ({'pack': 3} if steps != 'back core' else {}))
                    self.start_with()
                    self.assertEqual(self.left(), {})

    def test_the_log_says_that_a_large_one_is_looked_at(self):
        self.have('1.0')
        self.lib_has('1.1')
        self.start_with(steps='start-set core,pack')
        (self.root / '.queue/ready/core/big.bin').write_bytes(bytes(60 << 20))
        self.start_with()
        self.assertEqual([line for line in self.out if 'looking at' in line], ['mods: looking at the 60 MB of core that waited, before they take their place'])

    def test_a_damaged_version_in_a_start_that_was_cut_off(self):
        def prepare():
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            self.start_with(steps='start-set core,pack')
        for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
            waits = self.root / '.queue/ready/pack/README.md'
            if not waits.is_file():
                continue
            waits.write_bytes(b'')
            self.start_with()
            self.start()
            with self.subTest(kill=n):
                self.assertEqual((self.now(), self.leftovers(), self.kept()), (dict.fromkeys(NAMES, ('1.1', '1.0')), [], []))

    def test_a_version_that_cannot_be_read_now_waits(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        with unreadable(self.root / '.queue/ready/core/README.md'):
            self.start_with()
            self.assertEqual(self.now(), dict.fromkeys(NAMES, ('1.1', '1.0')))
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.2', '1.1')), []))

    def test_files_that_do_not_reach_the_disk_are_no_install(self):
        self.have('1.0')
        self.lib_has('1.1')
        self.start_with(steps='start-set core,pack', XCX_TEST_BREAK='flush:README.md')
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.0', None)), []))

    def test_a_copy_that_was_moved_aside_is_back_before_the_mods_are_read(self):
        self.have('1.0')
        (self.root / 'core').rename(self.root / '.was-core-1700000000000')
        self.start_with()
        self.assertIn('at start core', self.out)

    def test_a_journal_that_cannot_be_read_now(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        with unreadable(self.root / '.queue/journal.txt'):
            self.start_with()
            self.assertEqual((self.now(), self.left()), (dict.fromkeys(NAMES, ('1.1', '1.0')), {}))
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.2', '1.1')), []))

    # ---- a damaged journal

    TEXTS = (b'', b'xcx mod journal 2\nsomething\n', b'xcx mod journal 1\n1 update 0', b'xcx mod journal 1\n1 update what\n', b'\x00\xff' * 50)

    def test_a_damaged_journal_is_put_aside(self):
        for text in self.TEXTS:
            for steps, how, ids in (('start-set core,pack', 'swap', NAMES), ('start-set core,pack', 'finish', NAMES), ('back core', 'swap', ('core',))):
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps=steps)
                at = self.root / '.queue/journal.txt'
                at.write_bytes(text)
                self.start_with(how)
                with self.subTest(text=text, steps=steps, how=how):
                    self.assertEqual((self.now(), self.leftovers(), self.kept()), (dict.fromkeys(NAMES, ('1.1', '1.0')), [], []))
                    self.assertEqual(self.left(), dict.fromkeys(ids, 4))
                    self.assertEqual((self.root / '.queue/journal.damaged.txt').read_bytes(), text)
                    self.start_with(steps='start-set core,pack')   # and all goes on
                    self.assertEqual(self.left(), {})
                    self.start_with(steps='back core')
                    self.assertEqual((self.version('core'), self.version('pack')), ('1.2', '1.2'))
                    self.start_with()
                    self.assertEqual(self.now(), {'core': ('1.1', '1.2'), 'pack': ('1.2', '1.1')})

    def test_a_journal_damaged_while_the_game_runs(self):
        self.have('1.0', '1.1')
        self.lib_has('1.2')
        self.start_with(steps='start-set core,pack')
        at = self.root / '.queue/journal.txt'
        at.write_bytes(b'xcx')
        self.run_game('start-stop;unwait core')
        self.assertEqual((self.now(), at.read_bytes()), (dict.fromkeys(NAMES, ('1.1', '1.0')), b'xcx'))   # only a start does it

    def damaged_after_a_cut_off_start(self, steps, first):
        """Every CUT_OFF_PARTSth step of the change from first on, and in the start after it every step of putting the journal aside."""
        new = ('1.2', '1.1') if steps != 'back core' else ('1.0', '1.1')
        old = ('1.1', '1.0')
        while True:
            def prepare():
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps=steps)
                self.start_with(XCX_TEST_BREAK=f'kill:{first}')
                self.done = any(line.startswith('waits ') for line in self.out)
                if not self.done:
                    (self.root / '.queue/journal.txt').write_bytes(b'xcx mod journal 1\n1 upd')
            prepare()
            if self.done:
                break
            for n in range(1, 60):
                prepare()
                self.start_with(XCX_TEST_BREAK=f'kill:{n}')
                ended = any(line.startswith('waits ') for line in self.out)
                self.start_with()
                self.start()
                with self.subTest(steps=steps, first=first, kill=n):
                    for i in NAMES:
                        self.assertIn(self.now()[i], (old, new), i)
                    self.assertEqual((self.leftovers(), self.kept()), ([], []))
                if ended:
                    break
            else:
                self.fail('never got to its end')
            first += CUT_OFF_PARTS
        self.assertGreater(first, 6)

    def test_the_players_own_copy_when_the_journal_is_damaged(self):
        def prepare():
            self.have('1.0')
            put(self.root / 'core', {'notes.txt': b'my work'})
            self.mine = tree(self.root / 'core')
            self.lib_has('1.1')
            self.start_with(steps='install core;replace core')
        for n in self.until_the_end(prepare, lambda b: self.start_with(XCX_TEST_BREAK=b)):
            at = self.root / '.queue/journal.txt'
            if not at.is_file():
                continue
            at.write_bytes(b'')
            self.start_with()
            self.start()
            with self.subTest(kill=n):
                self.assertIn(self.mine, [tree(self.root / 'core')] + self.kept())
                self.assertEqual(self.leftovers(), [])

    # ---- what the page says of a version that was left out

    def test_why_it_was_left_out(self):
        for steps in ('start-set core,pack', 'back core'):
            for name, do, after in self.ways():
                self.have('1.0', '1.1')
                self.lib_has('1.2')
                self.start_with(steps=steps)
                do()
                self.start_with()
                with self.subTest(steps=steps, way=name):   # one that is gone has nothing to say
                    want = {'core': 2} if after else {}
                    self.assertEqual(self.left(), want | ({'pack': 3} if steps != 'back core' else {}))
                    self.start_with()
                    self.assertEqual(self.left(), {})

    def test_an_install_that_changes_it_at_once_calls_off_what_waits(self):
        for steps in ('start-set core,pack', 'back core'):
            self.have('1.0', '1.1')
            self.lib_has('1.2')
            self.start_with(steps=steps)
            self.lib_has('1.3')
            self.run_game('start-set core')   # nothing runs: a start without mods
            with self.subTest(steps=steps):
                self.assertEqual(self.now()['core'], ('1.3', '1.1'))
                self.assertEqual([x for x in self.leftovers() if 'core' in x], [])
                self.start_with()
                self.assertEqual((self.left(), self.leftovers()), ({}, []))
                self.assertEqual(self.now(), {'core': ('1.3', '1.1'), 'pack': ('1.2', '1.1') if steps != 'back core' else ('1.1', '1.0')})

    # ---- a new version's way to the disk

    def test_a_file_that_is_held_for_a_moment(self):
        self.have('1.0')
        self.lib_has('1.1')
        self.start_with(steps='start-set core,pack', XCX_TEST_BREAK='flush-late:README.md')
        self.start_with()
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.1', '1.0')), []))

    def test_canceled_while_it_goes_to_the_disk(self):
        self.have('1.0')
        self.library(*(hosted(i, '1.1', files={'mod.json': b'{"logic": {}, "version": "1.1"}', **{f'pictures/{k:02}.jpg': b'x' for k in range(20)}}) for i in NAMES))
        out = self.run_game('start-set core,pack', XCX_TEST_BREAK='flush-stop:3')
        self.assertEqual((self.now(), self.leftovers()), (dict.fromkeys(NAMES, ('1.0', None)), []))
        tried = [int(line.split()[1]) for line in out if line.startswith('flushes ')]
        self.assertEqual(tried, [3], out)   # none after it

    def test_a_list_nobody_can_read_is_not_written(self):
        self.have('1.0')
        at = self.root / 'romfs-enabled.txt'
        before = at.read_bytes()
        self.assertIn(b'core', before)
        for step in ('switch-off pack', 'switch-on pack', 'remove pack'):   # the first through romfs_mods.c, the last through mod_library.c
            with unreadable(at):
                self.run_game(step)
            self.assertEqual(at.read_bytes(), before, step)
        at.write_bytes(b'')   # empty is not unreadable
        self.run_game('switch-on core')
        self.assertEqual(at.read_bytes(), b'core\n')


for what, how in (('an_update', 'start-set core,pack'), ('a_way_back', 'back core')):
    for part in range(1, CUT_OFF_PARTS + 1):
        setattr(Journal, f'test_damaged_after_{what}_that_was_cut_off_{part}',
                lambda self, how=how, part=part: self.damaged_after_a_cut_off_start(how, part))

for name in dir(keep.Game):   # the inherited ones
    if name.startswith('test_') and name not in vars(Journal):
        setattr(Journal, name, None)

if __name__ == '__main__':
    unittest.main()
