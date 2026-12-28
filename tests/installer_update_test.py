"""installer/update.py with fake steps: --apply-update, --stage, --apply-staged and --rollback through cli.main, the
save backups, result.json and progress.txt, the exit codes, waiting for the game and RecompLauncher's refusal. No game
files, no tools; stdlib only.

Run: python tests/installer_update_test.py
"""
import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import cli, ini, mod_folders, runner, state, update  # noqa: E402
from installer import steps as installer_steps  # noqa: E402
from installer.layout import Layout  # noqa: E402

GAME_EXE = 'xcx.exe' if os.name == 'nt' else 'xcx'
# Another helper: takes the lock, says so, and holds it until it is killed
HOLD_LOCK = ('import sys, time; sys.path.insert(0, sys.argv[1]); from installer import update; '
             'assert update.take_lock(sys.argv[2]) is not None; print("locked", flush=True); time.sleep(60)')


class Fake(runner.Step):
    """Stand-ins for the real steps that write what they would, in small: extract romfs/ and exefs/ (needs the game
    files when its key changes, as Check.inputs), lift in the temp folder, compile the exe (its content names the
    release), prepare a seed file, cleanup xcx.ini."""

    def __init__(self, id, transient=False, always=False):
        self.id, self.transient, self.always = id, transient, always

    def key(self, ctx):
        if self.id == 'extract':
            return 'extract:' + FAKE.game
        if self.id == 'lift':
            return f'lift:{ctx.layout.release}:{ctx.keys["extract"]}'
        if self.id in ('compile', 'prepare'):
            return f'{self.id}:{ctx.layout.release}:{ctx.keys["extract"]}'
        return ''

    def current(self, ctx, record):
        if self.id == 'extract':
            return (ctx.dest / 'romfs' / 'romfs.bin').is_file()
        if self.id == 'lift':
            return (ctx.temp / 'gen.out').is_file()
        if self.id == 'compile':
            return (ctx.dest / GAME_EXE).is_file()
        return True

    def run(self, ctx):
        FAKE.ran.append((self.id, ctx.dest.name))
        if self.id == 'check':
            if ctx.will_run('extract') and not getattr(ctx.options, 'game', None):
                raise runner.InstallError('check.inputs_needed')
            return {}
        if FAKE.fail == self.id:
            raise runner.InstallError('compile.failed', code=1, log='x')
        if FAKE.cancel == self.id:
            raise KeyboardInterrupt
        from installer import steps
        FAKE.env.append(steps.job_args())
        FAKE.env.append(('memory', steps.memory_args()))
        if FAKE.tool == self.id:   # a real tool (a sleeping Python) through run_tool, failing when it is killed
            from installer import steps
            script = ctx.temp / 'sleep.py'
            script.parent.mkdir(parents=True, exist_ok=True)
            script.write_text('import time\ntime.sleep(10)\n')
            tool = SimpleNamespace(temp=ctx.temp, reporter=ctx.reporter, layout=SimpleNamespace(python=sys.executable,
                                                                                                 root=ctx.temp))
            code, log = steps.run_tool(tool, self.id, script, [])
            if code:
                raise runner.InstallError('compile.failed', code=code, log=str(log))
        if FAKE.block == self.id:   # a long step: the run waits here until StageWatch stops it (10 s at most)
            end = time.monotonic() + 10
            while time.monotonic() < end:
                time.sleep(0.05)
            FAKE.block = None
        if self.id == 'extract':
            for name in ('romfs', 'exefs'):
                (ctx.dest / name).mkdir(parents=True, exist_ok=True)
            (ctx.dest / 'romfs' / 'romfs.bin').write_text('romfs ' + FAKE.game)
            (ctx.dest / 'exefs' / 'main').write_text('main')
        elif self.id == 'lift':
            ctx.temp.mkdir(parents=True, exist_ok=True)
            (ctx.temp / 'gen.out').write_text('gen')
        elif self.id == 'compile':
            (ctx.dest / GAME_EXE).write_text('exe ' + ctx.layout.release)
            (ctx.dest / 'romfs-index.bin').write_text('index ' + ctx.layout.release)
        elif self.id == 'prepare':
            (ctx.dest / 'seed-programs.bin').write_text('seed ' + ctx.layout.release)
            return {'shaders': ctx.options.prepare_shaders}
        elif self.id == 'cleanup':
            ini.write(ctx.dest, ctx.options.lang if ctx.options.lang != 'auto' else 'en-US')
            (ctx.dest / 'profile').mkdir(exist_ok=True)
        return {}


def fake_steps():
    return [Fake('check', always=True), Fake('extract'), Fake('lift', transient=True), Fake('compile'),
            installer_steps.ModFolders(), Fake('prepare'), Fake('cleanup', always=True)]


FAKE = SimpleNamespace(game='g1', ran=[], fail=None, cancel=None, block=None, env=[], tool=None)


