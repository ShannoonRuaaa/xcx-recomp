"""A mod folder is never lost to an install, an update or a failure half way (runtime/mod_library.c and installer/mods.py):
which version is newer, whose files a folder holds, the question before one is replaced, and a list the library has moved
on from. The game's code runs in tests/mod_library_scan.c; each rule the two share is tested in both with one table.

    python tests/mod_library_keep_test.py
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]

import mods_manager_test as base  # noqa: E402
from installer import mods  # noqa: E402

# (the library's version, the installed copy's, whether the library's is newer)
VERSIONS = [
    ('1.10', '1.9', 1), ('1.9', '1.10', 0), ('2', '1.99.99', 1), ('1.0', '1.0.0', 0), ('1.0.0', '1', 0), ('1.0.1', '1', 1),
    ('v1.2', '1.1', 1), ('V1.2', 'v1.2', 0), (' 1.2 ', '1.2', 0), ('01.02', '1.2', 0), ('1.2', '1.3', 0),
    ('20261222', '20261221', 1), ('2026-12-22', '2026-12-3', 1), ('2026.1.1', '2026-01-01', 0), ('1.0-2', '1.0', 1),
    ('99999999999999999999.1', '99999999999999999999.0', 1), ('99999999999999999998', '99999999999999999999', 0),
    # before a release
    ('1.0', '1.0-beta', 1), ('1.0-beta', '1.0', 0), ('1.0-beta2', '1.0-beta', 1), ('1.0 beta 10', '1.0-beta9', 1),
    ('1.0-rc1', '1.0-beta9', 1), ('1.0-beta', '1.0-alpha', 1), ('1.0a1', '1.0-alpha.1', 0), ('1.0b2', '1.0a9', 1),
    ('1.0-alpha', '1.0-dev', 1), ('1.0-rc', '1.0-preview', 1), ('1.1-beta', '1.0', 1), ('1.0', '1.1-beta', 0),
    # a letter after the number is a revision of it
    ('1.2a', '1.2', 1), ('1.2b', '1.2a', 1), ('1.2', '1.2a', 0), ('1.3', '1.2z', 1), ('1.2B', '1.2b', 0),
    ('1.0+build7', '1.0+build5', 0), ('1.1+x', '1.0', 1),
    # words nobody can order: the numbers decide when they differ
    ('1.0-hotfix', '1.0', 0), ('1.0', '1.0-hotfix', 0), ('1.1-hotfix', '1.0', 1), ('1.0 final', '1.0-final', 0),
    # unreadable: never newer
    ('', '1.0', 0), ('1.0', '', 0), ('', '', 0), ('newest', '1.0', 0), ('2.0', 'old', 0), ('.5', '0.1', 0), ('vv2', '1', 0),
    ('\u0662', '1', 0), ('1' * 40, '1' * 31, 0),   # the 31 bytes a row holds
]
INI = b'id=%s\nname=A mod\nversion=1.0.0\napi=2\nlanguage=lua55-basic-v1\n'
WORK = {'mod.json': b'{"name": "Shelf", "author": "a", "version": "0.9", "logic": {}}', 'notes/todo.txt': b'my work',
        'pictures/cover.jpg': b'not saved anywhere else'}
# what a mod's folder holds, and the lists it is on in: a script by mod.ini is in one, by mod.json in both
FORMS = {'ini': ({'mod.ini': INI % b'shelf', 'main.lua': b'return {}'}, ['enabled']),
         'ini, romfs': ({'mod.ini': INI % b'shelf', 'main.lua': b'return {}', 'romfs/a.bin': b'1'}, ['romfs-enabled']),
         'json': ({'mod.json': b'{"script": "main.lua"}', 'main.lua': b'return {}'}, ['enabled', 'romfs-enabled']),
         'json, romfs': ({'mod.json': b'{"script": "main.lua"}', 'main.lua': b'return {}', 'romfs/a.bin': b'1'}, ['enabled', 'romfs-enabled']),
         'data': ({'mod.json': b'{"logic": {}}'}, ['romfs-enabled']),
         'romfs': ({'romfs/a.bin': b'1'}, ['romfs-enabled'])}


def tree(folder):
    """{path below folder: bytes}, without the library.ini an install writes."""
    folder = Path(folder)
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob('*') if p.is_file() and p.name != 'library.ini'}


def put(folder, files):
    for name, data in files.items():
        p = Path(folder) / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)


def hosted(id_, version, files=None, **more):
    # what the game took in stays in place while it runs
    files = files or {'mod.json': b'{"logic": {}, "applies": "restart", "version": "%s"}' % version.encode(), 'README.md': b'read me ' + version.encode()}
    entry, at = base.ModsTest.hosted(id_, files, kind='romfs', **more)
    return dict(entry, version=version), at


class Both:
    """The routes, for the game (Game) and for Setup (Setup): self.library(entries, files) is what the library has now,
    self.install(id, answer) an install with the player's answer (None: not asked, or asked and left open)."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dest = Path(self.tmp.name) / 'XCX'
        self.root = self.dest / 'mods'
        self.root.mkdir(parents=True)
        self.lib = Path(self.tmp.name) / 'lib'
        self.lib.mkdir()

    def library(self, *entries, name='index-4.json'):
        for _, files in entries:
            put(self.lib, files)
        (self.lib / name).write_text(json.dumps({'format': 4, 'mods': [e for e, _ in entries]}), encoding='utf-8')

    def kept(self):
        """The trees in mods/.previous."""
        at = self.root / '.previous'
        return [tree(p) for p in sorted(at.iterdir())] if at.is_dir() else []

    def leftovers(self):
        got = [p.name for p in self.root.iterdir() if p.name.startswith('.') and p.name not in ('.previous', '.queue', '.versions')]
        for at in ('.queue/ready', '.queue/back', '.queue/journal.txt', '.versions/.out'):   # runtime/mod_journal.h
            p = self.root / at
            got += [at] if p.is_file() else [f'{at}/{q.name}' for q in p.iterdir()] if p.is_dir() else []
        return sorted(got)

    def everywhere(self, files):
        """Whether these files are whole somewhere the next start does not delete."""
        return files in [tree(p) for p in self.root.iterdir() if p.is_dir()] + self.kept()

    # ---- versions

    def test_which_version_is_newer(self):
        got = self.newer([(a, b) for a, b, _ in VERSIONS])
        self.assertEqual([(a, b, g) for (a, b, _), g in zip(VERSIONS, got)], VERSIONS)

    def test_update_is_offered_only_for_a_newer_version(self):
        self.library(hosted('shelf', '1.9'))
        self.assertEqual(self.install('shelf'), '')
        for version, offered in (('1.10', True), ('1.9', False), ('1.8', False), ('', False), ('soon', False)):
            self.library(hosted('shelf', version))
            self.assertEqual(self.updates(), ['shelf'] if offered else [], version)

    def test_a_folder_by_hand_says_its_version_in_mod_json(self):
        put(self.root / 'shelf', WORK)
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(self.updates(), ['shelf'])
        self.library(hosted('shelf', '0.9'))
        self.assertEqual(self.updates(), [])

    def test_an_entry_that_is_not_for_co_op_says_so_in_library_ini(self):
        # its own files don't say it (runtime/mod_catalog_known.h reads the line); any other word of the list writes nothing
        for page, want in (({'coop': 'never'}, True), ({'card': {'coop': 'never'}, 'coop': 'local'}, False), ({}, False),
                           ({'scope': 'all', 'depends': ['a'], 'coop': 'never', 'card': {}}, True)):
            self.library(hosted('shelf', '1.0', about=page))
            shutil.rmtree(self.root / 'shelf', ignore_errors=True)
            self.assertEqual(self.install('shelf'), '')
            ini = (self.root / 'shelf' / 'library.ini').read_text(encoding='utf-8').splitlines()
            self.assertEqual('coop = never' in ini, want, page)
            self.assertTrue(ini[-1].startswith('content = '))
            self.assertEqual(self.install('shelf'), '')   # the line is no change of the player's

    # ---- the question

    def test_a_folder_by_hand_is_replaced_only_on_a_yes_and_kept(self):
        put(self.root / 'shelf', WORK)
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(self.install('shelf'), 'hand')
        self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), (WORK, [], []))
        self.assertEqual(self.install('shelf', False), 'hand')
        self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), (WORK, [], []))
        self.assertEqual(self.install('shelf', True), 'hand')
        self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me 1.0')
        self.assertEqual((self.kept(), self.leftovers()), ([WORK], []))
        # the new copy is the library's: the next update asks nothing and keeps nothing more
        self.library(hosted('shelf', '1.1'))
        self.assertEqual(self.install('shelf'), '')
        self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me 1.1')
        self.assertEqual((self.kept(), self.leftovers()), ([WORK], []))

    def test_a_copy_changed_after_its_install_is_asked_about(self):
        change = {'an edit': lambda f: (f / 'README.md').write_bytes(b'read me 9.9'),
                  'a file more': lambda f: put(f, {'pictures/new.png': b'mine'}),
                  'a file less': lambda f: (f / 'README.md').unlink(),
                  'a name': lambda f: (f / 'README.md').rename(f / 'README2.md')}
        for what, edit in change.items():
            with self.subTest(what):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.library(hosted('shelf', '1.0'))
                self.assertEqual(self.install('shelf'), '')
                edit(self.root / 'shelf')
                mine = tree(self.root / 'shelf')
                self.library(hosted('shelf', '1.1'))
                self.assertEqual(self.install('shelf'), 'changed')
                self.assertEqual(tree(self.root / 'shelf'), mine)
                self.assertEqual(self.install('shelf', True), 'changed')
                self.assertEqual(self.kept(), [mine])

    def test_files_the_desktop_leaves_are_no_change(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        put(self.root / 'shelf', {'Thumbs.db': b'x', 'pictures/.DS_Store': b'x', 'desktop.ini': b'x'})
        self.library(hosted('shelf', '1.1'))
        self.assertEqual(self.install('shelf'), '')
        self.assertEqual(self.kept(), [])

    def test_a_copy_from_an_older_build_is_asked_about_once(self):
        # installed by a manager that kept no record of the files: nobody can tell whether they were changed
        put(self.root / 'shelf', dict(WORK, **{'library.ini': b'name = Shelf\nauthor = a\nversion = 0.9\nkind = romfs\nsource = library\n'}))
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(self.install('shelf'), 'unknown')
        self.assertEqual(self.install('shelf', True), 'unknown')
        self.assertEqual(self.kept(), [WORK])
        self.library(hosted('shelf', '1.1'))
        self.assertEqual(self.install('shelf'), '')

    def test_another_mod_with_the_same_id(self):
        old = b'name = %s\nauthor = %s\nversion = 1.0\nkind = romfs\nsource = %s\n'
        cases = [   # the folder's library.ini, the entry's more, the question
            (old % (b'Rock Garden', b'bob', b'folder'), {}, 'other'),
            (old % (b'Shelf', b'bob', b'folder'), {}, 'other'),            # another author
            (old % (b'SHELF!', b'A', b'folder'), {}, 'hand'),              # the same but for case and punctuation
            (old % (b'shelf', b'', b'folder'), {}, 'hand'),                # only the id: no name to compare
            (old % (b'Rock Garden', b'a', b'library'), {}, 'unknown'),     # the library's own id: a new name of one mod
            (old % (b'Rock Garden', b'a', b'https://example.invalid/1'), {'homepage': 'https://example.invalid/1'}, 'unknown'),
            (old % (b'Shelf', b'a', b'https://example.invalid/1'), {'homepage': 'https://example.invalid/2'}, 'unknown'),   # moved
            (old % (b'Shelf', b'', b'https://example.invalid/1'), {'homepage': 'https://example.invalid/2'}, 'other'),   # two listings
            # an archive the player added is another mod than the library's, also under the same name and author
            (old % (b'Shelf', b'a', b'zip'), {}, 'other'), (old % (b'Shelf', b'a', b'rar'), {}, 'other'),
            (old % (b'Shelf', b'a', b'archive'), {'homepage': 'https://example.invalid/1'}, 'other'),
        ]
        for ini, more, asks in cases:
            with self.subTest(ini):
                shutil.rmtree(self.root)
                put(self.root / 'shelf', {'mod.json': b'{"logic": {}}', 'library.ini': ini})
                self.library(hosted('shelf', '2.0', **more))
                self.assertEqual(self.install('shelf'), asks)
                self.assertEqual((self.root / 'shelf' / 'library.ini').read_bytes(), ini)
        shutil.rmtree(self.root)
        put(self.root / 'shelf', {'mod.json': b'{"logic": {}, "name": "Rock Garden", "card": {"author": "bob"}}'})
        self.library(hosted('shelf', '2.0'))
        self.assertEqual(self.install('shelf'), 'other')   # said by its mod.json
        self.assertIn('Rock Garden', self.said)
        self.assertIn('bob', self.said)

    def test_another_mod_is_kept_even_when_nobody_changed_it(self):
        self.library(hosted('shelf', '1.0', homepage='https://example.invalid/1'))
        self.install('shelf')
        mine = tree(self.root / 'shelf')
        new = hosted('shelf', '2.0', homepage='https://example.invalid/2')
        new[0]['name'] = 'Rock Garden'
        self.library(new)
        self.assertEqual(self.install('shelf'), 'other')
        self.assertEqual(self.install('shelf', True), 'other')
        self.assertEqual(self.kept(), [mine])

    def test_a_linked_working_copy(self):
        work = Path(self.tmp.name) / 'work'
        put(work, WORK)
        try:
            if os.name == 'nt':
                subprocess.run(['cmd', '/c', 'mklink', '/J', str(self.root / 'shelf'), str(work)], check=True, capture_output=True)
            else:
                (self.root / 'shelf').symlink_to(work, target_is_directory=True)
        except (OSError, subprocess.CalledProcessError):
            self.skipTest('no links here')
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(self.install('shelf'), 'hand')
        self.assertEqual(self.install('shelf', True), 'hand')
        self.assertEqual(tree(work), WORK)
        self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me 1.0')

    # ---- failures half way

    def test_a_bad_download_leaves_the_copy(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        before = tree(self.root / 'shelf')
        self.library(hosted('shelf', '1.1'))
        put(self.lib, {'mods/shelf/README.md': b'read me x.x'})
        self.assertEqual(self.install('shelf'), 'failed')
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (before, []))

    def test_the_managers_own_file_is_no_change(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        ini = self.root / 'shelf' / 'library.ini'
        ini.write_bytes(b'description = d\r\n' + ini.read_bytes() + b'later = 1\n')
        self.library(hosted('shelf', '1.1'))
        self.assertEqual(self.install('shelf'), '')

    def test_one_checksum_for_a_folder_in_both(self):
        # what Setup's record says of a folder with names that sort differently by case, by letter and by folder
        mine = {'Zeta.txt': b'1', 'alpha.txt': b'2', 'Alpha2.txt': b'3', '\u00c9t\u00e9.txt': b'4', 'a-b.png': b'5', 'a/b.png': b'6',
                'a/B2.png': b'7', 'a.png': b'', 'in/library.ini': b'the mod\'s own', 'mod.json': b'{}'}
        put(self.root / 'shelf', mine)
        digest = mods.copy_digest(self.root / 'shelf')
        whole = hashlib.sha256(b''.join(n.encode() + b'\0' + hashlib.sha256(mine[n]).hexdigest().encode() + b'\n'
                                        for n in sorted(mine, key=str.encode))).hexdigest()
        self.assertEqual(digest, whole)
        put(self.root / 'shelf', {'library.ini': b'name = Shelf\nauthor = a\nversion = 0.9\nkind = romfs\nsource = library\ncontent = '
                                                 + digest.encode() + b'\n'})
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(self.install('shelf'), '')

    def test_an_update_that_stopped_halfway(self):
        old = {'README.md': b'the old version', 'mod.json': b'{}'}
        half = {'README.md': b'the old version'}
        ini = b'name = Shelf\nauthor = a\nversion = 0.9\nkind = romfs\nsource = library\n'
        on = self.root / 'romfs-enabled.txt'

        def left(*folders, enabled=True, there=False):
            shutil.rmtree(self.root)
            for name, files in folders:
                put(self.root / name, dict(files, **{'library.ini': ini}))
            if there:
                put(self.root / 'shelf', {'mod.json': b'{"version": "1.0"}'})
            on.write_text('shelf\n' if enabled else '', encoding='utf-8')
            self.start()
            self.assertEqual((self.leftovers(), on.read_text().split()), ([], ['shelf'] if enabled else []))
            kept = self.root / '.previous'
            return tree(self.root / 'shelf'), sorted(p.name.split('~')[0] + '~' * ('~' in p.name) for p in kept.iterdir()) if kept.is_dir() else []
        # after the first rename: the old version is back, on or off as it was; the newest one of two
        for enabled in (True, False):
            self.assertEqual(left(('.was-shelf-1700000000001', old), enabled=enabled), (old, []))
        self.assertEqual(left(('.was-shelf-1700000000001', half), ('.keep-shelf-1700000000002', old)), (old, ['shelf']))
        # after the second: the new version stays, and what was somebody's is kept
        new = {'mod.json': b'{"version": "1.0"}'}
        self.assertEqual(left(('.keep-shelf-1700000000001', old), there=True), (new, ['shelf']))
        # a removal: gone stays gone, whatever is left of it
        self.assertEqual(left(('.gone-shelf-1700000000001', half), enabled=False), ({}, []))
        # an older build's name for both: a removal takes the mod off the lists first
        self.assertEqual(left(('.old-shelf-1700000000001', old)), (old, []))
        self.assertEqual(left(('.old-shelf-1700000000001', half), enabled=False), ({}, ['shelf~']))
        self.assertEqual(left(('.old-shelf-1700000000001', half), there=True), (new, ['shelf~']))

    def test_an_older_managers_folder_whose_name_ends_in_digits(self):
        # .old-<id>-<ms> of an older game or .old-<id> of an older Setup, whose id may end in digits: only what somebody has a
        # record of goes back, and nothing is deleted
        a, b = 'tweaks', 'tweaks-20240518'
        cases = [   # on in enabled.txt, on in romfs-enabled.txt, in library.json, there already; the id it gets (None: kept)
            ([], [b], [], [], b), ([b], [], [], [], b), ([], [], [b], [], b),
            ([], [b], [], [a], b), ([], [a, b], [], [a], b), ([], [a, b], [], [], b),
            ([], [a], [], [], a), ([a], [], [], [], a), ([], [a, b], [], [b], a), ([], [a], [b], [b], a),
            ([], [], [a], [], None),   # the older game's, of a mod that was off: a removal's or an update's
            ([], [], [], [], None), ([], [], [], [a], None), ([], [a], [], [a], None), ([], [b], [], [b], None),
            ([], [a, b], [a, b], [a, b], None),
        ]
        there = {'mod.json': b'{"version": "2"}'}
        for lua, on, record, have, goes in cases:
            with self.subTest(lua=lua, on=on, record=record, have=have):
                shutil.rmtree(self.root)
                put(self.root / f'.old-{b}', WORK)
                for mid in have:
                    put(self.root / mid, there)
                for name, ids in (('enabled.txt', lua), ('romfs-enabled.txt', on)):
                    (self.root / name).write_text(''.join(i + '\n' for i in ids), encoding='utf-8')
                (self.root / 'library.json').write_text(json.dumps({i: {'kind': 'romfs'} for i in record}), encoding='utf-8')
                self.start()
                self.assertEqual(self.leftovers(), [])
                self.assertEqual({i: tree(self.root / i) for i in (a, b) if (self.root / i).is_dir()},
                                 {**dict.fromkeys(have, there), **({goes: WORK} if goes else {})})
                self.assertEqual(self.kept(), [] if goes else [WORK])
        put(self.root / '.old-mod-romfs-2', WORK)   # a short number, as a second romfs.zip has
        (self.root / 'library.json').write_text('{"mod-romfs-2": {"kind": "romfs"}}', encoding='utf-8')
        self.start()
        self.assertEqual(tree(self.root / 'mod-romfs-2'), WORK)

    def test_an_older_managers_folder_that_is_kept(self):
        # under the id without the digits. Without digits it is an update of XCX Setup's: of a mod that is off it may be what a
        # removal left, half deleted
        for name, there, on, kept in (('.old-tweaks-20240518', [], '', ['tweaks~']), ('.old-tweaks-2', ['tweaks'], '', ['tweaks~']),
                                      ('.old-tweaks', [], 'tweaks\n', []), ('.old-tweaks', [], '', ['tweaks~']),
                                      ('.old-tweaks', ['tweaks'], 'tweaks\n', [])):
            with self.subTest(name, there=there, on=on):
                shutil.rmtree(self.root)
                put(self.root / name, WORK)
                for mod in there:
                    put(self.root / mod, {'mod.json': b'{}'})
                (self.root / 'romfs-enabled.txt').write_text(on, encoding='utf-8')
                self.start()
                self.assertEqual(self.leftovers(), [])
                self.assertEqual([p.name.split('~')[0] + '~' for p in self.root.glob('.previous/*')], kept)
                self.assertEqual(tree(self.root / 'tweaks'), {'mod.json': b'{}'} if there else {} if kept else WORK)

    def test_an_older_managers_folder_beside_one_whose_name_ends_in_digits(self):
        # .old-<id> is that id's copy: .old-<id>-<digits>, maybe what a removal of another mod left, doesn't go in its place
        half, there = {'README.md': b'half of another mod'}, {'mod.json': b'{"version": "2"}'}
        for on, have, back, kept in (   # on, there already; what goes back, what is kept
                (['tweaks'], ['tweaks-2'], {'tweaks': WORK}, [half]), (['tweaks'], [], {'tweaks': WORK}, [half]),
                (['tweaks', 'tweaks-2'], ['tweaks-2'], {'tweaks': WORK}, [half]),
                (['tweaks', 'tweaks-2'], [], {'tweaks': WORK, 'tweaks-2': half}, []),
                (['tweaks-2'], [], {'tweaks-2': half}, [WORK]), ([], ['tweaks-2'], {}, [WORK, half])):
            with self.subTest(on=on, have=have):
                shutil.rmtree(self.root)
                put(self.root / '.old-tweaks', WORK)
                put(self.root / '.old-tweaks-2', half)
                for mid in have:
                    put(self.root / mid, there)
                (self.root / 'romfs-enabled.txt').write_text(''.join(i + '\n' for i in on), encoding='utf-8')
                self.start()
                self.assertEqual(self.leftovers(), [])
                self.assertEqual({i: tree(self.root / i) for i in ('tweaks', 'tweaks-2') if (self.root / i).is_dir()},
                                 {**dict.fromkeys(have, there), **back})
                self.assertEqual(sorted(self.kept(), key=str), sorted(kept, key=str))

    def test_an_older_setups_copy_is_never_deleted(self):
        for on, gone, back in ((True, False, True), (True, True, True), (False, False, False), (False, True, False)):
            with self.subTest(on=on, gone=gone):
                shutil.rmtree(self.root)
                put(self.root / '.old-shelf', WORK)
                if gone:
                    put(self.root / '.gone-shelf-1700000000001', {'mod.json': b'{}'})
                (self.root / 'romfs-enabled.txt').write_text('shelf\n' if on else '')
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), (WORK, [], []) if back else ({}, [WORK], []))

    def test_a_kept_folder_is_never_replaced(self):
        for i, mine in enumerate((WORK, {'mod.json': b'{}', 'a.txt': b'2'}, {'mod.json': b'{}', 'a.txt': b'3'})):
            shutil.rmtree(self.root / 'shelf', ignore_errors=True)
            put(self.root / 'shelf', mine)
            self.library(hosted('shelf', f'1.{i}'))
            self.assertEqual(self.install('shelf', True), 'hand')
            self.start()
        self.assertEqual(tree(self.root / '.previous' / 'shelf'), WORK)   # the first has the plain name
        self.assertEqual(len(self.kept()), 3)
        self.library(hosted('shelf', '2.0'))
        self.assertEqual(self.install('shelf'), '')   # an update of the library's copy leaves them all
        self.assertEqual((len(self.kept()), tree(self.root / '.previous' / 'shelf')), (3, WORK))

    def test_a_removed_mod_stays_gone(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        self.remove('shelf')
        self.start()
        self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), ({}, [], []))

    def test_every_rename_that_fails_or_never_returns(self):
        for hand in (False, True):
            for how in ('fail', 'crash'):
                for nth in range(1, 5):
                    with self.subTest(hand=hand, how=how, nth=nth):
                        shutil.rmtree(self.root)
                        self.root.mkdir()
                        self.library(hosted('shelf', '1.0'))
                        put(self.root / 'shelf', WORK) if hand else self.install('shelf')
                        mine = tree(self.root / 'shelf')
                        self.library(hosted('shelf', '1.1'))
                        self.install('shelf', True, broken=(how, nth))
                        self.start()   # the next start tidies up
                        now = tree(self.root / 'shelf')
                        self.assertTrue(now == mine or now.get('README.md') == b'read me 1.1', now)
                        if hand:
                            self.assertTrue(self.everywhere(mine), (now, self.kept(), self.leftovers()))
                        self.assertEqual(self.leftovers(), [])

    def test_a_full_disk_leaves_the_copy(self):
        put(self.root / 'shelf', WORK)
        self.library(hosted('shelf', '1.0'))
        for name in ('library.ini', 'README.md'):
            self.assertEqual(self.install('shelf', True, broken=('full', name)), 'failed')
            self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), (WORK, [], []))

    # ---- a list the library has moved on from

    def test_a_stale_list_is_read_again_once(self):
        old = hosted('shelf', '1.0')
        self.library(old, name='index-4.old.json')
        self.library(hosted('shelf', '1.1'))   # and its files
        self.assertEqual(self.install('shelf', stale=True), '')
        self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me 1.1')
        self.assertIn('version = 1.1\n', (self.root / 'shelf' / 'library.ini').read_text())
        self.assertEqual(self.fetched, 2)

    def test_a_wrong_file_on_the_fresh_list_is_refused(self):
        self.library(hosted('shelf', '1.0'), name='index-4.old.json')
        self.library(hosted('shelf', '1.1'))
        put(self.lib, {'mods/shelf/README.md': b'evil me 1.1'})
        self.assertEqual(self.install('shelf', stale=True), 'failed')
        self.assertFalse((self.root / 'shelf').exists())
        self.assertEqual((self.fetched, self.leftovers()), (2, []))

    def test_a_mod_gone_from_the_fresh_list(self):
        self.library(hosted('shelf', '1.0'), name='index-4.old.json')
        shutil.rmtree(self.lib / 'mods')
        self.library()
        self.assertEqual(self.install('shelf', stale=True), 'failed')
        self.assertEqual((self.fetched, self.leftovers()), (2, []))


