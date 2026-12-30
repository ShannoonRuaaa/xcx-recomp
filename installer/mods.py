"""The mod manager: install, remove, turn on and turn off mods in an install folder's mods/.

    python -m installer.mods --dest DIR list                 installed mods and the library, as JSON
    python -m installer.mods --dest DIR install ID           from the library (github.com/jmars125/xcx-recomp-mods)
    python -m installer.mods --dest DIR install ID --file FILE   a library mod the player downloaded from its page
    python -m installer.mods --dest DIR add FILE [--id ID] [--top FOLDER] [--yes]   a mod archive downloaded by hand
        install and add take --replace: yes to replacing a folder that may be somebody's only copy (it is kept)
    python -m installer.mods --dest DIR remove|enable|disable ID

Two kinds of mod, as the library's index-4.json lists them (INDEX_FILE):
  lua    mods/<id>/ with mod.ini and main.lua, run by runtime/mods.c. On when listed in mods/enabled.txt; installed
         ones are also listed in mods/catalog.txt so the game's Mods page shows them while off. Read at start-up.
         A mod whose mod.json names the script switches in both lists.
  romfs  mods/<id>/romfs/<game path>, files in place of the game's own (runtime/romfs_mods.c). On when listed in
         mods/romfs-enabled.txt, which the game reads again twice a second, so they switch while it runs. Earlier
         lines win when two mods have the same file (the game merges data tables, bdat/*.bdat, paints the world's
         region map, zone/zone0001.atr, and combines placement files, gimmick/<zone>/arrangement_*.gimk, instead:
         runtime/bdat_merge.c, runtime/gimk_merge.c); a mod turned on goes last, at the lowest priority (as in the
         game's Mods tab), and is
         moved up there if it should win. A mod.json without a romfs folder (rules or data alone) is one too.
A game-file mod comes from its author's page as a zip or RAR (installer/archive.py), ideally in the Switch layout:
romfs/<path>, or romfs/mod/<path> for mods made for the XCXDE mod loader, possibly inside top folders
(atmosphere/contents/<title id>/romfs). exefs/ (Switch code) is not used. An archive without a romfs folder is read by
installer/mod_layout.py, which finds the game's folders in it by the install's own game files and says what it will
install; the window shows that before anything is written. The files the game reads from the mod's own folder (mod.json,
cheats/, minimap/, mapscreen/, collectopedia/: mod_layout.MOD_ROOT) go to mods/<id>/ beside romfs/, from beside the
archive's romfs folder. A library download must match the library's size and SHA-256 before anything is unpacked. Some
sites allow downloads only from their own page ("download": "manual" in the index): the player downloads the file there
and picks it, and the same size and SHA-256 check applies. A mod unpacked into mods/ by hand in any of those layouts is
moved to mods/<id>/romfs the next time the mods are listed (normalise).

A library entry may come in parts ("parts" in the index): a full version and optional pieces, each its own file, as
mods on Nexus Mods often do. Each part the player installs is a mod of its own, <entry id>.<part id>, so it switches
on and off by itself and the game's mods combine like any others; its library.ini names the entry (group) and the
part, and a part that already contains others lists them (includes), so the window can warn when both are on. Files
the player picks are matched to parts by SHA-256, whatever their names or order.

A folder an install replaces is deleted only when it holds what an install put there and nobody changed since
(library.ini's "content", copy_why). For any other one, and for another mod with the same id, AskReplace is raised first; with a
yes the folder is kept in mods/.previous. The game does the same (runtime/mod_library.c).

mods/library.json records what this manager installed (kind, version, name) so updates and removals know the kind.
mods/capabilities.txt is the game's: what the build registered for mod.json "requires" (read_capabilities).
mods/mod-status.txt is the game's too: each enabled mod's state at its last start (last_status), and
mods/mod-notice.txt the set of mods its start notice last told of (runtime/mod_whole.c).
"""
import argparse
import errno
import hashlib
import json
import os
import re
import shutil
import stat
import sys
import struct
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib
from pathlib import Path

from . import archive, mod_folders, mod_layout
from . import state as statefile
from .archive import rename
from .game_paths import GamePaths
from .events import GAME_EXE
from .layout import is_release, mod_folders_of
from .mod_folders import is_link, valid_id

LIBRARY = 'https://raw.githubusercontent.com/jmars125/xcx-recomp-mods/main/'
# The library publishes three lists. index.json (format 2) holds only what every released manager installs: Lua mods and
# game-file mods downloaded as one zip. index-3.json (format 3) also holds those downloaded from their own page
# ("download": "manual"), in parts, or as RAR ("archive": "rar"). index-4.json (format 4) holds every entry, with its
# catalog page ("about"), the files a hosted mod brings in folders, what it needs from the game ("needs") and the way it
# is installed ("install", up to INSTALL_WAYS here). This manager and the game read the last one, and an older one of a library
# without it. An index given by --mods-index may be any of them.
INDEX_FILE = 'index-4.json'
INDEX_FALLBACKS = ('index-3.json', 'index.json')
INDEX_FORMATS = (2, 3, 4)
INSTALL_WAYS = 3                 # 2: a hosted mod may also bring .wasm files, texts and a tutorial's pictures. 3: and has its game
                                 # files in a zip on its own page ("zip"; mod_layout.game_files_plan)
ZIP_MAX = 1 << 30                # bytes of that zip (runtime/mod_library.c, ZIP_MAX)
INDEX_MAX_ENTRIES = 5000
INDEX_MAX = 64 << 20             # bytes of a list. runtime/mod_library.c, INDEX_MAX
AGENT = 'XCX-Setup-mods'
CARD_MAX = 1 << 20              # the longest mod.json (runtime/mod_page.c, JSON_MAX)
UNPACK_LIMIT = 16 << 30          # bytes a game-file mod may unpack to
# What a mod hosted in the library may bring (package_name, package_ok)
PACKAGE_FILES = 64
PACKAGE_MAX = 16 << 20           # bytes together
PACKAGE_WHOLE = {'mod.ini', 'mod.json', 'main.lua', 'info.ini', 'LICENSE', 'LICENSE.txt'}
PACKAGE_DOCS = ('README.md', 'README.*.md', 'CHANGELOG.md', 'CHANGELOG.*.md')
PACKAGE_PICTURE = re.compile(r'(?:pictures|card)(?:/[a-z0-9_-][a-z0-9_.-]*)+\.(?:png|jpg)\Z')
PACKAGE_COLLECTION = re.compile(r'collections/[a-z0-9_-][a-z0-9_.-]*\.json\Z')
PACKAGE_WASM = re.compile(r'[a-z0-9_-]{1,58}\.wasm\Z')
PACKAGE_WASM_MAX = 1 << 20       # bytes of one (runtime/wasm_check.c, FILE_MAX)
PACKAGE_TEXT = re.compile(r'(?:text/(?:words|[a-z]{2,3}(?:-(?:[A-Z]{2}|[A-Z][a-z]{3}))?)\.json|tutorial/[a-z0-9_-]+\.jpg)\Z')
CHUNK = 1 << 20


class ModError(Exception):
    """A failure to show the player; the text is English, the window maps the id to its catalog."""

    def __init__(self, id, /, **params):   # params may have an id of their own
        super().__init__(id)
        self.id, self.params = id, params


class AskReplace(ModError):
    """An install stopped before it replaced mods/<mid>: another mod has the id ('other'), the folder was put there by hand
    ('hand'), its files changed after their install ('changed'), or it was installed before installs kept a record of
    their files ('unknown'). The same call goes on with replace; the folder is kept in mods/.previous."""

    def __init__(self, why, mid, **params):
        full = ' '.join(t for t in (params['new'], params['version']) if t)   # an archive often says no version
        super().__init__('mods.ask_other_nobody' if why == 'other' and not params['author'] else 'mods.ask_' + why, full=full, **params)
        self.why, self.mid = why, mid


def slug(text):
    """A mod id made from a folder or file name: ASCII letters and digits lowercased, anything else a '-', 'mod-' in
    front when it does not start with a letter or is a device's name, at most 64 characters. runtime/mod_library.c, slug, is the same."""
    s = ''.join(ch if ch.isascii() and (ch.isalnum() or ch in '._') else '-' for ch in text.lower())
    while '--' in s:
        s = s.replace('--', '-')
    s = s.strip('-._')
    s = s if s and 'a' <= s[0] <= 'z' and not mod_folders.device_name(s) else f'mod-{s}'.rstrip('-')
    return s[:64].rstrip('-._')


# ---- files ---------------------------------------------------------------------------------------------------------

def mods_dir(dest):
    return Path(dest) / 'mods'


def read_list(path):
    try:
        text = path.read_text(encoding='utf-8')
    except FileNotFoundError:
        return []
    return [line.strip() for line in text.splitlines() if line.strip() and not line.startswith('#')]


def write_text(path, text):
    """Writes through a temp file and a rename, so the game never reads half a list. The game may hold the file open
    for a moment while it reads it; the rename is tried again then."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + '.new')
    tmp.write_text(text, encoding='utf-8', newline='\n')
    replace_file(tmp, path)


def replace_file(tmp, path):
    for attempt in range(20):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:
            if attempt == 19:
                raise
            time.sleep(0.05)


def write_list(path, ids):
    write_text(path, ''.join(i + '\n' for i in ids))


def load_record(root):
    try:
        data = json.loads((root / 'library.json').read_text(encoding='utf-8'))
        return {k: v for k, v in data.items() if isinstance(v, dict)} if isinstance(data, dict) else {}
    except (FileNotFoundError, ValueError):
        return {}


def save_record(root, record):
    write_text(root / 'library.json', json.dumps(record, indent=1, sort_keys=True) + '\n')


def kind_of(root, mid, record=None):
    """'romfs', 'lua' or None, by what is in the folder, as the game (runtime/mod_library.c, scan_entry): an update made there
    may have changed it, and library.json is this manager's. That one is asked where the folder says nothing."""
    folder = root / mid
    if (folder / 'romfs').is_dir():
        return 'romfs'
    if (folder / 'mod.ini').is_file() or script_mod(folder):
        return 'lua'
    if data_only(folder):
        return 'romfs'
    return ((load_record(root) if record is None else record).get(mid) or {}).get('kind')


def data_only(folder):
    """A mod without files of the game's, such as one of rules alone (docs/mod-logic.md): a mod.json that names no
    script, no mod.ini, and no romfs folder below it (one that normalise could not use: it says why). A link is not
    followed, as the game follows none here: a linked mod.json is none, a linked romfs is one that can't be used. It switches in
    romfs-enabled.txt as a game-file mod does. runtime/mod_library.c, data_only, is the same."""
    card, romfs = folder / 'mod.json', folder / 'romfs'
    return (not (folder / 'mod.ini').is_file() and card.is_file() and not card.is_symlink() and not script_mod(folder)
            and not romfs.is_symlink() and not find_romfs(folder))


JSON_TOKEN = re.compile(rb'"((?:\\.|[^"\\])*)("?)|[{}\[\]]', re.DOTALL)
JSON_SCRIPT = re.compile(rb'[ \t\r\n]*:[ \t\r\n]*"([^"\\]*)"')
JSON_MEMBER = re.compile(rb'[ \t\r\n]*:')


def top_member(data, key):
    """Where the value of a mod.json's first top-level member of this name begins in its bytes, or None. Found as the game finds it
    (runtime/mod_json.h, json_at): neither a byte order mark nor JSON that is wrong elsewhere hides it."""
    depth = at = 0
    while token := JSON_TOKEN.search(data, at):
        at = token.end()
        if token[1] is None:
            depth += 1 if token[0] in b'{[' else -1
        elif not token[2]:   # a string without its end
            return None
        elif depth == 1 and token[1] == key and JSON_MEMBER.match(data, at):
            return at
    return None


def names_script(data, key=b'script', kinds=(b'.lua', b'.wasm')):
    """Whether the bytes of a mod.json name a script (runtime/mod_json.h, json_names_script). A strict reader here would call a mod
    harmless whose code the game runs. key, kinds: another key and its file's endings."""
    at = top_member(data, key)
    value = JSON_SCRIPT.match(data, at) if at is not None else None
    return bool(value) and any(len(value[1]) > len(k) and value[1].endswith(k) for k in kinds)


def script_mod(folder):
    """A script mod described by its mod.json (runtime/mod_package.c, json_manifest): no mod.ini, and a mod.json whose
    top-level "script" names a .lua or .wasm file (runtime/mod_json.h). Its data and rules are a game-file mod's, so it switches
    in both lists. runtime/mod_library.c, script_mod, is the same."""
    if (folder / 'mod.ini').is_file():
        return False
    try:
        if (folder / 'mod.json').stat().st_size > 65536:   # looked at before it is read
            return False
        data = (folder / 'mod.json').read_bytes()
    except OSError:
        return False
    return card_has_script(data)


