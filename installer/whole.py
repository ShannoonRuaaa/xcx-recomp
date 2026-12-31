"""Whether the unpacked release is whole.

An unpack that stops early, or one over an older release's folder, leaves files missing or old ones among the new. The
package therefore brings a list of its files with their sizes (LIST; tools/make_release.py writes it), and Check
compares the folder with it (installer/steps.py). Extra files are fine: a player's own, or an older release's.

Imports nothing of ours, so installer/__main__.py can ask when another module is the file that is missing.
"""
from pathlib import Path

LIST = 'installer/release-files.txt'   # "<size> <path>" lines
FOLDERS = ('bin', 'installer', 'llvm', 'mods', 'python', 'recomp', 'runtime', 'tools')   # what the steps use
FILES = ('VERSION',)
SHOWN = 3


def shipped(root):
    """{path: size} of the files the list holds, from the folder itself. Python rewrites its caches: not listed."""
    root = Path(root)
    found = [p for d in FOLDERS for p in (root / d).rglob('*')] + [root / f for f in FILES]
    return {rel: p.stat().st_size for p in found if p.is_file()
            for rel in [p.relative_to(root).as_posix()] if '__pycache__' not in rel and rel != LIST}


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
