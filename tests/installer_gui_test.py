"""The installer window: event model, form, catalogs, cancel, a self-closing Tk run and one end-to-end run.

    .venv-py314\\Scripts\\python tests\\installer_gui_test.py

The end-to-end test runs the real CLI in --verify mode on a finished install (every step skips) and folds its events
through the same code the window uses (the fixture's step keys are recomputed for the checkout under test, because the keys fingerprint recomp/, tools/ and runtime/). The install is build/inst-gui/e2e-install: hard links to build/install-test, so
nothing there is written, except the state file and xcx.ini, which a run rewrites and which are copied. The run hashes
the 17 GB RomFS; it is skipped when the hash differs from the expected one in all three tries. On the developer machine
(RAM with a bad bit) a buffered read of a file sometimes returns flipped bits from the page cache while the file on
disk is intact (an unbuffered read of install-test's romfs.bin gives the expected hash), so such a skip is the machine,
not the installer. It is also skipped when build/install-test is absent.
"""
import io
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import layout as layouts  # noqa: E402
from installer import state as statefile  # noqa: E402
from installer.events import Reporter  # noqa: E402
from installer.runner import Context  # noqa: E402
from installer.steps import all_steps  # noqa: E402
from installer.guilogic import (DONE, FAILED, PENDING, RUNNING, SKIPPED, Catalog, Form, Model, Process,  # noqa: E402
                                amount, describe_event, parse_line, windows_ui_language)

INSTALLED = ROOT / 'build' / 'install-test'
FIXTURE = ROOT / 'build' / 'inst-gui' / 'e2e-install'
COPIED = ('xcx.ini', statefile.NAME)   # written by a run, so never linked
START = {'type': 'start', 'release': 'r1', 'mode': 'install', 'dest': 'D:\\T', 'log': 'D:\\T.log',
         'steps': ['check', 'extract', 'lift', 'compile', 'prepare', 'cleanup']}


def fold(*events):
    m = Model()
    for e in events:
        m.apply(e)
    return m


class ParseTest(unittest.TestCase):
    def test_event_line(self):
        self.assertEqual(parse_line('{"type": "step", "step": "check", "state": "started"}\n')['step'], 'check')

    def test_noise_is_not_an_event(self):
        for line in ('', 'Traceback (most recent call last):', '{broken', '[1, 2]', '{"no_type": 1}', '{"type": 3}'):
            self.assertIsNone(parse_line(line), line)

    def test_unicode_survives(self):
        e = parse_line(json.dumps({'type': 'warning', 'id': 'x', 'params': {'p': 'Привет'}}, ensure_ascii=False))
        self.assertEqual(e['params']['p'], 'Привет')