def card_has_script(data):
    """Whether a mod.json's bytes make its mod a script mod: names_script, in a file the game reads."""
    return len(data) <= 65536 and b'\0' not in data and names_script(data)


def card_has_program(data):
    """card_has_script, or its "draw" names a .wasm file (runtime/mod_draw.c), or it has a "menu", a page
    (runtime/mod_screen.c): all are run from the mod's own folder."""
    # the script's limit is not this one's
    return card_has_script(data) or names_script(data, b'draw', (b'.wasm',)) or top_member(data, b'menu') is not None


SAVES_WHICH = ('every', 'new', 'marked')


def saves_need(folder, lang='en'):
    """What an installed mod says about the saves made with it ("saves_need" in its mod.json, docs/mod-state.md):
    (which, text), the text in lang when its card translates it, '' when it gives none. None for a mod that says nothing
    and for a declaration the game leaves out (runtime/mod_state.c, read_saves_need), as far as it shows here."""
    try:
        if (folder / 'mod.json').stat().st_size > 1 << 20:
            return None
        data = (folder / 'mod.json').read_bytes()
        if len(data) > 65536 and names_script(data):   # past the Lua host's limit: the mod doesn't run
            return None
        top = json.loads(data.decode('utf-8-sig'))
    except (OSError, ValueError, RecursionError):   # the last: lists nested thousands deep
        return None
    need = top.get('saves_need') if isinstance(top, dict) else None
    if not isinstance(need, dict) or need.get('which') not in SAVES_WHICH:
        return None
    flag = need.get('flag')
    if not (isinstance(flag, str) and flag) if need['which'] == 'marked' else 'flag' in need:
        return None
    if need['which'] == 'marked' and (folder / 'mod.ini').is_file():   # that kind's flags are not kept
        return None

    def sentence(text):
        return ' '.join(text.split()) if isinstance(text, str) and len(text.encode('utf-8', 'replace')) < 400 else ''
    tr = top
    for key in ('card', 'text', lang):
        tr = tr.get(key) if isinstance(tr, dict) else None
    return need['which'], sentence(tr.get('saves_need') if isinstance(tr, dict) else '') or sentence(need.get('text'))


LISTS = {'romfs': 'romfs-enabled.txt', 'lua': 'enabled.txt'}
# The Lua mods the game runs at once (runtime/mod_settings.h, MOD_LIMIT): runtime/mod_package.c runs the first 64 in
# enabled.txt and leaves the rest off. set_enabled refuses one more, as the game's Mods tab does
# (runtime/mod_library.c, set_enabled_now), and installed() notes the ones a list edited by hand leaves off.
LUA_ON_MAX = 64


def lua_on(root):
    """The Lua mods enabled.txt turns on, each once, in its order (the game counts them so)."""
    out = []
    for i in read_list(root / 'enabled.txt'):
        if valid_id(i) and i not in out:
            out.append(i)
    return out


# ---- mods put in mods/ by hand ---------------------------------------------------------------------------------------
# A player unpacks a mod's download into mods/ as it comes: a folder named after the mod ("Unburger Patch"), the
# Switch SD card layout (atmosphere/contents/<title id>/romfs, <title id>/romfs, contents/<title id>/romfs) or a bare
# romfs/. normalise moves each such folder to mods/<id>/romfs, the one layout the game reads, and names every folder
# it leaves alone with the reason. What the game reads from the mod's own folder (mod_layout.MOD_ROOT) moves from
# beside the romfs folder to mods/<id>/ with it. runtime/mod_library.c, normalise, does the same when the F1 Mods tab
# reads the folder; the two follow the same rules, so either one's result looks the same to the other.

TITLE_ID = mod_layout.TITLE_ID   # Xenoblade Chronicles X: Definitive Edition
SEARCH_DEPTH = 4                  # folders below the top one in which a romfs folder is looked for
WRAPPERS = {'romfs', 'atmosphere', 'contents'}   # top folder names that say nothing about the mod
# The files the game and this manager keep in mods/ itself, beside the mods' folders
MODS_FILES = ('library.json', 'enabled.txt', 'romfs-enabled.txt', 'providers-enabled.txt', 'cheats-enabled.txt', 'catalog.txt',
              'builtin-mods.txt', 'capabilities.txt', 'carried.txt', 'mod-notice.txt', 'mod-status.txt')


def file_of_ours(mid):
    """Whether a folder mods/<mid> would have the name of one of those files, or of one while it is written (name.new)."""
    return isinstance(mid, str) and any(mid == name or mid.startswith(name + '.') for name in MODS_FILES)




is_title_id = mod_layout.is_title_id


def find_romfs(folder, depth=SEARCH_DEPTH):
    """The romfs folders below folder (not inside one another), nearest first; at most two are looked for."""
    found, level = [], [folder]
    for _ in range(depth):
        nxt = []
        for d in level:
            try:
                subs = sorted((p for p in d.iterdir() if p.is_dir() and not p.is_symlink()), key=lambda p: p.name)
            except OSError:
                continue
            for p in subs:
                (found if p.name.lower() == 'romfs' else nxt).append(p)
        if found or not nxt:
            break
        level = nxt
    return found


def other_game(rel_parts):
    """The title id of another game in a path below mods/, else None."""
    return next((p for p in rel_parts if is_title_id(p) and p.lower() != TITLE_ID), None)


def free_id(root, base, folder=None, ours=()):
    """base, or base-2, base-3 ...: the first name not taken in root and not one of ours. folder itself does not count, so
    on a file system that ignores case "Uncensor" becomes "uncensor"."""
    def taken(mid):
        if mid in ours:
            return True
        p = root / mid
        if folder is not None and p.exists() and os.path.samefile(p, folder):
            return False
        return p.exists() or p.is_symlink()
    mid, n = base, 2
    while taken(mid):
        suffix = f'-{n}'
        mid, n = base[:64 - len(suffix)] + suffix, n + 1
    return mid


def is_loader(romfs):
    """Whether romfs holds just a folder named mod: the XCXDE mod loader's layout, romfs/mod/<game path>."""
    try:
        entries = list(romfs.iterdir())
    except OSError:
        return False
    return len(entries) == 1 and entries[0].is_dir() and entries[0].name.lower() == 'mod'


# The places of a mod folder's Atmosphere cheat files, as runtime/cheats.c (load_mod) and tools/cheats.py look for them.
CHEAT_PLACES = ('cheats', 'atmosphere/contents/0100453019AA8000/cheats', 'contents/0100453019AA8000/cheats',
                '0100453019AA8000/cheats')


def has_cheats(folder):
    """Whether a folder of the mods folder holds cheat files: the game reads it for the Cheats tab, not as a mod."""
    return any((folder / where).is_dir() for where in CHEAT_PLACES)


def lift_root_files(old, final):
    """Moves what the game reads from a mod's own folder (mod_layout.MOD_ROOT: mod.json, cheats/, card/ and the rest)
    from old, the folder that holds the mod's romfs folder, to final, the mod's folder (old itself: a name in another
    case gets the game's spelling), where nothing of that name is yet. Names match in any case (the exact spelling
    first, else the first in sorted order). Runs before the romfs folder moves (and, for a folder named after the mod,
    before it is renamed), so a failed move (an OSError) leaves the romfs folder where the next listing finds it again
    and retries."""
    names = sorted(p.name for p in old.iterdir())
    for entry in mod_layout.MOD_ROOT:
        found = {}   # spelling in the mod's folder -> name here; several for an entry with a language in it
        for name in names:
            want = mod_layout.root_name(entry, name)
            if want and (want not in found or name == want):
                found[want] = name
        for want, name in found.items():
            src, dst = old / name, final / want
            kind_ok = src.is_dir() if entry.endswith('/') else src.is_file()
            if kind_ok and not is_link(src) and not (dst.exists() or dst.is_symlink()):
                os.replace(src, dst)


def normalise(root):
    """Moves the mods put in root by hand to root/<id>/romfs. Returns [(catalog id, params)]: a 'mods.moved' line for
    each folder moved, a 'mods.skip_*' line for each one left alone."""
    notes = []
    try:
        names = sorted(p.name for p in root.iterdir())
    except OSError:
        return notes
    for name in names:
        top = root / name
        if name.startswith('.') or top.is_symlink():
            continue
        if top.is_file():
            if name.lower().endswith('.zip'):
                notes.append(('mods.skip_zip', {'folder': name}))
            continue
        if not top.is_dir():
            continue
        if valid_id(name) and (top / 'mod.ini').is_file():
            continue
        if (top / 'mod.ini').is_file():
            notes.append((f"mods.skip_{'device' if mod_folders.device_name(name.lower()) else 'lua'}_name", {'folder': name}))
            continue
        if name.lower() == 'romfs':
            romfs = top
        else:
            found = find_romfs(top)
            if not found:
                if has_cheats(top):   # a folder of cheats only is the Cheats tab's (runtime/cheats.c)
                    continue
                if script_mod(top):   # a script mod described by its mod.json: left where it is
                    if mod_folders.device_name(name.lower()):
                        notes.append(('mods.skip_device_name', {'folder': name}))
                    elif not valid_id(name):
                        notes.append(('mods.skip_lua_name', {'folder': name}))
                    continue
                if data_only(top):   # a mod of data or rules alone: the same
                    if mod_folders.device_name(name.lower()):
                        notes.append(('mods.skip_device_name', {'folder': name}))
                    elif not valid_id(name):
                        notes.append(('mods.skip_data_name', {'folder': name}))
                    continue
                notes.append(('mods.skip_no_romfs', {'folder': name}))
                continue
            if len(found) > 1:
                notes.append(('mods.skip_two_romfs', {'folder': name}))
                continue
            romfs = found[0]
        rel = romfs.relative_to(root).parts
        title = other_game(rel)
        if title:
            notes.append(('mods.skip_other_game', {'folder': name, 'title': title}))
            continue
        if valid_id(name) and rel == (name, 'romfs') and not is_loader(romfs):
            continue   # already mods/<id>/romfs
        generic = name.lower() in WRAPPERS or is_title_id(name)
        mid = free_id(root, 'romfs-mod') if generic else name if valid_id(name) else free_id(
            root, slug(name), top, ours=carried_ids())   # never ours, also while our folder is missing
        final = root / mid
        try:
            if name.lower() == 'romfs':          # the folder is the mod's romfs
                final.mkdir()
                os.replace(top, final / 'romfs')
            elif generic:                         # atmosphere/..., contents/..., <title id>/...: kept whole inside
                final.mkdir()
                os.replace(top, final / name)
                lift_root_files(final.joinpath(*rel[:-1]), final)
                os.replace(final.joinpath(*rel), final / 'romfs')
            else:                                 # a folder named after the mod
                lift_root_files(top.joinpath(*rel[1:-1]), top)   # before the rename, so a failure keeps the name
                if mid != name:
                    os.replace(top, final)
                if rel[1:] != ('romfs',):
                    os.replace(final.joinpath(*rel[1:]), final / 'romfs')
            if is_loader(final / 'romfs'):
                tmp = final / '.romfs-loader'
                os.replace(final / 'romfs', tmp)
                os.replace(next(tmp.iterdir()), final / 'romfs')
                tmp.rmdir()
            if not (final / 'library.ini').exists():
                write_info(final, 'romfs', mid if generic or name.lower() == 'romfs' else name, source='folder')
        except OSError as e:
            notes.append(('mods.skip_move_failed', {'folder': name, 'detail': str(e)}))
            continue
        notes.append(('mods.moved', {'folder': name, 'id': mid}))
    return notes


# ---- mods that need a capability (mod.json "requires", docs/mod-state.md "Mods that need a capability") ---------------
# The game leaves out a game-file mod whose mod.json requires a capability the build doesn't have or has off
# (runtime/mod_state.c, mod_requires_unmet); its Mods tab shows it as on but not loaded. Setup can't know what a build
# has, so the game writes what it registered at boot to mods/capabilities.txt (mod_capabilities_publish), and the
# window reads that. Without the file, or with one older than the game (the game never ran, a build from before the
# file, or an update not yet started), the window says only what the mod needs.
CAPABILITIES = 'capabilities.txt'


def read_regular(path, limit, empty=False):
    """The bytes of path when it is a regular file of 1 byte (0 with empty) up to limit - 1, after links (as the
    game's plat_file_read takes a file), else None: a FIFO, a device or a huge file is never opened."""
    try:
        st = os.stat(path)
        if not stat.S_ISREG(st.st_mode) or not (0 if empty else 1) <= st.st_size < limit:
            return None
        with open(path, 'rb') as f:
            return f.read(st.st_size)   # not limit: read(n) sets n bytes aside whatever the file holds
    except OSError:
        return None


CAPABILITIES_MAX = 64 << 10   # the game writes about 2.4 KB at most (32 names)


