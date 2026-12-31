"""installer/ bookkeeping with fake steps: fresh install, resume after a failure or cancel, transient steps, update
with a newer release, xcx.ini and the event stream. No game files, no tools; stdlib only.

Run: python tests/installer_test.py
"""
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path, PurePosixPath
from types import SimpleNamespace
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import events, ini, runner, state, steps, whole  # noqa: E402
from installer.events import Reporter  # noqa: E402
from installer.layout import Layout  # noqa: E402


class Fake(runner.Step):
    """A step whose output is <dir>/<id>.out holding its key; dir is the temp folder for a transient step."""

    def __init__(self, id, transient=False, always=False, previous=None):
        self.id, self.transient, self.always, self.previous = id, transient, always, previous

    def out(self, ctx):
        return (ctx.temp if self.transient else ctx.dest) / f'{self.id}.out'

    def key(self, ctx):
        upstream = ctx.keys[self.previous] if self.previous else ''
        return f'{self.id}:{ctx.options.inputs.get(self.id, "v1")}:{upstream}'

    def current(self, ctx, record):
        p = self.out(ctx)
        return p.is_file() and p.read_text() == ctx.keys[self.id]

    def verify(self, ctx, record):
        ctx.options.verified.append(self.id)
        return ctx.options.verify_ok.get(self.id, True)

    def run(self, ctx):
        o = ctx.options
        o.ran.append(self.id)
        if self.id in ctx.forced:
            o.forced.append(self.id)
        if self.id == 'check':
            ctx.verify_kept(self.id)
        failure = o.fail.pop(self.id, None)
        if failure == 'error':
            raise runner.InstallError('fake.failed', step=self.id)
        if failure == 'cancel':
            raise KeyboardInterrupt
        if self.id == 'cleanup':
            for p in ctx.temp.glob('*.out'):
                p.unlink()
            return {}
        p = self.out(ctx)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(ctx.keys[self.id])
        return {'note': self.id}


def fake_steps():
    return [Fake('check', always=True), Fake('extract'), Fake('lift', transient=True, previous='extract'),
            Fake('compile', previous='lift'), Fake('prepare', previous='compile'), Fake('cleanup', always=True)]


class Bed:
    """A dest and temp folder plus one run of the fake steps per call."""

    def __init__(self, base):
        self.dest, self.temp = base / 'dest', base / 'temp'
        self.temp.mkdir()

    def run(self, release='1.0', inputs=None, fail=None, verify_ok=None, verify=False, steps=fake_steps):
        layout = Layout(root=Path('.'), dev=True, release=release, python=Path('python'), tools=Path('tools'),
                        recomp=Path('recomp'), llvm=Path('llvm'),
                        deps=Path('deps'), runtime=Path('rt'), runtime_lib=Path('lib'), ninja=Path('ninja'),
                        xlate=Path('xlate'))
        options = SimpleNamespace(inputs=inputs or {}, fail=dict(fail or {}), verify_ok=verify_ok or {}, ran=[],
                                  verified=[], forced=[], lang='en-US')
        out = io.StringIO()
        ctx = runner.Context(layout, self.dest, self.temp, Reporter(out=out), options, state=state.load(self.dest),
                             verify=verify)
        mode = ctx.mode
        result = runner.run_steps(steps(), ctx)
        events = [json.loads(line) for line in out.getvalue().splitlines()]
        return SimpleNamespace(result=result, ran=options.ran, verified=options.verified, forced=options.forced,
                               events=events, mode=mode,
                               state=state.load(self.dest))

    @staticmethod
    def skipped(r):
        return {e['step']: e['reason'] for e in r.events if e['type'] == 'step' and e['state'] == 'skipped'}


ALL = ['check', 'extract', 'lift', 'compile', 'prepare', 'cleanup']


class RunnerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.bed = Bed(Path(self.tmp.name))

    def tearDown(self):
        self.tmp.cleanup()

    def test_fresh_install_runs_everything_and_records_it(self):
        r = self.bed.run()
        self.assertEqual((r.result, r.mode, r.ran), ('ok', 'install', ALL))
        self.assertEqual(set(r.state['steps']), {'extract', 'lift', 'compile', 'prepare'})
        self.assertEqual(r.state['steps']['compile']['note'], 'compile')
        self.assertEqual(r.state['release'], '1.0')
        started = [e['step'] for e in r.events if e['type'] == 'step' and e['state'] == 'started']
        done = [e['step'] for e in r.events if e['type'] == 'step' and e['state'] == 'done']
        self.assertEqual((started, done), (ALL, ALL))

    def test_rerun_skips_finished_steps_and_unneeded_transient(self):
        self.bed.run()
        r = self.bed.run()
        self.assertEqual((r.result, r.mode, r.ran), ('ok', 'resume', ['check', 'cleanup']))
        self.assertEqual(self.bed.skipped(r), {'extract': 'current', 'lift': 'not_needed', 'compile': 'current',
                                               'prepare': 'current'})
        self.assertEqual(r.verified, [])   # same release: no full checks

    def test_resume_after_failure(self):
        r = self.bed.run(fail={'compile': 'error'})
        self.assertEqual((r.result, r.ran), ('failed', ['check', 'extract', 'lift', 'compile']))
        error = [e for e in r.events if e['type'] == 'error'][0]
        self.assertEqual((error['id'], error['step'], error['params']), ('fake.failed', 'compile', {'step': 'compile'}))
        self.assertEqual(set(r.state['steps']), {'extract', 'lift'})
        r = self.bed.run()
        # lift's output is still in the temp folder (no cleanup ran), so only compile and later run.
        self.assertEqual((r.result, r.mode, r.ran), ('ok', 'resume', ['check', 'compile', 'prepare', 'cleanup']))

    def test_resume_after_cancel_with_transient_output_gone(self):
        r = self.bed.run(fail={'prepare': 'cancel'})
        self.assertEqual(r.result, 'cancelled')
        self.assertNotIn('prepare', r.state['steps'])
        for p in self.bed.temp.glob('*.out'):
            p.unlink()
        r = self.bed.run()
        self.assertEqual(r.ran, ['check', 'prepare', 'cleanup'])
        self.assertEqual(self.bed.skipped(r)['lift'], 'not_needed')

    def test_failed_check_writes_nothing(self):
        r = self.bed.run(fail={'check': 'error'})
        self.assertEqual(r.result, 'failed')
        self.assertFalse(self.bed.dest.exists())

    def test_removed_output_runs_again(self):
        self.bed.run()
        (self.bed.dest / 'compile.out').unlink()
        r = self.bed.run()
        self.assertEqual(r.ran, ['check', 'lift', 'compile', 'cleanup'])

    def test_update_with_new_lifter_keeps_extraction(self):
        self.bed.run(release='1.0')
        r = self.bed.run(release='1.1', inputs={'lift': 'v2'})
        self.assertEqual((r.result, r.mode), ('ok', 'update'))
        self.assertEqual(r.ran, ['check', 'lift', 'compile', 'prepare', 'cleanup'])
        self.assertEqual(r.verified, ['extract'])   # kept from another release: full check
        self.assertEqual(r.state['steps']['extract']['release'], '1.0')
        self.assertEqual(r.state['steps']['compile']['release'], '1.1')
        self.assertEqual(r.state['release'], '1.1')

    def test_update_that_changes_nothing_skips_the_rebuild(self):
        self.bed.run(release='1.0')
        r = self.bed.run(release='1.1')
        self.assertEqual(r.ran, ['check', 'cleanup'])
        self.assertEqual(r.verified, ['extract', 'compile', 'prepare'])

    def test_update_with_changed_kept_files_extracts_again(self):
        self.bed.run(release='1.0')
        r = self.bed.run(release='1.1', verify_ok={'extract': False})
        self.assertEqual(r.ran, ['check', 'extract', 'cleanup'])
        self.assertEqual(r.forced, ['extract'])   # the step knows not to trust what it left behind
        warnings = [e for e in r.events if e['type'] == 'warning']
        self.assertEqual([(w['id'], w['params']) for w in warnings], [('state.output_changed', {'step': 'extract'})])

    def test_verify_option_checks_same_release(self):
        self.bed.run()
        r = self.bed.run(verify=True)
        self.assertEqual(r.verified, ['extract', 'compile', 'prepare'])

    def test_state_errors(self):
        self.bed.dest.mkdir()
        (self.bed.dest / state.NAME).write_text('{not json')
        with self.assertRaises(state.StateError) as e:
            state.load(self.bed.dest)
        self.assertEqual(e.exception.id, 'state.unreadable')
        (self.bed.dest / state.NAME).write_text(json.dumps({'format': 99, 'steps': {}}))
        with self.assertRaises(state.StateError) as e:
            state.load(self.bed.dest)
        self.assertEqual(e.exception.id, 'state.newer_format')


class HostProbe(runner.Step):
    """Check's part that Ffx depends on: the game check, the host probe's devices, the re-plan once the GPU is known
    (installer/steps.py Check.run, Check.ffx_gpu_added) and the game check again on the final plan."""
    id, always = 'check', True

    def __init__(self, devices):
        self.devices = devices

    def run(self, ctx):
        from installer.steps import Check
        Check.game_closed(ctx)
        ctx.host = {'devices': [{'name': n, 'type': 2} for n in self.devices]}   # discrete
        Check.ffx_gpu_added(ctx)
        Check.game_closed(ctx)
        return {}


