"""Check the folders of our own mods against docs/mod-folders.md.

    python tools/check_mod_folders.py [FOLDER ...] [--installed]

FOLDER is one mod's folder; without any, each folder of tools/data/builtin-mods/ that holds a text/ folder, a tutorial or a
README is checked. --installed: laid out as in a game folder's mods/ (romfs/ instead of files/). Exit 1 with one line a
mistake. tests/mod_folders_test.py runs it, with the texts each feature's code asks for (used_texts).
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCES = ROOT / 'tools' / 'data' / 'builtin-mods'
ID = re.compile(r'^[a-z][a-z0-9._-]{0,62}(?<!\.)$')
NAME = re.compile(r'^[a-z0-9][a-z0-9._-]{0,62}$')
GAME = ('en', 'ja', 'fr', 'de', 'it', 'es', 'ko', 'zh-Hans', 'zh-Hant')   # the game's languages
MENU = ('en', 'zh-Hans')   # our menu's (runtime/ui_text.c)
# keys the Mod Catalog will show, a window that comes later (docs/mod-catalog-cards.md); every folder of ours has them already
CATALOG = {'scope': ('all', 'save'), 'coop': ('shared', 'local', 'never'), 'applies': ('live', 'area', 'load', 'restart')}
BUTTONS = {'BTN_A', 'BTN_Y', 'BTN_PLUS', 'BTN_MINUS'}
WORD = re.compile(r'\{([A-Z][A-Z0-9_]*)\}')
# the conversions of a printf format: flags, width, precision, length and the letter; "%%" is a percent sign. "* " and "%n"
# never: no text needs them, and the code could not fill them in.
CONVERSION = re.compile(r'%(%|[-+ #0]*[0-9]*(?:\.[0-9]+)?(?:hh|h|ll|l|z)?[diuxXcsfeg])')
TABS = ('combat', 'field', 'menu', 'system')
TOP_FILES = re.compile(r'^(mod\.json|library\.ini|(README|CHANGELOG)(\.[a-z]{2}(-[A-Za-z]{2,4})?)?\.md)$')
SCRIPT_FILES = ('main.c', 'main.wasm')   # a script of ours and its source, always both (tools/wasm_mod/make_ours.py)
TOP_DIRS = ('pictures', 'text', 'tutorial', 'art')
PAGE_BYTES, PAGE_LINES, PAGES = 511, 3, 8   # runtime/tutorials_mod.c SHOWN, the game's window, tutorials.h


def conversions(text):
    """The conversions of a format in order ('%%' left out), or None when it has a '%' that is none."""
    left = CONVERSION.sub('', text)
    return None if '%' in left else [m.group(0) for m in CONVERSION.finditer(text) if m.group(0) != '%%']


def jpeg_size(data):
    """(width, height) of a baseline JPEG, else None."""
    if data[:2] != b'\xff\xd8':
        return None
    i = 2
    while i + 9 <= len(data) and data[i] == 0xFF:
        marker = data[i + 1]
        if marker == 0xC0:
            h, w = struct.unpack('>HH', data[i + 5:i + 9])
            return w, h
        if 0xC1 <= marker <= 0xCF and marker not in (0xC4, 0xC8, 0xCC):
            return None   # progressive and the like: the game's window can't show it
        i += 2 + struct.unpack('>H', data[i + 2:i + 4])[0]
    return None


def no_twice(pairs):
    out = {}
    for k, v in pairs:
        if k in out:
            raise ValueError(f'"{k}" is there twice')
        out[k] = v
    return out


def page_keys(source=ROOT / 'runtime' / 'mod_page.c'):
    """{'field', 'option', 'page', 'action', 'section': the keys}: the lists the game's reader refuses a page by, from its source."""
    out = {}
    for m in re.finditer(r'static const char \*const (\w*?)_?keys\[\] = \{([^}]*)\};', source.read_text(encoding='utf-8')):
        what = m.group(1) or ('page' if 'field' in out else 'field')   # the two called keys: read_field's, then mod_page_read's
        out[what] = set(re.findall(r'"([^"]+)"', m.group(2)))
    if set(out) != {'field', 'option', 'page', 'action', 'section'}:
        raise SystemExit(f'{source.name}: its lists of page keys could not be read ({", ".join(out)})')
    return out