def read_capabilities(root, exe=None):
    """{name: on} from root/capabilities.txt; None when there is no such file (Setup then can't tell), or when it is
    older than exe, the game: the game rewrites it at each start, so an older one is from another build (an update not
    yet started, or an older release that doesn't write it). One dated in the future (more than a minute: not one the
    game wrote) is not used either, nor one that is no regular file or is far bigger than the game writes."""
    path = Path(root) / CAPABILITIES
    try:
        written = path.stat().st_mtime
        if written > time.time() + 60 or (exe is not None and written < Path(exe).stat().st_mtime):
            return None
    except OSError:
        return None
    data = read_regular(path, CAPABILITIES_MAX, empty=True)
    if data is None:
        return None
    text = data.decode('utf-8', errors='replace')
    caps = {}
    for line in text.splitlines():
        words = line.split()   # name and on/off; words after them are for later builds
        if len(words) >= 2 and not line.startswith('#') and words[1] in ('on', 'off'):
            caps[words[0]] = words[1] == 'on'
    return caps


class _Scan:
    """mod_state.c's JSON reader (jws, jlit, jstr, jskip, jmember) over bytes, the same steps in the same order, so a
    mod.json with a mistake in it gets the game's verdict here too. Strings are their raw bytes, escapes as written."""
    SPACE, BARE_END = b' \n\r\t', b',}] \n\r\t\0'   # strchr in jskip also stops at a NUL byte
    DEPTH = 32

    def __init__(self, data, p):
        self.b, self.p, self.bad, self.depth = data, p, False, 0

    def ws(self):
        while self.p < len(self.b) and self.b[self.p] in self.SPACE:
            self.p += 1

    def lit(self, ch):
        self.ws()
        if self.p < len(self.b) and self.b[self.p] == ord(ch):
            self.p += 1
            return True
        return False

    def str(self):
        self.ws()
        if self.p >= len(self.b) or self.b[self.p] != ord('"'):
            self.bad = True
            return None
        self.p += 1
        start = self.p
        while self.p < len(self.b) and self.b[self.p] != ord('"'):
            self.p += 2 if self.b[self.p] == ord('\\') and self.p + 1 < len(self.b) else 1
        if self.p >= len(self.b):
            self.bad = True
            return None
        self.p += 1
        return self.b[start:self.p - 1]

    def skip_body(self, close):
        self.depth += 1
        if self.depth > self.DEPTH:
            self.bad = True
            return
        if self.lit(close):
            self.depth -= 1
            return
        while True:
            if close == '}' and (self.str() is None or not self.lit(':')):
                self.bad = True
                return
            self.skip()
            if self.bad or not self.lit(','):
                break
        if not self.lit(close):
            self.bad = True
        self.depth -= 1

    def skip(self):
        self.ws()
        if self.p >= len(self.b):
            self.bad = True
            return
        ch = self.b[self.p]
        if ch == ord('"'):
            self.str()
        elif ch in (ord('{'), ord('[')):
            self.p += 1
            self.skip_body('}' if ch == ord('{') else ']')
        else:
            start = self.p
            while self.p < len(self.b) and self.b[self.p] not in self.BARE_END:
                self.p += 1
            if self.p == start:
                self.bad = True

    def member(self, first):
        """The next member's key (the scan at its value), or None at the end or on a mistake (bad set)."""
        if first:
            if self.lit('}'):
                return None
        elif not self.lit(','):
            if not self.lit('}'):
                self.bad = True
            return None
        key = self.str()
        if key is not None and self.lit(':'):
            return key
        self.bad = True
        return None


def capability_name_ok(raw):
    """mod_state.c's mod_id_ok on a name's raw bytes: a lowercase letter, then letters, digits and . _ -, at most 63."""
    return (0 < len(raw) <= 63 and ord('a') <= raw[0] <= ord('z')
            and all(ord('a') <= c <= ord('z') or ord('0') <= c <= ord('9') or c in b'._-' for c in raw))


def requires_unmet(folder, caps):
    """As runtime/mod_state.c's mod_requires_unmet, with caps ({name: on}) standing for what the build registered:
    (1, [names it lacks]) when the mod's mod.json requires one that caps doesn't have on; (2, []) when its requires is
    not a list of names, or the file is not JSON before its requires but names one; (0, []) when it needs nothing it
    lacks, has no mod.json, or one that is not JSON and names no requires. Either of the first two: the game leaves the
    mod out."""
    data = read_regular(Path(folder) / 'mod.json', 1 << 30)   # plat_file_read's limit; past it, read as missing
    if data is None or b'"requires"' not in data:   # no key can be requires raw without these bytes: needs nothing
        return 0, []
    j = _Scan(data, 3 if data.startswith(b'\xef\xbb\xbf') else 0)
    lacks, seen, bad, first = [], False, False, True
    if not j.lit('{'):
        j.bad = True
    while not j.bad and not lacks and not bad:
        key = j.member(first)
        first = False
        if key is None:
            break
        if key != b'requires':
            j.skip()
            continue
        seen = True
        ok = j.lit('[')
        if ok and not j.lit(']'):
            while True:
                raw = j.str()
                if raw is None or not capability_name_ok(raw):
                    ok = False
                    break
                if not caps.get(raw.decode('ascii')):
                    lacks.append(raw.decode('ascii'))   # unknown to the build, or off
                if not j.lit(','):
                    break
            if ok and not j.lit(']'):
                ok = False
        bad = not ok
    if j.bad and not seen and not bad:
        bad = b'"requires"' in data   # a mistake elsewhere in the file never loads the mod either
    if bad:
        return 2, []
    return (1, lacks) if lacks else (0, [])


def installed(dest, notes=None):
    """[{id, kind, version, name, enabled}] for every mod folder, the manager's or one put there by hand, and for a
    game-file mod needs (needs_of). Folders put there in another layout are moved first (normalise); notes, a list,
    gets its lines."""
    root = mods_dir(dest)
    if not root.is_dir():
        return []
    settle_leftovers(root)
    found = normalise(root)
    if notes is not None:
        notes.extend(found)
        lua = lua_on(root)
        if len(lua) > LUA_ON_MAX:
            notes.append(('mods.lua_over_limit', {'mods': ', '.join(lua[LUA_ON_MAX:]), 'max': LUA_ON_MAX}))
    record = load_record(root)
    on = {k: set(read_list(root / f)) for k, f in LISTS.items()}
    caps = game_capabilities(dest)
    shipped = builtin_ids(root)
    last = last_status(root)
    out = []
    for folder in sorted(p for p in root.iterdir() if p.is_dir() and valid_id(p.name)):
        kind = kind_of(root, folder.name, record)
        if not kind:
            continue
        rec = dict(record.get(folder.name, {}), **read_info(folder))   # library.ini is the newer word
        row = {'id': folder.name, 'kind': kind, 'version': rec.get('version') or manifest_says(folder)['version'],
               'name': rec.get('name') or folder.name, 'enabled': folder.name in on.get(kind, ()),
               'builtin': folder.name in shipped, 'descriptions': local_descriptions(rec),
               'author': rec.get('author', '')}
        if kind == 'romfs':
            row['needs'] = needs_of(folder, caps)
            state, why = last.get(folder.name, ('', ''))
            row['unfit'] = why if state == 'not applied' else None
        elif script_mod(folder):   # a .wasm the game can't use, say
            state, why = last.get(folder.name, ('', ''))
            row['unfit'] = why if state == 'not applied' else None
        out.append(row)
    return out


def local_descriptions(info):
    """A mod's own description from its library.ini, by language ({'en': .., 'zh-Hans': ..}; only the ones it has):
    description, description.zh-Hans. Built-in mods carry them; the library's text wins otherwise."""
    out = {}
    for lang, key in (('en', 'description'), ('zh-Hans', 'description.zh-Hans')):
        if info.get(key):
            out[lang] = info[key]
    return out


STATUS_FILE = 'mod-status.txt'


def last_status(root):
    """What the game said of each enabled mod at its last start (mods/mod-status.txt, runtime/romfs_mods.c
    write_status): {folder: (state, reason)}. "not applied" is a mod that is all or nothing with a file that doesn't
    fit the game, made for another game version (runtime/mod_whole.c), or with a .wasm the game can't use; the window shows its reason."""
    try:
        text = (Path(root) / STATUS_FILE).read_text(encoding='utf-8', errors='replace')
    except OSError:
        return {}
    out = {}
    for line in text.splitlines():
        cols = line.split('\t')
        if len(cols) == 3 and not line.startswith('#') and valid_id(cols[0]):
            out[cols[0]] = (cols[1], cols[2])
    return out


BUILTIN_RECORD = 'builtin-mods.txt'


def carried_ids():
    """The ids of our own mods this Setup installs (installer/mod_folders.py), whether their folders are there or not."""
    setup = Path(__file__).resolve().parent.parent
    return set(mod_folders.ids(mod_folders_of(setup, not is_release(setup))))


def builtin_ids(root):
    """The ids of the mods in root that come with the build. Those Setup installs (installer/mod_folders.py): the ones
    this Setup carries or the install's record names, while the folder is ours; a copy under another id is an ordinary
    mod. And those the game itself installs, which it lists in mods/builtin-mods.txt at every start
    (runtime/builtin_mods.c); Setup never writes that file, as an older build deletes the folders of ids in it that it
    doesn't have."""
    root = Path(root)
    try:
        text = (root / BUILTIN_RECORD).read_text(encoding='utf-8', errors='replace')
    except OSError:
        text = ''
    out = {s for s in (line.strip() for line in text.splitlines()) if s and not s.startswith('#') and valid_id(s)}
    ours = carried_ids()
    try:
        record = ((statefile.load(root.parent) or {}).get('steps') or {}).get('mods')
        ours |= {i for i in (record.get('folders') or ()) if valid_id(i)} if isinstance(record, dict) else set()
    except statefile.StateError:
        pass
    return out | {i for i in ours if mod_folders.is_ours(root / i)}


def reserved_ids(root):
    """The ids nothing may be installed under: builtin_ids, and those this Setup carries also while their folder is missing or is
    somebody else's mod (which stays an ordinary one: is_builtin). Setup puts ours back there."""
    return builtin_ids(root) | carried_ids()


def is_builtin(dest, mid):
    """A mod that comes with the build: it can't be downloaded again, so it can be turned off but not removed."""
    return bool(valid_id(mid) and mid in builtin_ids(mods_dir(dest)))


def needs_of(folder, caps):
    """What a game-file mod needs that the build lacks, for the window: None when nothing, else {'names': 'a, b' or
    '', 'bad': the requires is not a list of names, 'known': caps came from the game's capabilities.txt}. Without the
    file every name the mod requires counts as lacking: what it needs, not whether the build has it."""
    unmet, lacks = requires_unmet(folder, caps or {})
    if not unmet:
        return None
    return {'names': ', '.join(lacks), 'bad': unmet == 2, 'known': caps is not None}


# ---- library -------------------------------------------------------------------------------------------------------

def opener(url):
    """An https URL opened; a redirect to anything but https is refused before anything is read from it."""
    if url.startswith('file:') and os.environ.get('XCX_MOD_TEST_FILES'):   # tests install from disk
        return open(url[5:], 'rb')
    if not url.startswith('https://'):
        raise ModError('mods.bad_link', url=url)
    r = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': AGENT}), timeout=60)
    if not r.geturl().startswith('https://'):
        r.close()
        raise ModError('mods.bad_link', url=r.geturl())
    return r


def library_base(source=None):
    """Where the library's own files are: GitHub, or for a test (XCX_MOD_TEST_FILES=1, as in runtime/mod_library.c) the
    folder a local index is in."""
    if source and '://' not in source and os.environ.get('XCX_MOD_TEST_FILES'):
        return f'file:{Path(source).resolve().parent.as_posix()}/'
    return LIBRARY


def fetch_index(source=None):
    """The library's entries. source: an https URL or a local index file (--mods-index, tests); default the library
    on GitHub. An http:// or other link is refused (a plain link could be changed on the way)."""
    if source and '://' in source and not source.startswith('https://'):
        raise ModError('mods.index_https', url=source)
    def read(url):
        with opener(url) as r:
            data = r.read(INDEX_MAX + 1)
        if len(data) > INDEX_MAX:
            raise ValueError(f'the list is larger than {INDEX_MAX >> 20} MB')
        return json.loads(data.decode('utf-8'))
    try:
        if source and not source.startswith('https://'):
            data = json.loads(Path(source).read_text(encoding='utf-8'))
        elif source:
            data = read(source)
        else:
            for name in (INDEX_FILE, *INDEX_FALLBACKS):   # a library from before index-4.json has the older ones
                try:
                    data = read(LIBRARY + name)
                    break
                except urllib.error.HTTPError as e:
                    if e.code != 404 or name == INDEX_FALLBACKS[-1]:
                        raise
    except (OSError, ValueError) as e:
        raise ModError('mods.index_failed', detail=str(e)) from e
    if (not isinstance(data, dict) or data.get('format') not in INDEX_FORMATS or not isinstance(data.get('mods'), list)
            or len(data['mods']) > INDEX_MAX_ENTRIES):
        raise ModError('mods.index_format')
    out, taken = [], set()
    for m in data['mods']:
        if not isinstance(m, dict) or not valid_id(m.get('id')) or file_of_ours(m['id']):
            continue
        if data['format'] == 4 and later(m):
            if m['id'] not in taken:
                taken.add(m['id'])
                out.append(later_entry(m))
            continue
        if m.get('kind') not in tuple(LISTS) or not usable_parts(m):   # a tuple: the kind may be a list
            continue
        ids = {m['id']} | ({p['mid'] for p in parts_of(m)} if m['kind'] == 'romfs' else set())
        if ids & taken:   # an id an earlier entry or its parts have: one mod folder can't be two entries
            continue
        taken |= ids
        out.append(index_entry(m, library_base(source)))
    return out