class FfxTest(unittest.TestCase):
    """The FidelityFX step (installer/steps.py Ffx) with fake downloads: pins of small fake files, urlopen serving
    them, and on Linux a fake installer.fsr4up whose build writes a library from a stand-in source folder under the
    layout's root. No network, no compiler."""

    def setUp(self):
        from unittest import mock
        from installer import steps
        self.steps, self.mock = steps, mock
        self.tmp = tempfile.TemporaryDirectory()
        base = Path(self.tmp.name)
        self.dest, self.temp = base / 'dest', base / 'temp'
        self.temp.mkdir()
        self.served = {}   # url -> bytes; a missing url fails like a dead link
        self.fetched = []
        self.built = []
        self.pin('loader.dll', b'loader')
        self.pin('upscaler.dll', b'upscaler')
        self.license = self.pinned('license.md', b'MIT')
        self.root = base / 'release'
        self.src = self.root / 'third_party' / 'fsr4up-vk'
        self.src.mkdir(parents=True)
        for n in ('LICENSE', 'THIRD_PARTY_NOTICES.md'):
            (self.src / n).write_text(n)
        fake = SimpleNamespace(FSR4UP_COMMIT='c0ffee', FSR4UP_DIR=PurePosixPath('third_party/fsr4up-vk'),
                               FSR4UP_TREE_SHA256='tree', FSR4UP_SO='libfsr4.so',
                               LICENSE_FILES=('LICENSE', 'THIRD_PARTY_NOTICES.md'), build=self.build)
        self.loader, self.upscaler = steps.FFX_LOADER, steps.FFX_UPSCALER
        pins = {self.loader: self.pinned('loader.dll', b'loader'),
                self.upscaler: self.pinned('upscaler.dll', b'upscaler')}
        for p in (mock.patch.object(steps, 'FFX_PINS', pins),
                  mock.patch.object(steps, 'FFX_LICENSE', ('AMD-license.md', *self.license)),
                  mock.patch.object(steps.urllib.request, 'urlopen', self.urlopen),
                  mock.patch.dict(sys.modules, {'installer.fsr4up': fake})):
            p.start()
            self.addCleanup(p.stop)
        self.addCleanup(self.tmp.cleanup)

    def pin(self, name, data):
        self.served[f'https://example.invalid/{name}'] = data

    def pinned(self, name, data):
        import hashlib
        url = f'https://example.invalid/{name}'
        self.served[url] = data
        return url, len(data), hashlib.sha256(data).hexdigest()

    def urlopen(self, url, timeout=None):
        self.fetched.append(url.rsplit('/', 1)[1])
        if url not in self.served:
            raise OSError('HTTP Error 404')
        return io.BytesIO(self.served[url])

    def build(self, dll, src, work, out_dir, *, cxx, sysroot, vk_include, python, log):
        self.built.append((dll.read_bytes(), src))
        if getattr(self, 'build_fails', False):
            raise OSError('clang++ failed')
        (work / 'src').mkdir(parents=True)
        for n in ('LICENSE', 'THIRD_PARTY_NOTICES.md'):
            (work / 'src' / n).write_text(n)
        out_dir.mkdir(parents=True)
        (out_dir / 'libfsr4.so').write_bytes(b'so:' + dll.read_bytes())
        return out_dir / 'libfsr4.so'

    def run_ffx(self, windows=True, devices=('AMD Radeon RX 9070 XT',), game_running=False, **opts):
        layout = Layout(root=self.root, dev=True, release='1.0', python=Path('python'), tools=Path('tools'),
                        recomp=Path('recomp'), llvm=Path('llvm'), deps=Path('deps'), runtime=Path('rt'),
                        runtime_lib=Path('lib'), ninja=Path('ninja'), xlate=Path('xlate'))
        options = SimpleNamespace(**{'fsr4': True, **opts})
        out = io.StringIO()
        ctx = runner.Context(layout, self.dest, self.temp, Reporter(out=out), options, state=state.load(self.dest))
        self.fetched.clear()
        with self.mock.patch.object(self.steps, 'ffx_windows', lambda: windows), \
                self.mock.patch.object(self.steps, 'game_running', lambda exe: game_running):
            result = runner.run_steps([HostProbe(devices), self.steps.Ffx()], ctx)
        events = [json.loads(line) for line in out.getvalue().splitlines()]
        rec = state.load(self.dest)['steps'].get('ffx', {})
        warnings = [e['id'] for e in events if e['type'] == 'warning']
        errors = [e['id'] for e in events if e['type'] == 'error']
        ran = any(e['type'] == 'step' and e['step'] == 'ffx' and e['state'] == 'started' for e in events)
        end = ([{'state': ''}] + [e for e in events if e['type'] == 'step' and e['step'] == 'ffx'])[-1]
        return SimpleNamespace(result=result, rec=rec, warnings=warnings, errors=errors, ran=ran,
                               end=(end['state'], end.get('reason')))

    def test_the_step_ends_as_what_happened(self):
        """Done only when the library is there: an unticked, unfit or failed one says so (the window shows it)."""
        self.assertEqual(self.run_ffx(fsr4=False).end, ('skipped', 'off'))
        self.assertEqual(self.run_ffx(fsr4=False).end, ('skipped', 'off'))   # current, and still off
        self.assertEqual(self.run_ffx(windows=False, devices=('NVIDIA GeForce RTX 4090',)).end,
                         ('skipped', 'no_amd'))
        self.assertEqual(self.run_ffx().end, ('done', None))
        self.assertEqual(self.run_ffx().end, ('skipped', 'current'))

    def test_no_amd_gpu_is_current_and_lets_a_run_go_on_while_the_game_runs(self):
        nvidia = ('NVIDIA GeForce RTX 4090',)
        r = self.run_ffx(windows=False, devices=nvidia)
        self.assertEqual(r.rec.get('skipped'), 'no_amd')
        r = self.run_ffx(windows=False, devices=nvidia, game_running=True)
        self.assertEqual((r.result, r.errors, r.ran), ('ok', [], False))
        r = self.run_ffx(windows=False, game_running=True)   # an AMD GPU now: there is something to do
        self.assertEqual((r.result, r.errors), ('failed', ['compile.exe_in_use']))

    def test_windows_downloads_both_dlls_and_the_license_once(self):
        r = self.run_ffx()
        self.assertEqual(r.result, 'ok')
        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader')
        self.assertEqual((self.dest / self.upscaler).read_bytes(), b'upscaler')
        self.assertEqual((self.dest / 'licenses' / 'AMD-license.md').read_bytes(), b'MIT')
        self.assertEqual(sorted(self.fetched), ['license.md', 'loader.dll', 'upscaler.dll'])
        self.assertEqual(r.rec['installed'], self.steps.FFX_VERSION)
        self.assertEqual(r.warnings, [])
        self.assertFalse((self.temp / 'ffx').exists())
        r = self.run_ffx()   # current: nothing again
        self.assertFalse(r.ran)
        self.assertEqual(self.fetched, [])
        (self.dest / self.upscaler).unlink()   # a library gone: fetched again
        r = self.run_ffx()
        self.assertTrue(r.ran)
        self.assertEqual(self.fetched, ['upscaler.dll'])   # the licence is there

    def test_an_update_with_everything_in_place_needs_no_network(self):
        self.run_ffx()
        st = state.load(self.dest)
        st['steps']['ffx']['key'] = self.old_windows_key()
        state.save(self.dest, st)
        self.served.clear()
        r = self.run_ffx()
        self.assertEqual((r.ran, r.warnings, self.fetched), (True, [], []))
        (self.dest / 'licenses' / 'AMD-license.md').write_bytes(b'changed')   # not the pinned one: fetched again
        self.served[self.license[0]] = b'MIT'
        (self.dest / self.loader).unlink()
        self.served['https://example.invalid/loader.dll'] = b'loader'
        self.run_ffx()
        self.assertEqual(sorted(self.fetched), ['license.md', 'loader.dll'])

    def old_windows_key(self):
        """The step's key in 0.2.0, which ran only with an AMD GPU."""
        s = self.steps
        return s.fingerprint('ffx-2', 'windows', 'amd', s.FFX_VERSION, *(sha for _, _, sha in s.FFX_PINS.values()),
                             s.FFX_LICENSE[3])

    def test_off_fetches_nothing(self):
        for windows in (True, False):
            r = self.run_ffx(windows=windows, fsr4=False)
            self.assertEqual((r.result, r.warnings, self.fetched), ('ok', [], []))

    def test_windows_runs_on_every_gpu(self):   # FSR 3.1, in the same DLLs, needs no AMD GPU
        for i, gpu in enumerate(('NVIDIA GeForce RTX 4090', 'Intel(R) Arc(TM) A770 Graphics')):
            self.dest = Path(self.tmp.name) / f'dest{i}'
            r = self.run_ffx(devices=(gpu,))
            self.assertEqual((r.rec['installed'], r.warnings), (self.steps.FFX_VERSION, []))
            self.assertTrue((self.dest / self.upscaler).is_file())
            self.assertFalse(self.run_ffx(devices=(gpu,), fsr4_any_gpu=True).ran)   # --fsr4-any-gpu adds nothing here

    def test_linux_without_an_amd_gpu_builds_nothing(self):
        r = self.run_ffx(windows=False, devices=('NVIDIA GeForce RTX 4090',))
        self.assertEqual((r.rec.get('skipped'), r.warnings, self.fetched, self.built), ('no_amd', [], [], []))
        r = self.run_ffx(windows=False)   # an AMD GPU added since: the skipped run is not current
        self.assertEqual(r.rec['installed'], self.steps.FFX_VERSION)

    def test_windows_fetches_where_the_amd_only_step_skipped(self):   # the setup before FSR 3.1 left this record
        nvidia = ('NVIDIA GeForce RTX 4090',)
        self.run_ffx(devices=nvidia, fsr4=False)
        st = state.load(self.dest)
        st['steps']['ffx'] = {'key': self.old_windows_key(), 'release': '0.2.0', 'skipped': 'no_amd', 'files': {}}
        state.save(self.dest, st)
        self.assertEqual(self.run_ffx(devices=nvidia).rec['installed'], self.steps.FFX_VERSION)

    def test_linux_source_without_licence_builds_nothing(self):
        (self.src / 'THIRD_PARTY_NOTICES.md').unlink()
        r = self.run_ffx(windows=False)
        self.assertEqual((r.warnings, self.built), (['warn.ffx_failed'], []))
        self.assertNotIn('upscaler.dll', self.fetched)   # nor is AMD's DLL downloaded

    def test_license_first(self):
        del self.served[self.license[0]]
        r = self.run_ffx(windows=False)
        self.assertEqual(r.warnings, ['warn.ffx_failed'])
        self.assertEqual((self.fetched, self.built), (['license.md'], []))

    def test_any_gpu_forces_it(self):
        r = self.run_ffx(windows=False, fsr4=False, fsr4_any_gpu=True, devices=('NVIDIA GeForce RTX 4090',))
        self.assertEqual(r.rec['installed'], self.steps.FFX_VERSION)
        self.assertTrue((self.dest / 'libfsr4.so').is_file())

    def test_an_amd_igpu_counts_only_without_a_discrete_gpu(self):
        def host(*devices):   # (name, VkPhysicalDeviceType): 1 integrated, 2 discrete, 4 CPU
            return {'devices': [{'name': n, 'type': t} for n, t in devices]}
        igpu, nvidia = ('AMD Radeon(TM) Graphics', 1), ('NVIDIA GeForce RTX 4090', 2)
        self.assertFalse(self.steps.amd_gpu(host(nvidia, igpu)))   # the game takes the NVIDIA card
        self.assertTrue(self.steps.amd_gpu(host(igpu)))   # an AMD laptop or handheld
        self.assertTrue(self.steps.amd_gpu(host(igpu, ('llvmpipe (LLVM 20.1.8, 256 bits)', 4))))
        self.assertTrue(self.steps.amd_gpu(host(('AMD Radeon RX 9070 XT', 2), igpu)))
        self.assertTrue(self.steps.amd_gpu(host(nvidia, ('AMD Radeon RX 7900 XTX (RADV NAVI31)', 2))))

    def test_an_amd_igpu_beside_nvidia_fetches_nothing_and_is_not_planned_again(self):
        devices = [{'name': 'NVIDIA GeForce RTX 4090', 'type': 2}, {'name': 'AMD Radeon(TM) Graphics', 'type': 1}]
        with self.mock.patch.object(HostProbe, 'run', lambda probe, ctx: (
                setattr(ctx, 'host', {'devices': devices}), self.steps.Check.ffx_gpu_added(ctx), {})[-1]):
            r = self.run_ffx(windows=False)
            self.assertEqual((r.rec.get('skipped'), self.fetched, self.built), ('no_amd', [], []))
            self.assertFalse(self.run_ffx(windows=False).ran)

    def test_radv_names_count_as_amd(self):
        self.assertTrue(self.steps.amd_gpu({'devices': [{'name': 'AMD Radeon RX 7900 XTX (RADV NAVI31)'}]}))
        self.assertFalse(self.steps.amd_gpu({'devices': [{'name': 'Intel(R) Arc(tm) A770 Graphics'}]}))
        self.assertFalse(self.steps.amd_gpu(None))

    def test_wrong_hash_warns_keeps_nothing_and_retries(self):
        good = self.served['https://example.invalid/upscaler.dll']
        self.served['https://example.invalid/upscaler.dll'] = b'tampered'
        r = self.run_ffx()
        self.assertEqual(r.result, 'ok')   # the game runs without it
        self.assertEqual(r.warnings, ['warn.ffx_failed'])
        self.assertTrue(r.rec['failed'])
        self.assertFalse((self.dest / self.loader).exists())   # nothing half installed
        self.assertFalse((self.temp / 'ffx').exists())
        self.served['https://example.invalid/upscaler.dll'] = good
        r = self.run_ffx()   # a failed run is not current: tried again
        self.assertTrue(r.ran)
        self.assertEqual(r.rec['installed'], self.steps.FFX_VERSION)

    def test_dead_link_warns(self):
        del self.served['https://example.invalid/loader.dll']
        r = self.run_ffx()
        self.assertEqual(r.warnings, ['warn.ffx_failed'])

    def test_a_library_the_player_put_there_is_kept(self):
        self.dest.mkdir()
        (self.dest / self.loader).write_bytes(b'the player\'s')
        r = self.run_ffx()
        self.assertEqual(r.warnings, ['warn.ffx_kept'])
        self.assertEqual((self.dest / self.loader).read_bytes(), b'the player\'s')
        self.assertEqual(sorted(self.fetched), ['license.md', 'upscaler.dll'])   # the other DLL still comes
        r = self.run_ffx()   # both there: no second warning, no download
        self.assertEqual((r.ran, r.warnings, self.fetched), (False, [], []))
        (self.dest / self.loader).unlink()   # deleted: ours comes
        r = self.run_ffx()
        self.assertEqual((r.warnings, r.rec['installed']), ([], self.steps.FFX_VERSION))
        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader')

    def test_new_pins_replace_what_the_last_run_installed(self):
        self.run_ffx()
        self.pin('upscaler.dll', b'upscaler 2')
        new = self.pinned('upscaler.dll', b'upscaler 2')
        with self.mock.patch.dict(self.steps.FFX_PINS, {self.upscaler: new}):
            r = self.run_ffx()
        self.assertEqual(r.warnings, [])
        self.assertEqual((self.dest / self.upscaler).read_bytes(), b'upscaler 2')

    def test_our_library_stays_ours_after_a_run_that_installs_nothing(self):
        nvidia = ('NVIDIA GeForce RTX 4090',)
        dead = ('https://example.invalid/upscaler.dll', 1, '0' * 64)
        for windows in (True, False):
            # a failed download, the box unticked, and (Linux) no AMD GPU, each between two pins
            for i, between in enumerate(({'broken': True}, {'fsr4': False}, {'devices': nvidia})[:2 if windows else 3]):
                with self.subTest(windows=windows, between=between):
                    self.dest = Path(self.tmp.name) / f'dest-{windows}-{i}'
                    old, new = (self.pinned('upscaler.dll', b) for b in (b'old', b'new'))
                    name = self.upscaler if windows else 'libfsr4.so'
                    broken = between.pop('broken', False)
                    self.served[old[0]] = b'old'
                    with self.mock.patch.dict(self.steps.FFX_PINS, {self.upscaler: old}):
                        self.assertEqual(self.run_ffx(windows=windows).warnings, [])
                    with self.mock.patch.dict(self.steps.FFX_PINS, {self.upscaler: dead if broken else new}):
                        r = self.run_ffx(windows=windows, **between)
                    self.assertEqual((r.ran, r.warnings), (True, ['warn.ffx_failed'] if broken else []))
                    self.served[new[0]] = b'new'
                    with self.mock.patch.dict(self.steps.FFX_PINS, {self.upscaler: new}):
                        self.assertEqual(self.run_ffx(windows=windows).warnings, [])
                    self.assertIn(b'new', (self.dest / name).read_bytes())

    def test_libraries_deleted_after_an_untick_or_a_skip_let_a_run_go_on(self):
        for windows in (True, False):
            for i, between in enumerate(({'fsr4': False}, {'devices': ('NVIDIA GeForce RTX 4090',)})[:1 if windows else 2]):
                with self.subTest(windows=windows, between=between):
                    self.dest = Path(self.tmp.name) / f'removed-{windows}-{i}'
                    self.run_ffx(windows=windows)
                    # new pins, so that the step runs again and writes an unticked or no-AMD record
                    with self.mock.patch.dict(self.steps.FFX_PINS, {self.upscaler: self.pinned('upscaler-2.dll', b'2')}):
                        r = self.run_ffx(windows=windows, **between)
                        self.assertEqual(r.rec.get('skipped'), 'no_amd' if 'devices' in between else None)
                        self.assertTrue(r.rec['files'])   # their hashes kept for later
                        for n in r.rec['files']:
                            (self.dest / n).unlink()
                        r = self.run_ffx(windows=windows, game_running=True, **between)
                    self.assertEqual((r.result, r.errors, r.ran), ('ok', [], False))

    def test_an_installed_library_deleted_is_not_current(self):
        for windows in (True, False):
            with self.subTest(windows=windows):
                self.dest = Path(self.tmp.name) / f'installed-{windows}'
                self.run_ffx(windows=windows)
                # the system this subtest simulates, not the host's: a Windows runner would name the DLLs
                with self.mock.patch.object(self.steps, 'ffx_windows', lambda: windows):
                    name = self.steps.Ffx().files()[0]
                (self.dest / name).unlink()
                r = self.run_ffx(windows=windows, game_running=True)
                self.assertEqual((r.result, r.errors), ('failed', ['compile.exe_in_use']))

    def test_untick_and_tick_again_with_the_same_pins(self):   # the Linux library has no pin to know it by
        self.run_ffx(windows=False)
        self.assertTrue(self.run_ffx(windows=False, fsr4=False).ran)
        self.assertFalse(self.run_ffx(windows=False, fsr4=False).ran)   # unticked is current
        self.assertEqual(self.run_ffx(windows=False, fsr4=False).end, ('skipped', 'off'))
        r = self.run_ffx(windows=False)
        self.assertEqual((r.warnings, r.rec['installed']), ([], self.steps.FFX_VERSION))
        self.assertFalse(self.run_ffx(windows=False).ran)

    def test_the_players_file_is_kept_after_a_run_that_installs_nothing(self):
        self.run_ffx(windows=False)
        target = self.dest / 'libfsr4.so'
        for between in ({'fsr4': False}, {'devices': ('NVIDIA GeForce RTX 4090',)}):
            with self.subTest(between=between):
                target.unlink(missing_ok=True)
                self.assertEqual(self.run_ffx(windows=False).warnings, [])   # ours, with its hash recorded
                self.run_ffx(windows=False, fsr4=False)
                self.run_ffx(windows=False, **between)
                target.write_bytes(b'mine')
                self.assertEqual(self.run_ffx(windows=False).warnings, ['warn.ffx_kept'])
                self.assertEqual(target.read_bytes(), b'mine')

    def test_our_dll_comes_and_comes_back_beside_the_players(self):
        self.dest.mkdir()
        (self.dest / self.upscaler).write_bytes(b'mine')
        r = self.run_ffx()
        self.assertEqual(r.warnings, ['warn.ffx_kept'])
        self.assertEqual((r.rec['kept'], list(r.rec['files'])), ([self.upscaler], [self.loader]))
        self.assertFalse(self.run_ffx().ran)
        (self.dest / self.loader).unlink()
        r = self.run_ffx()
        self.assertEqual(self.fetched, ['loader.dll'])
        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader')
        self.assertEqual((self.dest / self.upscaler).read_bytes(), b'mine')

    def test_a_failure_between_the_two_dlls_leaves_a_true_record(self):
        def pins(v):
            return {self.loader: self.pinned('loader.dll', b'loader' + v),
                    self.upscaler: self.pinned('upscaler.dll', b'upscaler' + v)}

        def held(src, dst):   # the game holds the upscaler
            if dst.name == self.upscaler:
                raise PermissionError('in use')
            replace_file(src, dst)
        self.run_ffx()
        replace_file = self.steps.replace_file
        with self.mock.patch.dict(self.steps.FFX_PINS, pins(b' 2')), \
                self.mock.patch.object(self.steps, 'replace_file', held):
            self.assertEqual(self.run_ffx().warnings, ['warn.ffx_failed'])
        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader 2')
        with self.mock.patch.dict(self.steps.FFX_PINS, pins(b' 3')):
            self.assertEqual(self.run_ffx().warnings, [])
        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader 3')
        self.assertEqual((self.dest / self.upscaler).read_bytes(), b'upscaler 3')

    def test_every_record_of_the_first_version(self):
        # What the step wrote before its key said ffx-2, under that old key and, for current() itself, under today's
        import hashlib
        files = {n: hashlib.sha256(b'old ' + n.encode()).hexdigest() for n in (self.loader, self.upscaler)}
        records = ({}, {'skipped': 'no_amd'}, {'kept': True}, {'failed': True}, {'installed': '2.4.0', 'files': files})
        for i, old in enumerate(records):
            for same_key in (False, True):
                for mine in (False, True):
                    with self.subTest(old=old, same_key=same_key, mine=mine):
                        self.dest = Path(self.tmp.name) / f'old-{i}-{same_key}-{mine}'
                        self.run_ffx()
                        st = state.load(self.dest)
                        key = st['steps']['ffx']['key'] if same_key else 'ffx-1'
                        st['steps']['ffx'] = {'key': key, 'release': '1.0', **old}
                        state.save(self.dest, st)
                        if 'files' in old:   # what that run installed, from older pins
                            for n in files:
                                (self.dest / n).write_bytes(b'old ' + n.encode())
                        if mine:
                            (self.dest / self.upscaler).write_bytes(b'mine')
                        r = self.run_ffx()
                        self.assertEqual(r.result, 'ok')
                        if same_key and not old.keys() & {'kept', 'skipped', 'failed'}:
                            continue   # current as it stands: nothing to run
                        self.assertEqual(r.warnings, ['warn.ffx_kept'] if mine else [])
                        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader')
                        self.assertEqual((self.dest / self.upscaler).read_bytes(), b'mine' if mine else b'upscaler')
                        self.assertFalse(self.run_ffx().ran)

    def test_an_unreadable_library_stops_nothing_and_stays_ours(self):
        self.run_ffx(windows=False)
        target, sha256 = self.dest / 'libfsr4.so', self.steps.file_sha256

        def unreadable(path, *a):
            if path == target:
                raise PermissionError('denied')
            return sha256(path, *a)
        for opts, warnings in (({'fsr4': False}, []), ({}, ['warn.ffx_failed'])):   # unticked: not read at all
            with self.mock.patch.object(self.steps, 'file_sha256', unreadable):
                r = self.run_ffx(windows=False, **opts)
            self.assertEqual((r.result, r.warnings), ('ok', warnings))
        self.pin('upscaler.dll', b'new')
        with self.mock.patch.dict(self.steps.FFX_PINS, {self.upscaler: self.pinned('upscaler.dll', b'new')}):
            self.assertEqual(self.run_ffx(windows=False).warnings, [])
        self.assertEqual(target.read_bytes(), b'so:new')

    def test_linux_keeps_the_players_library_and_builds_nothing(self):
        self.dest.mkdir()
        (self.dest / 'libfsr4.so').write_bytes(b'mine')
        r = self.run_ffx(windows=False)
        self.assertEqual((r.warnings, self.fetched, self.built), (['warn.ffx_kept'], [], []))
        self.assertFalse(self.run_ffx(windows=False).ran)

    def test_our_other_dll_stays_ours_while_the_players_is_kept(self):
        self.run_ffx()
        (self.dest / self.upscaler).write_bytes(b'mine')
        new = {self.loader: self.pinned('loader.dll', b'loader 2')}
        with self.mock.patch.dict(self.steps.FFX_PINS, new):
            self.assertEqual(self.run_ffx().warnings, ['warn.ffx_kept'])
            (self.dest / self.upscaler).unlink()
            self.assertEqual(self.run_ffx().warnings, [])
        self.assertEqual((self.dest / self.loader).read_bytes(), b'loader 2')

    def test_linux_builds_fsr4up_from_the_dll_and_the_source(self):
        r = self.run_ffx(windows=False)
        self.assertEqual(r.result, 'ok')
        self.assertEqual(self.built, [(b'upscaler', self.src)])   # the source in the release, nothing downloaded
        self.assertEqual(sorted(self.fetched), ['license.md', 'upscaler.dll'])
        self.assertEqual((self.dest / 'libfsr4.so').read_bytes(), b'so:upscaler')
        self.assertFalse((self.dest / self.loader).exists())
        lic = sorted(p.name for p in (self.dest / 'licenses').iterdir())
        self.assertEqual(lic, ['AMD-license.md', 'fsr4up-vk-LICENSE', 'fsr4up-vk-THIRD_PARTY_NOTICES.md'])
        self.assertEqual(list(r.rec['files']), ['libfsr4.so'])
        self.assertFalse(self.run_ffx(windows=False).ran)

    def test_linux_build_failure_warns_and_retries(self):
        self.build_fails = True
        r = self.run_ffx(windows=False)
        self.assertEqual((r.result, r.warnings), ('ok', ['warn.ffx_failed']))
        self.assertFalse((self.dest / 'libfsr4.so').exists())
        self.build_fails = False
        r = self.run_ffx(windows=False)
        self.assertTrue((self.dest / 'libfsr4.so').is_file())

    def test_a_temp_folder_that_will_not_go_leaves_a_good_install(self):
        rmtree = shutil.rmtree

        def held(path, ignore_errors=False, **kw):   # the .part is still open in a virus scanner
            if path == self.temp / 'ffx' and not ignore_errors:
                raise PermissionError('in use')
            if path != self.temp / 'ffx':
                rmtree(path, ignore_errors=ignore_errors, **kw)
        with self.mock.patch.object(self.steps.shutil, 'rmtree', held):
            for windows in (True, False):
                with self.subTest(windows=windows):
                    self.dest = Path(self.tmp.name) / f'held-{windows}'
                    r = self.run_ffx(windows=windows)
                    self.assertEqual((r.result, r.errors, r.warnings), ('ok', [], []))
                    self.assertEqual(r.rec['installed'], self.steps.FFX_VERSION)

    def test_download_leaves_no_part_file(self):
        part = self.temp / 'x.part'
        with self.assertRaises(OSError):
            self.steps.download(Reporter(out=io.StringIO()), 'ffx', 'https://example.invalid/loader.dll', 6,
                                '0' * 64, part)
        self.assertFalse(part.exists())


