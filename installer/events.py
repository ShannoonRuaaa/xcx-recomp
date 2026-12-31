"""Progress events: one JSON object per line on stdout for the window and tests, the same in English to a log file.

Every event has "type" and "t" (seconds since the start). Types:

    start     release, mode (install, resume, update), dest, log, steps (the step ids in order)
    step      step, state: started | done (seconds) | skipped (reason: current, not_needed, off,
              failed, no_rtx, no_amd, not_windows); a step that ran and found nothing to do is started, then skipped
    progress  step, phase, and done/total/unit (bytes, chunks, objects, shaders) when the amount is known
    space     dest, need, free (bytes on the install disk; with the temp folder on the same disk need includes it),
              temp, temp_need, temp_free, same_disk
    warning   id, params
    error     id, params, step (absent outside a step)
    end       result: ok | failed | cancelled, seconds

Text is never the payload: ids name a step ("step.<id>"), a phase ("phase.<step>.<phase>") or a message ("<id>"),
and installer/text/en.json holds their English text with {param} placeholders. The log renders events with it.
"""
import contextlib
import json
import os
import sys
import threading
import time
from pathlib import Path

from .layout import ffx_windows

CATALOG = Path(__file__).resolve().parent / 'text' / 'en.json'
PROGRESS_EVERY = 0.5   # seconds between two progress events of one phase
GAME_INPUT = 'base'    # the game's id among the inputs of recomplauncher.json
# The errors that say the file or folder given for the game is the wrong one: a launcher then drops it and asks for
# another. Not among them: one that cannot be read right now (check.input_unreadable) or is gone (check.input_missing),
# and what is about the install folder, the release or the computer.
WRONG_GAME = {'check.game_not_supported', 'check.game_is_dest', 'check.input_damaged', 'check.nup_other_game',
              'check.nup_no_program', 'check.nup_wrong_version', 'check.exefs_wrong_version', 'check.romfs_files_wrong',
              'extract.exefs_mismatch', 'extract.romfs_mismatch'}


def load_catalog(path=CATALOG):
    """The texts of a catalog file. Where an install gets the Linux FidelityFX libraries, a text whose id ends in
    '.linux' stands in for the id without it: the step that gets FSR 4 and FSR 3 on Windows gets FSR 4 alone there."""
    texts = json.loads(path.read_text(encoding='utf-8'))
    if not ffx_windows():
        texts.update({k.removesuffix('.linux'): v for k, v in texts.items() if k.endswith('.linux')})
    return texts


GAME_EXE = 'xcx.exe' if os.name == 'nt' else 'xcx'   # {game_exe} in the catalogs


def render(catalog, id, params=None):
    """The English text of id, or the id itself when the catalog lacks it."""
    text = catalog.get(id, id)
    try:
        return text.format(**{'game_exe': GAME_EXE, **(params or {})})
    except (KeyError, IndexError, ValueError):
        return f'{text} {params}'