@unittest.skipUnless(base.clang(), 'clang is not installed')
class Game(Both, unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.build.cleanup)
        cls.tmp = cls.build
        cls.exe = base.ModsTest.scan_exe(cls)

    def run_game(self, script=' ', stale=False, **env):
        env = dict({k: v for k, v in os.environ.items() if not k.startswith('XCX_')}, XCX_MOD_DIR=str(self.root),
                   XCX_TEST_SERVE=str(self.lib), XCX_MODLIB_SCRIPT=script, **env)
        if stale:
            env['XCX_TEST_STALE'] = '1'
        r = subprocess.run([str(self.exe)], env=env, capture_output=True, text=True, encoding='utf-8')
        self.assertIn(r.returncode, (0, 77), r.stdout + r.stderr)   # 77: the crash asked for
        return r.stdout.splitlines()

    def newer(self, pairs):
        text = ''.join(f'{a}\t{b}\n' for a, b in pairs)
        f = Path(self.tmp.name) / 'versions.txt'
        f.write_bytes(text.encode('utf-8'))
        return [int(line[6:]) for line in self.run_game(XCX_TEST_VERSIONS=str(f)) if line.startswith('newer ')]

    def updates(self):
        return [line.split()[1] for line in self.run_game() if line.startswith('update ')]

    def start(self):
        self.run_game(XCX_TEST_CLEANUP='1')

    def remove(self, mid):
        self.run_game(f'remove {mid}')

    def install(self, mid, answer=None, broken=None, stale=False):
        steps = f'install {mid}' + ('' if answer is None else f';replace {mid}' if answer else f';cancel {mid}')
        env = {'XCX_TEST_BREAK': '%s:%s' % broken} if broken else {}
        out = self.run_game(steps, stale, **env)
        self.fetched = sum(line == 'fetched index-4.json' for line in out)
        asks = [line for line in out if line.startswith('ask ')]
        self.said = '\n'.join(asks)
        messages = [line for line in out if line.startswith('message ')]
        if messages and messages[-1].startswith('message 1'):
            return 'failed'
        return asks[0].split()[1] if asks else ''

    def lists(self):
        """{list: its ids} of the lists that have any."""
        got = {name: (self.root / f'{name}.txt') for name in ('enabled', 'romfs-enabled', 'catalog')}
        got = {name: p.read_text(encoding='utf-8').split() for name, p in got.items() if p.is_file()}
        return {name: ids for name, ids in got.items() if ids}

    def test_the_safe_start_hears_of_a_change_first(self):
        # before the files of data mods are read again: what comes in may end the game (runtime/mod_safestart.h). The number
        # is how often they were read before it heard of the change
        def last(steps):
            return [line for line in self.run_game(steps, XCX_TEST_SWITCHES='1') if line.startswith('heard')][-1]
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(last('install shelf'), 'heard 0')
        self.assertTrue(last('switch-on shelf'))
        self.library(hosted('shelf', '1.1'))
        self.assertEqual(last('switch-off shelf;switch-on shelf;install shelf'), 'heard 0')
        self.assertEqual(last('switch-on shelf;remove shelf'), 'heard 0')
        self.assertFalse((self.root / 'shelf').exists())

    def test_a_file_held_for_a_moment(self):
        # a virus scanner reads what was just written: the install waits for it
        for name in ('README.md', 'library.ini'):
            for version in ('1.0', '1.1', '1.2'):
                with self.subTest(name, version=version):
                    self.library(hosted('shelf', version))
                    self.assertEqual(self.install('shelf', broken=('scan', name)), '')
                    self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me ' + version.encode())
                    self.assertEqual((self.kept(), self.leftovers()), ([], []))
            shutil.rmtree(self.root / 'shelf')

    def test_a_removed_mod_stays_gone_with_an_older_copy_there(self):
        # the old copy could not be moved after the update, nor when the mod was removed
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        self.library(hosted('shelf', '1.1'))
        for steps in (['install shelf;remove shelf'], ['install shelf', 'remove shelf']):
            with self.subTest(steps):
                for s in steps:
                    self.run_game(s, XCX_TEST_BREAK='stuck:.was-')
                self.assertEqual([p.split('-')[0] for p in self.leftovers()], ['.gone', '.was'])
                self.run_game(XCX_TEST_PUT_BACK='1')
                self.run_game(XCX_TEST_CLEANUP='1', XCX_TEST_BREAK='stuck:.was-')
                self.assertEqual(tree(self.root / 'shelf'), {})
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), ({}, [], []))
                self.install('shelf')

    def test_a_removed_mod_stays_gone_with_an_older_versions_copy_there(self):
        put(self.root / 'tweaks-20240518', {'mod.json': b'{}'})
        put(self.root / '.old-tweaks-20240518', {'mod.json': b'{}'})
        (self.root / 'library.json').write_text(json.dumps({'tweaks-20240518': {'kind': 'romfs'}}))
        self.run_game('remove tweaks-20240518', XCX_TEST_BREAK='stuck:.old-')
        self.start()
        self.assertEqual((tree(self.root / 'tweaks-20240518'), len(self.kept()), self.leftovers()), ({}, 1, []))

    def test_a_copy_older_than_the_removal_does_not_come_back(self):
        cases = [([('was', 1)], {}, 1), ([('keep', 1)], {}, 1), ([('was', 2)], {}, 1),
                 ([('was', 3)], WORK, 0), ([('was', 1), ('keep', 3)], WORK, 1)]   # installed again since, and that update was cut off
        for aside, holds, kept in cases:
            with self.subTest(aside=aside):
                shutil.rmtree(self.root)
                for kind, at in aside:
                    put(self.root / f'.{kind}-shelf-170000000000{at}', WORK)
                put(self.root / '.gone-shelf-1700000000002', {'mod.json': b'{}'})
                put(self.root / '.gone-other-1700000000009', {'mod.json': b'{}'})   # another mod's says nothing
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), len(self.kept()), self.leftovers()), (holds, kept, []))

    def test_a_removal_that_is_refused_changes_nothing(self):
        put(self.root / 'shelf', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b''})
        was = {'enabled.txt': b'# mine\nshelf\nlast\n', 'romfs-enabled.txt': b'first\r\nshelf\r\nlast\r\n', 'catalog.txt': b'shelf\n'}
        put(self.root, was)
        self.assertIn('last shelf 4 4', self.run_game('remove shelf', XCX_TEST_BREAK='busy:shelf'))
        self.assertEqual({n: (self.root / n).read_bytes() for n in was}, was)
        self.remove('shelf')
        self.assertEqual(self.lists(), {'enabled': ['#', 'mine', 'last'], 'romfs-enabled': ['first', 'last']})

    def test_a_removal_with_a_list_that_cannot_be_written(self):
        put(self.root / 'shelf', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b''})
        lists = {'enabled.txt': b'shelf\nlast\n', 'romfs-enabled.txt': b'first\nshelf\nlast\n', 'catalog.txt': b'shelf\n'}
        for name in lists:
            with self.subTest(name):
                put(self.root, lists)
                self.assertIn('last shelf 4 12', self.run_game('remove shelf', XCX_TEST_BREAK='full:' + name))
                self.assertEqual({n: (self.root / n).read_bytes() for n in lists}, lists)
                self.assertEqual(len(tree(self.root / 'shelf')), 2)
        for name in ('enabled.txt', 'romfs-enabled.txt'):   # refused, and the list is held when it is put back
            with self.subTest(again=name):
                put(self.root, lists)
                self.assertIn('last shelf 4 12', self.run_game('remove shelf', XCX_TEST_BREAK='again:' + name))
                self.assertEqual({n: (self.root / n).read_bytes() for n in lists}, lists)
        self.run_game('remove shelf', XCX_TEST_BREAK='late:enabled.txt')
        self.assertEqual((self.lists(), tree(self.root / 'shelf')), ({'enabled': ['last'], 'romfs-enabled': ['first', 'last']}, {}))

    def test_a_folder_an_update_could_not_delete_is_no_removal(self):
        # the game holds a file of the first version, so what is left of it stays; the next update stops between its renames
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        self.library(hosted('shelf', '1.1'))
        self.install('shelf')   # 1.0 is the version before now, which the next update deletes
        self.library(hosted('shelf', '1.2'))
        self.run_game('install shelf', XCX_TEST_BREAK='kept:README.md')
        self.assertEqual([p.split('-')[0] for p in self.leftovers()], ['.del'])
        mine = tree(self.root / 'shelf')
        (self.root / 'shelf').rename(self.root / '.was-shelf-1700000000001')
        self.start()
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers(), self.kept()), (mine, [], []))

    def test_the_start_of_the_game_puts_the_plain_copy_back(self):
        # before the mods are read, when the other one still waits for the library
        put(self.root / '.old-tweaks', WORK)
        put(self.root / '.old-tweaks-2', {'README.md': b'half'})
        put(self.root / 'tweaks-2', {'mod.json': b'{}'})
        (self.root / 'romfs-enabled.txt').write_text('tweaks\n')
        self.run_game(XCX_TEST_PUT_BACK='1')
        self.assertEqual((tree(self.root / 'tweaks'), self.leftovers()), (WORK, ['.old-tweaks-2']))

    def test_a_copy_that_waits_stays_on(self):
        # an update's old copy that can't go back yet, and an install of the same mod that fails: at its own rename, and at another's
        for script, held in (('install shelf', '.was-,.install-shelf'), ('start-set shelf,box', '.was-,.install-box')):
            with self.subTest(script):
                shutil.rmtree(self.root)
                put(self.root / '.was-shelf-1700000000001', WORK)
                (self.root / 'romfs-enabled.txt').write_text('shelf\n')
                self.library(hosted('shelf', '1.0'), hosted('box', '1.0'))
                self.run_game(script, XCX_TEST_BREAK='stuck:' + held)
                self.assertFalse((self.root / 'shelf').exists())
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), self.lists()), (WORK, {'romfs-enabled': ['shelf']}))

    def test_a_set_that_fails_while_setup_reads_the_folder(self):
        # shelf is updated, and Setup's listing takes that for done and deletes the old copy; then box is refused. Undone, shelf
        # would be gone
        self.library(hosted('shelf', '1.0'), hosted('box', '1.0'))
        self.install('shelf')
        self.run_game('on shelf')
        self.library(hosted('shelf', '1.1'), hosted('box', '1.0'))
        self.run_game('start-set shelf,box', XCX_TEST_BREAK='stuck:.install-box', XCX_TEST_LISTED='.was-')
        self.assertEqual(tree(self.root / 'shelf').get('README.md'), b'read me 1.1')
        self.assertFalse((self.root / 'box').exists())
        self.start()
        self.assertEqual((self.leftovers(), self.kept(), self.lists()), ([], [], {'romfs-enabled': ['shelf']}))
        # nobody read it: undone
        self.library(hosted('shelf', '1.2'), hosted('box', '1.0'))
        self.run_game('start-set shelf,box', XCX_TEST_BREAK='stuck:.install-box')
        self.assertEqual(tree(self.root / 'shelf').get('README.md'), b'read me 1.1')

    def test_a_copy_that_may_be_another_mods_holds_none_back(self):
        # .old-tweaks-2 is of tweaks-2 for sure, also with digits at its end; the other may be of tweaks-2-1700000000001
        other = '.old-tweaks-2-1700000000001'
        put(self.root / '.old-tweaks-2', WORK)
        put(self.root / other, {'README.md': b'half'})
        (self.root / 'romfs-enabled.txt').write_text('tweaks-2\n')
        self.run_game(XCX_TEST_CLEANUP='1', XCX_TEST_BREAK='stuck:' + other)
        self.assertEqual((tree(self.root / 'tweaks-2'), self.leftovers()), (WORK, [other]))

    def test_what_setup_is_filling_stays(self):
        put(self.root / '.setup-install-ab12', WORK)
        self.start()
        self.assertEqual(self.leftovers(), ['.setup-install-ab12'])

    def test_a_removal_settles_an_older_managers_copies(self):
        half = {'README.md': b'half of the old version'}
        for mid, old, others in (('tweaks', '.old-tweaks', []), ('tweaks', '.old-tweaks-20240518', []), ('tweaks', '.old-tweaks-2', []),
                                 ('tweaks-20240518', '.old-tweaks-20240518', []), ('tweaks-2', '.old-tweaks-2', []),
                                 ('tweaks-2', '.old-tweaks-2', ['tweaks'])):
            with self.subTest(mid, old=old, others=others):
                shutil.rmtree(self.root)
                for mod in [mid, *others]:
                    put(self.root / mod, WORK)
                (self.root / 'romfs-enabled.txt').write_text(mid + '\n')
                (self.root / 'library.json').write_text(json.dumps({mid: {'kind': 'romfs'}}))
                put(self.root / old, half)
                self.run_game('remove ' + mid)
                self.assertEqual((self.leftovers(), self.kept()), ([], [half]))
                self.assertEqual(sorted(p.name for p in self.root.iterdir() if p.is_dir() and p.name[0] != '.'), others)
        # another mod's by its whole name, which is on: its update stopped halfway
        shutil.rmtree(self.root)
        put(self.root / 'tweaks', {'mod.json': b'{}'})
        put(self.root / '.old-tweaks-20240518', WORK)
        (self.root / 'romfs-enabled.txt').write_text('tweaks\ntweaks-20240518\n')
        self.run_game('remove tweaks')
        self.assertEqual((tree(self.root / 'tweaks-20240518'), tree(self.root / 'tweaks'), self.kept()), (WORK, {}, []))
        self.assertEqual(self.lists(), {'romfs-enabled': ['tweaks-20240518']})

    def test_a_download_left_behind_beside_a_held_copy(self):
        # what is left of an install says the mod is off only when no copy of it is there
        put(self.root / '.old-shelf-123456', WORK)
        put(self.root / '.install-shelf', {'mod.json': b'{}'})
        (self.root / 'romfs-enabled.txt').write_text('shelf\n')
        self.run_game(XCX_TEST_CLEANUP='1', XCX_TEST_BREAK='stuck:.old-')
        self.assertEqual(self.lists(), {'romfs-enabled': ['shelf']})
        self.start()
        self.assertEqual((tree(self.root / 'shelf'), self.lists()), (WORK, {'romfs-enabled': ['shelf']}))

    def test_the_newest_copy_is_waited_for(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        shutil.move(self.root / 'shelf', self.root / '.was-shelf-1700000000001')
        self.library(hosted('shelf', '1.1'))
        self.install('shelf')
        newest = tree(self.root / 'shelf')
        shutil.move(self.root / 'shelf', self.root / '.was-shelf-1700000000002')
        for when in ('XCX_TEST_PUT_BACK', 'XCX_TEST_CLEANUP'):
            self.run_game(XCX_TEST_BREAK='stuck:.was-shelf-1700000000002', **{when: '1'})
            self.assertEqual((tree(self.root / 'shelf'), len(self.leftovers())), ({}, 2))
        self.start()
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (newest, []))

    def test_more_entries_than_the_list_holds(self):
        entries = [hosted(f'm{i}', '1.0') for i in range(3)]
        entry = entries[0][0]
        (self.lib / 'index-4.json').write_text(json.dumps({'format': 4, 'mods': [dict(entry, id=f'm{i}', path=f'mods/m{i}') for i in range(515)]}))
        out = self.run_game('off none', XCX_TEST_LOG='1')
        self.assertIn('not listed 3', out)
        self.assertTrue(any('3 mods of the library are not listed' in line for line in out), [line for line in out if line.startswith('log')])

    def test_the_second_player_on_this_pc_leaves_the_folder_alone(self):
        for name in ('.install-shelf', '.was-desk-1700000000001'):
            put(self.root / name, WORK)
        for when in ('XCX_TEST_PUT_BACK', 'XCX_TEST_CLEANUP'):
            self.run_game(XCX_COUCH_DIR='player2', **{when: '1'})
            self.assertEqual(self.leftovers(), ['.install-shelf', '.was-desk-1700000000001'])

    def test_an_id_of_ours_is_refused(self):
        # whosever folder is there: the next start would put ours in its place
        self.library(hosted('target-lines', '9.0'), hosted('shelf', '1.0'))
        for there in (False, True):
            if there:
                put(self.root / 'target-lines', WORK)
            for steps in ('install target-lines', 'start-set shelf,target-lines'):
                with self.subTest(steps, there=there):
                    self.assertIn('last target-lines 4 14', self.run_game(steps))
                    self.assertEqual(tree(self.root / 'target-lines'), WORK if there else {})
                    self.assertFalse((self.root / 'shelf').exists())

    def test_one_part_removed(self):
        for part in ('one', 'two', 'three'):
            put(self.root / f'set.{part}', {'romfs/x.bin': part.encode(), 'library.ini': f'id=set.{part}\nname={part}\nversion=1\nkind=romfs\ngroup=set\n'.encode()})
        names = self.root / 'romfs-enabled.txt'
        names.write_text('set.three\nset.two\nset.one\n')
        self.remove('set.two')
        self.start()
        self.assertEqual(names.read_text().split(), ['set.three', 'set.one'])   # the others: on, in their order
        self.assertEqual([tree(self.root / f'set.{p}') for p in ('one', 'two', 'three')], [{'romfs/x.bin': b'one'}, {}, {'romfs/x.bin': b'three'}])

    def test_a_mod_that_is_not_for_co_op(self):
        # the word `never` for co-op, on the page the list holds and in the mod's own files: listed and installed as any other
        page = {'tagline': 'Alone', 'coop': 'never'}
        self.library(hosted('shelf', '1.0', {'mod.json': b'{"logic": {}, "coop": "never"}'}, about=page), hosted('desk', '1.0'))
        out = self.run_game('install shelf;install desk')
        self.assertIn('index 1 ', out)
        self.assertEqual([line for line in out if line.startswith('page ')], ['page shelf ' + json.dumps(page)])
        self.assertIn('after shelf romfs 1 0', out)
        self.assertIn('after desk romfs 1 0', out)

    def test_what_the_menu_is_told(self):
        # (id, outcome, reason), runtime/mod_library.h: 5 asked, 4 failed, 9 kept yours, 10 same id, 2 updated, 6 not listed, 2 checksum
        last = lambda steps, **env: [line.split()[1:] for line in self.run_game(steps, **env) if line.startswith('last ')]
        put(self.root / 'shelf', WORK)
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(last('install shelf;cancel shelf;install shelf;replace shelf'),
                         [['shelf', '5', '0'], ['shelf', '4', '9'], ['shelf', '5', '0'], ['shelf', '2', '0']])
        (self.root / 'shelf' / 'library.ini').write_text('name = Other\nauthor = b\nversion = 1\nkind = romfs\nsource = folder\n')
        self.assertEqual(last('install shelf;cancel shelf'), [['shelf', '5', '0'], ['shelf', '4', '10']])
        # a list read again: still another file, then a mod that is gone from it
        entry, files = hosted('desk', '1.0')
        self.library((entry, {k: b'x' * len(v) for k, v in files.items()}))
        self.assertEqual(last('install desk'), [['desk', '4', '2']])
        self.library(hosted('desk', '1.0'), name='index-4.old.json')
        self.library()
        for f in self.lib.rglob('README.md'):
            f.unlink()
        self.assertEqual(last('install desk', stale=True), [['desk', '4', '6']])

    def test_why_a_switch_was_refused(self):
        # for the menu, which can say it in the player's language: 12 the list of mods can't be written, 0 not known. Read once.
        ini = b'id=shelf\nname=Shelf\nversion=1.0\napi=2\nenabled=true\n'
        entry, files = base.ModsTest.hosted('shelf', {'mod.ini': ini, 'main.lua': b'return {}'})   # its list is mod_library.c's own
        self.library((dict(entry, version='1.0'), files))
        said = lambda steps, **env: [line for line in self.run_game(steps, **env)
                                     if line.startswith(('switched ', 'refusal ', 'read once '))]
        self.assertEqual(said('install shelf;switch-on shelf;switch-off nobody', XCX_TEST_BREAK='full:enabled.txt'),
                         ['switched shelf 0', 'refusal 12', 'read once 0', 'switched nobody 0', 'refusal 0', 'read once 0'])
        self.assertEqual(said('switch-on shelf')[:2], ['switched shelf 1', 'refusal 0'])

    def test_newer_on_its_own_page(self):
        def entry(id_, version, **more):
            return dict(id=id_, kind='romfs', name=id_, version=version, author='a', homepage='https://example.invalid', download='manual', **more), {}
        self.library(entry('pack', '1.1', parts=[{'id': 'x', 'name': 'X'}, {'id': 'y', 'name': 'Y'}]), entry('alone', '2.0'), entry('same', '1.0'),
                     entry('not-here', '1.0'))
        for id_, group in ('pack.x', 'pack'), ('pack.z', 'pack'), ('alone', ''), ('same', ''):
            put(self.root / id_, {'library.ini': f'id = {id_}\nkind = romfs\nname = {id_}\nversion = {"1.1" if id_ == "pack.z" else "1.0"}\ngroup = {group}\n'.encode(),
                                  f'romfs/{id_}.txt': b'x'})
        out = self.run_game('listed x')
        self.assertEqual(sorted(line[7:] for line in out if line.startswith('listed ')),   # newer on its page, update and manual
                         ['alone 1 00', 'not-here 0 01', 'pack.x 1 00', 'pack.z 0 00', 'same 0 00'], out)

    def test_where_a_change_list_is(self):
        text = b'## 1.1\n\n- New\n'
        self.library(hosted('shelf', '1.1', {'mod.json': b'{"logic": {}, "version": "1.1"}', 'CHANGELOG.md': text}), hosted('desk', '1.0'))
        got = [line.split() for line in self.run_game('changes shelf;changes desk;changes nobody') if line.startswith('changes ')]
        self.assertTrue(got[0][1].endswith('mods/shelf/CHANGELOG.md'), got[0])
        self.assertEqual(got[0][2:], [str(len(text)), hashlib.sha256(text).hexdigest()])
        self.assertEqual(got[1:], [['changes', 'none']] * 2)

    def test_an_entry_in_parts_goes_whole(self):
        for id_, group in ('pack.x', 'pack'), ('pack.z', 'pack'), ('pack.other', ''), ('alone', 'packs'):
            put(self.root / id_, {'library.ini': f'id = {id_}\nkind = romfs\nname = {id_}\nversion = 1.0\ngroup = {group}\n'.encode(),
                                  f'romfs/{id_}.txt': b'x'})
        put(self.root, {'romfs-enabled.txt': b'pack.z\nalone\npack.x\n'})
        self.library(hosted('shelf', '1.0'))
        self.run_game('start-group pack')
        self.assertEqual([(self.root / id_).is_dir() for id_ in ('pack.x', 'pack.z', 'pack.other', 'alone')], [False, False, True, True])
        self.assertEqual((self.root / 'romfs-enabled.txt').read_text().split(), ['alone'])

    def test_the_kind_of_job(self):
        # MODLIB_JOB_*: 0 none, 1 install, 2 update, 3 remove. A step's (running, last) while its file downloads, and after it
        def kinds(steps):
            out = [line.split() for line in self.run_game(steps) if line.startswith('kinds ')]
            during = {tuple(line[2:]) for line in out if line[1] == 'during' and line[2] != '0'}
            return sorted(during), [line[2] + line[3] for line in out if line[1] == 'after']
        self.library(hosted('shelf', '1.0'))
        self.assertEqual(kinds('start shelf;switch-on shelf;start-list x'), ([('1', '0')], ['01'] * 3))
        self.assertEqual(kinds('start shelf'), ([('2', '0')], ['02']))   # the same version again
        self.library(hosted('shelf', '1.1'))
        self.assertEqual(kinds('start shelf;start-remove shelf;start shelf'), ([('1', '0'), ('2', '0')], ['02', '03', '01']))
        self.assertEqual(kinds('start-remove desk;start-group shelf'), ([], ['03', '03']))   # not there; a group
        # a file that is not the listed one: failed, still an update
        entry, files = hosted('shelf', '1.2')
        self.library((entry, {k: b'x' * len(v) for k, v in files.items()}))
        self.assertEqual(kinds('start shelf'), ([('2', '0')], ['02']))
        # asked, then answered: this mod by hand, and another one with its id
        self.library(hosted('shelf', '1.3'))
        for mine, kind in ((WORK, '2'), (dict(WORK, **{'library.ini': b'name = Other\nauthor = b\nversion = 1\nkind = romfs\nsource = folder\n'}), '1')):
            with self.subTest(kind):
                shutil.rmtree(self.root / 'shelf')
                put(self.root / 'shelf', mine)
                self.assertEqual(kinds('start shelf;start-no x;start shelf;start-yes x'), ([(kind, '0')], ['0' + kind] * 4))

    # ---- one manager's installs are the other's own

    def test_a_mod_setup_removes_does_not_come_back_from_the_games_copy(self):
        # the game's update could not move the old version away
        for hand in (False, True):
            with self.subTest(hand=hand):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.library(hosted('shelf', '1.0'))
                put(self.root / 'shelf', WORK) if hand else self.install('shelf')
                self.library(hosted('shelf', '1.1'))
                self.run_game('install shelf;replace shelf', XCX_TEST_BREAK='stuck:.keep-' if hand else 'stuck:.was-')
                self.assertEqual([n.split('-')[0] for n in self.leftovers()], ['.keep' if hand else '.was'])
                mods.set_enabled(self.dest, 'shelf', True)
                mods.remove(self.dest, 'shelf')
                self.assertEqual((self.leftovers(), self.kept()), ([], [WORK] if hand else []))
                self.run_game(XCX_TEST_CLEANUP='1')
                self.assertEqual((tree(self.root / 'shelf'), self.lists()), ({}, {}))

    def test_setup_switches_what_the_games_update_made_of_a_mod(self):
        # library.json, Setup's own, still says what the version it installed was
        forms = {name: FORMS[name] for name in ('ini', 'json', 'data')}   # the ones the library hosts
        for old, (before, _) in forms.items():
            for new, (after, want) in forms.items():
                with self.subTest(old=old, new=new):
                    shutil.rmtree(self.root)
                    self.root.mkdir()

                    def listed(form, version, files):
                        entry, at = hosted('shelf', version, files)
                        self.library((dict(entry, kind='romfs' if form == 'data' else 'lua'), at))
                    listed(old, '1.0', before)
                    self.assertEqual(self.by_setup('shelf'), '')
                    listed(new, '1.1', after)
                    self.run_game('install shelf')
                    self.assertEqual(tree(self.root / 'shelf'), after)
                    kind = 'romfs' if new == 'data' else 'lua'
                    self.assertEqual([(m['kind'], m['enabled']) for m in mods.installed(self.dest)], [(kind, False)])
                    mods.set_enabled(self.dest, 'shelf', True)
                    self.assertEqual([n for n in ('enabled', 'romfs-enabled') if n in self.lists()], want)
                    self.assertEqual([(m['kind'], m['enabled']) for m in mods.installed(self.dest)], [(kind, True)])
                    mods.set_enabled(self.dest, 'shelf', False)
                    self.assertEqual([n for n in ('enabled', 'romfs-enabled') if n in self.lists()], [])

    def test_each_reads_the_others_record(self):
        for first, then in ((self.install, self.by_setup), (self.by_setup, self.install)):
            shutil.rmtree(self.root)
            self.root.mkdir()
            files = {'mod.json': b'{"logic": {}}', 'README.md': b'1', 'README.ru.md': b'2', 'pictures/a-b.png': b'3',
                     'pictures/a/b.png': b'4', 'collections/a.json': b'{}'}
            self.library(hosted('shelf', '1.0', files))
            self.assertEqual(first('shelf'), '')
            self.library(hosted('shelf', '1.1', files))
            self.assertEqual(then('shelf'), '')   # not asked: known as unchanged
            self.assertEqual(self.kept(), [])

    def by_setup(self, mid):
        with mock.patch.dict(os.environ, XCX_MOD_TEST_FILES='1'):
            entry = next(e for e in mods.fetch_index(str(self.lib / 'index-4.json')) if e['id'] == mid)
            try:
                mods.install(self.dest, entry)
            except mods.AskReplace as e:
                return e.id
        return ''


