"""Run test suites: lists of test plans run through tools/run_game.py, each checked by its log and by the suite's
judge, with the start states they need made on the way (docs/testing.md "Suites").

    python tools/run_suite.py build/upd                       # every suite's smoke and core units
    python tools/run_suite.py build/upd smoke                 # one suite
    python tools/run_suite.py build/upd --changed origin/master --dry-run   # what a change needs, and why
    python tools/run_suite.py --list

A suite is a Python file in tools/suites/ (not starting with _) with a list UNITS of dicts and, optionally, a function
judge(runs) for checks that read more than one log line (docs/testing.md has the fields). A unit names its start
state: none (the profile as it is), "new-game" (a profile copy with no saves) or a folder of build/save-backup that
a unit with `makes` produces when it is missing or was made by another build or other inputs. Results go to build/test-runs/suites/<time>/ and a line per unit to
build/test-runs/suite-history.jsonl, which --changed reads. No game files; Windows and Linux.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import sys
import time
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import run_game as rg  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / 'tools'
SUITES = TOOLS / 'suites'
SAVES = ROOT / 'build' / 'save-backup'
RUNS = ROOT / 'build' / 'test-runs'
HISTORY = RUNS / 'suite-history.jsonl'
RUN_GAME = TOOLS / 'run_game.py'
NEW_GAME = 'new-game'
NEW_GAME_SCRIPT = TOOLS / 'input' / 'new_game.txt'
TIERS = ('smoke', 'core', 'matrix')
NAME = re.compile(r'[A-Za-z0-9]([A-Za-z0-9_-]*[A-Za-z0-9])?')   # suite, unit and state names: parts of a run tag
FIELDS = {'name', 'plan', 'start', 'makes', 'tier', 'tags', 'expect', 'reject', 'env', 'stop_at', 'timeout', 'script',
          'mods', 'ini', 'about'}
# code that every unit depends on: a change there runs each picked suite's smoke units
SHARED = re.compile(r'^(runtime|recomp|tools/run_game\.py|tools/run_suite\.py|tools/input/)')
FAST_TITLE_SCRIPT = TOOLS / 'input' / 'load_save_fast.txt'


def good_name(name):
    """A suite, unit or state name: a part of a run tag (run_game.py's rule, without dots)."""
    return isinstance(name, str) and bool(NAME.fullmatch(name)) and rg.good_tag(name)


class SuiteError(Exception):
    pass


# --- suites -----------------------------------------------------------------------------------------------------

class Unit:
    def __init__(self, suite, d):
        bad = set(d) - FIELDS
        if bad:
            raise SuiteError(f'{suite.name}: unit {d.get("name")!r}: unknown field(s) {", ".join(sorted(bad))}')
        self.suite = suite
        self.name = d.get('name') or ''
        if not good_name(self.name):
            raise SuiteError(f'{suite.name}: unit name {self.name!r}: letters, digits, "-" and "_" (not a Windows '
                             'device name such as con)')
        self.id = f'{suite.name}/{self.name}'
        self.tag = f'{suite.name}-{self.name}'
        self.about = d.get('about', '')
        self.plan = d.get('plan')
        if not isinstance(self.plan, str) or not self.plan.strip():
            raise SuiteError(f'{self.id}: plan is required (the plan text, or a file under the repository)')
        if '\n' not in self.plan:   # a file name; inline plans have more than one line
            path = ROOT / self.plan
            if not path.is_file():
                raise SuiteError(f'{self.id}: plan file {self.plan} not found')
            self.plan_file = path
        else:
            self.plan_file = None
        self.start = d.get('start')
        self.makes = d.get('makes')
        for what, v in (('start', self.start), ('makes', self.makes)):
            if v is not None and not good_name(v):
                raise SuiteError(f'{self.id}: {what} {v!r}: letters, digits, "-" and "_" (not a Windows device name)')
        if self.makes == NEW_GAME:
            raise SuiteError(f'{self.id}: makes {NEW_GAME!r}: that name is the empty profile, not a state')
        self.tier = d.get('tier', 'core')
        if self.tier not in TIERS:
            raise SuiteError(f'{self.id}: tier {self.tier!r}: one of {", ".join(TIERS)}')
        try:
            self.tags = re.compile(d['tags']) if d.get('tags') else None
            self.expect = [re.compile(p) for p in d.get('expect', [])]
            self.reject = [re.compile(p) for p in d.get('reject', [])]
            self.stop_at = re.compile(d['stop_at']) if d.get('stop_at') else None
        except re.error as e:
            raise SuiteError(f'{self.id}: regex {e.pattern!r}: {e}') from None
        self.env = dict(d.get('env', {}))
        for k in self.env:
            if not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_]*', k):
                raise SuiteError(f'{self.id}: env key {k!r}')
        self.timeout = d.get('timeout')
        self.script = d.get('script')
        if self.script and not (ROOT / self.script).is_file():
            raise SuiteError(f'{self.id}: script {self.script} not found')
        self.mods = bool(d.get('mods', False))
        self.hash = getattr(suite, 'hash', '')   # Suite replaces it with one that covers the files the unit names
        self.ini = d.get('ini')   # a settings file under the repository; default: none (every setting at its default)
        if self.ini and not (ROOT / self.ini).is_file():
            raise SuiteError(f'{self.id}: ini {self.ini} not found')