class Bed(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.base = Path(self._tmp.name)
        self.game = self.base / 'game'
        FAKE.game, FAKE.ran, FAKE.fail, FAKE.cancel, FAKE.block, FAKE.env, FAKE.tool = 'g1', [], None, None, None, [], None
        installer_steps.STOPPING.clear()   # a stop test leaves it set
        env = mock.patch.dict(os.environ)
        env.start()
        self.addCleanup(env.stop)
        os.environ.pop('RECOMPLAUNCHER', None)
        self.relaunched = []
        for target, value in (('installer.cli.all_steps', fake_steps),
                              ('installer.update.relaunch', lambda dest: self.relaunched.append(Path(dest))),
                              ('installer.steps.game_running', lambda exe: False)):
            p = mock.patch(target, value)
            p.start()
            self.addCleanup(p.stop)
        self.install('0.2.0')
        (self.game / 'profile' / 'save').mkdir(parents=True)
        (self.game / 'profile' / 'save' / 'slot1.sav').write_bytes(b'my save')
        FAKE.ran = []

    def tearDown(self):
        self._tmp.cleanup()

    def layout(self, release):
        return Layout(root=self.base, dev=False, release=release, python=Path('python'), tools=Path('tools'),
                      recomp=Path('recomp'), llvm=Path('llvm'), deps=None, runtime=Path('rt'),
                      runtime_lib=Path('lib'), ninja=Path('ninja'), xlate=Path('xlate'),
                      temp=self.base / 'temp')

    def cli(self, release, *argv):
        out = io.StringIO()
        with mock.patch('installer.cli.layouts.find', lambda root: self.layout(release)), \
                contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            code = cli.main(list(argv))
        self.out = out.getvalue()
        return code

    def install(self, release):
        """A first install with the game files (a fake --base is enough for the fake check)."""
        keys = self.base / 'prod.keys'
        keys.write_text('x')
        self.assertEqual(self.cli(release, '--base', str(keys), '--lang', 'en-US', '--dest', str(self.game)), 0)

    def result(self):
        return json.loads((self.game / 'update' / 'result.json').read_text(encoding='utf-8'))

    def exe(self, folder=None):
        return ((folder or self.game) / GAME_EXE).read_text()

    def backups(self):
        folder = self.game / 'update' / 'save-backups'
        return sorted(p.name for p in folder.iterdir() if p.is_dir()) if folder.is_dir() else []


INI = 'name = Chain\nbuiltin = 1\n'


def fill(folder, files):
    for rel, text in files.items():
        (folder / rel).parent.mkdir(parents=True, exist_ok=True)
        (folder / rel).write_bytes(text.encode())


def held(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes().decode() for p in folder.rglob('*') if p.is_file()}


class ModFoldersTest(Bed):
    """Our mods' folders (installer/mod_folders.py) through the real step and the swap: the release's mods/ is
    self.base/mods here (Bed.layout)."""
    ONE = {'README.md': 'one', 'library.ini': INI, 'mod.json': '{}', 'text/old.json': 'old'}
    TWO = {'README.md': 'two', 'library.ini': INI, 'mod.json': '{}', 'text/new.json': 'new'}

    def setUp(self):
        super().setUp()
        self.mods = self.game / 'mods'
        fill(self.base / 'mods' / 'chain', self.ONE)
        fill(self.mods, {'mine/library.ini': 'name = Mine\n', 'mine/romfs/x': 'x', 'romfs-enabled.txt': 'mine\nchain\n'})
        self.assertEqual(self.again('0.2.0'), 0)

    def again(self, release):
        """The player's Setup on the same folder."""
        FAKE.ran = []
        return self.cli(release, '--lang', 'en-US', '--dest', str(self.game))

    def release_two(self):
        mod_folders.remove(self.base / 'mods')
        fill(self.base / 'mods' / 'chain', self.TWO)
        fill(self.base / 'mods' / 'second', self.TWO)

    def steps_run(self):
        return [e['step'] for e in map(json.loads, self.out.splitlines()) if e['type'] == 'step' and e['state'] == 'started']

    def others_whole(self):
        self.assertEqual(held(self.mods / 'mine'), {'library.ini': 'name = Mine\n', 'romfs/x': 'x'})
        self.assertEqual((self.mods / 'romfs-enabled.txt').read_text(), 'mine\nchain\n')
        self.assertFalse((self.mods / 'builtin-mods.txt').exists())
        self.assertEqual([p.name for p in self.mods.iterdir() if p.name.startswith('.')], [])

    def stage_and_apply(self, release='0.2.1'):
        staged = self.game / 'update' / 'staged'
        before = held(self.mods)
        self.assertEqual(self.cli(release, '--stage', str(staged), '--dest', str(self.game)), 0, self.out)
        self.assertEqual(held(self.mods), before)   # the game may run: nothing of it changed
        return self.cli(release, '--apply-staged', str(staged), '--dest', str(self.game))

    def test_the_same_setup_repairs(self):
        self.assertEqual(held(self.mods / 'chain'), self.ONE)
        self.assertEqual(list(state.load(self.game)['steps']['mods']['folders']), ['chain'])
        self.again('0.2.0')
        self.assertEqual(self.steps_run(), ['check', 'cleanup'])   # nothing to do
        for damage in (lambda: mod_folders.remove(self.mods / 'chain'),
                       lambda: (self.mods / 'chain/README.md').write_text('eno')):
            damage()
            self.assertEqual(self.again('0.2.0'), 0)
            self.assertEqual(self.steps_run(), ['check', 'mods', 'cleanup'])
            self.assertEqual(held(self.mods / 'chain'), self.ONE)
        self.others_whole()

    def test_somebody_elses_mod_under_our_id(self):
        mod_folders.remove(self.mods / 'chain')
        theirs = {'library.ini': 'name = Theirs\n', 'romfs/y': 'y'}
        fill(self.mods / 'chain', theirs)
        self.assertEqual(self.again('0.2.0'), 0)
        self.release_two()
        self.assertEqual(self.again('0.2.1'), 0)
        self.assertIn('warn.mod_folders_foreign', self.out)
        self.assertEqual(held(self.mods / 'chain'), theirs)
        self.again('0.2.1')
        self.assertEqual(self.steps_run(), ['check', 'cleanup'])
        self.release_two()
        self.assertEqual(self.stage_and_apply('0.2.2'), 0)
        self.assertEqual(held(self.mods / 'chain'), theirs)
        self.assertEqual(self.cli('0.2.2', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(held(self.mods / 'chain'), theirs)

    def test_a_folder_that_cannot_be_written_is_only_a_warning(self):
        self.release_two()
        with mock.patch.object(mod_folders, 'place', side_effect=PermissionError(13, 'in use')):
            self.assertEqual(self.again('0.2.1'), 0)
        self.assertIn('warn.mod_folders_failed', self.out)
        self.assertEqual(held(self.mods / 'chain'), self.ONE)
        self.assertEqual(self.again('0.2.1'), 0)   # tried again
        self.assertEqual(held(self.mods / 'chain'), self.TWO)

    def test_update_in_place(self):
        self.release_two()
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), 0)
        self.assertEqual(held(self.mods / 'chain'), self.TWO)
        self.others_whole()

    def test_staged_update_and_back_and_forth(self):
        (self.mods / 'chain/README.md').write_text('edited by the player')
        os.chmod(self.mods / 'chain/README.md', 0o444)
        edited = held(self.mods / 'chain')
        self.release_two()
        self.assertEqual(self.stage_and_apply(), 0)
        self.assertEqual((held(self.mods / 'chain'), held(self.mods / 'second')), (self.TWO, self.TWO))
        self.assertEqual(held(self.game / 'update/previous/mods'), {f'chain/{k}': v for k, v in edited.items()})
        self.assertFalse((self.game / 'mod-folders').exists())
        for _ in range(2):
            self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
            self.assertEqual(self.exe(), 'exe 0.2.0')
            self.assertEqual(held(self.mods / 'chain'), edited)
            self.assertFalse((self.mods / 'second').exists())   # 0.2.0 had none
            self.others_whole()
            self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
            self.assertEqual(self.exe(), 'exe 0.2.1')
            self.assertEqual((held(self.mods / 'chain'), held(self.mods / 'second')), (self.TWO, self.TWO))
            self.others_whole()

    def test_mods_as_a_link(self):
        real = self.base / 'other disk'
        os.rename(self.mods, real)
        update.make_link(real, self.mods)
        self.release_two()
        self.assertEqual(self.stage_and_apply(), 0)
        self.assertTrue(update.is_link(self.mods))
        self.assertEqual(held(real / 'chain'), self.TWO)
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(held(real / 'chain'), self.ONE)
        self.others_whole()

    def test_a_previous_folder_without_what_it_names_takes_nothing_away(self):
        self.release_two()
        self.assertEqual(self.stage_and_apply(), 0)
        mod_folders.remove(self.game / 'update/previous/mods/chain')
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(held(self.mods / 'chain'), self.TWO)

    def test_a_swap_that_fails_brings_the_folders_back(self):
        self.release_two()
        real = update.rename

        def refuse(src, dst):
            if Path(src).name == GAME_EXE and 'staged' in str(src):
                raise PermissionError(13, 'in use')
            return real(src, dst)
        with mock.patch.object(update, 'rename', refuse):
            self.assertEqual(self.stage_and_apply(), 4)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(held(self.mods / 'chain'), self.ONE)
        self.assertFalse((self.mods / 'second').exists())
        self.assertFalse((self.game / 'update/previous.part').exists())
        self.others_whole()

    def unreadable(self, *names):
        """The player's own files of these paths can't be opened, as one another program holds."""
        real = open

        def refuse(path, mode='r', *a, **k):
            if 'r' in mode and any(Path(path) == self.mods / n for n in names):
                raise PermissionError(13, 'in use', str(path))
            return real(path, mode, *a, **k)
        return mock.patch.object(mod_folders, 'open', refuse, create=True)

    def test_an_unreadable_file_of_ours_holds_up_nothing(self):
        fill(self.base / 'mods' / 'other', self.ONE)
        self.assertEqual(self.again('0.2.0'), 0)
        self.release_two()
        fill(self.base / 'mods' / 'other', self.TWO)
        with self.unreadable('chain/README.md'):
            self.assertEqual(self.stage_and_apply(), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual(held(self.mods / 'chain'), self.ONE)   # as it was; the others are the update's
        self.assertEqual((held(self.mods / 'other'), held(self.mods / 'second')), (self.TWO, self.TWO))
        self.others_whole()
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual((held(self.mods / 'chain'), held(self.mods / 'other')), (self.ONE, self.ONE))
        self.assertEqual(self.again('0.2.1'), 0)   # the next Setup run repairs it
        self.assertEqual(held(self.mods / 'chain'), self.TWO)

    def test_an_unreadable_folder_does_not_stop_the_undo(self):
        fill(self.base / 'mods' / 'other', self.ONE)
        self.assertEqual(self.again('0.2.0'), 0)
        self.release_two()
        fill(self.base / 'mods' / 'other', self.TWO)
        real, ours, failed = update.rename, mod_folders.is_ours, []

        def refuse(src, dst):
            if Path(src).name == GAME_EXE and 'staged' in str(src):
                failed.append(src)
                raise PermissionError(13, 'in use')
            return real(src, dst)

        def is_ours(folder, files=None):
            if failed and Path(folder).name == 'chain':
                raise PermissionError(13, 'in use')
            return ours(folder, files)
        with mock.patch.object(update, 'rename', refuse), mock.patch.object(mod_folders, 'is_ours', is_ours):
            self.assertEqual(self.stage_and_apply(), 4)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(held(self.mods / 'other'), self.ONE)
        self.assertFalse((self.game / 'update/swap.json').exists())

    def test_a_swap_cut_short_at_any_rename(self):
        """The helper dies before its n-th rename or journal: the next run undoes or finishes it, exe and folders alike."""
        class Dead(BaseException):
            pass
        self.release_two()
        staged = self.game / 'update' / 'staged'
        n = 0
        while True:
            self.assertEqual(self.cli('0.2.1', '--stage', str(staged), '--dest', str(self.game)), 0, self.out)
            left = [n]

            def dying(real):
                def call(*a, **k):
                    if left[0] <= 0:
                        raise Dead
                    left[0] -= 1
                    return real(*a, **k)
                return call
            with mock.patch.object(update, 'rename', dying(update.rename)), \
                    mock.patch.object(mod_folders, 'rename', dying(mod_folders.rename)), \
                    mock.patch.object(update.Action, 'write_journal', dying(update.Action.write_journal)):
                try:
                    self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game))
                    died = False
                except Dead:
                    died = True
            if not died:
                break
            # the next helper that waits for the game recovers first (here one with nothing else to do)
            action = update.Action('rollback', self.layout('0.2.1'), self.game)
            with contextlib.redirect_stderr(io.StringIO()):
                action.recover()
            if self.exe() == 'exe 0.2.1':   # after the last rename: finished
                self.assertEqual((held(self.mods / 'chain'), held(self.mods / 'second')), (self.TWO, self.TWO), n)
                self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
                mod_folders.remove(staged)
            self.assertEqual(self.exe(), 'exe 0.2.0')
            self.assertEqual(held(self.mods / 'chain'), self.ONE, n)
            self.assertFalse((self.mods / 'second').exists(), n)
            self.others_whole()
            n += 1
        self.assertGreater(n, 10)