class Fsr3Test(unittest.TestCase):
    """The step that copies the Linux release's FSR 3.1 library (installer/steps.py Fsr3), with small fake files."""

    def setUp(self):
        from installer import steps
        self.steps = steps
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name)
        self.dest, self.temp = base / 'dest', base / 'temp'
        self.temp.mkdir()
        self.lib, self.lic = base / 'bin' / 'libffx_fsr3_vk.so', base / 'licenses' / 'AMD-license.md'
        for p, data in ((self.lib, b'fsr3'), (self.lic, b'MIT')):
            p.parent.mkdir()
            p.write_bytes(data)
        self.target = self.dest / self.lib.name

    def run_fsr3(self, release=True):
        paths = {'fsr3_lib': self.lib, 'ffx_license': self.lic} if release else {}
        layout = Layout(root=Path('.'), dev=True, release='1.0', python=Path('python'), tools=Path('tools'),
                        recomp=Path('recomp'), llvm=Path('llvm'), deps=Path('deps'), runtime=Path('rt'),
                        runtime_lib=Path('lib'), ninja=Path('ninja'), xlate=Path('xlate'),
                        **paths)
        out = io.StringIO()
        ctx = runner.Context(layout, self.dest, self.temp, Reporter(out=out), SimpleNamespace(),
                             state=state.load(self.dest))
        self.assertEqual(runner.run_steps([self.steps.Fsr3()], ctx), 'ok')
        events = [json.loads(line) for line in out.getvalue().splitlines()]
        return SimpleNamespace(warnings=[e['id'] for e in events if e['type'] == 'warning'],
                               ran=any(e['type'] == 'step' and e['state'] == 'started' for e in events))

    def test_copies_the_library_and_the_licence_once(self):   # no option and no GPU: every player gets it
        self.assertEqual(self.run_fsr3().warnings, [])
        self.assertEqual(self.target.read_bytes(), b'fsr3')
        self.assertEqual((self.dest / 'licenses' / 'AMD-license.md').read_bytes(), b'MIT')
        self.assertFalse(self.run_fsr3().ran)
        self.target.unlink()   # deleted: it comes back
        self.run_fsr3()
        self.assertTrue(self.target.is_file())

    def test_a_new_release_replaces_the_old_library(self):
        self.run_fsr3()
        self.lib.write_bytes(b'fsr3 rebuilt')
        self.assertEqual(self.run_fsr3().warnings, [])
        self.assertEqual(self.target.read_bytes(), b'fsr3 rebuilt')

    def test_the_players_library_is_kept_until_deleted(self):
        self.dest.mkdir()
        self.target.write_bytes(b'mine')
        self.assertEqual(self.run_fsr3().warnings, ['warn.ffx_kept'])
        self.assertEqual(self.target.read_bytes(), b'mine')
        self.target.unlink()
        self.assertEqual(self.run_fsr3().warnings, [])
        self.assertEqual(self.target.read_bytes(), b'fsr3')

    def test_a_failed_copy_warns_and_retries_as_our_own_library(self):
        from unittest import mock
        self.run_fsr3()
        self.lib.write_bytes(b'fsr3 rebuilt')
        with mock.patch.object(self.steps, 'replace_file', side_effect=OSError('disk full')):
            self.assertEqual(self.run_fsr3().warnings, ['warn.fsr3_failed'])
        self.assertEqual(self.target.read_bytes(), b'fsr3')
        self.assertEqual(self.run_fsr3().warnings, [])   # the old copy is still known as ours, not the player's
        self.assertEqual(self.target.read_bytes(), b'fsr3 rebuilt')

    def test_a_layout_without_it_copies_nothing(self):   # Windows, a dev checkout
        self.run_fsr3(release=False)
        self.assertFalse(self.target.exists())
        self.assertFalse(self.run_fsr3(release=False).ran)

    def test_an_unreadable_library_warns_and_stays_ours(self):
        from unittest import mock
        self.run_fsr3()
        self.lib.write_bytes(b'fsr3 rebuilt')
        sha256 = self.steps.file_sha256

        def unreadable(path, *a):
            if path == self.target:
                raise PermissionError('denied')
            return sha256(path, *a)
        with mock.patch.object(self.steps, 'file_sha256', unreadable):
            self.assertEqual(self.run_fsr3().warnings, ['warn.fsr3_failed'])
        self.assertEqual(self.run_fsr3().warnings, [])
        self.assertEqual(self.target.read_bytes(), b'fsr3 rebuilt')


