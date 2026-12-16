"""tools/run_suite.py: the parts that need no game: reading suite files and refusing bad ones, picking units for a
change, putting the start-state makers first, the run_game.py command each unit gets, the run order with a fake
launcher (a failed maker skips the units that start from its state), judges and the history, and the picture check.

    python tests/run_suite_test.py
"""
import json
import struct
import sys
import tempfile
import unittest
import unittest.mock
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import run_suite as rs  # noqa: E402

PLAN = 'nomenu\nwait 1\n'


class FakeSuite:
    def __init__(self, name='s', hash_='h1'):
        self.name, self.hash, self.units, self.judge = name, hash_, [], None


def unit(suite=None, **d):
    d.setdefault('name', 'u')
    d.setdefault('plan', PLAN)
    s = suite or FakeSuite()
    u = rs.Unit(s, d)
    s.units.append(u)
    return u


class UnitFields(unittest.TestCase):
    def refused(self, text, **d):
        with self.assertRaises(rs.SuiteError) as cm:
            unit(**d)
        self.assertIn(text, str(cm.exception))

    def test_unknown_field(self):
        self.refused('unknown field', expects=['x'])

    def test_names(self):
        self.refused('unit name', name='a b')
        self.refused('unit name', name='-a')
        self.refused('start', start='x/y')

    def test_plan_required_and_file_must_exist(self):
        self.refused('plan is required', plan='')
        self.refused('not found', plan='tools/input/plans/no_such_plan.txt')

    def test_plan_file_is_read_from_the_repository(self):
        u = unit(plan='tools/input/plans/menu_tour.txt')
        self.assertEqual(u.plan_file, ROOT / 'tools/input/plans/menu_tour.txt')

    def test_tier_and_regexes(self):
        self.refused('tier', tier='nightly')
        self.refused('regex', expect=['('])
        self.refused('regex', tags='[')

    def test_new_game_is_not_a_state_to_make(self):
        self.refused('empty profile', makes='new-game')

    def test_defaults(self):
        u = unit()
        self.assertEqual((u.tier, u.start, u.makes, u.id, u.tag), ('core', None, None, 's/u', 's-u'))


class SmokeSuite(unittest.TestCase):
    def test_loads_and_makes_fresh_prologue_from_a_new_game(self):
        suites, makers, errors = rs.load_suites()
        self.assertEqual(errors, [])
        smoke = next(s for s in suites if s.name == 'smoke')
        maker = makers['fresh-prologue']
        self.assertIs(maker, smoke.units[0])
        self.assertEqual(rs.script_of(maker), rs.NEW_GAME_SCRIPT)
        # the cycle never presses PLUS (the main menu in the field holds the autosave back): only the opening skip
        lines = [ln.split() for ln in rs.NEW_GAME_SCRIPT.read_text(encoding='utf-8').splitlines()
                 if ln.strip() and not ln.startswith('#')]
        self.assertEqual([ln for ln in lines if ln[1] == 'PLUS'], [['600', 'PLUS', '4']])


