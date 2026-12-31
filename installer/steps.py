"""The eleven setup steps of docs/installer.md: check, extract, dlc, lift, compile, mods, prepare, dlss, ffx, fsr3, cleanup.

The extraction step copies the game the player gives (installer/game_files.py) and checks it with tools/game_check.py
(the package's sibling tools/, which ships with it). Lift and compile run the bundled Python on recomp/gen.py and tools/build_game.py, whose output goes to
<temp>/logs/<step>-<tool>.log and is read for progress. No Win32 call here: the host check is a small C program built
with the bundled clang (hostcheck.c).

Install folder: exefs/, romfs/ (romfs.bin, index.json), aoc/<index>/ (the add-on content's RomFS), profile/, xcx.exe
and its DLLs, nvngx_dlss.dll (with --dlss), the FidelityFX library (with --fsr4) and licenses/, on Linux
libffx_fsr3_vk.so, romfs-index.bin, xcx_xlate.exe, xcx.ini, xcx-install.json.
Temp folder (<temp>/<dest name>-<hash>): check/ (the host check), nup/ (a .nup's ExeFS), gen/ (C), build/ (objects),
logs/ (kept by the cleanup).
"""
import hashlib
import http.client
import json
import os
import re
import shutil
import signal
import stat
import subprocess
import sys
import threading
import time
import urllib.request
from pathlib import Path

from . import extracted, game_files, ini, mod_folders, nup, whats_new
from .layout import APP_ID, EXE, FFX_LICENSE_FILE, GAME_EXE, SUPPORTED, ffx_windows, version_tag
from .shaders import (CHOICES, CLEAR_MARK, PREPARED, SEED_FILES, clear_cache, prepared_intact,  # noqa: F401
                      prepared_missing, shader_cache)
from .runner import InstallError, Step

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools'))
import game_check  # noqa: E402
from mod_support import source_files  # noqa: E402

GiB = 1 << 30
DEST_EXTRA = 4 * GiB      # beside the RomFS: shader and pipeline caches (about 2 GB), exefs, xcx.exe
TEMP_NEED = 3 * GiB       # generated C (about 0.9 GB) and objects
HOSTCHECK = Path(__file__).resolve().parent / 'hostcheck.c'
STAMP = '.install-key'
# What a launcher's buttons (recomplauncher.json, "folders") or the player may put into the install folder before the
# first install: Check lets these through, and no step deletes or replaces what is in them.
EARLY_FOLDERS = ('mods', 'logs', 'profile')
PATCHES = 'patches-upd.txt'   # recomp/: code patch sets of 2.0.0 (recomp/patches.py)
XLATE = 'xcx_xlate' + EXE   # the translator's name beside xcx.exe; runtime/gfx_shader.c starts it by this name


# ---- helpers

def file_sha256(path, progress=None):
    """SHA-256 hex of a file; progress(done, total) after each block."""
    h = hashlib.sha256()
    total = path.stat().st_size
    done = 0
    with open(path, 'rb', buffering=0) as f:
        buf = bytearray(8 << 20)
        view = memoryview(buf)
        while n := f.readinto(buf):
            h.update(view[:n])
            done += n
            if progress:
                progress(done, total)
    return h.hexdigest()


def fingerprint(*parts):
    """SHA-256 over strings and the contents of files and directory trees (a missing path counts as missing)."""
    h = hashlib.sha256()
    for p in parts:
        if isinstance(p, Path):
            if p.is_dir():
                for f in sorted(p.rglob('*')):
                    if f.is_file() and '__pycache__' not in f.parts:
                        h.update(f.relative_to(p).as_posix().encode() + b'\0' + bytes.fromhex(file_sha256(f)))
            elif p.is_file():
                h.update(p.name.encode() + b'\0' + bytes.fromhex(file_sha256(p)))
            else:
                h.update(b'missing\0' + p.name.encode())
        else:
            h.update(str(p).encode())
        h.update(b'\1')
    return h.hexdigest()


def translator_identity(xlate):
    """What runtime/gfx_shader.c puts into every shader cache key for this translator: the sha256 hex in the .id
    beside it (tools/build_xlate.py hashes the translator's sources into it), else the sha256 of the exe. Every release
    builds the translator again and its exe is not byte-identical from build to build, so the exe's hash alone would
    call an unchanged translator another one."""
    try:
        text = xlate.with_suffix('.id').read_text(encoding='ascii').strip().lower()
    except (OSError, UnicodeDecodeError):
        text = ''
    if len(text) == 64 and all(c in '0123456789abcdef' for c in text):
        return text
    return 'exe ' + file_sha256(xlate) if xlate.is_file() else ''


def exe_locked(exe):
    """A running program's exe can't be opened for writing on Windows; elsewhere (and for a missing exe) False."""
    if os.name != 'nt' or not exe.is_file():
        return False
    try:
        with open(exe, 'r+b'):
            return False
    except PermissionError:
        return True
    except OSError:
        return False


def game_running(exe):
    """Whether the game in this folder runs: on Windows its exe is locked (exe_locked); elsewhere a live process whose
    executable is this exe (/proc/<pid>/exe). A process ended by a crash leaves nothing behind, unlike a lock file."""
    if os.name == 'nt':
        return exe_locked(exe)
    proc = Path('/proc')
    if not exe.is_file() or not proc.is_dir():
        return False
    try:
        want = os.path.realpath(exe)
        pids = [p for p in os.listdir(proc) if p.isdigit()]
    except OSError:
        return False
    for pid in pids:
        try:
            path = os.readlink(proc / pid / 'exe')
        except OSError:   # gone meanwhile, or another user's
            continue
        # an exe replaced while it runs reads "<path> (deleted)"
        if path == want or path.removesuffix(' (deleted)') == want:
            return True
    return False


def writable(func, path, exc):
    """shutil.rmtree's onexc: Windows deletes no read-only file, and earlier releases copied the mark with the game's
    files. Not through a link: os.chmod follows none on Windows. A hard link is the file itself, so a romfs.bin that is
    also the player's loses the mark there too, never its contents."""
    if os.name != 'nt' or not isinstance(exc, PermissionError):
        raise exc
    os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
    func(path)


def unlock_folders(path):
    """Give the owner back the right to change each folder under path. Off Windows a file goes only from a folder that
    may be changed, and earlier releases copied a read-only folder's mode with the game's files. Follows no link."""
    for folder, _, _ in os.walk(path):
        os.chmod(folder, stat.S_IMODE(os.stat(folder).st_mode) | stat.S_IRWXU)


def remove(path):
    if path.is_junction():   # the link, not what it points at
        path.unlink()
    elif path.is_dir() and not path.is_symlink():
        try:
            shutil.rmtree(path, onexc=writable)
        except PermissionError:
            if os.name == 'nt':
                raise
            unlock_folders(path)
            shutil.rmtree(path)
    elif path.exists() or path.is_symlink():
        try:
            path.unlink()
        except PermissionError as e:
            writable(os.unlink, path, e)


def rename(src, dst):
    """os.rename, tried again for a moment: on Windows a virus scanner may hold a file just written."""
    for wait in (0.1, 0.3, 1, 2, None):
        try:
            return os.rename(src, dst)
        except PermissionError:
            if wait is None:
                raise
            time.sleep(wait)


def download(rep, step, url, size, sha256, part):
    """url into part (a .part name in the temp folder), with step's 'download' progress, checked against the pinned
    size and SHA-256. Raises OSError (a bad file too) or http.client.HTTPException: a connection cut mid-file raises
    IncompleteRead, which is not an OSError. A failure leaves no part file behind."""
    rep.progress(step, 'download', 0, size, 'bytes', force=True)
    try:
        part.parent.mkdir(parents=True, exist_ok=True)
        h, done = hashlib.sha256(), 0
        with urllib.request.urlopen(url, timeout=60) as r, open(part, 'wb') as f:
            while block := r.read(1 << 20):
                f.write(block)
                h.update(block)
                done += len(block)
                rep.progress(step, 'download', min(done, size), size, 'bytes')
        if done != size or h.hexdigest() != sha256:
            raise OSError(f'{done} bytes, SHA-256 {h.hexdigest()[:16]}, not the expected file')
    except BaseException:
        remove(part)
        raise
    return part


def replace_file(src, dst):
    """Copy src over dst through a temporary name, so a cancelled copy never leaves half a file under dst's name."""
    tmp = dst.with_name(dst.name + '.tmp')
    try:
        shutil.copy2(src, tmp)
        os.replace(tmp, dst)
    except BaseException:   # a failed replace (dst in use, a full disk) or a cancel leaves no copy behind
        try:
            tmp.unlink(missing_ok=True)
        except OSError:   # held for a moment (a virus scanner): the original error still goes up
            pass
        raise


# The tools running now (run_tool), so a helper told to stop (installer/update.py, the in-game update's background
# build) can end them at once instead of waiting for their next line of output
RUNNING = set()
RUNNING_LOCK = threading.Lock()
# Set by a stage's watcher (update.StageWatch) before it ends the tools: a tool killed by it must not read as a failed
# step, so run_tool then waits for the interrupt the watcher sends (KeyboardInterrupt: the run ends as canceled)
STOPPING = threading.Event()


