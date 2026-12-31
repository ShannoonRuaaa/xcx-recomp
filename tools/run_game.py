"""Run a build of the game headless on a copy of the user's profile with a backed-up save and scripted input.

The user's profile (default build/profile-upd) is never written: each run copies it to <exe dir>/prof-<tag>, swaps in the save
backup, and deletes the copy afterwards. The log records how many other xcx.exe and ninja.exe processes ran, because
timings taken next to them are not comparable.

    python tools/run_game.py build/upd --save <backup> --seconds 15 --tag idle --env XCX_TRACE=perf
    python tools/run_game.py build/upd --save <backup> --script <input.txt> --seconds 18 --tag fight --quiet \
        --env XCX_TRACE=perf,sched

<backup> is a folder of build/save-backup; --script defaults to tools/input/load_save.txt (title screen to the first
save slot), and a recording made with XCX_INPUT_RECORD replays the same way.

A test plan (docs/testing.md) runs the same way and ends the run itself after its last line:

    python tools/run_game.py build/upd --plan tools/input/plans/menu_tour.txt --fast-title \
        --expect "menu: test step 7/7 mods" --reject "plan line not understood"

With --plan the run gets the virtual gamepad (XCX_FAKE_PAD=1: the player's controllers and keyboard are ignored), a
settings file of its own (XCX_INI: a copy of xcx.ini, or --ini), no mod packages unless --mods, and a run folder
(--out, default build/test-runs/<tag>, the tag defaulting to the plan's name) that keeps the log, the plan, that
settings file and the plan's pictures. --expect and --reject check the log afterwards: the exit code is 1 when one
fails, 124 when --timeout stopped the run. Windows and Linux.

--no-save starts from a profile copy with no saves (the title offers New Game only), --keep-save <name> keeps the
run's save as the folder build/save-backup/<name> when the run passes, and --stop-at <regex> ends the run a few
seconds after a log line matches it (a run that waits for the game to do something, such as its autosave). Together
they make a save that later runs start from (--save <name>) without anyone sharing one.
"""
import argparse
import ctypes
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from ctypes import wintypes
from pathlib import Path

if os.name == 'nt':
    import msvcrt
else:
    import fcntl

ROOT = Path(__file__).resolve().parent.parent
PROFILE = ROOT / 'build' / 'profile-upd'
SAVES = ROOT / 'build' / 'save-backup'
SLOTS = ROOT / 'build' / 'run-slots'
RUNS = ROOT / 'build' / 'test-runs'
EXE = 'xcx.exe' if os.name == 'nt' else 'xcx'
GPU_LOCK = ROOT / 'build' / '.gpu-run.lock'
LOCK_OFFSET = 1 << 16   # Windows byte-range lock sits past the holder text, so other processes can still read it
MAX_RUNS = int(os.environ.get('XCX_MAX_RUNS', '3'))   # more parallel runs exhaust device memory (16 GB RX 9070)
NINJA = 'ninja.exe' if os.name == 'nt' else 'ninja'
# names a folder under build/test-runs and the exe dir: no path parts, and no trailing dot (Windows drops it)
TAG = re.compile(r'[A-Za-z0-9]([A-Za-z0-9._-]*[A-Za-z0-9_-])?')
# names Windows keeps for devices: a folder or file of that name (a run folder, a start state) can't be made there
RESERVED = re.compile(r'(?i)(con|prn|aux|nul|com[0-9]|lpt[0-9])(\..*)?')


def good_tag(name):
    return bool(TAG.fullmatch(name)) and not RESERVED.fullmatch(name) and not re.search(r'\.(new|old)-', name)
RUN_MARK = '.run_game'   # written into each run folder, so only a folder this script made is ever emptied
TIMEOUT_RC = 124   # the exit code when --timeout stopped the run, as timeout(1) has it


def count(image):
    """How many processes run that image (xcx.exe or xcx, ninja.exe or ninja): this user's on Linux, every
    session's on Windows."""
    if os.name != 'nt':
        out = subprocess.run(['pgrep', '-x', '-u', str(os.getuid()), image], capture_output=True, text=True).stdout
        return len(out.split())
    out = subprocess.run(['tasklist', '/FI', f'IMAGENAME eq {image}', '/NH'], capture_output=True, text=True).stdout
    return sum(line.lower().startswith(image) for line in out.splitlines())