class LoadSuites(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def write(self, name, text):
        (self.dir / name).write_text(text, encoding='utf-8')

    def test_good_broken_and_private_files(self):
        self.write('good.py', '"""A good suite."""\nUNITS = [dict(name="a", plan="x\\ny\\n", makes="st")]\n')
        self.write('broken.py', 'UNITS = [\n')
        self.write('empty.py', 'UNITS = []\n')
        self.write('_helpers.py', 'raise SystemExit("never imported")\n')
        suites, makers, errors = rs.load_suites(self.dir)
        self.assertEqual([s.name for s in suites], ['good'])
        self.assertEqual(suites[0].doc, 'A good suite.')
        self.assertEqual(makers['st'].id, 'good/a')
        self.assertEqual(len(errors), 2)
        self.assertTrue(any('broken.py' in e for e in errors))
        self.assertTrue(any('no UNITS' in e for e in errors))

    def test_two_makers_of_one_state(self):
        self.write('a.py', 'UNITS = [dict(name="m", plan="x\\ny\\n", makes="st")]\n')
        self.write('b.py', 'UNITS = [dict(name="m", plan="x\\ny\\n", makes="st")]\n')
        _, _, errors = rs.load_suites(self.dir)
        self.assertEqual(len(errors), 1)
        self.assertIn('makes too', errors[0])

    def test_state_names_differing_in_case_and_circles(self):
        self.write('a.py', 'UNITS = [dict(name="m", plan="x\\ny\\n", makes="St"), '
                           'dict(name="n", plan="x\\ny\\n", makes="st")]\n')
        self.write('b.py', 'UNITS = [dict(name="p", plan="x\\ny\\n", start="q2", makes="q1"), '
                           'dict(name="q", plan="x\\ny\\n", start="q1", makes="q2")]\n')
        _, _, errors = rs.load_suites(self.dir)
        self.assertTrue(any('makes too' in e for e in errors), errors)
        self.assertTrue(any('circle' in e for e in errors), errors)

    def test_reserved_and_case_names(self):
        with self.assertRaises(rs.SuiteError):
            unit(name='CON')
        with self.assertRaises(rs.SuiteError):
            unit(makes='aux')
        self.write('a.py', 'UNITS = [dict(name="Warp", plan="x\\ny\\n"), dict(name="warp", plan="x\\ny\\n")]\n')
        _, _, errors = rs.load_suites(self.dir)
        self.assertIn('used twice', errors[0])

    def test_unit_names_used_twice(self):
        self.write('a.py', 'UNITS = [dict(name="m", plan="x\\ny\\n"), dict(name="m", plan="x\\ny\\n")]\n')
        _, _, errors = rs.load_suites(self.dir)
        self.assertIn('used twice', errors[0])


class Picking(unittest.TestCase):
    def setUp(self):
        self.s = FakeSuite('s', 'h1')
        self.smoke = unit(self.s, name='smoke1', tier='smoke')
        self.core = unit(self.s, name='core1', tags=r'tod_set|weather')
        self.matrix = unit(self.s, name='mx', tier='matrix')
        self.passed = {u.id: {'result': 'pass', 'unit_hash': u.hash} for u in self.s.units}

    def ids(self, picked):
        return [u.name for u, _ in picked]

    def test_tiers_without_a_change(self):
        self.assertEqual(self.ids(rs.pick([self.s], 'smoke')), ['smoke1'])
        self.assertEqual(self.ids(rs.pick([self.s], 'core')), ['smoke1', 'core1'])
        self.assertEqual(self.ids(rs.pick([self.s], 'all')), ['smoke1', 'core1', 'mx'])

    def test_named_unit_runs_whatever_its_tier(self):
        self.assertEqual(self.ids(rs.pick([self.s], 'smoke', units={'s/mx'}, whole=set())), ['mx'])

    def test_named_suite_and_another_suites_unit(self):
        other = FakeSuite('o')
        unit(other, name='x', tier='matrix')
        unit(other, name='y')
        picked = rs.pick([self.s, other], 'core', units={'o/x'}, whole={'s'})
        self.assertEqual([u.id for u, _ in picked], ['s/smoke1', 's/core1', 'o/x'])

    def test_change_that_touches_nothing(self):
        hist = (dict(self.passed), dict(self.passed))
        self.assertEqual(rs.pick([self.s], 'all', ('file docs/x.md\nwords', ['docs/x.md']), hist), [])

    def test_tags_match(self):
        hist = (dict(self.passed), dict(self.passed))
        picked = rs.pick([self.s], 'core', ('file runtime/tod.c\n  if (tod_set(x))', ['runtime/tod.c']), hist)
        self.assertEqual(self.ids(picked), ['smoke1', 'core1'])   # smoke: runtime/ is shared code
        self.assertIn('tags match', picked[1][1])

    def test_failed_never_passed_and_changed_suite(self):
        last = dict(self.passed)
        last['s/core1'] = {'result': 'fail'}
        passed = dict(self.passed)
        del passed['s/core1']
        del passed['s/smoke1']
        last['s/smoke1'] = {'result': 'pass', 'unit_hash': self.smoke.hash}
        picked = dict((u.name, why) for u, why in rs.pick([self.s], 'core', ('', []), (last, passed)))
        self.assertEqual(picked, {'smoke1': 'no pass recorded', 'core1': 'failed last time'})
        self.core.hash = 'h2'   # its suite file, or a plan, script or settings file it names, changed
        picked = rs.pick([self.s], 'core', ('', []), (dict(self.passed), dict(self.passed)))
        self.assertEqual([(u.name, why) for u, why in picked], [('core1', 'it changed since its last pass')])


def stamp(saves, state, exe='', key=''):
    (saves / state).mkdir(exist_ok=True)
    (saves / f'{state}.json').write_text(json.dumps({'exe': exe, 'key': key}), encoding='utf-8')


class Makers(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.saves = Path(self.tmp.name)
        self.s = FakeSuite()
        self.maker = unit(self.s, name='make', start='new-game', makes='st')
        self.user = unit(self.s, name='use', start='st')
        self.other = unit(self.s, name='other', start='nobody-makes')

    def test_maker_added_in_front_when_the_state_is_missing(self):
        order, missing = rs.add_makers([(self.user, 'x')], {'st': self.maker}, self.saves)
        self.assertEqual([u.name for u, _ in order], ['make', 'use'])
        self.assertEqual(missing, [])

    def test_state_there_needs_no_maker_unless_fresh(self):
        stamp(self.saves, 'st', key=self.maker.hash)
        order, _ = rs.add_makers([(self.user, 'x')], {'st': self.maker}, self.saves)
        self.assertEqual([u.name for u, _ in order], ['use'])
        order, _ = rs.add_makers([(self.user, 'x')], {'st': self.maker}, self.saves, fresh=True)
        self.assertEqual([u.name for u, _ in order], ['make', 'use'])

    def test_state_nobody_makes(self):
        _, missing = rs.add_makers([(self.other, 'x')], {'st': self.maker}, self.saves)
        self.assertEqual(missing, ['nobody-makes'])

    def test_maker_that_failed_last_time_runs_even_with_its_state_there(self):
        stamp(self.saves, 'st', key=self.maker.hash)
        order, _ = rs.add_makers([(self.maker, 'failed last time')], {'st': self.maker}, self.saves)
        self.assertEqual([u.name for u, _ in order], ['make'])

    def test_chained_hash_follows_the_first_maker(self):
        m2 = unit(self.s, name='make2', start='st', makes='st2')
        makers = {'st': self.maker, 'st2': m2}
        before = m2.hash
        rs.chain_hashes([self.s], makers)
        self.assertNotEqual(m2.hash, before)
        self.maker.hash, m2.hash, h1 = 'changed', before, m2.hash
        rs.chain_hashes([self.s], makers)
        self.assertNotEqual(m2.hash, h1)   # the first maker's inputs changed: the second state is made again

    def test_maker_picked_by_tier_is_left_out_when_its_state_is_there(self):
        stamp(self.saves, 'st', key=self.maker.hash)
        picked = [(self.maker, 'tier core'), (self.user, 'tier core')]
        order, _ = rs.add_makers(picked, {'st': self.maker}, self.saves)
        self.assertEqual([u.name for u, _ in order], ['use'])
        order, _ = rs.add_makers([(self.maker, 'named')], {'st': self.maker}, self.saves)
        self.assertEqual([u.name for u, _ in order], ['make'])

    def test_state_made_by_another_build_or_other_inputs_or_unknown(self):
        stamp(self.saves, 'st', exe='aaa', key=self.maker.hash)
        order, _ = rs.add_makers([(self.user, 'x')], {'st': self.maker}, self.saves, exe='aaa')
        self.assertEqual([u.name for u, _ in order], ['use'])
        for exe, key, why in (('bbb', self.maker.hash, 'another build'), ('aaa', 'old', 'maker changed')):
            with self.subTest(why=why):
                stamp(self.saves, 'st', exe=exe, key=key)
                order, _ = rs.add_makers([(self.user, 'x')], {'st': self.maker}, self.saves, exe='aaa')
                self.assertEqual([u.name for u, _ in order], ['make', 'use'])
                self.assertIn(why, order[0][1])

    def test_own_folder_is_used_as_it_is_and_never_made_again(self):
        (self.saves / 'st').mkdir()   # no st.json: put there by hand
        for fresh in (False, True):
            with self.subTest(fresh=fresh):
                order, _ = rs.add_makers([(self.user, 'x'), (self.maker, 'named')], {'st': self.maker}, self.saves,
                                         fresh=fresh, exe='aaa')
                self.assertEqual([u.name for u, _ in order], ['use'])

    def test_chained_states_three_deep(self):
        m2 = unit(self.s, name='make2', start='st', makes='st2')
        m3 = unit(self.s, name='make3', start='st2', makes='st3')
        top = unit(self.s, name='top', start='st3')
        makers = {'st': self.maker, 'st2': m2, 'st3': m3}
        order, _ = rs.add_makers([(top, 'x'), (self.user, 'x')], makers, self.saves)
        self.assertEqual([u.name for u, _ in order], ['make', 'make2', 'make3', 'top', 'use'])


class RunArgs(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.out = Path(self.tmp.name)

    def test_new_game_maker(self):
        u = unit(name='ng', start='new-game', makes='fresh', stop_at='save meta: commit', timeout=900,
                 env={'XCX_SAVE_META_DIR': '{run}/meta'})
        a, run = rs.run_args(u, Path('B'), self.out, None, python='py')
        self.assertEqual(run, self.out / 's-ng')
        self.assertIn('--no-save', a)
        self.assertEqual(a[a.index('--script') + 1], str(rs.NEW_GAME_SCRIPT))
        self.assertEqual(a[a.index('--keep-save') + 1], 'fresh')
        self.assertEqual(a[a.index('--state-key') + 1], u.hash)
        self.assertEqual(a[a.index('--stop-at') + 1], 'save meta: commit')
        self.assertIn(f'XCX_SAVE_META_DIR={run}/meta', a)
        self.assertEqual(Path(a[a.index('--ini') + 1]).read_text(encoding='utf-8'), '')   # not the build's xcx.ini
        plan = Path(a[a.index('--plan') + 1])
        self.assertEqual(plan.read_text(encoding='utf-8'), PLAN)

    def test_from_a_state(self):
        u = unit(name='u2', start='fresh', expect=['ok'], reject=['bad'], mods=True)
        a, _ = rs.run_args(u, Path('B'), self.out, Path('P'), python='py')
        self.assertEqual(a[a.index('--save') + 1], 'fresh')
        self.assertEqual(a[a.index('--profile') + 1], 'P')
        self.assertIn('--mods', a)
        self.assertEqual(a[a.index('--script') + 1], str(rs.FAST_TITLE_SCRIPT))
        self.assertEqual((a[a.index('--expect') + 1], a[a.index('--reject') + 1]), ('ok', 'bad'))


class FakeProc:
    def __init__(self, rc, polls=1):
        self.rc, self.polls = rc, polls

    def poll(self):
        self.polls -= 1
        return self.rc if self.polls < 0 else None


class Running(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        base = Path(self.tmp.name)
        self.out, self.saves, self.hist = base / 'out', base / 'saves', base / 'hist.jsonl'
        self.saves.mkdir()
        self.s = FakeSuite()
        self.maker = unit(self.s, name='make', start='new-game', makes='st')
        self.user = unit(self.s, name='use', start='st')
        self.plain = unit(self.s, name='plain')
        self.started = []
        rs.time.sleep, self._sleep = (lambda s: None), rs.time.sleep
        self.addCleanup(setattr, rs.time, 'sleep', self._sleep)

    def runner(self, codes, jobs=1):
        def launch(args, log):
            tag = args[args.index('--tag') + 1]
            self.started.append(tag)
            if tag == 's-make' and codes.get(tag) == 0:
                (self.saves / 'st').mkdir(exist_ok=True)
            return FakeProc(codes.get(tag, 0))
        return rs.Runner(Path('B'), self.out, None, jobs, saves=self.saves, history=self.hist, launch=launch)

    def test_child_gets_no_test_keys_from_the_shell(self):
        seen = {}

        class P:
            def poll(self):
                return 0
        def popen(args, **kw):
            seen.update(kw['env'])
            return P()
        old = rs.subprocess.Popen
        rs.subprocess.Popen = popen
        self.addCleanup(setattr, rs.subprocess, 'Popen', old)
        with unittest.mock.patch.dict(rs.os.environ, {'XCX_WEATHER': 'clear', 'XCX_MAX_RUNS': '2'}):
            r = rs.Runner(Path('B'), self.out, None, 1, saves=self.saves, history=self.hist)
            self.out.mkdir(parents=True, exist_ok=True)
            r._launch(['x'], self.out / 'log.txt')._log_file.close()
        self.assertNotIn('XCX_WEATHER', seen)
        self.assertEqual((seen['XCX_MAX_RUNS'], seen['PYTHONIOENCODING']), ('2', 'utf-8'))

    def order(self):
        return [(self.maker, ''), (self.user, ''), (self.plain, '')]

    def test_failed_maker_skips_its_users(self):
        r = self.runner({'s-make': 1})
        res = r.run(self.order(), progress=lambda m: None)
        self.assertEqual({k: v['result'] for k, v in res.items()}, {'s/make': 'fail', 's/use': 'skip', 's/plain': 'pass'})
        self.assertNotIn('s-use', self.started)
        self.assertIn('was not made', res['s/use']['note'])

    def test_user_waits_for_its_maker_even_with_free_slots(self):
        r = self.runner({'s-make': 0}, jobs=3)
        res = r.run(self.order(), progress=lambda m: None)
        self.assertTrue(all(v['result'] == 'pass' for v in res.values()))
        self.assertLess(self.started.index('s-make'), self.started.index('s-use'))
        self.assertEqual(self.started[:2], ['s-make', 's-plain'])   # plain needs nothing: it starts at once

    def test_judge_and_history(self):
        def judge(runs):
            return ['plain: the picture is black', 'something general']
        self.s.judge = judge
        r = self.runner({'s-make': 0})
        r.run(self.order(), progress=lambda m: None)
        r.judge([self.s], progress=lambda m: None)
        self.assertEqual(r.results['s/plain']['result'], 'fail')
        self.assertIn('judge: the picture is black', r.results['s/plain']['note'])
        self.assertEqual(r.results['s/make']['result'], 'fail')   # an unnamed failure lands on the first unit
        r.record('abc', 'def')
        last, passed = rs.read_history(self.hist)
        self.assertEqual(last['s/plain']['result'], 'fail')
        self.assertEqual(set(passed), {'s/use'})
        text, ok = rs.summary(r.results, self.out)
        self.assertFalse(ok)
        self.assertIn('1 of 3 passed', text)

    def test_a_state_that_can_never_come_does_not_hang(self):
        loop = unit(self.s, name='loop', start='lp', makes='lp')   # load_suites refuses this; the runner survives it
        r = self.runner({})
        res = r.run([(loop, '')], progress=lambda m: None)
        self.assertEqual(res['s/loop']['result'], 'skip')

    def test_broken_judge_fails_the_suite_not_the_run(self):
        self.s.judge = lambda runs: 1 / 0
        r = self.runner({'s-make': 0})
        r.run(self.order(), progress=lambda m: None)
        r.judge([self.s], progress=lambda m: None)
        self.assertIn('ZeroDivisionError', r.results['s/make']['note'])


def png(width, height, rows):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)
    raw = b''.join(b'\0' + r for r in rows)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


class Pictures(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def test_flat_against_busy(self):
        flat = self.dir / 'flat.png'
        flat.write_bytes(png(64, 64, [b'\0' * 192] * 64))
        busy = self.dir / 'busy.png'
        busy.write_bytes(png(64, 64, [bytes((x * 7 + y * 13) % 256 for x in range(192)) for y in range(64)]))
        self.assertLess(rs.picture_detail(flat), 4)
        self.assertGreater(rs.picture_detail(busy), 100)

    def test_not_a_png(self):
        p = self.dir / 'x.png'
        p.write_bytes(b'not a png')
        self.assertEqual(rs.picture_detail(p), 0)
        self.assertEqual(rs.picture_detail(self.dir / 'missing.png'), 0)


def filtered_png(width, height, pixels, ch=3):
    """A PNG whose rows use filters 0 to 4 in turn (other encoders filter rows; the game writes filter 0)."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xFFFFFFFF)
    out, prev = b'', bytes(width * ch)
    for y, row in enumerate(pixels):
        f = y % 5
        enc = bytearray()
        for i, v in enumerate(row):
            a = row[i - ch] if i >= ch else 0
            up = prev[i]
            c = prev[i - ch] if i >= ch else 0
            if f == 0:
                pred = 0
            elif f == 1:
                pred = a
            elif f == 2:
                pred = up
            elif f == 3:
                pred = (a + up) >> 1
            else:
                pa, pb, pc = abs(up - c), abs(a - c), abs(a + up - 2 * c)
                pred = a if pa <= pb and pa <= pc else up if pb <= pc else c
            enc.append((v - pred) & 255)
        out += bytes([f]) + bytes(enc)
        prev = row
    kind = {1: 0, 3: 2, 4: 6}[ch]
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, kind, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(out)) + chunk(b'IEND', b''))


class PicturePixels(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def test_every_filter_decodes_to_the_pixels(self):
        for ch in (1, 3, 4):
            with self.subTest(channels=ch):
                rows = [bytes((x * 31 + y * 17 + (x * y) % 7) % 256 for x in range(20 * ch)) for y in range(12)]
                f = self.dir / f'f{ch}.png'
                f.write_bytes(filtered_png(20, 12, rows, ch))
                self.assertEqual(rs.png_pixels(f), (20, 12, ch, rows))

    def test_change_of_a_moved_view_and_of_the_same_view(self):
        def scene(shift):
            return [bytes(((x + shift) * 9 + y * 5) % 256 for x in range(320) for _ in range(3)) for y in range(180)]
        a, b, c = self.dir / 'a.png', self.dir / 'b.png', self.dir / 'c.png'
        a.write_bytes(filtered_png(320, 180, scene(0)))
        b.write_bytes(filtered_png(320, 180, scene(0)))
        c.write_bytes(filtered_png(320, 180, scene(40)))
        self.assertEqual(rs.picture_change(a, b), 0)
        self.assertGreater(rs.picture_change(a, c), 8)
        self.assertIsNone(rs.picture_change(a, self.dir / 'missing.png'))

    def test_step_lines(self):
        log = ['before', 'menu: test step 1/2 one: the first', 'x', 'menu: test step 1/2 one: done: stick_center_l=none '
               'stick_center_r=none', 'menu: test step 2/2 two: the second', 'y']
        st = rs.step_lines(log)
        self.assertEqual(list(st), ['one', 'two'])
        self.assertEqual(len(st['one']), 3)
        self.assertEqual(st['two'][-1], 'y')


class OurSuites(unittest.TestCase):
    """The suites in tools/suites: their plans load, and their judges read logs as the game writes them."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        sys.path.insert(0, str(ROOT / 'tools' / 'suites'))

    def test_stick_cal_reads_a_calibration_and_a_probe(self):
        import stick_cal
        s = stick_cal.read_step([
            'menu: test step 2/10 drift-walk: x', 'menu: test hook: frame 9: Calibrate',
            'menu: stick centers calibrated over 30 samples: left 8000,0, right none (inside the deadzone)',
            'menu: test hook: calibration ended: calibrated', 'menu: test hook: Clear stick calibration shown',
            'menu: test probe back: pad 1 raw 3000,0,-20,15 shaped 2900,0,0,0',
            'menu: test step 2/10 drift-walk: done: stick_center_l=8000,0 stick_center_r=none'])
        self.assertEqual(s['cals'], [dict(end='calibrated', left='8000,0', right='none', n=30, clear='shown')])
        self.assertEqual(s['probes']['back']['lx'], 2900)
        self.assertEqual(s['done'], ('8000,0', 'none'))
        c = dict(cal=[stick_cal.cal('calibrated', '8000,0', 'none', 'shown')], probe={'back': ['lx>0', 'pad=1']},
                 final=('8000,0', 'none'))
        self.assertEqual(stick_cal.check_case('drift-walk', c, s, self.dir), [])
        c['probe'] = {'back': ['lx=0']}
        self.assertEqual(stick_cal.check_case('drift-walk', c, s, self.dir),
                         ['drift-walk: probe back: lx is 2900, not =0'])

    def test_stick_cal_clear_row_carries_over_steps(self):
        import stick_cal
        run = self.dir / 'edges'
        run.mkdir()
        log = ['input: gamepad "XCX fake pad"', 'menu: test hook: Clear stick calibration hidden']
        for n in stick_cal.UNIT_CASES['edges']:
            log.append(f'menu: test step 1/1 {n}: x')
            if n == 'edge-nopad':   # no Clear line in this step: it stays hidden from before
                log += ['menu: test hook: frame 1: Calibrate', 'menu: test hook: calibration ended: no pad',
                        'menu: test probe back: pad 1 raw 0,0,0,0 shaped 0,0,0,0']
        (run / 'xcx.log').write_text('\n'.join(log) + '\n', encoding='utf-8')
        fails = stick_cal.judge({'edges': run})
        self.assertEqual([f for f in fails if 'edge-nopad' in f], [])
        self.assertTrue([f for f in fails if 'edge-2500' in f])   # the other steps logged nothing

    def test_stick_cal_pictures_belong_to_their_step(self):
        import stick_cal
        def scene(shift):
            return [bytes(((x + shift) * 9 + y * 5) % 256 for x in range(160) for _ in range(3)) for y in range(90)]
        still, moved = filtered_png(160, 90, scene(0)), filtered_png(160, 90, scene(30))
        # drift-walk's own pair moved; drift-camera's pair with the same label (shot later) stayed still
        (self.dir / 'menu-shot-2-drift-walk-drift-a.png').write_bytes(still)
        (self.dir / 'menu-shot-2-drift-walk-drift-b.png').write_bytes(moved)
        (self.dir / 'menu-shot-3-drift-camera-drift-a.png').write_bytes(still)
        (self.dir / 'menu-shot-3-drift-camera-drift-b.png').write_bytes(still)
        s = dict(cals=[], probes={}, rows=[], done=None)
        self.assertEqual(stick_cal.check_case('drift-walk', dict(moves=['drift']), s, self.dir), [])
        self.assertTrue(stick_cal.check_case('drift-camera', dict(moves=['drift']), s, self.dir))

    def test_value_column_geometry_line(self):
        import menu_value_column as mv
        g = mv.geom("menu: row geom XCX_ANISO: arrows yes 100.0 300.0 column 120.0 280.0 size 100 width 40.5 cut 0 "
                    "sel 1 desc 0 sub 0 label 100 80.0 90.0 0 0 value '16x'")
        self.assertEqual((g['key'], g['l'], g['r'], g['value'], g['sel']), ('XCX_ANISO', 100.0, 300.0, '16x', True))
        lines = ['menu: row geom page display'] + [
            f"menu: row geom {k}: arrows yes 100.0 300.0 column 120.0 280.0 size 100 width 40.0 cut 0 sel 0 desc 0 "
            f"sub 0 label 100 80.0 90.0 0 0 value 'v'" for k in ('A', 'B')]
        self.assertEqual([x for x in mv.check_tabs(lines) if 'display' in x], [])
        lines[2] = lines[2].replace('arrows yes 100.0', 'arrows yes 104.0')
        self.assertTrue(any('B arrows at 104.0' in x for x in mv.check_tabs(lines)))

    def test_crash_report_judge(self):
        import crash_report
        run = self.dir / 'freeze'
        run.mkdir()
        lines = ['Kind: freeze', 'FREEZE: no frame presented for 16 s', '  thread 0x1 (main)', '    pc a', '    lr b',
                 '  thread 0x2 (render)'] + [f' host {i} (thread {i})' for i in range(3)] + \
                [f'  host frame  {i}: x' for i in range(3)] + ['The last lines of the log before the report:'] + \
                ['[host] line'] * 40 + ['Recovered after 26 s']
        (run / 'crash.txt').write_text('\n'.join(lines) + '\n', encoding='utf-8')
        self.assertEqual(crash_report.judge({'freeze': run}), [])
        (run / 'crash.txt').write_text('\n'.join(lines[:-1]) + '\nRecovered after 5 s\n', encoding='utf-8')
        self.assertEqual(crash_report.judge({'freeze': run}),
                         ['freeze: recovered after 5 s, expected 24 to 30 (a 25 s freeze)'])


if __name__ == '__main__':
    unittest.main()