def script_of(unit):
    """The input script a unit runs with: its own, else new_game.txt for a new game, else the fast title script into
    the first save."""
    if unit.script:
        return ROOT / unit.script
    return NEW_GAME_SCRIPT if unit.start == NEW_GAME else FAST_TITLE_SCRIPT


class Suite:
    def __init__(self, path):
        self.path = path
        self.name = path.stem
        if not good_name(self.name):
            raise SuiteError(f'{path.name}: a suite file name is letters, digits, "-" and "_"')
        spec = importlib.util.spec_from_file_location(f'suite_{self.name}', path)
        mod = importlib.util.module_from_spec(spec)
        try:
            spec.loader.exec_module(mod)
        except Exception as e:   # a suite with a syntax error must not stop the others from being listed
            raise SuiteError(f'{path.name}: {type(e).__name__}: {e}') from None
        units = getattr(mod, 'UNITS', None)
        if not isinstance(units, list) or not units:
            raise SuiteError(f'{path.name}: no UNITS list')
        self.doc = (mod.__doc__ or '').strip().splitlines()[0] if mod.__doc__ else ''
        self.units = [Unit(self, d) for d in units]
        names = [u.name.lower() for u in self.units]   # run folders: one folder on Windows for a and A
        dup = {n for n in names if names.count(n) > 1}
        if dup:
            raise SuiteError(f'{path.name}: unit names used twice: {", ".join(sorted(dup))}')
        self.judge = getattr(mod, 'judge', None)
        self.hash = hashlib.sha1(path.read_bytes()).hexdigest()[:12]
        for u in self.units:   # a unit's own hash: its suite file and the files it runs with
            h = hashlib.sha1(self.hash.encode())
            for f in (u.plan_file, script_of(u), ROOT / u.ini if u.ini else None):
                if f:
                    h.update(f.read_bytes())
            u.hash = h.hexdigest()[:12]


def chain_hashes(suites, makers):
    """Fold the hash of the maker of a unit's start state into the unit's own hash (through the whole chain), so a
    state made from another state is made again when that one's maker changed."""
    done = {}

    def full(u, depth=0):
        if u.id in done:
            return done[u.id]
        m = makers.get(u.start) if u.start else None
        h = u.hash
        if m is not None and m is not u and depth <= len(makers):   # a circle is refused afterwards
            h = hashlib.sha1((u.hash + full(m, depth + 1)).encode()).hexdigest()[:12]
        done[u.id] = h
        return h

    for s in suites:
        for u in s.units:
            full(u)
    for s in suites:
        for u in s.units:
            u.hash = done[u.id]