def others():
    return f'{EXE} {count(EXE)}, {NINJA} {count(NINJA)}'


def busy():
    return count(EXE) + count(NINJA)


def keep_in_background(proc):
    """Push the game window behind the user's windows as soon as it appears, for builds older than
    XCX_BACKGROUND_WINDOW."""
    user32 = ctypes.windll.user32
    user32.GetWindowThreadProcessId.argtypes = (wintypes.HWND, ctypes.POINTER(wintypes.DWORD))
    user32.SetWindowPos.argtypes = (wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                    wintypes.UINT)
    found = []
    enum_proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def match(hwnd, _):
        pid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value == proc.pid and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True

    callback = enum_proc(match)
    while proc.poll() is None and not found:
        user32.EnumWindows(callback, 0)
        time.sleep(0.05)
    for hwnd in found:
        user32.SetWindowPos(hwnd, 1, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010)   # HWND_BOTTOM; NOSIZE | NOMOVE | NOACTIVATE


def take_slot():
    """Block until one of MAX_RUNS run slots is free and hold it (a locked file) until this process exits."""
    SLOTS.mkdir(parents=True, exist_ok=True)
    waiting = False
    while True:
        for i in range(MAX_RUNS):
            f = open(SLOTS / f'slot{i}.lock', 'a+b')
            if lock_now(f):
                return f
            f.close()
        if not waiting:
            print(f'run_game: all {MAX_RUNS} run slots are taken (XCX_MAX_RUNS); waiting for one', flush=True)
            waiting = True
        time.sleep(5)


def lock_now(f):
    """Lock the open file's first byte for this process without blocking; False if another process holds it."""
    try:
        if os.name == 'nt':
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        return False
    return True


def take_run_lock(name):
    """Hold a lock named after a run folder or a tag until this process exits, so two runs never share one; exits
    with a message when another run holds it."""
    SLOTS.mkdir(parents=True, exist_ok=True)
    key = name.lower() if os.name == 'nt' else name   # Windows paths ignore case
    f = open(SLOTS / f'run-{hashlib.sha1(key.encode()).hexdigest()[:16]}.lock', 'a+b')
    if not lock_now(f):
        sys.exit(f'run_game: another run is using {name}; pick another --tag or --out')
    return f


def try_lock(f):
    """Take an exclusive OS lock on the open file without blocking; False if another process holds it."""
    try:
        if os.name == 'nt':
            f.seek(LOCK_OFFSET)
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        return False
    return True


def holder_of(path):
    try:
        return path.read_text(encoding='utf-8', errors='replace').strip() or 'unknown'
    except OSError:
        return 'unknown'


def take_gpu_lock(exe_dir, poll=2.0):
    """Block until this process holds the machine-wide measured-run lock (build/.gpu-run.lock) and return the open
    file. The OS drops the lock when the process exits or dies, so a stale file never blocks. The file text names the
    holder (pid and build path) for the waiters."""
    GPU_LOCK.parent.mkdir(parents=True, exist_ok=True)
    f = open(GPU_LOCK, 'a+b')
    waiting = False
    while not try_lock(f):
        if not waiting:
            print(f'run_game: --quiet waits for the GPU run lock held by {holder_of(GPU_LOCK)}', flush=True)
            waiting = True
        time.sleep(poll)
    f.seek(0)
    f.truncate()
    f.write(f'pid {os.getpid()}, build {exe_dir}'.encode())
    f.flush()
    return f


def release_gpu_lock(f):
    if f is None:
        return
    try:
        if os.name == 'nt':
            f.seek(LOCK_OFFSET)
            msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            fcntl.flock(f.fileno(), fcntl.LOCK_UN)
    except OSError:
        pass
    f.close()


def empty_run_folder(out):
    """Delete what an earlier run left in its run folder, the marker last, so a folder that can't be emptied (a
    file still open) stays recognized as a run folder for the next try."""
    for p in out.iterdir():
        if p.name == RUN_MARK:
            continue
        try:
            if p.is_dir() and not p.is_symlink():
                shutil.rmtree(p)
            else:
                p.unlink()
        except OSError as e:
            sys.exit(f'run_game: cannot empty the run folder {out}: {e}')


SAVE_DIRS = ('save', 'save-tx', 'save-backup')   # where a profile keeps saves (and their in-flight copies)