class Folder:
    def __init__(self, path, installed=False):
        self.path, self.data, self.wrong, self.texts = Path(path), 'romfs' if installed else 'files', [], {}

    def bad(self, where, what):
        self.wrong.append(f'{self.path.name}/{where}: {what}')

    def json(self, rel):
        try:
            v = json.loads((self.path / rel).read_text(encoding='utf-8'), object_pairs_hook=no_twice)
        except (OSError, ValueError) as e:
            self.bad(rel, e)
            return {}
        if not isinstance(v, dict):
            self.bad(rel, 'not an object')
            return {}
        return v

    def part(self, rel, key):
        """The strings (or rows) of a format 1 file under text/."""
        v = self.json(rel)
        if not v:
            return {}
        if v.get('format') != 1 or not isinstance(v.get(key), dict):
            self.bad(rel, f'"format": 1 and an object "{key}" are needed')
            return {}
        return v[key]

    def check(self, uses=None):
        """The mistakes. uses: {text name: ('the conversions its code fills in', None when it is no format; the languages it needs)}; None: not
        known (the code doesn't ask for this folder's texts yet)."""
        if not self.path.is_dir():
            return [f'{self.path}: no such folder']
        manifest = self.json('mod.json')
        if not ID.match(self.path.name):
            self.bad('', 'not a mod id')
        if manifest.get('id') != self.path.name:
            self.bad('mod.json', '"id" is not the folder\'s name')
        if not isinstance(manifest.get('version'), str) or not manifest.get('version'):
            self.bad('mod.json', 'no "version"')
        if manifest.get('all_or_nothing') is not True:
            self.bad('mod.json', '"all_or_nothing": true is missing')
        for key, values in CATALOG.items():
            if manifest.get(key) not in values:
                self.bad('mod.json', f'"{key}" is one of {", ".join(values)}')
        for need in ('library.ini', 'README.md', 'CHANGELOG.md'):
            if not (self.path / need).is_file():
                self.bad(need, 'missing')
        script = 'main.wasm' in (manifest.get('draw'), manifest.get('script'))
        for name in SCRIPT_FILES if script else ():
            if not (self.path / name).is_file():
                self.bad(name, 'missing: a script of ours is there with its source')
        for p in self.path.iterdir():
            if script and p.name in SCRIPT_FILES and p.is_file():
                continue
            if not (p.name in TOP_DIRS + (self.data,) if p.is_dir() else TOP_FILES.match(p.name)):
                self.bad(p.name, 'not a part of a mod folder')
        self.check_settings(manifest.get('settings'))
        tutorial = manifest.get('tutorial')
        self.check_texts(uses, tutorial_names(tutorial))
        if tutorial is not None:
            self.check_tutorial(tutorial)
        return self.wrong

    def check_settings(self, page):
        """The settings page's ids and keys: the game leaves out a page with a bad one (runtime/mod_page.c, id_ok and keys_known)."""
        def ids(v):
            if isinstance(v, dict):
                if 'id' in v:
                    yield v['id']
                v = [x for k, x in v.items() if k in ('fields', 'sections', 'options')]
            for x in v if isinstance(v, list) else []:
                yield from ids(x)
        for i in ids(page):
            if not isinstance(i, str) or not ID.match(i):
                self.bad('mod.json "settings"', f'"{i}" is not an id: a lowercase letter first, then a-z, 0-9 and . _ -')
        if not isinstance(page, dict) or page.get('version') != 2:
            return   # a version 1 page ignores keys it doesn't know
        known = page_keys()

        def keys(v, what):
            for k in v if isinstance(v, dict) else ():
                if k not in known[what] and not k.startswith('x-'):
                    self.bad('mod.json "settings"', f'"{k}" is not a key this build reads in a {what}, so the game leaves out the whole page')
                elif k in ('fields', 'options', 'sections', 'actions'):
                    for x in v[k] if isinstance(v[k], list) else ():
                        keys(x, k[:-1])
        keys(page, 'page')

    def check_texts(self, uses, tutorial):
        folder = self.path / 'text'
        files = sorted(folder.glob('*')) if folder.is_dir() else []
        if not files:
            if uses:
                self.bad('text/en.json', 'missing, and the code asks for texts')
            return
        words = self.part('text/words.json', 'words') if (folder / 'words.json').is_file() else {}
        for w, row in words.items():
            ok = isinstance(row, dict) and isinstance(row.get('en'), str) and type(row.get('row')) is int and \
                re.fullmatch('[0-9A-F]{8}', str(row.get('table')))
            if not re.fullmatch('[A-Z][A-Z0-9_]*', w) or w in BUTTONS or not ok:
                self.bad('text/words.json', f'"{w}" needs "table" (8 hex digits), "row" and "en"')
        for f in files:
            if f.name == 'words.json':
                continue
            if f.suffix != '.json' or f.stem not in GAME:
                self.bad(f'text/{f.name}', 'not <language>.json')
                continue
            self.texts[f.stem] = self.part(f'text/{f.name}', 'texts')
        en = self.texts.get('en')
        if en is None:
            self.bad('text/en.json', 'missing')
            return
        for lang, texts in self.texts.items():
            where = f'text/{lang}.json'
            for name, t in texts.items():
                if not NAME.match(name):
                    self.bad(where, f'"{name}" is not a name')
                if not isinstance(t, str) or not t:
                    self.bad(where, f'"{name}" is not a text')
                    continue
                if any(ord(c) < 32 and c != '\n' for c in t):
                    self.bad(where, f'"{name}" has a control character')
                for w in set(WORD.findall(t)) - BUTTONS - set(words):
                    self.bad(where, f'"{name}": {{{w}}} is not in words.json')
                if name not in en:
                    self.bad(where, f'"{name}" is not in en.json')
                elif isinstance(en[name], str) and uses and name in uses and uses[name][0] is not None:
                    if conversions(t) != uses[name][0].split():
                        self.bad(where, f'"{name}" has other % parts than the code fills in ({uses[name][0] or "none"})')
        # A text needs the languages of the place it shows in: the tutorial the game's, the code's what its list says.
        need = {name: GAME for name in tutorial}
        for name, (_, langs) in (uses or {}).items():
            need[name] = tuple(dict.fromkeys(need.get(name, ()) + langs))
        for name, langs in need.items():
            for lang in langs:
                if name not in self.texts.get(lang, {}):
                    self.bad(f'text/{lang}.json', f'"{name}" is missing')
        if uses is not None:
            for name in sorted(set(en) - set(need)):
                self.bad('text/en.json', f'nothing asks for "{name}"')

    def check_tutorial(self, t):
        where = 'mod.json "tutorial"'
        if not isinstance(t, dict) or not isinstance(t.get('pages'), list) or not 1 <= len(t['pages']) <= PAGES:
            self.bad(where, f'an object with 1 to {PAGES} "pages" is needed')
            return
        if not re.fullmatch('[a-z0-9_.-]{1,86}', str(t.get('id', ''))):
            self.bad(where, 'no good "id"')
        if t.get('tab') not in TABS:
            self.bad(where, f'"tab" is one of {", ".join(TABS)}')
        names = [('title', t.get('title'))]
        for i, p in enumerate(t['pages'], 1):
            p = p if isinstance(p, dict) else {}
            names.append((f'page {i}', p.get('text')))
            pic = str(p.get('picture', ''))
            f = self.path / pic
            if not re.fullmatch(r'tutorial/[a-z0-9_-]+\.jpg', pic) or not f.is_file():
                self.bad(where, f'page {i}: no picture "{pic}"')
            elif jpeg_size(f.read_bytes()) != (704, 400):
                self.bad(pic, 'not a baseline JPEG of 704 x 400')
        for what, name in names:
            if not isinstance(name, str) or not isinstance(self.texts.get('en', {}).get(name), str):
                self.bad(where, f'{what}: "{name}" is not in text/en.json')
                continue
            for lang, texts in self.texts.items():
                s = texts.get(name)
                if isinstance(s, str) and (len(s.encode('utf-8')) > PAGE_BYTES or s.count('\n') >= PAGE_LINES):
                    self.bad(f'text/{lang}.json', f'"{name}" is over {PAGE_LINES} lines or {PAGE_BYTES} bytes, for the tutorial')