def later(m):
    """Whether only a newer manager can install an entry of index-4.json. Asked before its kind and files, which a later
    way may spell differently. runtime/mod_library.c, entry, is the same."""
    way = m.get('install', 1)
    return type(way) is not int or not 0 <= way <= INSTALL_WAYS


def later_entry(m):
    """Such an entry as the manager keeps it: what the window shows, and "wants" None (lacking: a newer version). Its kind
    is one the window knows; its files, parts and links are left out, but for the size and hash of a zip (refuse_listed)."""
    texts = ('id', 'name', 'version', 'author', 'description', 'notes', 'homepage')
    out = {k: m[k] for k in texts if isinstance(m.get(k), str)}
    z, about = m.get('zip'), m.get('about') if isinstance(m.get('about'), dict) else None
    if isinstance(z, dict) and type(z.get('size')) is int and isinstance(z.get('sha256'), str):
        out['zip'] = {'size': z['size'], 'sha256': z['sha256']}
    return index_entry(dict(out, kind=m['kind'] if m.get('kind') in ('lua', 'romfs') else 'romfs', install=None, about=about), LIBRARY)


def index_entry(m, base):
    """An entry as the manager keeps it: "wants", the capabilities it needs from the game (None for one this manager
    can't install: a later way, or needs it can't read), "base", where a hosted mod's files are, "descriptions",
    its page's one-line text by language, and "no_coop", whether the page says it is not for co-op."""
    out = {k: v for k, v in m.items() if k not in ('needs', 'about', 'pictures')}
    needs, way = m.get('needs', []), m.get('install', 1)
    good = isinstance(needs, list) and all(isinstance(n, str) and n for n in needs) and type(way) is int
    out.update(wants=needs if good and way <= INSTALL_WAYS else None, base=base, descriptions={},
               no_coop=isinstance(m.get('about'), dict) and m['about'].get('coop') == 'never')
    card = m['about'].get('card') if isinstance(m.get('about'), dict) else None
    text = card.get('text') if isinstance(card, dict) else None
    for lang, t in (text.items() if isinstance(text, dict) else ()):
        line = t.get('tagline') if isinstance(t, dict) else None
        if isinstance(line, str) and line.strip():
            out['descriptions'][lang] = ' '.join(line.split())
    return out


def game_capabilities(dest):
    """What the game in dest said it has at its last start (read_capabilities), None when that isn't known."""
    exe = Path(dest) / GAME_EXE
    return read_capabilities(mods_dir(dest), exe if exe.is_file() else None)


def lacking(dest, entry, caps=None):
    """What an entry needs that the game in dest is known not to have: names, or ['?'] for one that only a newer Setup
    installs. [] when nothing is, or when the game never said what it has (read_capabilities)."""
    wants = entry.get('wants', [])
    if wants is None:
        return ['?']
    if wants and caps is None:
        caps = game_capabilities(dest)
    return [n for n in wants if caps is not None and not caps.get(n)]


def package_name(name, way=1):
    """Whether a mod hosted in the library may bring a file of this name: its manifest, its script and what its catalog
    page uses, in the one spelling the game opens; from way 2 on also WebAssembly modules, its texts and its tutorial's
    pictures. way: its entry's "install". runtime/mod_library.c, package_name, is the same."""
    if not isinstance(name, str) or len(name) > 96:
        return False
    if way >= 2 and (PACKAGE_WASM.match(name) or PACKAGE_TEXT.match(name)):
        return True
    if name in PACKAGE_WHOLE or any(mod_layout.root_name(entry, name) == name for entry in PACKAGE_DOCS):
        return True
    return bool(PACKAGE_PICTURE.match(name) or PACKAGE_COLLECTION.match(name))


def package_ok(entry):
    """Whether the files of a hosted mod are ones it may bring, and make a mod: a script for a script mod only (kind
    "lua"): main.lua, or a .wasm, which goes with a mod.json alone. One in a mod of kind "romfs" draws or has a page.
    runtime/mod_library.c, package_ok, is the same."""
    files, way = entry.get('files'), entry.get('install', 1)
    way = way if type(way) is int else 1   # an older list isn't asked for it (later)
    if entry.get('path') != 'mods/' + entry['id'] or not isinstance(files, list) or not 0 < len(files) <= PACKAGE_FILES:
        return False
    for f in files:
        if not (isinstance(f, dict) and package_name(f.get('name'), way) and type(f.get('size')) is int and f['size'] >= 0
                and isinstance(f.get('sha256'), str) and SHA256.match(f['sha256'])):
            return False
    names = {f['name'] for f in files}
    if len(names) != len(files) or sum(f['size'] for f in files) > PACKAGE_MAX:
        return False
    modules = [f for f in files if PACKAGE_WASM.match(f['name'])]
    if modules and ('mod.ini' in names or 'mod.json' not in names or any(f['size'] > PACKAGE_WASM_MAX for f in modules)):
        return False
    if entry['kind'] == 'lua':
        return bool('main.lua' in names or modules) and bool(names & {'mod.ini', 'mod.json'})
    return 'mod.json' in names and not names & {'mod.ini', 'main.lua'}


PART_ID = re.compile(r'[a-z][a-z0-9-]{0,31}\Z')   # the library's rule for part ids (xcx-recomp-mods, its tools)
SHA256 = re.compile(r'[0-9a-fA-F]{64}\Z')


def game_zip(entry):
    """The zip with a hosted mod's game files (way 3), {} for an entry without one."""
    return entry.get('zip') or {}


def game_zip_ok(entry):
    """Whether an entry has such a zip exactly when its way asks for one, on an address and with a size, a SHA-256 the game
    takes too, and is a hosted mod otherwise. runtime/mod_library.c, entry_zip and hosted_ok, are the same."""
    if entry.get('install', 1) != 3:
        return 'zip' not in entry
    z = entry.get('zip')
    return (isinstance(z, dict) and isinstance(z.get('url'), str) and z['url'].startswith('https://') and len(z['url'].encode()) < 399
            and isinstance(z.get('sha256'), str) and bool(re.fullmatch('[0-9a-f]{64}', z['sha256'])) and type(z.get('size')) is int and 0 < z['size'] <= ZIP_MAX
            and not entry.get('url') and entry.get('gamefiles') != 'no' and package_ok(entry)
            and all(f['name'] != 'mod.ini' for f in entry['files']))   # only a mod.json mod is on as a script and as game files at once


def usable_parts(entry):
    """Whether every part of an entry names a file the manager can get: a manual part its page, a downloaded one its
    url, each with a name, SHA-256 and size of the right types; part ids follow the library's rule and make valid mod
    ids. An entry whose "parts" is not a non-empty list, or whose "download" is anything but "manual", is refused, as
    the game's library list refuses them. Lua entries and plain ones pass as before when their size is a number."""
    if entry.get('parts') and not isinstance(entry['parts'], list):
        return False
    if not game_zip_ok(entry):
        return False
    if entry.get('kind') != 'romfs':
        return True
    if entry.get('files'):   # hosted in the library: a mod of only a mod.json
        return not entry.get('url') and package_ok(entry)
    size_ok = lambda v: type(v) is int and v > 0
    if entry.get('download') not in (None, 'manual') or 'size' in entry and not size_ok(entry['size']):
        return False
    if 'parts' not in entry and not is_manual(entry):
        return True
    raw = entry.get('parts')
    if raw is not None and not (isinstance(raw, list) and raw and all(isinstance(p, dict) for p in raw)):
        return False
    if raw is not None and not all(isinstance(p.get('id'), str) and PART_ID.match(p['id']) for p in raw):
        return False
    parts = parts_of(entry)
    ok = lambda p: (str(p.get('page' if is_manual(entry) else 'url') or '').startswith('https://')
                    and isinstance(p.get('name'), str) and p['name'].strip() and isinstance(p.get('sha256'), str)
                    and SHA256.match(p['sha256']) and size_ok(p.get('size')) and valid_id(p['mid']) and not file_of_ours(p['mid'])
                    and isinstance(p.get('_includes'), list) and all(isinstance(i, str) for i in p['_includes']))
    return all(ok(p) for p in parts) and len({p['mid'] for p in parts}) == len(parts)


def parts_of(entry):
    """The parts of a library entry as dicts with 'mid', the mod id each installs as. An entry without "parts" is one
    part whose mod id is the entry's own."""
    low = lambda h: h.lower() if isinstance(h, str) else h   # the hash as hashlib writes it
    if entry.get('parts'):
        out = []
        for p in entry['parts']:
            if isinstance(p, dict):
                inc = p.get('includes', [])
                out.append(dict(p, mid=f"{entry['id']}.{p.get('id', '')}", sha256=low(p.get('sha256')),
                                includes=list(inc) if isinstance(inc, list) else [], _includes=inc))
        return out
    return [{'id': '', 'mid': entry['id'], 'name': entry.get('name', entry['id']), 'description': '',
             'file': entry.get('file'), 'page': entry.get('page'), 'url': entry.get('url'),
             'sha256': low(entry.get('sha256')), 'size': entry.get('size'), 'includes': [], '_includes': []}]


def site_of(address):
    """The site of an address, without "www.", as the window names it; '' for one that can't be read."""
    try:
        site = urllib.parse.urlparse(address or '').hostname or ''
    except ValueError:
        return ''
    return site[4:] if site.startswith('www.') else site


def is_manual(entry):
    """Whether a library entry is downloaded by the player from its page ("download": "manual"), not by the manager:
    a site that allows downloads only from its own page, such as Nexus Mods."""
    return entry.get('download') == 'manual'


def file_hash(path, sizes=None):
    """(size, SHA-256) of the file at path; the hash is only read when the size is one of sizes (None: always)."""
    path = Path(path)
    try:
        size = path.stat().st_size
        if sizes is not None and size not in sizes:
            return size, None
        h = hashlib.sha256()
        with open(path, 'rb') as f:
            for block in iter(lambda: f.read(CHUNK), b''):
                h.update(block)
    except OSError as e:
        raise ModError('mods.failed', detail=str(e)) from e
    return size, h.hexdigest()


def copy_hashed(src, out, cap):
    """Copies src to out in one read, at most cap + 1 bytes (a file that grew past the size it was matched by is
    refused by the size this returns, without copying all of it); (size, SHA-256) of what was written."""
    h, size = hashlib.sha256(), 0
    with open(src, 'rb') as f, open(out, 'wb') as o:
        while size <= cap:
            block = f.read(min(CHUNK, cap + 1 - size))
            if not block:
                break
            h.update(block)
            o.write(block)
            size += len(block)
    return size, h.hexdigest()


def match_files(entry, paths):
    """Which part of a manual entry each picked file is, by size and SHA-256: ({mod id: (part, path)}, [paths that
    are no part of it]). Two picks of one part keep the first."""
    parts = parts_of(entry)
    sizes = {int(p['size']) for p in parts}
    matched, unknown = {}, []
    for path in paths:
        size, digest = file_hash(path, sizes)
        part = next((p for p in parts if int(p['size']) == size and p['sha256'] == digest), None)
        if part is None:
            unknown.append(Path(path))
        else:
            matched.setdefault(part['mid'], (part, Path(path)))
    return matched, unknown


def mismatch(path, entry):
    """The ModError('mods.file_mismatch') for a picked file that is none of a manual entry's files: it names the
    files the entry lists. Reads no file (the picks were matched already)."""
    parts = parts_of(entry)
    return ModError('mods.file_mismatch', picked=Path(path).name,
                    file=' / '.join(p.get('file') or p['name'] for p in parts))


def download(url, size, sha256, out, progress=None):
    """Downloads url to out, which must come to exactly size bytes with the given SHA-256."""
    h, got = hashlib.sha256(), 0
    with opener(url) as r, open(out, 'wb') as f:
        while True:
            block = r.read(CHUNK)
            if not block:
                break
            got += len(block)
            if got > size:
                raise ModError('mods.download_mismatch', url=url)
            h.update(block)
            f.write(block)
            if progress:
                progress(got, size)
    if got != size or h.hexdigest() != sha256:
        raise ModError('mods.download_mismatch', url=url)


# ---- unpacking -----------------------------------------------------------------------------------------------------

def setup_layout():
    """The layout of the setup this runs in, for xcx-unpack (installer/archive.py)."""
    from . import layout
    return layout.find()