class FfxTextTest(unittest.TestCase):
    def test_the_step_names_what_it_gets(self):   # Windows: both; Linux: FSR 4, since FSR 3 comes with the release
        from unittest import mock
        from installer import events, guilogic
        for windows in (True, False):
            with mock.patch.object(events, 'ffx_windows', lambda: windows):
                for texts in (events.load_catalog(), guilogic.load_texts('en')):
                    for i in ('step.ffx', 'warn.ffx_failed'):
                        self.assertIn('AMD FSR 4', texts[i])
                        self.assertEqual('FSR 3' in texts[i], windows, texts[i])


class Fsr3LayoutTest(unittest.TestCase):
    def test_linux_release_names_the_fsr3_library_and_its_licence(self):
        from unittest import mock
        from installer import layout, steps
        with mock.patch.object(layout, 'WIN', False):
            lay = layout.release_layout(Path('rel'))
        self.assertEqual(lay.fsr3_lib, Path('rel/bin/libffx_fsr3_vk.so'))
        self.assertEqual(lay.ffx_license.name, steps.FFX_LICENSE[0])   # one name in licenses/, whichever step wrote it
        self.assertIn(str(lay.fsr3_lib), lay.missing())


class LayoutTest(unittest.TestCase):
    def test_linux_dev_layout_builds(self):
        # Built on every system, so a field Layout drops is caught on Windows too; it only reads VERSION and git.
        from installer import layout
        lay = layout.dev_layout_posix(ROOT)
        self.assertTrue(lay.dev)
        self.assertEqual(lay.ini_example, ROOT / 'xcx.ini.example')