class ModelTest(unittest.TestCase):
    def test_steps_follow_the_events(self):
        m = fold(START, {'type': 'plan', 'run': ['check', 'extract'], 'skip': {'lift': 'current', 'compile': 'current'}},
                 {'type': 'step', 'step': 'check', 'state': 'started'})
        self.assertEqual([m.states[s] for s in m.steps],
                         [RUNNING, PENDING, SKIPPED, SKIPPED, PENDING, PENDING])
        self.assertEqual(m.current, 'check')
        m.apply({'type': 'step', 'step': 'check', 'state': 'done', 'seconds': 1.0})
        self.assertEqual(m.states['check'], DONE)
        self.assertIsNone(m.current)
        m.apply({'type': 'step', 'step': 'extract', 'state': 'skipped', 'reason': 'current'})
        self.assertEqual(m.states['extract'], SKIPPED)

    def test_progress_fraction(self):
        m = fold(START, {'type': 'step', 'step': 'extract', 'state': 'started'},
                 {'type': 'progress', 'step': 'extract', 'phase': 'copy', 'done': 5, 'total': 20, 'unit': 'bytes'})
        self.assertEqual((m.current, m.phase, m.fraction()), ('extract', 'copy', 0.25))
        m.apply({'type': 'progress', 'step': 'extract', 'phase': 'merge'})
        self.assertIsNone(m.fraction())   # a phase without size is indeterminate
        m.apply({'type': 'progress', 'step': 'extract', 'phase': 'copy', 'done': 30, 'total': 20})
        self.assertEqual(m.fraction(), 1.0)

    def test_a_new_step_resets_progress(self):
        m = fold(START, {'type': 'progress', 'step': 'check', 'phase': 'inputs', 'done': 1, 'total': 2},
                 {'type': 'step', 'step': 'extract', 'state': 'started'})
        self.assertIsNone(m.phase)
        self.assertIsNone(m.fraction())

    def test_error_marks_the_step(self):
        m = fold(START, {'type': 'step', 'step': 'check', 'state': 'started'},
                 {'type': 'error', 'id': 'check.disk_space', 'step': 'check', 'params': {'path': 'D:\\T'}},
                 {'type': 'end', 'result': 'failed', 'seconds': 2})
        self.assertEqual(m.states['check'], FAILED)
        self.assertEqual(m.error[0], 'check.disk_space')
        self.assertEqual(m.result, 'failed')

    def test_space_text(self):
        m = fold({'type': 'space', 'dest': 'D:\\T', 'need': 36_400_000_000, 'free': 100_000_000_000, 'temp': 'C:\\t',
                  'temp_need': 0, 'temp_free': 5, 'same_disk': True})
        text = m.need_text(Catalog('en'))
        self.assertIn('36.4', text)
        self.assertIn('100.0', text)
        self.assertEqual(Model().need_text(Catalog('en')), '')
        m = fold({'type': 'space', 'dest': 'D:\\T', 'need': 20_000_000_000, 'free': 1, 'temp': 'C:\\t',
                  'temp_need': 2_000_000_000, 'temp_free': 3, 'same_disk': False})
        self.assertIn('C:\\t', m.need_text(Catalog('en')))

    def test_warnings_collect(self):
        m = fold(START, {'type': 'warning', 'id': 'warn.lang_needs_fonts', 'params': {'lang': 'ko'}})
        self.assertEqual(m.warnings, [('warn.lang_needs_fonts', {'lang': 'ko'})])

    def test_finish_without_end_event(self):
        m = fold(START, {'type': 'step', 'step': 'lift', 'state': 'started'})
        m.finish(-1073741510)
        self.assertEqual(m.result, 'failed')
        self.assertEqual(m.states['lift'], FAILED)
        self.assertEqual(m.error[0], 'ui.process_died')

    def test_finish_after_cancel(self):
        m = fold(START, {'type': 'step', 'step': 'lift', 'state': 'started'}, {'type': 'end', 'result': 'cancelled'})
        m.finish(3)
        self.assertEqual(m.result, 'cancelled')
        self.assertIsNone(m.error)
        self.assertEqual(m.states['lift'], PENDING)   # not finished; the next run resumes here

    def test_exit_code_3_alone_is_cancelled(self):
        m = Model()
        m.finish(3)
        self.assertEqual(m.result, 'cancelled')

    def test_unknown_event_is_ignored(self):
        m = fold(START, {'type': 'future_thing', 'x': 1})
        self.assertEqual(m.states['check'], PENDING)


class StyleTest(unittest.TestCase):
    """The window's style is remembered beside the paths and neither save drops the other's part."""

    def test_the_style_and_the_paths_are_kept_together(self):
        import tempfile
        from unittest import mock
        from installer import recent, theme
        self.assertEqual(theme.STYLES[0], 'f1')   # the default
        with tempfile.TemporaryDirectory() as d, mock.patch.object(recent, 'path', lambda: Path(d) / 'setup.json'):
            recent.write(recent.path(), {'dest': d})
            recent.save_style('game')
            self.assertEqual({k: recent.read()[k] for k in ('dest', 'style')}, {'dest': d, 'style': 'game'})


class RunStatesTest(unittest.TestCase):
    OK = [START, {'type': 'plan', 'run': ['check', 'extract'], 'skip': {'lift': 'current', 'compile': 'current',
                                                                     'prepare': 'current', 'cleanup': 'not_needed'}},
          {'type': 'step', 'step': 'check', 'state': 'started'}, {'type': 'step', 'step': 'check', 'state': 'done'},
          {'type': 'step', 'step': 'extract', 'state': 'started'}, {'type': 'step', 'step': 'extract', 'state': 'done'},
          {'type': 'step', 'step': 'lift', 'state': 'skipped'}, {'type': 'step', 'step': 'compile', 'state': 'skipped'},
          {'type': 'step', 'step': 'prepare', 'state': 'skipped'}, {'type': 'step', 'step': 'cleanup', 'state': 'done'},
          {'type': 'end', 'result': 'ok', 'seconds': 1}]
    FAILED = [START, {'type': 'step', 'step': 'check', 'state': 'started'}, {'type': 'step', 'step': 'check', 'state': 'done'},
              {'type': 'step', 'step': 'extract', 'state': 'started'},
              {'type': 'error', 'id': 'extract.romfs_mismatch', 'step': 'extract', 'params': {}},
              {'type': 'warning', 'id': 'warn.lang_needs_fonts', 'params': {'lang': 'ko'}},
              {'type': 'end', 'result': 'failed', 'seconds': 1}]

    def test_ok_run_has_only_done_and_skipped_steps(self):
        m = fold(*self.OK)
        m.finish(0)
        self.assertEqual(m.result, 'ok')
        self.assertIsNone(m.error)
        self.assertEqual({m.states[s] for s in m.steps}, {DONE, SKIPPED})

    def test_a_step_that_was_turned_off_ends_skipped_with_its_reason(self):
        m = fold(START, {'type': 'step', 'step': 'dlss', 'state': 'started'},
                 {'type': 'step', 'step': 'dlss', 'state': 'skipped', 'reason': 'off'})
        self.assertEqual((m.states['dlss'], m.reasons['dlss'], m.current), (SKIPPED, 'off', None))

    def test_a_new_run_keeps_nothing_of_the_failed_one(self):
        m = fold(*self.FAILED)
        m.finish(1)
        self.assertEqual(m.states['extract'], FAILED)
        for e in self.OK:   # the same model object fed a second run (the window makes a new one, but even then)
            m.apply(e)
        m.finish(0)
        self.assertEqual({m.states[s] for s in m.steps}, {DONE, SKIPPED})
        self.assertIsNone(m.error)
        self.assertEqual(m.warnings, [])
        self.assertEqual(m.result, 'ok')


class FormTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        (self.dir / 'base.nsp').write_bytes(b'x')

    def tearDown(self):
        self.tmp.cleanup()

    def form(self, **kw):
        values = dict(base=str(self.dump()), lang='en-US', dest=str(self.dir / 'out'))
        values.update(kw)
        return Form(**values)

    def test_complete_form(self):
        self.assertEqual(self.form().problems(), [])

    def test_empty_form(self):
        self.assertEqual(Form().problems(), ['ui.need_dest', 'ui.need_base', 'ui.need_lang'])

    def test_missing_files(self):
        self.assertEqual(self.form(base=str(self.dir / 'no.nup')).problems(), ['ui.missing_base'])

    def test_a_file_that_is_no_nup(self):
        self.assertEqual(self.form(base=str(self.dir / 'base.nsp')).problems(), ['ui.base_not_supported'])

    def test_unknown_language(self):
        self.assertEqual(self.form(lang='xx').problems(), ['ui.need_lang'])

    def test_command(self):
        cmd = self.form().command('py.exe', root=ROOT, temp=self.dir / 't', verify=True)
        self.assertEqual(cmd[:3], ['py.exe', '-m', 'installer'])
        for flag in ('--game', '--lang', '--dest', '--root', '--temp', '--verify'):
            self.assertIn(flag, cmd)
        self.assertEqual(cmd[cmd.index('--lang') + 1], 'en-US')

    def test_installed_folder_needs_only_itself(self):
        out = self.dir / 'out'
        statefile.save(self._mkdir(out), statefile.empty('r0') | {'lang': 'ru'})
        form = Form(dest=str(out))
        self.assertTrue(form.update_mode())
        self.assertEqual(form.problems(), [])
        cmd = form.command('py.exe')
        self.assertEqual(cmd, ['py.exe', '-m', 'installer', '--dest', str(out)])

    def test_shader_choice_on_the_command_line(self):   # now is the CLI's default, so it is left out
        out = self.dir / 'out'
        statefile.save(self._mkdir(out), statefile.empty('r0'))
        for value, tail in (('now', []), ('off', ['--prepare-shaders', 'off']),
                            ('background', ['--prepare-shaders', 'background'])):
            self.assertEqual(Form(dest=str(out), prepare_shaders=value).command('py.exe'),
                             ['py.exe', '-m', 'installer', '--dest', str(out)] + tail)
        for value, tail in (('now', ['--prepare-again']),
                            ('background', ['--prepare-shaders', 'background', '--prepare-again']),
                            ('off', ['--prepare-shaders', 'off'])):   # again means nothing with off
            self.assertEqual(Form(dest=str(out), prepare_shaders=value, prepare_again=True).command('py.exe'),
                             ['py.exe', '-m', 'installer', '--dest', str(out)] + tail)

    def test_has_shaders(self):   # Rebuild is greyed out until there is something to rebuild
        from installer.guilogic import has_shaders
        out = self._mkdir(self.dir / 'shaders')
        self.assertFalse(has_shaders(str(out)))
        self.assertFalse(has_shaders(''))
        (out / 'shader-cache').mkdir()
        self.assertFalse(has_shaders(str(out)))   # an empty cache folder
        (out / 'shader-cache' / 'x.spv').write_bytes(b'x')
        self.assertTrue(has_shaders(str(out)))
        other = self._mkdir(self.dir / 'listed')
        (other / 'shader-prepared.bin').write_bytes(b'x')
        self.assertTrue(has_shaders(str(other)))

    def test_time_left(self):
        from installer.guilogic import Catalog, describe_event, time_left
        cat = Catalog('en')
        self.assertEqual(time_left(cat, 20), 'less than a minute left')
        self.assertEqual(time_left(cat, 250), 'about 4 min left')
        e = {'type': 'progress', 'step': 'prepare', 'phase': 'shaders', 'done': 10, 'total': 100, 'unit': 'shaders',
             'left': 125}
        self.assertTrue(describe_event(cat, e).endswith('10 / 100 shaders, about 2 min left'))

    def test_installed_folder_still_checks_given_files(self):
        out = self.dir / 'out'
        statefile.save(self._mkdir(out), statefile.empty('r0'))
        self.assertEqual(Form(dest=str(out), base=str(self.dir / 'no.nsp')).problems(), ['ui.missing_base'])

    def dump(self):
        """An extracted game folder as installer/extracted.py find() takes it: exefs/main and romfs.bin."""
        game = self._mkdir(self.dir / 'dump' / 'exefs').parent
        (game / 'exefs' / 'main').write_bytes(b'x')
        (game / 'romfs.bin').write_bytes(b'x')
        return game

    def test_extracted_game(self):
        form = self.form()
        self.assertIsNotNone(form.extracted_game())
        cmd = form.command('py.exe')
        self.assertEqual(cmd[cmd.index('--game') + 1], str(self.dir / 'dump'))

    def test_folder_that_is_no_extracted_game(self):
        empty = self._mkdir(self.dir / 'empty')
        self.assertEqual(self.form(base=str(empty)).problems(), ['ui.base_not_extracted'])

    def test_extracted_game_texts(self):
        cat = Catalog('en')
        for id in ('ui.browse_folder', 'ui.pick_game_folder', 'ui.base_not_extracted', 'ui.base_not_supported', 'ui.extracted_game'):
            self.assertIn(id, cat.texts, id)

    def test_broken_state_is_a_new_install(self):
        out = self._mkdir(self.dir / 'out')
        (out / statefile.NAME).write_text('{nope', encoding='utf-8')
        self.assertFalse(Form(dest=str(out)).update_mode())

    @staticmethod
    def _mkdir(path):
        path.mkdir(parents=True, exist_ok=True)
        return path


