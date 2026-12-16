"""Mechanical checks of a change against its base, for the PR checks workflow and for running by hand.

  patches   recomp/patches*.txt, without game files: what recomp/patches.py refuses only once it has the game's
            modules (a site patched twice by one set, or two lines of one address that expect different original
            words) is an error; a site the change adds that another set also patches (when both are on, the first in
            file order wins) and a patch-page slot (a load through the @page register) that another set also reads are
            warnings, since each needs a reason.
  settings  Setting rows (CFG_ROW in runtime/cfg_rows/*.inc) the change adds or whose default it changes:
            xcx.ini.example has the key with the same default. Test hook rows (test_*.inc) and rows without an ini
            section (NULL) are left out: neither has a line in xcx.ini. tests/cfg_rows_test.py checks the rows'
            shape; this check adds the example file, which it doesn't read.
  scan      The lines the change adds, against patterns earlier reviews caught: committed merge conflict markers,
            narrow (ANSI) Windows path calls, CreateProcess without an application name, main(argc, argv) on Windows,
            open() without O_CLOEXEC, changing the environment while the game runs, unbounded string calls, and a
            pacman -Sy without -u in a workflow. Windows-only patterns skip the #else side of #ifdef _WIN32, and the
            POSIX ones the #ifdef side. deps/ and vendored code are left out, and tests/ for all but the markers.

An error (exit 1) is something that would stop the game's build or was never meant to be committed; everything else
is a warning to read, not a verdict. Only what the change adds is judged: problems already on the base never fail a
PR. Under GitHub Actions the findings are also annotations on the PR's diff and a table in the job summary. Standard
library only; needs git.

  python tools/pr_checks.py --base origin/master          # compares HEAD with its merge base on origin/master
  python tools/pr_checks.py --base HEAD^1 --only scan     # a pull_request merge commit against its first parent
"""

import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SKIP_DIRS = re.compile(r'^(deps|vendor|third_party|refs|toolchain|build|generated)/|/vendor/')
TEST_DIRS = re.compile(r'^tests/')
CODE = re.compile(r'\.(c|cc|cpp|h|hpp)$')


# ---------------------------------------------------------------- git

def git(*args, check=True):
    r = subprocess.run(['git', '-C', str(ROOT), *args], capture_output=True, text=True, encoding='utf-8',
                       errors='replace')
    if check and r.returncode:
        raise SystemExit(f'git {" ".join(args)} failed: {r.stderr.strip()}')
    return r.stdout if r.returncode == 0 else None


def show(rev, path):
    """A file's text at rev, or None when it doesn't exist there."""
    return git('show', f'{rev}:{path}', check=False)


def files_at(rev, pathspec):
    out = git('ls-tree', '-r', '--name-only', rev, '--', pathspec, check=False) or ''
    return [f for f in out.splitlines() if f]


def added_lines(base, head):
    """[(file, line number, text)] for every line the diff base..head adds."""
    # explicit prefixes: a user's diff.noprefix or diff.mnemonicPrefix would change the "+++ b/" headers
    out = git('-c', 'core.quotePath=false', 'diff', '-U0', '--no-color', '--no-ext-diff', '--no-renames',
              '--src-prefix=a/', '--dst-prefix=b/', base, head)
    lines, cur, n, header = [], None, 0, False
    for l in out.splitlines():
        if l.startswith('diff --git '):
            cur, header = None, True
            continue
        if header:   # up to a file's first hunk: "+++ b/<path>", or /dev/null for a deleted file
            if l.startswith('+++ '):
                cur = l[6:].rstrip('	') if l.startswith('+++ b/') else None   # a tab ends a path with spaces
            elif l.startswith('@@'):
                header = False
            if header:
                continue
        m = re.match(r'^@@ -\S+ \+(\d+)', l)
        if m:
            n = int(m.group(1))
            continue
        if l.startswith('+') and cur:
            lines.append((cur, n, l[1:]))
            n += 1
    return lines


# ---------------------------------------------------------------- findings

