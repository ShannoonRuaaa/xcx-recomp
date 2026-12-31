"""--game: a folder with the extracted game or a .nup; anything else is refused only when the game is needed.

Also what an update of an install made by an earlier release rests on: such a folder names inputs this release no longer
takes (a packed game file, an update, add-on content, keys), and must update without the game. No game data here.

Run: python tests/installer_game_test.py -v
"""
import contextlib
import errno
import hashlib
import io
import json
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import cli, extracted, game_files, layout, state, steps  # noqa: E402
from installer.runner import Context, InstallError  # noqa: E402

CODE = {name: name.encode() for name in ('main', 'sdk', 'subsdk0', 'rtld', 'main.npdm')}
IMAGE = b'the merged image'
sha = lambda data: hashlib.sha256(data).hexdigest()   # noqa: E731
EXPECTED = {'version': '2.0.0', 'exefs_sha256': {n: sha(d) for n, d in CODE.items()},
            'romfs': {'sha256': sha(IMAGE), 'size': len(IMAGE)}}


class Folders(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        for patch in (mock.patch.object(steps, 'expected_of', lambda ctx, version: EXPECTED),
                      mock.patch.object(steps.game_check, 'index_romfs', lambda path: [])):
            patch.start()
            self.addCleanup(patch.stop)

    def game(self, name, image=IMAGE, index=None):
        folder = self.dir / name
        (folder / 'exefs').mkdir(parents=True)
        (folder / 'romfs').mkdir()
        for n, data in CODE.items():
            (folder / 'exefs' / n).write_bytes(data)
        (folder / 'romfs' / 'romfs.bin').write_bytes(image)
        if index:
            (folder / 'romfs' / 'index.json').write_text(json.dumps(index))
        return folder

    def context(self, dest, game=None, recorded=None):
        options = SimpleNamespace(game=game, extracted=None)
        if game:
            game_files.resolve(options, self.dir / 'temp')
        return Context(mock.Mock(release='new', expected=lambda v:
                       ROOT / 'tools' / 'data' / f'expected-xcx-{v}.json'), dest, self.dir / 'temp', mock.Mock(), options,
                       state=recorded)


class GameTest(Folders):
    def resolve(self, path):
        options = SimpleNamespace(game=path)
        game_files.resolve(options, self.dir / 'temp')
        return options

    def test_a_folder_is_taken(self):
        found = self.resolve(self.game('game'))
        self.assertIsNone(found.game_error)
        self.assertEqual(found.extracted['image'], self.dir / 'game' / 'romfs' / 'romfs.bin')

    def test_anything_else_says_so_when_the_game_is_needed(self):
        packed = self.dir / 'game.xci'
        packed.write_bytes(b'x' * 4096)
        (self.dir / 'folder').mkdir()
        for path, id in ((packed, 'check.game_not_supported'), (self.dir / 'folder', 'check.game_not_supported'),
                         (self.dir / 'gone.nup', 'check.input_missing')):
            with self.subTest(path.name):
                options = self.resolve(path)
                self.assertIsNone(options.extracted)
                with self.assertRaises(InstallError) as caught:
                    steps.Check().inputs(SimpleNamespace(options=options))
                self.assertEqual((caught.exception.id, caught.exception.params['path']), (id, str(path)))
        with self.assertRaises(InstallError) as caught:
            steps.Check().inputs(SimpleNamespace(options=SimpleNamespace()))
        self.assertEqual(caught.exception.id, 'check.inputs_needed')

    def test_an_install_folder_packed_from_loose_files_is_taken(self):
        packed = b'packed by the setup'
        table = {'version': '2.0.0', 'romfs_sha256': sha(IMAGE), 'files': {
            extracted.path_key('a'): [6, sha(b'packed')], extracted.path_key('b/c'): [5, sha(b'setup')]}}
        patch = mock.patch.object(steps.extracted, 'table_of', lambda *_: table)
        patch.start()
        self.addCleanup(patch.stop)
        files = [{'path': 'a', 'offset': 0, 'size': 6}, {'path': 'b/c', 'offset': 14, 'size': 5}]
        index = {'status': 'pass', 'romfs_sha256': sha(packed), 'romfs_size': len(packed), 'files': files,
                 'source_sha256': sha(IMAGE)}
        # one without its size, on another disk: checked and copied all the same
        bare = {k: v for k, v in index.items() if k != 'romfs_size'}
        with mock.patch.object(steps.extracted.os, 'link', side_effect=OSError('another disk')):
            ctx = self.context(self.game('installed'), self.game('bare', packed, bare))
            steps.Extract().run(ctx)
        self.assertEqual((ctx.dest / 'romfs' / 'romfs.bin').read_bytes(), packed)
        # an index.json that vouches for an image of something else, or lists other files than the game's
        a, bc = files
        for n, bad in enumerate((None, 'x', ['x'], [a], [a, a], [a, bc, a], [a, bc | {'path': '../../x'}],
                                 [a, bc | {'path': '/b/c'}], [a, bc | {'offset': 13}], [a, bc | {'offset': -5}],
                                 [a, bc | {'size': 1 << 70}], [a, bc | {'offset': 1 << 70}])):
            with self.subTest(files=bad):
                source = self.game(f'bad{n}', packed, index | {'files': bad})
                self.refused('extract.romfs_mismatch', steps.Extract().run, self.context(self.dir / f'to{n}', source))
        ctx = self.context(self.dir / 'new', self.game('old', packed, index))
        steps.Extract().run(ctx)
        self.assertEqual(json.loads((ctx.dest / 'romfs' / 'index.json').read_text()), index)
        self.assertEqual((ctx.dest / 'romfs' / 'romfs.bin').read_bytes(), packed)
        # the same record beside an image that is not the one it describes
        ctx = self.context(self.dir / 'other', self.game('changed', b'packed by the sEtup', index))
        with self.assertRaises(InstallError) as caught:
            steps.Extract().run(ctx)
        self.assertEqual(caught.exception.id, 'extract.romfs_mismatch')

    def test_the_install_folder_is_not_its_own_source(self):
        dest = self.game('install')
        with self.assertRaises(InstallError) as caught:
            steps.Extract().run(self.context(dest, dest))
        self.assertEqual(caught.exception.id, 'check.game_is_dest')
        self.assertEqual((dest / 'exefs' / 'main').read_bytes(), b'main')

    def test_a_game_put_inside_the_install_is_refused_and_kept(self):
        dest = self.game('install')
        inside = self.game('install/romfs/copy')
        linked = self.dir / 'linked'   # its own exefs, but its RomFS is the install's
        (linked / 'exefs').mkdir(parents=True)
        for n, data in CODE.items():
            (linked / 'exefs' / n).write_bytes(data)
        sources = [inside]
        if link_folder(dest / 'romfs', linked / 'romfs'):
            sources.append(linked)
        for source in sources:
            with self.subTest(source=source.name):
                ctx = self.context(dest, source)
                for step in (lambda: steps.Check().inputs(ctx), lambda: steps.Extract().run(ctx)):
                    with self.assertRaises(InstallError) as caught:
                        step()
                    self.assertEqual(caught.exception.id, 'check.game_is_dest')
                self.assertEqual((inside / 'exefs' / 'main').read_bytes(), b'main')
                self.assertEqual((dest / 'romfs' / 'romfs.bin').read_bytes(), IMAGE)

    def test_read_only_game_files_can_be_replaced_later(self):
        source, dest = self.game('source'), self.dir / 'install'
        files = [source / 'exefs' / 'main', source / 'romfs' / 'romfs.bin']
        for f in files:
            f.chmod(stat.S_IREAD)
            self.addCleanup(f.chmod, stat.S_IREAD | stat.S_IWRITE)
        for _ in range(2):
            ctx = self.context(dest, source)
            ctx.forced = {'extract'}
            steps.Extract().run(ctx)
        self.assertEqual((dest / 'romfs' / 'romfs.bin').read_bytes(), IMAGE)
        self.assertFalse(files[1].stat().st_mode & stat.S_IWRITE)   # the player's file keeps its mark

    def test_a_path_that_cannot_be_read_matters_only_when_the_game_is_needed(self):
        with mock.patch.object(game_files.extracted, 'find', side_effect=PermissionError('denied')):
            ctx = self.context(self.dir / 'install', self.game('locked'))
        self.refused('check.input_unreadable', steps.Check().inputs, ctx)
        full = OSError(errno.ENOSPC, 'No space left on device')   # the temp disk's fault, not the game's
        self.assertIs(game_files.unreadable(full, self.dir), full)

    def refused(self, id, step, ctx):
        with self.assertRaises(InstallError) as caught:
            step(ctx)
        self.assertEqual(caught.exception.id, id)
        return caught.exception.params

    def test_the_install_folder_under_another_name_is_not_its_own_source(self):
        dest = self.game('install')
        names = [str(self.dir / 'link')]
        link_folder(dest, self.dir / 'link')
        if os.name == 'nt':   # a long-path form and a network name
            names += ['\\\\?\\' + str(dest), '\\\\localhost\\' + str(dest).replace(':', '$', 1)]
        for name in names:
            if not os.path.exists(name):   # this system makes no such name
                continue
            with self.subTest(name=name[:12]):
                self.refused('check.game_is_dest', steps.Extract().run, self.context(dest, Path(name)))
                self.assertEqual((dest / 'exefs' / 'main').read_bytes(), b'main')

    def test_every_file_the_game_checks_at_its_start_is_checked_first(self):
        for name in ('main.npdm', 'sdk'):
            for damage in (lambda f: f.unlink(), lambda f: f.write_bytes(b'other')):
                source = self.game(f'source-{len(list(self.dir.iterdir()))}')
                damage(source / 'exefs' / name)
                with self.subTest(name=name):
                    params = self.refused('extract.exefs_mismatch', steps.Check().versions,
                                          self.context(self.dir / 'new', source))
                    self.assertEqual(params['modules'], name)

    def test_a_bad_or_vanished_game_leaves_the_installed_code(self):
        dest, bad, gone = self.game('install'), self.game('bad'), self.game('gone')
        (bad / 'exefs' / 'sdk').write_bytes(b'other')
        self.refused('extract.exefs_mismatch', steps.Extract().run, self.context(dest, bad))
        ctx = self.context(dest, gone)
        gone.rename(self.dir / 'unplugged')
        self.refused('check.input_missing', steps.Check().versions, ctx)
        self.refused('check.input_missing', steps.Extract().run, ctx)
        self.assertEqual({f.name: f.read_bytes() for f in (dest / 'exefs').iterdir()}, CODE)
        self.assertFalse((dest / 'exefs.part').exists())

    def test_an_image_without_a_file_table_is_the_wrong_game_data(self):
        ctx = self.context(self.dir / 'install', self.game('cut', b'cut short'))
        with mock.patch.object(steps.game_check, 'index_romfs', side_effect=ValueError('RomFS header')):
            self.refused('extract.romfs_mismatch', steps.Extract().run, ctx)

    def test_a_failed_swap_keeps_the_installed_code(self):
        dest, rename = self.game('install'), steps.rename

        def fails(src, dst):
            if src.name == 'exefs.part':
                raise PermissionError('held by a scanner')
            rename(src, dst)

        with mock.patch.object(steps, 'rename', fails), self.assertRaises(PermissionError):
            steps.Extract().run(self.context(dest, self.game('source')))
        self.assertEqual({f.name: f.read_bytes() for f in (dest / 'exefs').iterdir()}, CODE)
        self.assertEqual(sorted(f.name for f in dest.iterdir()), ['exefs', 'romfs'])
        (dest / 'exefs').rename(dest / 'exefs.old')   # killed between the two renames
        with mock.patch.object(steps.extracted, 'copy_files', side_effect=OSError('stopped')), self.assertRaises(OSError):
            steps.Extract().run(self.context(dest, self.dir / 'source'))
        self.assertEqual((dest / 'exefs' / 'main').read_bytes(), b'main')

    def test_an_install_whose_code_folder_is_a_link_is_repaired(self):
        dest, kept = self.game('install'), self.dir / 'kept'
        (dest / 'exefs').rename(kept)
        if not link_folder(kept, dest / 'exefs'):
            self.skipTest('no links here')
        steps.Extract().run(self.context(dest, self.game('source')))
        self.assertEqual((dest / 'exefs' / 'main').read_bytes(), b'main')
        self.assertEqual((kept / 'main').read_bytes(), b'main')

    def test_errors_name_the_side_they_come_from(self):
        source = self.game('source')
        ctx = self.context(self.dir / 'new', source)
        for name in ('main', 'sdk'):
            real = steps.game_check.sha256

            def denied(path):
                if path.name == name:
                    raise PermissionError(errno.EACCES, 'Permission denied', str(path))
                return real(path)

            with self.subTest(name), mock.patch.object(steps.game_check, 'sha256', denied):
                self.refused('check.input_unreadable', steps.Check().versions, ctx)
        broken = OSError(errno.EIO, 'I/O error', str(source / 'exefs' / 'main'))
        self.assertEqual(game_files.unreadable(broken, source).id, 'check.input_damaged')
        temp = PermissionError(errno.EACCES, 'Permission denied', str(self.dir / 'temp' / 'nup'))
        self.assertIs(game_files.unreadable(temp, source), temp)

    def test_a_wrong_game_leaves_the_installed_data(self):
        wrong = self.game('wrong', b'not the merged image')
        loose = self.game('loose')
        (loose / 'romfs' / 'romfs.bin').rename(loose / 'romfs' / 'a.bin')
        table = {'version': '2.0.0', 'files': {'no such file': [1, 'x']}, 'romfs_sha256': sha(IMAGE)}
        for source, error in ((wrong, 'extract.romfs_mismatch'), (loose, 'check.romfs_files_wrong')):
            for forced in (True, False):
                with self.subTest(source.name, forced=forced), \
                        mock.patch.object(steps.extracted, 'table_of', lambda *_: table):
                    dest = self.game(f'install {source.name} {forced}')   # no index.json: not verified
                    ctx = self.context(dest, source)
                    ctx.forced = {'extract'} if forced else set()
                    self.refused(error, steps.Extract().run, ctx)
                    self.assertEqual((dest / 'romfs' / 'romfs.bin').read_bytes(), IMAGE)

    def test_a_cancel_between_the_two_renames_puts_the_code_back(self):
        dest, rename = self.game('install'), steps.rename

        def cancelled(src, dst):
            if src.name == 'exefs.part':
                raise KeyboardInterrupt
            rename(src, dst)

        with mock.patch.object(steps, 'rename', cancelled), self.assertRaises(KeyboardInterrupt):
            steps.Extract().run(self.context(dest, self.game('source')))
        self.assertEqual((dest / 'exefs' / 'main').read_bytes(), b'main')

    def test_an_old_file_held_open_does_not_fail_a_finished_swap(self):
        dest, remove = self.game('install'), steps.remove

        def held(path):
            if path.name == 'exefs.old' and path.exists():
                raise PermissionError('held by a scanner')
            remove(path)

        with mock.patch.object(steps, 'remove', held):
            steps.Extract().run(self.context(dest, self.game('source')))
        self.assertTrue((dest / 'exefs.old').is_dir())
        steps.Extract().run(self.context(dest, self.dir / 'source'))
        self.assertFalse((dest / 'exefs.old').exists())

    def test_an_install_folder_inside_the_games_code_folder(self):
        source = self.game('source')
        dest = source / 'exefs' / 'install'
        steps.Extract().run(self.context(dest, source))
        self.assertEqual(sorted(p.name for p in (dest / 'exefs').iterdir()), sorted(CODE))

    @unittest.skipIf(os.name == 'nt', 'a read-only folder holds its files only off Windows')
    def test_a_read_only_code_folder_can_be_replaced(self):
        source, dest = self.game('source'), self.game('install')
        for folder in (source / 'exefs', dest / 'exefs'):   # the installed one as an earlier release copied it
            folder.chmod(0o555)
            self.addCleanup(lambda f=folder: f.exists() and f.chmod(0o755))
        for _ in range(2):
            steps.Extract().run(self.context(dest, source))
        self.assertEqual(sorted(p.name for p in dest.iterdir()), ['exefs', 'profile', 'romfs'])

    def linked_add_ons(self):
        """An install whose aoc is a link to the player's own folder mine/aoc, which holds add-on content 1."""
        mine, dest = self.game('mine'), self.game('install')
        (mine / 'aoc' / '1').mkdir(parents=True)
        (mine / 'aoc' / '1' / 'a.bin').write_bytes(b'mine')
        if not link_folder(mine / 'aoc', dest / 'aoc'):
            self.skipTest('no links here')
        return mine, dest

    def test_add_on_content_the_install_links_to_is_not_moved(self):
        mine, dest = self.linked_add_ons()
        before = (mine / 'aoc' / '1').stat().st_ino
        self.assertEqual(steps.Dlc().run(self.context(dest, mine)), {'indices': []})
        self.assertEqual((mine / 'aoc' / '1').stat().st_ino, before)

    def test_the_players_own_add_on_content_behind_a_link_is_kept(self):
        mine, dest = self.linked_add_ons()
        other = self.game('other')
        for index in ('1', '2'):
            (other / 'aoc' / index).mkdir(parents=True)
            (other / 'aoc' / index / 'a.bin').write_bytes(b'other')
        ctx = self.context(dest, other)
        record = steps.Dlc().run(ctx)
        self.assertEqual(record, {'indices': [2], 'kept': [1]})
        self.assertEqual((mine / 'aoc' / '1' / 'a.bin').read_bytes(), b'mine')
        self.assertTrue(steps.Dlc().current(ctx, record))
        steps.remove(mine / 'aoc' / '1')   # the player takes it away: the next run installs the game's
        self.assertFalse(steps.Dlc().current(ctx, record))
        self.assertEqual(steps.Dlc().run(self.context(dest, other, {'steps': {'dlc': record}})), {'indices': [1, 2]})

    def test_a_game_that_vanishes_during_the_add_on_step_says_so(self):
        source = self.game('source')
        (source / 'aoc' / '1').mkdir(parents=True)
        (source / 'aoc' / '1' / 'a.bin').write_bytes(b'add-on')
        ctx = self.context(self.dir / 'new', source)
        ctx.dest.mkdir()

        def unplugged(*_):
            source.rename(self.dir / 'away')
            raise FileNotFoundError('gone')

        with mock.patch.object(steps.extracted, 'copy_files', unplugged):
            self.refused('check.input_missing', steps.Dlc().run, ctx)

    def test_a_game_that_vanishes_during_the_data_step_says_so(self):
        source = self.game('source')
        ctx = self.context(self.dir / 'new', source)

        def unplugged(*_):
            source.rename(self.dir / 'away')
            raise OSError('gone')

        with mock.patch.object(steps.extracted, 'take_image', unplugged):
            self.refused('check.input_missing', steps.Extract().run, ctx)

    def test_read_only_code_of_an_earlier_release_is_replaced(self):
        dest = self.game('install')
        (dest / 'exefs' / 'main').chmod(stat.S_IREAD)
        steps.Extract().run(self.context(dest, self.game('source')))
        self.assertEqual((dest / 'exefs' / 'main').read_bytes(), b'main')

    def test_a_linked_image_is_installed_as_a_file(self):
        source, real = self.game('source'), self.dir / 'real.bin'
        image = source / 'romfs' / 'romfs.bin'
        image.rename(real)
        try:
            image.symlink_to(real)
        except OSError:
            self.skipTest('no rights to make links')
        ctx = self.context(self.dir / 'install', source)
        steps.Extract().run(ctx)
        real.unlink()
        self.assertEqual((ctx.dest / 'romfs' / 'romfs.bin').read_bytes(), IMAGE)


def link_folder(target, link):
    """A folder link (a junction on Windows, which needs no rights); False when this system makes none."""
    try:
        if os.name == 'nt':
            import _winapi
            _winapi.CreateJunction(str(target), str(link))
        else:
            link.symlink_to(target, target_is_directory=True)
    except OSError:
        return False
    return True


class EarlierInstallTest(Folders):
    """A folder an earlier release built from packed files."""

    def setUp(self):
        super().setUp()
        self.dest = self.game('install', index={'status': 'pass', 'romfs_sha256': sha(IMAGE), 'romfs_size': len(IMAGE)})
        (self.dest / 'aoc' / '1').mkdir(parents=True)
        st = (self.dest / 'romfs' / 'romfs.bin').stat()
        # the two keys as the earlier releases wrote them: the update must arrive at the same ones
        self.record = state.empty('0.2.1') | {'version': '2.0.0', 'lang': 'en-US', 'inputs': {
            'base': {'name': 'game.xci', 'size': 1, 'mtime_ns': 1, 'sha256': 'ab'},
            'update': {'name': 'update.nsp', 'size': 1, 'mtime_ns': 1, 'sha256': 'cd'}},
            'paths': {n: str(self.dir / f'gone.{n}') for n in ('base', 'update', 'keys')} | {'dlc': [str(self.dir / 'a.nsp')]}}
        self.record['steps'] = {
            'extract': {'key': 'set in plan()', 'release': '0.2.1', 'romfs_size': st.st_size, 'romfs_mtime_ns': st.st_mtime_ns},
            'dlc': {'key': 'made from the add-on files', 'release': '0.2.1', 'indices': [1]}}

    def plan(self, game=None):
        ctx = self.context(self.dest, game, json.loads(json.dumps(self.record)))
        ctx.state['steps']['extract']['key'] = steps.Extract().key(ctx)
        ctx.steps = [steps.Extract(), steps.Dlc()]
        ctx.plan()
        return ctx

    def test_updates_without_the_game(self):
        packed = self.dir / 'game.xci'
        packed.write_bytes(b'x')
        for game in (None, packed, self.dir / 'gone.nsp', self.dest):
            with self.subTest(game=game):
                ctx = self.plan(game)
                self.assertEqual(ctx.mode, 'update')
                self.assertEqual(ctx.runs, {'extract': False, 'dlc': False})
                self.assertEqual(ctx.verify_kept('check'), [])   # another release's output is checked in full
                self.assertEqual(ctx.runs, {'extract': False, 'dlc': False})

    def test_a_damaged_one_asks_for_the_game(self):
        (self.dest / 'exefs' / 'main').write_bytes(b'other')
        ctx = self.plan()
        self.assertTrue(ctx.will_run('extract'))
        with self.assertRaises(InstallError) as caught:
            steps.Check().inputs(ctx)
        self.assertEqual(caught.exception.id, 'check.inputs_needed')

    def test_a_moved_install_does_not_ask_for_the_game(self):
        """Another file date, as a copy to another disk leaves: the hash decides, also for this release's own record."""
        image = self.dest / 'romfs' / 'romfs.bin'
        for release in ('0.2.1', 'new'):
            for data, failed in ((IMAGE, []), (IMAGE[::-1], ['extract'])):
                with self.subTest(release=release, failed=failed):
                    self.record['steps']['extract']['release'] = release
                    image.write_bytes(data)
                    os.utime(image, ns=(1, 1_000_000_000))
                    ctx = self.plan()
                    self.assertFalse(ctx.will_run('extract'))
                    self.assertEqual(ctx.verify_kept('check'), failed)
                    self.assertEqual(ctx.will_run('extract'), bool(failed))
                    if not failed:   # the new date is recorded: the next run need not hash again
                        self.assertFalse(steps.Extract().unsure(ctx, ctx.record('extract')))

    def test_a_damaged_index_counts_as_not_verified(self):
        (self.dest / 'romfs' / 'index.json').write_text('{"status": "pa')
        self.assertTrue(self.plan().will_run('extract'))

    def test_a_poorer_add_on_folder_never_replaces_the_installed_one(self):
        good = self.dest / 'aoc' / '1' / 'dlc'
        good.mkdir()
        (good / 'a.bin').write_bytes(b'aaaa')
        (good / 'b.bin').write_bytes(b'bb')
        source = self.game('source')
        folder = source / 'aoc' / '1' / 'dlc'
        folder.mkdir(parents=True)
        for files in ({}, {'a.bin': b'aaaa'}, {'a.bin': b'aaaa', 'b.bin': b'b'}):   # empty, a file gone, one cut short
            with self.subTest(files=sorted(files)):
                for name, data in files.items():
                    (folder / name).write_bytes(data)
                ctx = self.plan(source)
                self.assertFalse(ctx.will_run('dlc'))
                self.assertEqual(steps.Dlc().run(ctx), {'indices': [1]})
                self.assertEqual((good / 'b.bin').read_bytes(), b'bb')
        (folder / 'b.bin').write_bytes(b'bb')
        (source / 'aoc' / '2').mkdir()
        (source / 'aoc' / '2' / 'c.bin').write_bytes(b'c')
        ctx = self.plan(source)
        self.assertTrue(ctx.will_run('dlc'))
        self.assertEqual(steps.Dlc().run(ctx), {'indices': [1, 2]})

    def test_a_nup_keeps_its_add_on_key(self):
        package = self.dir / 'game.nup'
        package.write_bytes(b'x')
        st = package.stat()
        ctx = self.plan()
        ctx.options.extracted = {'nup': package, 'aoc': {'0100453019AA9001': {'a': package}}}
        self.assertEqual(steps.Dlc().key(ctx), steps.fingerprint(
            'dlc-1', f'nup:{st.st_size}:{st.st_mtime_ns}:0100453019AA9001'))

    def test_the_recorded_keys_are_the_ones_every_release_wrote(self):
        ctx = SimpleNamespace(layout=layout.find(ROOT), state={}, options=SimpleNamespace(), dest=self.dest)
        self.assertEqual((steps.Extract().key(ctx), steps.Dlc().key(ctx)), (KEYS['extract'], KEYS['dlc']))

    def test_a_release_that_changes_only_its_version_compiles_the_game_again(self):
        """The game carries the version: kept from 0.3.0-rc2, it would go on offering 0.3.0 after the update to it."""
        root = self.dir / 'release'
        root.mkdir()
        ctx = SimpleNamespace(layout=layout.release_layout(root), state={}, keys={'lift': 'same'},
                              options=SimpleNamespace(), dest=self.dest)
        keys = []
        with mock.patch.object(steps.subprocess, 'run', return_value=SimpleNamespace(stdout='clang')), \
                mock.patch.object(steps, 'game_version', return_value='2.0.0'):
            for version in ('0.3.0-rc2+973c626', '0.3.0-rc2+973c626', '0.3.0+def5678'):
                (root / 'VERSION').write_text(version + '\n', encoding='utf-8')
                keys.append(steps.Compile().key(ctx))
        self.assertEqual(keys[0], keys[1])
        self.assertNotEqual(keys[1], keys[2])

    def test_command_lines_of_earlier_releases_are_read(self):
        """What RecompLauncher and shortcuts of an earlier release pass, empty inputs included."""
        seen = []
        with mock.patch.object(cli, 'build', lambda args, layout, dest: seen.append(args) or ('ok', None)), \
                contextlib.redirect_stdout(io.StringIO()):
            for argv in (['--base', 'g.xci', '--update=u.nsp', '--dlc=', '--keys=prod.keys', '--dlss-file='],
                         ['--base', 'g.xci', '--update=', '--dlc=a.nsp', '--keys='],
                         ['--base=', '--dlc', 'a.nsp', 'b.nsp'], ['--game', 'folder'], []):
                self.assertEqual(cli.main([*argv, '--lang', 'auto', '--dest', str(self.dest)]), 0)
        self.assertEqual([a.game and str(a.game) for a in seen], ['g.xci', 'g.xci', None, 'folder', None])


KEYS = {'extract': '4019b8c7185e4a8daf4b0b4529e64688f8241b738ef8126b928192a554d94c0d', 
        'dlc': '905c09d0fd2d368d0a1d17f2f157029e73ad8a8bae277e67eaefd10244af6545'}


if __name__ == '__main__':
    unittest.main()