class FileStateTest(unittest.TestCase):
    """The word at the end of a file's row in the window (App.file_state)."""

    def setUp(self):
        try:
            from installer.gui import App
        except ImportError as e:
            self.skipTest(str(e))   # a Python without tkinter
        self.word = lambda *a: App.file_state(
            SimpleNamespace(cat=lambda id, **_: id, row_problems=App.row_problems), *a)[0]

    def test_words(self):
        self.assertEqual(self.word('base', '', []), '')
        self.assertEqual(self.word('base', 'x', []), 'ui.file_found')
        for problem in ('ui.need_base', 'ui.missing_base', 'ui.base_not_extracted', 'ui.base_not_supported'):
            self.assertEqual(self.word('base', 'x', [problem]), 'ui.file_missing')
        self.assertEqual(self.word('base', 'x', ['ui.need_dest']), 'ui.file_found')


class CatalogTest(unittest.TestCase):
    def test_every_id_the_window_uses_exists(self):
        cat = Catalog('en')
        ids = ['ui.' + n for n in ('title', 'start', 'cancel', 'open_folder', 'notice', 'space_one', 'space_two',
                                   'process_died', 'result_ok', 'result_failed', 'result_cancelled')]
        ids += [f'step.{s}' for s in ('check', 'extract', 'lift', 'compile', 'prepare', 'cleanup')]
        ids += ['ui.state_' + n for n in ('started', 'done', 'skipped', 'pending', 'running', 'failed')]
        self.assertEqual([i for i in ids if not cat.has(i)], [])

    def test_codes_become_names(self):
        cat = Catalog('en')
        self.assertIn('Korean', cat('warn.lang_needs_fonts', lang='ko'))
        self.assertNotIn(' ko ', cat('warn.lang_needs_fonts', lang='ko'))
        self.assertNotIn('extract', cat('state.output_changed', step='extract'))
        self.assertIn(f"({cat('param.input.game')})", cat('check.input_missing', input='game', path='x'))
        self.assertNotIn('en-US', cat('check.lang_unknown', lang='xx', known='ja, en-US'))
        self.assertEqual(Catalog('en')('check.lang_unknown', lang='xx', known='ja, en-US'),
                         "Unknown language 'xx'. Known: Japanese, English (US).")

    def test_fallback_and_params(self):
        cat = Catalog('en')
        self.assertIn('36.4', cat('ui.log_space', need='36.4', free='1.0'))
        self.assertEqual(cat('no.such.id'), 'no.such.id')
        self.assertIn('a, b', cat('check.release_incomplete', paths=['a', 'b']))
        cat.set_language('de')   # unknown language falls back to English
        self.assertEqual(cat.lang, 'en')

    def test_describe_and_amount(self):
        cat = Catalog('en')
        self.assertEqual(amount(cat, 6e9, 16e9, 'bytes'), '6.0 / 16.0 GB')
        self.assertEqual(amount(cat, 6.4e6, 58.9e6, 'bytes'), '6 / 59 MB')
        self.assertEqual(amount(cat, 1, 9, 'shaders'), '1 / 9 shaders')
        self.assertEqual(amount(cat, 1, 9, 'widgets'), '1 / 9 widgets')
        line = describe_event(cat, {'type': 'step', 'step': 'check', 'state': 'done', 'seconds': 1.5})
        self.assertIn('1.5 s', line)
        self.assertEqual(describe_event(cat, {'type': 'start'}), '')

    def test_windows_language_is_a_known_value(self):
        self.assertEqual(windows_ui_language(), 'en')