class ApplyUpdateTest(Bed):
    def test_update_in_place_keeps_saves_and_writes_result_and_progress(self):
        code = self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch')
        self.assertEqual(code, 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertNotIn(('extract', 'game'), FAKE.ran)   # the game files were not needed
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')
        r = self.result()
        self.assertEqual((r['ok'], r['action'], r['from'], r['to'], r['error'], r['exit']),
                         (True, 'apply-update', '0.2.0', '0.2.1', '', 0))
        [backup] = self.backups()
        self.assertTrue(backup.startswith('0.2.0-'))
        self.assertEqual((self.game / 'update' / 'save-backups' / backup / 'save' / 'slot1.sav').read_bytes(),
                         b'my save')
        lines = (self.game / 'update' / 'progress.txt').read_text(encoding='utf-8').splitlines()
        self.assertTrue(lines and all(line.startswith(('progress ', 'warning: ', 'error: ')) for line in lines))
        self.assertTrue(lines[-1].startswith('progress 1.000'))
        self.assertTrue(self.out.startswith('{'))   # stdout keeps the JSON events without --progress-lines
        self.assertEqual(self.relaunched, [self.game])
        self.assertEqual(state.load(self.game)['complete'], '0.2.1')

    def test_progress_lines_on_stdout_too(self):
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--progress-lines'), 0)
        self.assertTrue(self.out.startswith('progress 0 '))

    def test_needs_game_files_stops_before_changing_anything(self):
        FAKE.game = 'g2'   # a release that expects other game files: the extraction must run again
        before = {p.name: p.stat().st_mtime_ns for p in self.game.iterdir() if p.is_file() and p.name != state.NAME}
        code = self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch')
        self.assertEqual(code, update.NEEDS_GAME)
        self.assertEqual([s for s, _ in FAKE.ran], ['check'])
        self.assertEqual(self.exe(), 'exe 0.2.0')
        after = {p.name: p.stat().st_mtime_ns for p in self.game.iterdir() if p.is_file() and p.name != state.NAME}
        self.assertEqual(before, after)
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        r = self.result()
        self.assertEqual((r['ok'], r['error'], r['intact'], r['exit']), (False, 'check.inputs_needed', True, 3))
        self.assertEqual(self.relaunched, [self.game])   # the old build is intact: back to the game

    def test_build_failure_is_4_and_relaunches_the_intact_build(self):
        FAKE.fail = 'compile'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'), update.FAILED)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual((self.result()['error'], self.result()['intact']), ('compile.failed', True))
        self.assertEqual(self.result()['params'], {'code': '1', 'log': 'x'})   # the message's parameters too
        self.assertEqual(self.relaunched, [self.game])

    def test_failure_after_the_new_exe_is_not_intact(self):
        FAKE.fail = 'prepare'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'), update.FAILED)
        self.assertFalse(self.result()['intact'])
        self.assertEqual(self.relaunched, [])

    def test_cancel_is_5(self):
        FAKE.cancel = 'compile'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), update.CANCELLED)
        self.assertEqual(self.result()['error'], 'update.cancelled')

    def test_refused_under_recomplauncher(self):
        os.environ['RECOMPLAUNCHER'] = '1'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'), update.REFUSED)
        self.assertEqual(FAKE.ran, [])
        self.assertEqual(self.backups(), [])
        self.assertFalse((self.game / 'update').exists())   # nothing written under the launcher
        self.assertEqual(self.relaunched, [])

    def test_refused_while_the_game_runs(self):
        with mock.patch('installer.steps.game_running', lambda exe: True), \
                mock.patch.object(update, 'WAIT_SECONDS', 0.2):
            self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game), '--relaunch'),
                             update.REFUSED)
        self.assertEqual(FAKE.ran, [])
        self.assertEqual(self.result()['error'], 'update.game_running')
        self.assertEqual(self.relaunched, [])   # the game still runs: no second one

    def test_not_an_install(self):
        empty = self.base / 'empty'
        empty.mkdir()
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(empty)), update.NEEDS_GAME)
        self.assertEqual(json.loads((empty / 'update' / 'result.json').read_text())['error'], 'update.not_installed')

    def test_keeps_the_recorded_build_options(self):
        st = state.load(self.game)
        st['steps']['dlss'] = {'key': 'k', 'installed': '310.4.0'}
        st['steps']['prepare']['shaders'] = 'off'
        state.save(self.game, st)
        args = SimpleNamespace(dlss=False, fsr4=False)
        update.options(args, st)
        self.assertEqual((args.dlss, args.fsr4, args.prepare_shaders, args.lang, args.game), (True, False, 'off',
                                                                                             'auto', None))

    def test_bad_combinations_are_usage_errors(self):
        for argv in (('--apply-update', '--rollback'), ('--wait-pid', '5'), ('--apply-update', '--game', 'k'),
                     ('--apply-update', '--play'), ('--apply-update', '--lang', 'de'),
                     ('--apply-update', '--prepare-shaders=off'), ('--rollback', '--wait-pid', 'x'),
                     ('--rollback', '--wait-pid', '0')):
            with self.assertRaises(SystemExit) as e:
                self.cli('0.2.1', *argv, '--dest', str(self.game))
            self.assertEqual(e.exception.code, 2, argv)
        self.assertEqual(FAKE.ran, [])


class BackupTest(Bed):
    def test_keeps_the_newest_three(self):
        made = []
        for n in range(5):
            (self.game / 'profile' / 'save' / 'slot1.sav').write_bytes(b'save %d' % n)   # a changed profile each time
            made.append(update.backup_profile(self.game, '0.2.0+abc').name)
        self.assertEqual(len(set(made)), 5)
        # The newest three stay, whether the five runs share one second's stamp (-2, -3, ...) or span two.
        self.assertEqual(sorted(self.backups()), sorted(made[-3:]))
        self.assertTrue(all(n.startswith('0.2.0+abc-') for n in made))

    def test_an_unchanged_profile_makes_no_new_backup(self):
        save = self.game / 'profile' / 'save' / 'slot1.sav'
        save.write_bytes(b'before')
        first = update.backup_profile(self.game, '0.2.0+abc')
        save.write_bytes(b'before')                       # the same bytes written again: a newer time, same contents
        self.assertEqual(update.backup_profile(self.game, '0.2.0+abc'), first)
        other = update.backup_profile(self.game, '0.2.1')  # another release makes its own
        self.assertNotEqual(other, first)
        save.write_bytes(b'after!')                       # same size, other bytes, maybe the same tick: a new one
        third = update.backup_profile(self.game, '0.2.1')
        self.assertNotIn(third, (first, other))
        self.assertEqual(len(self.backups()), 3)

    def test_no_profile_no_backup(self):
        other = self.base / 'other'
        other.mkdir()
        self.assertIsNone(update.backup_profile(other, '0.2.0'))


