"""tools/run_game.py: the checks that need no game: the argument checks that refuse before anything is deleted or
locked, check_log, the run folder guard (empty_run_folder and its marker), --no-save / --keep-save and --stop-at.

The argument checks drive main() with a fake exe file and temporary build folders, so the repository's build/ folder
is never touched. No game files.

    python tests/run_game_test.py
"""
import contextlib
import io
import json
import os
import re
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import run_game as rg  # noqa: E402


def fake_exe_dir(base):
    exe_dir = base / 'exe'
    exe_dir.mkdir()
    (exe_dir / rg.EXE).write_bytes(b'')
    os.chmod(exe_dir / rg.EXE, 0o755)
    return exe_dir


class ArgumentChecks(unittest.TestCase):
    """main() refuses bad arguments with a usage error (exit 2) before it locks, empties or copies anything."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        base = Path(self.tmp.name)
        self.build = base / 'build'
        self.exe_dir = fake_exe_dir(base)
        (self.build / 'profile').mkdir(parents=True)
        (self.build / 'save-backup').mkdir()
        self.plan = base / 'plan.txt'
        self.plan.write_text('wait 1\n', encoding='utf-8')
        self.out = base / 'out'
        self.out.mkdir()
        (self.out / 'keep.txt').write_text('mine', encoding='utf-8')
        for name, value in (('PROFILE', self.build / 'profile'), ('SAVES', self.build / 'save-backup'),
                            ('SLOTS', self.build / 'run-slots'), ('RUNS', self.build / 'test-runs'),
                            ('GPU_LOCK', self.build / '.gpu-run.lock')):
            patcher = mock.patch.object(rg, name, value)
            patcher.start()
            self.addCleanup(patcher.stop)

    def refused(self, *args):
        """Runs main() with the arguments; returns its stderr and checks it exited with 2 and changed nothing."""
        argv = ['run_game.py', str(self.exe_dir), *args]
        err = io.StringIO()
        with mock.patch.object(sys, 'argv', argv), contextlib.redirect_stderr(err):
            with self.assertRaises(SystemExit) as cm:
                rg.main()
        self.assertEqual(cm.exception.code, 2, err.getvalue())
        self.assertFalse(rg.SLOTS.exists(), 'a lock or slot was taken')
        self.assertFalse(rg.RUNS.exists(), 'a run folder was made')
        self.assertEqual([p.name for p in self.out.iterdir()], ['keep.txt'])
        self.assertEqual(os.listdir(self.exe_dir), [rg.EXE])
        return err.getvalue()

    def plan_args(self, *args):
        return ['--plan', str(self.plan), '--out', str(self.out), *args]

    def test_missing_plan(self):
        err = self.refused('--plan', str(Path(self.tmp.name) / 'nope.txt'), '--out', str(self.out))
        self.assertIn('no such file', err)

    def test_tags_with_path_parts_or_trailing_dot(self):
        for tag in ('../x', 'a/b', 'a\\b', 'x.', '.x', ''):
            with self.subTest(tag=tag):
                self.assertIn('--tag', self.refused(*self.plan_args('--tag', tag)))

    def test_seconds_and_timeout_must_be_positive_numbers(self):
        for opt in ('--seconds', '--timeout'):
            for value in ('nan', 'inf', '0', '-1'):
                with self.subTest(opt=opt, value=value):
                    self.assertIn(opt, self.refused(*self.plan_args(opt, value)))

    def test_seconds_required_without_plan(self):
        self.assertIn('--seconds is required', self.refused())

    def test_bad_regexes(self):
        for opt in ('--expect', '--reject'):
            with self.subTest(opt=opt):
                self.assertIn('--expect / --reject', self.refused(*self.plan_args(opt, '(unclosed')))

    def test_save_must_be_a_folder_of_save_backup(self):
        (Path(self.tmp.name) / 'outside').mkdir()
        for save in ('../outside', '..', 'missing', 'a/b'):
            with self.subTest(save=save):
                self.assertIn('--save', self.refused(*self.plan_args('--save', save)))

    def test_plan_only_options_without_plan(self):
        self.assertIn('works only with --plan', self.refused('--seconds', '5', '--mods'))

    def test_no_save_and_save_together(self):
        (self.build / 'save-backup' / 'st').mkdir()
        self.assertIn('--no-save and --save', self.refused(*self.plan_args('--no-save', '--save', 'st')))

    def test_keep_save_name(self):
        for name in ('../x', 'a/b', 'x.', '', 'con', 'AUX', 'nul.txt', 'st.new-12', 'st.old-3'):
            with self.subTest(name=name):
                self.assertIn('--keep-save', self.refused(*self.plan_args('--keep-save', name)))

    def test_keep_save_never_replaces_a_folder_it_did_not_make(self):
        (self.build / 'save-backup' / 'mine').mkdir()
        self.assertIn('not made by --keep-save', self.refused(*self.plan_args('--keep-save', 'mine')))

    def test_state_key_needs_keep_save(self):
        self.assertIn('--state-key works only with --keep-save', self.refused(*self.plan_args('--state-key', 'k')))

    def test_stop_at_needs_a_plan_and_a_good_regex(self):
        self.assertIn('--stop-at works only with --plan', self.refused('--seconds', '5', '--stop-at', 'x'))
        self.assertIn('--expect / --reject', self.refused(*self.plan_args('--stop-at', '(')))
        for value in ('nan', '-1', '601'):
            with self.subTest(value=value):
                self.assertIn('--stop-delay', self.refused(*self.plan_args('--stop-at', 'x', '--stop-delay', value)))


class KeepSave(unittest.TestCase):
    """--no-save empties a profile copy of saves; --keep-save copies the run's save aside and puts it in place only
    when the run passed."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        base = Path(self.tmp.name)
        self.saves = base / 'save-backup'
        patcher = mock.patch.object(rg, 'SAVES', self.saves)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.src = base / 'profile'
        (self.src / 'save' / 'user1').mkdir(parents=True)
        (self.src / 'save' / 'user1' / 'slot.bin').write_bytes(b'old')
        (self.src / 'save-tx').mkdir()
        (self.src / 'account.dat').write_bytes(b'acct')
        self.prof = base / 'prof-x'

    def test_no_save_copy(self):
        rg.profile_copy(self.prof, None, self.src, no_save=True)
        self.assertEqual(sorted(p.name for p in self.prof.iterdir()), ['account.dat'])

    def test_kept_when_passed_with_its_stamp(self):
        rg.profile_copy(self.prof, None, self.src)
        line = rg.keep_save(self.prof, 'st')
        self.assertIn('copied (1 files)', line)
        self.assertEqual(rg.place_save('st', True, {'exe': 'e1', 'key': 'k1'}), (True, ''))
        self.assertEqual((self.saves / 'st' / 'slot.bin').read_bytes(), b'old')
        self.assertEqual(json.loads((self.saves / 'st.json').read_text(encoding='utf-8')), {'exe': 'e1', 'key': 'k1'})
        self.assertFalse(rg.new_save('st').exists())

    def test_save_name_from_the_account(self):
        prof = Path(self.tmp.name) / 'acct'
        prof.mkdir()
        (prof / 'account.uid').write_bytes(bytes.fromhex('557e6fe1e8b6197baef00ff8ca5f34c7'))
        self.assertEqual(rg.account_save_name(prof), 'c7345fcaf80ff0ae7b19b6e8e16f7e55')

    def test_a_state_goes_into_a_profile_that_never_saved(self):
        src = Path(self.tmp.name) / 'nosave'
        src.mkdir()
        (src / 'account.uid').write_bytes(bytes(range(16)))
        (self.saves / 'st').mkdir(parents=True)
        (self.saves / 'st' / 'slot.bin').write_bytes(b'kept')
        rg.profile_copy(self.prof, 'st', src)
        users = list((self.prof / 'save').iterdir())
        self.assertEqual([u.name for u in users], [rg.account_save_name(src)])
        (src / 'save-tx' / 'new').mkdir(parents=True)
        rg.profile_copy(self.prof, 'st', src)
        self.assertFalse((self.prof / 'save-tx').exists())
        self.assertEqual((users[0] / 'slot.bin').read_bytes(), b'kept')

    def test_each_run_keeps_into_its_own_folder(self):
        self.assertIn(str(os.getpid()), rg.new_save('st').name)

    def test_placing_over_an_older_state_leaves_only_the_new_one(self):
        (self.saves / 'st').mkdir(parents=True)
        (self.saves / 'st' / 'slot.bin').write_bytes(b'older')
        rg.profile_copy(self.prof, None, self.src)
        rg.keep_save(self.prof, 'st')
        self.assertEqual(rg.place_save('st', True, {'exe': 'e2'}), (True, ''))
        self.assertEqual((self.saves / 'st' / 'slot.bin').read_bytes(), b'old')
        self.assertEqual(sorted(p.name for p in self.saves.iterdir()), ['st', 'st.json'])

    def test_a_refused_rename_keeps_the_older_state_and_its_stamp(self):
        (self.saves / 'st').mkdir(parents=True)
        (self.saves / 'st' / 'slot.bin').write_bytes(b'older')
        (self.saves / 'st.json').write_text('{"exe": "e1"}', encoding='utf-8')
        rg.profile_copy(self.prof, None, self.src)
        rg.keep_save(self.prof, 'st')
        real = Path.rename
        def refuse(p, target):
            if p.name == 'st':
                raise PermissionError('held open')
            return real(p, target)
        with mock.patch.object(Path, 'rename', refuse):
            placed, why = rg.place_save('st', True, {'exe': 'e2'})
        self.assertFalse(placed)
        self.assertIn('moved aside', why)
        self.assertEqual((self.saves / 'st' / 'slot.bin').read_bytes(), b'older')
        self.assertEqual(json.loads((self.saves / 'st.json').read_text(encoding='utf-8')), {'exe': 'e1'})
        self.assertEqual(sorted(p.name for p in self.saves.iterdir()), ['st', 'st.json'])

    def test_a_copy_that_fails_leaves_nothing(self):
        rg.profile_copy(self.prof, None, self.src)
        with mock.patch.object(rg.shutil, 'copytree', side_effect=OSError('disk full')):
            line = rg.keep_save(self.prof, 'st')
        self.assertIn('could not be copied', line)
        self.assertFalse(rg.new_save('st').exists())
        self.assertFalse(rg.place_save('st', True)[0])

    def test_the_copy_is_dated_now_not_like_its_source(self):
        old = time.time() - 3 * 86400
        os.utime(self.src / 'save' / 'user1', (old, old))
        rg.profile_copy(self.prof, None, self.src)
        rg.keep_save(self.prof, 'st')
        self.assertGreater(rg.new_save('st').stat().st_mtime, time.time() - 600)

    def test_dropped_when_failed_and_older_state_kept(self):
        (self.saves / 'st').mkdir(parents=True)
        (self.saves / 'st' / 'slot.bin').write_bytes(b'good')
        rg.profile_copy(self.prof, None, self.src)
        rg.keep_save(self.prof, 'st')
        self.assertFalse(rg.place_save('st', False)[0])
        self.assertEqual((self.saves / 'st' / 'slot.bin').read_bytes(), b'good')
        self.assertFalse(rg.new_save('st').exists())

    def test_no_save_left(self):
        rg.profile_copy(self.prof, None, self.src, no_save=True)
        self.assertIn('no save', rg.keep_save(self.prof, 'st'))
        self.assertFalse(rg.place_save('st', True)[0])


