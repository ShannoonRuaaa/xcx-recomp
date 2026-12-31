"""Command line: python -m installer --game PATH --lang CODE --dest DIR
                                     [--root DIR] [--temp DIR] [--verify] [--play [GAME ARGUMENTS...]]

--game PATH (or --base PATH, as launchers pass it) is a folder with the extracted 2.0.0 game or a .nup.
A first install needs every option. On a folder with xcx-install.json (resume after a cancel or failure, or update
with a newer release) only --dest is needed: --lang defaults to the recorded language, and the game files are needed
only when the extraction has to run again. Prints JSON events on stdout (events.py). Exit code: 0 done, 1 failed,
2 bad command line, 3 cancelled (Ctrl+C or Ctrl+Break).

--play starts the game once the folder holds a finished build of this release (installer/play.py) and waits for it;
the exit code is then the game's. A folder that already holds one, given no game files, starts at once without running
the steps (no events printed). Arguments the installer does not know, and all after a lone --, go to the game
(runtime/main.c usage: --fullscreen, --windowed, --set KEY=VALUE, --profile DIR, ...).

--apply-update, --stage DIR, --apply-staged DIR and --rollback (with --wait-pid PID and --relaunch) are what the game
runs to update itself: installer/update.py, which has its own exit codes.
"""
import argparse
import hashlib
import os
import signal
import sys
import time
from pathlib import Path

from . import game_files
from . import guilogic
from . import ini
from . import layout as layouts
from . import play as plays
from . import recent
from . import state as statefile
from .events import Reporter
from .runner import Context, run_steps
from .shaders import CHOICES
from .steps import all_steps

EXIT = {'ok': 0, 'failed': 1, 'cancelled': 3}


class Parser(argparse.ArgumentParser):
    def error(self, message):
        Reporter().error('cli.usage', {'detail': message})
        sys.exit(2)


# The temp folder inside the install folder when the layout names none (the Linux release); the check step does not
# count it when it requires an empty install folder
TEMP_IN_DEST = '.setup-temp'


def temp_folder(base, dest):
    """One temp folder per install folder, so two installs never share generated files."""
    tag = hashlib.sha256(str(dest).lower().encode()).hexdigest()[:8]
    return base / f'{dest.name or "root"}-{tag}'


def auto_language(dest, state):
    """--lang auto: the language already in the folder's xcx.ini, else the recorded one, else the window's default.
    A launcher passes it, so a language the player changed in xcx.ini survives an update."""
    path = dest / 'xcx.ini'
    chosen = ini.get_language(ini.read(path)) if path.is_file() else None
    recorded = (state or {}).get('lang')   # a fresh folder has no state
    return ini.playable(chosen or recorded or guilogic.default_game_language(guilogic.windows_ui_language()))


def cancel(signum, frame):
    raise KeyboardInterrupt