class Findings:
    def __init__(self):
        self.items = []   # (level, check, file, line, message)

    def add(self, level, check, message, file=None, line=None):
        self.items.append((level, check, file, line, message))

    def errors(self):
        return [i for i in self.items if i[0] == 'error']

    def report(self):
        gha = os.environ.get('GITHUB_ACTIONS') == 'true'
        for level, check, file, line, msg in self.items:
            where = f'{file}:{line}: ' if file and line else (f'{file}: ' if file else '')
            print(f'{level}: [{check}] {where}{msg}')
            if gha:
                props = ','.join(p for p in (f'file={file}' if file else '', f'line={line}' if line else '',
                                             f'title=pr_checks {check}') if p)
                text = msg.replace('%', '%25').replace('\r', '').replace('\n', '%0A')
                print(f'::{level} {props}::{text}')
        summary = os.environ.get('GITHUB_STEP_SUMMARY')
        if summary:
            with open(summary, 'a', encoding='utf-8') as f:
                f.write('### pr_checks\n\n')
                if not self.items:
                    f.write('No findings.\n')
                else:
                    f.write('| Level | Check | Where | Finding |\n|---|---|---|---|\n')
                    for level, check, file, line, msg in self.items:
                        where = f'`{file}:{line}`' if file and line else (f'`{file}`' if file else '')
                        f.write(f'| {level} | {check} | {where} | {msg.replace("|", "/")} |\n')


# ---------------------------------------------------------------- patches

SITE = re.compile(r'^\s*site\s+(\S+)\s+(\S+)\s+([0-9a-fA-F]+)\s+(.*)$')


def page_slots(words):
    """(offset, length) of each load or store in a site's words that reads through its @page:xN register."""
    slots, reg = [], -1
    for w in words:
        m = re.match(r'^@page:x(\d+)$', w)
        if m:
            reg = int(m.group(1))
            continue
        if reg < 0 or not re.match(r'^[0-9a-fA-F]{8}$', w):
            continue
        v = int(w, 16)
        if v & 0x3B000000 != 0x39000000:   # load/store register, unsigned immediate offset
            continue
        if (v >> 5) & 31 != reg:
            continue
        size, vec, opc = v >> 30, (v >> 26) & 1, (v >> 22) & 3
        scale = 4 if vec and size == 0 and opc >= 2 else size
        slots.append((((v >> 10) & 0xFFF) << scale, 1 << scale))
    return slots


def patch_info(rev):
    """sites: {(file, module, addr): [(set, original, line)]}; slots: [(set, offset, length, file, line, site)]."""
    sites, slots = {}, []
    for f in files_at(rev, 'recomp'):
        if not re.match(r'^recomp/patches[^/]*\.txt$', f):
            continue
        for n, line in enumerate((show(rev, f) or '').splitlines(), 1):
            m = SITE.match(line)
            if not m:
                continue
            pset, mod, addr = m.group(1), m.group(2), int(m.group(3), 16)
            words = m.group(4).split('#', 1)[0].split()
            if not words:
                continue
            try:
                orig = int(words[0], 16)
            except ValueError:
                continue   # not a site patches.py reads either: the generator reports it
            sites.setdefault((f, mod, addr), []).append((pset, orig, n))
            for off, ln in page_slots(words[1:]):
                slots.append((pset, off, ln, f, n, f'{mod}+0x{addr:x}'))
    return sites, slots


def site_findings(sites):
    """{(level, file, line, key, message)} for every line of a site that more than one line patches. key leaves out
    the line number, so a finding the base already has is recognized after lines moved."""
    out = set()
    for (f, mod, addr), users in sites.items():
        if len(users) < 2:
            continue
        at = f'{mod}+0x{addr:x}'
        first = users[0]
        for k, (pset, orig, n) in enumerate(users):
            if any(p == pset for p, _, _ in users[:k]):
                out.add(('error', f, n, (f, at, pset, 'twice'), f'site {at} is patched twice by set {pset}'))
            elif orig != first[1]:
                out.add(('error', f, n, (f, at, pset, 'orig'), f'site {at} ({pset}) expects original {orig:08x}, but '
                         f'line {first[2]} ({first[0]}) expects {first[1]:08x}'))
            else:
                others = sorted({p for p, _, _ in users if p != pset})
                out.add(('warning', f, n, (f, at, pset, 'shared'), f'site {at} ({pset}) is also patched by set(s) '
                         f'{", ".join(others)}: when both are on, the first in file order wins'))
    return out


