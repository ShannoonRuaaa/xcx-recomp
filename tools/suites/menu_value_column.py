"""The F1 menu's value column: every row's value in one fixed column, at four window sizes.

Each stepper and toggle row draws its value in the same column, so the arrows line up on every row and never move
while the value changes (a mouse click lands where the arrow was). A value too wide for the column shrinks to 75 %
and only then is cut with "...", and the description pane shows it whole. XCX_MENU_GEOM=1 logs each row's arrows,
column, size and cut as drawn (runtime/ui/option_rows.cpp geom_note), so the checks are numbers, not pictures:
  tabs-en, tabs-ru  every settings tab: arrows and column at the same x on every row of a page, values within the
                    column and labels within their room, a cut value or label only at 75 % (Russian has longer words)
  click             pretend mouse clicks on the arrows of rows whose values differ in width: each click steps the
                    value and the arrows stay where they were
  long-values       a graphics card name grown from 8 to 74 characters (XCX_TEST_GPU_NAME): full size while it fits,
                    then smaller, then cut at 75 % and whole in the description pane; the arrows never move
The menu's font follows the window height, so each window size is a unit of its own.
"""
import re

from run_suite import log_lines, step_lines

TABS = ['display', 'graphics', 'game', 'sound', 'controls', 'advanced', 'cheats']
SIZES = {'column': ('2560x1440', 'smoke'), 'r1080': ('1920x1080', 'core'), 'r720': ('1280x720', 'core'),
         'deck': ('1280x800', 'core')}
LONG_BASE = 'NVIDIA GeForce RTX 4090 Laptop GPU with Max-Q Design and a Much Longer Board Name Here'
NAMES = list(dict.fromkeys(LONG_BASE[:n].rstrip() for n in range(8, 75, 3)))   # 8, 11, ... 74 characters
# the Object LOD mode row shows under a range other than 0 on game 2.0.0 (runtime/ui/menu.cpp row_object_lod)
CLICK_ROWS = [('XCX_RENDER_SCALE', 4), ('XCX_ANISO', 4), ('XCX_OBJECT_LOD_MODE', 1)]


def tabs_plan(lang):
    # the sound tab first: a page logs all its rows when it opens, and the step before may have left Display open
    p = [f'set XCX_MENU_LANG={lang}', 'tab sound', 'wait 10']
    for t in TABS:
        p += [f'tab {t}', 'wait 12', f'shot {t}-{lang}']
    return p


def click_plan():
    p = ['tab graphics', 'wait 12', 'set XCX_OBJECT_LOD_RANGE=300', 'wait 6']
    for key, steps in CLICK_ROWS:
        p += [f'focus {key}', 'wait 6'] + [f'click {key} left'] * (steps + 1)   # to the first value
        p += [f'probe mark {key} start'] + [f'click {key} right'] * steps + [f'click {key} left'] * steps
        p += [f'probe mark {key} end']
    return p


CASES = {
    'tabs-en': ('every tab in English: arrows and column line up, values fit, cuts only at 75 %', tabs_plan('en')),
    'click': ('mouse clicks on the arrows step the value; the arrows never move', click_plan()),
    'long-values': ('a graphics card name from 8 to 74 characters: full, shrunk, then cut at 75 %',
                    ['tab display', 'wait 12', 'focus XCX_GPU_INDEX', 'wait 6']
                    + [x for n in NAMES for x in (f'set XCX_TEST_GPU_NAME={n}', 'wait 6')] + ['shot long-values']),
    'tabs-ru': ('every tab in Russian (longer words): the same checks', tabs_plan('ru')),
}


def plan(size):
    lines = [f'title Menu value column test, {size}', 'nomenu', f'count 1 {len(CASES)}', 'world 8', 'scriptdone 1',
             'wait 60']
    for name, (what, body) in CASES.items():
        lines += [f'step {name} {what}'] + body
    return '\n'.join(lines + ['tab off', 'wait 10']) + '\n'


UNITS = [
    dict(name=name, tier=tier, start='fresh-prologue', plan=plan(res), ini=f'tools/suites/ini/menu-{res}.ini',
         about=f'the value column at {res}', env={'XCX_MENU_GEOM': '1'},
         expect=[r'the plan ended and XCX_INI was written', r'menu: row geom page'],
         reject=[r'plan line not understood'], tags=r'(?i)ui/menu|option_rows|fonts|menu_text|ui_text')
    for name, (res, tier) in SIZES.items()
]

GEOM = re.compile(r"menu: row geom (\S+): arrows (yes|no) (-?[\d.]+) (-?[\d.]+) column (-?[\d.]+) (-?[\d.]+) "
                  r"size (\d+) width ([\d.]+) cut (\d) sel (\d) desc (\d) sub (\d) "
                  r"label (\d+) ([\d.]+) (-?[\d.]+) (\d) (\d) value '(.*)'$")


def geom(ln):
    m = GEOM.search(ln)
    if not m:
        return None
    g = m.groups()
    return dict(key=g[0], arrows=g[1] == 'yes', l=float(g[2]), r=float(g[3]), vl=float(g[4]), vr=float(g[5]),
                size=int(g[6]), width=float(g[7]), cut=g[8] == '1', sel=g[9] == '1', desc=g[10] == '1',
                sub=g[11] == '1', label_size=int(g[12]), label_width=float(g[13]), label_room=float(g[14]),
                label_cut=g[15] == '1', value=g[17])


def same(a, b):
    return abs(a - b) <= 0.5