def account_save_name(prof):
    """The save folder the game makes for the profile's account: its 16-byte id read as two little-endian 64-bit
    numbers, the second first, in hex (runtime/fs_host.c storage_init)."""
    try:
        raw = (prof / 'account.uid').read_bytes()
    except OSError as e:
        sys.exit(f'run_game: the profile has no save folder and no account to name one: {e}')
    if len(raw) != 16:
        sys.exit(f'run_game: {prof / "account.uid"} is {len(raw)} bytes, not 16')
    lo, hi = int.from_bytes(raw[:8], 'little'), int.from_bytes(raw[8:], 'little')
    return f'{hi:016x}{lo:016x}'


def profile_copy(dest, save, source=PROFILE, no_save=False):
    if dest.exists():
        shutil.rmtree(dest)
    shutil.copytree(source, dest)
    if no_save:   # the account and system files stay; the title then offers New Game only
        for d in SAVE_DIRS:
            shutil.rmtree(dest / d, ignore_errors=True)
        return
    if save:
        # a commit the source profile left half done (save-tx/new + new-ready) would be put over the swapped-in save
        # when the game starts; the game makes save-tx again
        shutil.rmtree(dest / 'save-tx', ignore_errors=True)
        root = dest / 'save'
        users = [d for d in root.iterdir() if d.is_dir()] if root.is_dir() else []
        if not users:   # a profile that never saved (only its account): the folder the game would make
            users = [root / account_save_name(dest)]
        if len(users) != 1:
            sys.exit(f'run_game: expected one save directory in {root}, found {len(users)}')
        shutil.rmtree(users[0], ignore_errors=True)
        with hold_state(save):   # never while a run puts a new copy of that state in place
            shutil.copytree(SAVES / save, users[0])


def run_save(prof):
    """The one user save folder a profile copy holds after a run, or None (none, or several)."""
    root = prof / 'save'
    users = [d for d in root.iterdir() if d.is_dir()] if root.is_dir() else []
    return users[0] if len(users) == 1 else None


def new_save(name):
    """Where this run keeps its save until it is put in place: its own folder, so two runs that make one state at
    once never write into each other's copy."""
    return SAVES / f'{name}.new-{os.getpid()}'


def exe_sha(exe_dir):
    """The first 12 hex digits of the SHA-256 of the build's exe, or '' when it can't be read."""
    h = hashlib.sha256()
    try:
        with open(Path(exe_dir) / EXE, 'rb') as f:
            for chunk in iter(lambda: f.read(1 << 20), b''):
                h.update(chunk)
    except OSError:
        return ''
    return h.hexdigest()[:12]


def keep_save(prof, name):
    """Copy the run's save next to build/save-backup/<name> as this run's own new folder (put in place by
    place_save once the run passed); returns a line for the log."""
    new = new_save(name)
    shutil.rmtree(new, ignore_errors=True)
    for old in [*SAVES.glob(f'{name}.new-*'), *SAVES.glob(f'{name}.old-*')]:   # left by a run that died midway
        try:
            if old.is_dir() and time.time() - old.stat().st_mtime > 86400:
                shutil.rmtree(old, ignore_errors=True)
        except OSError:
            pass
    src = run_save(prof)
    if src is None or not any(src.iterdir()):
        return f'run_game: --keep-save {name}: the run left no save to keep'
    try:
        SAVES.mkdir(parents=True, exist_ok=True)
        shutil.copytree(src, new)
        os.utime(new)   # copytree keeps the source's time; the leftover sweep above goes by this folder's
    except OSError as e:   # disk full, say: no half copy left, and the run fails as one that left no save
        shutil.rmtree(new, ignore_errors=True)
        return f'run_game: --keep-save {name}: the save could not be copied: {e}'
    return f'run_game: --keep-save {name}: the save copied ({sum(1 for _ in new.rglob("*"))} files)'