def slot_findings(slots):
    out = set()
    for i, (s1, o1, l1, f1, n1, site1) in enumerate(slots):
        for s2, o2, l2, f2, n2, site2 in slots[i + 1:]:
            if s1 != s2 and o1 < o2 + l2 and o2 < o1 + l1:
                for sa, oa, fa, na, sitea, sb, siteb, fb in ((s1, o1, f1, n1, site1, s2, site2, f2),
                                                             (s2, o2, f2, n2, site2, s1, site1, f1)):
                    out.add(('warning', fa, na, (sa, oa, sb), f'page slot +0x{oa:x} ({sa}, site {sitea}) is also read '
                             f'by set {sb} at {siteb} ({fb}): do both want the one value the runtime keeps there?'))
    return out


def check_patches(base, head, fx):
    hs, hslots = patch_info(head)
    bs, bslots = patch_info(base)
    for new, old in ((site_findings(hs), site_findings(bs)), (slot_findings(hslots), slot_findings(bslots))):
        known = {k for _, _, _, k, _ in old}
        for level, f, n, key, msg in sorted(new):
            if key not in known:
                fx.add(level, 'patches', msg, f, n)


# ---------------------------------------------------------------- settings

ROW = re.compile(r'^\s*CFG_ROW\s*\(\s*"([A-Z][A-Z0-9_]*)"\s*,\s*"[^"]*"\s*,\s*(?:"([^"]*)"|NULL)')


def cfg_rows(rev):
    """{NAME: (default, file, line)} for every CFG_ROW of runtime/cfg_rows/*.inc at rev that has an ini section (ROW
    skips a NULL one), test hook rows left out."""
    rows = {}
    for f in sorted(files_at(rev, 'runtime/cfg_rows')):
        name = f.rsplit('/', 1)[-1]
        if not name.endswith('.inc') or name.startswith('test_'):
            continue
        for n, line in enumerate((show(rev, f) or '').splitlines(), 1):
            m = ROW.match(line)
            if m:
                rows.setdefault(m.group(1), (m.group(2) or '', f, n))
    return rows


def ini_defaults(rev):
    """{key: value} for every key line of xcx.ini.example, commented or not (the first one wins)."""
    out = {}
    for line in (show(rev, 'xcx.ini.example') or '').splitlines():
        m = re.match(r'^\s*#?\s*([a-z][a-z0-9_]*)\s*=\s*(.*?)\s*$', line)
        if m and m.group(1) not in out:
            out[m.group(1)] = m.group(2)
    return out


def check_settings(base, head, fx):
    rows = cfg_rows(head)
    brows = cfg_rows(base)
    ini = ini_defaults(head)
    for name, (default, f, line) in sorted(rows.items()):
        if name in brows and brows[name][0] == default:
            continue
        key = name.lower()
        if key not in ini:
            fx.add('warning', 'settings', f'{name} has no "{key} =" line in xcx.ini.example', f, line)
        elif default and ini[key] != default:
            fx.add('warning', 'settings', f'{name} defaults to "{default}" here but xcx.ini.example says '
                   f'"{key} = {ini[key]}"', f, line)


# ---------------------------------------------------------------- the added lines

RULES = [
    # (check, level, file pattern, line pattern, os ('win', 'posix' or ''), message)
    # only the two outer markers: a bare ======= is also a heading underline in Markdown
    ('scan', 'error', r'.', r'^(<{7}|>{7})( |$)', '',
     'a merge conflict marker was committed'),
    ('scan', 'warning', r'\.ya?ml$|\.sh$', r'pacman\s+(-\w+\s+)*-Sy(\s|$)', '',
     'pacman -Sy without -u is a partial upgrade: use -Syu'),
    ('scan', 'warning', CODE.pattern, r'\bCreateProcess[AW]?\s*\(\s*(NULL|nullptr|0)\s*,', 'win',
     'CreateProcess with no application name searches the current folder and PATH first: pass the full path'),
    ('scan', 'warning', r'^(?!tests/)' + CODE.pattern, r'^\s*(int|static int)\s+main\s*\(\s*int', 'win',
     'main(argc, argv) gets ANSI arguments on Windows: use wmain or GetCommandLineW for paths'),
    ('scan', 'warning', CODE.pattern,
     r'\b(archive_read_open_filename|CreateFileA|GetModuleFileNameA|LoadLibraryA|FindFirstFileA|GetFullPathNameA)\s*\(',
     'win', 'a narrow (ANSI) Windows path call fails on a folder name outside the system code page: use the wide one'),
    ('scan', 'warning', CODE.pattern, r'\bopen\s*\((?![^;]*O_CLOEXEC)[^;]*O_(RDONLY|WRONLY|RDWR)', 'posix',
     'open() without O_CLOEXEC: a process started later inherits the descriptor'),
    ('scan', 'warning', CODE.pattern,
     r'\b(setenv|putenv|_putenv|_wputenv|unsetenv|SetEnvironmentVariable[AW]?|plat_setenv)\s*\(', '',
     'changing the environment while other threads may call getenv races on glibc: build the child\'s '
     'environment instead'),
    ('scan', 'warning', CODE.pattern, r'\b(strcpy|strcat|sprintf|vsprintf|gets|wcscpy|wcscat)\s*\(', '',
     'unbounded string call: use the bounded form, or check the length right before'),
]