def plain_zip(f, size):
    """The names in the zip f of size bytes, which every reader sees the same way: its directory ends at the end record, which ends the
    zip, and holds as many entries as that says; no Zip64; names beyond ASCII marked as UTF-8; no path that is a file and a folder,
    none that only some readers take for another in other case, and no name of more than 255 bytes.
    Raises ValueError. The library's tools/mod_zip.py is the same; runtime/mod_zip.c refuses all of these but the last three."""
    f.seek(max(0, size - 22 - 65535 - 20))
    tail = f.read()
    end = len(tail) - 22 if tail[-22:-18] == b'PK\5\6' else tail.rfind(b'PK\5\6')
    if end < 0 or len(tail) - end < 22:
        raise ValueError('the download is not a zip')
    count, length, at, comment = struct.unpack('<HIIH', tail[end + 10:end + 22])
    if count == 0xffff or at == 0xffffffff or end >= 20 and tail[end - 20:end - 16] == b'PK\6\7':
        raise ValueError('the zip is a Zip64 archive, which the game can\'t unpack')
    if at + length != size - len(tail) + end or end + 22 + comment != len(tail):
        raise ValueError('the zip is damaged, or has data that belongs to no file')
    f.seek(at)
    head, p, names, files, folders, spelled = f.read(length), 0, [], set(), set(), {}
    f.seek(0)
    if f.read(4) != b'PK\3\4':
        raise ValueError('the zip is damaged, or has data that belongs to no file')
    while p < length:
        if head[p:p + 4] != b'PK\1\2' or p + 46 > length:
            raise ValueError('the zip is damaged')
        flags, method, packed, whole, n, more, note, start = struct.unpack('<8xHH8xIIHHH8xI', head[p:p + 46])
        raw = head[p + 46:p + 46 + n]
        p += 46 + n + more + note
        if 0xffffffff in (packed, whole, start):
            raise ValueError('the zip is a Zip64 archive, which the game can\'t unpack')
        if not method and packed != whole:
            raise ValueError('the zip is damaged: a file that isn\'t compressed has two sizes')
        if n > 1023:   # before its folders are listed below
            raise ValueError(f'the zip has a path that is too long: {raw[:60]!r}...')
        if not raw.isascii() and not flags & 0x800:
            raise ValueError(f'the zip has a name that isn\'t marked as UTF-8: {raw[:60]!r}; 7-Zip marks it with the parameter cu=on')
        try:
            name = raw.decode('utf-8').replace('\\', '/')
        except UnicodeDecodeError:
            raise ValueError(f'the zip has a name that isn\'t UTF-8: {raw[:60]!r}') from None
        parts = name.rstrip('/').casefold().split('/')
        for part in name.rstrip('/').split('/'):   # the game knows the case of ASCII letters only
            low = ''.join(c.lower() if c.isascii() else c for c in part)
            if spelled.setdefault(part.casefold(), low) != low:
                raise ValueError(f'the zip has two spellings of one name: {part[:60]!a}')
        if len(parts) > 128 or any(len(part.encode()) > 255 for part in name.split('/')):   # what a folder can hold on Linux
            raise ValueError(f'the zip has a path that is too long: {name[:60]!a}...')
        folders.update('/'.join(parts[:i]) for i in range(1, len(parts) + name.endswith('/')))
        if not name.endswith('/'):
            files.add('/'.join(parts))
        names.append(name)
    if p != length or len(names) != count:
        raise ValueError('the zip is damaged')
    if files & folders:
        raise ValueError(f'the zip has a file and a folder of one name: {min(files & folders)!a}')
    if len(set(names)) != len(names):
        raise ValueError('the zip has the same file twice')
    return names


def true_sizes(f, infos):
    """Raises ValueError when one of these files of the zip f unpacks to another size than the zip says: Python's reader stops there or
    says nothing, and the game refuses the zip."""
    for i in infos:
        if i.compress_type != zipfile.ZIP_DEFLATED:
            continue
        f.seek(i.header_offset + 26)
        name, more = struct.unpack('<HH', f.read(4))
        f.seek(name + more, 1)
        d, left, got = zlib.decompressobj(-15), i.compress_size, 0
        while left and not d.eof and got <= i.file_size:
            block = f.read(min(left, 1 << 20))
            left = left - len(block) if block else 0
            while block and not d.eof and got <= i.file_size:
                got += len(d.decompress(block, 1 << 20))
                block = d.unconsumed_tail
        if got <= i.file_size:
            got += len(d.flush())
        if got != i.file_size or not d.eof:
            raise ValueError(f'the zip is damaged: {i.filename!a} has another size than it says')


def unpack_game_files(path, folder):
    """Unpacks the zip of a hosted mod's game files into folder. Only what the game unpacks itself: both install the same
    entries."""
    try:
        if archive.kind_of(path) != 'zip':
            raise ModError('archive.bad', detail='not a zip the game can unpack')
        with open(path, 'rb') as f:
            try:
                names = plain_zip(f, os.path.getsize(path))
            except ValueError as e:
                raise ModError('archive.bad', detail=str(e)) from e
        with zipfile.ZipFile(path) as z:
            if names != [i.filename.replace('\\', '/') for i in z.infolist()] or any(i.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) for i in z.infolist()):
                raise ModError('archive.bad', detail='not a zip the game can unpack')
        p = mod_layout.game_files_plan(archive.members(path, None))
        wanted = {**{name: 'romfs/' + g for name, g in p.files.items()}, **p.root_files}
        with open(path, 'rb') as f, zipfile.ZipFile(f) as z:
            taken = [i for i in z.infolist() if i.filename in wanted or i.filename.replace('\\', '/') in wanted]
            if sum(i.file_size for i in taken) > UNPACK_LIMIT:   # before they are read
                raise ModError('mods.zip_too_big')
            true_sizes(f, taken)
        archive.extract(path, None, wanted, Path(folder), UNPACK_LIMIT)
    except (archive.ArchiveError, mod_layout.LayoutError) as e:
        raise ModError(e.id, **e.params) from e
    except (zipfile.BadZipFile, zlib.error, NotImplementedError, ValueError, struct.error) as e:
        raise ModError('archive.bad', detail=str(e)) from e


def refuse_listed(entries, path):
    """Raises ModError 'mods.zip_listed' for a file that is only the game files of a mod in the library (runtime/mod_files.c)."""
    zips = {(z['size'], z['sha256'].lower()): e for e in entries if (z := game_zip(e))}
    size, digest = file_hash(path, {size for size, _ in zips})
    if (size, digest) in zips:
        e = zips[size, digest]
        raise ModError('mods.zip_listed', name=e.get('name', e['id']))


def preview(dest, path, top=None, layout=None):
    """The mod_layout.Plan for the archive at path: which of its files go where, read against the install's game
    files. Raises ModError; 'layout.several' carries the choices for top."""
    try:
        if archive.kind_of(path) == 'rar' and layout is None:
            layout = setup_layout()
        members = archive.members(path, layout)

        def scripted(name):
            if next(m.size for m in members if m.name == name) > CARD_MAX:   # looked at before it is unpacked
                return False
            with tempfile.TemporaryDirectory() as tmp:
                archive.extract(path, layout, {name: 'mod.json'}, Path(tmp) / 'card', CARD_MAX)
                return card_has_program((Path(tmp) / 'card' / 'mod.json').read_bytes())
        p = mod_layout.plan(members, GamePaths.of_install(dest), top, scripted)
    except (archive.ArchiveError, mod_layout.LayoutError) as e:
        raise ModError(e.id, **e.params) from e
    if sum(m.size for m in members if m.name in p.files or m.name in p.root_files) > UNPACK_LIMIT:
        raise ModError('mods.zip_too_big')
    return p


def unpack_romfs(path, folder, dest=None, plan=None, layout=None):
    """Unpacks an archive's game files into folder/romfs/ by plan (default: preview's against dest), and the files the
    game reads from the mod's own folder (mod_layout.MOD_ROOT) into folder; folder
    exists and is empty. Returns the number of files."""
    p = plan or preview(dest or folder, path, layout=layout)
    picks = {name: 'romfs/' + g for name, g in p.files.items()}
    picks.update(p.root_files)
    try:
        if archive.kind_of(path) == 'rar' and layout is None:
            layout = setup_layout()
        count = archive.extract(path, layout, picks, Path(folder), UNPACK_LIMIT)
    except archive.ArchiveError as e:
        raise ModError(e.id, **e.params) from e
    if p.how == 'data' and (not data_only(Path(folder)) or card_has_program((Path(folder) / 'mod.json').read_bytes())):   # it names a program, which only the library brings
        raise ModError('mods.zip_no_romfs')
    return count


# ---- operations ----------------------------------------------------------------------------------------------------

def write_info(staged, kind, name, author='', version='', source='', group='', part='', includes=(), group_name='',
               no_coop=False, game_files=''):
    """<id>/library.ini: name, author, version and kind of an installed mod. The game's F1 menu writes the same file
    when it installs a mod (runtime/mod_library.c, write_library_ini), so each manager sees the other's installs.
    A part of a library entry also names the entry (group, and group_name for the game's Mods tab, which lists the
    parts together under it), the part and the parts it contains (includes). no_coop: the
    entry's page says it is not for co-op, kept for a mod whose own files don't say so (runtime/mod_catalog_known.h).
    game_files: the SHA-256 of the zip a hosted mod has its game files from."""
    # the game keeps a value only when it fits its field (runtime/mod_library.c, ini_value; ModLibRow: name 96 bytes,
    # author 64, version 32, group 65, group_name 96, with the closing 0), so each is cut to fit in UTF-8 bytes, on a
    # character boundary; a value Cyrillic letters (2 bytes each) make long is cut, not dropped
    room = {'name': 95, 'author': 63, 'version': 31, 'group': 64, 'group_name': 95}

    def clean(key, v):
        v = ' '.join(str(v).split())
        cap = room.get(key, 199)
        return v.encode('utf-8')[:cap].decode('utf-8', 'ignore') if len(v.encode('utf-8')) > cap else v
    rows = [('name', name), ('author', author), ('version', version), ('kind', kind), ('source', source)]
    if group:
        rows += [('group', group), ('group_name', group_name or group), ('part', part), ('includes', ','.join(includes))]
    if no_coop:
        rows.append(('coop', 'never'))
    if game_files:
        rows.append(('zip', game_files))
    text = ''.join(f'{k} = {clean(k, v)}\n' for k, v in rows)
    (staged / 'library.ini').write_text(text, encoding='utf-8', newline='\n')
    if source != 'folder':   # an install, with every other file in place: a record of them (copy_why)
        digest = copy_digest(staged)
        if not digest:
            raise ModError('mods.failed', detail='the files could not be read back')
        (staged / 'library.ini').write_text(text + f'content = {digest}\n', encoding='utf-8', newline='\n')


def read_info(folder):
    """The keys of <id>/library.ini; {} when there is none."""
    try:
        text = (folder / 'library.ini').read_text(encoding='utf-8')
    except (OSError, UnicodeDecodeError):
        return {}
    out = {}
    for line in text.splitlines():
        key, eq, value = line.partition('=')
        if eq:
            out[key.strip()] = value.strip()
    return out


# ---- versions
# runtime/mod_version.h, version_newer, is the same, and says the rule in words; tests/mod_library_keep_test.py holds both to one table.
VERSION = re.compile(r'v?([0-9]+(?:[._-][0-9]+)*)(.*)\Z', re.S)
VERSION_SUFFIX = re.compile(r'[ ._-]*([a-z]+)[ ._-]*([0-9]*)(?:\+.*)?\Z', re.S)
VERSION_WORDS = {'dev': 0, 'alpha': 1, 'beta': 2, 'pre': 3, 'preview': 3, 'rc': 4}   # before a release (5); a letter after it: 6


def cut(text, room):
    """text as a field of the game's of room bytes keeps it, the closing 0 aside (ModLibRow)."""
    return str(text).encode('utf-8', 'replace')[:room - 1].decode('utf-8', 'ignore')


def version_key(text):
    """((numbers), rank, letter, number) of a version; rank None for a suffix nobody can order; None for no version."""
    text = cut(text, 32).strip(' ')
    m = VERSION.match(''.join(c.lower() if c.isascii() else c for c in text))
    if not m:
        return None
    numbers = [int(n) for n in re.split('[._-]', m[1])]
    while numbers and not numbers[-1]:
        numbers.pop()
    if not m[2] or m[2][0] == '+':
        return tuple(numbers), 5, '', 0
    s = VERSION_SUFFIX.match(m[2])
    word, number = (s[1], s[2]) if s else ('', '')
    if len(word) == 1 and not number:
        return tuple(numbers), 6, word, 0
    return tuple(numbers), {'a': 1, 'b': 2}.get(word, VERSION_WORDS.get(word)), '', int(number or 0)