def tutorial_names(t):
    """The text names a mod.json "tutorial" uses."""
    pages = t.get('pages') if isinstance(t, dict) else None
    names = [t.get('title'), *(p.get('text') for p in pages if isinstance(p, dict))] if isinstance(pages, list) else []
    return [n for n in names if isinstance(n, str)]


# runtime/folder_text.h: {"name", "%d"} written out, or a list macro of X(T_ID, "name", "%d") given FOLDER_TEXT_USE
USE = re.compile(r'(?:\{|\bX\(\s*\w+\s*,)\s*"([^"]+)"\s*,\s*(NULL|"[^"]*")\s*[})]')
MACRO = re.compile(r'(\w+)\(FOLDER_TEXT_USE\)')
PLACES = {'MENU': MENU, 'GAME': GAME, 'ROWS': ('en',)}   # ROWS: a language without the text leaves the game's own line
LIST = re.compile(r'\bFolderTextUse\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{(.*?)\}\s*;', re.S)
TEXTS = re.compile(r'\bFolderTexts\s+\w+\s*=\s*\{\s*"([^"]+)"\s*,\s*FOLDER_TEXT_(MENU|GAME|ROWS)\s*,\s*(\w+)\s*,')


def macro_body(name, src, runtime):
    """The list `#define <name>(X)` of a source: its own, or that of a header of runtime/ it includes (texts several files ask for)."""
    headers = [runtime / h for h in re.findall(r'^#include "(?:\.\./)?([\w/]+\.h)"', src, re.M)]
    for s in [src, *(h.read_text(encoding='utf-8') for h in headers if h.is_file())]:
        d = re.search(rf'#define {name}\(X\)((?:.*\\\r?\n)*.*)', s)
        if d:
            return d.group(1)
    return ''


