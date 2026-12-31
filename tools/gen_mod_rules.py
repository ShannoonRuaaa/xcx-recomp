"""Write runtime/mod_notes_rules.inc: the table the notes for a mod's author go by (runtime/mod_notes.c), from
tools/data/mod-check/mod-rules.json. tools/data/mod-check/README.md says what the words in that file mean.

Run this after changing the rules; tests/mod_rules_table_test.py fails while the .inc is not current.

    python tools/gen_mod_rules.py [--check]
"""
import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / 'tools' / 'data' / 'mod-check' / 'mod-rules.json'
OUT = ROOT / 'runtime' / 'mod_notes_rules.inc'
FORMAT = 1

KINDS = ('any', 'text', 'word', 'first-word', 'category', 'id', 'name', 'tag', 'link', 'picture', 'answer', 'when', 'folder',
         'versions', 'script', 'bool', 'whole', 'option', 'list', 'object', 'map', 'settings')
# as mod_note_effect_name (runtime/mod_notes.c), and the C name where it is another
EFFECTS = {'none': 'NONE', 'cut': 'CUT', 'default': 'DEFAULT', 'value': 'VALUE', 'entry': 'ENTRY',
           'saves': 'SAVES', 'settings': 'PAGE', 'rules': 'RULES', 'names': 'STATE', 'script': 'SCRIPT', 'file': 'FILE', 'mod': 'MOD'}
TYPE_KEYS = {'x-note', 'kind', 'wrong', 'over', 'unknown', 'x-keys', 'languages', 'names', 'min', 'max', 'words', 'item', 'text',
             'object', 'keys'}
KEY_FLAGS = {'need': 'KEY_NEED', 'number': 'KEY_NUMBER', 'once': 'KEY_ONCE'}
LINKS = ('item', 'text', 'object')
TYPE_NAME = re.compile(r'[a-z][a-z0-9]*(-[a-z0-9]+)*\Z')
WORD = re.compile(r'[A-Za-z0-9._-]{1,32}\Z')
KEYS_MAX = 64   # object() keeps the keys it has met in 64 bits


class Wrong(Exception):
    pass


def no_twins(pairs):
    out = {}
    for k, v in pairs:
        if k in out:
            raise Wrong(f'"{k}" is there twice')
        out[k] = v
    return out


def c_name(name):
    return name.upper().replace('-', '_')


def words_of(rules, words, where):
    if isinstance(words, str):
        if words not in rules['words']:
            raise Wrong(f'{where}: no list "{words}" in "words"')
        words = rules['words'][words]
    if not words or not all(isinstance(w, str) and WORD.match(w) for w in words) or len(set(words)) != len(words):
        raise Wrong(f'{where}: its words are letters, digits and . _ -, each once')
    return words


def refs(t):
    return [t[s] for s in LINKS if s in t] + [k['takes'] for k in t.get('keys', {}).values()]


def check(rules):
    types = rules['types']
    if rules.get('format') != FORMAT:
        raise Wrong(f'"format" is not {FORMAT}')
    for name, t in types.items():
        if not TYPE_NAME.match(name):
            raise Wrong(f'type "{name}": lower case letters, digits and - between them')
        for k in t:
            if k not in TYPE_KEYS:
                raise Wrong(f'type "{name}": no such key "{k}"')
        if t.get('kind') not in KINDS:
            raise Wrong(f'type "{name}": no such kind "{t.get("kind")}"')
        for k in ('wrong', 'over', 'unknown'):
            if k in t and t[k] not in EFFECTS:
                raise Wrong(f'type "{name}": {k} "{t[k]}" is no effect')
        if ('keys' in t) != (t['kind'] == 'object') or len(t.get('keys', {})) > KEYS_MAX:
            raise Wrong(f'type "{name}": "keys" (at most {KEYS_MAX}) goes with an object')
        if ('words' in t) != (t['kind'] in ('word', 'first-word')):
            raise Wrong(f'type "{name}": "words" goes with a word')
        for r in refs(t):
            if r not in types:
                raise Wrong(f'type "{name}": no type "{r}"')
        for k, v in t.get('keys', {}).items():
            if set(v) - {'takes', *KEY_FLAGS}:
                raise Wrong(f'type "{name}", key "{k}": takes, need, once and number are all it can have')


def ordered(types):
    """The types, each after those it speaks of."""
    done, going, out = set(), set(), []

    def visit(name):
        if name in done:
            return
        if name in going:
            raise Wrong(f'type "{name}" speaks of itself')
        going.add(name)
        for r in refs(types[name]):
            visit(r)
        done.add(name)
        out.append(name)
    for name in types:
        visit(name)
    return out


def joined(words):
    return '"|' + '|'.join(words) + '|"'


def number(v, name):
    if v == 'u32':
        return '-1'   # Spec.hi: past an int, the whole 32 bits
    if type(v) is not int or not -2**31 < v < 2**31:
        raise Wrong(f'type "{name}": min and max are whole numbers, or "u32"')
    return str(v)


def table(rules):
    check(rules)
    types = rules['types']
    out = ['// Written by tools/gen_mod_rules.py from tools/data/mod-check/mod-rules.json: change that and run it again.', '',
           f'#define CATEGORY_WORDS {joined(words_of(rules, "categories", "categories"))}',
           'static const char *const LANGUAGES[] = {'
           + ', '.join(f'"{w}"' for w in words_of(rules, 'languages', 'languages')) + '};', '']
    for name in ordered(types):
        t, c = types[name], c_name(name)
        if 'keys' in t:
            out.append(f'static const Key {c}_KEYS[] = {{')
            for k, v in t['keys'].items():
                flags = ' | '.join(f for j, f in KEY_FLAGS.items() if v.get(j)) or '0'
                out.append(f'    {{{json.dumps(k)}, &{c_name(v["takes"])}, {flags}}},')
            out.append('    {NULL, NULL, 0}};')
        parts = [f'.kind = K_{c_name(t["kind"])}']
        for key, field in (('wrong', 'effect'), ('over', 'over'), ('unknown', 'closed')):
            if key in t:
                parts.append(f'.{field} = MOD_EFFECT_{EFFECTS[t[key]]}')
        for key, field in (('x-keys', 'notes'), ('languages', 'langs'), ('names', 'names')):
            if t.get(key):
                parts.append(f'.{field} = 1')
        for key, field in (('min', 'lo'), ('max', 'hi')):
            if key in t:
                parts.append(f'.{field} = {number(t[key], name)}')
        if 'words' in t:
            parts.append(f'.words = {joined(words_of(rules, t["words"], name))}')
        if 'keys' in t:
            parts.append(f'.keys = {c}_KEYS')
        parts += [f'.{s} = &{c_name(t[s])}' for s in LINKS if s in t]
        out.append(f'static const Spec {c} = {{{", ".join(parts)}}};')
    return '\n'.join(out) + '\n'


def read(path=SOURCE):
    return json.loads(path.read_text(encoding='utf-8'), object_pairs_hook=no_twins)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--check', action='store_true', help='only say whether the .inc is current')
    args = ap.parse_args()
    try:
        text = table(read())
    except (Wrong, ValueError) as e:
        sys.exit(f'{SOURCE.relative_to(ROOT).as_posix()}: {e}')
    if args.check:
        if not OUT.is_file() or OUT.read_text(encoding='utf-8') != text:
            sys.exit(f'{OUT.relative_to(ROOT).as_posix()} is not current: run python tools/gen_mod_rules.py')
        return
    OUT.write_text(text, encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