def await_stop(seconds=5):
    """The watcher's interrupt is on its way: let it arrive here (raises KeyboardInterrupt in any case)."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        time.sleep(0.05)
    raise KeyboardInterrupt
# At most this many parallel jobs for the lift and the compile (gen.py and build_game.py --max-jobs, under each tool's
# own budget): set by the in-game update's background build for its run while the player plays (installer/update.py
# --jobs), 0 otherwise. A value of this process only: no environment or file sets it.
MAX_JOBS = 0


def job_args():
    """['--max-jobs', N] while MAX_JOBS is set, else []."""
    return ['--max-jobs', str(MAX_JOBS)] if MAX_JOBS > 0 else []


# The lift and the compile size their jobs from the physical memory free now (gen.py and build_game.py --free-memory)
# instead of what the system can still commit and the installed RAM: set by the in-game update's background build for
# its whole run, the title screen included, since the game holds part of the RAM. False otherwise; a value of this
# process only.
FREE_MEMORY = False


def memory_args():
    """['--free-memory'] while FREE_MEMORY is set, else []."""
    return ['--free-memory'] if FREE_MEMORY else []


def kill_running():
    """End every tool run_tool has running now, with what it started (ninja, clang, workers)."""
    with RUNNING_LOCK:
        procs = list(RUNNING)
    for proc in procs:
        kill_tree(proc)


def kill_tree(proc):
    if proc.poll() is not None:
        return
    if os.name == 'nt':
        subprocess.run(['taskkill', '/T', '/F', '/PID', str(proc.pid)], capture_output=True)
        return
    try:   # run_tool starts each tool in a session of its own
        os.killpg(proc.pid, signal.SIGKILL)
    except OSError:
        proc.kill()
    # ninja starts each compile in a process group of its own, inside the tool's session: those by session, again
    # while any are left (a compiler driver may start its next process between the listing and its own kill)
    for _ in range(5):
        pids = session_pids(proc.pid)
        if not pids:
            break
        for pid in pids:
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass


def session_pids(sid):
    """Linux: the processes of session sid (from /proc/<pid>/stat), [] elsewhere or when /proc can't be read."""
    pids = []
    try:
        names = os.listdir('/proc')
    except OSError:
        return pids
    for name in names:
        if not name.isdigit():
            continue
        try:
            with open(f'/proc/{name}/stat', 'rb') as f:
                fields = f.read().rsplit(b')', 1)[1].split()   # after the command name, which may hold spaces
            if int(fields[3]) == sid:   # state, ppid, pgrp, session
                pids.append(int(name))
        except (OSError, IndexError, ValueError):
            pass
    return pids


# Set by a staged build (installer/update.py lower_priority): each tool's session, which run_tool makes, gets the
# lowest autogroup weight too, as nice counts only inside a session where the kernel groups by session
LOW = False


def lower_session(pid):
    if LOW and sys.platform.startswith('linux'):
        try:
            Path(f'/proc/{pid}/autogroup').write_text('19')
        except OSError:
            pass


def linux_glibc():
    """(major, minor) of the C library this Linux process runs on, None elsewhere or when it is not glibc."""
    try:
        name = os.confstr('CS_GNU_LIBC_VERSION') if sys.platform.startswith('linux') else None
    except (ValueError, OSError):
        return None
    m = re.match(r'glibc (\d+)\.(\d+)', name or '')
    return (int(m.group(1)), int(m.group(2))) if m else None


# The bundled clang and lld are built against glibc 2.34 (tools/make_release_linux.py
# GLIBC_FLOOR); on an older one they cannot start
GLIBC_NEEDED = (2, 34)


def linux_kernel():
    """(major, minor) of the running Linux kernel, None elsewhere."""
    if not sys.platform.startswith('linux'):
        return None
    m = re.match(r'(\d+)\.(\d+)', os.uname().release)
    return (int(m.group(1)), int(m.group(2))) if m else None


def run_tool(ctx, step, script, args, parse=None, cwd=None):
    """Run a tool script with the bundled Python. Its output goes to <temp>/logs/<step>-<script>.log and, line by line,
    to parse(line). Returns (exit code, log path)."""
    logs = ctx.temp / 'logs'
    logs.mkdir(parents=True, exist_ok=True)
    log = logs / f'{step}-{Path(script).stem}.log'
    command = [str(ctx.layout.python), '-c', game_check.RUN_SCRIPT, str(script), *map(str, args)]
    ctx.reporter.log('run ' + ' '.join(command[3:]))
    env = dict(os.environ, PYTHONUNBUFFERED='1', PYTHONIOENCODING='utf-8')
    if STOPPING.is_set():   # no new tool once a stop was asked for (a fallback after a killed one, say)
        await_stop()
    with open(log, 'w', encoding='utf-8', newline='\n') as out:
        proc = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, cwd=cwd or ctx.layout.root,
                                env=env, text=True, encoding='utf-8', errors='replace', bufsize=1,
                                start_new_session=os.name != 'nt')
        try:
            with RUNNING_LOCK:
                RUNNING.add(proc)
            lower_session(proc.pid)
            if STOPPING.is_set():   # started as the watcher took its list of tools: ended here instead
                kill_tree(proc)
                await_stop()
            for line in proc.stdout:
                out.write(line)
                if parse:
                    parse(line.rstrip())
            code = proc.wait()
            if STOPPING.is_set():   # ended by the watcher, not by itself
                await_stop()
        except BaseException:
            kill_tree(proc)
            raise
        finally:
            with RUNNING_LOCK:
                RUNNING.discard(proc)
    ctx.reporter.log(f'{Path(script).name}: exit code {code}; output in {log}')
    return code, log


def free_bytes(path):
    """Free bytes on the disk of path (its nearest existing parent) and that parent's device."""
    p = Path(path)
    while not p.exists():
        p = p.parent
    return shutil.disk_usage(p).free, os.stat(p).st_dev


def game_version(ctx):
    """The update this install is built from: what the check identified, else the recorded one."""
    return ctx.state.get('version', SUPPORTED[0])


def expected_of(ctx, version):
    """The expected hashes of an update (tools/data/expected-xcx-<version>.json)."""
    return json.loads(ctx.layout.expected(version).read_text(encoding='utf-8'))


def expected_update(ctx):
    return expected_of(ctx, game_version(ctx))


# ---- 1. check