def load_suites(folder=SUITES):
    suites, errors = [], []
    for path in sorted(folder.glob('*.py')):
        if path.name.startswith('_'):
            continue
        try:
            suites.append(Suite(path))
        except SuiteError as e:
            errors.append(str(e))
    makers, folded = {}, {}
    for s in suites:
        for u in s.units:
            if u.makes:
                other = folded.get(u.makes.lower())   # one folder on Windows for Fresh and fresh
                if other:
                    errors.append(f'{u.id}: makes {u.makes!r}, which {other.id} makes too')
                    continue
                makers[u.makes] = folded[u.makes.lower()] = u
    chain_hashes(suites, makers)
    for state, m in makers.items():   # a maker that, through the states it starts from, needs its own state
        seen, u = [state], m
        while u is not None and u.start and u.start != NEW_GAME:
            if u.start in seen:
                errors.append(f'{m.id}: its start states go round in a circle: {" <- ".join(seen + [u.start])}')
                break
            seen.append(u.start)
            u = makers.get(u.start)
    return suites, makers, errors


# --- picking ----------------------------------------------------------------------------------------------------

def read_history(path=HISTORY):
    """The newest result of each unit id: {id: {'result', 'suite_hash', 'time', ...}}, and the newest pass of each."""
    last, passed = {}, {}
    if path.is_file():
        for ln in path.read_text(encoding='utf-8', errors='replace').splitlines():
            try:
                r = json.loads(ln)
            except ValueError:
                continue
            uid = r.get('unit')
            if not uid:
                continue
            last[uid] = r
            if r.get('result') == 'pass':
                passed[uid] = r
    return last, passed


def diff_text(ref):
    """The change since `ref` (committed and not) as text a unit's tags are matched against: a `file <path>` line per
    file, then its added and removed lines. Returns (text, paths)."""
    try:
        out = subprocess.run(['git', 'diff', '--unified=0', '--no-color', '--src-prefix=a/', '--dst-prefix=b/', ref,
                              '--'], cwd=ROOT, capture_output=True, text=True, encoding='utf-8', errors='replace')
    except OSError as e:
        raise SuiteError(f'--changed {ref}: git could not be run: {e}') from None
    if out.returncode != 0:
        raise SuiteError(f'--changed {ref}: git diff failed: {out.stderr.strip()[:200]}')
    lines, paths = [], []
    for ln in out.stdout.splitlines():
        if ln.startswith('+++ ') or ln.startswith('--- '):
            path = ln[6:] if ln[4:6] in ('a/', 'b/') else None
            if path and ln.startswith('+++') and path not in paths:
                paths.append(path)
                lines.append(f'file {path}')
            elif path and ln.startswith('---') and path not in paths:   # a deleted file
                paths.append(path)
                lines.append(f'file {path}')
        elif ln[:1] in '+-' and not ln.startswith('diff '):
            lines.append(ln[1:])
    untracked = subprocess.run(['git', 'ls-files', '-z', '--others', '--exclude-standard'], cwd=ROOT,
                               capture_output=True, text=True, encoding='utf-8', errors='replace').stdout.split('\0')
    for path in untracked:
        if path and path not in paths:
            paths.append(path)
            lines.append(f'file {path}')
    return '\n'.join(lines), paths


def in_tier(unit, tier):
    return {'smoke': ('smoke',), 'core': ('smoke', 'core'), 'all': TIERS}[tier].__contains__(unit.tier)


def pick(suites, tier, changed=None, history=({}, {}), units=(), whole=None):
    """The units to run, each with why: [(unit, reason)]. `units` are unit ids named on the command line (run
    whatever their tier); `whole` the suites whose units are picked by tier (None: every suite). Without `changed`
    every unit of the tier runs; with it (diff text, paths) a unit runs when its tags match the change, when it failed
    or never passed, when it or the files it names changed since its last pass, or (smoke units) when shared code
    changed."""
    last, passed = history
    picked = []
    for s in suites:
        for u in s.units:
            if u.id in units:
                picked.append((u, 'named'))
                continue
            if (whole is not None and s.name not in whole) or not in_tier(u, tier):
                continue
            if changed is None:
                picked.append((u, f'tier {tier}'))
                continue
            text, paths = changed
            prev, ok = last.get(u.id), passed.get(u.id)
            if prev and prev.get('result') != 'pass':
                picked.append((u, 'failed last time'))
            elif not ok:
                picked.append((u, 'no pass recorded'))
            elif ok.get('unit_hash') != u.hash:
                picked.append((u, 'it changed since its last pass'))
            elif u.tags and u.tags.search(text):
                m = u.tags.search(text)
                picked.append((u, f'tags match the change: {m.group(0)[:60]!r}'))
            elif u.tier == 'smoke' and any(SHARED.match(p) for p in paths):
                picked.append((u, 'smoke, and shared code changed'))
    return picked