def line_os(text):
    """For each line of a C file (index 0 = line 1): 'win' inside #ifdef _WIN32, 'posix' in its #else or under
    #ifndef _WIN32, '' elsewhere."""
    tags, stack = [], []
    for t in text.splitlines():
        m = re.match(r'^\s*#\s*if(n?def)?\b(.*)$', t)
        if m:
            kind, cond, v = m.group(1), m.group(2), 'other'
            if re.search(r'\b_WIN32\b', cond) and not re.search(r'&&|\|\|', cond):
                v = 'posix' if kind == 'ndef' or re.search(r'!\s*defined', cond) else 'win'
            stack.append(v)
        elif re.match(r'^\s*#\s*(else|elif)\b', t) and stack:
            stack[-1] = {'win': 'posix', 'posix': 'win'}.get(stack[-1], 'other')
        elif re.match(r'^\s*#\s*endif\b', t) and stack:
            stack.pop()
        tags.append(next((x for x in reversed(stack) if x != 'other'), ''))
    return tags


def file_os(path):
    """The OS a whole file builds for by its name, or None when its #if blocks decide."""
    if re.search(r'(^|/)(win32|win|windows)[^/]*\.c$|_win\.(c|cpp)$', path):
        return 'win'
    if re.search(r'(^|/)(linux|posix|unix)[^/]*\.c$|_sdl\.(c|cpp)$', path):
        return 'posix'
    return None


def check_scan(base, head, fx):
    added = [a for a in added_lines(base, head) if not SKIP_DIRS.search(a[0])]
    os_cache = {}
    for check, level, fpat, lpat, want_os, msg in RULES:
        hits = [a for a in added if re.search(fpat, a[0]) and re.search(lpat, a[2])
                and (level == 'error' or not TEST_DIRS.search(a[0]))]
        for f, n, _ in hits:
            if want_os:
                os_ = file_os(f)
                if os_ is None:
                    if f not in os_cache:
                        os_cache[f] = line_os(show(head, f) or '')
                    tags = os_cache[f]
                    os_ = tags[n - 1] if n - 1 < len(tags) else ''
                if os_ and os_ != want_os:
                    continue
            fx.add(level, check, msg, f, n)


# ---------------------------------------------------------------- main

CHECKS = {'patches': check_patches, 'settings': check_settings, 'scan': check_scan}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--base', required=True, help='the revision the change is measured against (its merge base with '
                    'HEAD is used)')
    ap.add_argument('--head', default='HEAD')
    ap.add_argument('--only', action='append', choices=sorted(CHECKS), help='run only these checks')
    a = ap.parse_args(argv)
    head = git('rev-parse', '--verify', f'{a.head}^{{commit}}').strip()
    base = git('merge-base', a.base, head, check=False)
    if not base:
        raise SystemExit(f'no merge base between {a.base} and {a.head} (a shallow clone? fetch more history)')
    base = base.strip()
    fx = Findings()
    names = a.only or list(CHECKS)
    for name in names:
        CHECKS[name](base, head, fx)
    fx.report()
    n_err, n_warn = len(fx.errors()), len(fx.items) - len(fx.errors())
    print(f'pr_checks: {", ".join(names)} on {base[:8]}..{head[:8]}: {n_err} error(s), {n_warn} warning(s)')
    return 1 if n_err else 0


if __name__ == '__main__':
    sys.exit(main())