class Check(Step):
    id = 'check'
    always = True

    def run(self, ctx):
        layout, rep, dest = ctx.layout, ctx.reporter, ctx.dest
        self.game_closed(ctx)
        missing = layout.missing()
        if missing:
            raise InstallError('check.release_incomplete', paths=missing[:5])
        if dest.exists() and not dest.is_dir():
            raise InstallError('check.dest_not_folder', path=str(dest))
        self.dest_ready(ctx)
        lang = ctx.options.lang or ctx.state.get('lang')
        if not lang:
            raise InstallError('check.lang_missing')
        if lang not in ini.LANGUAGES:
            raise InstallError('check.lang_unknown', lang=lang, known=', '.join(ini.LANGUAGES))
        if lang in ini.NEED_SHARED_FONTS:
            rep.warning('warn.lang_needs_fonts', lang=lang)
        ctx.lang = ini.playable(lang)   # an older setup wrote lang = ru for a Russian Windows
        ctx.temp.mkdir(parents=True, exist_ok=True)

        rep.progress('check', 'host', force=True)
        self.host(ctx)
        self.ffx_gpu_added(ctx)
        rep.progress('check', 'verify', force=True)
        ctx.verify_kept('check')
        if ctx.will_run('extract'):
            rep.progress('check', 'inputs', force=True)
            self.inputs(ctx)
        self.space(ctx)
        if ctx.will_run('extract'):
            rep.progress('check', 'versions', force=True)
            self.versions(ctx)
        self.game_closed(ctx)   # again on the final plan: verify_kept and versions may plan a step again
        return {}

    @staticmethod
    def dest_ready(ctx):
        """Refuse a first install into a folder that holds anything but EARLY_FOLDERS (folders only, a file of such a
        name is refused) and our own temp folder, which may be inside it (installer/cli.py)."""
        if ctx.mode != 'install' or not ctx.dest.is_dir():
            return
        own = (ctx.temp, *ctx.temp.parents)
        early = [ctx.dest / name for name in EARLY_FOLDERS]   # compared as paths: in any case on Windows
        if any(p not in own and not (p in early and p.is_dir()) for p in ctx.dest.iterdir()):
            raise InstallError('check.dest_not_empty', path=str(ctx.dest))

    @staticmethod
    def game_closed(ctx):
        """Refuse before any step changes the install folder while its game runs. Otherwise Lift deletes or rewrites
        the cheats status the game reads, and Compile builds for minutes before replacing the exe fails on Windows (and
        succeeds under the running game elsewhere, where nothing locks an exe). A run with nothing to change goes on.
        A game started after Check is not caught here; Prepare's own check and, on Windows, Compile's still stop it."""
        if any(ctx.runs.get(s.id) for s in ctx.steps if not s.always) and game_running(ctx.dest / GAME_EXE):
            raise InstallError('compile.exe_in_use', path=str(ctx.dest / GAME_EXE))

    @staticmethod
    def ffx_gpu_added(ctx):
        """Plan Ffx again when its last run found no AMD GPU and the host probe (ctx.host) finds one now. Such a record
        counts as current (Ffx.current), so a run with nothing else to do goes on while the game runs; the GPU is known
        only here, after the plan, as the update's version is known only in versions."""
        rec = ctx.record('ffx') or {}
        if rec.get('skipped') == 'no_amd' and 'ffx' in ctx.runs and not ctx.runs['ffx'] and amd_gpu(ctx.host):
            ctx.plan(ctx.forced | {'ffx'})

    def host(self, ctx):
        layout, work = ctx.layout, ctx.temp / 'check'
        glibc = linux_glibc()
        if glibc and glibc < GLIBC_NEEDED and not layout.dev:
            raise InstallError('check.glibc_old', version='.'.join(map(str, glibc)),
                               need='.'.join(map(str, GLIBC_NEEDED)))
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('hostcheck' + EXE)
        command = [str(layout.clang), '-O1', str(HOSTCHECK), '-o', str(exe)]
        if layout.deps:
            command += ['-I', str(layout.deps / 'include')]
        if layout.sysroot:
            command += [f'--sysroot={layout.sysroot}', '-fuse-ld=lld']
        if os.name != 'nt':
            command.append('-ldl')
        r = subprocess.run(command, capture_output=True, text=True, errors='replace')
        if r.returncode:
            ctx.reporter.log(r.stdout + r.stderr)
            raise InstallError('check.toolchain_broken', detail=(r.stderr or r.stdout).strip()[-400:])
        r = subprocess.run([str(exe)], capture_output=True, text=True, errors='replace')
        try:
            host = json.loads(r.stdout)
        except ValueError:
            raise InstallError('check.host_probe_failed', code=r.returncode) from None
        ctx.reporter.log(f'host: {r.stdout.strip()}')
        if not host['x86_64_v3']:
            # Without AVX2 the game builds for x86-64-v2 (Compile, runtime/libxcxrt-v2.a), which runs slower
            if not host['x86_64_v2']:
                raise InstallError('check.cpu_too_old')
            if not layout.runtime_lib_v2.is_file():
                raise InstallError('check.cpu_no_avx2')
            ctx.reporter.warning('warn.cpu_no_avx2')
        if not host['loader']:
            raise InstallError('check.vulkan_missing')
        devices = host['devices']
        if not devices:
            raise InstallError('check.vulkan_no_device')
        if not any(tuple(d['api'][:2]) >= (1, 3) for d in devices):
            raise InstallError('check.vulkan_too_old',
                               devices=', '.join(f'{d["name"]} ({d["api"][0]}.{d["api"][1]})' for d in devices))
        kernel = linux_kernel()
        if kernel and kernel < (6, 7):
            # Without userfaultfd's asynchronous write protection nothing tracks the CPU's writes: the game copies whole
            # pools to the GPU at each submit and its texture checks see every page as changed (docs/building.md, Linux)
            ctx.reporter.warning('warn.kernel_old', version='.'.join(map(str, kernel)))
        ctx.host = host

    def inputs(self, ctx):
        """The extraction needs the game: a folder or a .nup (installer/game_files.py). Loose RomFS files need their
        table."""
        found = getattr(ctx.options, 'extracted', None)
        if not found:
            raise getattr(ctx.options, 'game_error', None) or InstallError('check.inputs_needed')
        refuse_own_files(ctx)
        if 'loose' in found and not extracted.table_of(ctx.layout, SUPPORTED[0]):
            raise InstallError('check.romfs_no_table', version=SUPPORTED[0])

    def space(self, ctx):
        dest_need = temp_need = 0
        if ctx.will_run('extract'):
            # the update is identified after this estimate: the larger RomFS of the supported ones
            dest_need += max(expected_of(ctx, v)['romfs']['size'] for v in SUPPORTED)
            romfs = ctx.dest / 'romfs' / 'romfs.bin'
            if romfs.is_file():   # a resumed extraction replaces it
                dest_need -= romfs.stat().st_size
        if ctx.will_run('prepare') or ctx.will_run('extract'):
            dest_need += DEST_EXTRA
        if ctx.will_run('lift') or ctx.will_run('compile'):
            temp_need += TEMP_NEED
        dest_free, dest_dev = free_bytes(ctx.dest)
        temp_free, temp_dev = free_bytes(ctx.temp)
        ctx.reporter.log(f'space: install folder needs {dest_need / GiB:.1f} GiB of {dest_free / GiB:.1f} free, '
                         f'temp folder {temp_need / GiB:.1f} GiB of {temp_free / GiB:.1f}')
        if dest_dev == temp_dev:
            dest_need += temp_need
            temp_need = 0
        ctx.reporter.emit('space', dest=str(ctx.dest), need=dest_need, free=dest_free, temp=str(ctx.temp),
                          temp_need=temp_need, temp_free=temp_free, same_disk=dest_dev == temp_dev)
        for path, need, free in ((ctx.dest, dest_need, dest_free), (ctx.temp, temp_need, temp_free)):
            if need > free:
                raise InstallError('check.disk_space', path=str(path), need_gb=round(need / 1e9, 1),
                                   free_gb=round(free / 1e9, 1))

    def versions(self, ctx):
        """Identify the update by the hash of its main."""
        found = ctx.options.extracted
        versions = {v: expected_of(ctx, v) for v in SUPPORTED}
        try:
            version = game_check.identify_update(found['exefs'], versions)['version']
        except (ValueError, FileNotFoundError):   # another build's main, or none
            version = 'unknown'
        except OSError as e:
            raise game_files.unreadable(e, ctx.options.game) from None
        if version not in SUPPORTED:
            game_files.still_there(found)
        if version not in SUPPORTED and found.get('nup'):
            raise InstallError('check.nup_wrong_version', path=str(found['nup']), wanted=' / '.join(SUPPORTED))
        if version not in SUPPORTED:
            raise InstallError('check.exefs_wrong_version', path=str(found['exefs']), wanted=' / '.join(SUPPORTED))
        # the game stops at its start on another main.npdm (runtime/boot.c check_npdm): better said before the build
        try:
            problems = game_check.exefs_problems(found['exefs'], versions[version],
                                                 (*game_check.EXEFS_CODE, 'main.npdm'))
        except OSError as e:
            raise game_files.unreadable(e, ctx.options.game) from None
        if problems:
            raise InstallError('extract.exefs_mismatch', version=version, modules=', '.join(problems))
        self.set_version(ctx, version)

    @staticmethod
    def set_version(ctx, found):
        if found != game_version(ctx):   # another update than the recorded one: every step builds again from it
            ctx.reporter.log(f'check: update {found} (recorded {game_version(ctx)})')
            ctx.state['version'] = found
            ctx.keys = {}
            ctx.plan(ctx.forced | {'extract', 'dlc', 'lift', 'compile', 'prepare'})
        ctx.state['version'] = found


# ---- 2. extract

class Extract(Step):
    id = 'extract'

    def key(self, ctx):
        # The output is whatever matches the expected hashes, whichever files and tools produced it.
        return fingerprint('extract-1', ctx.layout.expected(game_version(ctx)))

    def current(self, ctx, record):
        expected = expected_update(ctx)
        romfs = ctx.dest / 'romfs'
        if game_check.exefs_problems(ctx.dest / 'exefs', expected) or not game_check.romfs_verified(romfs, expected):
            return False
        return (romfs / 'romfs.bin').stat().st_size == record.get('romfs_size')

    def unsure(self, ctx, record):
        """Another date than the recorded one, as a copy to another disk or a restored backup leaves: the hash decides,
        so a moved install does not ask for the game."""
        return (ctx.dest / 'romfs' / 'romfs.bin').stat().st_mtime_ns != record.get('romfs_mtime_ns')

    def verify(self, ctx, record):
        good = self.image_matches(ctx)
        if good:
            record['romfs_mtime_ns'] = (ctx.dest / 'romfs' / 'romfs.bin').stat().st_mtime_ns
        return good

    @staticmethod
    def image_matches(ctx):
        image = ctx.dest / 'romfs' / 'romfs.bin'
        rep = ctx.reporter
        digest = file_sha256(image, lambda d, t: rep.progress('check', 'verify_romfs', d, t, 'bytes'))
        report = json.loads((ctx.dest / 'romfs' / 'index.json').read_text())
        if report.get('source_sha256'):   # packed from loose files (installer/extracted.py): its own hash
            return digest == report['romfs_sha256'] and game_check.romfs_matches(report, expected_update(ctx))
        return digest == expected_update(ctx)['romfs']['sha256']

    def run(self, ctx):
        """The game (installer/extracted.py): its ExeFS copied, its RomFS image taken or its loose files checked and
        packed."""
        found, dest, rep = ctx.options.extracted, ctx.dest, ctx.reporter
        expected = expected_update(ctx)
        refuse_own_files(ctx)   # what is in the way is removed below
        dest.mkdir(parents=True, exist_ok=True)
        for stale in dest.glob('update-merge-*'):   # left by a run of an older release that was killed
            remove(stale)
        rep.progress('extract', 'exefs', force=True)
        # the installed one steps aside only once the new one is whole, and comes back when the swap fails
        exefs, part, old = dest / 'exefs', dest / 'exefs.part', dest / 'exefs.old'
        self.put_back(old, exefs)   # a killed run's
        remove(part)
        try:
            # the contents of its files only: not a read-only mark, nor a folder in it (the install itself, at worst)
            extracted.copy_files({p.name: p for p in found['exefs'].iterdir() if p.is_file()}, part)
            problems = game_check.exefs_problems(part, expected)
            if problems:
                raise InstallError('extract.exefs_mismatch', version=game_version(ctx), modules=', '.join(problems))
            if os.path.lexists(exefs):
                rename(exefs, old)
            rename(part, exefs)
        except BaseException as e:   # a cancel too
            self.put_back(old, exefs)
            if isinstance(e, OSError):
                game_files.still_there(found)
            raise
        finally:   # what cannot go now goes at the next run, and must not hide the error
            shutil.rmtree(part, ignore_errors=True)
        try:
            remove(old)
        except OSError as e:   # a file of it held open: put_back() drops it at the next run
            rep.log(f'extract: {old} is left: {e}')
        try:
            self.romfs(ctx, found, expected)
        except OSError:
            game_files.still_there(found)
            raise
        ctx.state['inputs'] = {'extracted': str(found.get('nup') or found['exefs'].parent)}
        (dest / 'profile').mkdir(exist_ok=True)
        st = (dest / 'romfs' / 'romfs.bin').stat()
        return {'romfs_size': st.st_size, 'romfs_mtime_ns': st.st_mtime_ns}

    @staticmethod
    def put_back(old, exefs):
        """Undo a swap that stopped between its two renames; else drop what a finished one left."""
        if os.path.lexists(old):
            if os.path.lexists(exefs):
                remove(old)
            else:
                rename(old, exefs)

    def romfs(self, ctx, found, expected):
        """dest/romfs from the game, unless the one there is already right. The game's is checked first: a wrong one must
        not cost the installed data, which may still play."""
        dest, rep = ctx.dest, ctx.reporter
        romfs = dest / 'romfs'
        if self.id in ctx.forced or not game_check.romfs_verified(romfs, expected):
            if 'image' in found:
                on_prog = lambda d, t: rep.progress('extract', 'index', d, t, 'bytes')   # noqa: E731
                report = extracted.image_report(found['image'], game_check.index_romfs, on_prog)
                if not game_check.romfs_matches(report, expected) or (
                        report.get('source_sha256') and not extracted.packed_files_match(
                            found['image'], report, extracted.table_of(ctx.layout, game_version(ctx)), on_prog)):
                    raise InstallError('extract.romfs_mismatch', version=game_version(ctx), size=report['romfs_size'],
                                       sha256=report['romfs_sha256'][:16])
                remove(romfs)
                extracted.take_image(found['image'], romfs, report, on_prog)
            else:
                table = extracted.table_of(ctx.layout, game_version(ctx))
                try:
                    files = extracted.check_loose(found['loose'], table,
                                                  lambda d, t: rep.progress('extract', 'check_files', d, t, 'bytes'),
                                                  found.get('files'))   # a .nup's, read in place (installer/nup.py)
                    remove(romfs)
                    extracted.pack_loose(files, table, romfs,
                                         lambda d, t: rep.progress('extract', 'pack', d, t, 'bytes'))
                except nup.NupError as e:
                    raise InstallError('check.input_damaged', input='game', path=str(found['nup']),
                                       detail=str(e)) from None