def state_stamp(saves, state):
    """What made a start state, from the <state>.json run_game.py writes beside it ({'exe', 'key', ...}), or {}."""
    try:
        stamp = json.loads((saves / f'{state}.json').read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return {}
    return stamp if isinstance(stamp, dict) else {}


def own_folder(saves, state):
    """True for a state folder that run_game.py --keep-save did not make (no <state>.json beside it): someone's own,
    which is used as it is and never made again (run_game.py refuses to replace it)."""
    return (saves / state).is_dir() and not (saves / f'{state}.json').is_file()


def stale(saves, state, exe, key=''):
    """Why a start state has to be made (again), or '' when it can be used: missing, made by another build (exe),
    or by other inputs (key: the maker's unit hash). A folder of one's own (own_folder) is used as it is."""
    if not (saves / state).is_dir():
        return 'missing'
    if own_folder(saves, state):
        return ''
    stamp = state_stamp(saves, state)
    if exe and stamp.get('exe') != exe:
        return f'made by another build ({stamp.get("exe") or "unknown"})'
    if key and stamp.get('key') != key:
        return 'its maker changed since'
    return ''


def add_makers(picked, makers, saves=SAVES, fresh=False, exe=''):
    """Run order: the makers of the start states the picked units need first (a state's own maker before the
    makers that start from it), each only when its state is missing, made by another build, or with fresh; a maker
    that was picked by tier but whose state is fine is left out (named on the command line, it runs). Returns the
    order and the states nobody makes."""
    order, missing, have = [], [], set()

    def need(state, why, depth=0):
        if not state or state == NEW_GAME or depth > len(makers):
            return
        m = makers.get(state)
        if m is None:
            if not (saves / state).is_dir() and state not in missing:
                missing.append(state)
            return
        reason = 'fresh' if fresh and not own_folder(saves, state) else stale(saves, state, exe, m.hash)
        if not reason or m.id in have:
            return
        need(m.start, f'makes {m.start}, which {m.id} starts from', depth + 1)
        if m.id not in have:
            order.append((m, f'{why} ({reason})'))
            have.add(m.id)

    for u, why in picked:
        if u.makes and own_folder(saves, u.makes):
            continue   # a folder of one's own under that name: used as it is, never replaced
        if u.makes and why.startswith('tier') and not fresh and not stale(saves, u.makes, exe, u.hash):
            continue   # picked only by tier, and its state is there: the units that need it use it
        need(u.start, f'makes {u.start}, which {u.id} starts from')
        if u.id not in have:
            order.append((u, why))
            have.add(u.id)
    return order, missing


# --- running ----------------------------------------------------------------------------------------------------

def run_args(unit, exe_dir, out, profile, python=sys.executable):
    """The run_game.py command for one unit, and its run folder."""
    run = out / unit.tag
    if unit.plan_file:
        plan = unit.plan_file
    else:
        plan = out / 'plans' / f'{unit.tag}.txt'
        plan.parent.mkdir(parents=True, exist_ok=True)
        plan.write_text(unit.plan.strip('\n') + '\n', encoding='utf-8')
    a = [python, str(RUN_GAME), str(exe_dir), '--plan', str(plan), '--tag', unit.tag, '--out', str(run)]
    if unit.ini:
        a += ['--ini', str(ROOT / unit.ini)]
    else:   # not the build's own xcx.ini: a suite gives the same result whatever the player has set
        default = out / 'default.ini'
        if not default.is_file():
            default.write_text('', encoding='utf-8')
        a += ['--ini', str(default)]
    if profile:
        a += ['--profile', str(profile)]
    if unit.start == NEW_GAME:
        a.append('--no-save')
    elif unit.start:
        a += ['--save', unit.start]
    a += ['--script', str(script_of(unit))]
    if unit.makes:
        a += ['--keep-save', unit.makes, '--state-key', unit.hash]
    if unit.stop_at:
        a += ['--stop-at', unit.stop_at.pattern]
    if unit.timeout:
        a += ['--timeout', str(unit.timeout)]
    if unit.mods:
        a.append('--mods')
    for p in unit.expect:
        a += ['--expect', p.pattern]
    for p in unit.reject:
        a += ['--reject', p.pattern]
    for k, v in unit.env.items():
        a += ['--env', f'{k}={str(v).replace("{run}", str(run))}']
    return a, run


def git_commit():
    try:
        r = subprocess.run(['git', 'rev-parse', '--short=12', 'HEAD'], cwd=ROOT, capture_output=True, text=True)
    except OSError:   # no git: the history just has no commit
        return ''
    return r.stdout.strip() if r.returncode == 0 else ''


class Runner:
    """Starts the picked units through run_game.py, up to `jobs` at once, a unit only once the start state it names
    is there, and records each result."""

    def __init__(self, exe_dir, out, profile, jobs, saves=SAVES, history=HISTORY, launch=None):
        self.exe_dir, self.out, self.profile, self.jobs = exe_dir, out, profile, jobs
        self.saves, self.history = saves, history
        self.launch = launch or self._launch
        self.results = {}   # unit id -> dict(result, seconds, note, run)

    def _launch(self, args, log):
        f = open(log, 'w', encoding='utf-8', errors='replace')
        # the test keys come from the unit alone, not from the shell (XCX_MAX_RUNS is run_game.py's own); output in
        # UTF-8 whatever the console's code page
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith('XCX_') or k.upper() == 'XCX_MAX_RUNS'}
        env['PYTHONIOENCODING'] = 'utf-8'
        p = subprocess.Popen(args, stdout=f, stderr=subprocess.STDOUT, cwd=ROOT, env=env)
        p._log_file = f
        return p

    def state_ready(self, unit, made_by):
        """True when the unit can start, False when it never can (its start state's maker failed), None to wait."""
        if not unit.start or unit.start == NEW_GAME:
            return True
        m = made_by.get(unit.start)
        if m is not None:
            r = self.results.get(m.id)
            if r is None:
                return None
            return r['result'] == 'pass'
        return (self.saves / unit.start).is_dir()

    def run(self, order, progress=print):
        pending = [u for u, _ in order]
        made_by = {u.makes: u for u in pending if u.makes}
        running = {}   # unit id -> (unit, proc, started)
        self.out.mkdir(parents=True, exist_ok=True)
        while pending or running:
            for u in list(pending):
                if len(running) >= self.jobs:
                    break
                ok = self.state_ready(u, made_by)
                if ok is None:
                    continue
                pending.remove(u)
                if not ok:
                    why = (f'its start state {u.start} was not made ({made_by[u.start].id} failed)'
                           if u.start in made_by else f'no start state {u.start} in {self.saves}')
                    self.finish(u, 'skip', 0.0, why, None)
                    progress(f'skip {u.id}: {why}')
                    continue
                args, run = run_args(u, self.exe_dir, self.out, self.profile)
                progress(f'start {u.id}' + (f' (from {u.start})' if u.start else ''))
                running[u.id] = (u, self.launch(args, self.out / f'{u.tag}.runner.txt'), time.time(), run)
            for uid, (u, p, t0, run) in list(running.items()):
                rc = p.poll()
                if rc is None:
                    continue
                f = getattr(p, '_log_file', None)
                if f:
                    f.close()
                del running[uid]
                secs = time.time() - t0
                note = {0: '', 1: 'a log check failed', 124: 'timed out'}.get(rc, f'exit code {rc}')
                self.finish(u, 'pass' if rc == 0 else 'fail', secs, note, run)
                progress(f'{"pass" if rc == 0 else "FAIL"} {u.id} ({secs:.0f} s){": " + note if note else ""}')
            if pending and not running and all(self.state_ready(u, made_by) is None for u in pending):
                for u in pending:   # nothing runs and nothing can start: never wait for ever
                    self.finish(u, 'skip', 0.0, f'its start state {u.start} can never be made in this run', None)
                    progress(f'skip {u.id}: its start state {u.start} can never be made in this run')
                pending = []
            if running or pending:
                time.sleep(0.5)
        return self.results

    def finish(self, unit, result, secs, note, run):
        self.results[unit.id] = {'unit': unit, 'result': result, 'seconds': secs, 'note': note, 'run': run}

    def judge(self, suites, progress=print):
        """Each suite's judge over the folders of its units that ran; a failure it names fails that unit (or, when it
        names none, the suite's first unit that ran)."""
        for s in suites:
            if not s.judge:
                continue
            runs = {r['unit'].name: r['run'] for r in self.results.values()
                    if r['unit'].suite is s and r['run'] is not None and r['result'] == 'pass'}
            if not runs:
                continue
            try:
                fails = [str(m) for m in (s.judge(runs) or [])]
            except Exception as e:   # a broken judge fails the suite instead of ending the whole run
                fails = [f'the judge raised {type(e).__name__}: {e}']
            for msg in fails:
                name, _, text = msg.partition(': ') if msg.split(': ', 1)[0] in runs else ('', '', msg)
                target = name or next(iter(runs))
                r = self.results[f'{s.name}/{target}']
                r['result'] = 'fail'
                r['note'] = '; '.join(x for x in (r['note'], f'judge: {text}') if x)
                progress(f'FAIL {s.name}/{target}: judge: {text}')

    def record(self, commit, exe):
        self.history.parent.mkdir(parents=True, exist_ok=True)
        now = time.strftime('%Y-%m-%dT%H:%M:%S')
        with open(self.history, 'a', encoding='utf-8') as f:
            for r in self.results.values():
                if r['result'] == 'skip':
                    continue
                f.write(json.dumps({'time': now, 'unit': r['unit'].id, 'result': r['result'],
                                    'seconds': round(r['seconds'], 1), 'unit_hash': r['unit'].hash,
                                    'commit': commit, 'exe': exe, 'note': r['note']}) + '\n')


