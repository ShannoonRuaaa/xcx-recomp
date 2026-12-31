"""--game (or --base): the player's game, a folder with the extracted 2.0.0 game (installer/extracted.py) or a .nup
(installer/nup.py). A folder's add-on content is its aoc/<index>/ folders, a .nup holds its own.

A path that is neither is no error here: a folder that already holds a finished build needs no game files, so an update
goes on whatever an old record, shortcut or launcher still names. Only when the extraction has to run does the check step
raise what resolve() found wrong (options.game_error).
"""
import errno
import shutil
from pathlib import Path

from . import extracted, nup
from .layout import APP_ID
from .runner import InstallError


def from_nup(path, temp):
    """options.extracted for a .nup: its ExeFS written to <temp>/nup/exefs (the version check and the extraction read
    a folder), its RomFS and add-on content read in place."""
    try:
        found = nup.game(path, APP_ID)
        exefs = Path(temp) / 'nup' / 'exefs'
        if exefs.exists():
            shutil.rmtree(exefs)
        nup.write_tree(found['exefs'], exefs)
    except nup.OtherGame as e:   # nothing is wrong with the file: copying it again would not help
        if e.parts:
            raise InstallError('check.nup_no_program', path=str(path)) from None
        raise InstallError('check.nup_other_game', path=str(path)) from None
    except nup.NupError as e:
        raise InstallError('check.input_damaged', input='game', path=str(path), detail=str(e)) from None
    files = sorted(found['romfs'].items(), key=lambda e: e[0].encode())
    return {'exefs': exefs, 'loose': Path(path), 'files': files, 'nup': Path(path), 'aoc': found['aoc']}


def unreadable(e, game):
    """What to say about an OSError of reading the game given: that it is gone, held or off limits, or damaged. The temp
    folder (a .nup's ExeFS is written there) and a full or read-only disk are not the game's fault: the error itself."""
    elsewhere = isinstance(e.filename, str) and not Path(e.filename).is_relative_to(game)
    if elsewhere or e.errno in (errno.ENOSPC, errno.EDQUOT, errno.EROFS):
        return e
    if not Path(game).exists():
        return InstallError('check.input_missing', input='game', path=str(game))
    id = 'check.input_unreadable' if isinstance(e, PermissionError) else 'check.input_damaged'
    return InstallError(id, input='game', path=str(game), detail=e.strerror or str(e))


def still_there(found):
    """InstallError when a part of the game (options.extracted) is gone since resolve() found it: a drive unplugged."""
    for name in ('nup', 'exefs', 'image', 'loose'):
        if found.get(name) and not Path(found[name]).exists():
            raise InstallError('check.input_missing', input='game', path=str(found[name]))


def may_read(game):
    """Raise the OSError of a game that is there and cannot be read (held by another program, no right to open it):
    is_nup and find take it for no game at all."""
    if game.is_file():
        with game.open('rb') as f:   # some locks and a failing disk stop only the read
            f.read(4)
    for folder in (game, game / 'exefs', game / 'romfs'):
        if folder.is_dir():
            next(folder.iterdir(), None)


def look(game, temp):
    if not game.exists():
        raise InstallError('check.input_missing', input='game', path=str(game))
    if nup.is_nup(game):
        return from_nup(game, temp)
    found = extracted.find(game)
    if not found:
        may_read(game)
        raise InstallError('check.game_not_supported', path=str(game))
    return found


def resolve(options, temp):
    """Fill options.extracted from options.game, or options.game_error with what says why not: an InstallError, or the
    OSError of a temp folder that cannot be written (a .nup's ExeFS goes there)."""
    options.extracted = options.game_error = None
    try:
        options.extracted = look(Path(options.game), temp)
    except InstallError as e:
        options.game_error = e
    except OSError as e:
        options.game_error = unreadable(e, options.game)
    except Exception as e:   # a file made to break the reader (out of memory): only a run that needs the game fails
        options.game_error = e