def used_texts(runtime=ROOT / 'runtime'):
    """{mod: {text name: (conversions, languages)}} from every `FolderTexts x = {"mod", where, uses, n}` in the runtime's sources."""
    out = {}
    for f in sorted([*runtime.glob('*.c'), *runtime.glob('ui/*.cpp')]):
        src = f.read_text(encoding='utf-8')
        if 'FolderTexts' not in src:
            continue
        lists = {}
        for m in LIST.finditer(src):
            body = m.group(2)
            for macro in MACRO.findall(body):
                body += macro_body(macro, src, runtime)
            lists[m.group(1)] = {n: None if a == 'NULL' else a.strip('"') for n, a in USE.findall(body)}
            if not lists[m.group(1)]:
                raise SystemExit(f'{f.name}: no texts could be read from the list {m.group(1)} (runtime/folder_text.h shows the forms)')
        for mod, place, uses in TEXTS.findall(src):
            if uses not in lists:
                raise SystemExit(f'{f.name}: the text list {uses} of {mod} is not in the same file')
            langs = PLACES[place]
            for name, args in lists[uses].items():
                had = out.setdefault(mod, {}).get(name)
                if had and had[0] != args:
                    raise SystemExit(f'{f.name}: "{name}" of {mod} is filled in differently elsewhere')
                out[mod][name] = (args, tuple(dict.fromkeys((had[1] if had else ()) + langs)))
    return out


def ours():
    """The source folders in the new layout: those with a README of their own."""
    return sorted(p.parent for p in SOURCES.glob('*/README.md'))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('folder', nargs='*', type=Path)
    ap.add_argument('--installed', action='store_true')
    a = ap.parse_args()
    uses, wrong = used_texts(), []
    folders = a.folder or ours()
    for f in folders:
        wrong += Folder(f, a.installed).check(uses.get(f.name))
    print('\n'.join(wrong) if wrong else f'{len(folders)} mod folder(s) fine')
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
