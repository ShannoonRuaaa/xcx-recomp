"""xcx-install.json in the install folder: what built it and which steps finished.

    {"format": 1, "release": "...", "complete": "<release>", "lang": "en-US",
     "inputs": {"extracted": "<the game folder or .nup the extraction read>"},
     "setup": "<absolute path>",
     "paths": {"base": "<the same, as an absolute path>"},
     "steps": {"<step>": {"key": "<input fingerprint>", "release": "...", "finished": "<UTC time>", "seconds": 12.3,
                          ...the step's own fields}}}

"complete" names the release whose run last finished without error; a run drops it before its first step that changes
the folder (installer/play.py: only such a folder offers Play). A step's key fingerprints everything its output depends on (runner.py), so a step whose recorded key equals the
current one and whose output still checks out is not run again. The file is replaced atomically after each step.
Beside it, xcx-install.done is there only while the folder holds a finished build, so a launcher can tell by the
file alone (recomplauncher.json, prepare.done).
Records of earlier releases name other inputs ("base", "update", "dlc", "keys"); nothing reads those, and the finished
steps of such a folder stay current.
"setup" is the Setup that last built or started the game: its folder, or the .AppImage file. The game takes Clang and
wasm2c from it to make a mod's .wasm ready (runtime/wasm_setup.c, docs/wasm-mods.md).
"paths" is the player's game as the last run named it (installer/recent.py, merge_paths), so the next setup
window fills it in.
"""
import json
import os
from pathlib import Path

NAME = 'xcx-install.json'
DONE = 'xcx-install.done'   # recomplauncher.json's prepare.done names it
FORMAT = 1


class StateError(Exception):
    def __init__(self, id, path):
        super().__init__(id)
        self.id, self.path = id, path


def empty(release):
    return {'format': FORMAT, 'release': release, 'inputs': {}, 'steps': {}}


def load(dest):
    """The state of dest, or None when the folder has none. StateError for an unreadable or newer file."""
    path = Path(dest) / NAME
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        raise StateError('state.unreadable', path) from None
    if not isinstance(data, dict) or not isinstance(data.get('steps'), dict):
        raise StateError('state.unreadable', path)
    if data.get('format', 0) > FORMAT:
        raise StateError('state.newer_format', path)
    return data


def save(dest, data):
    path = Path(dest) / NAME
    tmp = path.with_name(NAME + '.tmp')
    with open(tmp, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(data, f, indent=1, ensure_ascii=False)
        f.write('\n')
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)


def note_setup(dest, setup):
    """Records the Setup that starts the game in dest, when it is another than the last one. Never raises: the game starts without it.
    No lock: another Setup changing the same record in these milliseconds is as unlikely as with the build's own saves.
    Not while a swap cut short waits to be undone (update/swap.json, installer/update.py recover): it knows its install by this record."""
    if os.path.lexists(Path(dest) / 'update' / 'swap.json'):
        return
    try:
        data = load(dest)
        if setup and data and data.get('setup') != str(setup):
            data['setup'] = str(setup)
            save(dest, data)
    except (StateError, OSError, ValueError):
        pass


def mark_done(dest, release):
    """Write dest's DONE file naming the finished release, or remove it when release is None."""
    path = Path(dest) / DONE
    if release:
        path.write_text(release + '\n', encoding='utf-8', newline='\n')
    else:
        path.unlink(missing_ok=True)
