"""The "What's new" data of an install: the release package carries release-notes.json (tools/gather_changelog.py
writes it at release time, from the changelog fragments); Setup checks it and writes <game folder>/whats-new.json.

The game shows the file once after an update, from the install, so it works offline and under RecompLauncher.
A package without notes for its own version (a test build, a dev checkout, a release with no fragments) leaves no
whats-new.json behind: an older one would describe the wrong version.
"""
import json
import os
import re
from pathlib import Path

SOURCE = 'release-notes.json'    # in the release folder
TARGET = 'whats-new.json'        # in the game folder
MAX_EARLIER = 8                  # as tools/gather_changelog.py


def semver(version):
    """The version without its build part: '0.2.1+973c626' -> '0.2.1'; '0.3.0-rc1' stays '0.3.0-rc1', so a release
    candidate's notes never match the final package or the other way round."""
    return version.strip().split('+', 1)[0]


def text_list(value):
    return [v for v in value if isinstance(v, str) and v.strip()] if isinstance(value, list) else []


def items(value):
    """The highlights of a list that have a title, with their text keys only."""
    return [{k: h[k] if isinstance(h.get(k), str) else '' for k in ('title', 'text', 'setting', 'opens')}
            for h in (value if isinstance(value, list) else [])
            if isinstance(h, dict) and isinstance(h.get('title'), str) and h['title'].strip()]


def mods(value):
    """The new mods of a list that have an id and a name, with their text keys and their words in other languages only."""
    found = []
    for m in value if isinstance(value, list) else []:
        if not isinstance(m, dict) or not all(isinstance(m.get(k), str) and m[k].strip() for k in ('id', 'name')):
            continue
        words = m['text'] if isinstance(m.get('text'), dict) else {}
        text = {lang: {k: w[k] for k in ('name', 'tagline') if isinstance(w.get(k), str) and w[k].strip()}
                for lang, w in words.items() if isinstance(w, dict)}
        found.append({**{k: m[k] if isinstance(m.get(k), str) else '' for k in ('id', 'name', 'tagline', 'author', 'cover')},
                      **({'category': text_list(m['category'])} if text_list(m.get('category')) else {}),
                      'text': {lang: w for lang, w in text.items() if w}})
    return found


def credits(value):
    """What each contributor did, and the GitHub name of one who goes by another: the entries with a name and either."""
    found = [{k: c[k] for k in ('name', 'text', 'github') if isinstance(c.get(k), str) and c[k].strip()}
             for c in (value if isinstance(value, list) else []) if isinstance(c, dict)]
    return [c for c in found if 'name' in c and len(c) > 1]


def number(version):
    """'0.3.1' -> (0, 3, 1) and '0.3.0' -> (0, 3), for comparing; None for anything but a final version."""
    if not isinstance(version, str) or not re.fullmatch(r'[0-9]{1,9}(\.[0-9]{1,9}){0,7}', version):
        return None
    key = [int(n) for n in version.split('.')]
    while key and not key[-1]:
        key.pop()
    return tuple(key)


def earlier(value, version):
    """The earlier releases' notes that can be used, newest first: a broken one, a repeated one or one that isn't older
    than version is left out by itself."""
    own, found = number(re.split('[-+]', version)[0]), {}
    for entry in value if isinstance(value, list) else []:
        notes = clean_one(entry)
        key = number(notes['version']) if notes else None
        if key is not None and own is not None and key < own:
            found.setdefault(key, notes)
    return [found[k] for k in sorted(found, reverse=True)][:MAX_EARLIER]


def clean(notes):
    """The notes with only the known keys and types (changelog/README.md, "Highlights"), those of the earlier releases
    they carry among them, or None when unusable."""
    own = clean_one(notes)
    before = earlier(notes.get('earlier'), own['version']) if own else []
    return {**own, 'earlier': before} if before else own


def clean_one(notes):
    """One release's notes, without earlier ones."""
    if not isinstance(notes, dict) or not isinstance(notes.get('version'), str):
        return None
    notice = [{k: n[k] for k in ('title', 'text')} for n in items([notes.get('notice')])]
    sections = []
    for s in notes.get('sections') if isinstance(notes.get('sections'), list) else []:
        if isinstance(s, dict) and isinstance(s.get('name'), str) and text_list(s.get('lines')):
            sections.append({'name': s['name'], 'lines': text_list(s['lines'])})
    return {'version': notes['version'], **({'notice': notice[0]} if notice else {}),
            'highlights': items(notes.get('highlights')), 'also': items(notes.get('also')),
            'mods': mods(notes.get('mods')), 'sections': sections,
            'contributors': text_list(notes.get('contributors')),
            **({'credits': credits(notes['credits'])} if credits(notes.get('credits')) else {})}


def write(layout, dest):
    """Write dest/whats-new.json for layout.release, or remove a stale one. Returns 'written', 'none' or 'removed'.
    Never raises for a missing or broken notes file: the notes are a courtesy, not part of the build."""
    target = Path(dest) / TARGET
    notes = None
    source = Path(layout.root) / SOURCE
    if not layout.dev and source.is_file():
        try:
            notes = clean(json.loads(source.read_text(encoding='utf-8-sig')))
        except Exception:   # unreadable, not JSON, nested too deep: no notes, never a failed install
            notes = None
    if notes and semver(notes['version']) and semver(notes['version']) == semver(layout.release):
        tmp = target.with_name(TARGET + '.tmp')
        try:
            tmp.write_text(json.dumps(notes, ensure_ascii=False, indent=1) + '\n', encoding='utf-8')
            os.replace(tmp, target)
            return 'written'
        except (OSError, ValueError):   # ValueError: text that cannot be UTF-8, like a lone surrogate
            tmp.unlink(missing_ok=True)
            # an older version's file must not be left to describe the wrong build
            target.unlink(missing_ok=True)
            raise
    if target.is_file():
        target.unlink()
        return 'removed'
    return 'none'