def place_save(name, passed, stamp=None):
    """Put a kept save in place as build/save-backup/<name> when the run passed (the older one replaced), with
    <name>.json beside it saying what made it (`stamp`), else drop it so a failed run never leaves a half-made start
    state. Returns (placed, why not). Call it holding hold_state(name). Renames only: the state is the older one or
    the new one, never half of either; a rename another program refuses (a file held open in the older state, on
    Windows) leaves the older state and its stamp as they were."""
    new, dest, info = new_save(name), SAVES / name, SAVES / f'{name}.json'
    if not new.is_dir():
        return False, 'the run left no save'
    if not passed:
        shutil.rmtree(new, ignore_errors=True)
        return False, 'not kept (the run failed)'
    old = SAVES / f'{name}.old-{os.getpid()}'
    try:
        if dest.exists():
            dest.rename(old)
    except OSError as e:
        shutil.rmtree(new, ignore_errors=True)
        return False, f'not kept: the older state could not be moved aside ({e})'
    try:
        new.rename(dest)
    except OSError as e:
        if old.exists():
            old.rename(dest)   # put the older state back where it was
        shutil.rmtree(new, ignore_errors=True)
        return False, f'not kept: the new state could not be put in place ({e})'
    info.write_text(json.dumps(stamp or {}) + '\n', encoding='utf-8')
    shutil.rmtree(old, ignore_errors=True)   # what a held file keeps here, a later run's sweep removes
    return True, ''


def watch_log(log, pattern, delay, proc, stopped, poll=0.5):
    """--stop-at: end the game `delay` seconds after a line of its log matches the pattern. Appends the line to
    `stopped`, then True once this ended the game: a game that ends by itself in the delay (a crash) keeps its own
    exit code. The log is read once more after the game ends, for a line written just before."""
    pos, rest = 0, b''
    while True:
        ended = proc.poll() is not None
        try:
            with open(log, 'rb') as f:
                f.seek(pos)
                data = f.read()
        except OSError:
            data = b''
        pos += len(data)
        lines = (rest + data).split(b'\n')
        rest = lines.pop()
        if ended and rest:   # the last line, with no line end after it
            lines.append(rest)
        for ln in lines:
            text = ln.decode('utf-8', 'replace')
            if pattern.search(text):
                stopped.append(text.strip())
                end = time.time() + delay
                while proc.poll() is None and time.time() < end:
                    time.sleep(0.1)
                if proc.poll() is None:
                    proc.kill()
                    stopped.append(True)
                return
        if ended:
            return
        time.sleep(poll)


