"""Placing a mod survives the end of the process at any moment (runtime/mod_library.c): after each change an install makes to
the disk the process ends, and the next start finds the mod whole, old or new, and nothing of the install left over.

    python tests/mod_place_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import hashlib
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]

import mod_library_keep_test as keep  # noqa: E402
from mod_library_keep_test import WORK, hosted, put, tree  # noqa: E402


@unittest.skipUnless(keep.base.clang(), 'clang is not installed')
class Place(keep.Game):
    """The library's own tests are not run again: only what is below."""

    def killed_everywhere(self, prepare, steps):
        """Runs steps on what prepare() leaves, once for each n, the process ending at the nth change to the disk, until one run
        gets to its end; yields n after the next start."""
        for n in range(1, 400):
            shutil.rmtree(self.root)
            self.root.mkdir()
            prepare()
            out = self.run_game(steps, XCX_TEST_BREAK=f'kill:{n}')
            ended = any(line.startswith('after ') for line in out)
            self.start()
            yield n
            if ended:
                self.assertGreater(n, 5)
                return
        self.fail('never got to its end')

    def test_one_mod(self):
        old, new = hosted('shelf', '1.0'), hosted('shelf', '1.1')
        whole = {b'read me 1.0', b'read me 1.1'}
        for what in ('fresh', 'update', 'by hand'):
            def prepare():
                if what == 'by hand':
                    put(self.root / 'shelf', WORK)
                elif what == 'update':
                    self.library(old)
                    self.assertEqual(self.install('shelf'), '')
                self.library(new)
            for n in self.killed_everywhere(prepare, 'install shelf;replace shelf'):
                with self.subTest(what=what, kill=n):
                    now = tree(self.root / 'shelf')
                    if what == 'by hand':
                        self.assertTrue(now == WORK or now.get('README.md') == b'read me 1.1', now)
                        self.assertTrue(self.everywhere(WORK), (now, self.kept()))
                    elif now or what == 'update':
                        self.assertEqual(len(now), 2, now)
                        self.assertIn(now['README.md'], whole)
                        self.assertEqual(self.kept(), [], 'half a copy of ours was kept as if it were the player\'s')
                    self.assertEqual(self.leftovers(), [])

    def test_an_update_that_brings_or_drops_a_script(self):
        """The lists a mod is on in follow its form, also when the process ends between the swap and their change."""
        json_ = lambda version, more: b'{"logic": {}, "version": "%s"%s}' % (version.encode(), more)
        forms = {'data': lambda v: hosted('shelf', v, {'mod.json': json_(v, b''), 'README.md': b'read me ' + v.encode()}),
                 'script': lambda v: hosted('shelf', v, {'mod.json': json_(v, b', "script": "main.lua"'), 'main.lua': b'return {}', 'README.md': b'read me ' + v.encode()})}

        def library(form, version):
            entry, files = forms[form](version)
            self.library((dict(entry, kind='lua' if form == 'script' else 'romfs'), files))
        want = {'data': {'romfs-enabled': ['shelf']}, 'script': {'enabled': ['shelf'], 'romfs-enabled': ['shelf'], 'catalog': ['shelf']}}
        for form, to in (('data', 'script'), ('script', 'data'), ('script', 'script'), (None, 'script')):
            def prepare():
                if form:
                    library(form, '1.0')
                    self.run_game('install shelf;on shelf')
                    self.assertEqual(self.lists(), want[form])
                library(to, '1.1')
            for n in self.killed_everywhere(prepare, 'install shelf'):
                with self.subTest(form=form, to=to, kill=n):
                    now = tree(self.root / 'shelf').get('README.md')
                    if form is None:
                        self.assertEqual(self.lists(), {'catalog': ['shelf']} if now else {})
                        continue
                    self.assertIn(now, (b'read me 1.0', b'read me 1.1'))
                    lists = self.lists()
                    if to == 'data':
                        lists.pop('catalog', None)   # stays: it only names mods the Mods page shows while off
                    got = dict(want[to if now == b'read me 1.1' else form])
                    if to == 'data':
                        got.pop('catalog', None)
                    self.assertEqual(lists, got)
                    self.assertEqual((self.kept(), self.leftovers()), ([], []))
            self.assertEqual(now, b'read me 1.1')

    FORMS = keep.FORMS

    def on(self, lists):
        for name in ('enabled', 'romfs-enabled'):
            (self.root / f'{name}.txt').write_text('shelf\n' if name in lists else '')

    def on_in(self):
        return [name for name in ('enabled', 'romfs-enabled') if name in self.lists()]

    @staticmethod
    def with_files(files):
        """A mod with game files is an archive (mod_library_scan.c, mod_zip_unpack_romfs): its entry and that."""
        data = b''.join(b'%d %s\n%s' % (len(d), n.encode(), d) for n, d in files.items())
        return (dict(id='shelf', kind='romfs', name='Shelf', version='2.0', author='a', description='d', install=1, needs=[],
                     requires=[], url='https://raw.githubusercontent.com/jmars125/xcx-recomp-mods/main/shelf.zip', size=len(data),
                     sha256=hashlib.sha256(data).hexdigest()), {'shelf.zip': data})

    def test_every_form_to_every_form(self):
        for old, (before, was) in self.FORMS.items():
            for new, (after, want) in self.FORMS.items():
                for how in ('update', 'start', 'cleanup', 'off'):
                    with self.subTest(old=old, new=new, how=how):
                        shutil.rmtree(self.root)
                        self.root.mkdir()
                        self.on([] if how == 'off' else was)
                        if how in ('update', 'off'):
                            put(self.root / 'shelf', before)
                            entry, files = self.with_files(after) if 'romfs' in new else hosted('shelf', '2.0', after)
                            if new == 'json, romfs':   # its script from the library, its game files from the zip
                                zipped, files = self.with_files({n: d for n, d in after.items() if n.startswith('romfs/')})
                                entry, own = hosted('shelf', '2.0', {n: d for n, d in after.items() if not n.startswith('romfs/')})
                                entry.update(install=3, zip={k: zipped[k] for k in ('url', 'sha256', 'size')})
                                files = {**files, **own}
                            self.library((dict(entry, kind='lua' if new in ('ini', 'json', 'json, romfs') else 'romfs'), files))
                            out = self.run_game('install shelf;replace shelf')
                            self.assertEqual(tree(self.root / 'shelf'), after, [x for x in out if x.startswith('message')])
                        else:   # the game ended between the renames and the lists
                            put(self.root / 'shelf', after)
                            put(self.root / '.keep-shelf-1700000000001', before)
                            self.run_game(**{'XCX_TEST_PUT_BACK' if how == 'start' else 'XCX_TEST_CLEANUP': '1'})
                        self.assertEqual(self.on_in(), [] if how == 'off' else want)

    def test_off_is_off_in_both_lists(self):
        for form, (files, _) in self.FORMS.items():
            with self.subTest(form):
                shutil.rmtree(self.root)
                put(self.root / 'shelf', files)
                self.on(['enabled', 'romfs-enabled'])   # one of them may be a line another version left
                self.run_game('off shelf')
                self.assertEqual(self.on_in(), [])

    def test_a_list_that_cannot_be_written(self):
        (before, was), (after, want) = self.FORMS['data'], self.FORMS['json']
        def update(broken):
            shutil.rmtree(self.root)
            put(self.root / 'shelf', before)
            self.on(was)
            entry, files = hosted('shelf', '2.0', after)
            self.library((dict(entry, kind='lua'), files))
            self.run_game('install shelf;replace shelf', XCX_TEST_BREAK=broken)
            self.assertEqual(tree(self.root / 'shelf'), after)
        update('late:enabled.txt')   # held for a moment
        self.assertEqual((self.on_in(), self.leftovers(), len(self.kept())), (want, [], 1))
        for name in ('enabled.txt', 'catalog.txt'):
            with self.subTest(name):
                update('full:' + name)
                self.assertEqual([p.split('-')[0] for p in self.leftovers()], ['.keep'])   # it says what is not done
                self.run_game(XCX_TEST_CLEANUP='1', XCX_TEST_BREAK='full:' + name)
                self.assertEqual([p.split('-')[0] for p in self.leftovers()], ['.keep'])
                self.start()
                self.assertEqual((self.lists(), self.leftovers(), len(self.kept())), ({**{n: ['shelf'] for n in want}, 'catalog': ['shelf']}, [], 1))

    def test_a_new_script_mod_the_mods_page_could_not_show(self):
        entry, files = hosted('shelf', '1.0', self.FORMS['ini'][0])
        self.library((dict(entry, kind='lua'), files))
        out = self.run_game('install shelf', XCX_TEST_BREAK='full:catalog.txt')
        self.assertTrue(any(line.startswith('message 1 ') for line in out), out)
        self.assertFalse((self.root / 'shelf').exists())

    def test_the_start_of_the_game_corrects_the_lists(self):
        # before the mods are read, so a mod is not half on for a run
        put(self.root / 'shelf', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b''})
        put(self.root / '.was-shelf-1700000000001', WORK)
        (self.root / 'romfs-enabled.txt').write_text('shelf\n')
        self.run_game(XCX_TEST_PUT_BACK='1')
        self.assertEqual(self.lists(), {'enabled': ['shelf'], 'romfs-enabled': ['shelf'], 'catalog': ['shelf']})

    def test_the_next_start_puts_the_mod_back(self):
        # before the game reads any mod (modlib_put_back), and with no look at the Mods tab
        old, new = hosted('shelf', '1.0'), hosted('shelf', '1.1')
        for n in range(1, 400):
            shutil.rmtree(self.root)
            self.root.mkdir()
            self.library(old)
            self.assertEqual(self.install('shelf'), '')
            self.library(new)
            ended = any(line.startswith('after ') for line in self.run_game('install shelf', XCX_TEST_BREAK=f'kill:{n}'))
            out = self.run_game(XCX_TEST_PUT_BACK='1')
            with self.subTest(kill=n):
                self.assertIn('after shelf romfs 1 0', out)
                self.assertIn(tree(self.root / 'shelf')['README.md'], (b'read me 1.0', b'read me 1.1'))
            if ended:
                return
        self.fail('never got to its end')

    # ---- a mod and what it needs, in one install (modlib_install_set)

    IDS = ('core', 'cloud', 'pack')

    def chain(self, version='1.0'):
        self.library(*(hosted(i, version) for i in self.IDS))

    def set(self, *more, **env):
        """Installs the three; returns what the library says it ended as, after each step."""
        self.out = self.run_game(';'.join(('start-set ' + ','.join(self.IDS),) + more), **env)
        self.got = [line for line in self.out if line.startswith('fetched mods/')]
        return [line for line in self.out if line.startswith('set ') and ' at ' in line]

    def versions(self):
        return {i: tree(self.root / i)['README.md'].decode()[8:] for i in self.IDS if (self.root / i).exists()}

    def test_a_set_lands_whole(self):
        self.chain()
        self.assertEqual(self.set(), ['set 3 at 2 of 3 pack 0'])
        self.assertEqual((self.versions(), self.leftovers()), (dict.fromkeys(self.IDS, '1.0'), []))
        self.assertIn('last pack 1 0', self.out)
        for i in self.IDS:
            self.assertIn(f'after {i} romfs 1 0', self.out)   # they arrive off

    def test_the_list_says_what_a_script_mod_needs(self):
        entries = [hosted(i, '1.0') for i in self.IDS]
        for (entry, _), needs in zip(entries, ([], 'cloud', ['core', 'not an id', 5, 'cloud'])):
            entry['requires'] = needs
        self.library(*entries)
        out = '\n'.join(self.run_game('start-list x'))
        self.assertIn('needs pack requires=core\nrequires=cloud', out)
        self.assertNotIn('needs core', out)
        self.assertNotIn('needs cloud', out)   # no list: nothing, and the entry is read on

    def test_one_download_fails_and_is_tried_again(self):
        self.chain()
        shutil.move(self.lib / 'mods/cloud/README.md', self.lib / 'away')
        self.assertEqual(self.set(), ['set 4 at 1 of 3 cloud 1'])
        self.assertEqual((self.versions(), self.leftovers()), ({}, ['.install-core']))
        shutil.move(self.lib / 'away', self.lib / 'mods/cloud/README.md')
        # in one run: the finished ones are not downloaded again. The file is out of reach once and the list then too (no index)
        (self.lib / 'index-4.old.json').write_bytes((self.lib / 'index-4.json').read_bytes())
        self.start()
        self.assertEqual(self.leftovers(), [])
        got = self.set('start-set ' + ','.join(self.IDS), XCX_TEST_UNSERVED='cloud/README.md', XCX_TEST_ONE_LIST='1')
        self.assertEqual(got, ['set 4 at 1 of 3 cloud 1', 'set 3 at 2 of 3 pack 0'])
        self.assertEqual(sum('mods/core/' in line for line in self.got), 2)   # its two files, once
        self.assertEqual((self.versions(), self.leftovers()), (dict.fromkeys(self.IDS, '1.0'), []))

    def test_cancel(self):
        self.chain()
        put(self.root / 'other', WORK)
        self.assertEqual(self.set(XCX_TEST_STOP='pack/README.md'), ['set 5 at 2 of 3 pack 15'])
        self.assertEqual((self.versions(), self.leftovers(), tree(self.root / 'other')), ({}, [], WORK))
        self.assertEqual(self.set('start-stop x', XCX_TEST_UNSERVED='cloud/README.md', XCX_TEST_ONE_LIST='1')[1][:5], 'set 5')
        self.assertEqual((self.versions(), self.leftovers()), ({}, []))   # after a failure: the downloads go

    def test_cancel_in_the_last_moment(self):
        self.chain()   # as the question comes up, before the downloads: there is no question
        put(self.root / 'cloud', WORK)
        self.assertEqual(self.set(XCX_TEST_STOP_AT='asking before'), ['set 5 at 1 of 3 cloud 15'])
        self.assertFalse(any(line.startswith('ask ') for line in self.out), self.out)
        self.assertEqual((tree(self.root / 'cloud'), self.leftovers()), (WORK, []))
        shutil.rmtree(self.root / 'cloud')
        # while the list is read again after a download that failed, and that fails too: canceled, not failed
        self.assertEqual(self.set(XCX_TEST_STOP_AT='reading the list again', XCX_TEST_UNSERVED='cloud/README.md',
                                  XCX_TEST_ONE_LIST='1'), ['set 5 at 1 of 3 cloud 15'])
        self.assertEqual((self.versions(), self.leftovers()), ({}, []))

    def test_cancel_while_a_download_is_read_and_unpacked(self):
        big = {'mod.json': b'{"logic": {}}', 'romfs/a.bin': b'x' * 700000, 'romfs/b.bin': b'x'}
        def canceled(**env):
            self.out = self.run_game('start-set shelf', **env)
            return [line for line in self.out if line.startswith('set ') and ' at ' in line]
        self.library(self.with_files(big))
        # as the archive is hashed, as its files are written, and as they are hashed again: not to the end of any of them
        for at in ('read-stop:.install-shelf.zip', 'unpack-stop:a.bin', 'read-stop:a.bin'):
            with self.subTest(at):
                self.assertEqual(canceled(XCX_TEST_BREAK=at), ['set 5 at 0 of 1 shelf 15'])
                self.assertEqual((tree(self.root / 'shelf'), self.leftovers(), self.kept()), ({}, [], []))
                if at[0] == 'r':
                    self.assertIn('reads 1', self.out)
        # as the copy in its place is looked at, which has every file an install put there: no question, and it stays
        self.run_game('install shelf')
        self.library((dict(self.with_files(big)[0], version='3.0'), self.with_files(big)[1]))
        self.assertEqual(canceled(XCX_TEST_BREAK='read-stop:mod.json'), ['set 5 at 0 of 1 shelf 15'])
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers(), self.kept()), (big, [], []))

    def test_what_cannot_be_moved_back_is_told(self):
        self.chain()   # pack can't be placed, then cloud not moved back: cloud is whole and stays, core goes
        got = self.set(XCX_TEST_BREAK='fail:3+')
        self.assertEqual((got[0][:5], self.versions()), ('set 4', {'cloud': '1.0'}))
        self.assertIn('stays 1', self.out)
        self.start()
        self.assertEqual((self.versions(), self.leftovers()), ({'cloud': '1.0'}, []))

    def test_a_question_holds_the_whole_set(self):
        self.chain()
        put(self.root / 'cloud', WORK)
        self.assertEqual(self.set(), ['set 2 at 1 of 3 cloud 0'])
        self.assertEqual((self.got, sorted(p.name for p in self.root.iterdir())), ([], ['cloud']))   # before any download
        self.assertEqual(self.set('start-no x')[1], 'set 4 at 1 of 3 cloud 10')   # MODLIB_WHY_SAME_ID: the folder is another mod's
        self.assertEqual((tree(self.root / 'cloud'), self.leftovers()), (WORK, []))
        self.assertFalse((self.root / 'core').exists())
        self.assertEqual(self.set('start-yes x')[1], 'set 3 at 2 of 3 pack 0')
        self.assertEqual((self.versions(), self.kept(), self.leftovers()), (dict.fromkeys(self.IDS, '1.0'), [WORK], []))

    def test_another_job_ends_a_set_that_waits(self):
        self.chain()
        put(self.root / 'cloud', WORK)
        put(self.root / 'other', WORK)
        self.assertEqual(self.set('start-remove other', 'start-yes x')[1:], ['set 4 at 1 of 3 cloud 0'] * 2)
        self.assertEqual(tree(self.root / 'cloud'), WORK)

    def test_a_refused_rename_undoes_the_ones_before(self):
        old = dict.fromkeys(self.IDS, '1.0')
        for update in (False, True):
            for nth in range(1, 7 if update else 4):
                with self.subTest(update=update, nth=nth):
                    shutil.rmtree(self.root)
                    self.root.mkdir()
                    if update:
                        self.chain()
                        self.set()
                    self.chain('1.1')
                    self.assertEqual(self.set(XCX_TEST_BREAK=f'fail:{nth}')[0][:5], 'set 4')
                    self.assertEqual(self.versions(), old if update else {})
                    self.start()
                    self.assertEqual((self.versions(), self.kept(), self.leftovers()), (old if update else {}, [], []))

    def test_a_set_killed_anywhere(self):
        for update in (False, True):
            def prepare():
                if update:
                    self.chain()
                    self.set()
                self.chain('1.1')
            for n in self.killed_everywhere(prepare, 'start-set ' + ','.join(self.IDS)):
                with self.subTest(update=update, kill=n):
                    now = self.versions()
                    self.assertLessEqual(set(now.values()), {'1.0', '1.1'})
                    if update:
                        self.assertEqual(len(now), 3)
                    for i, need in zip(self.IDS[1:], self.IDS):   # never a mod without what it needs
                        self.assertTrue(i not in now or need in now, now)
                        self.assertFalse(update and now[i] == '1.1' and now[need] == '1.0', now)
                    for i in now:
                        self.assertEqual(len(tree(self.root / i)), 2)
                    self.assertEqual((self.kept(), self.leftovers()), ([], []))

    # ---- mods whose files the caller has (modlib_install_files): no library entry, no download

    def files(self, ids, *more, **env):
        self.out = self.run_game(';'.join((f'start-files {ids}',) + more), **env)
        return [line for line in self.out if line.startswith('set ') and ' at ' in line]

    def test_files_of_the_caller(self):
        self.assertEqual(self.files('core,kit.all'), ['set 3 at 1 of 2 kit.all 0'])
        self.assertEqual([line for line in self.out if line.startswith(('fetched mods/', 'fill'))], ['fill core', 'fill kit.all'])
        self.assertEqual(tree(self.root / 'core')['romfs/file.txt'], b'core')
        self.assertEqual(self.leftovers(), [])

        def ini(mod):
            return dict(line.split(' = ', 1) for line in (self.root / mod / 'library.ini').read_text('utf-8').splitlines())
        self.assertEqual({k: v for k, v in ini('core').items() if k != 'content'},
                         {'name': 'The core', 'author': '', 'version': '3', 'kind': 'romfs', 'source': 'archive'})
        part = ini('kit.all')
        self.assertEqual([part[k] for k in ('group', 'group_name', 'part', 'includes')], ['kit', 'An entry', 'all', 'i' * 399])
        self.assertEqual(len(part['content']), 64)   # the last line of all is whole too
        # the same files again: an update of our own copy, which nobody is asked about
        self.assertEqual(self.files('core,kit.all'), ['set 3 at 1 of 2 kit.all 0'])
        self.assertEqual((self.kept(), self.leftovers()), ([], []))

    def test_files_all_or_none(self):
        for last, state, why in (('bad', 4, 11), ('odd', 4, 11), ('stop', 5, 15)):
            with self.subTest(last=last):
                self.assertEqual(self.files(f'core,{last}'), [f'set {state} at 1 of 2 {last} {why}'])
                self.assertEqual(list(self.root.iterdir()), [])
        self.assertEqual(self.files('core,core'), ['set 0 at 0 of 0  0'])   # no set
        self.assertIn('files started 0', self.out)

    def test_files_ask_first(self):
        put(self.root / 'core', WORK)
        self.assertEqual(self.files('core', 'start-yes x'), ['set 2 at 0 of 1 core 0', 'set 3 at 0 of 1 core 0'])
        self.assertEqual(self.out.count('fill core'), 1)
        self.assertEqual((tree(self.root / 'core')['romfs/file.txt'], self.kept(), self.leftovers()), (b'core', [WORK], []))
        shutil.rmtree(self.root / 'core')
        put(self.root / 'core', WORK)
        self.assertEqual(self.files('core', 'start-no x', 'start-files shelf', 'start-files more')[2:],
                         ['set 3 at 0 of 1 shelf 0', 'set 3 at 0 of 1 more 0'])   # one after the other
        self.assertEqual(tree(self.root / 'core'), WORK)

    def test_files_killed_anywhere(self):
        for n in self.killed_everywhere(lambda: None, 'start-files core,pack'):
            with self.subTest(kill=n):
                here = [i for i in ('core', 'pack') if (self.root / i).exists()]
                self.assertIn(here, ([], ['core'], ['core', 'pack']))
                for i in here:
                    self.assertEqual(tree(self.root / i), {'romfs/file.txt': i.encode()})
                    self.assertIn('\ncontent = ', (self.root / i / 'library.ini').read_text('utf-8'))
                self.assertEqual((self.kept(), self.leftovers()), ([], []))

    def test_no_room(self):
        self.chain()
        self.assertEqual(self.set(XCX_TEST_FREE='10'), ['set 4 at 2 of 3 pack 3'])
        self.assertEqual((self.got, self.versions(), self.leftovers()), ([], {}, []))

    def test_a_download_left_by_a_killed_game(self):
        (self.root / '.install-shelf.zip').write_bytes(b'half')
        self.start()
        self.assertEqual(self.leftovers(), [])

    @unittest.skipUnless(os.name == 'nt', 'a file held open stops a rename on Windows only')
    def test_a_file_held_open(self):
        old, new = hosted('shelf', '1.0'), hosted('shelf', '1.1')
        self.library(old)
        self.assertEqual(self.install('shelf'), '')
        self.library(new)
        out = self.run_game('install shelf', XCX_TEST_HOLD=str(self.root / 'shelf/README.md'))
        self.assertNotIn('not held', out)
        self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me 1.0')
        self.assertEqual((self.kept(), self.leftovers()), ([], []))
        self.assertEqual([line for line in out if line.startswith('last ')], ['last shelf 4 4'])   # MODLIB_DONE_FAILED, MODLIB_WHY_IN_USE
        # the last of a set: the ones before it go back too
        shutil.rmtree(self.root / 'shelf')
        self.chain()
        self.set()
        self.chain('1.1')
        self.assertEqual(self.set(XCX_TEST_HOLD=str(self.root / 'pack/README.md')), ['set 4 at 2 of 3 pack 4'])
        self.assertEqual(self.versions(), dict.fromkeys(self.IDS, '1.0'))


for name in dir(Place):   # inherited ones run in mod_library_keep_test.py
    if name.startswith('test_') and name not in Place.__dict__:
        setattr(Place, name, None)


if __name__ == '__main__':
    unittest.main()