BREAK_CHILD = 'import time\nprint("ready", flush=True)\ntime.sleep(60)\n'


class LogLineTest(unittest.TestCase):
    def test_a_failed_step_is_not_called_skipped(self):
        cat = Catalog('en')
        line = describe_event(cat, {'type': 'step', 'step': 'dlss', 'state': 'skipped', 'reason': 'failed'})
        self.assertTrue(line.endswith('did not finish'), line)
        self.assertNotIn('skipped', line)
        self.assertIn('skipped (turned off)',
                      describe_event(cat, {'type': 'step', 'step': 'dlss', 'state': 'skipped', 'reason': 'off'}))


class CancelTest(unittest.TestCase):
    def test_ctrl_break_ends_the_process_group(self):
        p = Process([sys.executable, '-c', BREAK_CHILD])
        try:
            self.assertEqual(p.lines.get(timeout=20).strip(), 'ready')
            t0 = time.monotonic()
            p.cancel()
            code = None
            while code is None and time.monotonic() - t0 < 20:
                code = p.poll()
                time.sleep(0.05)
            self.assertIsNotNone(code, 'the child ignored Ctrl+Break')
            self.assertNotEqual(code, 0)
        finally:
            p.kill()

    def test_kill_ends_what_the_process_started_too(self):
        grandchild = ("import subprocess, sys, time\n"
                      "p = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)'], start_new_session=True)\n"
                      "print(p.pid, flush=True)\ntime.sleep(60)\n")
        p = Process([sys.executable, '-c', grandchild])
        p.lines.get(timeout=30)
        p.kill()
        end = time.monotonic() + 15   # poll() answers only once nothing holds the output pipe any more
        while p.poll() is None and time.monotonic() < end:
            time.sleep(0.05)
        self.assertIsNotNone(p.poll())


class SmokeTest(unittest.TestCase):
    def test_every_screen(self):
        try:
            import tkinter  # noqa: F401
        except ImportError:
            self.skipTest('no tkinter')
        r = subprocess.run([sys.executable, '-m', 'installer.gui', '--selftest'], cwd=ROOT, timeout=120,
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])