def newer(a, b):
    """Whether version a is newer than version b: Update is offered then."""
    a, b = version_key(a), version_key(b)
    if a is None or b is None:
        return False
    return a[0] > b[0] if a[0] != b[0] else None not in (a[1], b[1]) and a[1:] > b[1:]


# ---- whose files a mod folder holds (runtime/mod_library.c, copy_digest, copy_why, must_ask, settle: the same)

DESKTOP_FILES = {'thumbs.db', 'desktop.ini', '.ds_store'}
KEPT = '.previous'
FROM_A_FILE = {'zip', 'rar', 'archive'}   # library.ini's "source" of an archive the player added


def manifest_says(folder):
    """The name, author and version a mod's own mod.json gives (the author: also its card's), else its mod.ini's."""
    out = dict.fromkeys(('name', 'author', 'version'), '')
    text = read_regular(Path(folder) / 'mod.json', (1 << 20) + 1)
    if text is None:
        text = read_regular(Path(folder) / 'mod.ini', 65536 + 1) or b''
        try:
            for line in text.decode('utf-8').splitlines():
                key, eq, value = line.partition('=')
                if eq and key.strip() in out:
                    out[key.strip()] = value.strip()
        except UnicodeDecodeError:
            pass
        return out
    try:
        data = json.loads(text.decode('utf-8'))
        card = data.get('card') if isinstance(data, dict) else None
        for where in (data, {'author': card.get('author')} if isinstance(card, dict) else {}):
            for key in out:
                if isinstance(where, dict) and not out[key] and isinstance(where.get(key), str):
                    out[key] = where[key]
    except (ValueError, RecursionError):
        pass
    return out


def copy_digest(folder):
    """The SHA-256 over a mod's files in the order of their paths; None when something in the folder can't be read or is no plain
    file. Its library.ini is the managers' and the desktop's files are nobody's: neither counts. As in runtime/mod_library.c."""
    files = []

    def walk(at, rel):
        for e in os.scandir(at):
            name = rel + e.name
            if is_link(e.path):
                raise OSError('a link')
            if e.is_dir():
                walk(e.path, name + '/')
            elif not e.is_file():
                raise OSError('not a file')
            elif e.name.lower() not in DESKTOP_FILES:
                if name.lower() == 'library.ini':
                    continue
                h = hashlib.sha256()
                with open(e.path, 'rb') as f:
                    for block in iter(lambda: f.read(CHUNK), b''):
                        h.update(block)
                files.append((name.encode('utf-8'), h.hexdigest()))
    try:
        walk(folder, '')
    except (OSError, UnicodeEncodeError):
        return None
    all_ = hashlib.sha256()
    for name, digest in sorted(files):
        all_.update(name + b'\0' + digest.encode() + b'\n')
    return all_.hexdigest()


def linkish(source):
    return source == 'library' or source.startswith('http')


def copy_why(folder):
    """None when folder is not there or holds what an install put there and nobody changed since; else 'hand', 'changed' or
    'unknown' (AskReplace)."""
    folder = Path(folder)
    if not os.path.lexists(folder):
        return None
    if is_link(folder) or not folder.is_dir():
        return 'hand'
    info = read_info(folder)
    if info.get('content'):
        return None if copy_digest(folder) == info['content'] else 'changed'
    source = info.get('source', '')
    return 'unknown' if linkish(source) or source in FROM_A_FILE else 'hand'


def same_words(a, b):
    """The same text but for case, spaces and punctuation."""
    fold = lambda t: ''.join(c.lower() if c.isascii() else c for c in t if not c.isascii() or c.isalnum())
    return fold(a) == fold(b)


def check_replace(root, mid, names, author, version, source, replace):
    """Raises AskReplace when mods/<mid> has to be asked about before a mod goes in its place; replace: True or the ids the
    player said yes to. names: what the new mod is called (an archive's file name and its own mod.json may differ).
    Returns what place() does with the old folder: None when there is none, '' for one nobody changed, which is deleted, else
    why it is kept (AskReplace)."""
    if mid in reserved_ids(root):   # ours: Setup's next run would only find a stranger there
        raise ModError('mods.id_builtin', mod=mid)
    folder = root / mid
    if not os.path.lexists(folder):
        return None
    why = copy_why(folder)
    info, own = read_info(folder), manifest_says(folder)
    old = {'name': info.get('name', ''), 'author': info.get('author') or own['author'],
           'version': info.get('version') or own['version']}
    source, had = source or 'library', info.get('source', '')
    # a folder by hand may be called by its own name only, which says no more than the id
    bare = had in ('', 'folder') and same_words(old['name'], mid)
    if own['name'] and (not old['name'] or bare):
        old['name'], bare = own['name'], False
    old = {'name': cut(old['name'], 96), 'author': cut(old['author'], 64), 'version': cut(old['version'], 32)}
    names, author = [cut(n, 96) for n in names if n], cut(author, 64)
    if not (linkish(had) and had == cut(source, 200)):   # from the same listing it is the same mod, whatever it is called now
        same_name = bool(old['name']) and any(same_words(old['name'], n) for n in names)
        same_author = bool(old['author'] and author) and same_words(old['author'], author)
        if (old['name'] and names and not same_name and not bare
                or old['author'] and author and not same_author
                or had.startswith('http') and source.startswith('http') and not (same_name and same_author)):
            why = 'other'
        # a file the library doesn't know and a mod of the library's are two, whatever they are called
        if source in FROM_A_FILE and linkish(had) or linkish(source) and had in FROM_A_FILE:
            why = 'other'
    if why and not (replace is True or mid in (replace or ())):
        raise AskReplace(why, mid, name=old['name'] or mid, author=old['author'], new=names[0] if names else mid,
                         version=cut(version, 32))
    return why or ''


def delete_tree(path):
    """Deletes a folder, the read-only files in it too; of a link only the link. What the game holds stays for the next listing."""
    top = os.fspath(path)
    if is_link(top):
        try:
            mod_folders.remove(top)
        except OSError:
            pass
        return

    def writable(func, p, _error):
        try:
            if func not in (os.unlink, os.remove, os.rmdir) or is_link(p):
                return
            if os.name != 'nt' and p != top:   # there the folder a file is in has to be writable, not the file
                os.chmod(os.path.dirname(p), 0o700)
            else:
                os.chmod(p, stat.S_IREAD | stat.S_IWRITE)
            func(p)
        except OSError:
            pass
    shutil.rmtree(top, **{'onexc' if sys.version_info >= (3, 12) else 'onerror': writable})


# The folders of mods/ whose names start with a dot are listed in runtime/mod_library.c (kept_path), which uses the same.

def kept_path(root, mid, aside=False):
    """Where a folder goes when it is kept: mods/.previous/<id>, or <id>~<time> when something is there already or with aside
    (a folder that may not be whole). A link of that name is refused, as in the game: the folder stays where it is."""
    (root / KEPT).mkdir(exist_ok=True)
    if is_link(root / KEPT):
        raise NotADirectoryError(errno.ENOTDIR, 'a link', os.fspath(root / KEPT))
    if not aside and not os.path.lexists(root / KEPT / mid):
        return root / KEPT / mid
    name = f'{mid}~{time.strftime("%Y%m%d-%H%M%S")}'
    n = 1
    while os.path.lexists(root / KEPT / (name if n == 1 else f'{name}-{n}')):
        n += 1
    return root / KEPT / (name if n == 1 else f'{name}-{n}')