def summary(results, out):
    rows = [('unit', 'result', 'seconds', 'note')]
    for r in results.values():
        rows.append((r['unit'].id, r['result'].upper() if r['result'] != 'pass' else 'pass',
                     f'{r["seconds"]:.0f}', r['note']))
    w = [max(len(row[i]) for row in rows) for i in range(3)]
    text = '\n'.join(f'{a:<{w[0]}}  {b:<{w[1]}}  {c:>{w[2]}}  {d}'.rstrip() for a, b, c, d in rows)
    n = len(results)
    ok = sum(r['result'] == 'pass' for r in results.values())
    text += f'\n\n{ok} of {n} passed'
    (out / 'summary.txt').write_text(text + '\n', encoding='utf-8')
    return text, ok == n


# --- judge helpers (suites import these) ------------------------------------------------------------------------

def log_lines(run):
    """The lines of a unit's game log."""
    p = Path(run) / 'xcx.log'
    return p.read_text(encoding='utf-8', errors='replace').splitlines() if p.is_file() else []


def picture_detail(path):
    """How much a PNG shows: the number of distinct byte values in its pixel rows, sampled (a black or flat picture
    gives a handful, a scene well over 100). 0 for a file that is not a readable PNG."""
    try:
        data = Path(path).read_bytes()
    except OSError:
        return 0
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        return 0
    pos, idat = 8, []
    while pos + 8 <= len(data):
        n = int.from_bytes(data[pos:pos + 4], 'big')
        kind = data[pos + 4:pos + 8]
        if kind == b'IDAT':
            idat.append(data[pos + 8:pos + 8 + n])
        pos += 12 + n
    try:
        raw = zlib.decompress(b''.join(idat))
    except zlib.error:
        return 0
    return len(set(raw[::7]))


