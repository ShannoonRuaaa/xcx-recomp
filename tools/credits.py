"""Credits: the README's People section from runtime/credits.inc, and the checks on every credit line.

Who built each setting is a credit line beside its row (runtime/cfg_rows/*.inc, CFG_CREDIT and CFG_CREDIT_PARTS); the
people and projects of the F1 menu's Credits tab are runtime/credits.inc. The README's People section is written from
the same file, so the two never disagree. runtime/cfg_rows/README.md, "Credits", says how to credit a new setting.

    python tools/credits.py            checks (tests/credits_test.py runs the same); exit 1 on a problem
    python tools/credits.py --write    rewrites the README's People section from runtime/credits.inc
    python tools/credits.py --sort     puts the contributors in order, the most commits first as GitHub counts them (needs
                                       the network), then does --write; collaborators keep their order (docs/releasing.md)

Checked: every setting row (a CFG_ROW outside the test rows) has a credit line for its row; a credit line names a
setting that has a row and, for a value, one of the row's values, once; at most 16 names, each under 40 characters,
all of them under 128 bytes (runtime/credits.c); parts name other values of the same row; every name
in a credit line is a person of runtime/credits.inc, by their GitHub name, and so is each name a changelog entry
credits (changelog/<n>.md, "(#n, by a and b)" at the end of a line), so a first-time contributor adds their own line;
no person is listed twice; the name someone goes by (CREDIT_CONTRIBUTOR_AS) is 1 to 39 bytes without a "|", and a
line's names stay under 128 bytes with those; the README's People section is what --write would write.
"""
import json
import re
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import cfg_rows  # noqa: E402

INC = ROOT / 'runtime' / 'credits.inc'
README = ROOT / 'README.md'
BEGIN = '<!-- people: written by tools/credits.py from runtime/credits.inc; edit that file, then run it with --write -->'
END = '<!-- people: end -->'
# A contributor who goes by another name: (github name, shown name, what); the name fields stay under credits.c's 40 bytes.
_AS = re.compile(r'^\s*CREDIT_CONTRIBUTOR_AS\s*\(\s*"([^"\\]*)"\s*,\s*"([^"\\]*)"\s*,\s*((?:"[^"\\]*"\s*)+)\)\s*(?://.*)?$')
_LINE = re.compile(r'^\s*CREDIT_(COLLABORATOR|CONTRIBUTOR|PROJECT)\s*\(\s*"([^"\\]*)"\s*,\s*((?:"[^"\\]*"\s*)+)\)\s*(?://.*)?$')


def people(path=INC):
    """{'COLLABORATOR': [(name, what)], 'CONTRIBUTOR': [...], 'PROJECT': [...], 'SHOWN': {name: shown name}} in file order,
    name the GitHub name; SHOWN has the contributors who go by another one. Anything but these lines, comments and blank
    lines raises ValueError: a subset of what the compiler takes (no escaped quotes, no comment inside an entry
    that goes on over lines), so the file stays simple to read and to check."""
    out = {'COLLABORATOR': [], 'CONTRIBUTOR': [], 'PROJECT': [], 'SHOWN': {}}
    lines = Path(path).read_text(encoding='utf-8').splitlines()
    n = 0
    while n < len(lines):
        start, s = n + 1, lines[n].strip()
        n += 1
        if not s or s.startswith('//'):
            continue
        # a long "what" goes on as adjacent C strings on the lines after, up to the closing parenthesis
        while not re.search(r'\)\s*(?://.*)?$', s) and n < len(lines) and lines[n].strip().startswith('"'):
            s += ' ' + lines[n].strip()
            n += 1
        m, alias = _LINE.match(s), _AS.match(s)
        if alias:
            kind, name, what = 'CONTRIBUTOR', alias.group(1), alias.group(3)
            out['SHOWN'][name] = alias.group(2)
        elif m:
            kind, name, what = m.groups()
        else:
            raise ValueError(f'{Path(path).name}:{start}: not a CREDIT_COLLABORATOR / CREDIT_CONTRIBUTOR / '
                             f'CREDIT_CONTRIBUTOR_AS / CREDIT_PROJECT line: {s}')
        out[kind].append((name, ''.join(re.findall(r'"([^"\\]*)"', what))))
    return out


