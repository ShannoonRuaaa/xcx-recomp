"""Build and run tests/avatar_beard_check.c: the character creator's Mustache and Beard styles (runtime/avatar_beard.c) on a
made-up creator UI object, model controller and head, and the player's own avatar in the field on a made-up game data
record, with a mod folder and a profile folder under build/test. The pictures mode runs the style pictures
(runtime/avatar_beard_icons.c) with a stand-in for the game's icon sheets. The values mode runs the player's own values
(runtime/avatar_beard_fit.c) on made-up head models. The plan mode runs the test hooks' "face" and
"facialhair" plan lines (runtime/test_avatar.c) on the same field. The switch-* modes turn the feature off and on again
around a change of the creator's avatar. One run per mode of the C file; each mode starts from
empty folders. The ioerr mode runs a second build whose avatar_beard.c reads through tests/avatar_beard_ioerr.h, which
fails a read of the picks file partway. No game files; the game side is checked in the game
(docs/character-creator-beards.md).

Usage: avatar_beard_check.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests' / 'diff'))
from common import MSYS_BIN, compiler  # noqa: E402

MODES = ('main', 'full', 'skip', 'header', 'toolong', 'window', 'field', 'newgame', 'edits', 'write', 'styles', 'plan', 'pictures', 'values',
         'switch-other', 'switch-edit', 'switch-new', 'switch-base', 'switch-same', 'switch-female', 'switch-femaleon',
         'switch-unwritten', 'switch-stale', 'switch-loader',
         'switch-pick', 'switch-grid',
         'switch-gridother', 'switch-undo', 'switch-undorow', 'switch-reopen')
IOERR_MODES = ('ioerr',)


def main():
    work = ROOT / 'build' / 'test' / 'avatar_beard'
    work.mkdir(parents=True, exist_ok=True)
    exe = work / ('avatar_beard_check.exe' if os.name == 'nt' else 'avatar_beard_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    rt = ROOT / 'runtime'
    flags = [compiler(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I', str(rt)]
    check = [str(ROOT / 'tests' / 'avatar_beard_check.c'), str(rt / 'creator_ui.c'), str(rt / 'creator_fit.c'),
             str(rt / 'avatar_beard_fit.c'),
             str(rt / 'test_avatar.c'), str(rt / 'avatar_beard_icons.c'), str(rt / 'sha256.c')]
    subprocess.check_call(flags + check + [str(rt / 'avatar_beard.c'), '-o', str(exe), '-lm'], env=env)
    ioerr_obj = work / 'avatar_beard_ioerr.o'
    ioerr_exe = exe.with_name(exe.stem + '_ioerr' + exe.suffix)
    subprocess.check_call(flags + ['-include', str(ROOT / 'tests' / 'avatar_beard_ioerr.h'), '-c', str(rt / 'avatar_beard.c'),
                                   '-o', str(ioerr_obj)], env=env)
    subprocess.check_call(flags + check + [str(ioerr_obj), '-o', str(ioerr_exe), '-lm'], env=env)
    failed = 0
    for program, modes in ((exe, MODES), (ioerr_exe, IOERR_MODES)):
        for mode in modes:
            folder = work / mode
            shutil.rmtree(folder, ignore_errors=True)
            (folder / 'profile').mkdir(parents=True)
            (folder / 'mods' / 'mm').mkdir(parents=True)
            failed |= subprocess.run([str(program), mode, str(folder)], env=env).returncode != 0
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