STEP = re.compile(r'menu: test step \d+/\d+ (\S+): (done: .*|.*)$')


def step_lines(lines):
    """A plan's log cut by its steps: {step name: the lines from its `step` line up to the next one}, in plan order.
    The `done:` line that ends a step (stick rows) stays with it."""
    out, cur = {}, None
    for ln in lines:
        m = STEP.search(ln)
        if m and not m.group(2).startswith('done: '):
            cur = m.group(1)
            out.setdefault(cur, [])
        if cur is not None:
            out[cur].append(ln)
    return out


def png_pixels(path):
    """A PNG's pixels as (width, height, channels, rows of bytes) for 8-bit gray, RGB or RGBA without interlacing (the
    game writes 8-bit RGBA, runtime/boot.c; any row filter is read); None for anything else."""
    try:
        data = Path(path).read_bytes()
    except OSError:
        return None
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        return None
    pos, idat, head = 8, [], None
    while pos + 8 <= len(data):
        n = int.from_bytes(data[pos:pos + 4], 'big')
        kind, body = data[pos + 4:pos + 8], data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            head = body
        elif kind == b'IDAT':
            idat.append(body)
        pos += 12 + n
    if not head or len(head) != 13 or head[8] != 8 or head[12] or head[9] not in (0, 2, 6):
        return None
    w, h = int.from_bytes(head[0:4], 'big'), int.from_bytes(head[4:8], 'big')
    ch = {0: 1, 2: 3, 6: 4}[head[9]]
    try:
        raw = zlib.decompress(b''.join(idat))
    except zlib.error:
        return None
    stride, rows, prev = w * ch, [], bytearray(w * ch)
    if len(raw) < h * (stride + 1):
        return None
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if f > 4:
            return None
        if f == 0:   # the game's own pictures: no filter, the row as it is
            rows.append(bytes(line))
            prev = line
            continue
        for i in range(stride):
            a = line[i - ch] if i >= ch else 0
            up = prev[i]
            c = prev[i - ch] if i >= ch else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + up) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + up) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(up - c), abs(a - c), abs(a + up - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else up if pb <= pc else c)) & 255
        rows.append(bytes(line))
        prev = line
    return w, h, ch, rows


