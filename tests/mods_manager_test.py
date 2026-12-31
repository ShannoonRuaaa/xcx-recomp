"""Tests of the mod manager (installer/mods.py): zip layouts, the on/off lists and the download check.

    python tests/mods_manager_test.py
"""
import contextlib
import hashlib
import json
import io
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import time
import tracemalloc
import unittest
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from installer import mods  # noqa: E402


HAND_PLACED = ('Unburger Patch/romfs/bdat/a.bdat',
               'Uncensor/atmosphere/contents/0100453019AA8000/romfs/chr/b.wimdo',
               'Uncensor/atmosphere/contents/0100453019AA8000/exefs/main.npdm',
               'atmosphere/contents/0100453019AA8000/romfs/c.bin',
               '0100453019AA8000/romfs/d.bin',
               'romfs/e.bin',
               'Loader Mod/Loader Mod/romfs/mod/f.bin',
               'good/romfs/g.bin',
               # what the game reads from the mod's own folder, beside the romfs folder: moved to mods/<id>/ with it
               'Uncensor/atmosphere/contents/0100453019AA8000/mod.json',
               'Loader Mod/Loader Mod/Mod.JSON', 'Loader Mod/Loader Mod/Cheats/EC4ED46BBC4A9EBB.txt',   # any case
               'Loader Mod/Loader Mod/Minimap/1_2.dds', 'Loader Mod/Loader Mod/MapScreen/1_2.dds',
               'Loader Mod/Loader Mod/Collectopedia/items/a.dds', 'Loader Mod/Loader Mod/Card/cover.webp',
               'Loader Mod/Loader Mod/Collections/shelf.json',
               # its page, two languages of one file, and a name that is no language's
               'Loader Mod/Loader Mod/README.md', 'Loader Mod/Loader Mod/README.fr.md',
               'Loader Mod/Loader Mod/README.zh-Hans.md', 'Loader Mod/Loader Mod/CHANGELOG.md',
               'Loader Mod/Loader Mod/Pictures/1.png', 'Loader Mod/Loader Mod/README.example.md',
               'atmosphere/contents/0100453019AA8000/mod.json', 'good/mod.json',
               # a name already at the top stays; the one beside the romfs folder is left where it was
               'Keep Top/mod.json', 'Keep Top/Keep Top/romfs/k.bin', 'Keep Top/Keep Top/mod.json')
NOT_MODS = ('Readme Only/readme.txt', 'Two/a/romfs/x', 'Two/b/romfs/y', 'Other/0100000000010000/romfs/z',
            'Lua Mod/mod.ini', 'mod.zip', '.install-x/romfs/q',
            # folders of cheats only (runtime/cheats.c reads them for the Cheats tab): no note in either mods manager
            '2Auto Pickup (x250)/cheats/EC4ED46BBC4A9EBB.txt',
            'Atmo Cheat/atmosphere/contents/0100453019AA8000/cheats/EC4ED46BBC4A9EBB.txt')


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def make_zip(path, names):
    with zipfile.ZipFile(path, 'w') as z:
        for n in names:
            z.writestr(n, b'data ' + n.encode())


class ModsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dest = Path(self.tmp.name) / 'XCX'
        self.dest.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def zip(self, names):
        path = Path(self.tmp.name) / 'm.zip'
        make_zip(path, names)
        return path

    def files(self, mid):
        root = self.dest / 'mods' / mid / 'romfs'
        return sorted(p.relative_to(root).as_posix() for p in root.rglob('*') if p.is_file())

    def test_layouts(self):
        # romfs/<path>, romfs/mod/<path> (the XCXDE mod loader) and a top folder; exefs is left out
        mods.add_archive(self.dest, self.zip(['romfs/chr/np/a.wimdo', 'exefs/subsdk9']), 'plain')
        self.assertEqual(self.files('plain'), ['chr/np/a.wimdo'])
        mods.add_archive(self.dest, self.zip(['My Mod/romfs/mod/bdat/common.bdat', 'My Mod/readme.txt']), 'loader')
        self.assertEqual(self.files('loader'), ['bdat/common.bdat'])

    def test_rejects(self):
        for names, error in ((['readme.txt'], 'mods.zip_no_romfs'), (['../romfs/x'], 'mods.zip_unsafe'),
                             (['romfs/A.bin', 'romfs/a.bin'], 'mods.zip_duplicate')):
            with self.assertRaises(mods.ModError) as e:
                mods.add_archive(self.dest, self.zip(names), 'bad')
            self.assertEqual(e.exception.id, error)
            self.assertFalse((self.dest / 'mods' / 'bad').exists())

    def test_info_for_the_game(self):
        # <id>/library.ini, shared with the game's F1 menu (runtime/mod_library.c)
        mods.add_archive(self.dest, self.zip(['romfs/x.bin']), 'named', name='Potato\nTatsu')
        info = mods.read_info(self.dest / 'mods' / 'named')
        self.assertEqual((info['name'], info['kind'], info['source']), ('Potato Tatsu', 'romfs', 'zip'))
        self.assertEqual(self.files('named'), ['x.bin'])
        # a version the game wrote wins over the manager's record
        (self.dest / 'mods' / 'named' / 'library.ini').write_text('name = Tatsu\nversion = 2\nkind = romfs\n')
        self.assertEqual([(m['name'], m['version']) for m in mods.installed(self.dest)], [('Tatsu', '2')])

    def test_ids_from_file_names(self):
        path = Path(self.tmp.name) / 'Tatsu Potato v1.zip'
        make_zip(path, ['romfs/x.bin'])
        self.assertEqual(mods.add_archive(self.dest, path), 'tatsu-potato-v1')

    def test_lists(self):
        for mid in ('one', 'two'):
            mods.add_archive(self.dest, self.zip(['romfs/x.bin']), mid)
        lst = self.dest / 'mods' / 'romfs-enabled.txt'
        mods.set_enabled(self.dest, 'one', True)
        mods.set_enabled(self.dest, 'two', True)
        self.assertEqual(lst.read_text(), 'one\ntwo\n')   # the one turned on later goes last, at the lowest priority
        mods.set_enabled(self.dest, 'one', True)
        self.assertEqual(lst.read_text(), 'one\ntwo\n')   # turning on a mod that is on keeps its place
        mods.set_enabled(self.dest, 'two', False)
        self.assertEqual(lst.read_text(), 'one\n')
        mods.remove(self.dest, 'one')
        self.assertEqual(lst.read_text(), '')
        self.assertEqual([m['id'] for m in mods.installed(self.dest)], ['two'])

    def put(self, *paths):
        for rel in paths:
            p = self.dest / 'mods' / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(b'x')

    # ---- mods that need a capability (mod.json "requires"; the game's side: tests/mod_state_test.py)

    def needy(self, mid, manifest, on=True):
        self.put(f'{mid}/romfs/bdat/a.bdat')
        (self.dest / 'mods' / mid / 'mod.json').write_text(manifest, encoding='utf-8')
        if on:
            mods.set_enabled(self.dest, mid, True)

    def caps(self, text):
        (self.dest / 'mods' / mods.CAPABILITIES).write_text(text, encoding='utf-8')

    def states(self, index=(), lang='en'):
        catalog = json.loads((ROOT / 'installer' / 'text' / f'{lang}.json').read_text(encoding='utf-8'))
        cat = lambda key, **params: catalog[key].format(**params)
        return {r['id']: mods.state_text(cat, r) for r in mods.status(self.dest, list(index))}

    def test_a_mod_that_needs_a_capability_says_so(self):
        self.needy('needy', '{"id": "needy", "requires": ["globe", "tides"]}')
        self.needy('resting', '{"requires": ["globe"]}', on=False)
        self.needy('plain', '{"id": "plain", "requires": []}')
        self.needy('broken', '{"requires": "globe"}')
        # the game never ran (or a build from before capabilities.txt): what each needs, not whether the build has it
        self.assertEqual(self.states(), {
            'needy': 'On. Needs: globe, tides', 'resting': 'Off. Needs: globe', 'plain': 'On',
            'broken': 'On. The requires list in its mod.json is not a list of names'})
        # the game wrote what it registered: on but left out, in the words of the F1 Mods tab
        self.caps('# what the build registered\nglobe on\ntides off\n')
        self.assertEqual(self.states(), {
            'needy': 'On, not loaded: needs tides', 'resting': 'Off', 'plain': 'On',
            'broken': 'On, not loaded: the requires list in its mod.json is not a list of names'})
        self.caps('globe on\ntides on\n')
        self.assertEqual(self.states()['needy'], 'On')
        self.caps('# a build that registers none\n')
        self.assertEqual(self.states()['needy'], 'On, not loaded: needs globe, tides')

    def test_an_update_shows_under_the_requirement(self):
        self.needy('needy', '{"requires": ["globe"]}')
        (self.dest / 'mods' / 'needy' / 'library.ini').write_text('version = 1\n', encoding='utf-8')
        self.caps('globe off\n')
        entry = {'id': 'needy', 'name': 'Needy', 'kind': 'romfs', 'version': '2', 'url': 'https://example.invalid/a.zip'}
        self.assertEqual(self.states([entry])['needy'], 'On, not loaded: needs globe; Update available')

    def test_parts_say_what_they_need_on_their_own_rows(self):
        self.needy('isle.full', '{"requires": ["globe"]}')
        self.needy('isle.extra', '{}')
        self.caps('')
        entry = {'id': 'isle', 'name': 'Isle', 'kind': 'romfs', 'version': '',
                 'parts': [{'id': 'full', 'name': 'Full'}, {'id': 'extra', 'name': 'Extra'}]}
        row = mods.status(self.dest, [entry])[0]
        self.assertEqual({p['mid']: p['needs'] for p in row['parts']},
                         {'isle.full': {'names': 'globe', 'bad': False, 'known': True}, 'isle.extra': None})
        self.assertNotIn('needs', row)

    def test_a_mod_not_applied_at_the_last_start_says_why(self):
        # mods/mod-status.txt, written by the game at each look at the list (runtime/romfs_mods.c write_status)
        self.needy('whole', '{"all_or_nothing": true}')
        self.needy('old', '{"game_versions": ["1.0.1"]}')
        self.needy('fine', '{}')
        self.needy('resting', '{"all_or_nothing": true}', on=False)
        (self.dest / 'mods' / mods.STATUS_FILE).write_text(
            '# Written by xcx.exe\n'
            'whole\tnot applied\tall or nothing, and not all of it fits this game, so none of it is used: romfs/a.bin.xpatch: x\n'
            'old\tnot applied\tmade for game version 1.0.1; this game is 2.0.0\n'
            'fine\tapplied\t\n'
            'resting\tnot applied\tfrom when it was on\n', encoding='utf-8')
        states = self.states()
        self.assertEqual(states['whole'], 'On, not applied at the last start: all or nothing, and not all of it fits '
                                          'this game, so none of it is used: romfs/a.bin.xpatch: x')
        self.assertEqual(states['old'], 'On, not applied at the last start: made for game version 1.0.1; this game '
                                        'is 2.0.0')
        self.assertEqual((states['fine'], states['resting']), ('On', 'Off'))   # off: nothing the game said counts
        (self.dest / 'mods' / mods.STATUS_FILE).unlink()
        self.assertEqual(self.states()['whole'], 'On', 'the game never ran')

    def test_lua_mods_and_mods_without_mod_json_need_nothing(self):
        self.put('plain/romfs/x.bin', 'luamod/mod.ini')
        (self.dest / 'mods' / 'luamod' / 'mod.json').write_text('{"requires": ["globe"]}', encoding='utf-8')
        rows = {m['id']: m for m in mods.installed(self.dest)}
        self.assertIsNone(rows['plain']['needs'])
        self.assertNotIn('needs', rows['luamod'])   # the requirement check is the game-file mods' (romfs_mods.c)

    def test_a_capabilities_file_older_than_the_game_is_not_used(self):
        # the game rewrites it at each start: one older than the exe is from another build (an update not yet started,
        # or an older release that never writes it)
        self.needy('needy', '{"requires": ["globe"]}')
        self.caps('globe off\n')
        exe = self.dest / mods.GAME_EXE
        exe.write_bytes(b'x')
        caps = self.dest / 'mods' / mods.CAPABILITIES
        os.utime(caps, (exe.stat().st_mtime - 60,) * 2)
        self.assertEqual(self.states()['needy'], 'On. Needs: globe')
        os.utime(caps, (exe.stat().st_mtime + 60,) * 2)   # the game started since
        self.assertEqual(self.states()['needy'], 'On, not loaded: needs globe')

    def test_a_capabilities_file_from_the_future_is_not_used(self):
        # not one the game wrote at its last start, and it would stay newer than every exe installed after it
        self.needy('needy', '{"requires": ["globe"]}')
        self.caps('globe on\n')
        caps = self.dest / 'mods' / mods.CAPABILITIES
        os.utime(caps, (time.time() + 3600,) * 2)
        self.assertEqual(self.states()['needy'], 'On. Needs: globe')
        os.utime(caps, (time.time(),) * 2)
        self.assertEqual(self.states()['needy'], 'On')

    def test_only_regular_files_of_a_sane_size_are_read(self):
        # the window lists the mods whatever is in the files' places: nothing is opened that could block or fill memory
        self.needy('needy', '{"requires": ["globe"]}')
        root = self.dest / 'mods'
        caps = root / mods.CAPABILITIES
        line = b'globe on\n'
        caps.write_bytes(line + b'#' * (mods.CAPABILITIES_MAX - 1 - len(line)))
        self.assertEqual(mods.read_capabilities(root), {'globe': True})
        caps.write_bytes(line + b'#' * (mods.CAPABILITIES_MAX - len(line)))   # one byte more
        self.assertIsNone(mods.read_capabilities(root))
        self.assertEqual(self.states()['needy'], 'On. Needs: globe')
        manifest = root / 'needy' / 'mod.json'
        size = manifest.stat().st_size
        self.assertIsNotNone(mods.read_regular(manifest, size + 1))
        self.assertIsNone(mods.read_regular(manifest, size))   # the limit itself is too big, as in plat_file_read
        # a mod.json is read below plat_file_read's 1 GiB, and takes the memory of its own size, not of the limit
        tracemalloc.start()
        try:
            self.assertEqual(mods.requires_unmet(root / 'needy', {}), (1, ['globe']))
            self.assertLess(tracemalloc.get_traced_memory()[1], 4 << 20)
        finally:
            tracemalloc.stop()
        sized = lambda n: mock.patch.object(mods.os, 'stat', return_value=mock.Mock(st_mode=stat.S_IFREG, st_size=n))
        with mock.patch.object(mods, 'open', mock.mock_open(read_data=b'{"requires": ["globe"]}'), create=True) as opened:
            with sized((1 << 30) - 1):
                self.assertEqual(mods.requires_unmet(root / 'needy', {}), (1, ['globe']))
            opened.reset_mock()
            with sized(1 << 30):
                self.assertEqual(mods.requires_unmet(root / 'needy', {}), (0, []))
            opened.assert_not_called()
        special = [Path.mkdir] + ([os.mkfifo] if hasattr(os, 'mkfifo') else [])   # a folder; on Linux a FIFO too
        for make in special:
            for path in (caps, manifest):
                path.unlink()
                make(path)
            with mock.patch.object(mods, 'open', create=True) as opened:   # opening a FIFO would wait for a writer
                self.assertIsNone(mods.read_capabilities(root))
                self.assertEqual(mods.requires_unmet(root / 'needy', {}), (0, []))   # as a mod.json that is not there
                opened.assert_not_called()
            self.assertEqual(self.states()['needy'], 'On')
            for path in (caps, manifest):
                path.rmdir() if path.is_dir() else path.unlink()
                path.write_bytes(b'x')

    def test_the_capabilities_file_is_read_line_by_line(self):
        self.put('x/romfs/a.bin')
        self.assertIsNone(mods.read_capabilities(self.dest / 'mods'))
        self.caps('# comment\nglobe on\ntides off\nbroken\nmoon maybe\n\n')
        self.assertEqual(mods.read_capabilities(self.dest / 'mods'), {'globe': True, 'tides': False})

    def test_hand_placed_layouts(self):
        # #125: folders unpacked into mods/ as they come are moved to mods/<id>/romfs
        self.put(*HAND_PLACED)
        (self.dest / 'mods' / 'Keep Top' / 'mod.json').write_bytes(b'top')
        notes = []
        have = {m['id']: m for m in mods.installed(self.dest, notes)}
        self.assertEqual(sorted(have), ['good', 'keep-top', 'loader-mod', 'romfs-mod', 'romfs-mod-2', 'romfs-mod-3',
                                        'unburger-patch', 'uncensor'])
        self.assertEqual(self.files('unburger-patch'), ['bdat/a.bdat'])
        self.assertEqual(self.files('uncensor'), ['chr/b.wimdo'])
        self.assertEqual(self.files('loader-mod'), ['f.bin'])
        self.assertEqual(sorted(f for m in ('romfs-mod', 'romfs-mod-2', 'romfs-mod-3') for f in self.files(m)),
                         ['c.bin', 'd.bin', 'e.bin'])
        mods_dir = self.dest / 'mods'
        for rel in ('uncensor/mod.json', 'loader-mod/mod.json', 'loader-mod/cheats/EC4ED46BBC4A9EBB.txt',
                    'loader-mod/minimap/1_2.dds', 'loader-mod/mapscreen/1_2.dds',
                    'loader-mod/collectopedia/items/a.dds', 'loader-mod/card/cover.webp', 'loader-mod/collections/shelf.json',
                    'loader-mod/README.md', 'loader-mod/README.fr.md', 'loader-mod/README.zh-Hans.md',
                    'loader-mod/CHANGELOG.md', 'loader-mod/pictures/1.png',
                    'loader-mod/Loader Mod/README.example.md', 'romfs-mod-2/mod.json', 'good/mod.json'):
            self.assertTrue((mods_dir / rel).is_file(), rel)
        self.assertFalse((mods_dir / 'loader-mod' / 'Loader Mod' / 'mod.json').exists())
        self.assertEqual((mods_dir / 'keep-top' / 'mod.json').read_bytes(), b'top')
        self.assertTrue((mods_dir / 'keep-top' / 'Keep Top' / 'mod.json').is_file())
        self.assertLessEqual({'card', 'cheats', 'collections', 'collectopedia', 'mapscreen', 'minimap', 'mod.json'},
                             {q.name for q in (mods_dir / 'loader-mod').iterdir()})
        self.assertEqual(have['unburger-patch']['name'], 'Unburger Patch')
        self.assertFalse(have['unburger-patch']['enabled'])
        self.assertEqual(sorted(p['folder'] for i, p in notes if i == 'mods.moved'),
                         ['0100453019AA8000', 'Keep Top', 'Loader Mod', 'Unburger Patch', 'Uncensor', 'atmosphere',
                          'romfs'])
        # the next listing finds nothing to move, and the moved mod switches like any other
        again = []
        mods.installed(self.dest, again)
        self.assertEqual(again, [])
        mods.set_enabled(self.dest, 'unburger-patch', True)
        self.assertEqual((self.dest / 'mods' / 'romfs-enabled.txt').read_text(), 'unburger-patch\n')

    def own(self, mid, **ini):
        folder = self.dest / 'mods' / mid
        folder.mkdir(parents=True)
        (folder / 'mod.json').write_text('{"features": ["x"]}', encoding='utf-8')
        (folder / 'library.ini').write_text(''.join(f'{k} = {v}\n' for k, v in ini.items()), encoding='utf-8')

    def test_our_own_mods_folders(self):
        # The folders XCX Setup installs (installer/mod_folders.py): known by Setup's own list or the install's record,
        # never by mods/builtin-mods.txt
        self.own('target-lines', name='Target Lines', builtin=1, default='on')   # in this checkout's sources
        self.own('recorded', builtin=1)                                          # another release's, in the record
        self.own('a-copy', builtin=1)                                            # copied by hand: an ordinary mod
        from installer import state
        state.save(self.dest, {'format': 1, 'release': '9', 'steps': {'mods': {'folders': {'recorded': 'x', '../up': 'x'}}}})
        rows = {m['id']: m for m in mods.installed(self.dest)}
        self.assertEqual({i: (m['kind'], m['builtin'], m['enabled']) for i, m in rows.items()}, {
            'target-lines': ('romfs', True, False),   # off: the game applies the default, Setup doesn't
            'recorded': ('romfs', True, False),
            'a-copy': ('romfs', False, False)})
        for mid in ('target-lines', 'recorded'):
            with self.assertRaises(mods.ModError) as e:
                mods.remove(self.dest, mid)
            self.assertEqual(e.exception.id, 'mods.builtin')
        mods.set_enabled(self.dest, 'target-lines', True)
        self.assertEqual((self.dest / 'mods/romfs-enabled.txt').read_text(), 'target-lines\n')
        mods.remove(self.dest, 'a-copy')
        self.assertFalse((self.dest / 'mods/builtin-mods.txt').exists())

    def test_somebody_elses_mod_under_one_of_our_ids(self):
        self.own('target-lines', name='Theirs')
        self.assertFalse(mods.installed(self.dest)[0]['builtin'])
        mods.remove(self.dest, 'target-lines')   # theirs: removed like any other
        self.assertFalse((self.dest / 'mods/target-lines').exists())

    def test_an_archive_named_like_our_mod_gets_an_id_of_its_own(self):
        self.own('target-lines', name='Target Lines', builtin=1)
        z = Path(self.tmp.name) / 'Target Lines.zip'
        with zipfile.ZipFile(z, 'w') as f:
            f.writestr('romfs/bdat/x.bdat', 'x')
        self.assertEqual(mods.add_archive(self.dest, z), 'target-lines-2')
        self.assertTrue((self.dest / 'mods/target-lines/mod.json').is_file())

    def test_an_archive_never_takes_the_id_of_a_missing_folder_of_ours(self):
        z = Path(self.tmp.name) / 'Target Lines.zip'
        with zipfile.ZipFile(z, 'w') as f:
            f.writestr('romfs/bdat/x.bdat', 'x')
        self.assertEqual(mods.add_archive(self.dest, z), 'target-lines-2')   # our folder isn't there; Setup puts it back
        self.assertFalse((self.dest / 'mods/target-lines').exists())
        self.own('target-lines', name='Theirs')   # nor while somebody else's has it, which stays an ordinary mod
        self.assertEqual(mods.add_archive(self.dest, z), 'target-lines-3')
        for step in ('foreign', 'missing'):
            staged = Path(self.tmp.name) / 'staged'
            staged.mkdir(exist_ok=True)
            for put in (lambda: mods.place(self.dest / 'mods', 'target-lines', staged),
                        lambda: mods.add_archive(self.dest, z, 'target-lines')):
                with self.assertRaises(mods.ModError) as e:
                    put()
                self.assertEqual(e.exception.id, 'mods.id_builtin')
            if step == 'foreign':
                self.assertFalse({m['id']: m for m in mods.installed(self.dest)}['target-lines']['builtin'])
                mods.remove(self.dest, 'target-lines')
        self.assertFalse((self.dest / 'mods/target-lines').exists())

    def test_a_device_name_is_no_id(self):
        from installer import mod_folders
        names = ('con', 'nul', 'aux', 'prn', 'com1', 'com9', 'lpt1', 'lpt9', 'com0', 'con.x', 'nul.tar.gz', 'com1.zip')
        for name in names:
            self.assertFalse(mod_folders.valid_id(name), name)
            self.assertEqual(mods.slug(name.upper()), 'mod-' + name)
        for name in ('cons', 'console', 'com', 'com10', 'comx', 'lpt', 'a.con', 'nul-x', 'mod-con'):
            self.assertTrue(mod_folders.valid_id(name), name)
            self.assertEqual(mods.slug(name), name)

    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
    def test_the_game_tells_our_folder_from_another(self):
        # runtime/mod_library.c, scan_entry: ours, and whether it has game files
        exe = self.scan_exe()
        self.own('ours', builtin=1)
        self.own('other')
        for romfs in (False, True):
            if romfs:
                (self.dest / 'mods/ours/romfs').mkdir()
            out = subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(self.dest / 'mods'), XCX_MOD_SCAN_OURS='ours'),
                                 capture_output=True, text=True, encoding='utf-8', check=True).stdout.splitlines()
            self.assertEqual([line for line in out if line.startswith('ours ')], [f'ours ours, no files {int(not romfs)}'])

    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
    def test_the_game_names_a_folder_past_a_device(self):
        exe = self.scan_exe()
        self.put('-Con/romfs/x.bin', '-Lpt1.x/romfs/x.bin')
        game = Path(self.tmp.name) / 'game'
        shutil.copytree(self.dest / 'mods', game)
        subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(game)), capture_output=True, check=True)
        self.assertEqual(sorted(m['id'] for m in mods.installed(self.dest)), ['mod-con', 'mod-lpt1.x'])
        self.assertEqual(sorted(p.name for p in game.iterdir() if (p / 'romfs').is_dir()), ['mod-con', 'mod-lpt1.x'])

    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
    def test_a_folder_by_hand_never_takes_our_id(self):
        exe = self.scan_exe()
        self.put('Target Lines/romfs/x.bin')   # our folder is missing: Setup puts it back under target-lines
        game = Path(self.tmp.name) / 'game'
        shutil.copytree(self.dest / 'mods', game)
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_SCAN_INSTALL='target-lines')
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8', check=True).stdout.splitlines()
        self.assertEqual([m['id'] for m in mods.installed(self.dest)], ['target-lines-2'])
        self.assertEqual([p.name for p in game.iterdir() if (p / 'romfs').is_dir()], ['target-lines-2'])
        self.assertIn('install 0 target-lines comes with XCX Recomp and is not installed from the library.', out)

    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
    def test_a_folder_named_after_a_device_says_so(self):
        exe = self.scan_exe()
        try:
            self.put('aux.tweaks/mod.ini', 'Nul.data/mod.json')
        except OSError:
            self.skipTest('this Windows makes no such folder')
        (self.dest / 'mods/Nul.data/mod.json').write_text('{"features": ["x"]}', encoding='utf-8')
        if sorted(p.name for p in (self.dest / 'mods').iterdir()) != ['Nul.data', 'aux.tweaks']:
            self.skipTest('this Windows makes no such folder')
        notes = []
        self.assertEqual(mods.installed(self.dest, notes), [])
        self.assertEqual(sorted((i, p['folder']) for i, p in notes), [('mods.skip_device_name', 'Nul.data'), ('mods.skip_device_name', 'aux.tweaks')])
        out = subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(self.dest / 'mods')), capture_output=True, text=True,
                             encoding='utf-8', check=True).stdout.splitlines()
        self.assertEqual(len([line for line in out if line.startswith('note ') and 'for a device' in line]), 2, out)
        self.assertFalse([line for line in out if line.startswith('row ')])

    def test_root_lists_agree(self):
        # what the game reads from a mod's own folder: one list in Setup, the same one in the game's normalise and zip
        text = (ROOT / 'runtime' / 'mod_zip.h').read_text(encoding='utf-8')
        body = re.search(r'MOD_ROOT\[\] = \{(.*?)\};', text, re.S).group(1)
        self.assertEqual(tuple(re.findall(r'"([^"]*)"', body)), mods.mod_layout.MOD_ROOT)
        body = re.search(r'MOD_ZIP_BESIDE\[\] = \{(.*?)\};', text, re.S).group(1)
        self.assertEqual(tuple(re.findall(r'"([^"]*)"', body)), mods.mod_layout.ZIP_BESIDE)
        for name in mods.mod_layout.ZIP_BESIDE + ('romfs/',):   # nothing comes from both the library and the zip
            self.assertFalse(mods.package_name(name + 'a.png', 3) or mods.package_name(name + 'en.json', 3))

    def test_failed_lift_is_retried(self):
        # mod.json can't be moved (held open): the folder stays as it was, the note says so, and the next listing
        # moves it all, under the folder's name
        self.put('Region Mod/v2/romfs/bdat/a.bdat', 'Region Mod/v2/mod.json')
        real = os.replace

        def held(src, dst):
            if Path(src).name == 'mod.json':
                raise PermissionError(32, 'in use', str(src))
            return real(src, dst)
        mods.os.replace = held
        try:
            notes = []
            mods.installed(self.dest, notes)
        finally:
            mods.os.replace = real
        self.assertEqual([i for i, _ in notes], ['mods.skip_move_failed'])
        self.assertTrue((self.dest / 'mods' / 'Region Mod' / 'v2' / 'romfs' / 'bdat' / 'a.bdat').is_file())
        self.assertFalse((self.dest / 'mods' / 'region-mod').exists())
        notes = []
        rows = mods.installed(self.dest, notes)
        self.assertEqual([(m['id'], m['name']) for m in rows], [('region-mod', 'Region Mod')])   # the name is kept
        self.assertEqual([i for i, _ in notes], ['mods.moved'])
        folder = self.dest / 'mods' / 'region-mod'
        self.assertTrue((folder / 'mod.json').is_file())
        self.assertEqual(self.files('region-mod'), ['bdat/a.bdat'])

    def test_hand_placed_skips(self):
        self.put(*NOT_MODS)
        notes = []
        self.assertEqual(mods.installed(self.dest, notes), [])
        self.assertEqual(sorted((i, p['folder']) for i, p in notes),
                         [('mods.skip_lua_name', 'Lua Mod'), ('mods.skip_no_romfs', 'Readme Only'),
                          ('mods.skip_other_game', 'Other'), ('mods.skip_two_romfs', 'Two'), ('mods.skip_zip', 'mod.zip')])
        self.assertTrue((self.dest / 'mods' / 'Two' / 'a' / 'romfs' / 'x').is_file())   # left as it was

    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64)')
    def scan_exe(self):
        """tests/mod_library_scan.c built against runtime/mod_library.c (through romfs_mods.c's include of it)."""
        exe = Path(self.tmp.name) / 'mod_library_scan.exe'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        rt = ROOT / 'runtime'
        # romfs_mods.c asks runtime/mod_ids.c for a mod's zone numbers when it has a gimmick folder; the scan's mods
        # have none, so a stub that hands out no numbers stands in for mod_ids.c and its BDAT dependencies
        ids_stub = Path(self.tmp.name) / 'mod_ids_stub.c'
        ids_stub.write_text('#include <stddef.h>\n#include "mod_ids.h"\n'
                            'BdatId *mod_ids_of(const char *mod, int *n) { (void)mod; *n = 0; return NULL; }\n')
        stub = [str(ids_stub)]
        if os.name != 'nt':
            # sha256.c asks __builtin_cpu_supports("sha"), which Ubuntu 24.04's clang 18 doesn't know ("invalid cpu
            # feature string"); the release builds with its own newer clang. The scan needs no SHA instructions, so it takes the C path.
            stub += ['-D__builtin_cpu_supports(feature)=0']
        subprocess.run([clang(), '-O1', '-w', '-std=gnu11', f'-I{rt}', f'-I{rt / "platform"}', *stub,
                        str(ROOT / 'tests/mod_library_scan.c'), str(rt / 'romfs_mods.c'), '-DFILE_PATCH_NO_SERVE',
                        str(rt / 'file_patch.c'), str(rt / f'platform/{plat}.c'),
                        str(rt / 'platform/common.c'), str(rt / 'sha256.c'), *libs, '-o', str(exe)], check=True)
        return exe

    def test_index_parts_names(self):
        # runtime/mod_library.c, parts(): an entry in parts keeps its parts' names, without the entry's own name in
        # front, the part that holds the others left out, in the index's order; cut at a whole name with "..."
        exe = self.scan_exe()
        index = Path(self.tmp.name) / 'index-3.json'
        part = lambda id_, name, **more: dict(id=id_, name=name, page='https://example.invalid', size=1, **more)
        many = [part('p%d' % i, 'Tweaks mod: A rather long part name number %d' % i) for i in range(12)]
        index.write_text(json.dumps({'format': 3, 'mods': [
            dict(id='tweaks', kind='romfs', name='Tweaks mod', author='bob', version='1', download='manual',
                 homepage='https://example.invalid', parts=[
                     part('all', 'All tweaks', includes=['probe', 'missions']), part('probe', 'Probe tweak', includes=[]),
                     part('noname', ''), part('missions', 'Tweaks mod: Earlier missions')]),
            dict(id='plain', kind='romfs', name='Plain', author='bob', version='1', homepage='https://example.invalid',
                 archive='rar'),
            dict(id='many', kind='romfs', name='Tweaks mod', author='bob', version='1',
                 homepage='https://example.invalid', parts=many),
        ]}), encoding='utf-8')
        game = Path(self.tmp.name) / 'game'
        game.mkdir()
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_PARSE3=str(index))
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                             check=True).stdout.splitlines()
        self.assertIn('parsed 3', out)
        self.assertIn('parts tweaks|Probe tweak, noname, Earlier missions', out)
        self.assertIn('parts plain|', out)
        long = [line for line in out if line.startswith('parts many|')][0][11:]
        self.assertTrue(long.endswith(', A rather long part name number 5...') or long.endswith('...'), long)
        self.assertLess(len(long), 400)
        self.assertFalse(long.endswith(',...'))

    def test_index_texts_are_what_they_look_like(self):
        # runtime/text_clean.h: a name, an author or a file of the list is one line, without the characters that show nothing
        # and turn the writing direction around; a description keeps its line breaks. Other scripts, accents, joiners and
        # emoji stay as they are
        exe = self.scan_exe()
        index = Path(self.tmp.name) / 'index-3.json'
        good = ['\u6a21\u7ec4\uff1a\u96ea', '\u30bc\u30ce\u30d6\u30ec\u30a4\u30c9', 'Jos\u00e9 \u00c5\u00df \u0141ukasz', 'Jose\u0301',
                '\u05e9\u05dc\u05d5\u05dd', '\u0928\u094d\u200d', '\U0001f468\u200d\U0001f680', '\u2014 \u201cx\u201d \u2026 \u20ac']
        part = lambda id_, name, file, desc='': dict(id=id_, name=name, file=file, description=desc, page='https://example.invalid/p', size=1, sha256='a' * 64)
        index.write_text(json.dumps({'format': 3, 'mods': [
            dict(id='bad', kind='romfs', name='Two\nLines \u202etxt.exe\u202c', author='car\u2066ol\u2069\tx\u0085y\u2028z', version='1\x7f.\u009b2\x01',
                 description='One\u202e\n\nTwo\u2029', download='manual', homepage='https://example.invalid',
                 parts=[part('a', 'P\u202darts\r', 'mod\u202egpj.zip', 'x\n\u202by'), part('b', *good[:2])]),
            *(dict(id='good%d' % i, kind='romfs', name=n, author=n, version='1', homepage='https://example.invalid', download='manual')
              for i, n in enumerate(good)),
        ]}), encoding='utf-8')
        game = Path(self.tmp.name) / 'game'
        game.mkdir()
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_PARSE3=str(index))
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                             check=True).stdout.split('\n')
        texts = [line[6:] for line in out if line.startswith('texts ')]
        self.assertEqual(texts[0], '|'.join(['bad', 'Two Lines txt.exe', 'carol x y z', '1.2', 'One//Two ', 'Parts ', 'modgpj.zip', 'x/y',
                                             *good[:2], '']))
        self.assertEqual([t.split('|')[1:3] for t in texts[1:]], [[n, n] for n in good])

    def served(self, folder, script=' '):
        """The game's reading of the library itself, whose address stands for folder: the lines it prints."""
        game = Path(self.tmp.name) / 'served-game'
        game.mkdir(exist_ok=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith('XCX_MOD')}
        env.update(XCX_MOD_DIR=str(game), XCX_TEST_SERVE=str(folder), XCX_MODLIB_SCRIPT=script)
        return subprocess.run([str(self.scan_exe())], env=env, capture_output=True, text=True, encoding='utf-8',
                              check=True).stdout.splitlines()

    def long_site(self):
        """A library with as many entries as the Mods tab lists, each with the longest page: about 32 MB."""
        page = {'card': {'points': ['x' * 65000]}}
        entries = [dict(id='m%03d' % i, kind='romfs', name='M', version='1', author='a', url='https://example.invalid/x.zip',
                        sha256='0' * 64, size=1, install=1, needs=[], about=page) for i in range(512)]
        site = Path(self.tmp.name) / 'site'
        site.mkdir()
        for name, fmt, mods_ in (('index-4.json', 4, entries), ('index-3.json', 3, []), ('index.json', 2, entries[:1])):
            (site / name).write_text(json.dumps({'format': fmt, 'mods': mods_}), encoding='utf-8')
        self.assertGreater((site / 'index-4.json').stat().st_size, 24 << 20)
        return site

    def test_a_long_list_is_read(self):
        out = self.served(self.long_site())   # not index.json, which has one
        self.assertEqual(len([l for l in out if l.startswith('entry ')]), 512)

    def later_entries(self):
        """Entries whose "install" is a later way's, which may spell the kind and the files differently, and three others."""
        base = dict(name='N', version='2', author='a', description='d', homepage='https://example.invalid', needs=[])
        return [
            dict(base, id='kind', kind='shader-pack', install=4),
            dict(base, id='files', kind='lua', install=4, path='mods/files',
                 files=[{'name': 'native/a.dll', 'size': 1, 'sha256': '0' * 64}]),
            dict(base, id='shapes', kind=5, install=4, files=['a', 5, {'name': 1, 'sha256': []}], parts=7, needs={'a': 1},
                 pictures={'path': 'links/a', 'cover': 5, 'gallery': ['x']}, gamefiles=False, about='x', size='big'),
            dict(base, id='word', kind='romfs', install='4'), dict(base, id='half', kind='romfs', install=1.5),
            dict(base, id='Bad Id', kind='shader-pack', install=4), dict(base, id='now', kind='shader-pack', install=1),
            dict(base, id='also-now', kind='shader-pack', install=3),
            self.hosted('good', {'mod.ini': b'x', 'main.lua': b'x'})[0]]

    def test_what_a_mod_says_of_itself_comes_from_regular_files(self):
        folder = self.dest / 'mods' / 'said'
        folder.mkdir(parents=True)
        nothing = {'name': '', 'author': '', 'version': ''}
        for name, text in (('mod.ini', 'name = Ini'), ('mod.json', '{"name": "Json"}')):
            (folder / name).write_text(text, encoding='utf-8')
            fifo = mock.Mock(st_mode=stat.S_IFIFO, st_size=0)
            with mock.patch.object(mods.os, 'stat', return_value=fifo):   # opening one would wait for a writer
                self.assertEqual(mods.manifest_says(folder), nothing)
        self.assertEqual(mods.manifest_says(folder)['name'], 'Json')
        (folder / 'mod.json').write_bytes(b' ' * (1 << 20) + b'{}')   # too big to be one: its mod.ini, as in the game
        self.assertEqual(mods.manifest_says(folder)['name'], 'Ini')
        (folder / 'mod.json').write_bytes(b'{"name": "Json"')         # not JSON: nothing
        self.assertEqual(mods.manifest_says(folder), nothing)

    def setup_index(self):
        with mock.patch.dict(os.environ, XCX_MOD_TEST_FILES='1'):
            return {e['id']: e for e in mods.fetch_index(str(self.lib / 'index-4.json'))}

    def write_library(self, entries, files=None):
        self.lib = Path(self.tmp.name) / 'lib'
        for name, data in (files or {}).items():
            path = self.lib / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.lib.mkdir(exist_ok=True)
        (self.lib / 'index-4.json').write_text(json.dumps({'format': 4, 'mods': entries}), encoding='utf-8')
        return self.setup_index()

    def setup_installs(self, entry):
        with mock.patch.dict(os.environ, XCX_MOD_TEST_FILES='1'):
            return mods.install(self.dest, entry)

    def test_setup_reads_a_long_list(self):
        site = self.long_site()
        with mock.patch.object(mods, 'opener', lambda url: open(site / url.rsplit('/', 1)[1], 'rb')):
            self.assertEqual(len(mods.fetch_index()), 512)
            with mock.patch.object(mods, 'INDEX_MAX', 1 << 20), self.assertRaises(mods.ModError) as e:
                mods.fetch_index()
        self.assertIn('larger than 1 MB', e.exception.params['detail'])
        text = (ROOT / 'runtime/mod_library.c').read_text(encoding='utf-8')
        self.assertIn(f'#define INDEX_MAX ({mods.INDEX_MAX >> 20}u << 20)', text)   # one limit in both

    def test_setup_lists_an_entry_of_a_later_way(self):
        index = self.write_library(self.later_entries())
        self.assertEqual(list(index), ['kind', 'files', 'shapes', 'word', 'half', 'good'])
        cat = lambda i, **k: mods.english_catalog()[i].format(**k)
        states = {r['id']: mods.state_text(cat, r) for r in mods.status(self.dest, index.values())}
        newer = 'Not installed. Needs a newer XCX Recomp'
        self.assertEqual(states, dict({i: newer for i in index}, good='Not installed'))
        for mid in ('kind', 'shapes'):
            with self.assertRaises(mods.ModError) as e:
                self.setup_installs(index[mid])
            self.assertEqual(e.exception.id, 'mods.needs_newer')

    def test_setup_installs_whole_mods_from_the_library(self):
        # a hosted mod with its page's files in folders, one of only a mod.json, and one whose mod.json names the script
        full, a = self.hosted('full', {'mod.ini': self.INI % b'full', 'main.lua': b'x=1', 'info.ini': b'license=MIT\n',
                                       'pictures/a/cover.jpg': b'jpg', 'README.zh-Hans.md': b'r'},
                              about={'card': {'text': {'ru': {'tagline': 'Мод.'}, 'de': 5}}})
        rules, b = self.hosted('rules', {'mod.json': b'{"id": "rules", "logic": {}}'}, kind='romfs')
        script, c = self.hosted('script', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1'})
        index = self.write_library([full, rules, script], {**a, **b, **c})
        self.assertEqual(index['full']['descriptions'], {'ru': 'Мод.'})
        for mid in index:
            self.setup_installs(index[mid])
            mods.set_enabled(self.dest, mid, True)
        root = self.dest / 'mods'
        for name, data in {**a, **b, **c}.items():
            self.assertEqual((root / name[5:]).read_bytes(), data)
        lists = lambda: tuple(sorted(mods.read_list(root / f)) for f in ('enabled.txt', 'romfs-enabled.txt', 'catalog.txt'))
        self.assertEqual(lists(), (['full', 'script'], ['rules', 'script'], ['full', 'script']))
        self.assertEqual({r['id']: (r['kind'], r['enabled'], r['update']) for r in mods.status(self.dest, index.values())},
                         {'full': ('lua', True, False), 'rules': ('romfs', True, False), 'script': ('lua', True, False)})
        # in another form after an update: still on, in the right lists
        full2, a = self.hosted('full', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1'})
        script2, c = self.hosted('script', {'mod.json': b'{"logic": {}}'}, kind='romfs')
        index = self.write_library([full2, script2], {**a, **c})
        for mid in index:
            self.setup_installs(index[mid])
        self.assertEqual(lists()[:2], (['full'], ['full', 'rules', 'script']))
        self.assertFalse((root / 'full' / 'pictures').exists())
        for mid in ('full', 'rules', 'script'):
            mods.remove(self.dest, mid)
        self.assertEqual(lists(), ([], [], []))

    def test_setup_keeps_the_address_of_a_download_by_hand(self):
        # "page" is where the player downloads the file, "about" the mod's page in the catalog
        index = self.write_library([dict(
            id='hand', kind='romfs', name='H', version='1', author='a', description='d', homepage='https://example.invalid',
            download='manual', page='https://example.invalid/files', file='h.zip', sha256='1' * 64, size=1, install=1, needs=[],
            about={'card': {'text': {'de': {'tagline': 'Von Hand.'}}}})])
        self.assertEqual([p['page'] for p in mods.parts_of(index['hand'])], ['https://example.invalid/files'])
        self.assertEqual(index['hand']['descriptions'], {'de': 'Von Hand.'})
        self.assertEqual([mods.site_of(a) for a in ('https://www.example.invalid/files', 'https://[bad', None)],
                         ['example.invalid', '', ''])

    def test_setup_leaves_what_the_game_lacks(self):
        ok, a = self.hosted('ok', {'mod.json': b'{"logic": {}}'}, kind='romfs')
        ok['needs'] = ['mod-rules']
        needy, later = dict(ok, id='needy', path='mods/needy', needs=['mod-rules', 'globe']), dict(ok, id='later', path='mods/later', install=4)
        index = self.write_library([ok, needy, later], a)
        cat = lambda i, **k: mods.english_catalog()[i].format(**k)
        states = lambda: {r['id']: mods.state_text(cat, r) for r in mods.status(self.dest, index.values())}
        self.assertEqual(states(), {'ok': 'Not installed', 'needy': 'Not installed',   # the game never ran: not known
                                    'later': 'Not installed. Needs a newer XCX Recomp'})
        (self.dest / 'mods').mkdir()
        self.caps('mod-rules on\nglobe off\n')
        self.assertEqual(states()['needy'], 'Not installed. Needs: globe')
        for mid, why in (('needy', 'mods.lacks'), ('later', 'mods.needs_newer')):
            with self.assertRaises(mods.ModError) as e:
                self.setup_installs(index[mid])
            self.assertEqual(e.exception.id, why)
        self.setup_installs(index['ok'])
        self.assertEqual(states()['ok'], 'Off')
        self.assertEqual([p.name for p in (self.dest / 'mods').iterdir() if p.is_dir()], ['ok'])
        # an update that can't be installed says why, on or off
        for more, why in (({'needs': ['mod-rules', 'globe']}, 'Needs: globe'), ({'install': 4}, 'Needs a newer XCX Recomp')):
            index = self.write_library([dict(ok, version='2.0.0', **more)], a)
            for on in (True, False):
                mods.set_enabled(self.dest, 'ok', on)
                self.assertEqual(states()['ok'], 'Update available. ' + why)
            with self.assertRaises(mods.ModError):
                self.setup_installs(index['ok'])
        index = self.write_library([dict(ok, needs=['mod-rules', 'globe'])], a)
        self.assertEqual(states()['ok'], 'Off')   # no update: what the library's version needs is no matter
        row = dict(installed=True, enabled=False, update=True, lacks=['globe'], needs={'known': True, 'bad': False, 'names': 'globe'})
        self.assertEqual(mods.state_text(cat, row), 'Update available. Needs: globe')   # once
        self.assertEqual(mods.state_text(cat, dict(row, enabled=True)),
                         'On, not loaded: needs globe; Update available. Needs: globe')

    def test_the_parts_of_an_entry_say_what_the_game_lacks(self):
        self.put('set.one/romfs/x.bin')
        self.caps('globe off\n')
        entry = {'id': 'set', 'kind': 'romfs', 'name': 'Set', 'version': '2', 'wants': ['globe'], 'parts': [
            {'id': p, 'name': p, 'url': 'https://example.invalid/' + p, 'sha256': '0' * 64, 'size': 1} for p in ('one', 'two')]}
        cat = lambda i, **k: mods.english_catalog()[i].format(**k)
        mods.write_info(self.dest / 'mods/set.one', 'romfs', 'Set: one', 'a', '1', 'library')
        row, = mods.status(self.dest, [entry])
        self.assertEqual([mods.state_text(cat, p) for p in row['parts']],
                         ['Update available. Needs: globe', 'Not installed. Needs: globe'])

    def test_parts_the_fresh_list_has_no_more_are_no_success(self):
        def entry(version, *ids):
            return {'id': 'set', 'kind': 'romfs', 'name': 'Set', 'version': version, 'parts': [
                {'id': p, 'name': p, 'url': 'https://example.invalid/' + p, 'sha256': version * 64, 'size': 1} for p in ids]}
        got = []

        def download(url, *_a):
            got.append(url[-3:])
            raise mods.ModError('mods.download_mismatch')
        with mock.patch.object(mods, 'download', download):
            for fresh, missing in ((('uno', 'due'), 'set.one'), (('two',), 'set.one'), ((), 'set.one')):
                got.clear()
                with self.assertRaises(mods.ModError) as e:
                    mods.install(self.dest, entry('1', 'one', 'two'), parts=['one'], refetch=lambda: [entry('2', *fresh)])
                self.assertEqual((e.exception.id, e.exception.params, got), ('mods.not_in_library', {'id': missing}, ['one']))
            with self.assertRaises(mods.ModError) as e:   # one of two is still there: nothing is installed by halves
                mods.install(self.dest, entry('1', 'one', 'two'), parts=['one', 'two'], refetch=lambda: [entry('2', 'two')])
            self.assertEqual((e.exception.id, e.exception.params['id']), ('mods.not_in_library', 'set.one'))

    def test_setup_refuses_a_file_that_is_not_what_the_list_says(self):
        base = {'mod.ini': b'x', 'main.lua': b'x'}
        # a manifest that is not what the list says, and a file that is not the one it lists
        lie, a = self.hosted('lie', {'mod.json': b'{"script": "main.lua"}'}, kind='romfs')
        changed, b = self.hosted('changed', base)
        b['mods/changed/main.lua'] = b'y'
        index = self.write_library([lie, changed], {**a, **b})
        for mid, why in (('lie', 'mods.index_format'), ('changed', 'mods.download_mismatch')):
            with self.assertRaises(mods.ModError) as e:
                self.setup_installs(index[mid])
            self.assertEqual(e.exception.id, why)
            self.assertFalse((self.dest / 'mods' / mid).exists())

    def test_an_entry_of_a_later_way_is_listed(self):
        out = self.library(self.later_entries(), 'install kind')
        self.assertEqual([l for l in out if l.startswith('entry ')], [
            'entry kind romfs 0 install||0', 'entry files lua 0 install||0', 'entry shapes romfs 0 install||0',
            'entry word romfs 0 install||0', 'entry half romfs 0 install||0', 'entry good lua 0 ||0'])
        # of a kind this build doesn't know, the page doesn't claim it changes game files
        self.assertEqual([l for l in out if l.startswith('nofiles ')], ['nofiles kind', 'nofiles shapes'])
        self.assertTrue([l for l in out if l.startswith('message 1') and 'needs a newer' in l], out)

    def test_an_installed_mod_keeps_its_kind_when_an_update_changes_it(self):
        old, a = self.hosted('form', {'mod.ini': self.INI % b'form', 'main.lua': b'x=1'})
        self.library([old], 'install form;on form', files=a)
        out = self.library([dict(old, version='2', kind='shader-pack', install=4)], 'off form;on form;install form')
        self.assertIn('after form lua 1 1', out)
        game = Path(self.tmp.name) / 'game'
        self.assertEqual((game / 'enabled.txt').read_text().split(), ['form'])
        self.assertFalse((game / 'romfs-enabled.txt').exists() and (game / 'romfs-enabled.txt').read_text().split())

    def library(self, entries, script='', game=None, files=None, fmt=4):
        """The game's reading of an index-4.json with these entries, and its install steps: the lines it prints."""
        if not hasattr(self, 'lib'):
            self.lib, self.lib_exe = Path(self.tmp.name) / 'lib', self.scan_exe()
        for name, data in (files or {}).items():
            path = self.lib / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        self.lib.mkdir(exist_ok=True)
        (self.lib / 'index-4.json').write_text(json.dumps({'format': fmt, 'mods': entries}), encoding='utf-8')
        game = game or Path(self.tmp.name) / 'game'
        game.mkdir(exist_ok=True)
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_INDEX=str(self.lib / 'index-4.json'),
                   XCX_MOD_TEST_FILES='1', XCX_MODLIB_SCRIPT=script or ' ')
        return subprocess.run([str(self.lib_exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                              check=True).stdout.splitlines()

    INSTALLED, UPDATED, REMOVED, FAILED = 1, 2, 3, 4
    (NONE, OFFLINE, CHECKSUM, SPACE, IN_USE, NEEDS_GAME, NOT_LISTED, OTHER_SITE, LIST_TOO_NEW, KEPT_YOURS, SAME_ID, BAD_FILE,
     CANT_WRITE, LUA_LIMIT, OTHER, STOPPED, FILES_LIMIT, COOP_ROOM, SCRIPT) = range(19)

    def last(self, entries, script, **env):
        """[(id, outcome, reason)] after each step of script, the steps run on their own library."""
        with mock.patch.dict(os.environ, env):
            out = self.library(entries, script)
        return [(i, int(o), int(r)) for i, o, r in (line.split()[1:] for line in out if line.startswith('last '))]

    def test_a_linked_zip_whose_mod_json_names_a_program(self):
        """Not installed without it (mod_zip_test.py has the scripts found by their names). Here the lines mod_library_scan.c reads instead of a zip."""
        game = {'romfs/bdat/a.bdat': b'x'}
        for i, (card, said) in enumerate(((b'{}', (self.INSTALLED, self.NONE)), (b'{"script": "gone.lua"}', (self.FAILED, self.SCRIPT)),
                                          (b'{"draw": "a.wasm"}', (self.FAILED, self.SCRIPT)), (b'{"menu": {"screen": "a.wasm"}}', (self.FAILED, self.SCRIPT)))):
            data = b''.join(b'%d %s\n' % (len(d), n.encode()) + d for n, d in {**game, 'mod.json': card}.items())
            path = Path(self.tmp.name) / f'z{i}.zip'
            path.write_bytes(data)
            e = dict(id=f'z{i}', kind='romfs', name='Z', author='a', version='1', homepage='https://example.invalid', url='file:' + path.as_posix(),
                     size=len(data), sha256=hashlib.sha256(data).hexdigest(), install=1, needs=[])
            with self.subTest(card):
                self.assertEqual(self.last([e], f'install z{i}'), [(f'z{i}', *said)])
                self.assertEqual((Path(self.tmp.name) / 'game' / f'z{i}').exists(), said[0] == self.INSTALLED)

    def test_the_header_numbers_the_reasons_as_these_tests_do(self):
        text = (ROOT / 'runtime' / 'mod_library.h').read_text(encoding='utf-8')
        names = re.findall(r'MODLIB_WHY_(\w+)(?: = 0)?,? *(?://.*)?\n', text[text.index('MODLIB_WHY_NONE = 0'):text.index('};', text.index('MODLIB_WHY_NONE = 0'))])
        self.assertEqual([getattr(self, n) for n in names], list(range(19)))

    def test_why_an_install_failed(self):
        good, files = self.hosted('good', {'mod.ini': self.INI % b'good', 'main.lua': b'x=1'})
        gone, _ = self.hosted('gone', {'mod.ini': b'x', 'main.lua': b'x'})
        wrong, more = self.hosted('wrong', {'mod.ini': self.INI % b'wrong', 'main.lua': b'x=1'})
        files.update(more)
        files['mods/wrong/main.lua'] = b'x=2'
        kind, more = self.hosted('kind', {'mod.json': b'{}', 'main.lua': b'x=1'})
        files.update(more)
        self.library([], files=files)   # writes them
        page = dict(id='page', kind='romfs', name='Page', author='a', version='1', homepage='https://example.invalid',
                    download='manual', parts=[])
        zipped = dict(id='zipped', kind='romfs', name='Zipped', version='1', author='a', install=1, needs=[], size=3,
                      url='file:' + (self.lib / 'a.zip').as_posix(), sha256=hashlib.sha256(b'zip').hexdigest())
        (self.lib / 'a.zip').write_bytes(b'zip')
        later = dict(self.hosted('later', {'mod.ini': b'x', 'main.lua': b'x'})[0], needs=['from-the-future'])
        entries = [good, gone, wrong, kind, page, zipped, later]
        F = self.FAILED
        self.assertEqual(self.last(entries, 'install gone;install wrong;install kind;install zipped;install later;install page;'
                                            'install nobody;install good;install good;remove good;remove good'), [
            ('gone', F, self.OFFLINE), ('wrong', F, self.CHECKSUM), ('kind', F, self.BAD_FILE), ('zipped', F, self.BAD_FILE),
            ('later', F, self.NEEDS_GAME), ('page', F, self.OTHER_SITE), ('nobody', F, self.NOT_LISTED),
            ('good', self.INSTALLED, self.NONE), ('good', self.UPDATED, self.NONE), ('good', self.REMOVED, self.NONE),
            ('good', F, self.OTHER)])
        # a write that fails: a full disk, or another reason
        self.assertEqual(self.last(entries, 'install good', XCX_TEST_BREAK='full:main.lua', XCX_TEST_FREE='1000'),
                         [('good', F, self.SPACE)])
        self.assertEqual(self.last(entries, 'install good', XCX_TEST_BREAK='full:main.lua', XCX_TEST_FREE='99000000000'),
                         [('good', F, self.CANT_WRITE)])
        # the folder can't be put in place, or the one there can't be moved: held, or for no known reason
        room = {'XCX_TEST_FREE': '99000000000'}
        self.assertEqual(self.last(entries, 'install good', XCX_TEST_BREAK='busy:.install-good', **room), [('good', F, self.CANT_WRITE)])
        self.assertEqual(self.last(entries, 'install good', **room), [('good', self.INSTALLED, self.NONE)])
        self.assertEqual(self.last(entries, 'install good;remove good', XCX_TEST_BREAK='busy:good', **room),
                         [('good', F, self.IN_USE)] * 2)
        self.assertEqual(self.last(entries, 'install good;remove good', XCX_TEST_BREAK='fail:good', **room),
                         [('good', F, self.CANT_WRITE)] * 2)

    def test_a_reason_stays_with_its_mod(self):
        good, files = self.hosted('good', {'mod.ini': self.INI % b'good', 'main.lua': b'x=1'})
        self.library([], files=files)
        # the switch of another mod, one that works and one that is refused, is not the failed install's
        self.assertEqual(self.last([good], 'install good;install nobody;switch-on good;switch-on nobody')[1:],
                         [('nobody', self.FAILED, self.NOT_LISTED)] * 3)
        # the next job starts without one: seen while its file downloads
        site = Path(self.tmp.name) / 'site'
        for name, data in files.items():
            put = site / name
            put.parent.mkdir(parents=True, exist_ok=True)
            put.write_bytes(data)
        (site / 'index-4.json').write_text(json.dumps({'format': 4, 'mods': [good]}), encoding='utf-8')
        out = self.served(site, 'start nobody;start good')
        steps = [line for line in out if line.startswith(('during ', 'last '))]
        self.assertEqual(steps[steps.index('last nobody 4 6') + 1:], ['during 0', 'during 0', 'last good 1 0'])

    def test_why_the_list_was_not_read(self):
        reason = lambda out: next(int(line.split()[2]) for line in out if line.startswith('index reason'))
        self.assertEqual(reason(self.library([])), self.NONE)
        self.assertEqual(reason(self.library([], fmt=5)), self.LIST_TOO_NEW)
        self.assertEqual(reason(self.library([], fmt=1)), self.OTHER)
        good, _ = self.hosted('good', {'mod.ini': b'x', 'main.lua': b'x'})
        site = Path(self.tmp.name) / 'site'
        site.mkdir()
        out = self.served(site, 'install good')   # a server without a list: nobody knows what it has
        self.assertEqual(reason(out), self.OFFLINE)
        self.assertIn('last good 4 %d' % self.OFFLINE, out)
        (site / 'index.json').write_text('<html>sign in</html>', encoding='utf-8')
        self.assertEqual(reason(self.served(site)), self.OTHER)
        (site / 'index-4.json').write_text('{"new": [{"a": 1}], "format": 5, "mods": {}}', encoding='utf-8')
        self.assertEqual(reason(self.served(site)), self.LIST_TOO_NEW)
        (site / 'index.json').write_text('{"format": 2, "mods": []}', encoding='utf-8')   # the older list still reads
        self.assertEqual(reason(self.served(site)), self.NONE)

    def test_the_switch_says_whether_it_did_it(self):
        exe, game = self.scan_exe(), Path(self.tmp.name) / 'game'
        for name, manifest in (('both', '{"script": "main.lua"}'), ('data', '{}')):
            (game / name).mkdir(parents=True)
            (game / name / 'mod.json').write_text(manifest, encoding='utf-8')
            (game / name / 'main.lua').write_text('return {}', encoding='utf-8')
        (game / 'data' / 'main.lua').unlink()
        index = game.parent / 'index-4.json'
        index.write_text('{"format": 4, "mods": []}', encoding='utf-8')
        scripts, data = game / 'enabled.txt', game / 'romfs-enabled.txt'

        def switch(*steps, **env):
            env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_INDEX=str(index), XCX_MODLIB_SCRIPT=';'.join(steps), **env)
            out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8', check=True).stdout
            return [int(line.split()[2]) for line in out.splitlines() if line.startswith('switched ')]
        lists = lambda: tuple(p.read_text().split() if p.is_file() else [] for p in (scripts, data))
        self.assertEqual(switch('switch-on both', 'switch-on both', 'switch-on data', 'switch-off data', 'switch-off data'), [1] * 5)
        self.assertEqual(lists(), (['both'], ['both']))
        self.assertEqual(switch('switch-on nobody', 'switch-on Bad'), [0, 0])
        # a list that can't be written: nothing changes, in either direction
        self.assertEqual(switch('switch-off both', XCX_TEST_BREAK='full:enabled.txt'), [0])
        self.assertEqual(lists(), (['both'], ['both']))
        self.assertEqual(switch('switch-on both', XCX_TEST_BREAK='full:enabled.txt'), [1])   # it is on, as asked
        switch('switch-off both')
        self.assertEqual(lists(), ([], []))
        data.unlink()
        data.mkdir()   # the second list can't be written: the first goes back
        self.assertEqual(switch('switch-on both'), [0])
        self.assertEqual(scripts.read_text().split(), [])
        data.rmdir()
        # the 65th script
        for i in range(64):
            (game / f'lua{i:02d}').mkdir()
            (game / f'lua{i:02d}' / 'mod.ini').write_text(f'id=lua{i:02d}\napi=2\n', encoding='utf-8')
            (game / f'lua{i:02d}' / 'main.lua').write_text('return {}', encoding='utf-8')
        scripts.write_text(''.join(f'lua{i:02d}\n' for i in range(64)), encoding='utf-8')
        self.assertEqual(switch('switch-on both', 'switch-on lua63', 'switch-off lua00', 'switch-on both'), [0, 1, 1, 1])
        self.assertEqual(data.read_text().split(), ['both'])

    def test_a_mod_keeps_its_description_without_the_list(self):
        exe, game = self.scan_exe(), Path(self.tmp.name) / 'game'
        for mid, ini in (('from-list', ''), ('own-words', 'description = Its own.\n')):
            (game / mid / 'romfs').mkdir(parents=True)
            (game / mid / 'library.ini').write_text('name = N\nkind = romfs\nsource = library\n' + ini, encoding='utf-8')
            (game / mid / 'info.ini').write_text('description=A small example.\nauthor=a\n', encoding='utf-8')
        index = game.parent / 'index-4.json'

        def about():
            env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_INDEX=str(index), XCX_MODLIB_SCRIPT='about from-list;about own-words')
            out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8', check=True).stdout
            return [line for line in out.splitlines() if line.startswith('about ')]
        index.write_text('{"format": 4, "mods": []}', encoding='utf-8')
        self.assertEqual(about(), ['about from-list|A small example.', 'about own-words|Its own.'])
        entry, _ = self.hosted('from-list', {'mod.json': b'{"id": "from-list", "logic": {}}'}, kind='romfs')
        index.write_text(json.dumps({'format': 4, 'mods': [entry]}), encoding='utf-8')
        self.assertEqual(about()[0], 'about from-list|d')   # the list's word comes first

    def test_a_part_says_its_key_and_what_it_includes(self):
        exe, game = self.scan_exe(), Path(self.tmp.name) / 'game'
        for mid, ini in (('sky.all', 'group = sky\npart = all\nincludes = night,rain\n'), ('sky.night', 'group = sky\npart = night\n'),
                         ('alone', '')):
            (game / mid / 'romfs').mkdir(parents=True)
            (game / mid / 'library.ini').write_text('name = N\nkind = romfs\n' + ini, encoding='utf-8')
        want = ['part sky.all|sky|all|night,rain', 'part sky.night|sky|night|', 'part alone|||']
        index = game.parent / 'index-4.json'
        entry, _ = self.hosted('sky.all', {'mod.json': b'{"id": "sky.all", "logic": {}}'}, kind='romfs')
        for entries in ([], [entry]):   # the list doesn't know the part, and it does
            index.write_text(json.dumps({'format': 4, 'mods': entries}), encoding='utf-8')
            env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_INDEX=str(index),
                       XCX_MODLIB_SCRIPT='part sky.all;part sky.night;part alone')
            out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8', check=True).stdout
            self.assertEqual([line for line in out.splitlines() if line.startswith('part ')], want)
        # too long to hold: none, and the log says so once, however often the folder is read
        with open(game / 'sky.all' / 'library.ini', 'a', encoding='utf-8') as f:
            f.write('includes = ' + 'n' * 400 + '\n')
        text = (game / 'sky.all' / 'library.ini').read_text(encoding='utf-8').replace('includes = night,rain\n', '')
        (game / 'sky.all' / 'library.ini').write_text(text, encoding='utf-8')
        out = subprocess.run([str(exe)], env=dict(env, XCX_TEST_LOG='1'), capture_output=True, text=True, encoding='utf-8', check=True).stdout
        self.assertIn('part sky.all|sky|all|\n', out)
        self.assertEqual(out.count('sky.all: "includes" in library.ini is over 399 bytes; left out'), 1, out)
        (game / 'sky.all' / 'library.ini').write_text(text.replace('n' * 400, 'n' * 5000), encoding='utf-8')
        out = subprocess.run([str(exe)], env=dict(env, XCX_TEST_LOG='1'), capture_output=True, text=True, encoding='utf-8', check=True).stdout
        self.assertEqual(out.count('sky.all: "includes" in library.ini is over 399 bytes; left out'), 1, out)

    def test_names_in_library_ini_are_text(self):
        # runtime/text_clean.h, as for the library's own list: bytes that are no character and what turns the writing around go
        exe, game = self.scan_exe(), Path(self.tmp.name) / 'game'
        for mid, name in (('one', b'Sky\xff\xfe \xe2\x80\xaeNight\xc3\xa9'), ('two', b'\xff\xfe')):
            (game / mid / 'romfs').mkdir(parents=True)
            (game / mid / 'library.ini').write_bytes(b'name = ' + name + b'\ndescription = A\xff b\nkind = romfs\n')
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MODLIB_SCRIPT='about one', XCX_MOD_INDEX=str(game / 'none.json'))
        out = subprocess.run([str(exe)], env=env, capture_output=True, check=True).stdout.decode('utf-8').splitlines()
        self.assertIn('row one romfs Sky Night\u00e9', out)
        self.assertIn('row two romfs two', out)      # nothing left: the folder's name
        self.assertIn('about one|A b', out)

    @staticmethod
    def hosted(id_, files, kind='lua', **more):
        """(entry, {path in the library: bytes}) of a mod hosted there."""
        sizes = [{'name': n, 'size': len(d), 'sha256': hashlib.sha256(d).hexdigest()} for n, d in files.items()]
        return (dict(id=id_, kind=kind, name=id_.title(), version='1.0.0', requires=[], description='d', author='a',
                     path='mods/' + id_, files=sizes, install=1, needs=[], **more),
                {f'mods/{id_}/{n}': d for n, d in files.items()})

    INI = b'id=%s\nname=A mod\nversion=1.0.0\napi=2\nlanguage=lua55-basic-v1\n'

    def test_installs_whole_mods_from_the_library(self):
        # runtime/mod_library.c: a hosted mod with its page's files in folders, one of only a mod.json, and one whose
        # mod.json names the script; on, off, updated to another form, removed
        full, a = self.hosted('full', {'mod.ini': self.INI % b'full', 'main.lua': b'x=1', 'info.ini': b'license=MIT\n',
                                       'mod.json': b'{"card": {"cover": "pictures/cover.jpg"}}', 'README.zh-Hans.md': b'r',
                                       'pictures/cover.jpg': b'jpg', 'collections/shelf.json': b'{}'})
        rules, b = self.hosted('rules', {'mod.json': b'{"id": "rules", "logic": {}}', 'info.ini': b'license=MIT\n'}, kind='romfs')
        script, c = self.hosted('script', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1'})
        out = self.library([full, rules, script], 'install full;on full;install rules;on rules;install script;on script',
                           files={**a, **b, **c})
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual({l for l in out if l.startswith('after ')},
                         {'after full lua 1 1', 'after rules romfs 1 1', 'after script lua 1 1'})
        mod = Path(self.tmp.name) / 'game'
        for name, data in a.items():
            self.assertEqual((mod / name[5:]).read_bytes(), data)
        lists = lambda: tuple(sorted((mod / f).read_text().split()) for f in ('enabled.txt', 'romfs-enabled.txt'))
        self.assertEqual(lists(), (['full', 'script'], ['rules', 'script']))
        # full becomes one whose mod.json names the script, script loses its script: both stay on, in the right lists
        full2, a = self.hosted('full', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1'})
        script2, c = self.hosted('script', {'mod.json': b'{"logic": {}}'}, kind='romfs')
        out = self.library([full2, script2], 'install full;install script', files={**a, **c})
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual(lists(), (['full'], ['full', 'rules', 'script']))
        self.assertFalse((mod / 'full' / 'pictures').exists())   # nothing of the old version stays
        out = self.library([full2, script2], 'remove full;off script;remove script;remove rules')
        self.assertFalse([l for l in out if l.startswith(('message 1', 'after full lua 1', 'after rules'))], out)
        self.assertEqual(lists(), ([], []))
        self.assertEqual([p.name for p in mod.iterdir() if p.is_dir() and p.name not in ('.queue', '.versions')], [])

    def test_the_library_cannot_bring_other_files(self):
        base = {'mod.ini': b'x', 'main.lua': b'x'}
        bad = ['romfs/a.bdat', '../x.png', 'pictures/../a.png', 'pictures/A.png', 'pictures/a.exe', 'native/a.dll', 'C:/a.png',
               'pictures\\a.png', 'provider.ini', 'library.ini', 'readme.md', 'README.example.md', 'pictures/.a.png', '',
               'collections/a/b.json', 'pictures/' + 'a' * 90 + '.png', 'pictures//a.png', 'cheats/a.txt']
        entries = [self.hosted('bad%d' % i, {**base, n: b'x'})[0] for i, n in enumerate(bad)]
        entries += [self.hosted('noscript', {'mod.ini': b'x'})[0], self.hosted('nomanifest', {'main.lua': b'x'})[0],
                    self.hosted('dataini', base, kind='romfs')[0], dict(self.hosted('path', base)[0], path='mods/other'),
                    self.hosted('many', {**base, **{'pictures/%d.png' % i: b'x' for i in range(63)}})[0],
                    dict(self.hosted('big', base)[0], files=[{'name': n, 'size': 9 << 20, 'sha256': '0' * 64} for n in base]),
                    dict(self.hosted('sha', base)[0], files=[{'name': n, 'size': 1, 'sha256': 'x'} for n in base]),
                    dict(self.hosted('two', base)[0], files=self.hosted('two', base)[0]['files'] * 2),
                    self.hosted('good', base)[0]]
        out = self.library(entries)
        self.assertEqual([l for l in out if l.startswith('entry ')], ['entry good lua 0 ||0'])
        self.assertEqual([e['id'] for e in entries if mods.package_ok(e)], ['good'])   # Setup's rule is the same
        # a manifest that is not what the list says, and a file that is not the one it lists
        lie, a = self.hosted('lie', {'mod.json': b'{"script": "main.lua"}'}, kind='romfs')
        changed, b = self.hosted('changed', base)
        b['mods/changed/main.lua'] = b'y'
        out = self.library([lie, changed], 'install lie;install changed', files={**a, **b})
        self.assertEqual(len([l for l in out if l.startswith('message 1')]), 2, out)
        self.assertFalse([l for l in out if l.startswith('after') and ' 1 ' in l])

    WASM, NEEDS = b'\0asm\1\0\0\0', b'"requires": ["wasm-mods", "wasm-draw", "mod-screens"]'

    def way2(self, id_, files, kind='lua', **more):
        entry, at = self.hosted(id_, files, kind=kind, **more)
        return dict(entry, install=2), at

    def test_modules_from_the_library(self):
        # way 2: a .wasm beside a mod.json, as a script, as what draws or as a page, alone or beside a script in Lua; with its
        # texts and tutorial; on, updated, off, removed
        long = b'd' * 58 + b'.wasm'
        script, a = self.way2('script', {'mod.json': b'{"script": "a.wasm", %s}' % self.NEEDS, 'a.wasm': self.WASM, 'info.ini': b'license=MIT\n',
                                         'text/en.json': b'{"format": 1}', 'text/zh-Hans.json': b'{}', 'text/words.json': b'{}',
                                         'tutorial/page_1.jpg': b'jpg'})
        draws, b = self.way2('draws', {'mod.json': b'{"draw": "%s", %s}' % (long, self.NEEDS), long.decode(): self.WASM}, 'romfs')
        page, c = self.way2('page', {'mod.json': b'{"menu": {"list": "intel", "label": "{t}", "screen": "p.wasm"}, %s}' % self.NEEDS,
                                     'p.wasm': self.WASM, 'text/en.json': b'{}'}, 'romfs')
        both, d = self.way2('both', {'mod.json': b'{"script": "main.lua", "draw": "box.wasm", %s}' % self.NEEDS, 'main.lua': b'x=1', 'box.wasm': self.WASM})
        plain, e = self.way2('plain', {'mod.ini': self.INI % b'plain', 'main.lua': b'x=1'})
        entries, files = [script, draws, page, both, plain], {**a, **b, **c, **d, **e}
        ids = [m['id'] for m in entries]
        out = self.library(entries, ';'.join(f'install {i};on {i}' for i in ids), files=files)
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual({l for l in out if l.startswith('after ')}, {f'after {m["id"]} {m["kind"]} 1 1' for m in entries})
        game = Path(self.tmp.name) / 'game'
        for name, data in files.items():
            self.assertEqual((game / name[5:]).read_bytes(), data)
        lists = lambda at: tuple(sorted((at / f).read_text().split()) for f in ('enabled.txt', 'romfs-enabled.txt'))
        self.assertEqual(lists(game), (['both', 'plain', 'script'], ['both', 'draws', 'page', 'script']))
        # the same with XCX Setup
        index = self.write_library(entries, files)
        self.assertEqual([m['wants'] for m in index.values()], [[]] * 5)
        for mid in index:
            self.setup_installs(index[mid])
        for name, data in files.items():
            self.assertEqual((mods.mods_dir(self.dest) / name[5:]).read_bytes(), data)
        # an update to Lua leaves nothing of the module, and a mod that only draws may get a script
        script2, a = self.hosted('script', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1'})
        draws2, b = self.way2('draws', {'mod.json': b'{"script": "a.wasm", "draw": "a.wasm", %s}' % self.NEEDS, 'a.wasm': self.WASM})
        out = self.library([script2, draws2], 'install script;install draws', files={**a, **b})
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual(sorted(p.name for p in (game / 'script').iterdir()), ['library.ini', 'main.lua', 'mod.json'])
        self.assertEqual(lists(game), (['both', 'draws', 'plain', 'script'], ['both', 'draws', 'page', 'script']))
        out = self.library([script2, draws2], 'back script')   # to the version with the module, texts and tutorial, and all of it
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        old = {name[len('mods/script/'):]: data for name, data in files.items() if name.startswith('mods/script/')}
        self.assertEqual({p.relative_to(game / 'script').as_posix(): p.read_bytes() for p in (game / 'script').rglob('*') if p.is_file() and p.name != 'library.ini'}, old)
        out = self.library([script2, draws2], 'off draws;remove draws;remove script')
        self.assertFalse([l for l in out if l.startswith(('message 1', 'after draws lua 1', 'after script lua 1'))], out)
        self.assertEqual(lists(game), (['both', 'plain'], ['both', 'page']))

    def test_what_an_entry_of_way_2_may_hold(self):
        js, base = {'mod.json': b'x'}, {'mod.ini': b'x', 'main.lua': b'x'}
        way = lambda i, files, kind='lua', install=2: dict(self.hosted(i, files, kind=kind)[0], install=install)
        sized = lambda e, n: dict(e, files=[dict(f, size=n) if f['name'].endswith('.wasm') else f for f in e['files']])
        bad = [way('one', {**js, 'a.wasm': b'x'}, install=1), way('one-draws', {**js, 'a.wasm': b'x'}, 'romfs', 1),
               self.hosted('no-way', {**js, 'a.wasm': b'x'})[0], way('one-text', {**base, 'text/en.json': b'x'}, install=1),
               way('one-tip', {**base, 'tutorial/1.jpg': b'x'}, install=1),
               way('ini', {'mod.ini': b'x', 'a.wasm': b'x'}), way('ini-too', {**js, **base, 'a.wasm': b'x'}),
               way('alone', {'a.wasm': b'x'}), way('no-script', js), way('draws-lua', {**js, 'main.lua': b'x', 'a.wasm': b'x'}, 'romfs'),
               sized(way('large', {**js, 'a.wasm': b'x'}), (1 << 20) + 1)]
        bad += [way('name%d' % i, {**js, 'a.wasm': b'x', n: b'x'}) for i, n in enumerate((
            'A.wasm', 'a.WASM', 'a.b.wasm', '.wasm', 'a' * 59 + '.wasm', 'a/b.wasm', 'romfs/a.wasm', 'card/a.wasm', 'a.wasm\n', 'a.dll', 'a.so',
            'mods-built/a.dll', 'mods-built/a.json', 'main.c', 'src/main.c', 'a.wat', 'romfs/a.bdat', 'variants/a/b', 'cheats/a.txt', 'art/a.png',
            'text/en.txt', 'text/EN.json', 'text/zh-hans.json', 'text/.json', 'text/a/en.json', 'text/english.json', 'text/en-.json', 'text/en.json\n',
            'text/../en.json', 'Text/en.json', 'tutorial/1.png', 'tutorial/a.b.jpg', 'tutorial/.jpg', 'tutorial/A.jpg', 'tutorial/a/1.jpg', 'tutorial/1.jpg\n'))]
        good = [way('most', {**js, 'a_-9.wasm': b'x', 'b.wasm': b'x'}), sized(way('full', {**js, 'a.wasm': b'x'}), 1 << 20),
                way('draws', {**js, 'a.wasm': b'x'}, 'romfs'), way('data', js, 'romfs'),
                way('words', {**base, **js, 'text/pt-BR.json': b'x', 'text/ja.json': b'x', 'text/words.json': b'x', 'tutorial/a_-1.jpg': b'x'})]
        out = self.library(bad + good)
        self.assertEqual([l.split()[1] for l in out if l.startswith('entry ')], [e['id'] for e in good])
        self.assertEqual([e['id'] for e in bad + good if mods.package_ok(e)], [e['id'] for e in good])   # Setup's rule is the same
        self.assertFalse(mods.package_ok(dict(good[0], install='2')))   # in a list of an older format nobody asked what that is
        huge = way('huge', {**js, 'a.wasm': b'x'}, install=(1 << 64) + 2)   # a later way, not 2 with the top cut off
        self.assertTrue(any(l.startswith('message 1') for l in self.library([huge], 'install huge')))
        text = (ROOT / 'runtime/mod_library.c').read_text(encoding='utf-8')
        self.assertIn(f'#define INSTALL_WAYS {mods.INSTALL_WAYS} ', text)

    GAME = {'romfs/bdat/a.bdat': b'game', 'minimap/m.json': b'{}', 'art/a.png': b'png'}
    LEFT = {'mod.json': b'{"script": "other.lua"}', 'main.lua': b'not this one', 'cheats/a.txt': b'c', 'text/en.json': b'z'}

    def way3(self, id_, files, kind='lua', game=None, **more):
        """A mod with game files in a zip: (entry, its library's files). The zip is a whole mod's: a real one for Setup, and the lines
        mod_library_scan.c reads for the game, each at an address of its own."""
        entry, at = self.hosted(id_, files, kind=kind, **more)
        game = {**self.GAME, **self.LEFT} if game is None else game
        real = io.BytesIO()
        with zipfile.ZipFile(real, 'w', zipfile.ZIP_DEFLATED) as z:
            for n, d in game.items():
                z.writestr(n, d)
        real, lines = real.getvalue(), b''.join(b'%d %s\n' % (len(d), n.encode()) + d for n, d in game.items())
        pin = lambda data, name: {'url': f'file:{(Path(self.tmp.name) / name).as_posix()}', 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}
        for data, name in ((real, id_ + '.zip'), (lines, id_ + '.lines')):
            (Path(self.tmp.name) / name).write_bytes(data)
        return dict(entry, install=3, zip=pin(lines, id_ + '.lines')), at, dict(entry, install=3, zip=pin(real, id_ + '.zip'))

    def setup_way3(self, entry, files):
        """Setup's install, its zip from this folder."""
        path = entry['zip']['url'][5:]
        web = dict(entry, zip=dict(entry['zip'], url='https://example.invalid/a.zip'))
        real = mods.opener
        with mock.patch.object(mods, 'opener', lambda url: open(path, 'rb') if url == web['zip']['url'] else real(url)):
            self.setup_installs(self.write_library([web], files)[entry['id']])

    def test_a_script_and_game_files(self):
        # way 3: the program from the library, the game files from a zip; the same mod from the game and from Setup, on as both kinds,
        # updated, back and removed
        lua, a, lua_s = self.way3('lua', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1', 'text/en.json': b'{}'})
        wasm, b, wasm_s = self.way3('wasm', {'mod.json': b'{"script": "a.wasm", %s}' % self.NEEDS, 'a.wasm': self.WASM})
        draws, c, draws_s = self.way3('draws', {'mod.json': b'{"draw": "a.wasm", %s}' % self.NEEDS, 'a.wasm': self.WASM}, 'romfs')
        entries, files = [lua, wasm, draws], {**a, **b, **c}
        out = self.library(entries, 'install lua;on lua;install wasm;on wasm;install draws;on draws', files=files)
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual({l for l in out if l.startswith('after ')}, {f'after {i} romfs 1 1' for i in ('lua', 'wasm', 'draws')})   # what is installed has game files
        game = Path(self.tmp.name) / 'game'
        lists = lambda at: tuple(sorted((at / f).read_text().split()) for f in ('enabled.txt', 'romfs-enabled.txt'))
        self.assertEqual(lists(game), (['lua', 'wasm'], ['draws', 'lua', 'wasm']))
        for entry in (lua_s, wasm_s, draws_s):
            self.setup_way3(entry, files)
            mods.set_enabled(self.dest, entry['id'], True)
        held = lambda at: {p.relative_to(at).as_posix(): p.read_bytes() for p in at.rglob('*') if p.is_file() and p.name != 'library.ini'}
        for mid in ('lua', 'wasm', 'draws'):
            want = {**self.GAME, **{n[len(f'mods/{mid}/'):]: d for n, d in files.items() if n.startswith(f'mods/{mid}/')}}
            self.assertEqual((held(game / mid), held(mods.mods_dir(self.dest) / mid)), (want, want))
            mine, its = (mods.read_info(at / mid) for at in (game, mods.mods_dir(self.dest)))
            self.assertEqual({k: v for k, v in mine.items() if k != 'zip'}, {k: v for k, v in its.items() if k != 'zip'})   # "content" too: neither asks about the other's
            self.assertEqual(len(its['zip']), 64)
        self.assertEqual(lists(mods.mods_dir(self.dest)), lists(game))
        # an update without the game files, then back to the version with them
        plain, d = self.hosted('lua', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=2'})
        out = self.library([plain], 'install lua', files=d)
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual(set(held(game / 'lua')), {'mod.json', 'main.lua'})
        out = self.library([plain], 'back lua')
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        self.assertEqual(held(game / 'lua'), {**self.GAME, 'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1', 'text/en.json': b'{}'})
        self.setup_installs(self.write_library([plain], d)['lua'])   # Setup's update, and its removal
        self.assertEqual(set(held(mods.mods_dir(self.dest) / 'lua')), {'mod.json', 'main.lua'})
        for mid in ('lua', 'wasm', 'draws'):
            mods.remove(self.dest, mid)
        self.assertEqual((lists(mods.mods_dir(self.dest)), [p.name for p in mods.mods_dir(self.dest).iterdir() if p.is_dir()]), (([], []), []))
        out = self.library(entries, 'off wasm;remove wasm;remove draws;remove lua')
        self.assertEqual((lists(game), [p for p in ('lua', 'wasm', 'draws') if (game / p).exists()]), (([], []), []), out)

    def test_a_script_and_game_files_all_or_nothing(self):
        # whatever fails, nothing of the mod is there, and an installed copy stays
        js, lua = {'mod.json': b'{"script": "main.lua"}'}, {'main.lua': b'x=1'}
        good, a, _ = self.way3('m', {**js, **lua})
        out = self.library([good], 'install m', files=a)
        self.assertFalse([l for l in out if l.startswith('message 1')], out)
        game = Path(self.tmp.name) / 'game'
        held = lambda: {p.relative_to(game).as_posix(): p.read_bytes() for p in (game / 'm').rglob('*') if p.is_file()}
        before = held()
        broken = {
            'the zip': dict(good, zip=dict(good['zip'], url=good['zip']['url'] + '.gone')), 'the hash of the zip': dict(good, zip=dict(good['zip'], sha256='0' * 64)), 'its size': dict(good, zip=dict(good['zip'], size=5)),
            'a file of the library': dict(good, files=[dict(f, sha256='0' * 64) for f in good['files']]),
            'the kind': dict(good, kind='romfs', files=[dict(f, name='a.wasm') if f['name'] == 'main.lua' else f for f in good['files']])}
        for what, entry in broken.items():
            with self.subTest(what):
                out = self.library([dict(entry, version='2.0.0')], 'install m')
                self.assertTrue([l for l in out if l.startswith('message 1')], out)
                self.assertEqual(held(), before)
                self.assertFalse([p for p in game.iterdir() if p.name.startswith('.install-')])
        setup = self.way3('m', {**js, **lua})[2]   # Setup's, over an installed copy
        self.setup_way3(setup, a)
        at = mods.mods_dir(self.dest)
        all_of = lambda: {p.relative_to(at).as_posix(): p.read_bytes() for p in at.rglob('*') if p.is_file()}
        before = all_of()
        for what, z in (('gone', dict(url=setup['zip']['url'] + '.gone')), ('hash', dict(sha256='0' * 64)), ('size', dict(size=5))):
            with self.subTest(f'Setup, {what}'), self.assertRaises((mods.ModError, OSError)):
                self.setup_way3(dict(setup, version='2.0.0', zip=dict(setup['zip'], **z)), a)
            self.assertEqual(all_of(), before)
        with self.assertRaises(mods.ModError):
            self.setup_way3(dict(setup, version='2.0.0', files=[dict(f, sha256='0' * 64) for f in setup['files']]), a)
        self.assertEqual(all_of(), before)
        for files, game_files in (({**js, **lua}, self.LEFT), ({'mod.json': b'{}', **lua}, None)):   # no romfs folder; a mod.json that names no script
            entry, b, setup = self.way3('n', files, game=game_files)
            out = self.library([entry], 'install n', files=b)
            self.assertTrue([l for l in out if l.startswith('message 1')], out)
            with self.assertRaises(mods.ModError):
                self.setup_way3(setup, b)
            self.assertFalse((game / 'n').exists() or (mods.mods_dir(self.dest) / 'n').exists())

    def test_the_zip_comes_after_the_small_files(self):
        # a list that is out of date is seen by them, before a large zip is fetched for nothing
        entry, files, setup = self.way3('m', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x=1'})
        self.library([], files=files)
        gone = dict(entry, zip=dict(entry['zip'], url=entry['zip']['url'] + '.gone'))
        old = lambda e: dict(e, files=[dict(f, sha256='0' * 64) for f in e['files']])
        self.assertNotEqual(self.last([gone], 'install m')[-1][2], self.CHECKSUM)
        self.assertEqual(self.last([old(gone)], 'install m')[-1], ('m', self.FAILED, self.CHECKSUM))
        web = dict(setup, zip=dict(setup['zip'], url='https://example.invalid/a.zip'))
        real, asked = mods.opener, []
        with mock.patch.object(mods, 'opener', lambda url: asked.append(url) or real(url)), self.assertRaises(mods.ModError):
            self.setup_installs(self.write_library([old(web)], files)['m'])
        self.assertTrue(asked)
        self.assertNotIn(web['zip']['url'], asked)

    def test_what_an_entry_of_way_3_may_hold(self):
        base = {'mod.json': b'x', 'main.lua': b'x'}
        pin = {'url': 'https://example.invalid/a.zip', 'sha256': 'ab' * 32, 'size': 1 << 30}
        way = lambda i, files=base, kind='lua', install=3, z=pin, **more: dict(self.hosted(i, files, kind=kind)[0], install=install, **({'zip': z} if z is not None else {}), **more)
        good = [way('good'), way('wasm', {'mod.json': b'x', 'a.wasm': b'x', 'text/en.json': b'x'}), way('draws', {'mod.json': b'x', 'a.wasm': b'x'}, 'romfs'),
                way('data', {'mod.json': b'x'}, 'romfs'), way('more', z=dict(pin, later=[{}]))]
        bad = [way('none', z=None), way('two', install=2), way('one', install=1), way('null', z=False), way('list', z=[pin]), way('ini', {'mod.ini': b'x', 'main.lua': b'x'}),
               way('beside', url='https://example.invalid/b.zip'), way('no-files', gamefiles='no'), way('empty', {}), way('rar', kind='romfs')]
        bad += [way('zip%d' % i, z={k: v for k, v in dict(pin, **change).items() if v is not None}) for i, change in enumerate((
            dict(url=None), dict(url='http://example.invalid/a.zip'), dict(url=5), dict(url='https://' + 'a' * 400), dict(sha256=None), dict(sha256='ab'), dict(size=None),
            dict(size=0), dict(size=(1 << 30) + 1), dict(size='5'), dict(size=1.5), dict(size=-1)))]
        with mock.patch.dict(os.environ, XCX_MOD_TEST_FILES=''):
            out = self.library(bad + good)
        self.assertEqual([l.split()[1] for l in out if l.startswith('entry ')], [e['id'] for e in good])
        self.assertEqual([e['id'] for e in bad + good if mods.usable_parts(e) and mods.package_ok(e)], [e['id'] for e in good])   # Setup's rule is the same

    def test_setup_knows_the_zip_of_a_listed_mod(self):
        entry, files, setup = self.way3('m', {'mod.json': b'{"script": "main.lua"}', 'main.lua': b'x'})
        path = Path(setup['zip']['url'][5:])
        for listed in ([setup], [{'id': 'x'}, dict(setup, zip=dict(setup['zip'], sha256=setup['zip']['sha256'].upper()))]):
            with self.assertRaises(mods.ModError) as e:
                mods.refuse_listed(listed, path)
            self.assertEqual((e.exception.id, e.exception.params), ('mods.zip_listed', {'name': 'M'}))
        index = path.with_suffix('.json')
        index.write_text(json.dumps({'format': 4, 'mods': [dict(setup, zip=dict(setup['zip'], url='https://example.invalid/a.zip'))]}), encoding='utf-8')
        said = io.StringIO()
        with contextlib.redirect_stderr(said):   # from the command line too
            self.assertEqual(mods.main(['--dest', str(path.parent), '--index', str(index), 'add', str(path)]), 1)
        self.assertIn('mods.zip_listed', said.getvalue())
        with self.assertRaises(mods.ModError):   # one of a later way, too
            mods.refuse_listed([mods.later_entry(dict(setup, install=9))], path)
        mods.refuse_listed([entry, {'id': 'x', 'zip': None}, mods.later_entry({'id': 'y', 'zip': {'size': '5'}})], path)
        self.assertFalse(mods.same_files(setup, dict(setup, zip=dict(setup['zip'], sha256='0' * 64))))
        self.assertTrue(mods.same_files(setup, dict(setup)))

    def test_what_an_entry_of_index_4_says(self):
        file = lambda n: {'name': n, 'size': 1, 'sha256': 'ab' * 32}
        url = lambda n: ('https://raw.githubusercontent.com/jmars125/xcx-recomp-mods/main/links/a/%s?v=abababababab' % n)
        zip_ = dict(kind='romfs', name='Z', version='1', author='a', url='file:x.zip', sha256='0' * 64, size=1)
        page = {'card': {'text': {'ru': {'tagline': '\u041e "x"'}}}, 'depends': [{'id': 'b'}]}
        out = self.library([
            dict(zip_, id='a', about=page, needs=['mod-rules'], pictures={
                'path': 'links/a', 'cover': file('cover.jpg'), 'gallery': [file('1.jpg'), file('../2.jpg'), file('3.jpg')]}),
            dict(zip_, id='needy', needs=['mod-rules', 'globe', 'from-the-future'], install=1),
            dict(zip_, id='later', install=4, gamefiles='no'), dict(zip_, id='odd', needs='globe', about=[1], pictures=5),
            dict(zip_, id='elsewhere', pictures={'path': 'https://example.invalid', 'cover': file('cover.jpg')}),
            dict(id='page', kind='romfs', name='P', download='manual', homepage='https://example.invalid', page='https://example.invalid/1', about=page),
            dict(id='new', kind='something', name='N', homepage='https://example.invalid')], 'install needy;install later')
        self.assertEqual([l for l in out if l.startswith('entry ')], [
            'entry a romfs 0 |%s|1' % url('cover.jpg'), 'entry needy romfs 0 globe||0', 'entry later romfs 0 install||0',
            'entry odd romfs 0 needs||0', 'entry elsewhere romfs 0 ||0', 'entry page romfs 1 ||0'])
        self.assertEqual([l for l in out if l.startswith('cover ')], ['cover a 1 ' + 'ab' * 32])   # what the file must be
        self.assertEqual([l for l in out if l.startswith('nofiles ')], ['nofiles later'])
        pages = [l.split(' ', 2)[1:] for l in out if l.startswith('page ')]
        self.assertEqual([(i, json.loads(p)) for i, p in pages], [('a', page), ('page', page)])
        self.assertEqual(len([l for l in out if l.startswith('message 1') and 'needs a newer' in l]), 2, out)

    def test_a_list_of_a_later_format_is_not_read(self):
        out = self.library([self.hosted('a', {'mod.ini': b'x', 'main.lua': b'x'})[0]], fmt=5)
        self.assertTrue([l for l in out if l.startswith('index 0')], out)
        self.assertFalse([l for l in out if l.startswith('entry')])

    def test_index_holds_more_than_128_entries(self):
        exe = self.scan_exe()
        index = Path(self.tmp.name) / 'index-3.json'
        index.write_text(json.dumps({'format': 3, 'mods': [
            dict(id='m%03d' % i, kind='romfs', name='M%d' % i, author='bob', version='1',
                 homepage='https://example.invalid', download='manual') for i in range(400)]}),
            encoding='utf-8')
        game = Path(self.tmp.name) / 'game'
        game.mkdir()
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_PARSE3=str(index))
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                             check=True).stdout.splitlines()
        self.assertIn('parsed 400', out)
        pics = [l[5:].split('|')[0] for l in out if l.startswith('pics ')]
        self.assertEqual(pics, ['m%03d' % i for i in range(400)])

    def test_nothing_is_installed_over_a_mod_of_the_build(self):
        folder = self.dest / 'mods' / 'ours'
        folder.mkdir(parents=True)
        (folder / 'mod.json').write_text('{}', encoding='utf-8')
        (self.dest / 'mods' / 'builtin-mods.txt').write_text('ours\n', encoding='utf-8')
        z = Path(self.tmp.name) / 'Ours.zip'
        make_zip(z, ['romfs/bdat/x.bdat'])
        self.assertEqual(mods.add_archive(self.dest, z), 'ours-2')
        with self.assertRaises(mods.ModError) as e:
            mods.add_archive(self.dest, z, 'ours')
        self.assertEqual(e.exception.id, 'mods.id_builtin')
        self.assertEqual([p.name for p in folder.iterdir()], ['mod.json'])

    def test_an_id_setup_carries_is_refused_before_a_download(self):
        entry = {'id': 'ours', 'kind': 'romfs', 'name': 'Ours', 'version': '1', 'url': 'https://example.invalid/x', 'sha256': '0' * 64, 'size': 1}
        with mock.patch.object(mods, 'carried_ids', lambda: {'ours'}), \
                mock.patch.object(mods, 'download', side_effect=AssertionError('downloaded')), \
                self.assertRaises(mods.ModError) as e:   # its folder is missing, so only the ids Setup carries say so
            mods.install(self.dest, entry, replace=True)
        self.assertEqual(e.exception.id, 'mods.id_builtin')

    def test_credits_list_every_library_author(self):
        # runtime/mod_library.c, fetch_authors: the Credits tab's mod authors come from every library entry, also those
        # only XCX Setup installs (downloaded from their own page, in parts), once each and in the library's order, on
        # one line each; the project's own examples and entries without an author are left out
        exe = self.scan_exe()
        index = Path(self.tmp.name) / 'index-3.json'
        entry = lambda id_, name, author, **more: dict(id=id_, kind='romfs', name=name, author=author, version='1', **more)
        index.write_text(json.dumps({'format': 3, 'mods': [
            entry('cut', 'Cut Content', 'alice', url='https://example.invalid/a.zip', sha256='0' * 64, size=1),
            entry('tweaks', 'Tweaks', 'bob', download='manual', parts=[{'id': 'all', 'name': 'All'}]),
            entry('hello', 'Hello workshop', 'XCX Recomp'),
            entry('cut2', 'Cut Content', 'alice'),
            entry('more', 'More Tweaks', 'bob'),
            entry('anon', 'Nobody', ''),
            entry('lines', 'Two\nLines', 'carol\tx'),
        ]}), encoding='utf-8')
        game = Path(self.tmp.name) / 'game'
        game.mkdir()
        env = dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_INDEX=str(index))
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                             check=True).stdout.splitlines()
        self.assertIn('authors 1', out)
        self.assertEqual([line[7:] for line in out if line.startswith('author ')],
                         ['alice|Cut Content', 'bob|Tweaks', 'bob|More Tweaks', 'carol x|Two Lines'])
        index.write_text('{"format": 3, "mods": []}', encoding='utf-8')   # an empty library
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                             check=True).stdout.splitlines()
        self.assertIn('authors 1', out)
        self.assertFalse([line for line in out if line.startswith('author ')])
        index.write_text('{"format": 9, "mods": []}', encoding='utf-8')   # a format this build doesn't know
        out = subprocess.run([str(exe)], env=env, capture_output=True, text=True, encoding='utf-8',
                             check=True).stdout.splitlines()
        self.assertIn('authors -1', out)

    def test_game_reads_the_folder_the_same_way(self):
        # runtime/mod_library.c, normalise, on one copy and normalise here on another: the same files end up in the
        # same places, the same folders are named, and romfs_mods.c finds a moved mod's file once it is on
        exe = self.scan_exe()
        self.put(*HAND_PLACED, *NOT_MODS)
        game = Path(self.tmp.name) / 'game'
        shutil.copytree(self.dest / 'mods', game)
        env = dict(os.environ, XCX_MOD_DIR=str(game))
        out = subprocess.run([str(exe), 'unburger-patch', 'rom:/bdat/a.bdat'], env=env, capture_output=True,
                             text=True, encoding='utf-8', check=True).stdout.splitlines()
        notes = []
        rows = mods.installed(self.dest, notes)
        listing = lambda root: sorted(p.relative_to(root).as_posix() for p in root.rglob('*')
                                      if p.is_file() and p.name not in ('romfs-enabled.txt', mods.STATUS_FILE))
        self.assertEqual(listing(game), listing(self.dest / 'mods'))
        self.assertEqual(sorted(line.split(' ', 3)[1:3] for line in out if line.startswith('row ')),
                         sorted([m['id'], m['kind']] for m in rows))
        game_notes = [line.split(' ', 2) for line in out if line.startswith('note ')]
        self.assertEqual(len(game_notes), len(notes))
        for (_, error, text), (i, params) in zip(game_notes, notes):
            self.assertIn(params['folder'], text)
            self.assertEqual(error == '1', i != 'mods.moved')
        # what a text in the menu's language is made from the kind and the names (mod_library.h MODLIB_NOTE_*)
        kinds = {'mods.skip_zip': 0, 'mods.skip_lua_name': 1, 'mods.skip_data_name': 1, 'mods.skip_no_romfs': 2,
                 'mods.skip_two_romfs': 3, 'mods.skip_other_game': 4, 'mods.skip_move_failed': 5, 'mods.moved': 6}
        self.assertEqual([line[5:].split('|')[:2] for line in out if line.startswith('what ')],
                         [[str(kinds[i]), params['folder']] for i, params in notes])
        self.assertEqual({line[5:].split('|')[2] for line in out if line.startswith('what 6')},
                         {params['id'] for i, params in notes if i == 'mods.moved'})
        lookup = next(line for line in out if line.startswith('lookup ')).split(' ', 2)
        self.assertEqual(lookup[1], '1')
        self.assertTrue(lookup[2].replace(chr(92), '/').endswith('/unburger-patch/romfs/bdat/a.bdat'))

    def test_a_script_is_found_in_a_mod_json_the_game_takes(self):
        # the game looks for "script" alone (runtime/mod_json.h): what is wrong elsewhere in the file doesn't stop the
        # script, so Setup must not call such a mod one without code. Each file is read by both.
        mark = b'\xef\xbb\xbf'
        cases = {'mark': (mark + b'{"script": "main.lua"}', 'lua'),
                 'comma': (b'{"script": "main.lua", "flags": [],}', 'lua'),
                 'comma-first': (b'{"flags": [1,], "script" : "main.lua"}', 'lua'),
                 'cut-off': (b'{"script": "main.lua", "card": {', 'lua'),
                 'not-utf8': (b'{"name": "\xff", "script": "main.lua"}', 'lua'),
                 'twice': (b'{"script": "main.lua", "script": 5}', 'lua'),
                 'twice-other': (b'{"script": 5, "script": "main.lua"}', 'romfs'),
                 'quoted': (b'{"name": "a \\"script\\": \\"x.lua\\"", "script": "main.lua"}', 'lua'),
                 'in-text': (b'{"name": "\\"script\\": \\"main.lua\\""}', 'romfs'),
                 'as-value': (b'{"name": "script", "other": "main.lua"}', 'romfs'),
                 'deeper': (b'{"card": {"script": "main.lua"}}', 'romfs'),
                 'escaped': (b'{"script": "main\\u002elua"}', 'romfs'),
                 'no-end': (b'{"name": "x, "script": "main.lua}', 'romfs'),
                 'short': (b'{"script": ".lua"}', 'romfs'),
                 'wasm': (b'{"script": "main.wasm"}', 'lua'),
                 'wasm-short': (b'{"script": ".wasm"}', 'romfs'),
                 'zero-byte': (b'{"script": "main.lua"}\0', 'romfs'),
                 'at-limit': (b'{"script": "main.lua"}'.ljust(65536), 'lua'),
                 'past-limit': (b'{"script": "main.lua"}'.ljust(65537), 'romfs')}
        mods_dir = self.dest / 'mods'
        for folder, (data, _) in cases.items():
            (mods_dir / folder).mkdir(parents=True)
            (mods_dir / folder / 'mod.json').write_bytes(data)
        game = Path(self.tmp.name) / 'game'
        shutil.copytree(mods_dir, game)
        want = {folder: kind for folder, (_, kind) in cases.items()}
        self.assertEqual({m['id']: m['kind'] for m in mods.installed(self.dest)}, want)
        out = subprocess.run([str(self.scan_exe())], env=dict(os.environ, XCX_MOD_DIR=str(game)), capture_output=True,
                             text=True, encoding='utf-8', check=True).stdout.splitlines()
        self.assertEqual(dict(line.split(' ', 3)[1:3] for line in out if line.startswith('row ')), want)

    def test_saves_need_is_read_from_a_large_mod_json(self):
        # the game reads the data of a mod without a script from a file past the Lua host's 64 KB
        folder = self.dest / 'mods' / 'large'
        folder.mkdir(parents=True)

        def need(size, **more):
            data = json.dumps({'saves_need': {'which': 'every'}, **more}).encode()
            (folder / 'mod.json').write_bytes(data.ljust(size))
            return mods.saves_need(folder)
        self.assertEqual(need(70000), ('every', ''))
        self.assertEqual(need(1 << 20), ('every', ''))
        self.assertIsNone(need((1 << 20) + 1))
        self.assertEqual(need(65536, script='main.lua'), ('every', ''))
        self.assertIsNone(need(70000, script='main.lua'))   # its script is refused, so the mod doesn't run

    def test_no_more_than_256_mods_of_game_files_are_on(self):
        # the game loads the first 256 lines of romfs-enabled.txt (ROMFS_MODS_MAX, runtime/romfs_mods.h)
        game = Path(self.tmp.name) / 'game'
        (game / 'late' / 'romfs' / 'bdat').mkdir(parents=True)
        (game / 'late' / 'romfs' / 'bdat' / 'a.bdat').write_bytes(b'x')
        exe, on = self.scan_exe(), game / 'romfs-enabled.txt'
        def turn_on(lines):
            on.write_text(''.join(f'{x}\n' for x in lines), encoding='utf-8')
            out = subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_SCAN_ON='late'),
                                 capture_output=True, text=True, encoding='utf-8', check=True).stdout
            return out, on.read_text(encoding='utf-8').split()
        ids = [f'f{i:03d}' for i in range(256)]
        out, now = turn_on(ids)
        self.assertIn('message 1 late stays off: only 256 mods that change game files can be on at once', out)
        self.assertIn(f'refusal {self.FILES_LIMIT}\n', out)
        self.assertEqual(now, ids)
        self.assertEqual(turn_on(ids[:255])[1], ids[:255] + ['late'])   # the last place
        out, now = turn_on(['late'] + ids)   # on already: no new one, whatever the list holds
        self.assertIn('refusal 0\n', out)
        self.assertEqual(now[0], 'late')

    def test_a_mod_json_alone_has_a_row(self):
        # a folder with a mod.json and no script, romfs folder or mod.ini, whatever the file holds
        game = Path(self.tmp.name) / 'game'
        for name, text in (('rules', '{"id": "rules", "logic": {}}'), ('nothing', '{"id": "nothing"}')):
            (game / name).mkdir(parents=True)
            (game / name / 'mod.json').write_text(text, encoding='utf-8')
        out = subprocess.run([str(self.scan_exe())], env=dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_SCAN_ON='rules'),
                             capture_output=True, text=True, encoding='utf-8', check=True).stdout
        self.assertNotIn('"rules" in the mods folder is not read', out)
        self.assertEqual([line.split(' ', 3)[1:3] for line in out.splitlines() if line.startswith('row ')],
                         [['nothing', 'romfs'], ['rules', 'romfs']])
        self.assertIn('rules', (game / 'romfs-enabled.txt').read_text(encoding='utf-8'), out)
        mods_dir = self.dest / 'mods'   # and in Setup's
        for name in ('rules', 'Bad Name', 'nothing'):
            (mods_dir / name).mkdir(parents=True)
            (mods_dir / name / 'mod.json').write_text('{"logic": {}}', encoding='utf-8')
        notes = []
        self.assertEqual([(m['id'], m['kind'], m['enabled']) for m in mods.installed(self.dest, notes)],
                         [('nothing', 'romfs', False), ('rules', 'romfs', False)])
        self.assertEqual([(i, p['folder']) for i, p in notes], [('mods.skip_data_name', 'Bad Name')])
        self.assertTrue((mods_dir / 'rules' / 'mod.json').is_file())   # not moved
        mods.set_enabled(self.dest, 'rules', True)
        self.assertEqual((mods_dir / 'romfs-enabled.txt').read_text(), 'rules\n')
        self.assertFalse((mods_dir / 'enabled.txt').is_file() and (mods_dir / 'enabled.txt').read_text())

    def test_a_mod_json_that_names_a_script_is_a_script_mod(self):
        # runtime/mod_package.c reads a folder with no mod.ini whose mod.json names a script as a Lua mod; both mods
        # managers list it as one, leave its folder where it is, and switch its script and its data together
        mods_dir = self.dest / 'mods'
        for folder in ('scripted', 'Bad Script'):
            (mods_dir / folder).mkdir(parents=True)
            (mods_dir / folder / 'mod.json').write_text('{"script": "main.lua", "flags": []}', encoding='utf-8')
            (mods_dir / folder / 'main.lua').write_text('return {}', encoding='utf-8')
        (mods_dir / 'compiled').mkdir()   # WebAssembly, which the game makes ready
        (mods_dir / 'compiled' / 'mod.json').write_text('{"script": "main.wasm", "requires": ["wasm-mods"]}', encoding='utf-8')
        (mods_dir / 'compiled' / 'main.wasm').write_bytes(b'\0asm')
        for folder, script in (('no-name', '.wasm'), ('other', 'main.dll')):   # these name no script, so they are data alone
            (mods_dir / folder).mkdir()
            (mods_dir / folder / 'mod.json').write_text(json.dumps({'script': script}), encoding='utf-8')
        (mods_dir / 'data-only').mkdir()
        (mods_dir / 'data-only' / 'mod.json').write_text('{"flags": []}', encoding='utf-8')   # no script: data or rules alone
        # the game finds the script in these too (runtime/mod_json.h), so neither is data alone
        for folder, text in (('bom', '\ufeff{"script": "main.lua"}'), ('slip', '{"script": "main.lua", "flags": [,]}')):
            (mods_dir / folder).mkdir()
            (mods_dir / folder / 'mod.json').write_text(text, encoding='utf-8')
        for sub in ('a/romfs', 'b/romfs'):   # not usable, so not a mod of data alone either
            (mods_dir / 'two' / sub).mkdir(parents=True)
            (mods_dir / 'two' / sub / 'x').write_text('x')
        (mods_dir / 'two' / 'mod.json').write_text('{}', encoding='utf-8')
        (mods_dir / 'Bad Data').mkdir()
        (mods_dir / 'Bad Data' / 'mod.json').write_text('{}', encoding='utf-8')
        (mods_dir / 'nested').mkdir()   # a "script" inside a member is not the package's script
        (mods_dir / 'nested' / 'mod.json').write_text('{"pages": [{"script": "main.lua"}]}', encoding='utf-8')
        linked = []   # links are not followed: neither folder is a mod of data alone
        try:
            for name, link, target in (('link-card', 'mod.json', 'data-only/mod.json'), ('link-files', 'romfs', 'two/a/romfs')):
                (mods_dir / name).mkdir()
                os.symlink(mods_dir / target, mods_dir / name / link, target_is_directory=link == 'romfs')
                linked.append(('mods.skip_no_romfs', name))
            (mods_dir / 'link-files' / 'mod.json').write_text('{}', encoding='utf-8')
        except OSError:   # Windows without the right to make links
            shutil.rmtree(mods_dir / 'link-card')
        game = Path(self.tmp.name) / 'game'
        shutil.copytree(mods_dir, game, symlinks=True)
        notes = []
        rows = {m['id']: m['kind'] for m in mods.installed(self.dest, notes)}
        rows.pop('link-files', None)   # Setup lists any folder with a romfs, a linked one too
        self.assertEqual(rows, {'scripted': 'lua', 'compiled': 'lua', 'bom': 'lua', 'slip': 'lua', 'data-only': 'romfs', 'nested': 'romfs',
                                'no-name': 'romfs', 'other': 'romfs'})
        self.assertEqual(sorted((i, p['folder']) for i, p in notes),
                         [('mods.skip_data_name', 'Bad Data'), ('mods.skip_lua_name', 'Bad Script'), *linked,
                          ('mods.skip_two_romfs', 'two')])
        self.assertTrue((mods_dir / 'scripted' / 'main.lua').is_file())   # not moved
        mods.set_enabled(self.dest, 'scripted', True)
        self.assertEqual((mods_dir / 'enabled.txt').read_text(), 'scripted\n')
        self.assertEqual((mods_dir / 'romfs-enabled.txt').read_text(), 'scripted\n')
        mods.set_enabled(self.dest, 'scripted', False)
        mods.set_enabled(self.dest, 'compiled', True)
        self.assertEqual((mods_dir / 'enabled.txt').read_text(), 'compiled\n')
        self.assertEqual((mods_dir / 'romfs-enabled.txt').read_text(), 'compiled\n')
        (mods_dir / 'mod-status.txt').write_text("compiled\tnot applied\tThis mod's code can't be used: too short.\n", encoding='utf-8')
        self.assertEqual([m['unfit'] for m in mods.installed(self.dest) if m['id'] == 'compiled'], ["This mod's code can't be used: too short."])
        mods.set_enabled(self.dest, 'compiled', False)
        self.assertEqual((mods_dir / 'enabled.txt').read_text(), '')
        self.assertEqual((mods_dir / 'romfs-enabled.txt').read_text(), '')
        mods.set_enabled(self.dest, 'data-only', True)   # in the game-file mods' list alone
        self.assertEqual((mods_dir / 'enabled.txt').read_text(), '')
        self.assertEqual((mods_dir / 'romfs-enabled.txt').read_text(), 'data-only\n')
        # the game's library (runtime/mod_library.c) reads the same folders the same way
        exe = self.scan_exe()
        out = subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(game)), capture_output=True, text=True,
                             encoding='utf-8', check=True).stdout.splitlines()
        self.assertEqual([line.split(' ', 3)[1:3] for line in out if line.startswith('row ')],
                         [['bom', 'lua'], ['compiled', 'lua'], ['data-only', 'romfs'], ['nested', 'romfs'], ['no-name', 'romfs'],
                          ['other', 'romfs'], ['scripted', 'lua'], ['slip', 'lua']])
        game_notes = [line for line in out if line.startswith('note ')]
        self.assertEqual(len(game_notes), 3 + len(linked), game_notes)
        self.assertTrue(any('"two"' in n and 'more than one' in n for n in game_notes), game_notes)
        self.assertTrue(any('Bad Script' in n and 'script mod' in n for n in game_notes), game_notes)
        self.assertTrue(any('Bad Data' in n and 'script mod' not in n for n in game_notes), game_notes)

    def test_a_mod_that_only_draws_or_only_has_a_page_has_a_row(self):
        for card in ('{"id": "draws", "draw": "main.wasm"}', '{"id": "draws", "menu": {"screen": "main.wasm"}}'):
            with self.subTest(card=card):
                self.module_row(card)

    def module_row(self, card):
        # a mod.json with "draw" and no script, romfs folder or mod.ini (docs/wasm-mods.md), as the example that draws: data alone
        game, mods_dir = Path(self.tmp.name) / 'game', self.dest / 'mods'
        for root in (game, mods_dir):
            shutil.rmtree(root, ignore_errors=True)
            (root / 'draws').mkdir(parents=True)
            (root / 'draws' / 'mod.json').write_text(card, encoding='utf-8')
        out = subprocess.run([str(self.scan_exe())], env=dict(os.environ, XCX_MOD_DIR=str(game), XCX_MOD_SCAN_ON='draws'),
                             capture_output=True, text=True, encoding='utf-8', check=True).stdout
        self.assertNotIn('is not read', out)
        self.assertIn('draws', (game / 'romfs-enabled.txt').read_text(encoding='utf-8'), out)
        notes = []   # and in Setup's
        self.assertEqual([(m['id'], m['kind'], m['enabled']) for m in mods.installed(self.dest, notes)], [('draws', 'romfs', False)])
        self.assertEqual(notes, [])
        mods.set_enabled(self.dest, 'draws', True)
        self.assertEqual((mods_dir / 'romfs-enabled.txt').read_text(), 'draws\n')
        self.assertFalse((mods_dir / 'enabled.txt').is_file() and (mods_dir / 'enabled.txt').read_text())

    def test_no_more_than_64_lua_mods_are_on(self):
        # the game runs the first 64 Lua mods in enabled.txt (runtime/mod_package.c); both mods managers refuse a 65th
        # and name the ones a list edited by hand leaves off
        mods_dir = self.dest / 'mods'
        for i in range(66):
            (mods_dir / f'lua{i:02d}').mkdir(parents=True)
            (mods_dir / f'lua{i:02d}' / 'mod.ini').write_text(f'id=lua{i:02d}\napi=2\n', encoding='utf-8')
            (mods_dir / f'lua{i:02d}' / 'main.lua').write_text('return {}', encoding='utf-8')
        for i in range(64):
            mods.set_enabled(self.dest, f'lua{i:02d}', True)
        with self.assertRaises(mods.ModError) as e:
            mods.set_enabled(self.dest, 'lua64', True)
        self.assertEqual(e.exception.args[0], 'mods.lua_limit')
        self.assertEqual(len(mods.read_list(mods_dir / 'enabled.txt')), 64)
        mods.set_enabled(self.dest, 'lua00', True)   # one already on is no new one
        game = Path(self.tmp.name) / 'game'
        shutil.copytree(mods_dir, game)
        exe = self.scan_exe()
        run = lambda **env: subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(game), **env),
                                           capture_output=True, text=True, encoding='utf-8', check=True).stdout
        out = run(XCX_MOD_SCAN_ON='lua64')
        self.assertIn('message 1 lua64 stays off: only 64 script mods can be on at once', out)
        self.assertIn(f'refusal {self.LUA_LIMIT}\n', out)   # for the menu's sentence in the player's language
        self.assertNotIn('lua64', (game / 'enabled.txt').read_text())
        # a list edited by hand past 64: the last two named, in both
        for d in (mods_dir, game):
            (d / 'enabled.txt').write_text(''.join(f'lua{i:02d}\n' for i in range(66)), encoding='utf-8')
        notes = []
        mods.installed(self.dest, notes)
        self.assertIn(('mods.lua_over_limit', {'mods': 'lua64, lua65', 'max': 64}), notes)
        out = run().splitlines()
        self.assertTrue(any(line.startswith('note 1 Only 64 script mods run at once') and 'lua64, lua65 stay off' in line
                            for line in out))
        self.assertEqual([line for line in out if line.startswith('over ')], ['over lua64', 'over lua65'])   # their rows say so
        # one over: "stays"; far over: the note names what fits and counts the rest ("and N more"), never cut mid-name
        (game / 'enabled.txt').write_text(''.join(f'lua{i:02d}\n' for i in range(65)), encoding='utf-8')
        self.assertTrue(any(line.startswith('note 1 Only 64 script mods') and 'lua64 stays off' in line for line in run().splitlines()))
        for i in range(66, 110):
            (game / f'lua{i:03d}').mkdir()
            (game / f'lua{i:03d}' / 'mod.ini').write_text(f'id=lua{i:03d}\napi=2\n', encoding='utf-8')
            (game / f'lua{i:03d}' / 'main.lua').write_text('return {}', encoding='utf-8')
        (game / 'enabled.txt').write_text(''.join(f'lua{i:02d}\n' for i in range(66)) + ''.join(f'lua{i:03d}\n' for i in range(66, 110)),
                                          encoding='utf-8')
        out = run().splitlines()
        self.assertRegex(next(line for line in out if line.startswith('what 7|')), r'^what 7\|lua64, lua65, .*, \+\d+\|64$')
        note = [line for line in out if line.startswith('note 1 Only 64 script mods')]
        self.assertEqual(len(note), 1)
        self.assertRegex(note[0], r'lua\d+ and \d+ more stay off')

    def test_mods_past_the_game_list_are_counted(self):
        # the game's list holds MODLIB_ROWS (512) rows; the rest are not dropped without a word: the tab says how many
        exe = self.scan_exe()
        game = Path(self.tmp.name) / 'many'
        for i in range(520):
            (game / f'mod{i:03d}' / 'romfs' / 'bdat').mkdir(parents=True)
        out = subprocess.run([str(exe)], env=dict(os.environ, XCX_MOD_DIR=str(game)), capture_output=True, text=True,
                             encoding='utf-8', check=True).stdout.splitlines()
        self.assertEqual(sum(line.startswith('row ') for line in out), 512)
        self.assertIn('hidden 8', out)

    def test_zip_for_another_game(self):
        with self.assertRaises(mods.ModError) as e:
            mods.add_archive(self.dest, self.zip(['atmosphere/contents/0100000000010000/romfs/x.bin']), 'other')
        self.assertEqual(e.exception.id, 'mods.zip_other_game')
        mods.add_archive(self.dest, self.zip(['atmosphere/contents/0100453019AA8000/romfs/x.bin']), 'ours')
        self.assertEqual(self.files('ours'), ['x.bin'])

    def test_an_archive_named_like_a_wrapper_folder_stays_a_mod(self):
        # romfs.zip installed as mods/romfs, which the next listing took for a bare romfs folder and moved away, off
        for name, mid in (('RomFS', 'mod-romfs'), ('atmosphere', 'mod-atmosphere'),
                          ('contents', 'mod-contents'), ('ABCDEF0123456789', 'mod-abcdef0123456789')):
            with self.subTest(name=name):
                path = Path(self.tmp.name) / f'{name}.zip'
                make_zip(path, ['romfs/bdat/x.bdat'])
                self.assertEqual(mods.add_archive(self.dest, path), mid)
                mods.set_enabled(self.dest, mid, True)
                self.assertEqual([(r['name'], r['enabled']) for r in mods.status(self.dest, []) if r['id'] == mid],
                                 [(name, True)])
                self.assertEqual(self.files(mid), ['bdat/x.bdat'])

    def test_an_id_that_is_no_mods_folder_is_refused(self):
        # a wrapper folder's name would be moved away, and a mod named like a file of the manager's would take its place
        path = Path(self.tmp.name) / 'a.zip'
        make_zip(path, ['romfs/bdat/x.bdat'])
        root = self.dest / 'mods'
        root.mkdir(exist_ok=True)
        (root / 'library.json').write_text('{}', encoding='utf-8')
        for mid in ('romfs', 'contents', 'abcdef0123456789', 'library.json', 'library.json.new', 'enabled.txt', 'mod-status.txt',
                    'providers-enabled.txt', 'cheats-enabled.txt'):
            with self.subTest(mid):
                with self.assertRaises(mods.ModError) as e:
                    mods.add_archive(self.dest, path, mid)
                self.assertEqual(e.exception.id, 'mods.bad_id')
                self.assertIn(mid, mods.english_catalog()['mods.bad_id'].format(**e.exception.params))
        self.assertEqual([p.name for p in root.iterdir()], ['library.json'])
        named = Path(self.tmp.name) / 'library.json.zip'
        make_zip(named, ['romfs/bdat/x.bdat'])
        self.assertEqual(mods.add_archive(self.dest, named), 'mod-library.json')
        self.assertEqual(mods.add_archive(self.dest, path, 'library'), 'library')

    def test_a_broken_entry_leaves_the_others(self):
        full = lambda mid, **more: dict(self.hosted(mid, {'mod.json': b'{"logic": {}}'}, kind='romfs')[0], **more)
        lua = lambda mid, **more: dict(self.hosted(mid, {'mod.ini': b'x', 'main.lua': b'x'})[0], **more)
        index = self.write_library([full('list', kind=['romfs']), full('dict', kind={}), full('parts', parts=7), full('word', parts=True),
                                    lua('lua-parts', parts=7), full('library.json'), full('library.json', install=4), full('good')])
        self.assertEqual(list(index), ['good'])
        self.assertEqual([r['id'] for r in mods.status(self.dest, index.values())], ['good'])

    def test_two_archives_named_like_a_wrapper_folder_are_two_mods(self):
        for name, mid in (('romfs', 'mod-romfs'), ('ABCDEF0123456789', 'mod-abcdef0123456789')):
            with self.subTest(name=name):
                path, ids = Path(self.tmp.name) / f'{name}.zip', [mid, mid + '-2']
                for n, want in enumerate(ids, 1):
                    make_zip(path, [f'romfs/bdat/{n}.bdat'])
                    self.assertEqual(mods.add_archive(self.dest, path), want)
                    mods.set_enabled(self.dest, want, True)
                    rows = {r['id']: r['enabled'] for r in mods.status(self.dest, []) if r['id'].startswith(mid)}
                    self.assertEqual(rows, dict.fromkeys(ids[:n], True))
                    for i, got in enumerate(ids[:n], 1):
                        self.assertEqual(self.files(got), [f'bdat/{i}.bdat'])

    def test_a_message_may_name_a_mod_by_its_id(self):
        # {id} in a message was taken for the message's own id: a TypeError in place of the sentence
        from installer.guilogic import Catalog
        cat, notes = Catalog('en'), []
        (self.dest / 'mods' / 'By Hand' / 'romfs').mkdir(parents=True)
        mods.installed(self.dest, notes)
        self.assertEqual([i for i, _ in notes], ['mods.moved'])
        self.assertIn('is now the mod by-hand', cat(notes[0][0], **notes[0][1]))
        with self.assertRaises(mods.ModError) as e:
            mods.remove(self.dest, 'nobody')
        self.assertEqual(cat(e.exception.id, **e.exception.params), 'nobody is not installed.')
        path = Path(self.tmp.name) / 'a.zip'
        make_zip(path, ['romfs/x.bin'])
        for mid in ('con.author', 'Bad Id'):   # the first is a device's name to Windows
            with self.assertRaises(mods.ModError) as e:
                mods.add_archive(self.dest, path, mid)
            self.assertIn(f'"{mid}" is not a usable mod name', cat(e.exception.id, **e.exception.params))

    def test_slug(self):
        for text, mid in (('Unburger Patch', 'unburger-patch'), ('  Tatsu -- Potato v1.2 ', 'tatsu-potato-v1.2'),
                          ('2.0 fix', 'mod-2.0-fix'), ('Мод', 'mod'), ('x' * 80, 'x' * 64)):
            self.assertEqual(mods.slug(text), mid)
            self.assertTrue(mods.valid_id(mods.slug(text)))

    def test_download_check(self):
        data = b'x' * 1000
        real = mods.opener
        mods.opener = lambda url: io.BytesIO(data)
        try:
            out = Path(self.tmp.name) / 'd.bin'
            mods.download('https://example.invalid/a', 1000, hashlib.sha256(data).hexdigest(), out)
            for size, sha in ((1000, '0' * 64), (999, hashlib.sha256(data).hexdigest())):
                with self.assertRaises(mods.ModError):
                    mods.download('https://example.invalid/a', size, sha, out)
        finally:
            mods.opener = real
        with self.assertRaises(mods.ModError):
            mods.opener('http://example.invalid/a')


if __name__ == '__main__':
    unittest.main()