# ---- 2b. add-on content

AOC_BASE = APP_ID + 0x1000


def aoc_index(title_id):
    """The AddOnContentIndex of an add-on title id, or None when it is not one of this game's."""
    index = int(title_id, 16) - AOC_BASE
    return index if 0 < index < 2000 else None


def same_folder(a, b):
    try:
        return a is not None and os.path.samefile(a, b)
    except OSError:
        return False


def reaches(path, folder):
    """path is folder or below it, however it is written: a network name or a long-path form of a local folder is another
    text for the same place, so each parent is also compared as a file."""
    from .update import is_inside
    return is_inside(path, folder) or any(same_folder(p, folder) for norm in (os.path.abspath, os.path.realpath)
                                          for p in (Path(norm(path)), *Path(norm(path)).parents))


def refuse_own_files(ctx):
    """InstallError when a file of the game given lies in a folder the extraction replaces (dest/exefs, dest/romfs), as
    in the install folder itself, a copy put inside it, or a link to it: removing the old files would delete the
    player's game."""
    found = ctx.options.extracted
    for name in ('exefs', 'image', 'loose', 'nup'):
        if found.get(name) and any(reaches(found[name], ctx.dest / own) for own in ('exefs', 'romfs')):
            raise InstallError('check.game_is_dest', path=str(ctx.dest))


def holds_all(files, folder):
    """The add-on files hold every file of the installed copy in folder, none of them shorter."""
    return all(path in files and files[path].stat().st_size >= f.stat().st_size
               for path, f in extracted.loose_files(folder))


def add_ons(ctx):
    """{AddOnContentIndex: {RomFS path: file}} of the add-on content that comes with the game given: the packages of a
    .nup, or the aoc/<index>/ folders of a game folder. Each file has stat() and open('rb'). A .nup's files are checked
    by hash as they are read, and one with no files replaces no installed copy that has some; a folder's have no known
    hash, so an empty folder counts for nothing and one that lacks files of the installed copy does not replace it."""
    found = getattr(ctx.options, 'extracted', None) or {}
    if found.get('nup'):
        named = ((aoc_index(title_id), files) for title_id, files in (found.get('aoc') or {}).items())
        return {index: files for index, files in named if index is not None
                and (files or not extracted.loose_files(ctx.dest / 'aoc' / str(index)))}
    if same_folder(found.get('folder'), ctx.dest):   # the install itself: what it holds stays as recorded
        return {}
    out = {}
    for index, folder in extracted.add_on_folders(found.get('folder')):
        if same_folder(folder, ctx.dest / 'aoc' / str(index)):   # the installed one is a link to it: nothing to copy
            continue
        files = dict(extracted.loose_files(folder))
        if files and holds_all(files, ctx.dest / 'aoc' / str(index)):
            out[index] = files
    return out


class Dlc(Step):
    """Copies the RomFS of each add-on content of the game given (add_ons) into aoc/<index>/, where xcx.exe mounts it
    (runtime/fs_host.c mount_aoc). When there is none it keeps what an earlier run put there. All of it is written to
    aoc.part/<index>/ first and swapped in once every file came out whole: the game mounts any aoc/<index>/ there is, so
    a failed run must not leave one half written, or lose a good one."""
    id = 'dlc'

    def idle(self, ctx, record):
        return '' if record.get('indices') or record.get('kept') else 'not_needed'   # no add-on content was given, now or before

    def key(self, ctx):
        aoc = add_ons(ctx)
        if not aoc:   # nothing given: whatever is recorded stays current
            return ctx.state.get('steps', {}).get('dlc', {}).get('key') or fingerprint('dlc-1')
        package = ctx.options.extracted.get('nup')
        if package:
            st = package.stat()
            parts = [f'nup:{st.st_size}:{st.st_mtime_ns}:{",".join(sorted(ctx.options.extracted["aoc"]))}']
        else:
            parts = [f'{index}/{path}:{f.stat().st_size}:{f.stat().st_mtime_ns}'
                     for index, files in sorted(aoc.items()) for path, f in sorted(files.items())]
        return fingerprint('dlc-1', *parts)

    def current(self, ctx, record):
        return all((ctx.dest / 'aoc' / str(i)).is_dir() for i in record.get('indices', []) + record.get('kept', []))

    def run(self, ctx):
        aoc = ctx.dest / 'aoc'
        real = aoc.resolve()   # aoc may be a link: on the real folder's disk, a rename moves it
        part = real / 'aoc.part' if os.path.ismount(real) else real.with_name('aoc.part')
        self.put_back(part, aoc)   # a killed run's
        remove(part)
        # what is there stays recorded: all of it when nothing was given
        earlier = [i for i in ctx.state.get('steps', {}).get('dlc', {}).get('indices', []) if (aoc / str(i)).is_dir()]
        if not add_ons(ctx):
            return {'indices': earlier}
        kept = []
        try:
            indices = self.write(ctx, part)
            if not same_folder(real.parent, ctx.dest):   # a link: what this Setup did not put there is the player's own
                kept = [i for i in indices if i not in earlier and os.path.lexists(aoc / str(i))]
                for index in kept:
                    ctx.reporter.log(f'dlc: add-on content {index} is kept as it is in {real}')
                    indices.remove(index)
            for index in indices:
                aoc.mkdir(exist_ok=True)
                if os.path.lexists(aoc / str(index)):
                    rename(aoc / str(index), part / f'{index}.old')
                rename(part / str(index), aoc / str(index))
        except OSError:
            game_files.still_there(ctx.options.extracted)
            raise
        finally:
            try:
                self.put_back(part, aoc)
            except OSError as e:   # the only good copy is in there: kept for the next run to put back
                ctx.reporter.log(f'dlc: {part} is kept: {e}')
            else:
                shutil.rmtree(part, ignore_errors=True)
        out = {'indices': sorted({*indices, *earlier})}
        return out | {'kept': kept} if kept else out   # current() asks for these too: once gone, the game's are installed

    @staticmethod
    def put_back(part, aoc):
        """Undo a swap that stopped between its two renames: the earlier copy goes back to aoc/<index>/."""
        for old in part.glob('*.old'):
            if not os.path.lexists(aoc / old.stem):
                rename(old, aoc / old.stem)

    @staticmethod
    def write(ctx, part):
        """Write each add-on content to part/<index>/. Returns the indices."""
        rep, aoc, package = ctx.reporter, add_ons(ctx), ctx.options.extracted.get('nup')
        for index, files in sorted(aoc.items()):
            out = part / str(index)
            out.mkdir(parents=True)   # an empty RomFS has no file to make it
            on_prog = lambda d, t: rep.progress('dlc', 'extract', d, t, 'bytes')   # noqa: E731
            if package:
                try:
                    nup.write_tree(files, out, on_prog)
                except nup.NupError as e:
                    raise InstallError('check.input_damaged', input='game', path=str(package), detail=str(e)) from None
            else:
                extracted.copy_files(files, out, on_prog)
            rep.log(f'dlc: add-on content {index}')
        return sorted(aoc)


# ---- 3. lift

EMITTED = re.compile(r'^emitted (\d+)/(\d+) chunks')
LIFT_EXIT_MEMORY = 3   # recomp/gen.py EXIT_MEMORY: out of memory even with one worker
DISCOVERED = re.compile(r'^(\w+): \d+ functions \(.*discovery')


CHEAT_PLACES = ('cheats', 'atmosphere/contents/0100453019AA8000/cheats', 'contents/0100453019AA8000/cheats',
                '0100453019AA8000/cheats')


def cheat_folder(ctx):
    # A missing drive must not pick up code cheats from the folder beside the executable.
    from .mods import ModError, mods_dir
    try:
        return mods_dir(ctx.dest)
    except ModError as e:
        ctx.reporter.log(str(e.params['detail']))
        return None


def cheat_files_in(mods):
    """The Atmosphere cheat files of the mods folder (<dest>/mods/<mod>/cheats/*.txt and the Atmosphere places, as
    tools/cheats.py finds them), for the lift key. All of them: the build reads the ones named after the installed
    main's build id, and the keys are computed before Extract runs, when a fresh install has no main yet."""
    if mods is None or not mods.is_dir():
        return []
    return sorted(f for mod in mods.iterdir() if mod.is_dir() for where in CHEAT_PLACES
                  for f in ((mod / where).glob('*.txt') if (mod / where).is_dir() else ()))


def builtin_cheats(ctx):
    """The port's own cheat lists (tools/data/cheats, one per build of main), which every install builds in."""
    folder = ctx.layout.tools / 'data' / 'cheats'
    return sorted(folder.glob('*.txt')) if folder.is_dir() else []


def cheats_status(ctx):
    """The build's cheat status file (tools/cheats.py --status), which runtime/cheats.c reads: which cheats became
    patch sets, which the cheat interpreter runs and which cannot work."""
    return ctx.dest / 'build-cache' / 'cheats.status'