def picture_luma(path, w=160, h=90):
    """A picture shrunk to w x h block averages of brightness (0 to 255), row by row; None when it is not readable."""
    px = png_pixels(path)
    if not px:
        return None
    pw, ph, ch, rows = px
    sums, counts = [0.0] * (w * h), [0] * (w * h)
    for y in range(ph):
        line, by = rows[y], y * h // ph * w
        for x in range(pw):
            i = x * ch
            v = line[i] if ch == 1 else 0.299 * line[i] + 0.587 * line[i + 1] + 0.114 * line[i + 2]
            k = by + x * w // pw
            sums[k] += v
            counts[k] += 1
    return [s / c if c else 0.0 for s, c in zip(sums, counts)]


def picture_change(a, b, w=160, h=90):
    """How far two pictures differ: the mean change of brightness (0 to 255) between them shrunk to w x h, leaving out
    the top 12 % (the plan's test box, the clock) and the bottom 8 % (button hints). A view that moves gives about 10
    and more; the same view twice gives a few at most (grass sway). None when either picture is not readable."""
    la, lb = picture_luma(a, w, h), picture_luma(b, w, h)
    if la is None or lb is None:
        return None
    y0, y1 = int(h * 0.12), int(h * 0.92)
    d = [abs(la[y * w + x] - lb[y * w + x]) for y in range(y0, y1) for x in range(w)]
    return sum(d) / len(d)