def hold_state(name):
    """Hold the lock of a start state (build/save-backup/<name>) until the returned file is closed, waiting for it:
    a run that makes the state and runs that copy it never overlap, whichever build folder each runs from."""
    SLOTS.mkdir(parents=True, exist_ok=True)
    f = open(SLOTS / f'state-{name.lower()}.lock', 'a+b')
    waiting = False
    while not lock_now(f):
        if not waiting:
            print(f'run_game: waiting for another run that makes or copies the start state {name}', flush=True)
            waiting = True
        time.sleep(1)
    return f


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('exe_dir', type=Path, help='build directory holding xcx.exe (xcx on Linux)')
    ap.add_argument('--save', help='directory name under build/save-backup; default: the profile as it is')
    ap.add_argument('--no-save', action='store_true',
                    help='start from a profile copy with no saves: the title offers New Game only')
    ap.add_argument('--keep-save', metavar='NAME',
                    help="when the run passes, keep its save as build/save-backup/NAME (an older one is replaced)")
    ap.add_argument('--state-key', metavar='TEXT',
                    help="with --keep-save: written into the state's stamp (build/save-backup/NAME.json) beside the "
                         "exe's hash, so a caller can tell what made it (a hash of the plan that made it, say)")
    ap.add_argument('--stop-at', metavar='REGEX',
                    help='end the run --stop-delay seconds after a log line matches (the run counts as ended by its '
                         'plan); with --plan')
    ap.add_argument('--stop-delay', type=float, default=3.0,
                    help='seconds between the --stop-at line and the end of the run (default 3)')
    ap.add_argument('--script', type=Path, help='XCX_INPUT_SCRIPT (default tools/input/load_save.txt: the title screen '
                                                'to the first save slot)')
    ap.add_argument('--fast-title', action='store_true',
                    help='--script tools/input/load_save_fast.txt: into the first save as fast as the title allows')
    ap.add_argument('--seconds', type=float,
                    help='game time to run: the run ends once the world clock (game time since the save loaded) passed '
                         'this many seconds (shot is taken of that frame); without --plan, required')
    ap.add_argument('--plan', type=Path, help='a test plan (docs/testing.md): the run ends after its last line')
    ap.add_argument('--ini', type=Path, help="with --plan: the run's settings file (default: a copy of the exe "
                                             "directory's xcx.ini, or none)")
    ap.add_argument('--out', type=Path, help='with --plan: the run folder (default build/test-runs/<tag>), emptied '
                                             'first; an existing folder must be empty or an earlier run folder')
    ap.add_argument('--real-pad', action='store_true',
                    help='with --plan: no virtual gamepad; the controllers, keyboard and mouse reach the run')
    ap.add_argument('--mods', action='store_true',
                    help="with --plan: load the build's mod packages (<exe dir>/mods); by default the run has none")
    ap.add_argument('--timeout', type=float,
                    help=f'wall seconds before the game is stopped (exit code {TIMEOUT_RC}); default 1200 with --plan, '
                         'none without')
    ap.add_argument('--expect', action='append', default=[], metavar='REGEX',
                    help='a log line must match (repeatable); exit code 1 when one does not')
    ap.add_argument('--reject', action='append', default=[], metavar='REGEX',
                    help='no log line may match (repeatable); exit code 1 when one does')
    ap.add_argument('--profile', type=Path, default=PROFILE, help='the profile to copy (default build/profile-upd)')
    ap.add_argument('--tag', help='names the profile copy, the log and the run folder (default: the plan\'s file '
                                  'name, else run)')
    ap.add_argument('--shot', type=Path, help='PNG of the last frame; turns async pipeline builds off (boot.c)')
    ap.add_argument('--log', type=Path, help='default: <exe dir>/logs/<tag>.log, with --plan the run folder\'s xcx.log')
    ap.add_argument('--env', action='append', default=[], help='KEY=VALUE, repeatable')
    ap.add_argument('--quiet', action='store_true', help='wait until no other xcx.exe or ninja.exe runs (benchmarks)')
    ap.add_argument('--show', action='store_true', help='open the window on top, with sound; by default it opens behind '
                                                        'other windows (Windows only: on Linux it always opens in front), '
                                                        'muted')
    a = ap.parse_args()
    # every argument is checked before anything is deleted or a slot is taken
    if a.seconds is None and not a.plan:
        ap.error('--seconds is required without --plan')
    if not a.plan:
        for opt, given in (('--ini', a.ini), ('--out', a.out), ('--real-pad', a.real_pad), ('--mods', a.mods)):
            if given:
                ap.error(f'{opt} works only with --plan')
    for opt, v in (('--seconds', a.seconds), ('--timeout', a.timeout)):
        if v is not None and not (math.isfinite(v) and v > 0):   # float() takes nan and inf too
            ap.error(f'{opt}: a number of seconds above 0')
    if a.no_save and a.save:
        ap.error('--no-save and --save both pick the save; give one')
    if a.keep_save is not None and not good_tag(a.keep_save):
        ap.error(f'--keep-save {a.keep_save!r}: letters, digits, ".", "_" and "-", starting with a letter or digit, '
                 'not ending in "." and not a Windows device name (con, aux, ...)')
    if a.state_key is not None and a.keep_save is None:
        ap.error('--state-key works only with --keep-save')
    if a.keep_save and (SAVES / a.keep_save).exists() and not (SAVES / f'{a.keep_save}.json').is_file():
        ap.error(f'--keep-save {a.keep_save}: {SAVES / a.keep_save} was not made by --keep-save (no '
                 f'{a.keep_save}.json beside it); give another name, or move that folder away')
    if a.stop_at is not None and not a.plan:
        ap.error('--stop-at works only with --plan')
    if not (math.isfinite(a.stop_delay) and 0 <= a.stop_delay <= 600):
        ap.error('--stop-delay: seconds from 0 to 600')
    if a.fast_title and a.script:
        ap.error('--fast-title and --script both pick the input script; give one')
    a.script = a.script or ROOT / 'tools' / 'input' / ('load_save_fast.txt' if a.fast_title else 'load_save.txt')
    if a.tag is None:
        a.tag = a.plan.stem if a.plan else 'run'
        if not TAG.fullmatch(a.tag):
            ap.error(f'the plan\'s name {a.tag!r} cannot be a tag; give --tag')
    if not good_tag(a.tag):
        ap.error(f'--tag {a.tag!r}: letters, digits, ".", "_" and "-", starting and ending with a letter or digit, '
                 'not a Windows device name')
    if a.save and not (TAG.fullmatch(a.save) and (SAVES / a.save).is_dir()):
        ap.error(f'--save {a.save!r}: not a folder of {SAVES}')
    for kv in a.env:
        if '=' not in kv or kv.startswith('='):
            ap.error(f'--env {kv!r}: KEY=VALUE')
    try:
        expect = [re.compile(p) for p in a.expect]
        reject = [re.compile(p) for p in a.reject]
        stop_at = re.compile(a.stop_at) if a.stop_at is not None else None
    except re.error as e:
        ap.error(f'--expect / --reject / --stop-at {e.pattern!r}: {e}')
    for name, path in (('--plan', a.plan), ('--ini', a.ini), ('--script', a.script)):
        if path and not path.is_file():
            ap.error(f'{name} {path}: no such file')
    if os.name != 'nt' and not shutil.which('pgrep'):
        ap.error('pgrep is needed to count the running games (procps)')
    if not a.profile.is_dir():
        ap.error(f'--profile {a.profile}: no such folder')
    timeout = a.timeout if a.timeout is not None else (1200 if a.plan else None)

    exe_dir = a.exe_dir.resolve()
    if not (exe_dir / EXE).is_file() or not os.access(exe_dir / EXE, os.X_OK):
        ap.error(f'{exe_dir}: no {EXE} there that can be run')
    locks = [take_run_lock(f'tag {a.tag} in {exe_dir}')]   # the profile copy prof-<tag> is per exe dir and tag
    out = None
    if a.plan:
        out = (a.out or RUNS / a.tag).resolve()
        locks.append(take_run_lock(f'run folder {out}'))
        # read before the folder is emptied: they may be files of an earlier run there
        plan, script = a.plan.read_bytes(), a.script.read_bytes()
        src_ini = a.ini or exe_dir / 'xcx.ini'
        ini = src_ini.read_bytes() if src_ini.is_file() else b''
        if out.exists():
            if not out.is_dir() or (any(out.iterdir()) and not (out / RUN_MARK).is_file()):
                sys.exit(f'run_game: {out} is not a run folder of this script ({RUN_MARK} missing) and not empty; '
                         'pick another --out')
            empty_run_folder(out)
        out.mkdir(parents=True, exist_ok=True)
        (out / RUN_MARK).write_text('a run folder of tools/run_game.py: emptied by the next run with this --out\n',
                                    encoding='utf-8')
        (out / 'plan.txt').write_bytes(plan)
        (out / 'xcx.ini').write_bytes(ini)
        a.script = out / 'input.txt'
        a.script.write_bytes(script)
    log = (a.log or (out / 'xcx.log' if out else exe_dir / 'logs' / f'{a.tag}.log')).resolve()
    log.parent.mkdir(parents=True, exist_ok=True)
    gpu = take_gpu_lock(exe_dir) if a.quiet else None
    timed_out = False
    stopped = []
    try:
        slot = take_slot()
        if a.quiet and busy():
            print(f'run_game: --quiet waits until no other {EXE} or {NINJA} runs ({others()})', flush=True)
            while busy():
                time.sleep(10)
        prof = exe_dir / f'prof-{a.tag}'
        try:
            profile_copy(prof, a.save, a.profile, a.no_save)
        except BaseException:   # no half-made copy of the player's profile left behind
            shutil.rmtree(prof, ignore_errors=True)
            raise

        env = dict(os.environ, XCX_ASSUME_FOCUS='1', XCX_INPUT='none', XCX_INPUT_SCRIPT=str(a.script.resolve()))
        env.pop('RECOMPLAUNCHER', None)   # from a shell the launcher opened: the log would go to the player's logs folder
        if not a.show:
            env['XCX_BACKGROUND_WINDOW'] = '1'
            env['XCX_VOLUME'] = '0'
        if out:   # the test hooks (docs/testing.md)
            env.update(XCX_MENU_TEST_CAL=str(out / 'plan.txt'), XCX_MENU_TEST_DIR=str(out), XCX_INI=str(out / 'xcx.ini'))
            # XCX_INPUT=none would shut out the virtual gamepad too; with XCX_FAKE_PAD the real controllers and the
            # keyboard are ignored anyway, and with --real-pad they are what drives the run
            del env['XCX_INPUT']
            if not a.real_pad:
                env['XCX_FAKE_PAD'] = '1'
            if not a.mods:   # a plan run starts the game as a player does, which loads the mod packages in
                             # <exe dir>/mods (rt_mods_start): an empty folder instead, where the built-in mods
                             # (runtime/builtin_mods.c) are installed as at a first start, the ones off by default off
                (out / 'mods').mkdir()
                env['XCX_MOD_DIR'] = str(out / 'mods')
        for kv in a.env:
            k, _, v = kv.partition('=')
            env[k] = v
        args = [str(exe_dir / EXE), '--profile', str(prof)]
        if a.seconds is not None:
            args += ['--seconds', str(a.seconds)]
        if a.shot:
            args += ['--shot', str(a.shot.resolve())]
        try:
            with open(log, 'w', encoding='utf-8', errors='replace') as f:
                f.write(f'run_game: others running before: {others()}\n')
                f.flush()
                start = time.time()
                proc = subprocess.Popen(args, cwd=exe_dir, env=env, stdout=f, stderr=subprocess.STDOUT)
                if not a.show and os.name == 'nt':
                    threading.Thread(target=keep_in_background, args=(proc,), daemon=True).start()
                watcher = None
                if stop_at:
                    watcher = threading.Thread(target=watch_log, args=(log, stop_at, a.stop_delay, proc, stopped),
                                               daemon=True)
                    watcher.start()
                try:
                    rc = proc.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    rc = proc.wait()
                    timed_out = True
                    f.write(f'run_game: stopped after {timeout:.0f} s (--timeout)\n')
                if watcher:
                    watcher.join(timeout=5)
                if stopped[-1:] == [True] and not timed_out:   # ended on purpose: the exit code says nothing
                    f.write(f'run_game: ended {a.stop_delay:g} s after the --stop-at line: {stopped[0][:160]}\n')
                    rc = 0
                f.write(f'run_game: rc={rc} wall={time.time() - start:.0f}s; others running after: {others()}\n')
                if a.keep_save and rc == 0 and not timed_out:   # a failed run keeps nothing: no copy to make
                    f.write(keep_save(prof, a.keep_save) + '\n')
        finally:
            shutil.rmtree(prof, ignore_errors=True)
    finally:
        release_gpu_lock(gpu)
    print(f'{log}: rc={rc}' + (f', stopped after {timeout:.0f} s (--timeout)' if timed_out else ''))
    failed = check_log(log, expect, reject)
    if stop_at and not stopped and not timed_out:
        print(f'  FAIL stop-at {stop_at.pattern!r}: no log line matched')
        failed += 1
    if a.keep_save:
        passed = not (failed or timed_out or rc)
        with hold_state(a.keep_save):
            kept, why = place_save(a.keep_save, passed, {'exe': exe_sha(exe_dir), 'key': a.state_key or '', 'tag': a.tag,
                                                         'time': time.strftime('%Y-%m-%dT%H:%M:%S')})
        copy_note = next((ln.split(': ', 2)[-1] for ln in log.read_text(encoding='utf-8', errors='replace')
                          .splitlines() if ln.startswith(f'run_game: --keep-save {a.keep_save}: the save could')), '')
        print(f'  keep-save {a.keep_save}: ' + (f'kept as {SAVES / a.keep_save}' if kept else
                                                (copy_note or why)))
        if passed and not kept:
            failed += 1
    if timed_out:
        sys.exit(TIMEOUT_RC)
    if rc < 0:   # Linux: ended by signal -rc; the shell's code for that
        sys.exit(128 - rc)
    if rc >= 1 << 31:   # Windows: an NTSTATUS such as 0xC0000005, which sys.exit takes as a signed 32-bit value
        sys.exit(rc - (1 << 32))
    sys.exit(rc or (1 if failed else 0))


def check_log(log, expect, reject):
    """Prints each --expect / --reject check (compiled patterns) and returns how many failed."""
    if not expect and not reject:
        return 0
    lines = log.read_text(encoding='utf-8', errors='replace').splitlines()
    failed = 0
    for pat in expect:
        hit = next((ln for ln in lines if pat.search(ln)), None)
        print(f'  {"ok  " if hit else "FAIL"} expect {pat.pattern!r}' + (f': {hit.strip()[:160]}' if hit else ''))
        failed += hit is None
    for pat in reject:
        hit = next((ln for ln in lines if pat.search(ln)), None)
        print(f'  {"FAIL" if hit else "ok  "} reject {pat.pattern!r}' + (f': {hit.strip()[:160]}' if hit else ''))
        failed += hit is not None
    return failed


if __name__ == '__main__':
    main()