class Lift(Step):
    id = 'lift'
    transient = True

    def key(self, ctx):
        # fingerprint takes a file's name and content only; the paths under mods/ go in too, because tools/cheats.py
        # names each patch set after its mod folder, so a renamed folder needs a lift
        folder = cheat_folder(ctx)
        files = cheat_files_in(folder)
        return fingerprint('lift-5', ctx.keys['extract'], ctx.layout.recomp, ctx.layout.tools / 'cheats.py', *files,
                           *builtin_cheats(ctx), *(f.relative_to(folder).as_posix() for f in files))

    def current(self, ctx, record):
        gen = ctx.temp / 'gen'
        stamp = gen / STAMP
        return (gen / 'layout.json').is_file() and stamp.is_file() and stamp.read_text().strip() == ctx.keys['lift']

    def run(self, ctx):
        layout, rep, gen = ctx.layout, ctx.reporter, ctx.temp / 'gen'
        remove(gen)
        rep.progress('lift', 'discover', force=True)

        def parse(line):
            m = EMITTED.match(line)
            if m:
                rep.progress('lift', 'emit', int(m.group(1)), int(m.group(2)), 'chunks')

        args = ['--exefs', ctx.dest / 'exefs', '--out', gen]
        if game_version(ctx) == '2.0.0':
            args += ['--mod-menu-hook']
        plain = layout.recomp / PATCHES   # the 60 fps sites and the other sets of 2.0.0
        # The code cheats of the built-in cheat list and of the mods' cheat files become patch sets, off until switched
        # on in the Cheats tab (tools/cheats.py); its status file tells the runtime what the build has. A failure costs
        # the cheats, not the install: the game is built without them and the setup warns.
        status = cheats_status(ctx)
        status.unlink(missing_ok=True)   # no status: runtime/cheats.c treats every code cheat as not built
        patches, skipped = plain, None
        folder = cheat_folder(ctx)
        if plain.is_file() and (builtin_cheats(ctx) or cheat_files_in(folder)):
            code, log = run_tool(ctx, 'lift', layout.tools / 'cheats.py',
                                 ['--exefs', ctx.dest / 'exefs', *(['--mods', folder] if folder else []),
                                  '--builtin', layout.tools / 'data' / 'cheats', '--patches', plain,
                                  '--out', ctx.temp / 'patches-cheats.txt', '--status', status])
            if code:
                status.unlink(missing_ok=True)
                skipped = log
            else:
                patches = ctx.temp / 'patches-cheats.txt'
        tables = ['--patches', patches] if patches.is_file() else []
        args += job_args() + memory_args()
        code, log = run_tool(ctx, 'lift', layout.recomp / 'gen.py', args + tables, parse)
        if code and code != LIFT_EXIT_MEMORY and patches != plain:
            status.unlink(missing_ok=True)
            skipped = log
            code, log = run_tool(ctx, 'lift', layout.recomp / 'gen.py',
                                 args + (['--patches', plain] if plain.is_file() else []), parse)
        if code == LIFT_EXIT_MEMORY:
            raise InstallError('lift.memory', log=str(log))
        if code:
            raise InstallError('lift.failed', code=code, log=str(log))
        if skipped:
            rep.warning('warn.cheats_skipped', log=str(skipped))
        (gen / STAMP).write_text(ctx.keys['lift'] + '\n')
        return {}


# ---- 4. compile

NINJA_LINE = re.compile(r'^\[(\d+)/(\d+)\] ')


class Compile(Step):
    id = 'compile'

    def key(self, ctx):
        layout = ctx.layout
        clang = subprocess.run([str(layout.clang), '--version'], capture_output=True, text=True).stdout
        tools = [layout.tools / n for n in ('build_game.py', 'build_shaders.py', 'romfs_index.py', 'check_content.py')]
        pgo = layout.pgo(game_version(ctx))
        # VERSION: the game carries it (build_game.py port_version), and two releases may differ in nothing else
        return fingerprint('compile-2', ctx.keys['lift'], layout.root / 'VERSION', layout.runtime,
                           self.runtime_lib(ctx), layout.deps or 'system',
                           layout.sysroot or 'host', *tools, clang, *[d.name for d in layout.dlls], pgo or 'no profile')

    @staticmethod
    def v3(ctx):
        """Build for x86-64-v3: the check found AVX2, or has not run (a check-only pass computes the keys first)."""
        host = getattr(ctx, 'host', None)
        return host is None or host['x86_64_v3']

    def runtime_lib(self, ctx):
        """The runtime library for this CPU: the x86-64-v2 one when the check found no AVX2."""
        return ctx.layout.runtime_lib if self.v3(ctx) else ctx.layout.runtime_lib_v2

    def current(self, ctx, record):
        exe = ctx.dest / GAME_EXE
        if not exe.is_file() or not (ctx.dest / 'romfs-index.bin').is_file():
            return False
        if not all((ctx.dest / d.name).is_file() for d in ctx.layout.dlls):
            return False
        return file_sha256(exe) == record.get('exe_sha256')

    def run(self, ctx):
        layout, rep, dest = ctx.layout, ctx.reporter, ctx.dest
        build = ctx.temp / 'build'
        phase = ['compile']

        def parse(line):
            m = NINJA_LINE.match(line)
            if m:
                rep.progress('compile', phase[0], int(m.group(1)), int(m.group(2)), 'objects')
            elif line.startswith('compile: '):
                phase[0] = 'link'
                rep.progress('compile', 'link', force=True)

        rep.progress('compile', 'compile', force=True)
        code, log = run_tool(ctx, 'compile', layout.tools / 'build_game.py', [
            '--gen', ctx.temp / 'gen', '--out', build, '--toolchain', layout.llvm,
            *(['--deps', layout.deps] if layout.deps else []), *(['--sysroot', layout.sysroot] if layout.sysroot else []),
            '--runtime', layout.runtime, '--runtime-lib', self.runtime_lib(ctx), '--ninja', layout.ninja,
            '--cpu', 'x86-64-v3' if self.v3(ctx) else 'x86-64-v2',
            '--version', version_tag(game_version(ctx)), '--expected', layout.expected(game_version(ctx)),
            '--exefs', dest / 'exefs', '--romfs', dest / 'romfs',
            '--profile', dest / 'profile', *(['--pgo', pgo] if (pgo := layout.pgo(game_version(ctx))) else []),
            *job_args(), *memory_args()], parse)
        exe = build / ('xcx' + EXE)
        if code or not exe.is_file():
            raise InstallError('compile.failed', code=code, log=str(log))
        try:
            replace_file(exe, dest / GAME_EXE)
        except PermissionError:
            raise InstallError('compile.exe_in_use', path=str(dest / GAME_EXE)) from None
        replace_file(build / 'romfs-index.bin', dest / 'romfs-index.bin')
        for dll in layout.dlls:
            replace_file(dll, dest / dll.name)
        return {'exe_sha256': file_sha256(dest / GAME_EXE)}


# ---- 5. prepare

SEED_TOOLS = ('prepare_shaders.py', 'shader_census.py', 'shader_list.py')
# The vertex shader variants play meets besides the default: the motion-vector translation, and vertex input 1 as an
# unsigned integer (361 of the 363 integer inputs recorded). Measured 2026-11-21 on 2.0.0, a 2-minute walk in the city
# met about 2,050 variants; with these in the seed 4 were left to translate in play (425 with the defaults alone).
SEED_VARIANTS = ('--mvprev', '--attr', '1=uint', '--version', 'upd')
PREPARE_TIMEOUT = 30 * 60   # s; about a minute on a recent 8- or 16-core desktop, a few minutes on an older laptop


class PrepareMeter:
    """Reads xcx.exe --prepare-shaders' "prepare-shaders: progress <done> of <total>" lines (runtime/gfx_shader.c
    prepare_files) from its log as they come, and tells the time left from the rate so far on this PC: a fixed figure
    cannot know the processor. No estimate for the first 10 s or 2 %, or while nothing moves. word='warm' reads the
    lines of the driver's cache warm-up instead (runtime/vk_pipeline.c lb_warm_prepared, after the translation)."""

    def __init__(self, path, word='progress'):
        self.path, self.pos, self.first, self.last = path, 0, None, None
        self.line = re.compile(rb'prepare-shaders: ' + word.encode() + rb' (\d+) of (\d+)')

    def read(self):
        """(done, total, seconds left or None) after a new progress line, else None."""
        try:
            with open(self.path, 'rb') as f:
                f.seek(self.pos)
                chunk = f.read()
        except OSError:
            return None
        end = chunk.rfind(b'\n') + 1   # whole lines only; the rest is read next time
        self.pos += end
        found = self.line.findall(chunk[:end])
        if not found:
            return None
        done, total = (int(v) for v in found[-1])
        now = time.monotonic()
        if self.first is None or done < self.first[1]:
            self.first = (now, done)
        self.last = (now, done)
        left = None
        elapsed, moved = now - self.first[0], done - self.first[1]
        if total and elapsed >= 10 and moved > 0 and done >= total * 0.02:
            left = (total - done) * elapsed / moved
        return done, total, left