class Setup(Both, unittest.TestCase):
    def setUp(self):
        super().setUp()
        env = mock.patch.dict(os.environ, XCX_MOD_TEST_FILES='1')
        env.start()
        self.addCleanup(env.stop)

    def index(self, name='index-4.json'):
        return mods.fetch_index(str(self.lib / name))

    def newer(self, pairs):
        return [int(mods.newer(a, b)) for a, b in pairs]

    def updates(self):
        return [r['id'] for r in mods.status(self.dest, self.index()) if r['update']]

    def start(self):
        mods.installed(self.dest)

    def remove(self, mid):
        mods.remove(self.dest, mid)

    def install(self, mid, answer=None, broken=None, stale=False):
        self.fetched, self.said = 1, ''

        def refetch():
            self.fetched += 1
            return self.index()
        entry = next(e for e in self.index('index-4.old.json' if stale else 'index-4.json') if e['id'] == mid)
        with contextless(broken):
            try:
                mods.install(self.dest, entry, refetch=refetch)
                return ''
            except mods.AskReplace as e:
                self.said = mods.english_catalog()[e.id].format(**e.params)
                why = e.why
                if not answer:
                    return why
                try:
                    mods.install(self.dest, entry, refetch=refetch, replace={e.mid})
                    return why
                except (mods.ModError, OSError, Crash):
                    return 'failed'
            except (mods.ModError, OSError, Crash):
                return 'failed'

    # ---- what only Setup does: archives and the command line

    def zip(self, name, files):
        path = Path(self.tmp.name) / name
        with zipfile.ZipFile(path, 'w') as z:
            for n, data in files.items():
                z.writestr(n, data)
        return path

    def test_an_archive_over_a_mod_of_the_same_id(self):
        a = self.zip('Shelf.zip', {'romfs/x.bin': b'1'})
        self.assertEqual(mods.add_archive(self.dest, a), 'shelf')
        self.assertEqual(mods.add_archive(self.dest, self.zip('shelf.zip', {'romfs/x.bin': b'2'})), 'shelf')   # the same mod again
        self.assertEqual(self.kept(), [])
        put(self.root / 'shelf', {'romfs/mine.bin': b'mine'})
        mine = tree(self.root / 'shelf')
        with self.assertRaises(mods.AskReplace) as e:
            mods.add_archive(self.dest, a)
        self.assertEqual(e.exception.id, 'mods.ask_changed')
        self.assertEqual(tree(self.root / 'shelf'), mine)
        other = self.zip('Rock Garden.zip', {'romfs/x.bin': b'3'})
        with self.assertRaises(mods.AskReplace) as e:
            mods.add_archive(self.dest, other, 'shelf')
        self.assertEqual(e.exception.id, 'mods.ask_other_nobody')   # no author known
        self.assertEqual(mods.add_archive(self.dest, other, 'shelf', replace=True), 'shelf')
        self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), ({'romfs/x.bin': b'3'}, [mine], []))

    def test_an_archive_over_the_librarys_mod_of_the_same_name(self):
        for more in ({}, {'homepage': 'https://example.invalid/1'}):
            with self.subTest(more):
                shutil.rmtree(self.root)
                self.library(hosted('shelf', '1.0', **more))
                self.install('shelf')
                mine = tree(self.root / 'shelf')
                a = self.zip('Shelf.zip', {'mod.json': b'{"name": "Shelf", "author": "a"}', 'romfs/x.bin': b'1'})
                with self.assertRaises(mods.AskReplace) as e:
                    mods.add_archive(self.dest, a)
                self.assertEqual((e.exception.why, tree(self.root / 'shelf')), ('other', mine))
                mods.add_archive(self.dest, a, replace=True)
                self.assertEqual(self.kept(), [mine])
                self.assertEqual(self.install('shelf'), 'other')   # and the library's over the archive's

    def test_a_yes_keeps_only_what_is_somebodys(self):
        a = self.zip('Shelf.zip', {'romfs/x.bin': b'1'})
        for _ in range(3):
            mods.add_archive(self.dest, a, replace=True)
        self.library(hosted('box', '1.0'))
        entry, = self.index()
        for _ in range(3):
            mods.install(self.dest, entry, replace=True)
        self.assertEqual((self.kept(), self.leftovers()), ([], []))

    def test_an_update_reads_the_old_files_twice(self):
        # before the download and before it takes their place; not a third time once it has
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        self.library(hosted('shelf', '1.1'))
        read, real = [], mods.copy_digest
        with mock.patch.object(mods, 'copy_digest', lambda at: read.append(Path(at)) or real(at)):
            self.assertEqual(self.install('shelf'), '')
        self.assertEqual([p for p in read if p.parent == self.root], [self.root / 'shelf'] * 2)   # (the new files: once)

    def test_a_folder_that_shows_up_after_the_check_is_kept(self):
        self.library(hosted('shelf', '1.0'))
        real = mods.check_entry

        def check(root, entry, mid, name, replace):
            why = real(root, entry, mid, name, replace)
            put(self.root / 'shelf', WORK)
            return why
        put(self.root / '.install-x' / 'shelf', {'a': b'new'})
        why = check(self.root, hosted('shelf', '1.0')[0], 'shelf', 'Shelf', ())
        mods.place(self.root, 'shelf', self.root / '.install-x' / 'shelf', why)
        self.assertEqual((tree(self.root / 'shelf'), self.kept()), ({'a': b'new'}, [WORK]))

    def test_a_folder_held_for_a_moment_is_waited_for(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        self.library(hosted('shelf', '1.1'))
        real, tries = os.replace, {}

        def replace(src, dst):   # every folder is held at its first two tries
            if Path(src).is_dir():
                tries[src] = tries.get(src, 0) + 1
                if tries[src] < 3:
                    raise PermissionError(13, 'in use')
            return real(src, dst)
        with mock.patch.object(mods.os, 'replace', replace):
            self.assertEqual(self.install('shelf'), '')
            self.assertEqual(tree(self.root / 'shelf')['README.md'], b'read me 1.1')
            self.assertEqual((self.kept(), self.leftovers()), ([], []))
            tries.clear()
            self.remove('shelf')
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), ({}, []))

    def test_read_only_files_are_deleted_too(self):
        def lock(folder):
            for p in [*folder.rglob('*'), folder]:   # on Linux it is the folder that keeps its files
                p.chmod(0o555 if p.is_dir() else 0o444)
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        lock(self.root / 'shelf')
        self.library(hosted('shelf', '1.1'))
        self.assertEqual((self.install('shelf'), self.leftovers()), ('', []))   # an update
        lock(self.root / 'shelf')
        self.remove('shelf')
        self.assertEqual(self.leftovers(), [])
        put(self.root / '.gone-shelf-1700000000001', WORK)   # one an older Setup could not delete
        lock(self.root / '.gone-shelf-1700000000001')
        self.start()
        self.assertEqual(self.leftovers(), [])

    def test_a_day_old_staging_folder_goes(self):
        import time
        for start in ('.setup-install-', '.install-'):   # .install-: an older Setup's
            for name, hours in (('old1', 25), ('new1', 23)):   # new1: another Setup may be filling it
                put(self.root / (start + name), {'shelf/a.txt': b'1'})
                then = time.time() - hours * 3600
                os.utime(self.root / (start + name), (then, then))
        put(self.root / '.setup-old-desk', WORK)   # installer/mod_folders.py's: the only copy of one of ours
        os.utime(self.root / '.setup-old-desk', (then, then - 48 * 3600))
        self.start()
        self.assertEqual(self.leftovers(), ['.install-new1', '.setup-install-new1', '.setup-old-desk'])

    def test_what_setup_is_filling_is_not_the_games(self):
        # the game deletes a .install- folder as soon as it finds one, and .setup-old-<id> is another part of Setup's
        self.library(hosted('shelf', '1.0'), hosted('old-desk', '1.0'))
        seen, real = [], mods.place
        with mock.patch.object(mods, 'place', lambda root, *a, **k: (seen.extend(self.leftovers()), real(root, *a, **k))):
            for mid in ('shelf', 'old-desk'):
                self.install(mid)
        self.assertEqual(len(seen), 2)
        for name in seen:
            self.assertTrue(name.startswith('.setup-install-'), name)

    def link(self, at, to):
        try:
            if os.name == 'nt':
                subprocess.run(['cmd', '/c', 'mklink', '/J', str(at), str(to)], check=True, capture_output=True)
            else:
                Path(at).symlink_to(to, target_is_directory=True)
        except (OSError, subprocess.CalledProcessError):
            self.skipTest('no links here')

    def test_a_linked_mod_that_is_removed_leaves_nothing(self):
        work = Path(self.tmp.name) / 'work'
        put(work, WORK)
        self.link(self.root / 'shelf', work)
        self.remove('shelf')
        self.assertEqual((self.leftovers(), tree(work)), ([], WORK))
        for name in ('.gone-shelf-1700000000001', '.del-shelf-1700000000001'):   # an older Setup's
            self.link(self.root / name, work)
        self.start()
        self.assertEqual((self.leftovers(), tree(work)), ([], WORK))

    def test_a_linked_folder_of_kept_mods_gets_nothing(self):
        away = Path(self.tmp.name) / 'away'
        away.mkdir()
        self.link(self.root / '.previous', away)
        put(self.root / 'shelf', WORK)
        self.library(hosted('shelf', '1.0'))
        self.install('shelf', True)
        self.assertEqual((tree(away), [n.split('-')[0] for n in self.leftovers()]), ({}, ['.keep']))
        self.assertTrue(self.everywhere(WORK))

    def test_a_removal_with_a_list_nobody_can_read(self):
        for name in ('romfs-enabled.txt', 'enabled.txt', 'catalog.txt'):
            with self.subTest(name):
                shutil.rmtree(self.root)
                put(self.root / 'shelf', FORMS['json'][0])
                put(self.root, {n: b'shelf\n' for n in ('romfs-enabled.txt', 'enabled.txt', 'catalog.txt')})
                (self.root / name).write_bytes(b'shelf\n\xff\xfe\n')
                before = tree(self.root)
                with self.assertRaises(mods.ModError) as e:
                    self.remove('shelf')
                self.assertEqual((e.exception.id, tree(self.root)), ('mods.remove_list', before))

    def test_a_new_mod_whose_lists_cannot_be_written_is_not_there(self):
        real = os.replace
        for form in FORMS:
            for held in ('romfs-enabled.txt', 'enabled.txt', 'catalog.txt', 'library.json'):
                with self.subTest(form, held=held):
                    self.stage('ini', form, '')
                    shutil.rmtree(self.root / 'shelf')   # on in a list all the same, as somebody who deleted its folder leaves it
                    mods.write_list(self.root / 'catalog.txt', ['first'])
                    staged = self.root / '.install-x' / 'shelf'
                    before, tries = tree(self.root), []

                    def replace(src, dst):
                        if Path(dst) == self.root / held and len(tries) < 20:
                            tries.append(dst)
                            raise PermissionError(13, 'in use')
                        return real(src, dst)
                    with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None):
                        try:
                            mods.place(self.root, 'shelf', staged, None, {'kind': 'romfs', 'version': '2'})
                            self.assertEqual(tries, [])
                            continue
                        except PermissionError:
                            pass
                    self.assertEqual({n: d for n, d in tree(self.root).items() if not n.endswith('.new')}, before)

    def test_the_rest_of_a_removal_takes_the_mod_off_the_lists(self):
        # the game renamed the folder and ended before it wrote the lists
        lists = ('romfs-enabled.txt', 'enabled.txt', 'catalog.txt')
        real = os.replace

        def prepare(there=False):
            shutil.rmtree(self.root)
            put(self.root / '.gone-shelf-1700000000001', WORK)
            put(self.root, {n: b'first\nshelf\n' for n in lists})
            if there:
                put(self.root / 'shelf', WORK)
        prepare()
        with mock.patch.object(mods.os, 'replace', lambda s, d: (_ for _ in ()).throw(PermissionError(13, 'in use'))
                               if Path(d).name == 'catalog.txt' else real(s, d)), mock.patch.object(mods.time, 'sleep', lambda _s: None):
            self.start()
        self.assertEqual(self.leftovers(), ['.gone-shelf-1700000000001'])   # it says so until every list is written
        self.start()
        self.assertEqual(([mods.read_list(self.root / n) for n in lists], self.leftovers()), ([['first']] * 3, []))
        prepare(there=True)   # installed again since
        self.start()
        self.assertEqual(([mods.read_list(self.root / n) for n in lists[:1]], self.leftovers()), ([['first', 'shelf']], []))

    def test_a_record_that_is_no_object_is_none(self):
        put(self.root / 'shelf', WORK)
        (self.root / 'library.json').write_text('{"shelf": 5, "desk": [], "box": {"kind": "romfs"}}', encoding='utf-8')
        self.assertEqual(mods.load_record(self.root), {'box': {'kind': 'romfs'}})
        self.assertEqual([m['id'] for m in mods.installed(self.dest)], ['shelf'])

    def test_an_install_that_ended_before_its_rename_leaves_no_line(self):
        # a new script mod is in catalog.txt before it is there: a day later its staging folder says whose line that is
        import time
        real, catalog = os.replace, self.root / 'catalog.txt'

        def stop(src, dst):
            if Path(dst) == self.root / 'shelf':
                raise Crash()
            return real(src, dst)

        def aged(staging):
            os.utime(self.root / staging, (time.time() - 25 * 3600,) * 2)

        def killed():
            shutil.rmtree(self.root)
            self.root.mkdir()
            mods.write_list(catalog, ['first'])
            staged = self.root / '.setup-install-x' / 'shelf'
            put(staged, FORMS['ini'][0])
            with mock.patch.object(mods.os, 'replace', stop), self.assertRaises(Crash):
                mods.place(self.root, 'shelf', staged)
            self.assertEqual(mods.read_list(catalog), ['first', 'shelf'])
            aged('.setup-install-x')
        killed()

        def held(src, dst):
            if Path(dst) == catalog:
                raise PermissionError(13, 'in use')
            return real(src, dst)
        with mock.patch.object(mods.os, 'replace', held), mock.patch.object(mods.time, 'sleep', lambda _s: None):
            self.start()
        self.assertEqual(self.leftovers(), ['.setup-install-x'])   # it says so until the list is written
        self.start()
        self.assertEqual((mods.read_list(catalog), self.leftovers()), (['first'], []))
        killed()
        put(self.root / 'shelf', FORMS['ini'][0])   # installed again since
        self.start()
        self.assertEqual((mods.read_list(catalog), self.leftovers()), (['first', 'shelf'], []))
        killed()
        with mock.patch.object(mods, 'copies_of', lambda _r, _m: ['.was-shelf-1700000000001']):   # a copy waits to go back
            self.start()
        self.assertEqual(mods.read_list(catalog), ['first', 'shelf'])
        # the game's own, whose name has the id
        shutil.rmtree(self.root)
        put(self.root / '.install-shelf', FORMS['ini'][0])
        mods.write_list(catalog, ['first', 'shelf'])
        aged('.install-shelf')
        self.start()
        self.assertEqual((mods.read_list(catalog), self.leftovers()), (['first'], []))

    def test_a_mod_that_comes_back_keeps_its_id(self):
        # an update of mod-romfs died between its two renames: a new romfs.zip is still another mod
        ini = b'name = romfs\nkind = romfs\nsource = zip\n'
        put(self.root / '.was-mod-romfs-1700000000001', {'romfs/x.bin': b'1', 'library.ini': ini})
        self.assertEqual(mods.add_archive(self.dest, self.zip('romfs.zip', {'romfs/x.bin': b'2'})), 'mod-romfs-2')
        self.assertEqual(tree(self.root / 'mod-romfs'), {'romfs/x.bin': b'1'})

    def test_a_part_is_asked_about_before_anything_downloads(self):
        entry = {'id': 'set', 'kind': 'romfs', 'name': 'Set', 'version': '2', 'author': 'a', 'parts': [
            {'id': p, 'name': p, 'url': 'https://example.invalid/' + p, 'sha256': '0' * 64, 'size': 1} for p in ('one', 'two')]}
        put(self.root / 'set.two', {'romfs/x.bin': b'mine'})
        with mock.patch.object(mods, 'download', side_effect=AssertionError('downloaded')), \
                self.assertRaises(mods.AskReplace) as e:
            mods.install(self.dest, entry)
        self.assertEqual(e.exception.mid, 'set.two')

    def test_the_command_line_asks_too(self):
        put(self.root / 'shelf', WORK)
        self.library(hosted('shelf', '1.0'))
        line = [sys.executable, '-m', 'installer.mods', '--dest', str(self.dest), '--index', str(self.lib / 'index-4.json'),
                'install', 'shelf']
        r = subprocess.run(line, cwd=ROOT, capture_output=True, text=True)
        self.assertEqual((r.returncode, tree(self.root / 'shelf')), (1, WORK))
        self.assertIn('--replace', r.stderr)
        r = subprocess.run(line + ['--replace'], cwd=ROOT, capture_output=True, text=True)
        self.assertEqual((r.returncode, self.kept()), (0, [WORK]), r.stderr)

    def test_a_removed_mod_does_not_come_back_from_an_older_copy(self):
        self.library(hosted('box', '1.0'))
        self.install('box')
        clean = {n: d for n, d in ((p.relative_to(self.root / 'box').as_posix(), p.read_bytes())
                                   for p in (self.root / 'box').rglob('*') if p.is_file())}   # an install nobody changed
        mods.remove(self.dest, 'box')
        # the copies aside, the removal's folder; what mods/shelf holds then, how many are kept
        cases = [([('was', 1, WORK)], [2], {}, 1), ([('was', 1, clean)], [2], {}, 0), ([('keep', 1, clean)], [2], {}, 1),
                 ([('was', 2, WORK)], [2], {}, 1),
                 ([('was', 3, WORK)], [2], WORK, 0),                       # installed again since, and that update was cut off
                 ([('was', 1, clean), ('keep', 3, WORK)], [2], WORK, 0)]
        for aside, gone, holds, kept in cases:
            with self.subTest(aside=[a[:2] for a in aside], gone=gone):
                shutil.rmtree(self.root)
                self.root.mkdir()
                for kind, at, files in aside:
                    put(self.root / f'.{kind}-shelf-170000000000{at}', files)
                for at in gone:
                    put(self.root / f'.gone-shelf-170000000000{at}', {'mod.json': b'{}'})
                put(self.root / '.gone-other-1700000000009', {'mod.json': b'{}'})   # another mod's says nothing
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), len(self.kept()), self.leftovers()), (holds, kept, []))

    def test_a_removal_settles_the_copies_an_update_left(self):
        def held(kind):   # the folders of this kind can't be moved
            real = os.replace

            def replace(src, dst):
                if Path(src).name.startswith(kind):
                    raise PermissionError(13, 'in use')
                return real(src, dst)
            return mock.patch.object(mods.os, 'replace', replace)
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        put(self.root / '.keep-shelf-1700000000001', WORK)
        put(self.root / '.was-shelf-9900000000001', {'mod.json': b'{"a": 1}'})   # its clock was wrong
        put(self.root / '.was-desk-1700000000001', WORK)
        self.remove('shelf')
        self.assertEqual((tree(self.root / 'shelf'), len(self.kept()), self.leftovers()), ({}, 2, ['.was-desk-1700000000001']))
        # one that is held: the removal's folder stays to say so, over every listing, until it is settled
        shutil.rmtree(self.root)
        self.root.mkdir()
        self.install('shelf')
        self.library(hosted('shelf', '1.1'))
        with held('.was-'):
            self.install('shelf')
            self.remove('shelf')
            for _ in range(2):
                self.start()
                self.assertEqual([n.split('-')[0] for n in self.leftovers()], ['.gone', '.was'])
        self.start()
        self.assertEqual((tree(self.root / 'shelf'), self.kept(), self.leftovers()), ({}, [], []))

    def test_a_removal_settles_an_older_managers_copies(self):
        # at once: the game's next start would put them back before anybody opens the list of mods
        half = {'README.md': b'half of the old version'}
        for mid, old, others in (('tweaks', '.old-tweaks', []), ('tweaks', '.old-tweaks-20240518', []), ('tweaks', '.old-tweaks-2', []),
                                 ('tweaks-20240518', '.old-tweaks-20240518', []), ('tweaks-2', '.old-tweaks-2', []),
                                 ('tweaks-2', '.old-tweaks-2', ['tweaks'])):
            with self.subTest(mid, old=old, others=others):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.library(hosted(mid, '1.0'))
                self.install(mid)
                for other in others:
                    put(self.root / other, WORK)
                put(self.root / old, half)
                put(self.root / '.old-desk', half)   # another mod's stays for the list
                self.remove(mid)
                self.assertEqual((self.leftovers(), self.kept()), (['.old-desk'], [half]))
                self.assertEqual(sorted(p.name for p in self.root.iterdir() if p.is_dir() and p.name[0] != '.'), others)
        # of a mod that is on, whose update died, the removal of the one with the shorter id is no reason to keep it aside
        self.library(hosted('tweaks', '1.0'))
        self.install('tweaks')
        put(self.root / '.old-tweaks-20240518', WORK)
        (self.root / 'romfs-enabled.txt').write_text('tweaks-20240518\n', encoding='utf-8')
        self.remove('tweaks')
        self.assertEqual((tree(self.root / 'tweaks-20240518'), tree(self.root / 'tweaks')), (WORK, {}))

    def test_a_held_copy_of_an_older_manager_does_not_undo_a_removal(self):
        real = os.replace

        def replace(src, dst):
            if Path(src).name.startswith('.old-'):
                raise PermissionError(13, 'in use')
            return real(src, dst)
        for mid in ('tweaks', 'tweaks-20240518'):
            with self.subTest(mid):
                shutil.rmtree(self.root)
                self.root.mkdir()
                self.library(hosted(mid, '1.0'))
                self.install(mid)
                record = (self.root / 'library.json').read_bytes()
                put(self.root / f'.old-{mid}', WORK)
                with mock.patch.object(mods.os, 'replace', replace):
                    self.remove(mid)
                    self.assertEqual([n.split('-')[0] for n in self.leftovers()], ['.gone', '.old'])
                (self.root / 'library.json').write_bytes(record)   # a removal in the game leaves the record
                self.start()
                self.assertEqual((tree(self.root / mid), self.kept(), self.leftovers()), ({}, [WORK], []))

    def test_an_older_managers_copy_goes_whole_or_not_at_all(self):
        # half of one under its own name would come back as the mod
        put(self.root / 'shelf', {'mod.json': b'{}'})
        put(self.root / '.old-shelf', WORK)
        with mock.patch.object(mods, 'delete_tree', lambda _p: None):
            self.start()
        self.assertEqual([n for n in self.leftovers() if n.startswith('.old-')], [])

    def test_an_update_that_cannot_be_put_in_place(self):
        # the second rename is refused, and in the second round also the one that puts the old copy back
        real = os.replace
        for refused in ('.setup-install-', ''):
            with self.subTest(refused):
                self.library(hosted('shelf', '1.0'))
                self.install('shelf')
                mods.set_enabled(self.dest, 'shelf', True)
                mine = tree(self.root / 'shelf')
                self.library(hosted('shelf', '1.1'))

                def replace(src, dst):
                    if Path(dst) == self.root / 'shelf' and refused in str(src):
                        raise PermissionError(13, 'in use')
                    return real(src, dst)
                with mock.patch.object(mods.os, 'replace', replace), self.assertRaises((OSError, mods.ModError)) as e:
                    mods.install(self.dest, self.index()[0])
                if refused:
                    self.assertIsInstance(e.exception, PermissionError)   # the window: mods.failed
                    self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (mine, []))
                else:
                    self.assertIn('comes back', mods.english_catalog()[e.exception.id].format(**e.exception.params))
                    self.assertEqual([n.split('-')[0] for n in self.leftovers()], ['.was'])
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), self.leftovers(), self.kept()), (mine, [], []))
                self.assertTrue(mods.installed(self.dest)[0]['enabled'])

    def test_a_removal_that_is_refused_leaves_the_mod_as_it_was(self):
        # the mod's folder can't be moved, or one of the files that name it can't be written
        real, names = os.replace, ('romfs-enabled.txt', 'enabled.txt', 'catalog.txt', 'library.json')
        for held in ('shelf', *names):
            for on in (True, False):
                with self.subTest(held, on=on):
                    shutil.rmtree(self.root)
                    self.root.mkdir()
                    self.library(hosted('shelf', '1.0'))
                    self.install('shelf')
                    put(self.root / 'shelf', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b''})   # on in both lists
                    for name in names[:3]:
                        (self.root / name).write_bytes(b'# mine\r\nfirst\n' + b'shelf\n' * on + b'last\n')
                    files = {n: (self.root / n).read_bytes() for n in names}
                    mine, tries = tree(self.root / 'shelf'), []

                    def replace(src, dst):
                        at = Path(src) if held == 'shelf' else Path(dst)
                        if at == self.root / held and (held == 'shelf' or len(tries) < 20):   # a list: until the write gives up
                            tries.append(at)
                            raise PermissionError(13, 'in use')
                        return real(src, dst)
                    with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None):
                        try:
                            self.remove('shelf')
                            self.assertEqual(tries, [])   # a list that doesn't name the mod isn't written
                            continue
                        except mods.ModError as e:
                            self.assertEqual(mods.english_catalog()[e.id].format(**e.params),
                                             'shelf could not be removed: the game may be reading it. Turn it off, close the game and remove '
                                             'it then.' if held == 'shelf' else
                                             'shelf could not be removed: a list of mods could not be written ([Errno 13] in use).')
                    self.assertEqual({n: (self.root / n).read_bytes() for n in names}, files)
                    self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (mine, []))
                    self.assertEqual([p.name for p in self.root.glob('*.new')], [])

    def test_a_folder_an_update_could_not_delete_is_no_removal(self):
        # .del- of an update's old version stays when the game holds a file of it; the next update dies between its renames
        real = mods.delete_tree
        for v in ('1.0', '1.1'):
            self.library(hosted('shelf', v))
            with mock.patch.object(mods, 'delete_tree', lambda _p: None):
                self.install('shelf')
        self.assertEqual([n.split('-')[0] for n in self.leftovers()], ['.del'])
        mine = tree(self.root / 'shelf')
        self.library(hosted('shelf', '1.2'))
        with mock.patch.object(mods, 'settle_leftovers', lambda _r: None):
            self.install('shelf', broken=('crash', 2))
        self.assertIs(mods.delete_tree, real)
        self.start()
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (mine, []))

    def test_an_older_setups_copy_goes_before_the_reading_without_digits(self):
        # tweaks is on and missing. .old-tweaks is its copy; .old-tweaks-<n> may be half of another mod's, however late it says
        half = {'README.md': b'half of another mod'}
        for name in ('tweaks-2', 'tweaks-20240518'):
            for there in (True, False):
                with self.subTest(name, there=there):
                    shutil.rmtree(self.root)
                    put(self.root / '.old-tweaks', WORK)
                    put(self.root / f'.old-{name}', half)
                    if there:
                        put(self.root / name, {'mod.json': b'{}'})
                    (self.root / 'romfs-enabled.txt').write_text('tweaks\n', encoding='utf-8')
                    real = os.replace

                    def replace(src, dst):
                        if Path(src).name == '.old-tweaks':
                            raise PermissionError(13, 'in use')
                        return real(src, dst)
                    with mock.patch.object(mods.os, 'replace', replace):   # held: nothing else takes its place
                        self.start()
                    self.assertFalse((self.root / 'tweaks').exists())
                    self.start()
                    self.assertEqual((tree(self.root / 'tweaks'), self.kept(), self.leftovers()), (WORK, [half], []))

    def test_the_lists_are_put_back_when_they_are_held_for_a_moment(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        lists = {'romfs-enabled.txt': b'first\nshelf\nlast\n', 'enabled.txt': b'mine\n'}
        put(self.root, lists)
        real, clock, held = os.replace, [0.0], []

        def replace(src, dst):   # the mod's folder is refused; the list is read by another program for half a second then
            if Path(src) == self.root / 'shelf':
                held[:] = [clock[0] + .5]
                raise PermissionError(13, 'in use')
            if held and Path(dst).name in lists and clock[0] < held[0]:
                raise PermissionError(13, 'in use')
            return real(src, dst)
        with mock.patch.object(mods.os, 'replace', replace), \
                mock.patch.object(mods.time, 'sleep', lambda s: clock.__setitem__(0, clock[0] + s)), self.assertRaises(mods.ModError):
            self.remove('shelf')
        self.assertEqual({n: (self.root / n).read_bytes() for n in lists}, lists)

    def test_an_install_that_fails_leaves_a_waiting_copy_on(self):
        self.library(hosted('shelf', '1.0'))
        self.install('shelf')
        mods.set_enabled(self.dest, 'shelf', True)
        (self.root / 'shelf').rename(self.root / '.was-shelf-1700000000001')
        real = os.replace

        def replace(src, dst):
            if Path(dst) == self.root / 'shelf':
                raise PermissionError(13, 'in use')
            return real(src, dst)
        with mock.patch.object(mods.os, 'replace', replace):
            self.assertEqual(self.install('shelf'), 'failed')
        self.assertEqual(self.on_in(), ['romfs-enabled'])
        self.start()
        self.assertEqual(([m['enabled'] for m in mods.installed(self.dest)], self.leftovers()), ([True], []))

    def test_a_new_script_mod_is_in_the_catalog_before_it_is_there(self):
        real, catalog = os.replace, self.root / 'catalog.txt'

        def install(form, stop=None, waits=False):
            """What the catalog has at the rename that puts the mod in its place, which stop ends or refuses; and what it has then."""
            shutil.rmtree(self.root)
            self.root.mkdir()
            mods.write_list(catalog, ['first'] + ['shelf'] * waits)
            if waits:   # an update's copy that could not go back yet
                put(self.root / '.was-shelf-1700000000001', FORMS[form][0])
            staged, seen = self.root / '.install-x' / 'shelf', []
            put(staged, FORMS[form][0])
            mods.write_info(staged, 'romfs' if 'romfs' in form or form == 'data' else 'lua', 'Shelf', source='library')

            def replace(src, dst):
                if Path(dst) == self.root / 'shelf':
                    seen.append(mods.read_list(catalog))
                    if stop:
                        raise stop
                return real(src, dst)
            with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None):
                try:
                    mods.place(self.root, 'shelf', staged)
                except (OSError, Crash):
                    self.assertTrue(stop)
            return seen[0], mods.read_list(catalog)
        both, held = ['first', 'shelf'], PermissionError(13, 'in use')
        for form in FORMS:
            with self.subTest(form):
                there = both if form in ('ini', 'json') else ['first']
                self.assertEqual(install(form), (there, there))
                self.assertEqual(install(form, Crash()), (there, there))
                self.assertEqual(install(form, held), (there, ['first']))
                if form in ('ini', 'json'):
                    self.assertEqual(install(form, held, waits=True), (both, both))
        # and when the catalog can't be written, there is no mod the game's page doesn't show

        def replace(src, dst):
            if Path(dst) == catalog:
                raise PermissionError(13, 'in use')
            return real(src, dst)
        shutil.rmtree(self.root)
        put(self.root / '.install-x' / 'shelf', FORMS['ini'][0])
        with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None), \
                self.assertRaises(PermissionError):
            mods.place(self.root, 'shelf', self.root / '.install-x' / 'shelf')
        self.assertFalse((self.root / 'shelf').exists())

    def test_both_lists_switch_or_none(self):
        real = os.replace
        for on in (True, False):
            for held in ('enabled.txt', 'romfs-enabled.txt'):
                with self.subTest(on=on, held=held):
                    self.stage('json', 'json', '')
                    if on:
                        mods.set_enabled(self.dest, 'shelf', False)
                    lists = {n: (self.root / n).read_bytes() for n in mods.LISTS.values()}

                    def replace(src, dst):
                        if Path(dst) == self.root / held:
                            raise PermissionError(13, 'in use')
                        return real(src, dst)
                    with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None), \
                            self.assertRaises(PermissionError):
                        mods.set_enabled(self.dest, 'shelf', on)
                    self.assertEqual({n: (self.root / n).read_bytes() for n in lists}, lists)

    def test_off_is_off_in_both_lists(self):
        for form in FORMS:
            with self.subTest(form):
                self.stage(form, form, '')
                for name in ('enabled', 'romfs-enabled'):
                    (self.root / f'{name}.txt').write_text('first\nshelf\nlast\n', encoding='utf-8')
                mods.set_enabled(self.dest, 'shelf', False)
                self.assertEqual((self.on_in(), mods.read_list(self.root / 'enabled.txt')), ([], ['first', 'last']))

    def stage(self, old, new, why):
        """mods/shelf in one form, on, and what updates it to another."""
        shutil.rmtree(self.root)
        (before, was), (after, _) = FORMS[old], FORMS[new]
        put(self.root / 'shelf', before)
        kind = {'ini': 'lua', 'json': 'lua'}
        mods.write_info(self.root / 'shelf', kind.get(old, 'romfs'), 'Shelf', version='1', source='library')
        for name in ('enabled', 'romfs-enabled'):
            (self.root / f'{name}.txt').write_text('first\n' + 'shelf\n' * (name in was) + 'last\n', encoding='utf-8')
        mods.save_record(self.root, {'shelf': {'kind': kind.get(old, 'romfs'), 'version': '1', 'name': 'Shelf', 'source': 'library'},
                                     'last': {'kind': 'lua'}})
        if old in kind:
            mods.write_list(self.root / 'catalog.txt', ['shelf'])
        staged = self.root / '.install-x' / 'shelf'
        put(staged, after)
        mods.write_info(staged, kind.get(new, 'romfs'), 'Shelf', version='2', source='library')
        return lambda: mods.place(self.root, 'shelf', staged, why)

    def placed(self, form):
        """The mod is on as this form is, in its place, with its record, and the other mods as they were."""
        files, want = FORMS[form]
        self.assertEqual(tree(self.root / 'shelf'), files)
        for name in ('enabled', 'romfs-enabled'):
            ids = mods.read_list(self.root / f'{name}.txt')
            self.assertEqual((sorted(ids), [i for i in ids if i != 'shelf']), (sorted(['first', 'last'] + ['shelf'] * (name in want)), ['first', 'last']))
        self.assertEqual(self.on_in(), want)
        rec = mods.load_record(self.root)
        self.assertEqual((rec['shelf']['kind'], rec['last']), ('lua' if form in ('ini', 'json') else 'romfs', {'kind': 'lua'}))
        if form in ('ini', 'json'):
            self.assertIn('shelf', mods.read_list(self.root / 'catalog.txt'))
        return rec['shelf']['version']

    def on_in(self):
        return [n for n in ('enabled', 'romfs-enabled') if 'shelf' in mods.read_list(self.root / f'{n}.txt')]

    def test_an_update_to_every_form_that_ends_anywhere(self):
        real = os.replace
        for old in FORMS:
            for new in FORMS:
                for why in ('', 'changed'):
                    done, nth = False, 0
                    while not done:
                        nth, seen = nth + 1, []

                        def replace(src, dst):
                            seen.append(src)
                            if len(seen) == nth:
                                raise Crash()
                            return real(src, dst)
                        update = self.stage(old, new, why)
                        with self.subTest(old=old, new=new, why=why, nth=nth), mock.patch.object(mods.os, 'replace', replace):
                            try:
                                update()
                                done = True
                            except Crash:
                                pass
                            seen = [None] * 99   # the listing runs whole
                            there = mods.read_info(self.root / 'shelf').get('version') == '2'
                            self.assertTrue(self.on_in())   # a start of the game before the listing: on somewhere
                            self.start()
                            self.assertEqual(self.placed(new if there else old), '2' if there else '1')
                            self.assertEqual([n for n in self.leftovers() if n != '.install-x'], [])
                    self.assertGreater(nth, 3)

    def test_an_update_of_a_mod_that_is_off_leaves_it_off(self):
        for old in FORMS:
            for new in FORMS:
                with self.subTest(old=old, new=new):
                    update = self.stage(old, new, '')
                    for name in ('enabled', 'romfs-enabled'):
                        (self.root / f'{name}.txt').write_text('first\nlast\n', encoding='utf-8')
                    update()
                    self.start()
                    self.assertEqual((self.on_in(), mods.load_record(self.root)['shelf']['version']), ([], '2'))

    def test_a_list_that_could_not_be_written_is_done_at_the_next_listing(self):
        real = os.replace
        for old, new, names in (('data', 'json', ('enabled.txt', 'catalog.txt', 'library.json')), ('json', 'data', ('enabled.txt', 'library.json')),
                                ('romfs', 'ini', ('enabled.txt', 'romfs-enabled.txt')), ('ini', 'json, romfs', ('romfs-enabled.txt',))):
            for name in names:
                with self.subTest(old=old, new=new, name=name):
                    def replace(src, dst):
                        if Path(dst) == self.root / name:
                            raise PermissionError(13, 'in use')
                        return real(src, dst)
                    update = self.stage(old, new, 'changed')
                    with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None):
                        update()   # the new version is in place: no failure
                        for _ in range(2):   # and the old copy says what is not done yet
                            self.assertEqual([n.split('-')[0] for n in self.leftovers() if n != '.install-x'], ['.keep'])
                            self.assertTrue(self.on_in())
                            self.start()
                    self.start()
                    self.assertEqual((self.placed(new), self.kept()), ('2', [FORMS[old][0]]))
                    self.assertEqual([n for n in self.leftovers() if n != '.install-x'], [])
        # the whole way, from the library
        self.library(hosted('shelf', '1.0'))
        shutil.rmtree(self.root)
        self.install('shelf')
        mods.set_enabled(self.dest, 'shelf', True)
        entry, files = hosted('shelf', '1.1', FORMS['json'][0])
        self.library((dict(entry, kind='lua'), files))
        name = 'library.json'
        with mock.patch.object(mods.os, 'replace', replace), mock.patch.object(mods.time, 'sleep', lambda _s: None):
            self.assertEqual(self.install('shelf'), '')
        self.start()
        self.assertEqual((self.on_in(), self.leftovers(), mods.load_record(self.root)['shelf']['version']), (['enabled', 'romfs-enabled'], [], '1.1'))

    def test_nothing_older_goes_back_while_the_newest_copy_is_held(self):
        real = os.replace

        def replace(src, dst):
            if Path(src).name == newest:
                raise PermissionError(13, 'in use')
            return real(src, dst)
        for newest, older in (('.was-shelf-1700000000002', '.was-shelf-1700000000001'), ('.keep-shelf-1700000000002', '.old-shelf'),
                              ('.was-shelf-1700000000002', '.old-shelf-123456')):
            with self.subTest(newest, older=older):
                shutil.rmtree(self.root)
                put(self.root / newest, WORK)
                put(self.root / older, {'mod.json': b'{}'})
                (self.root / 'romfs-enabled.txt').write_text('shelf\n', encoding='utf-8')
                with mock.patch.object(mods.os, 'replace', replace):
                    self.start()
                self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), ({}, sorted([newest, older])))
                self.start()
                self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (WORK, []))

    def test_what_nobody_needs_says_nothing_about_its_mod(self):
        # .del- is only ever deleted: no removal, whatever its time, and no copy that could go back
        half = {'mod.json': b'{}'}
        for name in ('shelf', 'shelf-20240518'):
            for aside, record in (('.was-{}-1700000000001', ''), ('.keep-{}-1700000000001', ''), ('.old-{}', 'on'), ('.old-{}', 'json')):
                if record == 'json' and name == 'shelf':
                    continue   # only a name that ends in digits is looked up there
                with self.subTest(name, aside=aside, record=record):
                    shutil.rmtree(self.root)
                    put(self.root / f'.del-{name}-9900000000001', half)
                    put(self.root / aside.format(name), WORK)
                    if record == 'on':
                        (self.root / 'romfs-enabled.txt').write_text(name + '\n', encoding='utf-8')
                    elif record:
                        mods.save_record(self.root, {name: {'kind': 'romfs'}})
                    self.start()
                    self.assertEqual((tree(self.root / name), self.kept(), self.leftovers()), (WORK, [], []))
        put(self.root / '.del-desk-1700000000001', half)
        put(self.root / '.gone-desk-1700000000001', half)   # nor does one keep a removal's folder
        self.start()
        self.assertEqual((tree(self.root / 'desk'), self.kept(), self.leftovers()), ({}, [], []))

    def test_a_file_held_after_the_install_is_no_failure(self):
        # the mod is in place by then: the record has to say so, and the staging folder goes another day
        real, held = mods.place, []

        def place(root, mid, staged, *a):
            real(root, mid, staged, *a)
            held.append(open(staged.parent / 'held', 'wb'))   # Windows deletes no open file
        a = self.zip('Box.zip', {'romfs/x.bin': b'1'})
        data = a.read_bytes()
        part = {'id': 'one', 'kind': 'romfs', 'name': 'One', 'version': '2', 'author': 'a', 'size': len(data),
                'url': 'https://example.invalid/one.zip', 'sha256': hashlib.sha256(data).hexdigest()}
        self.library(hosted('shelf', '1.0'))
        try:
            with mock.patch.object(mods, 'place', place):
                self.assertEqual(self.install('shelf'), '')
                mods.add_archive(self.dest, a)
                with mock.patch.object(mods, 'opener', lambda url: open(a, 'rb')):
                    mods.install(self.dest, part)
        finally:
            for f in held:
                f.close()
        self.assertEqual(len(held), 3)
        self.assertEqual({i: r['version'] for i, r in mods.load_record(self.root).items()}, {'shelf': '1.0', 'one': '2', 'box': ''})

    def test_a_copy_an_older_setup_left_aside_comes_back(self):
        put(self.root / '.old-shelf', WORK)   # it died between its two renames: the only copy
        (self.root / 'romfs-enabled.txt').write_text('shelf\n', encoding='utf-8')
        mods.installed(self.dest)
        self.assertEqual((tree(self.root / 'shelf'), self.leftovers()), (WORK, []))