def stamp():
    """The time in the name of a folder moved aside, in milliseconds and never the same twice, as runtime/mod_library.c (stamp):
    which of two came later decides what goes back."""
    stamp.last = max(time.time_ns() // 1000000, stamp.last + 1)
    return stamp.last


stamp.last = 0


def discard(root, mid, path):
    """Deletes a folder nobody needs, renamed to .del- first as runtime/mod_library.c (discard) does: half of one under its old
    name would pass for a copy somebody changed, and be kept. Not renamed, it stays whole for the next listing."""
    unneeded = root / f'.del-{mid}-{stamp()}'
    try:
        rename(path, unneeded)
    except OSError:
        return
    delete_tree(unneeded)


def settle(root, mid, old, asked, clean=False):
    """The folder an install moved out of the way, with the new one in place: deleted when nobody changed it, kept otherwise and
    when the player was asked about it. clean: check_replace just found it unchanged, so its files aren't read again. What
    can't be moved now is left for the next listing."""
    if not asked and (clean or copy_why(old) is None):
        discard(root, mid, old)
        return
    try:
        rename(old, kept_path(root, mid))
    except OSError:
        pass


# This manager's own name: the game deletes any .install- folder it finds, also one that is being filled. Not .setup-<id>, which
# could be one of mod_folders' (.setup-new-<id>, .setup-old-<id>).
STAGING = '.setup-install-'
STAGING_OLD = 24 * 3600   # seconds after which a staging folder is nobody's: another Setup may be filling a newer one
LEFTOVER = re.compile(r'\.(was|keep|gone|old)-(.+?)(?:-([0-9]{5,}))?\Z')
OLD_NUMBERED = re.compile(r'\.old-((.+)-[0-9]+)\Z')


def copies_of(root, mid):
    """The names of the folders that could go back to mods/<mid> with the mod not there, the newest first; .old- in either
    reading (settle_old)."""
    found = [m for m in (LEFTOVER.match(p.name) for p in root.iterdir()) if m]
    found = [m for m in found if (mid in (m[0][5:], re.sub(r'-[0-9]+\Z', '', m[0][5:])) if m[1] == 'old' else
                                  m[1] != 'gone' and m[2] == mid and m[3])]
    return [m[0] for m in sorted(found, key=newest_first)]


def newest_first(m):
    return -int(m[3] or 0), m[0]


def newer_held(root, name, mid):
    """Whether a newer copy of mid than this one is still there, as it could not be moved: nothing older goes back in its place.
    .old-<mid> is mid's for certain, .old-<mid>-<ms> maybe another mod's: that one never counts as newer."""
    copies = copies_of(root, mid)
    return any(LEFTOVER.match(n)[3] for n in copies[:copies.index(name)] if name != f'.old-{mid}' or not n.startswith('.old-'))


def settle_old(root, name, removed):
    """.old-<id> of an older Setup, always an update's, or .old-<id>-<ms> of an older game, an update's or a removal's. When the
    name ends in digits it may be either. It goes back under the id that is on and missing, or that this manager's record has
    unless the id is in removed. Else it is kept: a removal takes the mod off the lists first, and may have deleted half of
    it. Only an older Setup's whose mod is in place is nobody's. As runtime/mod_library.c (cleanup_old)."""
    path, whole, m = root / name, name[5:], OLD_NUMBERED.match(name)
    mid = m[2] if m else whole
    on = {i for file in LISTS.values() for i in read_list(root / file)}
    free = lambda i: valid_id(i) and not os.path.lexists(root / i)
    if free(whole) and (whole in on or m and whole not in removed and whole in load_record(root)):
        if not newer_held(root, name, whole):
            os.replace(path, root / whole)
    elif free(mid) and mid in on and not (m and os.path.lexists(root / f'.old-{mid}')):   # that one is its copy
        if not newer_held(root, name, mid):
            os.replace(path, root / mid)
    elif not m and os.path.lexists(root / whole):
        discard(root, whole, path)
    else:
        os.replace(path, kept_path(root, mid if valid_id(mid) else whole, aside=True))


def settle_leftovers(root):
    """What installs and removals that were interrupted left, by the rules of runtime/mod_library.c (cleanup): the newest copy an
    update moved aside goes back when mods/<id> is missing, unless the mod was removed after; a removal's is deleted, and so are
    a folder nobody needs (.del-, which says nothing about its id) and a day-old staging folder (.install-: an older version's,
    or the game's)."""
    try:
        names = [p.name for p in root.iterdir()]
    except OSError:
        return
    for name in names:
        path = root / name
        try:
            if name.startswith('.del-') and (is_link(path) or path.is_dir()):
                delete_tree(path)
            elif name.startswith((STAGING, '.install-')) and path.is_dir() and not is_link(path) \
                    and path.stat().st_mtime < time.time() - STAGING_OLD:
                # a new script mod is in catalog.txt before it is in its place: the install may have ended in between. The id is
                # the folder's inside, or in the name of the game's
                for mid in {p.name for p in path.iterdir() if p.is_dir()} | {name.removeprefix('.install-')}:
                    if valid_id(mid) and not os.path.lexists(root / mid) and not copies_of(root, mid):
                        now_gone(root, mid)
                delete_tree(path)
        except (OSError, UnicodeDecodeError):
            pass
    found = [m for m in map(LEFTOVER.match, names) if m and (valid_id(m[2]) or OLD_NUMBERED.match(m[0]) and valid_id(m[0][5:]))]
    removed = {}   # id -> when last
    for m in found:
        if m[1] == 'gone':
            removed[m[2]] = max(int(m[3] or 0), removed.get(m[2], 0))
    # the newest first, a removal's last: it stays while a copy it keeps from going back can't be moved
    for m in sorted(found, key=lambda m: (m[1] == 'gone', newest_first(m))):
        (kind, mid, at), path = m.groups(), root / m[0]
        there = os.path.lexists(root / mid)
        try:
            if kind == 'old':
                settle_old(root, m[0], removed)
            elif kind == 'gone':
                if not copies_of(root, mid):
                    if not there:   # the removal may have ended before the lists were written
                        now_gone(root, mid)
                    delete_tree(path)
            elif not at:
                continue
            elif there or removed.get(mid, -1) >= int(at):
                if there:   # the update may have ended before the lists and the record were written
                    now_placed(root, mid)
                settle(root, mid, path, kind == 'keep')
            elif not newer_held(root, m[0], mid):
                os.replace(path, root / mid)
        except (OSError, UnicodeDecodeError):   # the game may hold it: the next listing tries again
            pass


def staging(root):
    """The folder an install is put together in. What of it can't be deleted then, such as a download that is being scanned, is
    no failure of an install that is in place: settle_leftovers takes it a day later."""
    return tempfile.TemporaryDirectory(dir=root, prefix=STAGING, ignore_cleanup_errors=True)


def scripts_only(folder):
    """A script mod without game files: mods/catalog.txt names it, so the game's Mods page shows it while it is off."""
    return not (folder / 'romfs').is_dir() and ((folder / 'mod.ini').is_file() or script_mod(folder))


def now_placed(root, mid, row=None):
    """The lists and the record fit mods/<mid> as it is now: another version may bring the mod in another form (a script named in
    mod.json, or none any more), which is switched in other lists, and on stays on. A list the mod joins is written before one
    it leaves, so it is always in one. row: the record's, else what the folder's library.ini says. While this has not run whole,
    the copy an update moved aside stays, and the next listing runs it again. As runtime/mod_library.c (now_placed)."""
    folder = root / mid
    both, alone = script_mod(folder), scripts_only(folder)
    catalog = read_list(root / 'catalog.txt')
    if alone and mid not in catalog:
        write_list(root / 'catalog.txt', catalog + [mid])
    on = {k: read_list(root / name) for k, name in LISTS.items()}
    if any(mid in ids for ids in on.values()):
        want = {'lua': both or alone, 'romfs': both or not alone}
        for k in sorted(LISTS, key=lambda k: not want[k]):
            if (mid in on[k]) != want[k]:
                write_list(root / LISTS[k], on[k] + [mid] if want[k] else [i for i in on[k] if i != mid])
    info = read_info(folder)
    if not row and info.get('kind'):
        row = {k: info.get(k, '') for k in ('kind', 'version', 'name', 'source')}
        row.update({k: info[k] for k in ('group', 'part') if info.get(k)})
    record = load_record(root)
    if row and record.get(mid) != row:
        record[mid] = row
        save_record(root, record)


def now_gone(root, mid):
    """There is no mods/<mid> any more: no list names it. As runtime/mod_library.c (now_gone)."""
    for name in ('romfs-enabled.txt', 'enabled.txt', 'catalog.txt'):
        ids = read_list(root / name)
        if mid in ids:
            write_list(root / name, [i for i in ids if i != mid])


def place(root, mid, staged, why=None, row=None):
    """Moves a staged mod folder to mods/<id>, in place of an older copy, which goes back when that fails, and writes the
    lists and the record (row). why: what check_replace just said of the older copy."""
    if mid in reserved_ids(root):   # ours: Setup's next run would only find a stranger there
        raise ModError('mods.id_builtin', mod=mid)
    final = root / mid
    old = root / f'.{"keep" if why else "was"}-{mid}-{stamp()}'
    had = os.path.lexists(final)
    files = [root / n for n in (*LISTS.values(), 'catalog.txt', 'library.json')]
    before = {} if had else {f: f.read_bytes() if f.is_file() else None for f in files}
    if had:
        rename(final, old)
    elif scripts_only(staged) and mid not in (catalog := read_list(root / 'catalog.txt')):
        write_list(root / 'catalog.txt', catalog + [mid])   # first: nothing would do it if this ended after the rename
    try:
        rename(staged, final)
    except OSError:
        try:
            if had:
                rename(old, final)
            elif scripts_only(staged) and not copies_of(root, mid):   # a copy that waits to go back is still in it
                write_list(root / 'catalog.txt', [i for i in read_list(root / 'catalog.txt') if i != mid])
        except OSError as e:
            if had:   # settle_leftovers does it
                raise ModError('mods.place_back_later', mod=mid) from e
        raise
    try:
        now_placed(root, mid, row)
    except (OSError, UnicodeDecodeError):
        if had:   # the new version is in place, and the old copy says that this is not done
            return
        try:   # a new mod whose install failed isn't there
            rename(final, staged)
            put_files_back(before)
        except OSError:
            pass
        raise
    if had:
        settle(root, mid, old, bool(why), clean=why == '')


def part_name(entry, part):
    """What the player sees for an installed part: 'Tweaks mod: Probe tweak'; the entry's name for a whole entry."""
    name = entry.get('name', entry['id'])
    return f"{name}: {part['name']}" if part.get('id') else name


def install(dest, entry, progress=None, file=None, layout=None, files=None, parts=None, plans=None, matched=None,
            replace=(), refetch=None):
    """Installs or updates a library entry (install_now has the rest). When a file is not the one the entry lists, or is
    gone, the library may have moved on since its list was read: refetch(), which reads it, is asked once and the install tried
    again with the entry as it is now. What the fresh list says is checked the same."""
    try:
        return install_now(dest, entry, progress, file, layout, files, parts, plans, matched, replace)
    except (ModError, urllib.error.HTTPError, FileNotFoundError) as e:
        stale = e.id in ('mods.download_mismatch', 'mods.file_mismatch') if isinstance(e, ModError) else getattr(e, 'code', 404) == 404
        if not stale or not refetch:
            raise
        fresh = next((m for m in refetch() if m['id'] == entry['id']), None)
        if fresh is None:
            raise ModError('mods.not_in_library', id=entry['id']) from e
        if same_files(fresh, entry):
            raise
    return install_now(dest, fresh, progress, file, layout, files, parts, None, None, replace)


def same_files(a, b):
    """Whether two readings of an entry list the same files."""
    listed = lambda e: ([(f['name'], f['sha256']) for f in e.get('files') or ()],
                        [(p['mid'], p.get('url'), p['sha256']) for p in parts_of(e)], [game_zip(e).get(k) for k in ('url', 'sha256')])
    return listed(a) == listed(b)


def install_now(dest, entry, progress=None, file=None, layout=None, files=None, parts=None, plans=None, matched=None, replace=()):
    """Installs or updates a library entry. A mod that was on stays on; a new one starts off.
    A manual entry (is_manual) installs from the player's downloads: file, or files, each matched to a part by
    SHA-256 (ModError 'mods.file_mismatch' when none is a part). Other entries download: every part, or the part
    ids in parts. plans: {mod id: mod_layout.Plan} read before (the window shows them first). matched: what
    match_files gave for those files already (the window matched them to show the plans), so they aren't hashed
    again here; install_part checks its copy of each anyway.
    replace: the mod ids whose folder the player said may be replaced (AskReplace), or True for all.
    Returns {'installed': [mod ids], 'unknown': [picked paths that are no part of the entry]}."""
    mid, kind = entry['id'], entry['kind']
    root = mods_dir(dest)
    root.mkdir(parents=True, exist_ok=True)
    lacks = lacking(dest, entry)
    if lacks == ['?']:
        raise ModError('mods.needs_newer', name=entry.get('name', mid))
    if lacks:
        raise ModError('mods.lacks', name=entry.get('name', mid), names=', '.join(lacks))
    settle_leftovers(root)
    if kind != 'romfs' or entry.get('files'):
        install_hosted(dest, entry, progress, replace)
        return {'installed': [mid], 'unknown': []}
    unknown = []
    if is_manual(entry):
        picked = list(files or ([file] if file else []))
        if not picked and not matched:
            raise ModError('mods.manual_needs_file', name=entry.get('name', mid))
        if matched is None:
            matched, unknown = match_files(entry, picked)
        if not matched:
            raise mismatch(picked[0], entry)
        todo = [(part, path) for part, path in matched.values()]
    else:
        todo = [(p, None) for p in parts_of(entry) if parts is None or p['id'] in parts]
        gone = [i for i in parts or () if i not in [p['id'] for p, _ in todo]]
        if gone or not todo:   # the library lists other parts by now
            raise ModError('mods.not_in_library', id=', '.join(f'{mid}.{i}' for i in gone) or mid)
    for part, _ in todo:   # every question before the first download
        check_entry(root, entry, part['mid'], part_name(entry, part), replace)
    done = []
    for part, path in todo:
        install_part(dest, entry, part, path, progress, layout, (plans or {}).get(part['mid']), replace)
        done.append(part['mid'])
    return {'installed': done, 'unknown': unknown}


def check_entry(root, entry, mid, name, replace):
    """check_replace for a library entry, or a part of it."""
    return check_replace(root, mid, [name], entry.get('author', ''), entry.get('version', ''),
                         ' '.join(str(entry.get('homepage') or 'library').split()), replace)


def install_part(dest, entry, part, path=None, progress=None, layout=None, plan=None, replace=()):
    """Installs one part of a romfs entry as mods/<part mod id>: from path (the player's download), else downloaded
    from the part's url."""
    root = mods_dir(dest)
    mid = part['mid']
    with staging(root) as tmp:
        staged = Path(tmp) / mid
        staged.mkdir()
        copy = Path(tmp) / 'mod.download'
        if path is None:
            download(part['url'], int(part['size']), part['sha256'], copy, progress)
        else:
            # the player's file, copied first and checked again: what is unpacked is what was checked, even if the
            # file in Downloads changes meanwhile; its size first, so a file replaced by a big other one isn't copied
            try:
                if os.stat(path).st_size != int(part['size']):
                    raise ModError('mods.file_changed', picked=Path(path).name)
                got = copy_hashed(path, copy, int(part['size']))   # hashed as it is copied: no second read
            except OSError as e:
                raise ModError('mods.failed', detail=str(e)) from e
            if got != (int(part['size']), part['sha256']):
                raise ModError('mods.file_changed', picked=Path(path).name)
        path = copy
        unpack_romfs(path, staged, dest, plan, layout)
        name = part_name(entry, part)
        source = entry.get('homepage') or 'library'
        write_info(staged, 'romfs', name, entry.get('author', ''), entry.get('version', ''), source,
                   entry['id'] if part.get('id') else '', part.get('id', ''), part.get('includes', ()),
                   entry.get('name') or entry['id'], no_coop=entry.get('no_coop', False))
        row = {'kind': 'romfs', 'version': entry.get('version', ''), 'name': name, 'source': source}
        if part.get('id'):
            row.update(group=entry['id'], part=part['id'])
        place(root, mid, staged, check_entry(root, entry, mid, name, replace), row)   # again: it may have changed meanwhile


def install_hosted(dest, entry, progress=None, replace=()):
    """Installs or updates a mod hosted in the library: its files, each checked against the index, and the game files of one
    that has them in a zip."""
    mid, kind = entry['id'], entry['kind']
    root = mods_dir(dest)
    check_entry(root, entry, mid, entry.get('name', mid), replace)   # before anything is downloaded
    with staging(root) as tmp:
        staged = Path(tmp) / mid
        staged.mkdir()
        if not package_ok(entry):
            raise ModError('mods.index_format')
        files, game = entry['files'], game_zip(entry)
        for i, f in enumerate(files):
            out = staged / f['name']
            out.parent.mkdir(parents=True, exist_ok=True)
            download(entry.get('base', LIBRARY) + entry['path'] + '/' + f['name'], f['size'], f['sha256'].lower(), out)
            if progress and not game:   # beside a zip these are small
                progress(i + 1, len(files))
        if game:   # last, since it is the large one; no name of a hosted file is one of what it holds (package_name)
            copy = Path(tmp) / 'mod.download'
            download(game['url'], game['size'], game['sha256'].lower(), copy, progress)
            unpack_game_files(copy, staged)
        # the manifest is what makes it the kind the list says: the switch writes other lists for each
        ini = (staged / 'mod.ini').is_file()
        if game:
            whole = not ini and (staged / 'romfs').is_dir() and script_mod(staged) == (kind == 'lua')
        else:
            whole = data_only(staged) if kind == 'romfs' else ini or script_mod(staged)
        if not whole:
            raise ModError('mods.index_format')
        write_info(staged, kind, entry.get('name', mid), entry.get('author', ''), entry.get('version', ''),
                   entry.get('homepage') or 'library', no_coop=entry.get('no_coop', False), game_files=game.get('sha256', '').lower())
        row = {'kind': kind, 'version': entry.get('version', ''), 'name': entry.get('name', mid),
               'source': entry.get('homepage') or 'library'}
        place(root, mid, staged, check_entry(root, entry, mid, entry.get('name', mid), replace), row)   # again: it may have changed


def archive_name(path):
    """The mod's name from an archive's file name. A Nexus Mods download is named <file>-<mod id>-<version parts>-
    <upload time>; that tail is dropped ('all tweaks mod-10-1-0-1745514276.rar' -> 'all tweaks mod')."""
    stem = Path(path).stem
    parts = stem.split('-')
    if len(parts) >= 4 and len(parts[-1]) >= 9 and all(p.isdigit() for p in parts[-3:]):
        head = parts[:-1]
        while len(head) > 1 and head[-1].isdigit():
            head = head[:-1]
        stem = '-'.join(head)
    return stem


def add_archive(dest, path, mid=None, name=None, plan=None, layout=None, replace=()):
    """Installs a game-file mod archive (zip or RAR) the player downloaded, by plan (default: preview's); the id
    and name come from the file name when not given. replace: as install_now's."""
    path = Path(path)
    shown = name or archive_name(path)
    root = mods_dir(dest)
    root.mkdir(parents=True, exist_ok=True)
    settle_leftovers(root)   # before the id: a mod it brings back has its id again
    if not mid:
        mid, taken = slug(shown), reserved_ids(root)
        if mid in WRAPPERS or is_title_id(mid) or file_of_ours(mid):
            # as a folder name it says nothing: normalise would move the mod away. And two archives of that name are hardly
            # the same mod, so the second gets an id of its own
            mid = free_id(root, 'mod-' + mid, ours=taken)
        if mid in taken:   # named like one of our mods
            mid = free_id(root, mid, ours=taken)
    if not valid_id(mid) or mid in WRAPPERS or is_title_id(mid) or file_of_ours(mid):
        raise ModError('mods.bad_id', id=mid)
    with staging(root) as tmp:
        staged = Path(tmp) / mid
        staged.mkdir()
        unpack_romfs(path, staged, dest, plan, layout)
        source = archive.kind_of(path) or 'archive'   # 'zip' or 'rar'
        write_info(staged, 'romfs', shown, source=source)
        own = manifest_says(staged)
        place(root, mid, staged, check_replace(root, mid, [shown, own['name']], own['author'], own['version'], source, replace),
              {'kind': 'romfs', 'version': '', 'name': shown, 'source': source})
    return mid




def set_enabled(dest, mid, on):
    root = mods_dir(dest)
    kind = kind_of(root, mid)
    if not kind or not (root / mid).is_dir():
        raise ModError('mods.not_installed', id=mid)
    if on and (kind == 'lua' or script_mod(root / mid)):
        lua = lua_on(root)
        if mid not in lua and len(lua) >= LUA_ON_MAX:
            raise ModError('mods.lua_limit', mod=mid, max=LUA_ON_MAX)
    both = script_mod(root / mid)   # its script (enabled.txt) and its data and rules (romfs-enabled.txt) switch together
    new = {}
    for k, name in LISTS.items():
        # read once: the game's Mods tab writes the same list, and the later of two writers wins (each writes it whole)
        listed = read_list(root / name)
        if not on and mid in listed:   # in both for any mod: another version may have left it in the one it isn't switched in
            new[root / name] = [i for i in listed if i != mid]
        elif on and mid not in listed and (both or k == kind):   # a game-file mod goes last, a Lua mod first; one that is on stays
            new[root / name] = listed + [mid] if k == 'romfs' else [mid] + listed
    before = {path: path.read_bytes() if path.is_file() else None for path in new}
    try:
        for path, ids in new.items():
            write_list(path, ids)
    except OSError:   # both or neither
        put_files_back(before)
        raise


def put_files_back(before):
    """Gives files what they held before ({path: bytes, None for one that wasn't there})."""
    for path, data in before.items():
        tmp = path.with_name(path.name + '.new')
        try:
            tmp.unlink(missing_ok=True)   # of a write that was refused
            if data is None:
                path.unlink(missing_ok=True)
            elif path.read_bytes() != data:
                tmp.write_bytes(data)
                replace_file(tmp, path)
        except OSError:
            pass


def remove(dest, mid):
    root = mods_dir(dest)
    if not valid_id(mid) or not (root / mid).is_dir():
        raise ModError('mods.not_installed', id=mid)
    if is_builtin(dest, mid):
        raise ModError('mods.builtin', mod=mid)
    files = [root / n for n in (*LISTS.values(), 'catalog.txt', 'library.json')]
    before = {f: f.read_bytes() if f.is_file() else None for f in files}
    gone = root / f'.gone-{mid}-{stamp()}'
    try:
        kind = kind_of(root, mid)
        if kind:
            set_enabled(dest, mid, False)
        catalog = read_list(root / 'catalog.txt')
        if mid in catalog:
            write_list(root / 'catalog.txt', [i for i in catalog if i != mid])
        record = load_record(root)
        if record.pop(mid, None) is not None:
            save_record(root, record)
    except (OSError, UnicodeDecodeError) as e:
        put_files_back(before)
        raise ModError('mods.remove_list', mod=mid, detail=str(e)) from e
    try:
        rename(root / mid, gone)   # before it is deleted: never half a mod under its own name
    except OSError as e:   # still there: on or off as it was
        put_files_back(before)
        raise ModError('mods.remove_held', mod=mid) from e
    for name in copies_of(root, mid):   # or an older version would come back at the game's next start
        try:
            if name.startswith('.old-'):   # another mod's, going by the whole name, may go back
                settle_old(root, name, {mid})
            else:
                settle(root, mid, root / name, name.startswith('.keep-'))
        except OSError:   # held: .gone- stays to say so
            pass
    if not copies_of(root, mid):
        delete_tree(gone)   # what the game holds goes at the next listing


def status(dest, index, notes=None):
    """The library entries joined with what is installed: [{...entry, installed, enabled, update}] plus mods that are
    installed but not in the library. notes, a list, gets the lines of normalise."""
    have = {m['id']: m for m in installed(dest, notes)}
    caps = game_capabilities(dest)
    out = []
    for e in index:
        rows, lacks = [], lacking(dest, e, caps)   # "needs" is what the installed copy lacks, "lacks" what the library's does
        for p in parts_of(e):
            m = have.pop(p['mid'], None)
            rows.append(dict(p, installed=bool(m), enabled=bool(m and m['enabled']),
                             update=bool(m and not m['builtin'] and newer(e.get('version', ''), m['version'])), needs=m and m.get('needs'),
                             unfit=m and m.get('unfit'), builtin=bool(m and m['builtin']), lacks=lacks))
        row = dict(e, installed=any(r['installed'] for r in rows), enabled=any(r['enabled'] for r in rows),
                   update=any(r['update'] for r in rows),
                   builtin=bool(rows) and all(r['builtin'] for r in rows))
        row['lacks'] = lacks
        if e.get('parts'):
            row['parts'] = rows   # each part says what it needs on its own row
        else:
            row['needs'] = rows[0]['needs'] if rows else None
            row['unfit'] = rows[0]['unfit'] if rows else None
        out.append(row)
    for m in have.values():
        own = m.get('descriptions', {})   # a built-in's (or a hand-installed mod's) own text
        out.append(dict(m, installed=True, update=False, description=own.get('en', ''), homepage='',
                        notes=''))
    return out


def with_lacks(cat, state, lacks):
    """A state and why the library's version can't be installed (lacking), if it can't."""
    if not lacks:
        return state
    return cat('mods.state_and_newer', state=state) if lacks == ['?'] else \
        cat('mods.state_and_needs', state=state, names=', '.join(lacks))


def state_text(cat, row):
    """A row's state on the Mods page (installer/gui_mods.py); cat looks a text up by its key."""
    lacks = row.get('lacks') or []
    if not row['installed']:
        return with_lacks(cat, cat('mods.state_available'), lacks)
    state = cat('mods.state_update' if row.get('update') else 'mods.state_on' if row['enabled'] else 'mods.state_off')
    if row['enabled'] and row.get('unfit') and not row.get('needs'):
        # all or nothing, or another game version: what the game said at its last start (mods/mod-status.txt)
        text = cat('mods.state_not_applied', why=row['unfit'])
        return cat('mods.state_two', first=text, second=state) if row.get('update') else text
    needs = row.get('needs')   # mods.needs_of: a requirement the build lacks (mod.json "requires")
    names = needs['names'] if needs else ''
    if row.get('update') and lacks:   # an update that can't be installed says why, once when the copy here lacks the same
        state = with_lacks(cat, state, lacks)
        if names == ', '.join(lacks) and not row['enabled']:
            return state
    if not needs:
        return state
    if row['enabled'] and needs['known']:
        # on, but the game leaves it out, in the words of its Mods tab; an update pending after it (it may drop
        # the requirement)
        text = cat('mods.state_needs_bad') if needs['bad'] else cat('mods.state_needs', names=names)
        return cat('mods.state_two', first=text, second=state) if row.get('update') else text
    # off, or the game never wrote what it has (never run, or a build from before capabilities.txt): what it needs
    if needs['bad']:
        return cat('mods.state_and_needs_bad', state=state)
    return cat('mods.state_and_needs', state=state, names=names)


def overlaps(entry, mid):
    """The names of the entry's parts that are on and overlap the part mid: one contains the other (includes). Both
    on change the same game data twice; the window asks first."""
    parts = {p['mid']: p for p in entry.get('parts') or []}
    me = parts.get(mid)
    if not me:
        return []
    out = []
    for p in parts.values():
        if p['mid'] != mid and p.get('enabled') and (p['id'] in me.get('includes', ())
                                                     or me['id'] in p.get('includes', ())):
            out.append(p['name'])
    return out


def english_catalog():
    return json.loads((Path(__file__).resolve().parent / 'text' / 'en.json').read_text(encoding='utf-8'))


def main(argv=None):
    ap = argparse.ArgumentParser(prog='python -m installer.mods', description=__doc__.splitlines()[0])
    ap.add_argument('--dest', type=Path, required=True, help='install folder (the one with xcx.exe)')
    ap.add_argument('--index', help='library index (format 2, 3 or 4), an https URL or a file '
                                    '(default: the library on GitHub)')
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('list')
    for c in ('install', 'remove', 'enable', 'disable'):
        sub.add_parser(c).add_argument('id')
    sub.choices['install'].add_argument('--file', type=Path, action='append',
                                        help='a download of a manual library entry (once per file)')
    sub.choices['install'].add_argument('--part', action='append', help='a part to download (default: all)')
    asks = '--replace', dict(action='store_true', help="replace a folder put there by hand, or changed since its install; "
                                                       "the old folder is kept in " + os.path.join('mods', KEPT))
    sub.choices['install'].add_argument(asks[0], **asks[1])
    for c in ('add', 'add-zip'):
        z = sub.add_parser(c)
        z.add_argument('zip', type=Path)
        z.add_argument('--id')
        z.add_argument('--top', help='the folder of the archive that holds the game folders (after layout.several)')
        z.add_argument(asks[0], **asks[1])
        z.add_argument('--yes', action='store_true', help='install even when the layout needs a look')
    args = ap.parse_args(argv)
    try:
        if args.cmd == 'list':
            notes = []
            print(json.dumps(status(args.dest, fetch_index(args.index), notes), indent=1))
            for note, params in notes:
                print(f'{note} {json.dumps(params)}', file=sys.stderr)
        elif args.cmd == 'install':
            entry = next((e for e in fetch_index(args.index) if e['id'] == args.id), None)
            if not entry:
                raise ModError('mods.not_in_library', id=args.id)
            result = install(args.dest, entry, files=args.file, parts=args.part, replace=args.replace,
                             refetch=lambda: fetch_index(args.index))
            print('installed ' + ', '.join(result['installed']))
            for path in result['unknown']:
                print(f'not a file of {args.id}: {path}', file=sys.stderr)
        elif args.cmd in ('add', 'add-zip'):
            try:
                listed = fetch_index(args.index)
            except ModError:
                listed = []   # no library to ask: the file is installed for what it is
            refuse_listed(listed, args.zip)
            p = preview(args.dest, args.zip, args.top)
            english = english_catalog()
            for line in mod_layout.describe(p, lambda i, **k: english.get(i, i).format(**k)):
                print(line)
            if mod_layout.needs_confirm(p) and not args.yes:
                print('not installed: check the lines above, then run again with --yes', file=sys.stderr)
                return 1
            print(f'installed {add_archive(args.dest, args.zip, args.id, plan=p, replace=args.replace)}')
        elif args.cmd == 'remove':
            remove(args.dest, args.id)
            print(f'removed {args.id}')
        else:
            set_enabled(args.dest, args.id, args.cmd == 'enable')
            print(f'{args.cmd}d {args.id}')
    except AskReplace as e:
        print(english_catalog()[e.id].format(**e.params), file=sys.stderr)
        print(f'{e.id}: nothing was changed; run again with --replace to do it. The old folder is kept in {os.path.join("mods", KEPT)}', file=sys.stderr)
        return 1
    except ModError as e:
        print(f'{e.id} {json.dumps(e.params)}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