class ModFolders(Step):
    """Puts the folders of the mods that come with XCX Recomp into mods/ (installer/mod_folders.py): the game holds only
    their code. It runs again whenever a file of one is missing or differs, so the same Setup repairs a deleted or damaged
    folder. Every other mod stays, also one of somebody else's under one of our ids. Whether a new mod starts on is the
    game's business (library.ini's default). A folder that can't be written only warns: a mod whose folder is missing is
    off, and one with an older folder still works. In a staging folder (installer/update.py) mods/ is the running game's,
    through a link, so there the folders wait in mod-folders/ for the swap."""
    id = 'mods'

    @staticmethod
    def target(ctx):
        from .update import STAGE_MARK
        return ctx.dest / (mod_folders.STAGED if (ctx.dest / STAGE_MARK).is_file() else 'mods')

    @staticmethod
    def digests(ctx):
        return {mid: mod_folders.digest(files) for mid, files in mod_folders.sources(ctx.layout.mod_folders).items()}

    def key(self, ctx):
        return fingerprint('mods-1', *(p for pair in self.digests(ctx).items() for p in pair))

    def current(self, ctx, record):
        target = self.target(ctx)
        try:
            return all(mod_folders.state(files, target, mid) in (mod_folders.CURRENT, mod_folders.FOREIGN)
                       for mid, files in mod_folders.sources(ctx.layout.mod_folders).items())
        except OSError:   # unreadable: the run says which
            return False

    def run(self, ctx):
        rep, target = ctx.reporter, self.target(ctx)
        rep.progress('mods', 'install', force=True)
        failed = {}
        try:
            mod_folders.install(ctx.layout.mod_folders, target, rep.log)
        except mod_folders.FolderError as e:
            failed = e.failed
            rep.warning('warn.mod_folders_failed', mods=', '.join(failed), detail=str(e)[:300])
        have = self.digests(ctx)
        theirs = [mid for mid, files in mod_folders.sources(ctx.layout.mod_folders).items()
                  if mid not in failed and mod_folders.state(files, target, mid) == mod_folders.FOREIGN]
        if theirs:
            rep.warning('warn.mod_folders_foreign', mods=', '.join(theirs))
        return {'folders': {mid: h for mid, h in have.items() if mid not in failed and mid not in theirs}}


class Prepare(Step):
    """Puts the shader translator beside xcx.exe and writes the shader seed: every shader of the game's data archive in
    its default variant, and the vertex shaders also in SEED_VARIANTS (tools/prepare_shaders.py, census in
    tools/shader_census.py; about 15 s). --prepare-shaders picks one of three (the window's choices, now by default
    there and on the command line, so a launcher's first start has no background pass to pay for): now runs xcx.exe
    --prepare-shaders, which translates the seed into shader-cache/ and builds each variant into the GPU driver's own
    cache (about a minute on a recent desktop); background leaves the seed for the game to prepare at its next start;
    off writes no seed and removes an earlier one, so the game translates each shader when it first meets it, as before
    this step wrote seeds. With a seed, the game prepares it (runtime/gfx_shader.c gfx_shader_prepare_start) when
    shader-prepared.bin is missing or shader-prepared.id names another translator identity: so a new seed or another
    translator removes both. The step runs before Cleanup writes xcx.ini, so a first install prepares for the default
    graphics card; when xcx.ini picks another, the game sees a different identity and prepares again in the background.
    A failed seed or preparation only warns: the game then translates shaders when it first meets them, as before. A
    prepared list whose translations are gone from shader-cache/ (deleted by hand) is removed, so it is prepared again;
    --prepare-again deletes the shader cache and the list on purpose, to prepare everything afresh."""
    id = 'prepare'

    def idle(self, ctx, record):
        if self.mode(ctx) == 'off':
            return 'off'
        return 'failed' if not record.get('seed_sha256') or record.get('prepared') is False else ''

    def key(self, ctx):
        layout = ctx.layout
        # dlc: the census reads the add-on content too, so adding some writes the seed again
        return fingerprint('prepare-4', ctx.keys['compile'], ctx.keys.get('dlc', ''), layout.xlate,
                           layout.xlate.with_suffix('.id'), *[layout.tools / n for n in SEED_TOOLS], self.mode(ctx),
                           *[src for src, _ in source_files(layout.root, layout.dev)])

    @staticmethod
    def mode(ctx):
        """now, background or off (--prepare-shaders; the window's three choices)."""
        m = getattr(ctx.options, 'prepare_shaders', 'now')
        return m if m in CHOICES else 'now'

    @staticmethod
    def again(ctx):
        """--prepare-again: translate everything afresh (with now or background; off prepares nothing)."""
        return getattr(ctx.options, 'prepare_again', False) is True and Prepare.mode(ctx) != 'off'

    def current(self, ctx, record):
        xlate = ctx.dest / XLATE
        return (not self.again(ctx) and xlate.is_file() and translator_identity(xlate) == record.get('xlate_identity')
                and all((ctx.dest / n).is_file() for n in SEED_FILES) == bool(record.get('seed_sha256'))
                and (not record.get('prepared') or (ctx.dest / PREPARED[0]).is_file())
                and prepared_intact(ctx.dest)
                # a Clear shader cache pressed in the game: "now" prepares into the cleared caches (xcx.exe
                # --prepare-shaders clears first, gfx_shader_cache_clear_at_start)
                and not (self.mode(ctx) == 'now' and (ctx.dest / CLEAR_MARK).exists())
                and all((ctx.dest / relative).is_file() and file_sha256(ctx.dest / relative) == file_sha256(src)
                        for src, relative in source_files(ctx.layout.root, ctx.layout.dev)))

    def run(self, ctx):
        # before anything changes: with the game open and no translator child alive nothing raises a PermissionError,
        # and the step would replace the running game's translator, clear its cache and start a second xcx.exe
        if game_running(ctx.dest / GAME_EXE):
            raise InstallError('compile.exe_in_use', path=str(ctx.dest / GAME_EXE))
        try:
            return self.prepare(ctx)
        except PermissionError as e:
            # the game running (its translator children, open cache files) locks xcx.exe on Windows; otherwise the
            # folder or a file in it is read-only, or another program holds it
            if exe_locked(ctx.dest / GAME_EXE):
                raise InstallError('compile.exe_in_use', path=str(ctx.dest / GAME_EXE)) from None
            raise InstallError('prepare.no_write', path=str(e.filename or ctx.dest)) from None

    def prepare(self, ctx):
        layout, dest = ctx.layout, ctx.dest
        ctx.reporter.progress('prepare', 'translator', force=True)
        xlate = dest / XLATE
        # Another translator: its cache keys differ, the old ones only take space, and the prepared list names
        # translations that are gone (a folder xcx.ini names keeps everything that isn't the cache's). Compared by
        # identity, not by the exe's bytes: a rebuilt translator of the same sources keys the cache the same, and
        # deleting it would make every update prepare all the shaders again (#223).
        if xlate.is_file() and translator_identity(xlate) != translator_identity(layout.xlate):
            clear_cache(dest, ctx.reporter.log)
            for n in PREPARED:
                remove(dest / n)
        replace_file(layout.xlate, xlate)
        xlate_id = layout.xlate.with_suffix('.id')
        if xlate_id.is_file():
            replace_file(xlate_id, xlate.with_suffix('.id'))
        else:
            remove(xlate.with_suffix('.id'))
        for src, relative in source_files(layout.root, layout.dev):
            destination = dest / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            replace_file(src, destination)
        record = {'xlate_identity': translator_identity(xlate), 'shaders': self.mode(ctx)}
        if self.again(ctx):   # before the seed, so a failed seed still leaves the shaders to be translated afresh
            ctx.reporter.log(f'prepare again: removing the shader cache ({shader_cache(dest)}) and the prepared list')
            clear_cache(dest, ctx.reporter.log)
            for n in PREPARED:
                remove(dest / n)
        if self.mode(ctx) == 'off':
            # as before this step wrote a seed: no seed, so the game prepares nothing; each shader is translated when
            # play first meets it. Translations already in the cache stay.
            for n in SEED_FILES + PREPARED:
                remove(dest / n)
            return record
        seed = self.seed(ctx)
        if not seed:
            return record
        record['seed_sha256'] = seed
        if not self.again(ctx) and not prepared_intact(dest):
            counts = prepared_missing(dest)
            ctx.reporter.log(f'the prepared list is unreadable or names translations the shader cache no longer has '
                             f'({counts[1] if counts else "?"} of {counts[0] if counts else "?"} missing): preparing again')
            for n in PREPARED:
                remove(dest / n)
        if self.mode(ctx) == 'now':
            if (dest / CLEAR_MARK).exists():   # cleared in the game's menu: prepare into the cleared caches
                for n in PREPARED:
                    remove(dest / n)
            # a list already there (an earlier "now", or the game's background pass, which translates but never fills
            # the driver's cache) gets the driver's cache filled again: seconds when it still holds them
            if (dest / PREPARED[0]).is_file() and self.run_game(ctx, '--warm-shaders', 'warm', warn=False):
                record['prepared'] = True
            else:
                for n in PREPARED:
                    remove(dest / n)
                record['prepared'] = self.run_game(ctx, '--prepare-shaders', 'shaders')
        return record

    def seed(self, ctx):
        """Writes the seed; its SHA-256 (both files), or None after a warning. A changed seed removes the prepared list."""
        dest, rep = ctx.dest, ctx.reporter
        rep.progress('prepare', 'seed', force=True)

        def sha():
            h = hashlib.sha256()
            for n in SEED_FILES:
                h.update(file_sha256(dest / n).encode() if (dest / n).is_file() else b'-')
            return h.hexdigest()

        before = sha()
        code, log = run_tool(ctx, 'prepare', ctx.layout.tools / 'prepare_shaders.py',
                             [dest, '--romfs', dest / 'romfs', '--exefs', dest / 'exefs', '--no-run', *SEED_VARIANTS])
        answers = dest / SEED_FILES[1]
        # a seed with no records (a game version whose archive the census can't read) prepares nothing at every start
        if code or not all((dest / n).is_file() for n in SEED_FILES) or answers.stat().st_size <= 16:
            for n in SEED_FILES:
                remove(dest / n)
            rep.warning('warn.shader_seed_failed', log=str(log))
            return None
        after = sha()
        if after != before:
            for n in PREPARED:
                remove(dest / n)
        return after

    def run_game(self, ctx, arg, phase, warn=True):
        """xcx.exe --prepare-shaders (translate the seed and fill the driver's cache) or --warm-shaders (only the
        driver's cache, from the translations there) in the install folder; True when the prepared list is there after
        it. A failure only warns (warn=False: the caller falls back and warns itself)."""
        dest, rep = ctx.dest, ctx.reporter
        rep.progress('prepare', phase, force=True)
        logs = ctx.temp / 'logs'
        logs.mkdir(parents=True, exist_ok=True)
        log = logs / f'prepare-{arg.strip("-")}.log'
        rep.log(f'run {dest / GAME_EXE} {arg}')
        flags = 0x08000000 if os.name == 'nt' else 0   # CREATE_NO_WINDOW: the game is a console program
        with open(log, 'w', encoding='utf-8', newline='\n') as out:
            try:
                proc = subprocess.Popen([str(dest / GAME_EXE), arg], cwd=dest, stdout=out,
                                        stderr=subprocess.STDOUT, creationflags=flags,
                                        start_new_session=os.name != 'nt')
            except OSError as e:   # blocked by a security program, say: the game prepares in the background instead
                out.write(f'cannot start: {e}\n')
                proc = None
                code = 'not started'
            # short waits, so a cancel (Ctrl+Break, the window's Cancel) is seen at once and not after the preparation;
            # a hung graphics driver ends at PREPARE_TIMEOUT
            deadline = time.monotonic() + PREPARE_TIMEOUT
            meter, warm = PrepareMeter(log), PrepareMeter(log, 'warm')
            try:
                while proc and (code := proc.poll()) is None:
                    if time.monotonic() > deadline:
                        kill_tree(proc)
                        code = 'timeout'
                        break
                    time.sleep(0.5)
                    if (seen := meter.read()):
                        rep.progress('prepare', phase, seen[0], seen[1], 'shaders', left=seen[2])
                    if (seen := warm.read()):   # after the translation: the driver's cache, in its own phase
                        rep.progress('prepare', 'warm', seen[0], seen[1], 'shaders', left=seen[2])
            except BaseException:
                kill_tree(proc)
                raise
        rep.log(f'{GAME_EXE} {arg}: exit code {code}; output in {log}')
        if code or not (dest / PREPARED[0]).is_file():
            for n in PREPARED:
                remove(dest / n)
            if warn:
                rep.warning('warn.prepare_shaders_failed', log=str(log))
            return False
        return True