# --- main -------------------------------------------------------------------------------------------------------

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('exe_dir', type=Path, nargs='?',
                    help='build directory holding xcx.exe (xcx on Linux); required but with --list')
    ap.add_argument('names', nargs='*', help='suites, or units as <suite>/<unit>, to run (default: every suite)')
    ap.add_argument('--tier', choices=('smoke', 'core', 'all'), default='core',
                    help='smoke: the cheap proofs only; core (default): smoke and core units; all: matrix units too')
    ap.add_argument('--changed', metavar='REF',
                    help='only the units the change since REF needs (tags, failed or never passed, suite changed)')
    ap.add_argument('--dry-run', action='store_true', help='print the units that would run, and why; run nothing')
    ap.add_argument('--list', action='store_true', help='list the suites and their units')
    ap.add_argument('--fresh', action='store_true', help='make the start states again even when they are there')
    ap.add_argument('--jobs', type=int, default=1,
                    help='units at once (default 1; run_game.py caps it at XCX_MAX_RUNS, default 3)')
    ap.add_argument('--profile', type=Path, help='the profile run_game.py copies (default build/profile)')
    ap.add_argument('--out', type=Path, help='the results folder (default build/test-runs/suites/<time>)')
    a = ap.parse_intermixed_args(argv)   # options may sit between the build directory and the names

    suites, makers, errors = load_suites()
    for e in errors:
        print(f'run_suite: {e}', file=sys.stderr)
    if a.list:
        for s in suites:
            print(f'{s.name}: {s.doc}')
            for u in s.units:
                extra = ', '.join(x for x in (u.tier, f'from {u.start}' if u.start else '',
                                              f'makes {u.makes}' if u.makes else '') if x)
                print(f'  {u.name:<16} {extra:<42} {u.about}')
        return 1 if errors else 0
    if errors:
        return 2
    if a.exe_dir is None:
        ap.error('the build directory is required (all but --list)')
    if not a.exe_dir.is_dir():
        hint = ' (that is a suite: the build directory comes first)' if a.exe_dir.name in {s.name for s in suites} else ''
        ap.error(f'{a.exe_dir}: not a build directory{hint}')
    if a.jobs < 1:
        ap.error('--jobs: 1 or more')
    known = {s.name for s in suites} | {u.id for s in suites for u in s.units}
    for n in a.names:
        if n not in known:
            ap.error(f'{n!r}: no such suite or unit (--list)')
    named = set(a.names)
    # a suite name picks its units by tier; a unit id picks that unit whatever its tier
    unit_ids = {n for n in named if '/' in n}
    whole = {n for n in named if '/' not in n} if named else None
    chosen = [s for s in suites if whole is None or s.name in whole or any(i.startswith(s.name + '/') for i in unit_ids)]
    try:
        changed = diff_text(a.changed) if a.changed else None
    except SuiteError as e:
        ap.error(str(e))
    picked = pick(chosen, a.tier, changed, read_history(), units=unit_ids, whole=whole)
    exe = rg.exe_sha(a.exe_dir.resolve())
    order, missing = add_makers(picked, makers, fresh=a.fresh, exe=exe)
    for state in missing:
        print(f'run_suite: no unit makes the start state {state} and {SAVES / state} is not there', file=sys.stderr)
    for state in sorted({u.start for u, _ in picked if u.start} | {u.makes for u, _ in picked if u.makes}):
        if state != NEW_GAME and own_folder(SAVES, state):
            print(f'run_suite: {SAVES / state} was not made by a suite (no {state}.json beside it): used as it is and '
                  'never made again; move it away to have it made', file=sys.stderr)
    if a.dry_run or not order:
        for u, why in order:
            print(f'{u.id:<36} {why}')
        if not order:
            print('run_suite: nothing to run')
        return 0
    exe_dir = a.exe_dir.resolve()
    out = (a.out or RUNS / 'suites' / time.strftime('%Y%m%d-%H%M%S')).resolve()
    runner = Runner(exe_dir, out, a.profile.resolve() if a.profile else None, a.jobs)
    print(f'run_suite: {len(order)} unit(s) into {out}')
    for u, why in order:
        print(f'  {u.id:<34} {why}')
    runner.run(order)
    runner.judge(chosen)
    runner.record(git_commit(), exe)
    text, ok = summary(runner.results, out)
    print('\n' + text)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