class Window(unittest.TestCase):
    """XCX Setup's Mods page, without a window: the question, the answers, and what runs after them."""

    def setUp(self):
        try:
            from installer import gui_mods
        except ImportError as e:
            self.skipTest(f'no tkinter: {e}')
        self.gui, self.ran, self.status = gui_mods, [], []

        class Me(gui_mods.ModsPage):
            def __init__(me):
                pass

            def run(me, message, work, then=None, failed=None):   # the worker and the poll, at once
                try:
                    then(work())
                except mods.ModError as e:
                    if not failed(e):
                        self.status.append(e.id)

            def set_status(me, text, error=False):
                self.status.append(text)
        self.me = Me()

    def answer(self, *answers):
        left, asked = list(answers), []

        def work(yes):
            self.ran.append(sorted(yes))
            for mid in ('a.one', 'a.two'):
                if mid not in yes:
                    raise mods.AskReplace('hand', mid, name='N', author='', new='M', version='1')
            return 'list'

        def dialog(_owner, error):
            asked.append(error.mid)
            return left.pop(0)
        done = []
        with mock.patch.object(self.gui, 'replace_dialog', dialog):
            self.me.run_install('Installing', work, done.append)
        return asked, done

    def test_every_folder_is_asked_about_and_a_cancel_ends_it(self):
        self.assertEqual(self.answer(True, True), (['a.one', 'a.two'], ['list']))
        self.assertEqual(self.ran, [[], ['a.one'], ['a.one', 'a.two']])
        self.ran.clear()
        self.assertEqual(self.answer(True, False), (['a.one', 'a.two'], []))
        self.assertEqual(self.ran, [[], ['a.one']])
        self.assertEqual(self.answer(False), (['a.one'], []))

    def test_another_failure_is_the_status_line_as_before(self):
        def work(yes):
            raise mods.ModError('mods.not_in_library', id='x')
        self.me.run_install('Installing', work, None)
        self.assertEqual(self.status, ['mods.not_in_library'])

    def test_every_question_has_its_words(self):
        from installer.guilogic import Catalog
        for lang in ('en',):
            cat = Catalog(lang)
            for why, author in (('other', 'bob'), ('other', ''), ('hand', ''), ('changed', ''), ('unknown', '')):
                e = mods.AskReplace(why, 'shelf', name='Shelf', author=author, new='Rock Garden', version='1.1')
                text = cat(e.id, **e.params)
                self.assertIn('Shelf', text)
                self.assertIn('Rock Garden', text)
                self.assertNotIn('{', text)
                self.assertEqual('Rock Garden 1.1' in text, why != 'other')
                e = mods.AskReplace(why, 'shelf', name='Shelf', author=author, new='Rock Garden', version='')   # an archive
                self.assertNotIn('  ', cat(e.id, **e.params))
            self.assertIn('x', cat('mods.not_in_library', id='x'))   # a message with an id of its own


    def test_the_question_names_the_folder_as_the_system_writes_it(self):
        from installer.guilogic import Catalog
        owner, said = mock.Mock(cat=Catalog('en')), []
        with mock.patch.object(self.gui.ui, 'ask', lambda _d, text, *_a, **_k: said.append(text)):
            self.gui.replace_dialog(owner, mods.AskReplace('hand', 'a', name='N', author='', new='M', version='1'))
        self.assertIn(f'kept in {os.path.join("mods", ".previous")}.', said[0])