class WindowTest(unittest.TestCase):
    """The window itself, with stand-ins for the setup process, the game and the mod library."""

    def setUp(self):
        try:
            import tkinter
            from installer import gui
        except ImportError as e:
            self.skipTest(str(e))
        self.gui = gui
        gui.fix_tcl_paths()
        layout = gui.layouts.find()
        try:
            self.root = tkinter.Tk()
        except tkinter.TclError as e:
            self.skipTest(str(e))   # no display
        self.root.attributes('-alpha', 0)
        self.raised = []
        self.root.report_callback_exception = lambda *e: self.raised.append(e)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.addCleanup(self.end)
        self.app = gui.App(self.root, 'en', layout, remember=False)
        self.settle()

    def end(self):
        if self.alive():
            self.root.destroy()
        self.assertEqual(self.raised, [])

    def alive(self):
        import tkinter
        try:
            return bool(self.root.winfo_exists())
        except tkinter.TclError:
            return False

    def settle(self, until=lambda: False, seconds=0.3):
        """Runs the window's events for a while, or until until() is true."""
        end = time.monotonic() + seconds
        while time.monotonic() < end and self.alive() and not until():
            self.root.update()
            time.sleep(0.005)

    def folder(self, name):
        d = Path(self.tmp.name) / name
        d.mkdir()
        (d / self.gui.GAME_EXE).write_bytes(b'')
        return d

    def running(self):
        """A run that goes on until .code is set."""
        import queue
        p = SimpleNamespace(lines=queue.Queue(), code=None, cancelled=0)
        p.poll = lambda: p.code

        def cancel():
            p.cancelled += 1
        p.cancel = cancel
        self.app.process = p
        self.app.show('run')
        self.root.after(10, self.app.poll)
        return p

    def mods_page(self, folder, entries=()):
        page = self.gui.ModsPage(self.app, folder, load=False)
        self.app.vars['dest'].set(str(folder))
        self.app.put_mods(page)
        page.show(list(entries))
        page.fetched = True
        self.app.show('mods')
        self.settle()
        return page

    @staticmethod
    def mod(id, enabled=False):
        return {'id': id, 'name': id, 'kind': 'romfs', 'installed': True, 'enabled': enabled, 'update': False}

    # An open question runs the window's events itself (wait_variable) and returns only once it is answered, so what
    # happens under it is put on timers; stuck() answers it when nothing else did.

    def stuck(self):
        self.was_stuck = True
        if self.alive() and self.app.desk.dialog:
            self.app.desk.dialog.close()

    def test_a_run_that_ends_under_a_question_closes_it(self):
        p, seen, self.was_stuck = self.running(), [], False
        self.root.after(50, self.app.ask_cancel)
        self.root.after(400, lambda: (seen.append(self.app.desk.dialog is not None), setattr(p, 'code', 0)))
        guard = self.root.after(8000, self.stuck)
        self.settle(lambda: self.app.screen == 'finish', 10)
        self.root.after_cancel(guard)
        self.assertEqual((seen, self.was_stuck), ([True], False))
        self.assertEqual((self.app.desk.dialog, self.app.process, self.app.screen), (None, None, 'finish'))
        self.assertEqual(p.cancelled, 0)

    def test_closing_twice_while_canceling_ends_the_window(self):
        p, seen, self.was_stuck = self.running(), [], False
        self.root.after(50, self.app.on_close)
        self.root.after(400, lambda: self.app.desk.dialog.close(True))
        # the second close asks nothing
        self.root.after(800, lambda: (self.app.on_close(), seen.append((p.cancelled, self.app.desk.dialog))))
        self.root.after(1000, lambda: setattr(p, 'code', 3))
        self.root.after(8000, self.stuck)
        self.settle(lambda: False, 10)   # until the window is gone
        self.assertEqual((seen, self.was_stuck, self.alive()), ([(1, None)], False, False))

    def test_closing_again_ends_a_run_that_does_not_stop(self):
        p = self.running()
        p.kill = lambda: setattr(p, 'code', 1)
        self.app.closing = time.monotonic()
        self.app.on_close()
        self.assertIsNone(p.code)   # it still gets time to clean up
        self.app.closing -= self.gui.KILL_AFTER + 1
        self.app.on_close()
        self.assertEqual(p.code, 1)
        self.settle(lambda: False, 5)
        self.assertFalse(self.alive())

    def test_the_log_stays_where_the_player_scrolled(self):
        self.running()
        self.settle()
        log = self.app.log
        for i in range(200):
            self.app.append_log(f'line {i}')
        self.settle()
        self.assertEqual(log.yview()[1], 1)
        self.app.scroll_log(-1)
        top = log.index('@0,0')
        for i in range(20):
            self.app.append_log(f'more {i}')
        self.settle()
        self.assertEqual(log.index('@0,0'), top)
        for _ in range(5):
            self.app.scroll_log(1)
        self.app.append_log('last')
        self.settle()
        self.assertEqual(log.yview()[1], 1)

    def test_the_mods_page_points_to_the_catalog_in_the_game(self):
        from unittest import mock
        from installer import state
        folder = self.folder('a')
        page = self.mods_page(folder, [self.mod('one')])
        words = {id: w.text for id, w in page.notice_words.items()}
        self.assertTrue(page.notice.winfo_ismapped())
        self.assertIn('new home', words['title'])
        self.assertIn('here in XCX Setup will be removed', words['text'])   # this tab, not the game's page
        self.assertIn('Once XCX Setup has built', words['way'])   # no finished build of this release in the folder
        self.assertIs(self.app.desk.at, page.shown['one'])   # the cursor still starts on the mods
        self.assertTrue(page.buttons['toggle'].enabled)      # and the page works as before
        with mock.patch.object(state, 'load', return_value={'complete': self.app.layout.release}), \
                mock.patch.object(self.gui.ModsPage, 'listed', lambda _s, _i: []):
            self.app.open_mods()   # the build was finished since
            self.settle(lambda: not page.busy, 5)
        self.assertIn('While you play', page.notice_words['way'].text)
        self.app.show('form')
        self.app.show('mods')
        self.settle()
        self.assertEqual(self.gui.unmapped(page.page), [])
        self.assertEqual(len(page.page.grid_slaves()), 3)    # the notice and both columns, where show() maps them again

    def test_the_cursor_waits_for_the_first_mods(self):
        import threading
        from unittest import mock
        go = threading.Event()
        folder = self.folder('a')
        self.app.vars['dest'].set(str(folder))
        for entries in ([self.mod('one'), self.mod('two')], []):
            go.clear()
            self.app.show('form')
            self.app.mods = None
            with mock.patch.object(self.gui.ModsPage, 'listed', lambda _s, _i: go.wait(10) and entries), \
                    mock.patch('installer.mods.fetch_index', return_value=[]):
                self.app.open_mods()
                self.settle()
                go.set()
                page = self.app.mods
                self.settle(lambda: not page.busy, 5)
            self.assertIs(self.app.desk.at, page.shown['one'] if entries else page.buttons['add_zip'])

    def test_the_wait_line_goes_with_the_change(self):
        page = self.mods_page(self.folder('a'), [self.mod('one')])
        page.busy = page.changing = True
        self.assertTrue(self.app.mods_busy())
        self.assertNotEqual(page.status.text, '')
        page.results.put(('ok', [self.mod('one', True)]))
        page.take_results()
        self.assertEqual(page.status.text, '')

    def test_another_folder_keeps_the_page_that_still_installs(self):
        page = self.mods_page(self.folder('a'))
        page.busy = page.changing = True
        self.app.show('form')
        self.app.vars['dest'].set(str(self.folder('b')))
        self.app.open_mods()
        self.assertIs(self.app.mods, page)
        self.assertTrue(self.app.mods_busy())
        page.busy = page.changing = False

    def test_the_buttons_follow_a_switched_mod(self):
        page = self.mods_page(self.folder('a'), [self.mod('one')])
        self.assertEqual(page.buttons['toggle'].text, 'Turn on')
        page.busy = True
        page.results.put(('then', (page.show, [self.mod('one', True)])))
        page.take_results()
        self.assertEqual(page.buttons['toggle'].text, 'Turn off')

    def test_what_the_game_lacks_grays_install_and_says_why(self):
        said = 'Needs: globe'
        have = dict(self.mod('set.one'), id='one', mid='set.one', update=True, lacks=['globe'], size=1)
        entry = dict(self.mod('set'), update=True, lacks=['globe'], parts=[have, dict(
            have, id='two', mid='set.two', name='set.two', installed=False, update=False)])
        single = dict(self.mod('old'), update=True, lacks=['globe'], url='https://example.invalid/x.zip')
        fits = dict(single, id='fits', name='fits', lacks=[])
        page = self.mods_page(self.folder('a'), [entry, single, fits])
        page.open_entry('set', True)
        for iid, on in (('set', False), ('set.one', False), ('set.two', False), ('old', False), ('fits', True)):
            with self.subTest(iid):
                page.picked = iid
                page.refresh_selection()
                self.assertEqual(page.buttons['install'].enabled, on)
                self.assertEqual(said in page.detail.text, not on)
        self.assertEqual(page.entry_state(entry), '0 of 1 parts on. Needs: globe')
        self.assertEqual([sorted(p) for p in page.bare(entry)['parts']], [['id', 'kind', 'name', 'size']] * 2)

    def test_an_entry_for_a_newer_version_stays_after_an_action(self):
        from installer import mods
        index = Path(self.tmp.name) / 'index-4.json'
        index.write_text(json.dumps({'format': 4, 'mods': [{'id': 'later', 'kind': 'shader-pack', 'name': 'Later', 'install': 3}]}))
        folder = self.folder('a')
        page = self.mods_page(folder, mods.status(folder, mods.fetch_index(str(index))))
        self.assertEqual(list(page.shown), ['later'])
        self.assertEqual([(e['id'], e['lacks']) for e in page.reload_now()], [('later', ['?'])])

    def test_enter_on_a_mod_goes_to_its_buttons(self):
        page = self.mods_page(self.folder('a'), [self.mod(n) for n in ('one', 'two', 'three', 'four')])
        row = page.shown['two']
        self.app.desk.move_to(row)
        self.settle()
        row.press(None)
        self.settle()
        self.assertEqual((page.picked, self.app.desk.at), ('two', page.buttons['toggle']))

    def test_the_mods_folder_is_read_again_when_the_tab_opens(self):
        from unittest import mock
        folder = self.folder('a')
        page = self.mods_page(folder)
        self.app.show('form')
        with mock.patch.object(self.gui.ModsPage, 'listed', lambda _self, _index: [self.mod('dropped')]):
            self.app.open_mods()
            self.settle(lambda: 'dropped' in page.shown, 5)
        self.assertIn('dropped', page.shown)
        self.assertIs(self.app.mods, page)

    def test_the_window_waits_while_the_mods_folder_is_read(self):
        import threading
        from unittest import mock
        reading, go = threading.Event(), threading.Event()

        def listed(_self, _index):
            reading.set()
            go.wait(10)
            return []
        page = self.mods_page(self.folder('a'))
        offline = mock.Mock(side_effect=self.gui.ModsPage.run.__globals__['mods'].ModError('mods.offline'))
        with mock.patch.object(self.gui.ModsPage, 'listed', listed), mock.patch('installer.mods.fetch_index', offline):
            page.load()
            self.assertTrue(reading.wait(5))
            self.settle()   # the offline line arrives before the list and must not end the job
            self.assertTrue(self.app.mods_busy())
            go.set()
            self.settle(lambda: not page.busy, 5)
        self.assertFalse(self.app.mods_busy())

    def test_start_says_what_is_missing(self):
        from installer import widgets
        self.assertEqual(self.app.form_error.text, '')
        self.app.start()
        self.settle()
        for w in self.app.frames['form'].winfo_children():   # a focus event reaches the areas around the row too
            self.app.desk.mark(w)
        self.assertIn(self.app.cat('ui.need_base'), self.app.form_error.text)
        self.assertEqual(self.app.form_rows['base'].state, 'Missing')
        self.assertIsInstance(self.app.form_rows['base'], widgets.FileRow)

    def test_rebuild_follows_the_folders_shader_choice(self):
        from unittest import mock
        folder = self.folder('a')
        self.app.remember = True
        with mock.patch.object(self.gui, 'has_shaders', lambda _dest: True), \
                mock.patch.object(self.gui.recent, 'from_folder', lambda _dest: {}), \
                mock.patch.object(self.gui.recent, 'recorded_shaders', lambda _dest: choice[0]):
            for choice in (['off'], ['now']):
                self.app.vars['dest'].set(str(folder))
                self.app.fill_from_folder()
                self.assertEqual(self.app.again_row.enabled, choice[0] != 'off')
        self.app.remember = False