def check_tabs(lines):
    f, views, cur = [], [], None
    for ln in lines:
        m = re.search(r'menu: row geom page (\S+)', ln)
        if m:
            cur = (m.group(1), {})
            views.append(cur)
        elif cur is not None and (g := geom(ln)):
            cur[1][g['key']] = g
    seen = set()
    for page, rows_by_key in views:
        rows = list(rows_by_key.values())
        if not rows:
            continue
        seen.add(page)
        arrows = [r for r in rows if r['arrows']]
        for r in arrows:
            if not (same(r['l'], arrows[0]['l']) and same(r['r'], arrows[0]['r'])):
                f.append(f'{page}: {r["key"]} arrows at {r["l"]}..{r["r"]}, {arrows[0]["key"]} at '
                         f'{arrows[0]["l"]}..{arrows[0]["r"]}')
        for r in rows:
            if not (same(r['vl'], rows[0]['vl']) and same(r['vr'], rows[0]['vr'])):
                f.append(f'{page}: {r["key"]} column at {r["vl"]}..{r["vr"]}, {rows[0]["key"]} at '
                         f'{rows[0]["vl"]}..{rows[0]["vr"]}')
            if r['width'] > r['vr'] - r['vl'] + 0.5:
                f.append(f'{page}: {r["key"]} value {r["value"]!r} is {r["width"]} px in a {r["vr"] - r["vl"]:.1f} px '
                         'column')
            if r['cut'] and r['size'] != 75:
                f.append(f'{page}: {r["key"]} value {r["value"]!r} cut at {r["size"]} % (cut only at 75 %)')
            if r['label_cut'] and r['label_size'] != 75:
                f.append(f"{page}: {r['key']}'s label cut at {r['label_size']} % (cut only at 75 %)")
            if r['label_width'] > r['label_room'] + 0.5:
                f.append(f"{page}: {r['key']}'s label is {r['label_width']} px in {r['label_room']} px of room")
    f += [f'no rows logged for the {t} tab' for t in TABS if t not in seen]
    return list(dict.fromkeys(f))


def check_click(lines):
    f = []
    if not any('mark XCX_RENDER_SCALE start' in ln for ln in lines):
        return ['the plan never reached the clicks']
    for key, steps in CLICK_ROWS:
        inside, last, stepped, clicks, pending, first, moved = False, None, 0, 0, False, None, 0
        for ln in lines:
            if re.search(rf"menu: test click {key} (left|right): the row's arrows are not drawn", ln):
                f.append(f"{key}: the row's arrows are not drawn")
            elif f'mark {key} start' in ln:
                inside = True
            elif f'mark {key} end' in ln:
                if pending:
                    f.append(f'{key}: click {clicks} changed nothing')
                inside = False
            elif (g := geom(ln)) and g['key'] == key:
                if first is None:
                    first = g
                elif not (same(g['l'], first['l']) and same(g['r'], first['r'])):
                    moved += 1
                if inside and pending and g['value'] != last:
                    pending, stepped = False, stepped + 1
                last = g['value']
            elif inside and re.search(rf'menu: test click {key} (left|right): at', ln):
                if pending:
                    f.append(f'{key}: click {clicks} changed nothing')
                clicks, pending = clicks + 1, True
        if first is None:
            f.append(f'{key} never drawn')
            continue
        if clicks != 2 * steps:
            f.append(f'{key}: {clicks} clicks logged, expected {2 * steps}')
        if stepped != 2 * steps:
            f.append(f'{key}: {stepped} of {2 * steps} clicks stepped the value')
        if moved:
            f.append(f'{key}: the arrows moved {moved} times')
    return list(dict.fromkeys(f))


def check_long(lines):
    f, by_name, first = [], {}, None
    for ln in lines:
        g = geom(ln)
        if not g or g['key'] != 'XCX_GPU_INDEX':
            continue
        if first is None:
            first = g
        elif not (same(g['l'], first['l']) and same(g['r'], first['r'])):
            f.append(f"arrows moved at {g['value']!r}: {g['l']}..{g['r']} (were {first['l']}..{first['r']})")
        by_name[g['value']] = g   # the last line of each name: drawn, selected, settled
    prev, full, shrunk, cut = 101, 0, 0, 0
    for n in NAMES:
        g = by_name.get(n)
        if not g:
            f.append(f'no line for the name of {len(n)} characters')
            continue
        if g['size'] > prev:
            f.append(f'{n!r} drawn at {g["size"]} %, larger than the shorter name before it ({prev} %)')
        prev = g['size']
        if g['cut']:
            cut += 1
            if g['size'] != 75:
                f.append(f'{n!r} cut at {g["size"]} % (cut only at 75 %)')
            if not g['sel']:
                f.append(f'{n!r}: the row was not selected (focus failed)')
            elif not g['desc']:
                f.append(f'{n!r} cut but not whole in the description pane')
        elif g['size'] < 100:
            shrunk += 1
        else:
            full += 1
        if g['width'] > g['vr'] - g['vl'] + 0.5:
            f.append(f'{n!r} is {g["width"]} px in a {g["vr"] - g["vl"]:.1f} px column')
    if not full:
        f.append('no name drawn at full size')
    if not shrunk:
        f.append('no name shrank without a cut (a value that fits smaller must not be cut)')
    if not cut:
        f.append('no name was cut (the longest should not fit at 75 %)')
    return list(dict.fromkeys(f))


CHECKS = {'tabs-en': check_tabs, 'click': check_click, 'long-values': check_long, 'tabs-ru': check_tabs}


def judge(runs):
    fails = []
    for unit, run in runs.items():
        steps = step_lines(log_lines(run))
        for name, check in CHECKS.items():
            if name not in steps:
                fails.append(f'{unit}: {name}: the step never started')
                continue
            fails += [f'{unit}: {name}: {x}' for x in check(steps[name])[:5]]
    return fails