class IniTest(unittest.TestCase):
    EXAMPLE = '[display]\n# vk_present = mailbox\n\n[language]\n# locale = en-US\n# lang = en-US\n# x = 1\n'

    def test_example_line_is_activated(self):
        out = ini.set_language(self.EXAMPLE, 'ru')
        self.assertIn('\nlang = ru\n', out)
        self.assertNotIn('# lang', out)
        self.assertIn('# locale = en-US', out)

    def test_active_line_is_rewritten_and_the_rest_kept(self):
        text = '[display]\nvk_present = fifo\n[language]\n  LANG =  ja  \nfps60 = 0\n'
        out = ini.set_language(text, 'de')
        self.assertEqual(out, '[display]\nvk_present = fifo\n[language]\n  lang =  de\nfps60 = 0\n')
        self.assertEqual(ini.get_language(out), 'de')

    def test_missing_section_is_added(self):
        self.assertEqual(ini.set_language('fps60 = 0\n', 'fr'), 'fps60 = 0\n\n[game]\nlang = fr\n')
        self.assertEqual(ini.set_language('[game]\ncheats = 1\n', 'fr'), '[game]\nlang = fr\ncheats = 1\n')
        # an older layout's [language] without a lang line: [game], where the game's own save puts it too (cfg.c)
        self.assertEqual(ini.set_language('[language]\nlocale = de-DE\n', 'fr'),
                         '[language]\nlocale = de-DE\n\n[game]\nlang = fr\n')

    def test_example_has_lang_under_game(self):
        text = (Path(__file__).resolve().parent.parent / 'xcx.ini.example').read_text(encoding='utf-8')
        out = ini.set_language(text, 'de')
        game = out.replace('\r\n', '\n').split('[game]\n', 1)[1].split('\n[', 1)[0]
        self.assertIn('\nlang = de\n', '\n' + game)

    def test_write_keeps_user_lines(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            example = d / 'xcx.ini.example'
            example.write_text(self.EXAMPLE)
            path = ini.write(d / '', 'en-GB', example)
            self.assertEqual(ini.get_language(path.read_text()), 'en-GB')
            path.write_text(path.read_text().replace('# vk_present = mailbox', 'vk_present = fifo'))
            ini.write(d, 'ja', example)
            text = path.read_text()
            self.assertIn('vk_present = fifo', text)
            self.assertEqual(ini.get_language(text), 'ja')

    # What the game's F1 menu and Setup wrote, then RecompLauncher's older sections at the end (#824)
    TWICE = ('# mine\n[display]\n# fps_limit = 60\nfps_limit = 120\nupscaler = fsr\n\n[graphics]\nupscaler = dlss\n'
             'bloom = 0\n\n[game]\nlang = en-US\n\n[frame rate]\nfps_limit = 30\n\n[language]\nlang = fr\n')

    def written(self, data, lang):
        """The bytes of an xcx.ini holding data after ini.write."""
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / 'xcx.ini'
            path.write_bytes(data)
            ini.write(d, lang)
            self.assertEqual([p.name for p in Path(d).iterdir()], ['xcx.ini'])
            return path.read_bytes()

    def test_write_leaves_one_line_of_each_repeated_key(self):
        # the value of the last line, where the key's own section has it; everything else as it was
        once = ('# mine\n[display]\n# fps_limit = 60\nfps_limit = 30\n\n[graphics]\nupscaler = dlss\n'
                'bloom = 0\n\n[game]\nlang = fr\n\n[frame rate]\n\n[language]\n')
        for bom in (b'', b'\xef\xbb\xbf'):
            for eol in ('\n', '\r\n'):
                with self.subTest(bom=bom, eol=eol):
                    data, want = (bom + t.replace('\n', eol).encode() for t in (self.TWICE, once))
                    self.assertEqual(self.written(data, 'fr'), want)
        self.assertEqual(self.written(self.TWICE.encode(), 'de'), once.replace('lang = fr', 'lang = de').encode())

    def test_repeated_keys_are_the_ones_the_game_takes_as_the_same(self):
        for text, want in (
                ('[game]\n XCX_Lang\t= "de"\nLANG=fr\n', '[game]\nlang=fr\n'),   # case, prefix, blanks
                ('[game]\nlang = en-US\n[x]\nxcx_lang = "fr"  \n', '[game]\nlang = "fr"\n[x]\n'),   # quotes
                ('lang = de\n[x]\nlang = fr', '[x]\nlang = fr'),   # outside a section, no line end, no [game] line
                ('[ GAME ] x\nlang = de\n[x]\nlang = fr\n', '[ GAME ] x\nlang = fr\n[x]\n'),
                ('[x]\nlang = de\n[game]\nlang =\n', '[x]\n[game]\nlang =de\n'),   # an empty value changes nothing
                ('[game]\nlang = de\nlang = ""\n', '[game]\nlang = de\n'),
                ('fps_limit = 60\nfps_limit = 40 ; mine\n', 'fps_limit = 40 ; mine\n')):   # no comments behind a value
            self.assertEqual(ini.merge_repeated(text), want)
        for text in ('lang = de\n#lang = fr\n; lang = it\n', 'lang = de\nmenu_lang = fr\nvoice_lang = en\n',
                     'fps_limit = 60\nfps60 = 0\nfps_unlock = 0\n', 'lang = de\nlang fr\n', 'lang = de\n[lang = fr\n',
                     'up\u017fcaler = fsr\nupscaler = dlss\n', 'lang = de\n\xa0lang = fr\n', 'bloom = 0\nbloom = 1\n',
                     'lang = de\n# a\rlang = fr\n', 'lang = de\n# a\u2028lang = fr\n', 'lang = de\n\0\nlang = fr\n'):
            self.assertEqual(ini.merge_repeated(text), text)
            self.assertIn(ini.get_language(text), ('de', None))

    def test_write_leaves_a_file_without_repeated_keys_alone(self):
        for text in ('[game]\r\nlang = de\r\n# x', '\ufeff[language]\nLANG = "de"  \n\n[display]\nfps_limit = 30',
                     '[game]\nlang = de\nbloom = 0\nbloom = 1\n'):
            with mock.patch('installer.ini.os.replace', side_effect=AssertionError('written')):
                self.assertEqual(self.written(text.encode(), 'de'), text.encode())

    def test_a_file_that_cannot_be_written_only_fails_for_another_language(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / 'xcx.ini'
            path.write_text(self.TWICE, encoding='utf-8')
            with mock.patch('installer.ini.os.replace', side_effect=PermissionError('read-only')):
                ini.write(d, 'fr')   # the game plays French from this file already
                self.assertEqual([p.name for p in Path(d).iterdir()], ['xcx.ini'])
                self.assertRaises(PermissionError, ini.write, d, 'de')
            self.assertEqual(path.read_text(encoding='utf-8'), self.TWICE)

    def test_merged_keys_are_the_ones_the_launcher_sets_without_a_section(self):
        settings = json.loads((ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))['settings']
        keys = {k for s in settings for c in s.get('choices', ()) for k in c.get('set', ()) if '/' not in k}
        self.assertEqual(keys, set(ini.SECTIONS))
        rows = ''.join(p.read_text(encoding='utf-8') for p in (ROOT / 'runtime' / 'cfg_rows').glob('*.inc'))
        for key, section in ini.SECTIONS.items():
            self.assertIn(f'CFG_ROW("{key.upper()}", "{section}",', rows)


class EventsTest(unittest.TestCase):
    def test_lines_are_json_and_the_log_is_english(self):
        with tempfile.TemporaryDirectory() as d:
            out = io.StringIO()
            rep = Reporter(out=out, log_path=Path(d) / 'x.log')
            rep.step('check', 'started')
            rep.progress('extract', 'copy', 0, 10, 'bytes')
            rep.progress('extract', 'copy', 5, 10, 'bytes')    # throttled
            rep.progress('extract', 'copy', 10, 10, 'bytes')   # last one always goes out
            rep.error('check.disk_space', {'path': 'D:\\x', 'need_gb': 40, 'free_gb': 3}, step='check')
            rep.close()
            events = [json.loads(line) for line in out.getvalue().splitlines()]
            self.assertEqual([e['type'] for e in events], ['step', 'progress', 'progress', 'error'])
            self.assertEqual([e.get('done') for e in events[1:3]], [0, 10])
            self.assertTrue(all('t' in e for e in events))
            log = (Path(d) / 'x.log').read_text(encoding='utf-8')
            self.assertIn('40 GB needed, 3 GB free', log)
            self.assertIn('[check.disk_space]', log)

    def test_progress_lines_are_for_a_launcher_and_not_json(self):
        out = io.StringIO()
        rep = Reporter(out=out, lines=True)
        rep.emit('start', release='1', mode='install', dev=False, dest='x', log='y', steps=['check', 'extract'])
        rep.step('check', 'done', seconds=1)
        rep.progress('extract', 'copy', 5, 10, 'bytes', force=True)
        lines = out.getvalue().splitlines()
        self.assertEqual([line.split()[0] for line in lines], ['progress'] * 3)
        self.assertEqual([line.split()[1] for line in lines], ['0', '0.500', '0.750'])

    def test_progress_lines_name_a_failure_in_words(self):
        out = io.StringIO()
        rep = Reporter(out=out, lines=True)
        rep.error('check.lang_missing', {})
        self.assertTrue(out.getvalue().startswith('error: '))
        self.assertNotIn('wrong-input', out.getvalue())   # another file would not help

    def test_a_wrong_game_is_named_for_the_launcher_alone(self):
        """RecompLauncher's `wrong-input <input id> <reason>`: one line, the reason last. The updater's progress file
        (also) goes to the game, which shows its last lines."""
        inputs = json.loads((ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))['inputs']
        self.assertEqual([i['id'] for i in inputs if i['role'] == 'game'], [events.GAME_INPUT])
        catalog = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        self.assertLessEqual(events.WRONG_GAME, set(catalog))
        params = {'input': 'game', 'path': str(Path('my games') / 'x.nup'), 'detail': 'two\nlines'}
        for lines in (True, False):
            out, also = io.StringIO(), io.StringIO()
            Reporter(out=out, lines=lines, also=also).error('check.input_damaged', params, step='check')
            said = [line for line in out.getvalue().splitlines() if line.startswith('wrong-input')]
            self.assertEqual(len(said), int(lines))
            self.assertNotIn('wrong-input', also.getvalue())
            if lines:
                # the launcher shows the path itself, so the reason has the name alone
                self.assertTrue(said[0].startswith('wrong-input base The game file is damaged or incomplete: x.nup '
                                                   '(two lines). '), said)

    def test_catalog_has_every_id_the_code_uses(self):
        catalog = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        used = set()
        for path in (ROOT / 'installer').glob('*.py'):
            source = path.read_text(encoding='utf-8')
            used |= set(re.findall(r"InstallError\('([a-z_.]+)'", source))
            used |= set(re.findall(r"warning\('([a-z_.]+)'", source))
            used |= {f'phase.{s}.{p}' for s, p in re.findall(r"progress\('(\w+)', '(\w+)'[,)]", source)}
        self.assertEqual(sorted(i for i in used if i not in catalog), [])


class IdleTest(unittest.TestCase):
    """Why a step ends as skipped (Step.idle)."""

    def ctx(self, **options):
        return SimpleNamespace(options=SimpleNamespace(**options))

    def test_prepare(self):
        from installer.steps import Prepare
        now = self.ctx(prepare_shaders='now')
        self.assertEqual(Prepare().idle(self.ctx(prepare_shaders='off'), {}), 'off')
        self.assertEqual(Prepare().idle(now, {'seed_sha256': 'x', 'prepared': True}), '')
        self.assertEqual(Prepare().idle(now, {'seed_sha256': 'x', 'prepared': False}), 'failed')
        self.assertEqual(Prepare().idle(now, {}), 'failed')

    def test_dlss(self):
        from installer.steps import Dlss
        self.assertEqual(Dlss().idle(self.ctx(dlss=False), {'installed': True}), 'off')
        self.assertEqual(Dlss().idle(self.ctx(dlss=True), {'installed': True}), '')
        self.assertEqual(Dlss().idle(self.ctx(dlss=True), {'failed': True}), 'failed')

    def test_add_on_content(self):
        from installer.steps import Dlc
        self.assertEqual(Dlc().idle(self.ctx(), {'indices': []}), 'not_needed')
        self.assertEqual(Dlc().idle(self.ctx(), {'indices': [1]}), '')

    def test_a_kept_failure_is_up_to_date_on_the_next_run(self):
        class Once(runner.Step):
            id = 'prepare'

            def run(self, ctx):
                return {'failed': True}
        with tempfile.TemporaryDirectory() as tmp:
            bed = Bed(Path(tmp))
            self.assertEqual(bed.skipped(bed.run(steps=lambda: [Once()])), {'prepare': 'failed'})
            self.assertEqual(bed.skipped(bed.run(steps=lambda: [Once()])), {'prepare': 'current'})


class FirstInstallFolderTest(unittest.TestCase):
    """Check.dest_ready: what a folder may hold before its first install."""

    KEPT = {'mods/my-mod/mod.json': b'a mod', 'mods/my-mod/romfs/a.bin': b'mod data', 'logs/xcx.log': b'a log',
            'profile/save/slot1.sav': b'my save'}

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.dest = self.base / 'dest'

    def fill(self, *names):
        for name in names:
            path = self.dest / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(self.KEPT.get(name, b'x'))

    def refused(self, mode='install', temp=None):
        from installer.steps import Check
        ctx = SimpleNamespace(mode=mode, dest=self.dest, temp=temp or self.base / 'temp')
        try:
            Check.dest_ready(ctx)
        except runner.InstallError as e:
            self.assertEqual(e.id, 'check.dest_not_empty')
            return True
        return False

    def test_no_folder_and_an_empty_one(self):
        self.assertFalse(self.refused())
        self.dest.mkdir()
        self.assertFalse(self.refused())

    def test_each_early_folder_alone(self):
        for name in ('mods', 'logs', 'profile'):
            with self.subTest(name):
                (self.dest / name).mkdir(parents=True)
                self.assertFalse(self.refused())   # as a launcher's button makes it
                self.fill(*(k for k in self.KEPT if k.startswith(name)))
                self.assertFalse(self.refused())
                shutil.rmtree(self.dest)

    def test_a_mix_with_the_setup_temp_folder(self):
        self.fill('mods/my-mod/mod.json', 'profile/save/slot1.sav')
        self.assertFalse(self.refused())
        self.fill('logs/xcx.log', '.setup-temp/dest-1/logs/install.log')
        self.assertFalse(self.refused(temp=self.dest / '.setup-temp' / 'dest-1'))
        self.assertTrue(self.refused())   # not this run's temp folder

    def test_anything_else_is_refused(self):
        for name in ('notes.txt', 'romfs/romfs.bin', 'xcx.ini'):
            with self.subTest(name):
                self.fill(*self.KEPT, name)
                self.assertTrue(self.refused())
                self.assertFalse(self.refused(mode='resume'))   # an installation of ours holds more
                shutil.rmtree(self.dest)

    def test_a_file_named_like_an_early_folder_is_refused(self):
        self.fill('profile')
        self.assertTrue(self.refused())

    def test_letter_case_as_the_system_has_it(self):
        self.fill('Mods/my-mod/mod.json')
        self.assertEqual(self.refused(), os.name != 'nt')

    def test_check_itself_refuses_and_lets_through(self):
        from installer.steps import Check
        ctx = SimpleNamespace(mode='install', dest=self.dest, temp=self.base / 'temp', reporter=None, runs={}, steps=[],
                              layout=SimpleNamespace(missing=lambda: [], root=Path('no-list')), options=SimpleNamespace(lang=''), state={})
        self.fill(*self.KEPT)
        with self.assertRaises(runner.InstallError) as e:
            Check().run(ctx)
        self.assertEqual(e.exception.id, 'check.lang_missing')   # past the folder, stopped at the next question
        self.fill('notes.txt')
        with self.assertRaises(runner.InstallError) as e:
            Check().run(ctx)
        self.assertEqual(e.exception.id, 'check.dest_not_empty')

    def test_a_first_install_that_fails_goes_on_and_keeps_them(self):
        # the runner with stand-in steps; the folder is tested on each run, before anything is recorded and after
        from installer.steps import Check

        class Gate(Fake):
            def run(self, ctx):
                Check.dest_ready(ctx)
                return super().run(ctx)

        def steps():
            return [Gate('check', always=True), *fake_steps()[1:]]

        self.fill(*self.KEPT)
        bed = Bed(self.base)
        runs = [bed.run(steps=steps, fail=fail) for fail in ({'check': 'cancel'}, {'compile': 'error'}, None)]
        self.assertEqual([(r.mode, r.result) for r in runs],
                         [('install', 'cancelled'), ('install', 'failed'), ('resume', 'ok')])
        self.assertEqual({k: (self.dest / k).read_bytes() for k in self.KEPT}, self.KEPT)

    def test_every_folder_a_launcher_button_makes_is_let_through(self):
        from installer.steps import EARLY_FOLDERS
        folders = json.loads((ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))['folders']
        paths = [entry['path'] for entries in folders.values() for entry in entries]
        paths.remove('{install}/game')   # the install folder itself
        self.assertTrue(paths)
        self.assertEqual([p for p in paths if p.removeprefix('{install}/game/') not in EARLY_FOLDERS], [])


class PrepareTest(unittest.TestCase):
    """#223: a new release's translator, rebuilt from the same sources, keeps the shader cache; another one clears it."""

    def run_prepare(self, old_exe, old_id, new_exe, new_id):
        from installer import steps
        with tempfile.TemporaryDirectory() as tmp:
            root, dest = Path(tmp) / 'release', Path(tmp) / 'install'
            for d, exe, xid in ((root, new_exe, new_id), (dest, old_exe, old_id)):
                d.mkdir()
                (d / steps.XLATE).write_bytes(exe)
                if xid is not None:
                    (d / steps.XLATE).with_suffix('.id').write_text(xid + '\n', encoding='ascii')
            (dest / 'shader-cache').mkdir()
            (dest / 'shader-cache' / 'a.spv').write_bytes(b'x')
            # off: the translator step alone, no seed (the shader choices have tests of their own)
            ctx = SimpleNamespace(dest=dest, layout=SimpleNamespace(xlate=root / steps.XLATE, root=root, dev=False),
                                  options=SimpleNamespace(prepare_shaders='off', prepare_again=False),
                                  reporter=SimpleNamespace(progress=lambda *a, **k: None, log=lambda *a, **k: None))
            source_files, steps.source_files = steps.source_files, lambda root, dev: []
            try:
                steps.Prepare().run(ctx)
            finally:
                steps.source_files = source_files
            self.assertEqual((dest / steps.XLATE).read_bytes(), new_exe)
            return (dest / 'shader-cache' / 'a.spv').is_file()

    def test_rebuilt_translator_keeps_the_cache(self):
        self.assertTrue(self.run_prepare(b'build 1', 'ab' * 32, b'build 2', 'AB' * 32))

    def test_other_translator_clears_the_cache(self):
        self.assertFalse(self.run_prepare(b'build 1', 'ab' * 32, b'build 2', 'cd' * 32))

    def test_without_ids_the_exe_decides(self):
        self.assertTrue(self.run_prepare(b'same', None, b'same', None))
        self.assertFalse(self.run_prepare(b'build 1', None, b'build 2', None))
        self.assertFalse(self.run_prepare(b'build 1', 'ab' * 32, b'build 2', None))


class WholeTest(unittest.TestCase):
    """An unpack that stopped early, or went over an older release's folder (installer/whole.py)."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name) / 'XCX-Setup'
        for d in ('installer', 'tools'):
            shutil.copytree(ROOT / d, self.root / d, ignore=shutil.ignore_patterns('__pycache__', 'data', 'wasm_mod'))
        (self.root / 'VERSION').write_text('9.9.9\n', encoding='utf-8')
        self.count = whole.write(self.root)

    # What python -m does with the folder it starts in, also for a python whose ._pth leaves that folder out
    PATH = 'import os, sys; sys.path.insert(0, os.getcwd()); '

    def run_setup(self, *args):
        code = self.PATH + "import runpy; runpy.run_module('installer', run_name='__main__')"
        r = subprocess.run([sys.executable, '-B', '-c', code, '--dest', str(self.root.parent / 'game'), *args],
                           cwd=self.root, capture_output=True, text=True, encoding='utf-8', timeout=120)
        if not r.stdout and not r.stderr:
            self.fail(f'Setup ended without a word, exit code {r.returncode:#x}')
        return r.returncode, r.stdout, r.stderr

    def error_event(self):
        """The one error event of a run that found the folder incomplete."""
        code, out, err = self.run_setup()
        self.assertEqual((code, err), (1, ''))
        return json.loads(out)

    def check(self):
        """The error of the Check step on the folder, its tools (python, llvm) taken as there."""
        ctx = SimpleNamespace(layout=SimpleNamespace(root=self.root, missing=lambda: []), reporter=None, dest=self.root / 'VERSION')
        with mock.patch.object(steps.Check, 'game_closed'), self.assertRaises(runner.InstallError) as e:
            steps.Check().run(ctx)
        return e.exception.id, e.exception.params

    def test_a_whole_folder_has_no_problem(self):
        self.assertGreater(self.count, 50)
        self.assertEqual(whole.problems(self.root), [])
        (self.root / 'tools' / 'from_an_older_release.py').write_text('x')   # and __pycache__ comes and goes
        (self.root / 'tools' / '__pycache__').mkdir()
        self.assertEqual(whole.problems(self.root), [])
        self.assertEqual(self.check()[0], 'check.dest_not_folder')   # what Check asks next

    def test_a_folder_without_a_list_is_not_judged(self):
        (self.root / whole.LIST).unlink()
        (self.root / 'tools' / 'gen_enum.py').unlink(missing_ok=True)
        self.assertEqual(whole.problems(self.root), [])

    def test_missing_tools_end_in_the_message_not_a_traceback(self):
        shutil.rmtree(self.root / 'tools')
        event = self.error_event()
        self.assertEqual((event['type'], event['id']), ('error', 'check.release_incomplete'))
        self.assertIn('tools/', event['params']['paths'])
        code, out, err = self.run_setup('--progress-lines')
        self.assertEqual((code, err), (1, ''))
        self.assertRegex(out, r'^error: .*tools/.*new, empty folder')

    def test_a_module_that_was_cut_short(self):
        p = self.root / 'installer' / 'steps.py'
        for size in (0, 700, 9000):
            p.write_bytes((ROOT / 'installer' / 'steps.py').read_bytes()[:size])
            self.assertEqual(self.error_event()['params']['paths'], 'installer/steps.py')

    def test_a_message_when_its_own_files_are_the_missing_ones(self):
        for name in ('text/en.json', 'events.py', 'layout.py'):
            p = self.root / 'installer' / name
            data = p.read_bytes()
            p.unlink()
            code, out, err = self.run_setup('--progress-lines')
            self.assertEqual((code, err), (1, ''), name)
            self.assertEqual(out.strip(), 'error: ' + whole.message([f'installer/{name}']))
            p.write_bytes(data)

    def test_the_window_says_so_without_its_modules(self):
        (self.root / 'installer' / 'theme.py').unlink()
        code = (self.PATH + 'import tkinter\nfrom tkinter import messagebox\n'
                'tkinter.Tk = type("Tk", (), {"withdraw": lambda self: None})\n'
                'messagebox.showerror = lambda title, text: print(text)\nimport installer.gui\n')
        r = subprocess.run([sys.executable, '-B', '-c', code], cwd=self.root, capture_output=True, text=True, timeout=120)
        self.assertEqual((r.returncode, r.stderr, r.stdout.strip()), (1, '', whole.message(['installer/theme.py'])))

    def test_names_that_differ_only_in_case_are_not_listed(self):
        with mock.patch.object(Path, 'rglob', lambda p, _: [p / 'xt_MARK.h', p / 'xt_mark.h', p / 'one.h'] if p.name == 'llvm' else []), \
                mock.patch.object(Path, 'is_file', lambda p: True), \
                mock.patch.object(Path, 'stat', lambda p, **k: SimpleNamespace(st_size=1)):
            self.assertEqual(set(whole.shipped(self.root)), {'llvm/one.h', 'VERSION'})

    def test_the_text_is_the_catalog_s(self):
        texts = json.loads((ROOT / 'installer' / 'text' / 'en.json').read_text(encoding='utf-8'))
        self.assertEqual(whole.TEXT, texts['check.release_incomplete'])

    def test_the_package_check_compares_and_does_not_rewrite(self):
        sys.path.insert(0, str(ROOT / 'tools'))
        import make_release
        with mock.patch('builtins.print'):
            make_release.check_list(self.root)
            (self.root / 'tools' / 'game_check.py').unlink()
            for _ in range(2):
                with self.assertRaises(SystemExit):
                    make_release.check_list(self.root)
            (self.root / whole.LIST).unlink()
            with self.assertRaises(SystemExit):
                make_release.check_list(self.root)

    def test_another_error_keeps_its_traceback(self):
        shutil.rmtree(self.root / 'tools')
        whole.write(self.root)   # the list agrees: not the unpack's fault
        code, _, err = self.run_setup()
        self.assertEqual(code, 1)
        self.assertIn('ModuleNotFoundError', err)

    def test_check_stops_at_an_older_file_among_the_new_ones(self):
        p = self.root / 'tools' / 'game_check.py'
        p.write_bytes(p.read_bytes() + b'# older')
        self.assertEqual(self.check(), ('check.release_incomplete', {'paths': 'tools/game_check.py'}))
        (self.root / 'VERSION').unlink()
        self.assertEqual(whole.problems(self.root), ['VERSION', 'tools/game_check.py'])

    def test_a_list_that_was_cut_short(self):
        p = self.root / whole.LIST
        for data in (p.read_bytes()[:-20], b''):
            p.write_bytes(data)
            self.assertTrue(whole.problems(self.root))

    def test_a_locked_list_is_waited_for_and_never_a_refusal(self):
        read, tries = Path.read_text, []

        def locked(times):
            def read_text(p, *a, **k):
                if p.name == 'release-files.txt':
                    tries.append(p)
                    if len(tries) <= times:
                        raise PermissionError(13, 'locked')
                return read(p, *a, **k)
            return read_text
        shutil.rmtree(self.root / 'tools')
        with mock.patch.object(whole.time, 'sleep') as sleep:
            with mock.patch.object(Path, 'read_text', locked(2)):
                self.assertTrue(whole.problems(self.root))
            self.assertEqual(sleep.call_count, 2)
            tries.clear()
            with mock.patch.object(Path, 'read_text', locked(99)):
                self.assertEqual(whole.problems(self.root), [])

    def test_a_file_that_cannot_be_asked_is_not_missing(self):
        with mock.patch.object(whole.os, 'stat', side_effect=PermissionError(13, 'locked')):
            self.assertEqual(whole.problems(self.root), [])

    def test_a_folder_past_260_characters(self):
        long = ('\\\\?\\' if os.name == 'nt' else '') + str(self.root)   # Windows makes such a folder only this way
        rel = 'llvm/' + '/'.join(['d' * 60] * 5) + '/f.txt'
        path = os.path.join(long, *rel.split('/'))
        os.makedirs(os.path.dirname(path))
        self.addCleanup(shutil.rmtree, os.path.join(long, 'llvm'))
        with open(path, 'w') as f:
            f.write('abc')
        with open(self.root / whole.LIST, 'a', encoding='utf-8', newline='') as f:
            f.write(f'3 {rel}\n')
        self.assertEqual(whole.problems(self.root), [])

    def test_the_message_names_a_few_files(self):
        self.assertEqual(whole.named(['a', 'b', 'c']), 'a, b, c')
        self.assertEqual(whole.named(['a', 'b', 'c', 'd', 'e']), 'a, b, c (+2)')

    def test_the_window_shows_it(self):
        from installer import guilogic
        shutil.rmtree(self.root / 'tools')
        model = guilogic.Model()
        model.apply(self.error_event())
        model.finish(1)
        self.assertEqual(model.error[0], 'check.release_incomplete')


class CliTest(unittest.TestCase):
    def test_auto_language_keeps_the_one_in_the_ini(self):
        from installer.cli import auto_language
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'xcx.ini').write_text('[language]\nlang = de\n', encoding='utf-8')
            self.assertEqual(auto_language(Path(d), {'lang': 'ja'}), 'de')

    def test_auto_language_keeps_the_last_of_two(self):
        # the game uses the last lang line, so that one stays, in the file too (#824)
        from installer.cli import auto_language
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / 'xcx.ini'
            path.write_text('[game]\nlang = en-US\n\n[language]\nlang = fr\n', encoding='utf-8')
            lang = auto_language(Path(d), {'lang': 'en-US'})
            self.assertEqual(lang, 'fr')
            ini.write(d, lang)
            self.assertEqual(path.read_text(encoding='utf-8'), '[game]\nlang = fr\n\n[language]\n')

    def test_auto_language_falls_back_to_the_recorded_one(self):
        from installer.cli import auto_language
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(auto_language(Path(d), {'lang': 'ja'}), 'ja')

    def test_auto_language_never_keeps_russian(self):
        # issue #58: the game stops before the title in Russian; an older setup wrote lang = ru
        from installer import ini
        from installer.cli import auto_language
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(auto_language(Path(d), {'lang': 'ru'}), 'en-US')
            (Path(d) / 'xcx.ini').write_text('[language]\nlang = ru\n', encoding='utf-8')
            self.assertEqual(auto_language(Path(d), None), 'en-US')
        self.assertNotIn('ru', ini.PLAYABLE)
        self.assertEqual(ini.playable('nl'), 'nl')

    def test_old_chinese_codes_become_the_ones_the_game_knows(self):
        # issue #172: the game stops before the title with zh-CN or zh-TW
        from installer import ini
        from installer.cli import auto_language
        self.assertEqual(ini.playable('zh-CN'), 'zh-Hans')
        self.assertEqual(ini.playable('zh-TW'), 'zh-Hant')
        self.assertEqual(ini.playable('zh-Hans'), 'zh-Hans')
        self.assertNotIn('zh-CN', ini.PLAYABLE)
        self.assertNotIn('zh-TW', ini.PLAYABLE)
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'xcx.ini').write_text('[language]\nlang = zh-CN\n', encoding='utf-8')
            self.assertEqual(auto_language(Path(d), None), 'zh-Hans')

    def test_auto_language_on_a_fresh_folder_is_a_game_language(self):
        from installer import ini
        from installer.cli import auto_language
        with tempfile.TemporaryDirectory() as d:
            self.assertIn(auto_language(Path(d), None), ini.LANGUAGES)

    def test_launcher_passes_options_the_setup_knows(self):
        # recomplauncher.json's prepare arguments: every option is one cli.py takes, and FSR 4 is asked for, as the
        # Setup window's box is ticked by default
        import re
        root = Path(__file__).resolve().parent.parent
        args = json.loads((root / 'recomplauncher.json').read_text(encoding='utf-8'))['prepare']['args']
        known = set(re.findall(r"'(--[a-z0-9-]+)'", ' '.join(
            re.findall(r"add_argument\(('--[^)]*)", (root / 'installer' / 'cli.py').read_text()))))
        options = [a.split('=')[0] for a in args if a.startswith('--')]
        self.assertEqual([o for o in options if o not in known], [])
        self.assertIn('--fsr4', options)

    def test_launcher_waits_for_the_file_a_finished_setup_leaves(self):
        root = Path(__file__).resolve().parent.parent
        prepare = json.loads((root / 'recomplauncher.json').read_text(encoding='utf-8'))['prepare']
        self.assertEqual(prepare['done'], ['{install}/game/' + state.DONE])
        self.assertIn('{install}/game', prepare['args'])

    def test_launcher_can_update_without_the_players_copy(self):
        # RecompLauncher runs the setup again from the install folder when the player's copy is gone or no longer a kind
        # Setup takes: it needs keeps_copy, folders.game, and every argument with {input:base} in one piece to drop it
        manifest = json.loads((ROOT / 'recomplauncher.json').read_text(encoding='utf-8'))
        prepare, inputs = manifest['prepare'], [i['id'] for i in manifest['inputs']]
        self.assertIs(prepare['keeps_copy'], True)
        self.assertEqual(manifest['folders']['game'], [{'path': '{install}/game'}])
        self.assertEqual(inputs, ['base', 'dlss'])
        self.assertEqual([a for a in prepare['args'] if '{input:' in a], ['--base={input:base}', '--dlss-file={input:dlss}'])

    def test_launcher_upscaler_choices_are_values_the_game_takes(self):
        # recomplauncher.json's Upscaling setting writes upscaler with no section, so it edits the line wherever the game
        # keeps it; each value must be one of the UPSCALER row's (runtime/cfg_rows/graphics.inc), and FSR 4 is offered,
        # as the setup gets its library for the launcher
        import re
        root = Path(__file__).resolve().parent.parent
        settings = json.loads((root / 'recomplauncher.json').read_text(encoding='utf-8'))['settings']
        upscaler = next(s for s in settings if s['id'] == 'upscaler')
        values = [c['set']['upscaler'] for c in upscaler['choices']]
        row = re.search(r'CFG_ROW\("UPSCALER", "graphics", "[a-z0-9]+", "([a-z0-9|]+)"',
                        (root / 'runtime' / 'cfg_rows' / 'graphics.inc').read_text(encoding='utf-8'))
        self.assertIsNotNone(row)
        self.assertEqual([v for v in values if v not in row.group(1).split('|')], [])
        self.assertIn('fsr4', values)
        self.assertIn(upscaler['defaults']['upscaler'], values)


class RecentTest(unittest.TestCase):
    """installer/recent.py: the paths of the last install, filled in by the next setup window (issue #155)."""

    def setUp(self):
        import os
        import shutil
        from unittest import mock
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.file = self.tmp / 'cfg' / 'setup.json'
        patch = mock.patch.dict(os.environ, {'XCX_SETUP_RECENT': str(self.file)})
        patch.start()
        self.addCleanup(patch.stop)
        self.dest = self.tmp / 'XCX'
        self.dest.mkdir()
        self.src = {'base': str(self.game('extracted game'))}
        self.old = {}   # what earlier releases recorded: no longer inputs
        for name in ('base', 'update', 'dlc', 'keys'):
            f = self.tmp / f'{name}.bin'
            f.write_text('x', encoding='utf-8')
            self.old[name] = str(f)

    def game(self, name):
        """A folder that looks like an extracted game."""
        folder = self.tmp / name
        (folder / 'exefs').mkdir(parents=True)
        (folder / 'exefs' / 'main').write_bytes(b'x')
        (folder / 'romfs.bin').write_bytes(b'x')
        return folder

    def installed(self, paths=None):
        data = state.empty('test')
        if paths is not None:
            data['paths'] = paths
        state.save(self.dest, data)

    def test_default_location_is_per_user(self):
        import os
        from unittest import mock
        from installer import recent
        with mock.patch.dict(os.environ, {'XCX_SETUP_RECENT': '', 'APPDATA': 'C:/Users/p/AppData/Roaming',
                                          'XDG_CONFIG_HOME': '/home/p/.config'}):
            want = (Path('C:/Users/p/AppData/Roaming/XCX Recomp/setup.json') if os.name == 'nt'
                    else Path('/home/p/.config/xcx-recomp/setup.json'))
            self.assertEqual(recent.path(), want)

    def test_recomplauncher_keeps_it_in_the_data_folder(self):
        import os
        from unittest import mock
        from installer import recent
        data = self.tmp / 'recompdata'
        with mock.patch.dict(os.environ, {'RECOMPLAUNCHER': '1', 'RECOMPLAUNCHER_DATA': str(data)}):
            self.assertEqual(recent.path(), data / 'setup.json')
            self.installed()
            recent.save(str(self.dest), self.src)
            self.assertEqual(recent.load(), {'dest': str(self.dest), **self.src})
        self.assertFalse(self.file.exists())   # not even XCX_SETUP_RECENT's file is written under the launcher
        with mock.patch.dict(os.environ, {'RECOMPLAUNCHER': '', 'RECOMPLAUNCHER_DATA': str(data)}):
            self.assertEqual(recent.path(), self.file)   # outside the launcher nothing changes

    def test_nothing_recorded(self):
        from installer import recent
        self.assertEqual(recent.load(), {})

    def test_round_trip(self):
        from installer import recent
        self.installed()
        recent.save(str(self.dest), self.src)
        stored = json.loads(self.file.read_text(encoding='utf-8'))
        self.assertEqual(stored['format'], 1)
        self.assertEqual(recent.load(), {'dest': str(self.dest), **self.src})
        self.assertFalse(self.file.with_name('setup.json.tmp').exists())

    def test_an_earlier_releases_inputs_are_not_filled_in_and_not_kept(self):
        from installer import recent
        self.installed(self.old)
        self.file.parent.mkdir(parents=True)
        self.file.write_text(json.dumps({'format': 1, 'dest': str(self.dest), 'style': 'game', **self.old}), encoding='utf-8')
        self.assertEqual(recent.load(), {'dest': str(self.dest)})
        recent.save(str(self.dest), self.src)
        self.assertEqual(json.loads(self.file.read_text(encoding='utf-8')),
                         {'format': 1, 'dest': str(self.dest), 'style': 'game', **self.src})

    def test_empty_field_keeps_saved_value(self):
        from installer import recent
        self.installed()
        recent.save(str(self.dest), self.src)
        recent.save(str(self.dest), {'base': ' '})
        self.assertEqual(recent.load()['base'], self.src['base'])

    def test_gone_paths_stay_empty(self):
        import os
        from installer import recent
        self.installed()
        recent.save(str(self.dest), self.src)
        os.remove(Path(self.src['base']) / 'romfs.bin')
        self.assertEqual(recent.load(), {'dest': str(self.dest)})

    def test_folder_without_state_is_not_filled(self):
        from installer import recent
        recent.save(str(self.dest), self.src)
        self.assertEqual(recent.load(), self.src)   # the path of a run that stopped before its first save

    def test_folder_record_wins(self):
        from installer import recent
        other = str(self.game('other'))
        self.installed({'base': other})
        recent.save(str(self.dest), self.src)
        self.assertEqual(recent.load()['base'], other)

    def test_from_folder(self):
        from installer import recent
        self.installed(self.src)
        self.assertEqual(recent.from_folder(str(self.dest)), self.src)
        self.assertEqual(recent.from_folder(str(self.tmp / 'nothing')), {})

    def test_recorded_shaders(self):   # a rerun of the window keeps the folder's shader choice (gui fill_from_folder)
        from installer import recent
        self.assertIsNone(recent.recorded_shaders(str(self.tmp / 'nothing')))
        self.installed()
        self.assertIsNone(recent.recorded_shaders(str(self.dest)))   # a setup from before the choice
        for value, want in (('off', 'off'), ('now', 'now'), ('later', None), (5, None)):
            data = state.empty('test')
            data['steps']['prepare'] = {'key': 'k', 'shaders': value}
            state.save(self.dest, data)
            self.assertEqual(recent.recorded_shaders(str(self.dest)), want)

    def test_prepare_mode(self):   # --prepare-shaders: now, background or off; anything else is the default
        from installer.steps import Prepare
        for value, want in (('now', 'now'), ('off', 'off'), ('background', 'background'), (None, 'now'),
                            (True, 'now')):
            self.assertEqual(Prepare.mode(SimpleNamespace(options=SimpleNamespace(prepare_shaders=value))), want)
        self.assertEqual(Prepare.mode(SimpleNamespace(options=SimpleNamespace())), 'now')

    def test_prepare_again(self):   # --prepare-again: only with now or background
        from installer.steps import Prepare
        for mode, again, want in (('now', True, True), ('background', True, True), ('off', True, False),
                                  ('now', False, False), ('now', 'yes', False)):
            ctx = SimpleNamespace(options=SimpleNamespace(prepare_shaders=mode, prepare_again=again))
            self.assertEqual(Prepare.again(ctx), want)

    def test_prepared_list_against_the_shader_cache(self):   # a cache deleted by hand means: prepare again
        from installer.steps import PREPARED, prepared_intact, prepared_missing
        dest = self.tmp / 'prepared'
        dest.mkdir()
        self.assertIsNone(prepared_missing(dest))
        self.assertTrue(prepared_intact(dest))   # no list: nothing to check
        ids = [bytes([i]) * 32 for i in (1, 2, 3)]
        recs = b''.join(bytes([1, 1, 0, 0]) + i for i in ids)
        head = b'XCXSPRP' + bytes(1) + (36).to_bytes(4, 'little')
        (dest / PREPARED[0]).write_bytes(head[:8] + (1).to_bytes(4, 'little') + head[8:] + recs)
        self.assertEqual(prepared_missing(dest), (3, 3))   # no shader cache at all
        self.assertFalse(prepared_intact(dest))
        cache_in = dest / 'shader-cache' / 'in'
        cache_in.mkdir(parents=True)
        (cache_in / (ids[0].hex() + '.in')).write_bytes(b'x')
        self.assertEqual(prepared_missing(dest), (3, 2))
        self.assertFalse(prepared_intact(dest))   # most gone
        (cache_in / (ids[1].hex() + '.in')).write_bytes(b'x')
        self.assertEqual(prepared_missing(dest), (3, 1))
        self.assertTrue(prepared_intact(dest))    # one stray missing file: not a reason to prepare everything again
        (dest / PREPARED[0]).write_bytes(head[:8] + (1).to_bytes(4, 'little') + head[8:])
        self.assertFalse(prepared_intact(dest))   # a list without records, as the game's own check
        (dest / PREPARED[0]).write_bytes(head[:8] + (2).to_bytes(4, 'little') + head[8:] + recs)
        self.assertIsNone(prepared_missing(dest))   # another version: unreadable, so not intact
        self.assertFalse(prepared_intact(dest))

    def test_prepared_missing_counts_the_inputs_pack(self):   # gfx_shader.c in_store's pack and its index
        from installer.shaders import prepared_missing, prepared_intact, _fnv32
        from installer.steps import PREPARED
        dest = self.tmp / 'packed'
        dest.mkdir()
        ids = [bytes([i]) * 32 for i in (1, 2, 3, 4)]
        recs = b''.join(bytes([1, 1, 0, 0]) + i for i in ids)
        (dest / PREPARED[0]).write_bytes(b'XCXSPRP\0' + (1).to_bytes(4, 'little') + (36).to_bytes(4, 'little') + recs)
        cache_in = dest / 'shader-cache' / 'in'
        cache_in.mkdir(parents=True)
        head = lambda magic, size: magic + (1).to_bytes(4, 'little') + size.to_bytes(4, 'little')
        data, idx = bytearray(head(b'XCXSINP\0', 0)), bytearray(head(b'XCXSIDX\0', 48))

        def store(iid, payload, check=None):
            off = len(data)
            data.extend(b'TKSR' + len(payload).to_bytes(4, 'little') + iid + bytes(4) + payload)
            r = iid + off.to_bytes(8, 'little') + len(payload).to_bytes(4, 'little')
            idx.extend(r + (_fnv32(r) if check is None else check).to_bytes(4, 'little'))

        store(ids[0], b'p' * 100)
        store(ids[1], b'q' * 100, check=0)   # a damaged index record: not counted
        store(ids[3], b'r' * 100)
        (cache_in / 'shader-inputs.bin').write_bytes(bytes(data))
        (cache_in / 'shader-inputs.idx').write_bytes(bytes(idx) + bytes(20))   # a torn tail: ignored
        self.assertEqual(prepared_missing(dest), (4, 2))
        self.assertFalse(prepared_intact(dest))
        (cache_in / (ids[2].hex() + '.in')).write_bytes(b'x')   # an older cache's file counts beside the pack
        self.assertEqual(prepared_missing(dest), (4, 1))
        self.assertTrue(prepared_intact(dest))
        (cache_in / 'shader-inputs.bin').write_bytes(bytes(data[:-50]))   # the data cut short: its last record is gone
        self.assertEqual(prepared_missing(dest), (4, 2))
        (cache_in / 'shader-inputs.idx').write_bytes(b'XCXSIDX\0' + (2).to_bytes(4, 'little') + bytes(idx[12:]))
        self.assertEqual(prepared_missing(dest), (4, 3))   # another index version: none of it

    def test_prepared_missing_with_tiny_inputs_packs(self):   # a pack just created, one record, a header cut short
        from installer.shaders import prepared_missing, _fnv32
        from installer.steps import PREPARED
        dest = self.tmp / 'tiny'
        dest.mkdir()
        ids = [bytes([i]) * 32 for i in (1, 2)]
        recs = b''.join(bytes([1, 1, 0, 0]) + i for i in ids)
        (dest / PREPARED[0]).write_bytes(b'XCXSPRP\0' + (1).to_bytes(4, 'little') + (36).to_bytes(4, 'little') + recs)
        cache_in = dest / 'shader-cache' / 'in'
        cache_in.mkdir(parents=True)
        head = lambda magic, size: magic + (1).to_bytes(4, 'little') + size.to_bytes(4, 'little')
        data, idx = head(b'XCXSINP\0', 0), head(b'XCXSIDX\0', 48)
        (cache_in / 'shader-inputs.bin').write_bytes(data)
        (cache_in / 'shader-inputs.idx').write_bytes(idx)
        self.assertEqual(prepared_missing(dest), (2, 2))   # headers only: nothing stored yet
        payload = b'p' * 10
        r = ids[0] + len(data).to_bytes(8, 'little') + len(payload).to_bytes(4, 'little')
        (cache_in / 'shader-inputs.bin').write_bytes(data + b'TKSR' + len(payload).to_bytes(4, 'little') + ids[0]
                                                     + bytes(4) + payload)
        (cache_in / 'shader-inputs.idx').write_bytes(idx + r + _fnv32(r).to_bytes(4, 'little'))
        self.assertEqual(prepared_missing(dest), (2, 1))   # one record
        (cache_in / 'shader-inputs.idx').write_bytes(idx[:10])
        self.assertEqual(prepared_missing(dest), (2, 2))   # an index cut inside its header: none of it

    def test_clear_cache_keeps_what_is_not_the_cache(self):   # Rebuild / a new translator (installer/shaders.py)
        from installer import shaders
        h = 'ab' * 32
        dest = self.tmp / 'clear'
        (dest / 'shader-cache' / 'in').mkdir(parents=True)
        (dest / 'shader-cache' / 'anything.txt').write_text('x', encoding='utf-8')
        self.assertEqual(shaders.clear_cache(dest), dest / 'shader-cache')
        self.assertFalse((dest / 'shader-cache').exists())   # the setup's own folder goes whole
        shared = dest / 'shared'
        (shared / 'in').mkdir(parents=True)
        own = [shared / f'{h}.spv', shared / f'{h}.res.json', shared / f'{h}.use', shared / f'{h}.spv.12.34.tmp',
               shared / 'in' / f'{h}.in', shared / 'shader-masks.bin', shared / 'in' / 'shader-inputs.bin',
               shared / 'in' / 'shader-inputs.idx', shared / 'shader-cache.id', shared / 'shader-cache.sweep',
               shared / 'shader-cache.sweep.5.6.tmp', shared / 'shader-outputs.pack',
               shared / 'shader-outputs.pack.1.2.tmp']
        foreign = [shared / 'notes.txt', shared / 'other.tmp', shared / 'short.spv', shared / 'in' / 'x.in',
                   shared / f'{h}.spv.tmp', shared / 'shader-inputs.bin', shared / 'in' / 'shader-masks.bin',
                   shared / 'in' / 'shader-cache.id', shared / 'shader-cache.ids', shared / 'shader-outputs.pack.old']
        for f in own + foreign:
            f.write_bytes(b'x')
        (dest / 'xcx.ini').write_text('[performance]\nshader_cache = shared\n', encoding='utf-8')
        self.assertEqual(shaders.clear_cache(dest), shared)
        self.assertEqual([f.name for f in own if f.exists()], [])
        self.assertEqual([f.name for f in foreign if not f.exists()], [])
        (dest / 'keep.txt').write_bytes(b'x')
        (dest / f'{h}.spv').write_bytes(b'x')   # a cache-like name in the install folder itself
        for value in ('.', '..', str(dest), str(dest.parent)):
            (dest / 'xcx.ini').write_text(f'shader_cache = {value}\n', encoding='utf-8')
            self.assertIsNone(shaders.clear_cache(dest), value)
            self.assertTrue((dest / 'keep.txt').exists() and (dest / f'{h}.spv').exists(), value)

    def test_clear_cache_through_a_link(self):   # a default cache moved to another drive: mklink /J, or a symlink
        import subprocess
        from installer import shaders
        h = 'ef' * 32
        dest, target = self.tmp / 'junc', self.tmp / 'elsewhere'
        dest.mkdir()
        (target / 'in').mkdir(parents=True)
        for f in (target / f'{h}.spv', target / 'in' / f'{h}.in', target / 'notes.txt'):
            f.write_bytes(b'x')
        link = dest / 'shader-cache'
        if sys.platform == 'win32':
            subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(target)], check=True, capture_output=True)
        else:
            link.symlink_to(target, target_is_directory=True)
        try:
            self.assertEqual(shaders.clear_cache(dest), link)
            self.assertFalse((target / f'{h}.spv').exists() or (target / 'in' / f'{h}.in').exists())
            self.assertTrue((target / 'notes.txt').exists())   # the moved folder keeps what isn't the cache's
            self.assertTrue(link.exists())                      # and the link stays
        finally:
            if sys.platform == 'win32':
                subprocess.run(['cmd', '/c', 'rmdir', str(link)], capture_output=True)
            elif link.is_symlink():
                link.unlink()

    def test_ini_value_as_the_game_reads_it(self):
        from installer import shaders
        dest = self.tmp / 'ini2'
        dest.mkdir()
        (dest / 'xcx.ini').write_text('XCX_SHADER_CACHE = "D:/c"\n', encoding='utf-8-sig')   # a BOM, the prefix
        self.assertEqual(shaders.ini_value(dest, 'shader_cache'), 'D:/c')
        (dest / 'xcx.ini').write_text('shader_cache = ' + 'x' * 1100 + '\n', encoding='utf-8')
        self.assertEqual(shaders.shader_cache(dest), dest / 'shader-cache')   # too long for the game: its default

    def test_prepare_meter(self):   # the setup's progress and time left from xcx.exe --prepare-shaders' lines
        from unittest import mock
        from installer import steps
        log = self.tmp / 'prepare.log'
        log.write_bytes(b'[host] other line\nprepare-shaders: progress 0 of 1000\n')
        meter = steps.PrepareMeter(log)
        clock = [100.0]
        with mock.patch.object(steps.time, 'monotonic', lambda: clock[0]):
            self.assertEqual(meter.read(), (0, 1000, None))
            self.assertIsNone(meter.read())   # nothing new
            clock[0] = 105.0
            with open(log, 'ab') as f:
                f.write(b'prepare-shaders: progress 100 of 1000\nprepare-shaders: progr')   # a half-written line
            self.assertEqual(meter.read(), (100, 1000, None))   # under 10 s: no estimate yet
            clock[0] = 120.0
            with open(log, 'ab') as f:
                f.write(b'ess 200 of 1000\n')
            self.assertEqual(meter.read(), (200, 1000, 80.0))   # 200 in 20 s: 800 left take 80 s
            # the driver's cache warm-up after the translation (runtime/vk_pipeline.c lb_warm_prepared): its own lines
            warm = steps.PrepareMeter(log, 'warm')
            self.assertIsNone(warm.read())   # translation lines only so far
            with open(log, 'ab') as f:
                f.write(b'prepare-shaders: progress 1000 of 1000\nprepare-shaders: warm 0 of 900\n')
            self.assertEqual(meter.read(), (1000, 1000, 0.0))
            self.assertEqual(warm.read(), (0, 900, None))
            clock[0] = 140.0
            with open(log, 'ab') as f:
                f.write(b'prepare-shaders: warm 300 of 900\n')
            self.assertEqual(warm.read(), (300, 900, 40.0))   # 300 in 20 s: 600 left take 40 s
            self.assertIsNone(meter.read())
        self.assertIsNone(steps.PrepareMeter(self.tmp / 'missing.log').read())

    def test_shader_cache_folder_from_xcx_ini(self):   # the folder the game uses (runtime/cfg.c rules)
        from installer.steps import shader_cache
        dest = self.tmp / 'ini'
        dest.mkdir()
        self.assertEqual(shader_cache(dest), dest / 'shader-cache')
        other = self.tmp / 'elsewhere'
        (dest / 'xcx.ini').write_text('# shader_cache = commented\n[performance]\nSHADER_CACHE = "' + str(other)
                                      + '"\n; shader_cache = also commented\n', encoding='utf-8')
        self.assertEqual(shader_cache(dest), other)
        (dest / 'xcx.ini').write_text('shader_cache = first\nshader_cache = cache2\n', encoding='utf-8')
        self.assertEqual(shader_cache(dest), dest / 'cache2')   # the last line wins; relative to the game folder

    def test_shader_cache_folder_from_the_environment(self):   # XCX_SHADER_CACHE there wins, as in the game (cfg.c)
        import os
        from unittest import mock
        from installer.steps import shader_cache
        dest = self.tmp / 'env'
        dest.mkdir()
        (dest / 'xcx.ini').write_text('shader_cache = from-ini' + chr(10), encoding='utf-8')
        with mock.patch.dict(os.environ, {'XCX_SHADER_CACHE': 'from-env'}):
            self.assertEqual(shader_cache(dest), dest / 'from-env')
        with mock.patch.dict(os.environ, {'XCX_SHADER_CACHE': ''}):   # set but empty: the game's default folder
            self.assertEqual(shader_cache(dest), dest / 'shader-cache')
        with mock.patch.dict(os.environ):
            os.environ.pop('XCX_SHADER_CACHE', None)
            self.assertEqual(shader_cache(dest), dest / 'from-ini')

    def test_translator_identity(self):   # #223: the .id names the translator; a rebuilt exe of it is the same one
        from installer import steps
        a, b = self.tmp / 'a' / steps.XLATE, self.tmp / 'b' / steps.XLATE
        for exe, data in ((a, b'build 1'), (b, b'build 2')):
            exe.parent.mkdir()
            exe.write_bytes(data)
        self.assertNotEqual(steps.translator_identity(a), steps.translator_identity(b))   # no .id: the exe decides
        a.with_suffix('.id').write_text('ab' * 32 + chr(10), encoding='ascii')
        b.with_suffix('.id').write_text('AB' * 32, encoding='ascii')
        self.assertEqual(steps.translator_identity(a), 'ab' * 32)
        self.assertEqual(steps.translator_identity(a), steps.translator_identity(b))
        b.with_suffix('.id').write_text('not an id', encoding='ascii')
        self.assertTrue(steps.translator_identity(b).startswith('exe '))
        self.assertEqual(steps.translator_identity(self.tmp / 'none' / steps.XLATE), '')

    def test_prepare_permission_error(self):   # the game running, or a folder that can't be written
        from unittest import mock
        from installer import steps
        ctx = SimpleNamespace(dest=self.tmp / 'ro')
        for locked, want in ((True, 'compile.exe_in_use'), (False, 'prepare.no_write')):
            with mock.patch.object(steps.Prepare, 'prepare', side_effect=PermissionError(13, 'denied', 'x.bin')), \
                 mock.patch.object(steps, 'exe_locked', return_value=locked):
                with self.assertRaises(runner.InstallError) as e:
                    steps.Prepare().run(ctx)
            self.assertEqual(e.exception.id, want)
        self.assertFalse(steps.exe_locked(self.tmp / 'missing.exe'))

    def test_prepare_refuses_while_the_game_runs(self):   # nothing changed: translator, cache, list, no second game
        from unittest import mock
        from installer import steps
        ctx = SimpleNamespace(dest=self.tmp / 'game')
        with mock.patch.object(steps, 'game_running', return_value=True), \
                mock.patch.object(steps.Prepare, 'prepare') as prepare:
            with self.assertRaises(runner.InstallError) as e:
                steps.Prepare().run(ctx)
        self.assertEqual(e.exception.id, 'compile.exe_in_use')
        prepare.assert_not_called()
        with mock.patch.object(steps, 'game_running', return_value=False), \
                mock.patch.object(steps.Prepare, 'prepare', return_value={'ok': 1}) as prepare:
            self.assertEqual(steps.Prepare().run(ctx), {'ok': 1})

    def test_no_step_runs_while_the_game_runs(self):   # the check refuses before Lift or Compile change anything
        from unittest import mock
        from installer import steps
        from installer.layout import Layout
        (self.tmp / 'bed').mkdir()
        bed = Bed(self.tmp / 'bed')
        self.assertEqual(bed.run().result, 'ok')
        before = {p.name: p.read_bytes() for p in bed.dest.iterdir()}
        # the real Check with its probes stubbed: without the game check it passes and the changed compile runs
        with mock.patch.object(Layout, 'missing', return_value=[]), mock.patch.object(steps.Check, 'host'),                 mock.patch.object(steps.Check, 'space'),                 mock.patch.object(steps, 'game_running', return_value=True) as running:
            r = bed.run(inputs={'compile': 'v2'}, steps=lambda: [steps.Check(), *fake_steps()[1:]])
        self.assertEqual((r.result, r.ran), ('failed', []))
        running.assert_called_once_with(bed.dest / steps.GAME_EXE)
        errors = [e for e in r.events if e['type'] == 'error']
        self.assertEqual([(e['id'], e['step']) for e in errors], [('compile.exe_in_use', 'check')])
        self.assertEqual({p.name: p.read_bytes() for p in bed.dest.iterdir()}, before)   # still complete, as it was

    def test_game_check_lets_a_run_with_nothing_to_change_go_on(self):
        from unittest import mock
        from installer import steps
        always, work = SimpleNamespace(id='check', always=True), SimpleNamespace(id='compile', always=False)
        ctx = SimpleNamespace(dest=self.tmp / 'game', steps=[always, work], runs={'check': True, 'compile': False})
        with mock.patch.object(steps, 'game_running', return_value=True) as running:
            steps.Check.game_closed(ctx)
            running.assert_not_called()
            ctx.runs['compile'] = True
            with self.assertRaises(runner.InstallError) as e:
                steps.Check.game_closed(ctx)
        self.assertEqual(e.exception.id, 'compile.exe_in_use')
        with mock.patch.object(steps, 'game_running', return_value=False):
            steps.Check.game_closed(ctx)

    def test_failed_replace_leaves_no_temporary_copy(self):   # Compile with the exe in use
        from unittest import mock
        from installer import steps
        folder = self.tmp / 'replace'
        folder.mkdir()
        src, dst = folder / 'new.exe', folder / 'xcx.exe'
        src.write_bytes(b'new')
        dst.write_bytes(b'old')
        with mock.patch.object(steps.os, 'replace', side_effect=PermissionError(13, 'in use')):
            with self.assertRaises(PermissionError):
                steps.replace_file(src, dst)
        self.assertEqual(sorted(p.name for p in folder.iterdir()), ['new.exe', 'xcx.exe'])
        self.assertEqual(dst.read_bytes(), b'old')
        steps.replace_file(src, dst)
        self.assertEqual((dst.read_bytes(), dst.with_name('xcx.exe.tmp').exists()), (b'new', False))

    def test_game_running_finds_this_folders_game(self):
        import subprocess
        import time
        from installer import steps
        self.assertFalse(steps.game_running(self.tmp / 'missing' / steps.GAME_EXE))
        exe = self.tmp / 'game' / steps.GAME_EXE
        exe.parent.mkdir()
        # a copy of a system program stands in for the game; argv[0] keeps its own name for a multicall coreutils
        if os.name == 'nt':
            program = Path(os.environ.get('SystemRoot', r'C:\Windows')) / 'System32' / 'PING.EXE'
            argv = ['ping', '-n', '30', '127.0.0.1']
        else:
            program, argv = Path(shutil.which('sleep')).resolve(), ['sleep', '30']
        shutil.copy2(program, exe)
        self.assertFalse(steps.game_running(exe))
        child = subprocess.Popen(argv, executable=str(exe), stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                 stderr=subprocess.DEVNULL)
        try:
            deadline = time.monotonic() + 10
            while not steps.game_running(exe) and time.monotonic() < deadline:
                time.sleep(0.1)
            self.assertTrue(steps.game_running(exe))
        finally:
            child.kill()
            child.wait()
        deadline = time.monotonic() + 10   # Windows may release the image's lock a moment after the process ends
        while steps.game_running(exe) and time.monotonic() < deadline:
            time.sleep(0.1)
        self.assertFalse(steps.game_running(exe))

    def test_bad_values_dropped(self):
        from installer import recent
        self.installed()
        self.file.parent.mkdir(parents=True)
        for record in ({'dest': str(self.dest), 'base': 5, 'update': 'rel/x.nsp', 'keys': [1], 'dlc': None},
                       {'dest': str(self.dest), 'base': self.src['base'] + chr(0) + 'x', 'keys': str(self.tmp)}):
            self.file.write_text(json.dumps(record), encoding='utf-8')
            self.assertEqual(recent.load(), {'dest': str(self.dest)})
        for text in ('', 'not json', '[1, 2]', '{"dest": "relative"}'):
            self.file.write_text(text, encoding='utf-8')
            self.assertEqual(recent.load(), {}, text)

    def test_blocked_load_fills_nothing(self):
        import time
        from unittest import mock
        from installer import recent
        with mock.patch.object(recent, 'load', side_effect=lambda: time.sleep(3) or {'dest': 'x'}):
            t0 = time.monotonic()
            self.assertEqual(recent.load_bounded(0.2), {})
            self.assertLess(time.monotonic() - t0, 2)
        with mock.patch.object(recent, 'load', return_value={'dest': 'x'}):
            self.assertEqual(recent.load_bounded(), {'dest': 'x'})

    def test_merge_paths(self):
        from installer import recent
        other = str(self.game('other'))
        run = lambda previous, game=None: recent.merge_paths(previous, SimpleNamespace(game=game))
        self.assertEqual(run(None, Path(other)), {'base': other})
        self.assertEqual(run(self.src), self.src)                         # only --dest: the recorded one
        self.assertEqual(run(self.src, Path(other)), {'base': other})
        self.assertEqual(run(self.src, self.tmp / 'gone'), self.src)
        self.assertEqual(run(self.old, Path(self.old['base'])), {})       # an earlier release's files
        away = {'base': str(self.tmp / 'unplugged' / 'game')}
        self.assertEqual(run(away), away)                                 # its drive may come back


if __name__ == '__main__':
    unittest.main()