class Reporter:
    def __init__(self, out=None, log_path=None, lines=False, also=None):
        self.out = out or sys.stdout
        # lines: print "progress <0 to 1> <text>" lines for a launcher instead of JSON events (--progress-lines), and
        # `wrong-input` when the game given is the wrong one (error)
        self.lines = lines
        # also: a second stream that gets the launcher's lines whatever out gets (the updater's progress file,
        # installer/update.py)
        self.also = also
        self.errors = []   # the error events so far, in order: (id, params)
        self.step_ids = []
        self.step_share = {}
        self.t0 = time.monotonic()
        self.catalog = load_catalog()
        self.lock = threading.Lock()
        self.log_file = None
        self.last_progress = {}
        if log_path:
            Path(log_path).parent.mkdir(parents=True, exist_ok=True)
            self.log_file = open(log_path, 'a', encoding='utf-8', buffering=1)
        self.log_path = log_path

    def elapsed(self):
        return time.monotonic() - self.t0

    def log(self, text):
        """A line for the log file only."""
        with self.lock:
            if self.log_file:
                try:
                    self.log_file.write(f'[{self.elapsed():8.1f}] {text}\n')
                except OSError:   # a full disk: the events go on without the log
                    with contextlib.suppress(OSError):
                        self.log_file.close()
                    self.log_file = None

    def emit(self, type, **fields):
        event = {'type': type, 't': round(self.elapsed(), 2), **fields}
        text = self.launcher_line(event) if self.lines else json.dumps(event, ensure_ascii=False)
        line = (text if self.lines else self.launcher_line(event)) if self.also else None
        with self.lock:   # one hold for both streams, so they get the lines in the same order
            if text:
                self.out.write(text + '\n')
                self.out.flush()
            if line:
                self.also.write(line + '\n')
                self.also.flush()
        self.log(self.describe(event))
        return event

    def launcher_line(self, e):
        """The line a launcher reads for an event, or None: `progress <0 to 1> <text>`; warnings and errors as text.
        The fraction is the steps done plus the share of each step whose size is known."""
        kind = e['type']
        if kind == 'start':
            self.step_ids = e['steps']
            return 'progress 0 ' + render(self.catalog, 'step.' + self.step_ids[0])
        if kind in ('warning', 'error'):
            return f'{kind}: {render(self.catalog, e["id"], e.get("params"))}'
        if kind not in ('step', 'progress') or not self.step_ids:
            return None
        step = e['step']
        if kind == 'step':
            self.step_share[step] = 0 if e['state'] == 'started' else 1
            text = render(self.catalog, 'step.' + step)
        else:
            if e.get('total') and e.get('done') is not None:
                self.step_share[step] = min(e['done'] / e['total'], 1)
            text = render(self.catalog, f'phase.{step}.{e["phase"]}')
        fraction = sum(self.step_share.get(i, 0) for i in self.step_ids) / len(self.step_ids)
        return f'progress {fraction:.3f} {text}'

    def describe(self, e):
        c = self.catalog
        kind = e['type']
        if kind == 'step':
            name = render(c, 'step.' + e['step'])
            extra = f' ({e["seconds"]:.1f} s)' if 'seconds' in e else f' ({e["reason"]})' if 'reason' in e else ''
            return f'{name}: {e["state"]}{extra}'
        if kind == 'progress':
            text = render(c, f'phase.{e["step"]}.{e["phase"]}')
            if e.get('total'):
                text += f' {e["done"]}/{e["total"]} {e.get("unit", "")}'.rstrip()
            return text
        if kind in ('warning', 'error'):
            return f'{kind}: {render(c, e["id"], e.get("params"))} [{e["id"]}]'
        return json.dumps(e, ensure_ascii=False)

    def step(self, step, state, **fields):
        return self.emit('step', step=step, state=state, **fields)

    def progress(self, step, phase, done=None, total=None, unit=None, force=False, left=None):
        """A progress event, at most one per PROGRESS_EVERY per phase unless it is the first or the last. left: the
        seconds the phase is expected to take still, when it can be told from the rate so far."""
        now = time.monotonic()
        key = (step, phase)
        last = self.last_progress.get(key)
        final = total is not None and done is not None and done >= total
        if last is not None and not final and not force and now - last < PROGRESS_EVERY:
            return None
        self.last_progress[key] = now
        fields = {'step': step, 'phase': phase}
        if done is not None:
            fields['done'] = done
        if total is not None:
            fields['total'] = total
        if unit:
            fields['unit'] = unit
        if left is not None:
            fields['left'] = int(left)
        return self.emit('progress', **fields)

    def warning(self, id, **params):
        return self.emit('warning', id=id, params=params)

    @property
    def error_ids(self):
        return [id for id, _ in self.errors]

    def error(self, id, params, step=None):
        self.errors.append((id, params))
        fields = {'id': id, 'params': params}
        if step:
            fields['step'] = step
        event = self.emit('error', **fields)
        if self.lines and id in WRONG_GAME:
            # `wrong-input <input id> <reason>`: RecompLauncher shows the reason beside the file and asks for another one.
            # It counts only when the run fails, as every error here makes it do. The launcher shows the path itself and
            # cuts the reason at 300 characters: the name alone leaves room for what to choose instead. Not for `also`:
            # no launcher reads that.
            path = str(params.get('path', ''))
            named = {**params, 'path': os.path.basename(path) or path}
            reason = ' '.join(render(self.catalog, id, named).split())
            with self.lock:
                self.out.write(f'wrong-input {GAME_INPUT} {reason}\n')
                self.out.flush()
        return event

    def close(self):
        if self.log_file:
            self.log_file.close()
            self.log_file = None