def main(argv=None):
    ap = Parser(prog='python -m installer', description=__doc__.splitlines()[0], allow_abbrev=False)
    ap.add_argument('--game', '--base', type=Path, help='a folder with the extracted 2.0.0 game (exefs, romfs and any '
                                                        'aoc), or a .nup')
    # Command lines of earlier releases (a shortcut, a launcher's saved one) name these too: accepted and ignored, so an
    # update of a finished install still goes on
    for old in ('--update', '--keys'):
        ap.add_argument(old, dest='ignored', help=argparse.SUPPRESS)
    ap.add_argument('--dlc', dest='ignored', nargs='*', help=argparse.SUPPRESS)
    ap.add_argument('--lang', help='game language, a Switch language code (en-US, en-GB, ja, de, ...), or auto')
    ap.add_argument('--dest', type=Path, required=True, help='install folder')
    ap.add_argument('--root', type=Path, help='release folder or repository (default: the folder above installer/)')
    ap.add_argument('--temp', type=Path, help='temp folder (default: temp/ of the release on Windows, .setup-temp in '
                                              'the install folder on Linux, build/install-temp in a repository)')
    ap.add_argument('--verify', action='store_true', help='hash every kept file, also those this release made')
    ap.add_argument('--dlss', action='store_true', help="download NVIDIA's nvngx_dlss.dll (NVIDIA RTX SDK license) next "
                                                      'to the game, for upscaler = dlss')
    ap.add_argument('--fsr4', action='store_true', help="Windows: download AMD's FidelityFX libraries (MIT) next to "
                                                      'the game, for upscaler = fsr4 and fsr3; Linux, with an AMD GPU: '
                                                      'build fsr4up-vk from them, for fsr4')
    ap.add_argument('--fsr4-any-gpu', action='store_true', help='--fsr4 on Linux whatever the GPU (a test: the '
                                                              'FSR 4 library present on a GPU without FSR 4)')
    ap.add_argument('--prepare-shaders', nargs='?', const='now', default='now',
                    choices=CHOICES,
                    help="the game's shaders: now (a minute or two; the default, as in the window), background (while "
                         'the game runs, from its next start) or off (each shader when the game first meets it)')
    ap.add_argument('--prepare-again', action='store_true',
                    help='with now or background: delete the translated shaders and prepare them all again')
    ap.add_argument('--dlss-file', type=Path, help="an nvngx_dlss.dll to copy next to the game instead of downloading "
                                                    "NVIDIA's (a launcher passes the one it fetched)")
    ap.add_argument('--progress-lines', action='store_true',
                    help='print "progress <0 to 1> <text>" lines instead of JSON events, and "wrong-input base '
                         '<reason>" when the game given is the wrong one')
    ap.add_argument('--play', action='store_true', help='start the game when the folder holds a finished build of '
                                                      'this release (after running the steps when it does not); '
                                                      'other arguments go to the game')
    # In-game updates (installer/update.py, docs/installer.md "Updating from the game")
    ap.add_argument('--apply-update', action='store_true', help='update the install folder in place with this '
                                                               'release, as the game does after it quits')
    ap.add_argument('--stage', type=Path, metavar='DIR', help='build this release into DIR (on the install disk) '
                                                              'without changing the install folder')
    ap.add_argument('--apply-staged', type=Path, metavar='DIR', help='swap the build staged in DIR into the install '
                                                                     'folder, keeping the one it replaces')
    ap.add_argument('--rollback', action='store_true', help='swap the build kept by the last --apply-staged back in')
    ap.add_argument('--wait-pid', metavar='PID', help='first wait (up to 10 minutes) for this process to end')
    ap.add_argument('--relaunch', action='store_true', help='start the game afterwards, when there is one to start')
    ap.add_argument('--watch-pid', type=int, metavar='PID', help='with --stage: also stop (resumably) when this '
                                                                 'process ends (update/stage.stop always stops it)')
    ap.add_argument('--jobs', type=int, metavar='N', help='with --stage: at most N parallel jobs for the lift and the '
                                                          'compile')
    # Python writes to a pipe in the PC's code page on Windows, which lacks the letters of many paths, and an error that
    # names such a path would raise there. The launcher and the window read UTF-8.
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    argv = list(sys.argv[1:] if argv is None else argv)
    after = []
    if '--' in argv:
        i = argv.index('--')
        argv, after = argv[:i], argv[i + 1:]
    args, unknown = ap.parse_known_args(argv)
    actions = [n for n in ('apply_update', 'stage', 'apply_staged', 'rollback') if getattr(args, n)]
    updating = bool(actions)
    if len(actions) > 1:
        ap.error('--apply-update, --stage, --apply-staged and --rollback go one at a time')
    if updating and (args.play or args.game):
        ap.error('the update options take no game files and no --play')
    # an update keeps the folder's language, shader choice and DLSS library (update.options): these would be ignored
    given = [o for o in ('--lang', '--prepare-shaders', '--dlss-file')
             if any(a == o or a.startswith(o + '=') for a in argv)]
    if updating and given:
        ap.error(f'the update options keep the install folder\'s choices: no {", ".join(given)}')
    if not updating and args.play:
        # under --play these two belong to the game's own arguments: handed on unread
        if args.relaunch:
            unknown.append('--relaunch')
        if args.wait_pid is not None:
            unknown += ['--wait-pid', args.wait_pid]
        args.wait_pid, args.relaunch = None, False
    if updating and args.wait_pid is not None:
        try:
            args.wait_pid = int(args.wait_pid)
        except ValueError:
            args.wait_pid = 0
        if not 0 < args.wait_pid < 2 ** 31:
            ap.error('--wait-pid takes a process id')
    if not updating and (args.wait_pid or args.relaunch):
        ap.error('--wait-pid and --relaunch go with --apply-update, --apply-staged or --rollback')
    if args.stage and (args.wait_pid or args.relaunch):
        ap.error('--stage runs beside the game: no --wait-pid or --relaunch')
    if not args.stage and (args.watch_pid is not None or args.jobs is not None):
        ap.error('--watch-pid and --jobs go with --stage')
    if args.watch_pid is not None and not 0 < args.watch_pid < 2 ** 31:
        ap.error('--watch-pid takes a process id')
    if args.jobs is not None and not 0 < args.jobs <= 1024:
        ap.error('--jobs takes a number from 1')
    if unknown and not args.play:
        ap.error(f'unrecognized arguments: {" ".join(unknown)}')
    game_args = unknown + after
    # A launcher fills inputs the player left empty with nothing (--base=, --dlss-file=), which Path reads as the current
    # folder: treat those as not given
    for name in ('game', 'dlss_file'):
        if getattr(args, name) is not None and str(getattr(args, name)) in ('', '.'):
            setattr(args, name, None)

    # The window cancels with Ctrl+Break to the installer's process group (CREATE_NEW_PROCESS_GROUP), which also reaches
    # the tools it runs; Python's default for it ends the process without recording anything.
    for name in ('SIGBREAK', 'SIGTERM'):
        if hasattr(signal, name):
            signal.signal(getattr(signal, name), cancel)
    layout = layouts.find(args.root)
    dest = args.dest.resolve()
    if updating:
        from . import update
        return update.main(args, layout, dest)
    given = args.game or args.verify
    if args.play and not given and plays.playable(dest, layout.release):
        statefile.note_setup(dest, plays.setup_place(layout))
        return plays.run(dest, game_args)
    result, _ = build(args, layout, dest)
    if result == 'ok' and args.play:
        statefile.note_setup(dest, plays.setup_place(layout))
        return plays.run(dest, game_args)
    return EXIT[result]