class WaitTest(unittest.TestCase):
    def test_wait_pid(self):
        quick = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(0.5)'])
        self.assertTrue(update.wait_pid(quick.pid, 20))
        quick.wait()
        slow = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
        try:
            t0 = time.monotonic()
            self.assertFalse(update.wait_pid(slow.pid, 0.5))
            self.assertLess(time.monotonic() - t0, 5)
        finally:
            slow.kill()
            slow.wait()

    def test_a_pid_that_is_gone(self):
        p = subprocess.Popen([sys.executable, '-c', 'pass'])
        p.wait()
        self.assertTrue(update.wait_pid(p.pid, 1))


class StageTest(Bed):
    def stage(self, release='0.2.1'):
        return self.cli(release, '--stage', str(self.game / 'update' / 'staged'), '--dest', str(self.game))

    def test_stage_changes_nothing_in_the_install(self):
        before = {p.relative_to(self.game).as_posix(): p.stat().st_mtime_ns for p in self.game.rglob('*')
                  if p.is_file()}
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        after = {p.relative_to(self.game).as_posix(): p.stat().st_mtime_ns for p in self.game.rglob('*')
                 if p.is_file() and not p.relative_to(self.game).as_posix().startswith('update/')}
        self.assertEqual(after, before)
        self.assertEqual(self.exe(staged), 'exe 0.2.1')
        self.assertEqual(self.exe(), 'exe 0.2.0')
        for name in ('romfs', 'exefs', 'profile'):   # linked, not copied
            self.assertTrue(update.is_link(staged / name), name)
            self.assertEqual(os.path.realpath(staged / name), os.path.realpath(self.game / name))
        self.assertNotIn('extract', [s for s, _ in FAKE.ran])
        self.assertEqual(update.read_json(staged / update.STAGE_MARK)['staged'], '0.2.1')
        self.assertEqual(state.load(staged)['complete'], '0.2.1')
        self.assertEqual(state.load(staged)['steps']['prepare']['shaders'], 'background')   # the game may run
        self.assertEqual(self.backups(), [])
        self.assertTrue(self.result()['ok'])

    def test_stage_stops_on_the_stop_file_and_resumes(self):
        stop = self.game / 'update' / update.STOP
        FAKE.block = 'compile'
        timer = threading.Timer(0.5, lambda: stop.write_text(''))
        timer.start()
        t0 = time.monotonic()
        try:
            self.assertEqual(self.stage(), update.CANCELLED)
        finally:
            timer.cancel()
        self.assertLess(time.monotonic() - t0, 8)   # stopped, not waited out
        self.assertEqual((self.result()['action'], self.result()['error']), ('stage', 'update.cancelled'))
        self.assertEqual(self.exe(self.game), 'exe 0.2.0')   # the install is untouched
        staged = self.game / 'update' / 'staged'
        self.assertNotIn('staged', update.read_json(staged / update.STAGE_MARK))
        stop.unlink()   # the game removes it before the next run
        FAKE.ran = []
        self.assertEqual(self.stage(), 0)
        self.assertNotIn(('extract', 'staged'), FAKE.ran)   # resumed: the inputs are linked, not made again
        self.assertEqual(update.read_json(staged / update.STAGE_MARK)['staged'], '0.2.1')

    def test_a_killed_tool_reads_as_a_stop_not_a_failure(self):
        # On Windows the kill (taskkill) can end the tool before the interrupt reaches the main thread: its exit code
        # must not end the step as failed. Here the interrupt comes 0.5 s after the kill.
        import _thread
        real = _thread.interrupt_main
        stop = self.game / 'update' / update.STOP
        FAKE.tool = 'compile'
        timer = threading.Timer(0.3, lambda: stop.write_text(''))
        timer.start()
        try:
            with mock.patch('_thread.interrupt_main', lambda: threading.Timer(0.5, real).start()):
                self.assertEqual(self.stage(), update.CANCELLED)
        finally:
            timer.cancel()
        self.assertEqual(self.result()['error'], 'update.cancelled')
        from installer import steps
        self.assertFalse(steps.RUNNING)

    def test_stage_stops_when_the_watched_process_ends(self):
        proc = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(1)'])
        FAKE.block = 'compile'
        try:
            t0 = time.monotonic()
            code = self.cli('0.2.1', '--stage', str(self.game / 'update' / 'staged'), '--dest', str(self.game),
                            '--watch-pid', str(proc.pid))
        finally:
            proc.wait()
        self.assertEqual(code, update.CANCELLED)
        self.assertLess(time.monotonic() - t0, 8)

    def test_stage_jobs_reach_the_tools(self):
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.game / 'update' / 'staged'), '--dest', str(self.game),
                                  '--jobs', '2'), 0)
        self.assertIn(['--max-jobs', '2'], FAKE.env)
        from installer import steps
        self.assertEqual(steps.job_args(), [])   # for the run only
        FAKE.env = []
        self.assertEqual(self.stage(), 0)   # a run without --jobs: each tool's own budget
        self.assertNotIn(['--max-jobs', '2'], FAKE.env)
        self.assertIn([], FAKE.env)
        self.assertIn(('memory', ['--free-memory']), FAKE.env)   # sized from the free memory at the title screen too
        self.assertNotIn(('memory', []), FAKE.env)
        self.assertEqual(steps.memory_args(), [])   # for the run only

    def test_watch_and_jobs_only_with_stage(self):
        for extra in (['--watch-pid', '5'], ['--jobs', '2']):
            with self.assertRaises(SystemExit):
                self.cli('0.2.1', '--apply-update', '--dest', str(self.game), *extra)
        with self.assertRaises(SystemExit):
            self.cli('0.2.1', '--stage', str(self.game / 'update' / 'staged'), '--dest', str(self.game), '--jobs', '0')

    def test_stage_refuses_a_folder_that_is_not_empty(self):
        other = self.base / 'game' / 'update' / 'staged'
        other.mkdir(parents=True)
        (other / 'mine.txt').write_text('x')
        self.assertEqual(self.stage(), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_not_empty')
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.game / 'romfs' / 'x'), '--dest', str(self.game)),
                         update.FAILED)

    def test_stage_needs_game_files_is_3(self):
        FAKE.game = 'g2'
        self.assertEqual(self.stage(), update.NEEDS_GAME)
        self.assertEqual(self.exe(), 'exe 0.2.0')

    def test_the_stage_holds_a_library_the_player_put_there(self):   # the Fsr3 step sees it there and keeps it
        (self.game / 'libffx_fsr3_vk.so').write_bytes(b'mine')
        self.assertEqual(self.stage(), 0)
        self.assertEqual((self.game / 'update' / 'staged' / 'libffx_fsr3_vk.so').read_bytes(), b'mine')

    def test_apply_staged_then_rollback_twice(self):
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game), '--relaunch'), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual((self.game / 'seed-programs.bin').read_text(), 'seed 0.2.1')
        self.assertEqual(state.load(self.game)['complete'], '0.2.1')
        self.assertFalse(staged.exists())
        # the links went, never what they pointed at
        self.assertEqual((self.game / 'romfs' / 'romfs.bin').read_text(), 'romfs g1')
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')
        previous = self.game / 'update' / 'previous'
        self.assertEqual(self.exe(previous), 'exe 0.2.0')
        manifest = update.read_json(previous / update.MANIFEST)
        self.assertEqual((manifest['release'], manifest['replaced_by']), ('0.2.0', '0.2.1'))
        self.assertEqual(manifest['names'][-1], state.NAME)
        self.assertTrue(set(manifest['names']).isdisjoint(update.LINKED))
        self.assertNotIn('xcx.ini', manifest['names'])
        r = self.result()
        self.assertEqual((r['action'], r['from'], r['to'], r['ok']), ('apply-staged', '0.2.0', '0.2.1', True))
        self.assertEqual(len(self.backups()), 1)
        self.assertEqual(self.relaunched, [self.game])

        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        self.assertEqual(self.exe(previous), 'exe 0.2.1')
        self.assertEqual((self.result()['from'], self.result()['to']), ('0.2.1', '0.2.0'))
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')
        self.assertEqual(len(self.backups()), 3)

    def test_the_whats_new_notes_go_with_the_build_they_describe(self):
        notes = self.game / 'whats-new.json'
        notes.write_text('notes 0.2.0')
        self.assertEqual(self.stage(), 0)   # a release without notes
        staged = self.game / 'update' / 'staged'
        self.assertFalse((staged / 'whats-new.json').exists())
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertFalse(notes.exists())
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(notes.read_text(), 'notes 0.2.0')

    def test_a_staged_release_brings_its_own_notes(self):
        notes = self.game / 'whats-new.json'
        notes.write_text('notes 0.2.0')
        seen = self.game / 'update' / 'whats-new-seen.txt'   # the game's record of the version it last started on
        seen.parent.mkdir(exist_ok=True)
        seen.write_text('0.2.0')
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        (staged / 'whats-new.json').write_text('notes 0.2.1')   # as steps.Cleanup writes them into the build
        self.assertEqual(notes.read_text(), 'notes 0.2.0')   # the installed version's until the switch
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game)), 0)
        self.assertEqual(notes.read_text(), 'notes 0.2.1')
        self.assertEqual(seen.read_text(), '0.2.0')   # left alone: the new version's first start shows its notes
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(notes.read_text(), 'notes 0.2.0')

    def test_apply_staged_updates_in_place_without_a_usable_stage(self):
        # the game asked for the release as it closed: without a staging it can use, the long way installs it
        staged = self.game / 'update' / 'staged'
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual((self.result()['action'], self.result()['error']), ('apply-staged', ''))
        self.assertEqual(self.stage('0.2.2'), 0)
        st = state.load(self.game)
        st['steps']['extract']['key'] = 'extract:other'   # the install's game files changed since
        state.save(self.game, st)
        FAKE.game, FAKE.ran = 'other', []
        self.assertEqual(self.cli('0.2.2', '--apply-staged', str(staged), '--dest', str(self.game)), 0)
        self.assertIn(('compile', self.game.name), FAKE.ran)   # built in place from the install's own inputs
        self.assertEqual(self.exe(), 'exe 0.2.2')
        self.assertFalse((staged / update.STAGE_MARK).exists())

    def test_a_failed_swap_puts_everything_back(self):
        self.assertEqual(self.stage(), 0)
        staged = self.game / 'update' / 'staged'
        real = os.replace
        calls = []

        def flaky(src, dst):
            calls.append(src)
            if len(calls) == 4:
                raise PermissionError('held')
            return real(src, dst)

        with mock.patch('installer.update.rename', flaky):
            self.assertEqual(self.cli('0.2.1', '--apply-staged', str(staged), '--dest', str(self.game),
                                      '--relaunch'), update.FAILED)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(self.exe(staged), 'exe 0.2.1')
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        r = self.result()
        self.assertEqual((r['error'], r['intact']), ('update.swap_failed', True))
        self.assertFalse((self.game / 'update' / 'previous').exists())
        self.assertEqual(self.relaunched, [self.game])

    def test_rollback_without_previous(self):
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.no_previous')

    def test_apply_update_drops_an_older_previous(self):
        self.assertEqual(self.stage(), 0)
        self.assertEqual(self.cli('0.2.1', '--apply-staged', str(self.game / 'update' / 'staged'), '--dest',
                                  str(self.game)), 0)
        self.assertEqual(self.cli('0.2.2', '--apply-update', '--dest', str(self.game)), 0)
        self.assertFalse((self.game / 'update' / 'previous').exists())

    def test_remove_tree_removes_read_only_files(self):
        tree = self.base / 'tree'
        tree.mkdir()
        (tree / 'slot.sav').write_text('x')
        os.chmod(tree / 'slot.sav', 0o444)
        update.remove_tree(tree)
        self.assertFalse(tree.exists())

    def test_stage_refuses_the_helpers_own_folders(self):
        for where in ('previous', 'save-backups', 'staged/inner'):
            self.assertEqual(self.cli('0.2.1', '--stage', str(self.game / 'update' / where), '--dest',
                                      str(self.game)), update.FAILED, where)
            self.assertEqual(self.result()['error'], 'update.stage_not_empty')
        self.assertEqual(FAKE.ran, [])

    def test_a_stage_whose_preparation_was_cut_short_is_prepared_again(self):
        staged = self.game / 'update' / 'staged'
        with mock.patch('installer.update.shutil.copy2', mock.Mock(side_effect=OSError('disk full'))):
            self.assertEqual(self.stage(), update.FAILED)
        self.assertNotIn('prepared', update.read_json(staged / update.STAGE_MARK))
        self.assertEqual(self.stage(), 0)
        self.assertTrue((staged / 'xcx.ini').is_file())   # the copy that failed the first time
        self.assertTrue(update.read_json(staged / update.STAGE_MARK)['prepared'])

    def test_remove_tree_leaves_link_targets_alone(self):
        target = self.base / 'target'
        target.mkdir()
        (target / 'keep.txt').write_text('keep')
        tree = self.base / 'tree' / 'deep'
        tree.mkdir(parents=True)
        update.make_link(target, tree / 'link')
        update.remove_tree(self.base / 'tree')
        self.assertFalse((self.base / 'tree').exists())
        self.assertEqual((target / 'keep.txt').read_text(), 'keep')