def section(p=None):
    """The README's People section, between its markers (included)."""
    p = p or people()
    lines = [BEGIN, '']
    for title, kind in (('Collaborators', 'COLLABORATOR'), ('Contributors', 'CONTRIBUTOR')):
        lines += [f'**{title}**', '']
        for name, what in p[kind]:
            shown = f'{p["SHOWN"][name]} ({name} on GitHub)' if name in p['SHOWN'] else name
            lines.append(f'- [{shown}](https://github.com/{name}): {what}')
        lines += ['']
    lines.pop()
    lines += ['', 'Each setting in the F1 menu names who added it under its description; the Credits tab lists the '
              'people above, the authors whose mods the mod library lists, the projects below and the community cheat '
              'list\'s authors.', '', END]
    return '\n'.join(lines)


def readme_with(text, sec):
    """text with its People section replaced by sec; ValueError without the markers."""
    i, j = text.find(BEGIN), text.find(END)
    if i < 0 or j < i:
        raise ValueError(f'README.md has no People section between "{BEGIN}" and "{END}"')
    return text[:i] + sec + text[j + len(END):]


CONTRIBUTORS = 'https://api.github.com/repos/jmars125/xcx-recomp/contributors?anon=1&per_page=100'
# Commits whose address belongs to no GitHub account are counted under the name in the commit.
NO_ACCOUNT = {'Silent': 's-ilent', 'Simon W. Jackson': 'simonwjackson'}
_CONTRIBUTOR = re.compile(r'^\s*CREDIT_CONTRIBUTOR(?:_AS)?\s*\(\s*"([^"\\]*)"')


def commits(rows):
    """{github name in lower case: commits} from GitHub's list of contributors; prints the ones it can't name."""
    out = {}
    for row in rows:
        if not row.get('login') and row.get('name') not in NO_ACCOUNT:
            print(f'no GitHub account: {row["contributions"]} commit(s) by "{row.get("name")}" (NO_ACCOUNT can name them)')
        name = (row.get('login') or NO_ACCOUNT.get(row.get('name'), '')).lower()
        if name:
            out[name] = out.get(name, 0) + row['contributions']
    return out


def sorted_inc(text, count):
    """The text of credits.inc with its contributors by count, the highest first; equal ones, and those GitHub counts
    nothing for (someone else carried their work in), stay in the order they had. Their entries must stand together."""
    lines = text.splitlines(keepends=True)
    entries, at, n = [], None, 0
    while n < len(lines):
        m = _CONTRIBUTOR.match(lines[n])
        if not m:
            n += 1
            continue
        end = n + 1
        while end < len(lines) and lines[end].lstrip().startswith('"'):
            end += 1
        if at is None:
            at = n
        elif n != at + sum(len(e) for _, e in entries):
            raise ValueError(f'credits.inc:{n + 1}: the contributors must stand together, with nothing between them')
        entries.append((m.group(1), lines[n:end]))
        n = end
    if at is None:
        return text
    stop = at + sum(len(e) for _, e in entries)
    entries.sort(key=lambda e: -count.get(e[0].lower(), 0))
    return ''.join(lines[:at] + [line for _, e in entries for line in e] + lines[stop:])


CHANGELOG = ROOT / 'changelog'
# The credit at the end of a changelog entry: "(#12, by a)" or "(#12, #7, by a, b and c)".
_BY = re.compile(r'\((?:#\d+, )*by ([^()]+)\)\s*$')