class Crash(BaseException):
    pass


def contextless(broken):
    """mods.py with its nth folder rename failing, however often it is tried, or never returning, or the disk full at a file."""
    if not broken:
        return mock.patch.object(mods, 'CHUNK', mods.CHUNK)
    how, what = broken
    if how == 'full':
        real_open, real_text = open, Path.write_text

        def opened(path, mode='r', *a, **k):
            if 'w' in mode and Path(path).name == what:
                raise OSError(28, 'No space left on device')
            return real_open(path, mode, *a, **k)

        def write_text(self, *a, **k):
            if self.name == what:
                raise OSError(28, 'No space left on device')
            return real_text(self, *a, **k)
        both = mock.patch.object(Path, 'write_text', write_text)
        inner = mock.patch.object(mods, 'open', opened, create=True)

        class Two:
            def __enter__(self):
                both.start(), inner.start()

            def __exit__(self, *a):
                inner.stop(), both.stop()
        return Two()
    real, seen = os.replace, []

    def replace(src, dst):
        if Path(src).is_dir():
            if (src, dst) not in seen:
                seen.append((src, dst))
            if seen.index((src, dst)) == what - 1:
                if how == 'crash':
                    raise Crash()
                raise PermissionError(13, 'in use')
        return real(src, dst)
    return mock.patch.object(mods.os, 'replace', replace)


if __name__ == '__main__':
    unittest.main()