class Crash(BaseException):
    """A power loss: nothing in the helper catches it."""


def failing_replace(fail_at, error=PermissionError, undo_fail_at=()):
    """os.replace for installer.update that raises error at call number fail_at (1-based), and at the call numbers
    in undo_fail_at; the others rename. .calls counts them."""
    real = os.replace

    def replace(src, dst):
        replace.calls += 1
        if replace.calls == fail_at or replace.calls in undo_fail_at:
            raise error('held') if error is not Crash else Crash()
        return real(src, dst)

    replace.calls = 0
    return replace


class SwapSafetyTest(Bed):
    def setUp(self):
        super().setUp()
        self.staged = self.game / 'update' / 'staged'
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.staged), '--dest', str(self.game)), 0)

    def apply(self, *more):
        return self.cli('0.2.1', '--apply-staged', str(self.staged), '--dest', str(self.game), *more)

    def whole_old(self):
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual((self.game / 'romfs-index.bin').read_text(), 'index 0.2.0')
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        self.assertEqual(self.exe(self.staged), 'exe 0.2.1')
        self.assertFalse((self.game / 'update' / update.JOURNAL).exists())

    def test_a_crash_mid_swap_is_undone_by_the_next_run(self):
        with mock.patch('installer.update.rename', failing_replace(4, Crash)):
            with self.assertRaises(Crash):
                self.apply()
        self.assertTrue((self.game / 'update' / update.JOURNAL).exists())
        self.assertFalse((self.game / GAME_EXE).exists() and self.exe() == 'exe 0.2.0'
                         and (self.game / 'romfs-index.bin').read_text() == 'index 0.2.0')   # really half swapped
        # the reviewer's case: a rollback retry must not move the swapped names out again
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.no_previous')
        self.whole_old()
        self.assertFalse((self.game / 'update' / 'previous.part').exists())
        self.assertEqual(self.apply(), 0)   # and the staged build still goes in
        self.assertEqual(self.exe(), 'exe 0.2.1')

    def test_play_between_a_crash_mid_swap_and_the_next_run(self):
        with mock.patch('installer.update.rename', failing_replace(4, Crash)):
            with self.assertRaises(Crash):
                self.apply()
        before = (self.game / state.NAME).read_bytes()
        state.note_setup(self.game, self.game / 'another Setup')   # Play in a Setup that lies elsewhere
        self.assertEqual((self.game / state.NAME).read_bytes(), before)
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), update.FAILED)
        self.whole_old()
        state.note_setup(self.game, self.game / 'another Setup')   # the journal is gone: recorded again
        self.assertEqual(state.load(self.game)['setup'], str(self.game / 'another Setup'))

    def test_a_crash_mid_rollback_then_rollback_again(self):
        self.assertEqual(self.apply(), 0)
        with mock.patch('installer.update.rename', failing_replace(3, Crash)):
            with self.assertRaises(Crash):
                self.cli('0.2.1', '--rollback', '--dest', str(self.game))
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertEqual(state.load(self.game)['complete'], '0.2.0')
        self.assertEqual(self.exe(self.game / 'update' / 'previous'), 'exe 0.2.1')

    def test_a_crash_after_the_renames_is_finished_by_the_next_run(self):
        # the renames are done; the crash comes while previous/ is stored (commit phase)
        real = os.replace
        calls = []

        def crash_in_commit(src, dst):
            calls.append(Path(src).name)
            if Path(src).name == 'previous.part':
                raise Crash()
            return real(src, dst)

        with mock.patch('installer.update.rename', crash_in_commit):
            with self.assertRaises(Crash):
                self.apply()
        self.assertIn('previous.part', calls)
        self.assertEqual(self.exe(), 'exe 0.2.1')   # the new build is in
        self.assertEqual(update.read_json(self.game / 'update' / update.JOURNAL)['phase'], 'commit')
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)   # finishes, then rolls back
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertFalse((self.game / 'update' / update.JOURNAL).exists())

    def test_a_briefly_held_previous_folder_is_stored_all_the_same(self):
        # Windows holds a file just moved into previous.part for a moment: the commit tries the rename again
        real = os.replace
        held = [2]

        def replace(src, dst):
            if Path(src).name == 'previous.part' and held[0]:
                held[0] -= 1
                raise PermissionError('held')
            return real(src, dst)

        with mock.patch('installer.update.rename', replace):
            self.assertEqual(self.apply(), 0)
        self.assertEqual(held[0], 0)
        self.assertEqual(self.exe(self.game / 'update' / 'previous'), 'exe 0.2.0')
        self.assertFalse((self.game / 'update' / 'previous.part').exists())
        self.assertFalse((self.game / 'update' / update.JOURNAL).exists())

    def test_a_previous_folder_held_for_long_is_left_for_the_next_run(self):
        real = os.replace

        def replace(src, dst):
            if Path(src).name == 'previous.part':
                raise PermissionError('held')
            return real(src, dst)

        with mock.patch('installer.update.rename', replace), mock.patch('installer.update.COMMIT_RETRY_SECONDS', 0.5):
            self.assertEqual(self.apply(), 0)   # the new build is in either way
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual(update.read_json(self.game / 'update' / update.JOURNAL)['phase'], 'commit')
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)   # finishes, then rolls back
        self.assertEqual(self.exe(), 'exe 0.2.0')

    def test_a_previous_folder_refused_for_another_reason_is_not_waited_for(self):
        real = os.replace

        def replace(src, dst):
            if Path(src).name == 'previous.part':
                raise OSError(5, 'not a lock')
            return real(src, dst)

        t0 = time.monotonic()
        with mock.patch('installer.update.rename', replace):
            self.assertEqual(self.apply(), 0)
        self.assertLess(time.monotonic() - t0, update.COMMIT_RETRY_SECONDS)   # only PermissionError is tried again
        self.assertEqual(update.read_json(self.game / 'update' / update.JOURNAL)['phase'], 'commit')

    def test_a_failed_undo_tries_every_move_and_reports_not_intact(self):
        # the 6th rename fails; undoing, the first undo attempt fails too: the others must still be tried
        replace = failing_replace(6, undo_fail_at=(7,))
        with mock.patch('installer.update.rename', replace):
            self.assertEqual(self.apply('--relaunch'), update.FAILED)
        # 5 renames made, the 6th failed; undo: the 5th's (call 7) fails, the 4 before it are still tried
        self.assertEqual(replace.calls, 6 + 5)
        r = self.result()
        self.assertEqual((r['error'], r['intact']), ('update.swap_stuck', False))
        self.assertEqual(self.relaunched, [])   # not into a half-swapped folder
        journal = update.read_json(self.game / 'update' / update.JOURNAL)
        self.assertIsNotNone(journal)   # kept for the next run
        src, dst = journal['moves'][4]   # the one whose undo failed is still where the swap put it
        self.assertTrue(Path(dst).exists() and not Path(src).exists())
        # the next run (any action) finishes the undo, then does its own work
        self.assertEqual(self.apply(), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual(self.exe(self.game / 'update' / 'previous'), 'exe 0.2.0')

    def test_cancel_during_the_swap_undoes_it(self):
        with mock.patch('installer.update.rename', failing_replace(4, KeyboardInterrupt)):
            self.assertEqual(self.apply('--relaunch'), update.CANCELLED)
        r = self.result()
        self.assertEqual((r['error'], r['intact']), ('update.cancelled', True))
        self.whole_old()
        self.assertEqual(self.relaunched, [self.game])

    def test_storing_previous_failing_still_counts_as_done(self):
        real = os.replace

        def no_part(src, dst):
            if Path(src).name == 'previous.part':
                raise PermissionError('held')
            return real(src, dst)

        with mock.patch('installer.update.rename', no_part):
            self.assertEqual(self.apply(), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), 0)   # the next run stores it first
        self.assertEqual(self.exe(), 'exe 0.2.0')

    def test_rollback_refuses_a_previous_build_of_other_game_files(self):
        self.assertEqual(self.apply(), 0)
        st = state.load(self.game)
        st['steps']['extract']['key'] = 'extract:other'
        state.save(self.game, st)
        self.assertEqual(self.cli('0.2.1', '--rollback', '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.previous_stale')
        self.assertEqual(self.exe(), 'exe 0.2.1')

    def test_the_language_is_read_at_apply_time(self):
        text = (self.game / 'xcx.ini').read_text(encoding='utf-8')
        (self.game / 'xcx.ini').write_text(ini.set_language(text, 'de'), encoding='utf-8')   # changed in the game
        self.assertEqual(self.apply(), 0)
        self.assertEqual(ini.get_language((self.game / 'xcx.ini').read_text(encoding='utf-8')), 'de')

    def test_the_shader_choice_comes_back_after_the_swap(self):
        self.assertEqual(state.load(self.staged)['steps']['prepare']['shaders'], 'background')
        self.assertEqual(update.read_json(self.staged / update.STAGE_MARK)['shaders'], 'now')
        self.assertEqual(self.apply(), 0)
        self.assertEqual(state.load(self.game)['steps']['prepare']['shaders'], 'now')

    def test_one_helper_at_a_time(self):
        lock = self.game / 'update' / update.LOCK
        before = self.result()
        holder = subprocess.Popen([sys.executable, '-c', HOLD_LOCK, str(ROOT), str(lock)], stdout=subprocess.PIPE)
        try:
            self.assertEqual(holder.stdout.readline().strip(), b'locked')
            with mock.patch.object(update, 'LOCK_WAIT_SECONDS', 0.5):
                self.assertEqual(self.apply(), update.REFUSED)
            self.assertEqual(self.result(), before)   # the holder's result file is left alone
            # a holder that ends within the wait (the game's background build, stopping as the game quits, or one that
            # died holding it, whose lock the operating system drops): it goes on
            timer = threading.Timer(1.0, holder.kill)
            timer.start()
            with mock.patch.object(update, 'LOCK_WAIT_SECONDS', 20):
                t0 = time.monotonic()
                self.assertEqual(self.apply(), 0)
                self.assertGreater(time.monotonic() - t0, 0.8)
            timer.join()
        finally:
            holder.kill()   # dies holding it, as a crashed helper would
            holder.stdout.close()
            holder.wait()
        fd = update.take_lock(lock)
        self.assertIsNotNone(fd)   # and this run let go of it
        update.release_lock(fd)

    def test_the_lock_is_waited_for_while_the_game_closes(self):
        # a background build that stops only with the game (its stop file could not be written) lets go of the lock
        # after the game ends, which may be later than LOCK_WAIT_SECONDS after the quit
        lock = self.game / 'update' / update.LOCK
        holder = subprocess.Popen([sys.executable, '-c', HOLD_LOCK, str(ROOT), str(lock)], stdout=subprocess.PIPE)
        game = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(1.5)'])
        try:
            self.assertEqual(holder.stdout.readline().strip(), b'locked')
            timer = threading.Timer(1.8, holder.kill)
            timer.start()
            with mock.patch.object(update, 'LOCK_WAIT_SECONDS', 1.0):   # past the game's end, not past the quit
                self.assertEqual(self.apply('--wait-pid', str(game.pid)), 0)
            timer.join()
        finally:
            holder.kill()
            holder.stdout.close()
            holder.wait()
            game.wait()

    def test_a_stale_pid_in_the_lock_file_does_not_block(self):
        # a live process's pid left in the file (a pid the system gave out again) means nothing without the lock
        (self.game / 'update' / update.LOCK).write_text(str(os.getpid()))
        self.assertEqual(self.apply(), 0)


class DoneFileTest(Bed):
    """recomplauncher.json's prepare.done file through the updater: there for a whole build, gone for any other."""

    def setUp(self):
        super().setUp()
        self.staged = self.game / 'update' / 'staged'

    def done(self):
        return (self.game / state.DONE).is_file()

    def stage_and_apply(self, rename=None):
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.staged), '--dest', str(self.game)), 0)
        with mock.patch('installer.update.rename', rename or os.replace):
            return self.cli('0.2.1', '--apply-staged', str(self.staged), '--dest', str(self.game))

    def rollback(self):
        return self.cli('0.2.1', '--rollback', '--dest', str(self.game))

    def test_update_in_place(self):
        self.assertTrue(self.done())
        FAKE.game = 'g2'   # needs the game files: stops before any step changes the folder
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), update.NEEDS_GAME)
        self.assertTrue(self.done())
        FAKE.game, FAKE.fail = 'g1', 'compile'
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), update.FAILED)
        self.assertFalse(self.done())
        FAKE.fail = None
        self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), 0)
        self.assertTrue(self.done())

    def test_gone_during_a_swap_and_back_after_it_and_after_a_rollback(self):
        seen = []

        def watching(src, dst):
            if Path(src).parent != self.game / 'update':   # the commit's folder renames: the build is in by then
                seen.append(self.done())
            os.replace(src, dst)

        self.assertEqual(self.stage_and_apply(watching), 0)
        self.assertEqual(set(seen), {False})
        self.assertTrue(self.done())
        seen.clear()
        with mock.patch('installer.update.rename', watching):
            self.assertEqual(self.rollback(), 0)
        self.assertEqual(set(seen), {False})
        self.assertTrue(self.done())

    def test_rollback_to_a_build_made_before_the_done_file(self):
        (self.game / state.DONE).unlink()
        self.assertEqual(self.stage_and_apply(), 0)
        self.assertTrue(self.done())
        self.assertEqual(self.rollback(), 0)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertTrue(self.done())

    def test_back_after_an_undone_swap(self):
        self.assertEqual(self.stage_and_apply(failing_replace(4)), update.FAILED)
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertTrue(self.done())

    def test_gone_while_a_swap_is_stuck_and_back_once_it_is_undone(self):
        self.assertEqual(self.stage_and_apply(failing_replace(4, undo_fail_at=(5,))), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.swap_stuck')
        self.assertFalse(self.done())
        self.assertEqual(self.rollback(), update.FAILED)   # undoes the swap, then finds nothing to roll back to
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertTrue(self.done())

    def test_gone_after_a_crash_mid_swap_and_back_once_it_is_undone(self):
        with self.assertRaises(Crash):
            self.stage_and_apply(failing_replace(4, Crash))
        self.assertFalse(self.done())
        self.assertEqual(self.rollback(), update.FAILED)
        self.assertTrue(self.done())

    def test_there_when_only_the_previous_build_is_left_to_store(self):
        def held(src, dst):
            if Path(src).name == 'previous.part':
                raise PermissionError('held')
            os.replace(src, dst)

        with mock.patch('installer.update.COMMIT_RETRY_SECONDS', 0):
            self.assertEqual(self.stage_and_apply(held), 0)
        self.assertEqual(update.read_json(self.game / 'update' / update.JOURNAL)['phase'], 'commit')
        self.assertTrue(self.done())


class FailuresTest(Bed):
    def test_no_folder_links_fails_stage_cleanly(self):
        staged = self.game / 'update' / 'staged'
        with mock.patch('installer.update.make_link', mock.Mock(side_effect=OSError('not NTFS'))):
            self.assertEqual(self.cli('0.2.1', '--stage', str(staged), '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_no_links')
        self.assertFalse(staged.exists())
        self.assertEqual(FAKE.ran, [])

    def test_unexpected_errors_become_4_with_a_result(self):
        staged = self.game / 'update' / 'staged'
        with mock.patch('installer.update.shutil.copy2', mock.Mock(side_effect=OSError('disk full'))):
            self.assertEqual(self.cli('0.2.1', '--stage', str(staged), '--dest', str(self.game)), update.FAILED)
        r = self.result()
        self.assertEqual((r['error'], r['intact'], r['exit']), ('internal', True, 4))
        self.assertIn('disk full', r['params']['detail'])
        fd = update.take_lock(self.game / 'update' / update.LOCK)
        self.assertIsNotNone(fd)   # let go of
        update.release_lock(fd)

    def test_a_good_update_stays_good_when_previous_cannot_go(self):
        with mock.patch('installer.update.remove_tree', mock.Mock(side_effect=PermissionError('held'))):
            self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), 0)
        self.assertTrue(self.result()['ok'])

    def test_failing_retries_keep_the_backup_from_before_the_update(self):
        FAKE.fail = 'compile'
        for _ in range(4):
            self.assertEqual(self.cli('0.2.1', '--apply-update', '--dest', str(self.game)), update.FAILED)
            FAKE.fail = 'compile'
        [only] = self.backups()
        self.assertTrue(only.startswith('0.2.0-'))

    def test_stage_on_another_disk_makes_no_folder(self):
        staged = self.base / 'elsewhere' / 'staged'
        with mock.patch('installer.update.same_disk', lambda a, b: False):
            self.assertEqual(self.cli('0.2.1', '--stage', str(staged), '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_other_disk')
        self.assertFalse((self.base / 'elsewhere').exists())

    def test_stage_refuses_a_folder_inside_a_linked_input(self):
        real = self.base / 'shared-mods'
        real.mkdir()
        update.make_link(real, self.game / 'mods')   # mods is a junction, as on a feature instance
        self.assertTrue(update.is_inside(real / 'staged', self.game / 'mods'))
        self.assertEqual(self.cli('0.2.1', '--stage', str(real / 'staged'), '--dest', str(self.game)), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.stage_not_empty')
        update.unlink(self.game / 'mods')

    def test_relaunch_and_wait_pid_do_not_go_with_stage(self):
        for argv in (('--relaunch',), ('--wait-pid', '5')):
            with self.assertRaises(SystemExit) as e:
                self.cli('0.2.1', '--stage', str(self.game / 'update' / 'staged'), *argv, '--dest', str(self.game))
            self.assertEqual(e.exception.code, 2)

    def test_play_still_hands_them_to_the_game(self):
        got = []
        with mock.patch('installer.cli.plays.run', lambda dest, args: got.append(list(args)) or 0):
            self.assertEqual(self.cli('0.2.0', '--play', '--dest', str(self.game), '--relaunch', '--wait-pid', '7',
                                      '--fullscreen'), 0)
        self.assertEqual(sorted(got[0]), sorted(['--fullscreen', '--relaunch', '--wait-pid', '7']))



class ReviewFindingsTest(Bed):
    """The failure paths the pre-PR review traced: each one keeps the install whole or says why not."""

    def setUp(self):
        super().setUp()
        self.staged = self.game / 'update' / 'staged'
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.staged), '--dest', str(self.game)), 0)

    def apply(self, *more):
        return self.cli('0.2.1', '--apply-staged', str(self.staged), '--dest', str(self.game), *more)

    def rollback(self, *more):
        return self.cli('0.2.1', '--rollback', '--dest', str(self.game), *more)

    def test_a_quick_refusal_still_waits_for_the_game_first(self):
        game = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'])
        try:
            with mock.patch.object(update, 'WAIT_PID_SECONDS', 0.5):
                # no previous build: refused at once in the past, and the game relaunched beside the closing one
                self.assertEqual(self.rollback('--wait-pid', str(game.pid), '--relaunch'), update.REFUSED)
        finally:
            game.kill()
            game.wait()
        self.assertEqual(self.result()['error'], 'update.game_running')
        self.assertEqual(self.relaunched, [])

    def test_staging_leaves_an_unfinished_swap_for_after_the_game(self):
        with mock.patch('installer.update.rename', failing_replace(4, Crash)):
            with self.assertRaises(Crash):
                self.apply()
        moved = update.read_json(self.game / 'update' / update.JOURNAL)['moves']
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.staged), '--dest', str(self.game)), update.REFUSED)
        self.assertEqual(self.result()['error'], 'update.swap_pending')
        self.assertEqual(update.read_json(self.game / 'update' / update.JOURNAL)['moves'], moved)   # untouched
        self.assertEqual(self.apply(), 0)   # an action that waits for the game undoes it, then swaps
        self.assertEqual(self.exe(), 'exe 0.2.1')

    def test_a_failed_manifest_write_undoes_the_swap(self):
        real = update.write_json

        def write(path, data):
            if Path(path).name == update.MANIFEST:
                raise OSError('disk full')
            return real(path, data)

        with mock.patch('installer.update.write_json', write):
            self.assertEqual(self.apply('--relaunch'), update.FAILED)
        r = self.result()
        self.assertEqual((r['error'], r['intact']), ('update.swap_failed', True))
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertFalse((self.game / 'update' / update.JOURNAL).exists())
        self.assertEqual(self.relaunched, [self.game])

    def test_an_old_previous_that_cannot_be_removed_blocks_nothing(self):
        self.assertEqual(self.apply(), 0)
        real = update.remove_tree

        def held(path):
            if Path(path).name.startswith(('previous.old', 'previous.orphan')):
                raise PermissionError('held')
            return real(path)

        with mock.patch('installer.update.remove_tree', held):
            for exe in ('exe 0.2.0', 'exe 0.2.1', 'exe 0.2.0'):
                self.assertEqual(self.rollback(), 0)
                self.assertEqual(self.exe(), exe)
                self.assertTrue(self.result()['ok'])
                self.assertFalse((self.game / 'update' / update.JOURNAL).exists())
        self.assertEqual(self.rollback(), 0)   # released: the leftovers go
        self.assertEqual([p.name for p in (self.game / 'update').glob('previous.*')], [])

    def test_a_stage_made_from_another_build_is_built_again_in_place(self):
        mark = update.read_json(self.staged / update.STAGE_MARK)
        update.write_json(self.staged / update.STAGE_MARK, {**mark, 'from': '0.1.23'})
        FAKE.ran = []
        self.assertEqual(self.apply(), 0)
        self.assertIn(('compile', self.game.name), FAKE.ran)
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertFalse((self.game / 'update' / update.PREVIOUS).exists())   # the long way keeps no version

    def test_an_update_in_place_drops_the_stage_it_makes_stale(self):
        self.assertEqual(self.cli('0.2.2', '--apply-update', '--dest', str(self.game)), 0)
        self.assertFalse(self.staged.exists())
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')   # links only

    def test_rollback_moves_only_build_entries(self):
        self.assertEqual(self.apply(), 0)
        manifest_path = self.game / 'update' / 'previous' / update.MANIFEST
        manifest = update.read_json(manifest_path)
        for names in (['profile', *manifest['names']], ['..', *manifest['names']], manifest['names'][:-1],
                      [str(self.game / 'romfs'), *manifest['names']], [7, *manifest['names']]):
            update.write_json(manifest_path, {**manifest, 'names': names})
            self.assertEqual(self.rollback(), update.FAILED, names)
            self.assertEqual(self.result()['error'], 'update.no_previous')
        update.write_json(manifest_path, {**manifest, 'replaced_by': '0.2.2'})   # kept by a swap of another build
        self.assertEqual(self.rollback(), update.FAILED)
        self.assertEqual(self.result()['error'], 'update.previous_stale')
        self.assertEqual(self.exe(), 'exe 0.2.1')
        self.assertEqual((self.game / 'profile' / 'save' / 'slot1.sav').read_bytes(), b'my save')

    def test_a_folder_rebuilt_by_hand_after_a_cut_swap_is_left_alone(self):
        with mock.patch('installer.update.rename', failing_replace(4, Crash)):
            with self.assertRaises(Crash):
                self.apply()
        self.install('0.2.0')   # the player runs Setup by hand: a whole build again
        self.assertEqual(self.rollback(), update.FAILED)   # nothing to roll back to, and nothing undone
        self.assertEqual(self.result()['error'], 'update.no_previous')
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertFalse((self.game / 'update' / update.JOURNAL).exists())

    def test_a_journal_naming_other_places_is_not_followed(self):
        outside = self.base / 'elsewhere'
        outside.mkdir()
        (outside / 'mine.txt').write_text('mine')
        journal = {'phase': 'renames', 'dest': str(self.game), 'source': str(self.staged),
                   'record': 'x', 'moves': [[str(outside / 'mine.txt'), str(self.game / 'mine.txt')]]}
        update.write_json(self.game / 'update' / update.JOURNAL, journal)
        self.assertEqual(self.apply('--relaunch'), update.FAILED)
        r = self.result()
        self.assertEqual((r['error'], r['intact']), ('update.journal_unreadable', False))
        self.assertEqual((outside / 'mine.txt').read_text(), 'mine')
        self.assertEqual(self.relaunched, [])

    def test_a_cancel_while_waiting_relaunches_nothing(self):
        with mock.patch('installer.update.wait_pid', mock.Mock(side_effect=KeyboardInterrupt)), \
                mock.patch('installer.update.pid_alive', lambda pid: True):
            self.assertEqual(self.apply('--wait-pid', '1234', '--relaunch'), update.CANCELLED)
        self.assertTrue(self.result()['intact'])
        self.assertEqual(self.relaunched, [])   # the old game may still be closing

    def test_a_swap_cut_after_its_last_rename_is_finished(self):
        real = update.write_json

        def crash(path, data):
            if Path(path).name == update.MANIFEST:
                raise Crash()
            return real(path, data)

        with mock.patch('installer.update.write_json', crash):
            with self.assertRaises(Crash):
                self.apply()
        self.assertEqual(self.exe(), 'exe 0.2.1')   # every rename was made
        self.assertEqual(self.rollback(), 0)   # the previous build was stored first, so it can come back
        self.assertEqual(self.exe(), 'exe 0.2.0')
        self.assertFalse((self.game / 'update' / update.JOURNAL).exists())

    def test_a_staging_folder_left_without_its_record_is_prepared_again(self):
        (self.staged / state.NAME).unlink()   # a removal that stopped partway
        self.assertEqual(self.cli('0.2.1', '--stage', str(self.staged), '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(self.staged), 'exe 0.2.1')
        self.assertEqual(self.apply(), 0)

    def test_a_staging_folder_whose_removal_stopped_keeps_its_mark(self):
        real = update.remove_tree

        def stops(path):
            if Path(path).name == GAME_EXE:   # a file held open: the removal stops there
                raise PermissionError('held')
            return real(path)

        self.assertEqual(self.apply(), 0)   # its build went in; the staging folder only holds what stayed
        (self.staged).mkdir()
        (self.staged / GAME_EXE).write_text('left')
        update.write_json(self.staged / update.STAGE_MARK, {'dest': str(self.game), 'prepared': True})
        with mock.patch('installer.update.remove_tree', stops):
            update.remove_stage(self.staged)
        self.assertTrue((self.staged / update.STAGE_MARK).is_file())
        self.assertEqual(self.cli('0.2.2', '--stage', str(self.staged), '--dest', str(self.game)), 0)
        self.assertEqual(self.exe(self.staged), 'exe 0.2.2')

    def test_a_file_system_without_locks_runs_unlocked(self):
        import errno
        target = 'msvcrt.locking' if os.name == 'nt' else 'fcntl.flock'
        with mock.patch(target, mock.Mock(side_effect=OSError(errno.ENOLCK, 'no locks'))):
            self.assertEqual(self.apply(), 0)
        self.assertEqual(self.exe(), 'exe 0.2.1')

if __name__ == '__main__':
    unittest.main()