def problems(runtime=ROOT / 'runtime', readme=README, inc=INC, changelog=CHANGELOG):
    """Every problem found, as lines; [] when all is well."""
    out = []
    p = people(inc)
    names = {n for n, _ in p['COLLABORATOR'] + p['CONTRIBUTOR']}
    listed = [n for n, _ in p['COLLABORATOR'] + p['CONTRIBUTOR']]
    for name in sorted({n for n in listed if listed.count(n) > 1}):
        out.append(f'runtime/credits.inc: {name} is listed twice; one line each')
    github = {shown: name for name, shown in p['SHOWN'].items()}   # to point a shown name at the GitHub one

    def unknown(name, otherwise):
        return f'use their GitHub name, {github[name]}' if name in github else otherwise
    for name, shown in p['SHOWN'].items():
        if not shown or '|' in shown or len(shown.encode('utf-8')) >= 40:
            out.append(f'runtime/credits.inc: "{shown}", the name {name} goes by: 1 to 39 bytes, no "|"')
    rows = {key: (f, values) for f, _, kind, key, _, _, values, _ in cfg_rows.rows(runtime) if kind == 'ROW'}
    credited, seen = set(), set()
    for f, n, kind, key, value, by, extra in cfg_rows.credits(runtime):
        where = f'{f}:{n}'
        if (key, value) in seen:
            out.append(f'{where}: {key}{"" if value is None else " " + value} is credited twice; one line each')
        seen.add((key, value))
        if key not in rows:
            out.append(f'{where}: a credit line for {key}, which has no CFG_ROW')
            continue
        values = rows[key][1].split('|') if rows[key][1] and '..' not in rows[key][1] else []
        if value is None:
            credited.add(key)
        elif value not in values:
            out.append(f'{where}: {key} has no value "{value}" (its values: {rows[key][1]})')
        if kind == 'CREDIT_PARTS':
            for part in extra.split('|'):
                if part not in values or part == value:
                    out.append(f'{where}: part "{part}" is not another value of {key}')
            continue
        parts = by.split('|')
        if len('|'.join(p['SHOWN'].get(n, n) for n in parts).encode('utf-8')) >= 128 > len(by.encode('utf-8')):
            out.append(f'{where}: the names these people go by are over 127 bytes together')
        if len(parts) > 16 or len(by.encode('utf-8')) >= 128 or any(not n or len(n) >= 40 for n in parts):
            out.append(f'{where}: at most 16 names, none empty, each under 40 characters, all under 128 bytes')
        for name in parts:
            if name not in names:
                out.append(f'{where}: "{name}" is not a collaborator or contributor in runtime/credits.inc: '
                           + unknown(name, 'add a CREDIT_CONTRIBUTOR line for them'))
    for key, (f, _) in sorted(rows.items()):
        if not f.startswith(cfg_rows.TEST_PREFIX) and key not in credited:
            out.append(f'{f}: {key} has no credit line: add CFG_CREDIT("{key}", NULL, "<GitHub name>", NULL) under its row')
    for entry in sorted(Path(changelog).glob('*.md')) if Path(changelog).is_dir() else []:
        if entry.name == 'README.md':
            continue
        for n, line in enumerate(entry.read_text(encoding='utf-8-sig').splitlines(), 1):
            m = _BY.search(line) if line.startswith('- ') else None
            for name in re.split(r',\s*(?:and\s+)?|\s+and\s+', m.group(1)) if m else []:
                if name not in names:
                    out.append(f'changelog/{entry.name}:{n}: "{name}" built this but is not a collaborator or contributor '
                               f'in runtime/credits.inc: {unknown(name, "add a CREDIT_CONTRIBUTOR line for them")}')
    try:
        text = Path(readme).read_text(encoding='utf-8')
        if readme_with(text, section(p)) != text:
            out.append('README.md: the People section differs from runtime/credits.inc: run python tools/credits.py --write')
    except ValueError as e:
        out.append(str(e))
    return out


def main():
    if sys.argv[1:] == ['--sort']:
        people()   # a malformed file or a README without its markers stops here, before anything is written
        readme_with(README.read_text(encoding='utf-8'), '')
        try:
            with urllib.request.urlopen(CONTRIBUTORS, timeout=30) as r:
                count = commits(json.load(r))
        except (OSError, ValueError) as e:
            sys.exit(f'credits: GitHub gave no list of contributors ({e}); nothing changed')
        INC.write_text(sorted_inc(INC.read_text(encoding='utf-8'), count), encoding='utf-8', newline='\n')
        for name, _ in people()['CONTRIBUTOR']:
            print(f'{count.get(name.lower(), 0):5} {name}')
    if sys.argv[1:] in (['--write'], ['--sort']):
        text = README.read_text(encoding='utf-8')
        README.write_text(readme_with(text, section()), encoding='utf-8', newline='\n')
        print('README.md: People section written')
        return 0
    if sys.argv[1:]:
        sys.exit(__doc__)
    found = problems()
    for line in found:
        print(line)
    print(f'credits: {len(found)} problem(s)' if found else 'credits: ok')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