# ---- 6. NVIDIA DLSS

# NVIDIA's DLSS library, which NGX loads from the folder of xcx.exe (runtime/vk_dlss.c). The setup does not ship it:
# with --dlss it downloads NVIDIA's own copy from the DLSS SDK repository (NVIDIA RTX SDK license) at a pinned tag and
# checks its hash. The game runs without it; upscaler = dlss then falls back. Ported from TotK Recomp installer/steps.py
# (Dlss, nvidia_rtx; MIT, Copyright (c) 2026 Valiantsin Dzerakh).
DLSS_DLL = 'nvngx_dlss.dll'
DLSS_VERSION = '310.9.1'
DLSS_URL = f'https://raw.githubusercontent.com/NVIDIA/DLSS/v{DLSS_VERSION}/lib/Windows_x86_64/rel/{DLSS_DLL}'
DLSS_SIZE = 58956912
DLSS_SHA256 = '3975567b8943c53acce397f2b72380092f84f162d00b0d2c7d08a1025c563983'
DLSS_LICENSE = 'https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt'


def nvidia_rtx(host):
    """An NVIDIA RTX GPU among the host check's Vulkan devices: the GPUs DLSS runs on."""
    return any('NVIDIA' in d['name'].upper() and 'RTX' in d['name'].upper() for d in (host or {}).get('devices', []))


class Dlss(Step):
    """With --dlss on Windows and an NVIDIA RTX GPU: nvngx_dlss.dll next to xcx.exe. A DLSS library the player put
    there (another version) is kept. A failed download warns and is tried again on the next run; the game runs
    without it."""

    id = 'dlss'

    def idle(self, ctx, record):
        on = getattr(ctx.options, 'dlss', False) or getattr(ctx.options, 'dlss_file', None)
        return super().idle(ctx, record) if on else 'off'

    def key(self, ctx):
        given = getattr(ctx.options, 'dlss_file', None)
        if given:
            return fingerprint('dlss-1', 'file', file_sha256(given) if given.is_file() else 'missing')
        if not getattr(ctx.options, 'dlss', False):
            return fingerprint('dlss-1', 'off')
        return fingerprint('dlss-1', DLSS_VERSION, DLSS_SHA256)

    def current(self, ctx, record):
        if record.get('failed'):
            return False
        return not record.get('installed') or (ctx.dest / DLSS_DLL).is_file()

    def run(self, ctx):
        given = getattr(ctx.options, 'dlss_file', None)
        if given:
            # A launcher fetched the file (--dlss-file): copy it over any library an older run left, but only when it
            # is the same NVIDIA release the download takes, so the setup never installs an unchecked DLL
            sha = file_sha256(given) if given.is_file() else 'missing'
            if sha != DLSS_SHA256:
                ctx.reporter.warning('warn.dlss_file_wrong', path=str(given), sha=sha[:16], version=DLSS_VERSION)
                return {'failed': True}
            replace_file(given, ctx.dest / DLSS_DLL)
            return {'installed': DLSS_VERSION}
        if not getattr(ctx.options, 'dlss', False):
            return {}
        if os.name != 'nt':
            return {'skipped': 'not_windows'}
        if not nvidia_rtx(getattr(ctx, 'host', None)):
            # The box is ticked by default, so most players without an RTX GPU never chose it: a log line, no warning
            ctx.reporter.log('dlss: no NVIDIA RTX GPU among the Vulkan devices, nothing downloaded')
            return {'skipped': 'no_rtx'}
        rep, target = ctx.reporter, ctx.dest / DLSS_DLL
        if target.is_file():
            if file_sha256(target) == DLSS_SHA256:
                return {'installed': DLSS_VERSION}
            rep.warning('warn.dlss_kept', path=str(target))
            return {'kept': True}
        part = ctx.temp / (DLSS_DLL + '.part')
        rep.log(f'dlss: {DLSS_URL} (license {DLSS_LICENSE})')
        try:
            download(rep, 'dlss', DLSS_URL, DLSS_SIZE, DLSS_SHA256, part)
            replace_file(part, target)
            remove(part)
        except (OSError, http.client.HTTPException) as e:   # urllib's errors, timeouts, a bad file (download)
            remove(part)
            rep.warning('warn.dlss_download_failed', url=DLSS_URL, detail=str(e)[:300])
            return {'failed': True}
        return {'installed': DLSS_VERSION}


# ---- 7. FidelityFX libraries (upscaler = fsr4, and fsr3 on Windows)

FFX_VERSION = '2.4.0'   # AMD FidelityFX SDK: FSR 4.1.2 and FSR 3.1
# The SDK's files at the commit of its tag v2.4.0, the one THIRD_PARTY_NOTICES.md names: the URL says what the pins say
FFX_SDK = ('https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/'
           '7539ae8b6568ad29ed78a753404351daf3b5cca7/Kits/FidelityFX')
# name in the install folder: (url, size, SHA-256). The SDK's docs/license.md lists both signed DLLs among the files
# under its MIT terms; it goes to licenses/ beside them.
FFX_LOADER = 'amd_fidelityfx_loader_vk.dll'
FFX_UPSCALER = 'amd_fidelityfx_upscaler_vk.dll'
FFX_PINS = {
    FFX_LOADER: (f'{FFX_SDK}/signedbin/{FFX_LOADER}', 39184,
                 '38a56a01fb3565c0757d9f5c1e4e69de4b65e5f2e5769b323b200dc1f142bab9'),
    FFX_UPSCALER: (f'{FFX_SDK}/signedbin/{FFX_UPSCALER}', 36135696,
                   '4a7e895af6e0b615d40a84d59eb8c2b1054ad91cdd0c739567940270d51bdab7'),
}
FFX_LICENSE = (FFX_LICENSE_FILE, f'{FFX_SDK}/docs/license.md', 65770,
               '32357259b965d6a8001e9e508ba60eda6034027c5923a7d226ffbaff813c2bfb')


VK_DISCRETE = 2   # VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU, the host check's "type" (hostcheck.c)


def amd_gpu(host):
    """An AMD GPU the game would run on among the host check's Vulkan devices: by name ("AMD Radeon RX 9070 XT", RADV's
    "AMD Radeon RX 7900 XTX (RADV NAVI31)"), and integrated ones only on a PC without a discrete GPU, since the game
    takes the first discrete one when there is one (an NVIDIA card beside a Ryzen's "AMD Radeon(TM) Graphics"). Which
    AMD GPUs FSR 4 does run on, the game learns from the library's version list. Asked for the Linux library only, which
    holds nothing but FSR 4."""
    devices = (host or {}).get('devices', [])
    discrete = any(d.get('type') == VK_DISCRETE for d in devices)
    return any(('AMD' in d['name'].upper() or 'RADEON' in d['name'].upper())
               and (d.get('type') == VK_DISCRETE or not discrete) for d in devices)


def fsr4up():
    """installer/fsr4up.py, which builds fsr4up-vk. Imported when used, so that the tests can put a stand-in for it in
    sys.modules; installer/ ships whole, so it is always there."""
    from . import fsr4up as m
    return m