def make_fixture():
    """build/inst-gui/e2e-install: links to install-test (see the module docstring), with the step keys of the state
    set to the ones this checkout computes, so the install counts as current for it."""
    if not (FIXTURE / statefile.NAME).is_file():
        shutil.rmtree(FIXTURE, ignore_errors=True)
        for folder, _dirs, files in os.walk(INSTALLED):
            target = FIXTURE / Path(folder).relative_to(INSTALLED)
            target.mkdir(parents=True, exist_ok=True)
            for name in files:
                src, dst = Path(folder) / name, target / name
                if name in COPIED and target == FIXTURE:
                    shutil.copy2(src, dst)
                else:
                    os.link(src, dst)
    layout = layouts.find(ROOT)
    state = statefile.load(FIXTURE)
    options = SimpleNamespace(base=None, update=None, keys=None, lang=None)
    ctx = Context(layout, FIXTURE, ROOT / 'build' / 'inst-gui' / 'e2e-temp', Reporter(out=io.StringIO()), options, state=state)
    ctx.steps = all_steps()
    ctx.plan()
    for step_id, record in state['steps'].items():
        record['key'] = ctx.keys[step_id]
    statefile.save(FIXTURE, state)
    return FIXTURE


@unittest.skipUnless((INSTALLED / statefile.NAME).is_file(), 'build/install-test is absent')
class EndToEndTest(unittest.TestCase):
    @staticmethod
    def run_cli(form, temp, tries=1):
        """Runs the CLI in --verify mode through Process, up to `tries` times while the RomFS hash reads wrong."""
        for attempt in range(tries):
            p = Process(form.command(sys.executable, root=ROOT, temp=temp, verify=True), cwd=ROOT)
            model, stray = Model(), []
            t0, code = time.monotonic(), None
            while code is None and time.monotonic() - t0 < 600:
                try:
                    line = p.lines.get(timeout=0.2)
                except queue.Empty:
                    line = ''
                if line:
                    event = parse_line(line)
                    if event:
                        model.apply(event)
                    elif line.strip():
                        stray.append(line)
                code = p.poll()
            p.kill()
            model.finish(code)
            if not any(w[0] == 'state.output_changed' for w in model.warnings):
                break
        return code, model, stray, time.monotonic() - t0

    def test_verify_run_skips_every_step(self):
        form = Form(dest=str(make_fixture()))
        self.assertTrue(form.update_mode())
        code, model, stray, elapsed = self.run_cli(form, ROOT / 'build' / 'inst-gui' / 'e2e-temp', tries=3)
        print(f'\nend-to-end: exit {code}, result {model.result}, {elapsed:.1f} s, states {model.states}')
        if any(w[0] == 'state.output_changed' for w in model.warnings):
            self.skipTest('the RomFS hash read wrong three times (page cache of the faulty RAM, see the module docstring)')
        self.assertEqual(code, 0, stray[-5:] or model.error)
        self.assertEqual(model.result, 'ok')
        self.assertIn(model.mode, ('resume', 'update'))
        self.assertEqual({s: model.states[s] for s in model.steps if s not in ('check', 'cleanup')},
                         {s: SKIPPED for s in model.steps if s not in ('check', 'cleanup')})
        self.assertIsNotNone(model.space)
        self.assertEqual(stray, [])

    def test_cancel_during_the_check(self):
        cmd = Form(dest=str(make_fixture())).command(sys.executable, root=ROOT, temp=ROOT / 'build' / 'inst-gui' / 'e2e-temp',
                                                     verify=True)
        p = Process(cmd, cwd=ROOT)
        model, t0, code, cancelled = Model(), time.monotonic(), None, False
        while code is None and time.monotonic() - t0 < 120:
            try:
                event = parse_line(p.lines.get(timeout=0.2))
            except queue.Empty:
                event = None
            if event:
                model.apply(event)
                if event.get('phase') == 'verify_romfs' and not cancelled:
                    cancelled = True
                    p.cancel()
            code = p.poll()
        p.kill()
        model.finish(code)
        self.assertTrue(cancelled)
        self.assertEqual((code, model.result), (3, 'cancelled'))
        self.assertIsNone(model.error)


if __name__ == '__main__':
    unittest.main(verbosity=2)