class StopAt(unittest.TestCase):
    def test_kills_after_the_matching_line(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / 'xcx.log'
            log.write_text('a\nsave meta: commit: 1 bytes\nb\n', encoding='utf-8')

            class Proc:
                killed = False

                def poll(self):
                    return 0 if self.killed else None

                def kill(self):
                    self.killed = True
            proc, stopped = Proc(), []
            rg.watch_log(log, re.compile('save meta: commit'), 0, proc, stopped, poll=0)
            self.assertTrue(proc.killed)
            self.assertEqual(stopped, ['save meta: commit: 1 bytes', True])   # True: the watcher ended the game

    def test_game_that_ends_by_itself_in_the_delay_keeps_its_exit(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / 'xcx.log'
            log.write_text('match\n', encoding='utf-8')

            class Proc:   # running at the first look, then gone (a crash in the delay)
                polls = 0

                def poll(self):
                    self.polls += 1
                    return None if self.polls == 1 else 3221225477

                def kill(self):
                    raise AssertionError('killed a game that had already ended')
            stopped = []
            rg.watch_log(log, re.compile('match'), 5, Proc(), stopped, poll=0)
            self.assertEqual(stopped, ['match'])

    def test_last_line_read_after_the_game_ended(self):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / 'xcx.log'
            log.write_text('a\nthe last line, no line end', encoding='utf-8')

            class Ended:
                def poll(self):
                    return 0
            stopped = []
            rg.watch_log(log, re.compile('the last line'), 0, Ended(), stopped, poll=0)
            self.assertEqual(stopped, ['the last line, no line end'])


class CheckLog(unittest.TestCase):
    def run_check(self, text, expect, reject):
        with tempfile.TemporaryDirectory() as d:
            log = Path(d) / 'xcx.log'
            log.write_text(text, encoding='utf-8')
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                failed = rg.check_log(log, [re.compile(p) for p in expect], [re.compile(p) for p in reject])
        return failed, out.getvalue()

    def test_no_checks_needs_no_log(self):
        self.assertEqual(rg.check_log(Path('does-not-exist.log'), [], []), 0)

    def test_expected_found(self):
        failed, out = self.run_check('boot\nmenu: step 7/7\n', [r'step \d/7'], [])
        self.assertEqual(failed, 0)
        self.assertIn('ok   expect', out)

    def test_expected_missing(self):
        failed, out = self.run_check('boot\n', [r'step \d/7'], [])
        self.assertEqual(failed, 1)
        self.assertIn('FAIL expect', out)

    def test_rejected_found(self):
        failed, out = self.run_check('boot\nplan line not understood\n', [], ['not understood'])
        self.assertEqual(failed, 1)
        self.assertIn('FAIL reject', out)
        self.assertIn('plan line not understood', out)

    def test_rejected_absent(self):
        failed, out = self.run_check('boot\n', [], ['not understood'])
        self.assertEqual(failed, 0)
        self.assertIn('ok   reject', out)

    def test_failures_add_up(self):
        failed, _ = self.run_check('bad\n', ['good', 'better'], ['bad'])
        self.assertEqual(failed, 3)


class EmptyRunFolder(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.out = Path(self.tmp.name) / 'run'
        self.out.mkdir()

    def fill(self):
        (self.out / 'xcx.log').write_text('log', encoding='utf-8')
        (self.out / 'shots').mkdir()
        (self.out / 'shots' / 'a.png').write_bytes(b'x')

    def test_empty_folder_is_fine(self):
        rg.empty_run_folder(self.out)
        self.assertEqual(list(self.out.iterdir()), [])

    def test_marked_folder_is_emptied_but_keeps_the_marker(self):
        self.fill()
        (self.out / rg.RUN_MARK).write_text('mark', encoding='utf-8')
        rg.empty_run_folder(self.out)
        self.assertEqual([p.name for p in self.out.iterdir()], [rg.RUN_MARK])

    def test_symlink_is_unlinked_not_followed(self):
        target = Path(self.tmp.name) / 'target'
        target.mkdir()
        (target / 'precious.txt').write_text('keep', encoding='utf-8')
        try:
            os.symlink(target, self.out / 'link', target_is_directory=True)
        except (OSError, NotImplementedError) as e:
            self.skipTest(f'symlinks cannot be made here without privileges: {e}')
        (self.out / rg.RUN_MARK).write_text('mark', encoding='utf-8')
        rg.empty_run_folder(self.out)
        self.assertEqual([p.name for p in self.out.iterdir()], [rg.RUN_MARK])
        self.assertEqual((target / 'precious.txt').read_text(encoding='utf-8'), 'keep')

    def test_unmarked_nonempty_folder_is_refused_by_main(self):
        # the refusal sits in main() ahead of empty_run_folder, so drive main() with a fake exe and temporary folders
        self.fill()
        base = Path(self.tmp.name)
        exe_dir = fake_exe_dir(base)
        plan = base / 'plan.txt'
        plan.write_text('wait 1\n', encoding='utf-8')
        (base / 'profile').mkdir()
        argv = ['run_game.py', str(exe_dir), '--plan', str(plan), '--out', str(self.out),
                '--profile', str(base / 'profile')]
        # main() takes its run locks before it looks at the folder: keep the handles, to close them before the
        # temporary folder goes (Windows can't remove an open file)
        locks = []
        take = rg.take_run_lock
        def take_and_keep(name):
            locks.append(take(name))
            return locks[-1]
        with mock.patch.object(rg, 'SLOTS', base / 'slots'), mock.patch.object(sys, 'argv', argv),                 mock.patch.object(rg, 'take_run_lock', take_and_keep):
            with self.assertRaises(SystemExit) as cm:
                rg.main()
        for f in locks:
            f.close()
        self.assertIn('not a run folder', str(cm.exception.code))
        self.assertEqual(sorted(p.name for p in self.out.iterdir()), ['shots', 'xcx.log'])
        self.assertEqual((self.out / 'xcx.log').read_text(encoding='utf-8'), 'log')


if __name__ == '__main__':
    unittest.main()