class Ffx(Step):
    """With --fsr4: AMD's upscaler library beside the game and its licences in licenses/. Windows, on every GPU: AMD's
    signed loader and upscaler DLLs from the FidelityFX SDK repository, pinned; they hold FSR 4, which needs an AMD
    GPU, and FSR 3.1 (upscaler = fsr3), which does not. Linux, with an AMD GPU or --fsr4-any-gpu: AMD publishes no
    Linux library, so fsr4up-vk (installer/fsr4up.py), which holds FSR 4 alone, is built here from AMD's pinned
    upscaler DLL and fsr4up-vk's source in the release with the bundled toolchain. Each file is handled on its own: one
    that is neither the pinned one nor the one the last run installed is the player's and is kept, and the other DLL is
    still fetched. A failure warns and is tried again on the next run; the game runs without the library."""

    id = 'ffx'

    def files(self):
        """The library files in the install folder."""
        if ffx_windows():
            return list(FFX_PINS)
        return [fsr4up().FSR4UP_SO]

    def idle(self, ctx, record):
        on = getattr(ctx.options, 'fsr4', False) or getattr(ctx.options, 'fsr4_any_gpu', False)
        return super().idle(ctx, record) if on else 'off'

    def key(self, ctx):   # ffx-2: the record changed ('kept' was True, now the names), so an older one runs again
        o = ctx.options
        if not getattr(o, 'fsr4', False) and not getattr(o, 'fsr4_any_gpu', False):
            return fingerprint('ffx-2', 'off')
        if ffx_windows():
            return fingerprint('ffx-2', 'windows', FFX_VERSION, *(sha for _, _, sha in FFX_PINS.values()), FFX_LICENSE[3])
        m = fsr4up()
        return fingerprint('ffx-2', 'linux', 'any-gpu' if getattr(o, 'fsr4_any_gpu', False) else 'amd',
                           FFX_PINS[FFX_UPSCALER][2], FFX_LICENSE[3], m.FSR4UP_COMMIT, m.FSR4UP_TREE_SHA256)

    def current(self, ctx, record):
        # A run skipped for want of an AMD GPU is current, as Dlss's: Check plans it again once the host probe finds
        # one (Check.ffx_gpu_added)
        if record.get('failed') or record.get('kept') is True:   # True: see key()
            return False
        # Our files must still be there only after a run that installed them: an unticked or skipped run keeps their
        # hashes for later, and a player who deleted the libraries since has nothing for this step to do
        ours = record.get('files', {}) if record.get('installed') else {}
        return all((ctx.dest / n).is_file() for n in (*ours, *record.get('kept', ())))

    def run(self, ctx):
        o, rep = ctx.options, ctx.reporter
        # files: the hashes of our files in the folder. It goes into every record below, so whatever this run does, the
        # next one still knows ours.
        last = (ctx.record(self.id) or {}).get('files', {})
        files, kept = {n: sha for n, sha in last.items() if (ctx.dest / n).is_file()}, []
        forced = getattr(o, 'fsr4_any_gpu', False)
        if not getattr(o, 'fsr4', False) and not forced:
            return {'files': files}
        if not ffx_windows() and not forced and not amd_gpu(getattr(ctx, 'host', None)):
            # The box is ticked by default, so most players without an AMD GPU never chose it: a log line, no warning
            rep.log('ffx: no AMD GPU among the Vulkan devices, so no FSR 4 library: nothing downloaded')
            return {'skipped': 'no_amd', 'files': files}
        try:   # each file in the folder is ours (the hash recorded, or the pin) or else the player's
            found = {n: file_sha256(ctx.dest / n) for n in self.files() if (ctx.dest / n).is_file()}
        except OSError as e:   # a file the setup may not read
            rep.warning('warn.ffx_failed', detail=str(e)[:300])
            return {'failed': True, 'files': files}
        for name, sha in found.items():
            if sha == last.get(name) or name in FFX_PINS and sha == FFX_PINS[name][2]:
                files[name] = sha
            else:
                files.pop(name, None)
                kept.append(name)
        for name in kept:
            rep.warning('warn.ffx_kept', path=str(ctx.dest / name))
        wanted = [n for n in self.files() if n not in kept]
        if not wanted:
            return {'kept': kept, 'files': files}
        work = ctx.temp / 'ffx'
        try:
            # The licence first: a site that fails there has not cost a download of the libraries or a build. Not when
            # the pinned one is there: a run with every library in place then needs no network.
            lic, lic_there = None, ctx.dest / 'licenses' / FFX_LICENSE[0]
            if not lic_there.is_file() or file_sha256(lic_there) != FFX_LICENSE[3]:
                lic = download(rep, 'ffx', *FFX_LICENSE[1:], work / (FFX_LICENSE[0] + '.part'))
            built = self.fetch_windows(ctx, work, wanted, files) if ffx_windows() else self.build_linux(ctx, work)
            if lic:
                lic_there.parent.mkdir(parents=True, exist_ok=True)
                replace_file(lic, lic_there)
            for name, path in built.items():   # last: a failure above leaves the old ones in place
                replace_file(path, ctx.dest / name)
                files[name] = file_sha256(path)
        except (OSError, http.client.HTTPException) as e:   # downloads (download), the build, a DLL the game holds
            rep.warning('warn.ffx_failed', detail=str(e)[:300])
            return {'failed': True, 'files': files}
        finally:
            # The libraries may already be in place: a temp folder that will not go (a virus scanner still reading the
            # .part) must not turn that into an error and lose the record. Cleanup removes it again.
            shutil.rmtree(work, ignore_errors=True)
        return {'installed': FFX_VERSION, 'kept': kept, 'files': files}

    def fetch_windows(self, ctx, work, wanted, files):
        """The wanted DLLs into work/; {install name: path}. Not one in place with the pinned hash."""
        out = {}
        for name in wanted:
            url, size, sha = FFX_PINS[name]
            if files.get(name) == sha:
                continue
            ctx.reporter.log(f'ffx: {url}')
            out[name] = download(ctx.reporter, 'ffx', url, size, sha, work / (name + '.part'))
        return out

    def build_linux(self, ctx, work):
        """fsr4up-vk built from AMD's upscaler DLL and its source in the release (installer/fsr4up.py build) and its
        notices into licenses/; {install name: path}."""
        m = fsr4up()
        rep, lay = ctx.reporter, ctx.layout
        src = lay.root.joinpath(*m.FSR4UP_DIR.parts)
        # Its licence files must be there before AMD's DLL is downloaded or anything is built: the library does not go
        # out without them
        for name in m.LICENSE_FILES:
            if not (src / name).is_file():
                raise OSError(f'the fsr4up-vk source has no {name} ({src})')
        url, size, sha = FFX_PINS[FFX_UPSCALER]
        rep.log(f'ffx: {url}; fsr4up-vk {m.FSR4UP_COMMIT[:12]} from {src}')
        dll = download(rep, 'ffx', url, size, sha, work / (FFX_UPSCALER + '.part'))
        rep.progress('ffx', 'build', force=True)
        # work/build: a folder of its own, since build() empties the folder it gets (the downloads stay in work/)
        so = m.build(dll, src, work / 'build', work / 'out', cxx=lay.llvm / 'bin' / 'clang++',
                     sysroot=lay.sysroot or Path('/'),
                     vk_include=lay.deps / 'include' if lay.deps else Path('/usr/include'), python=lay.python,
                     log=lambda line: rep.log(f'ffx: {line}'))
        # fsr4up-vk's licence and its notices for the AMD code and data it carries, from the copy build() checked
        (ctx.dest / 'licenses').mkdir(parents=True, exist_ok=True)
        for name in m.LICENSE_FILES:
            replace_file(work / 'build' / 'src' / name, ctx.dest / 'licenses' / f'fsr4up-vk-{name}')
        return {m.FSR4UP_SO: so}


# ---- 8. FSR 3.1 library (Linux, upscaler = fsr3)

class Fsr3(Step):
    """The Linux release's FSR 3.1 library (installer/layout.py FSR3_SO) beside the game, with AMD's licence in
    licenses/, on every GPU: upscaler = fsr3 loads it. A step of its own, apart from Ffx: it needs no network, so a
    failed download there does not cost the player FSR 3.1, and a release with another build of it repeats neither that
    download nor fsr4up-vk's build. Not part of Compile, whose key must not change for a file the game only loads at
    run time. Windows has no such step (all_steps): AMD's DLLs hold FSR 3.1 there (Ffx). A dev layout has no library to
    copy. A library in the install folder that is neither the release's nor the one the last run copied is the player's
    and is kept."""

    id = 'fsr3'

    def key(self, ctx):
        lay = ctx.layout
        return fingerprint('fsr3-1', lay.fsr3_lib, lay.ffx_license) if lay.fsr3_lib else fingerprint('fsr3-1', 'none')

    def current(self, ctx, record):
        lib = ctx.layout.fsr3_lib
        return not lib or not record.get('failed') and (ctx.dest / lib.name).is_file()

    def run(self, ctx):
        rep, lib, lic = ctx.reporter, ctx.layout.fsr3_lib, ctx.layout.ffx_license
        last = (ctx.record(self.id) or {}).get('sha256')   # our copy's hash; every record carries it on, as Ffx's do
        ours = {'sha256': last} if last else {}
        if not lib:
            return ours
        target = ctx.dest / lib.name
        rep.progress('fsr3', 'copy', force=True)
        try:
            sha = file_sha256(lib)
            if target.is_file() and file_sha256(target) not in (sha, last):
                rep.warning('warn.ffx_kept', path=str(target))
                return {'kept': True, **ours}
            (ctx.dest / 'licenses').mkdir(parents=True, exist_ok=True)
            replace_file(lic, ctx.dest / 'licenses' / lic.name)
            replace_file(lib, target)
        except OSError as e:   # a full disk, a file or folder the setup may not read or write
            rep.warning('warn.fsr3_failed', detail=str(e)[:300])
            return {'failed': True, **ours}
        return {'sha256': sha}


# ---- 9. clean up

class Cleanup(Step):
    id = 'cleanup'
    always = True

    def run(self, ctx):
        rep, dest = ctx.reporter, ctx.dest
        rep.progress('cleanup', 'ini', force=True)
        try:
            ini.write(dest, ctx.lang, ctx.layout.ini_example)
        except OSError as e:
            raise InstallError('cleanup.ini_failed', detail=str(e)) from None
        ctx.state['lang'] = ctx.lang
        (dest / 'profile').mkdir(exist_ok=True)
        try:
            whats_new.write(ctx.layout, dest)   # the notes are optional: a failure here never fails the install
        except (OSError, ValueError):
            pass
        rep.progress('cleanup', 'temp', force=True)
        for stale in dest.glob('update-merge-*'):
            remove(stale)
        for name in ('gen', 'build', 'check', 'dlc', 'ffx', 'nup'):
            remove(ctx.temp / name)
        return {}


def all_steps():
    fsr3 = [] if ffx_windows() else [Fsr3()]   # nothing to copy on Windows, so no row for it in the window
    return [Check(), Extract(), Dlc(), Lift(), Compile(), ModFolders(), Prepare(), Dlss(), Ffx(), *fsr3, Cleanup()]