def unexpected(rep, e):
    """build's result for an error before run_steps, which reports its own the same way."""
    rep.error('internal', {'exception': type(e).__name__, 'detail': str(e)})
    rep.emit('end', result='failed', seconds=0)
    rep.close()
    return 'failed', rep


def build(args, layout, dest, also=None, env=None):
    """One run of the steps on dest with the options in args: the command line's, or the updater's
    (installer/update.py). also: a stream for the launcher's progress lines besides stdout. env: environment variables
    set for the run only (None removes one). Returns (result, reporter): 'ok', 'failed' or 'cancelled', and the
    reporter whose error_ids say why."""
    base = args.temp or layout.temp
    temp = temp_folder(base.resolve(), dest) if base else dest / TEMP_IN_DEST
    log = temp / 'logs' / time.strftime('install-%Y%m%d-%H%M%S.log')
    try:
        rep = Reporter(log_path=log, lines=args.progress_lines, also=also)
    except OSError as e:   # the temp folder cannot be written: no log then, but the window and the launcher hear why
        rep = Reporter(lines=args.progress_lines, also=also)
        return unexpected(rep, e)
    t0 = time.monotonic()
    try:
        state = statefile.load(dest)
    except statefile.StateError as e:
        rep.error(e.id, {'path': str(e.path)})
        rep.emit('end', result='failed', seconds=0)
        return 'failed', rep
    if args.lang == 'auto':
        args.lang = auto_language(dest, state)
    # the player's files as given (a --game folder, not what it resolves to), for the next setup window to fill in
    paths = recent.merge_paths((state or {}).get('paths'), args)
    if args.game:
        try:
            game_files.resolve(args, temp)
        except KeyboardInterrupt:   # a .nup takes a while to read
            rep.log('cancelled while the game given was read')
            rep.emit('end', result='cancelled', seconds=round(time.monotonic() - t0, 1))
            rep.close()
            return 'cancelled', rep
    ctx = Context(layout, dest, temp, rep, args, state=state, verify=args.verify)
    ctx.state['paths'] = paths   # saved with the first finished step
    if plays.setup_place(layout):
        ctx.state['setup'] = str(plays.setup_place(layout))
    steps = all_steps()
    rep.emit('start', release=layout.release, mode=ctx.mode, dev=layout.dev, dest=str(dest), log=str(log),
             steps=[s.id for s in steps])
    # Off Windows the tools' own temp files (TMPDIR: compilers, Python's tempfile) go into the setup's temp folder too,
    # so a run writes nothing outside the install folder and the temp folder; the game Play starts gets the old value
    env = dict(env or {})
    if os.name != 'nt':
        (temp / 'tmp').mkdir(parents=True, exist_ok=True)
        env['TMPDIR'] = str(temp / 'tmp')
    saved = {name: os.environ.get(name) for name in env}
    for name, value in env.items():
        if value is None:
            os.environ.pop(name, None)
        else:
            os.environ[name] = value
    try:
        result = run_steps(steps, ctx)
    finally:
        for name, value in saved.items():
            if value is None:
                os.environ.pop(name, None)
            else:
                os.environ[name] = value
    rep.emit('end', result=result, seconds=round(time.monotonic() - t0, 1))
    rep.close()
    return result, rep
