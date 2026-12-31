"""Whether the unpacked release is whole.

An unpack that stops early, or one over an older release's folder, leaves files missing or old ones among the new. The
package therefore brings a list of its files with their sizes (LIST; tools/make_release.py writes it), and Check
compares the folder with it (installer/steps.py). Extra files are fine: a player's own, or an older release's.

Imports nothing of ours, so installer/__main__.py and gui.py can ask when another module is the file that is missing.
"""
from collections import Counter
from pathlib import Path

LIST = 'installer/release-files.txt'   # "<size> <path>" lines
FOLDERS = ('bin', 'installer', 'llvm', 'mods', 'python', 'recomp', 'runtime', 'tools')   # what the steps use
FILES = ('VERSION',)
SHOWN = 3
TEXT = ("Setup's own files are incomplete or mixed with another version: {paths}. Unpack the whole download again into a new, "
        'empty folder and start Setup from there.')   # check.release_incomplete of text/en.json, which may be missing itself


def shipped(root):
    """{path: size} of the files the list holds, from the folder itself. Left out: Python's caches, which it rewrites, and
    names that differ only in case (Linux headers), of which a folder that ignores case keeps one."""
    root = Path(root)
    found = [p for d in FOLDERS for p in (root / d).rglob('*')] + [root / f for f in FILES]
    files = {rel: p.stat().st_size for p in found if p.is_file()
             for rel in [p.relative_to(root).as_posix()] if '__pycache__' not in rel and rel != LIST}
    names = Counter(rel.casefold() for rel in files)
    return {rel: size for rel, size in files.items() if names[rel.casefold()] == 1}


def write(root):
    files = shipped(root)
    (Path(root) / LIST).write_text(''.join(f'{size} {rel}\n' for rel, size in sorted(files.items())),
                                   encoding='utf-8', newline='\n')
    return len(files)


def problems(root):
    """The listed files that are missing or have another size; none without a list (a checkout)."""
    try:
        lines = (Path(root) / LIST).read_text(encoding='utf-8').splitlines()
    except FileNotFoundError:
        return []
    if not lines:
        return [LIST]
    out = []
    for line in lines:
        size, _, rel = line.partition(' ')
        try:
            ok = (Path(root) / rel).stat().st_size == int(size)
        except (OSError, ValueError):   # ValueError: the list itself was cut short
            ok = False
        if not ok:
            out.append(rel or LIST)
    return out


def named(paths):
    """The first few of paths, and how many more there are."""
    more = len(paths) - SHOWN
    return ', '.join(map(str, paths[:SHOWN])) + (f' (+{more})' if more > 0 else '')


def message(paths):
    return TEXT.format(paths=named(paths))
