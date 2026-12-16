"""Stick drift: the deadzones, their shape, and the stick calibration on the Controls tab.

A worn stick that rests off center turns the camera or walks Cross on its own. The fake pad holds each stick where a
case puts it, so every case reproduces a stick that drifts by a known amount. The drift unit checks what a player
sees: the view moves while a stick drifts, and stops after a calibration or with a deadzone wide enough (two
pictures 2.5 s apart, compared). It also reads the sticks after the deadzone and shape as the game gets them
(`probe`), with the settings changed live. The edges unit checks where calibration says yes and no: the smallest
offset it keeps, a stick that moves while it measures, a pad unplugged in the middle, both sticks at once, and the
deadzone row's steps. Every case starts from the stick settings it names and the defaults for the rest; cases that
name the centers they end with have them checked, and the settings file the run writes must hold the last ones.
"""
import re

from run_suite import STEP, log_lines, picture_change, step_lines

KEYS = ('stick_deadzone_l', 'stick_deadzone_r', 'stick_deadzone_shape', 'stick_center_l', 'stick_center_r')
REST = 'pad 30 -12 -20 15'   # both sticks a hair off center, as a real pad rests
MOVES, STILL = 6.0, 5.0      # picture change: a turning camera gives more than MOVES, a still one less than STILL
                             # (measured: still views 0.9 to 3.2 from idle animation and grass sway, moving 9.4 to 12.7)


def pair(label):
    """Two pictures 2.5 s apart, with the menu closed: compared for movement."""
    return ['close', 'wait 40', f'shot {label}-a', 'wait 150', f'shot {label}-b']


def cal(end, left=None, right=None, clear=None):
    return dict(end=end, left=left, right=right, clear=clear)


# name: what, settings at the start (else the default), plan, checks
#   cal    each calibration in order: how it ended, the centers it logged (x,y or none), the Clear row after it
#   probe  {label: conditions} on the sticks as the game reads them (lx, ly, rx, ry after the deadzone; raw_*; pad)
#   still / moves  picture pairs that must show a still / a moving view
#   rows   the deadzone row's values, in that order
#   final  (left, right) centers when the step ends
CASES = {
    'drift-still': dict(what='both sticks at rest: the view stands still', plan=pair('rest'), still=['rest']),
    'drift-walk': dict(
        what='a left stick that drifts walks Cross; calibrating it stops him',
        plan=['pad 8000 0 -20 15', *pair('drift'), 'cal', *pair('calibrated')],
        cal=[cal('calibrated', '8000,0', 'none', 'shown')], moves=['drift'], still=['calibrated'],
        final=('8000,0', 'none')),
    'drift-camera': dict(
        what='a right stick that drifts turns the camera; calibrating it stops the turn',
        plan=['pad 30 -12 14000 0', *pair('drift'), 'cal', *pair('calibrated')],
        cal=[cal('calibrated', 'none', '14000,0', 'shown')], moves=['drift'], still=['calibrated'],
        final=('none', '14000,0')),
    'drift-deadzone': dict(
        what='a 30 % deadzone hides the drift; the default one does not',
        ini={'stick_deadzone_l': '30'},
        plan=['pad 8000 0 -20 15', *pair('dead30'), 'set stick_deadzone_l=-', *pair('default')],
        still=['dead30'], moves=['default']),
    'drift-round': dict(
        what='a round 30 % deadzone hides a diagonal drift',
        ini={'stick_deadzone_shape': 'round', 'stick_deadzone_l': '30'},
        plan=['pad 6000 6000 -20 15', *pair('round30')], still=['round30']),
    'live-deadzone': dict(
        what='the deadzone applies at once when it changes, and comes back off',
        plan=['pad 3000 0 -20 15', 'probe default', 'set stick_deadzone_l=10', 'probe dead10',
              'set stick_deadzone_l=-', 'probe back'],
        probe={'default': ['pad=1', 'lx>0', 'ly=0'], 'dead10': ['lx=0', 'ly=0'], 'back': ['lx>0']}),
    'live-shape': dict(
        what='an axis deadzone keeps a small y at 0; a round one passes it',
        plan=['pad 3000 1000 -20 15', 'probe axis', 'set stick_deadzone_shape=round', 'probe round'],
        probe={'axis': ['lx>0', 'ly=0'], 'round': ['lx>0', 'ly<0']}),
    'live-center': dict(
        what='a center set live cancels the offset; Clear brings it back',
        plan=['pad 3000 1000 -20 15', 'set stick_center_l=3000,1000', 'probe centered', 'clear', 'probe cleared'],
        probe={'centered': ['lx=0', 'ly=0'], 'cleared': ['lx>0']}, final=('none', 'none')),
    'live-range': dict(
        what='with a center set, the stick still reaches both ends',
        ini={'stick_center_l': '3000,0'},
        plan=['pad 32767 0 -20 15', 'probe right', 'pad -32768 0 -20 15', 'probe left', 'pad 3000 0 -20 15',
              'probe center'],
        probe={'right': ['lx>=32700'], 'left': ['lx<=-32700'], 'center': ['lx=0']}, final=('3000,0', 'none')),
    'live-sides': dict(
        what='the left deadzone leaves the right stick alone',
        plan=['pad 3000 0 3000 0', 'probe before', 'set stick_deadzone_l=40', 'probe after'],
        probe={'before': ['lx>0', 'rx>0'], 'after': ['lx=0', 'rx>0']}),
    'edge-2500': dict(
        what='an offset of 2500 is rest, not drift: nothing kept, no Clear row',
        plan=['pad 2500 0 -20 15', 'cal'], cal=[cal('calibrated', 'none', 'none', 'hidden')]),
    'edge-2501': dict(
        what='an offset of 2501 is drift: kept',
        plan=['pad 2501 0 -20 15', 'cal'], cal=[cal('calibrated', '2501,0', 'none', 'shown')],
        final=('2501,0', 'none')),
    'edge-spread4000': dict(
        what='a stick that wobbles by 4000 while measured still counts as resting',
        plan=[REST, 'wobble 0 2000', 'cal'], cal=[cal('calibrated', 'none', 'none', 'hidden')]),
    'edge-spread4002': dict(
        what='a wobble past 4000 means the stick moved: calibration gives up',
        plan=[REST, 'wobble 0 2001', 'cal'], cal=[cal('moved', clear='hidden')]),
    'edge-dead3': dict(
        what='with a 3 % deadzone, an offset inside it is not kept and clears the old one',
        ini={'stick_deadzone_l': '3'},
        plan=['pad 1000 0 -20 15', 'cal', 'pad 900 0 -20 15', 'cal'],
        cal=[cal('calibrated', '1000,0', 'none', 'shown'), cal('calibrated', 'none', None, 'hidden')]),
    'edge-both': dict(
        what='both sticks drifting: both centers kept',
        plan=['pad 4000 0 -3000 5000', 'cal'], cal=[cal('calibrated', '4000,0', '-3000,5000', 'shown')],
        final=('4000,0', '-3000,5000')),
    'edge-negative': dict(
        what='a drift to the left and up is kept with its signs',
        plan=['pad -4000 3000 -20 15', 'cal'], cal=[cal('calibrated', '-4000,3000', 'none', 'shown')]),
    'edge-extreme': dict(
        what='a large center still lets the stick reach both ends',
        plan=['pad 16000 0 -20 15', 'cal', 'probe rest', 'pad 32767 0 -20 15', 'probe right',
              'pad -32768 0 -20 15', 'probe left'],
        cal=[cal('calibrated', '16000,0', 'none', 'shown')],
        probe={'rest': ['lx=0'], 'right': ['lx>=32700'], 'left': ['lx<=-32700']}),
    'edge-cap': dict(
        what='a center past half the range is capped at it',
        plan=['pad 20000 -30000 -20 15', 'cal', 'pad 16384 -16384 -20 15', 'probe at-cap'],
        cal=[cal('calibrated', '16384,-16384', 'none', 'shown')], probe={'at-cap': ['lx=0', 'ly=0']},
        final=('16384,-16384', 'none')),
    'edge-unplug': dict(
        what='a pad unplugged while it is measured: calibration stops, the pad comes back',
        # calibration waits 0.4 s, then samples for 1 s (runtime/ui/menu.cpp CAL_WAIT_NS, CAL_RUN_NS): 30 frames
        # lands inside the sampling at 30, 40 or 60 frames a second
        plan=[REST, 'cal nowait', 'wait 30', 'unplug', 'calwait', 'plug', 'wait 150', 'probe back'],
        cal=[cal('no pad', clear='hidden')], probe={'back': ['pad=1']}),
    'edge-nopad': dict(
        what='calibrating with no pad: nothing happens, the pad comes back',
        plan=['unplug', 'wait 30', 'cal', 'plug', 'wait 150', 'probe back'],
        cal=[cal('no pad', clear='hidden')], probe={'back': ['pad=1']}),
    'menu-clear': dict(
        what='Clear stick calibration removes both centers',
        ini={'stick_center_l': '4000,0', 'stick_center_r': '-3000,5000'},
        plan=['shot before', 'clear', 'wait 5', 'shot after'], final=('none', 'none')),
    'menu-steps': dict(
        what="the deadzone row shows a value off its steps as it is, and the steps as they are",
        plan=['set stick_deadzone_l=8.0', 'wait 5', 'set stick_deadzone_l=7.63', 'wait 5', 'set stick_deadzone_l=0',
              'wait 5', 'set stick_deadzone_l=40', 'wait 5', 'set stick_deadzone_l=12.5', 'wait 5', 'shot off-list'],
        rows=['8 %', '7.63 %', '0 %', '40 %', '12.5']),
    'menu-clamp': dict(
        what='a deadzone above the top step works as the top step',
        ini={'stick_deadzone_l': '55'},
        plan=['pad 12000 0 -20 15', 'probe in', 'pad 14000 0 -20 15', 'probe out'],
        probe={'in': ['lx=0'], 'out': ['lx>0']}),
}

UNIT_CASES = {'drift': [n for n in CASES if n.startswith(('drift-', 'live-'))],
              'edges': [n for n in CASES if n.startswith(('edge-', 'menu-'))]}


def plan_of(names):
    lines = ['title Stick calibration test', 'nomenu', f'count 1 {len(names)}', 'show ' + ' '.join(KEYS[:3]),
             'world 8', 'scriptdone 1']
    for n in names:
        c = CASES[n]
        lines.append(f'step {n} {c["what"]}')
        lines += [f'set {k}={c.get("ini", {}).get(k, "-")}' for k in KEYS]
        lines.append(REST)
        lines += c['plan']
    return '\n'.join(lines + ['tab off', 'wait 10']) + '\n'


UNITS = [
    dict(name='drift', tier='smoke', start='fresh-prologue', plan=plan_of(UNIT_CASES['drift']),
         about='a drifting stick moves the view; calibration or a deadzone stops it; live setting changes',
         ini='tools/suites/ini/window-960x540.ini', env={'XCX_WEATHER': 'clear'},
         expect=[r'the plan ended and XCX_INI was written'], reject=[r'plan line not understood'],
         tags=r'(?i)stick|deadzone|calibrat|input'),
    dict(name='edges', tier='core', start='fresh-prologue', plan=plan_of(UNIT_CASES['edges']),
         about="calibration's limits: smallest offset, wobble, unplugged pad, both sticks, the row's steps",
         ini='tools/suites/ini/window-960x540.ini',
         expect=[r'the plan ended and XCX_INI was written'], reject=[r'plan line not understood'],
         tags=r'(?i)stick|deadzone|calibrat|input'),
]

CAL_VALUES = re.compile(r'menu: stick centers calibrated over (\d+) samples: left (.+?), right (.+)$')
PROBE = re.compile(r'menu: test probe (\S+): pad (\d) raw (-?\d+),(-?\d+),(-?\d+),(-?\d+) '
                   r'shaped (-?\d+),(-?\d+),(-?\d+),(-?\d+)')
DONE = re.compile(r'menu: test step \d+/\d+ (\S+): done: stick_center_l=(\S+) stick_center_r=(\S+)')
ROW = re.compile(r'menu: test hook: row XCX_STICK_DEADZONE_L shows (.+) \((a step|off the list)\)')
COND = re.compile(r'(\w+)(>=|<=|!=|=|>|<)(-?\d+)$')
OPS = {'>=': int.__ge__, '<=': int.__le__, '!=': int.__ne__, '=': int.__eq__, '>': int.__gt__, '<': int.__lt__}


CLEAR = re.compile(r'menu: test hook: Clear stick calibration (\w+)$')


def read_step(lines, clear_now=None):
    """One step's calibrations, probes, deadzone row values and closing centers, from its log lines. The Clear row is
    logged only when it changes, so `clear_now` is its state when the step starts."""
    out = dict(cals=[], probes={}, rows=[], done=None)
    cur = None
    for ln in lines:
        m = CLEAR.search(ln)
        if m:
            clear_now = m.group(1)
            if cur:
                cur['clear'] = clear_now
        if re.search(r'menu: test hook: frame \d+: Calibrate', ln):
            cur = dict(end=None, left=None, right=None, n=0, clear=clear_now)
            out['cals'].append(cur)
        elif cur and (m := CAL_VALUES.search(ln)):
            cur['n'] = int(m.group(1))
            cur['left'] = m.group(2).replace(' (inside the deadzone)', '')
            cur['right'] = m.group(3).replace(' (inside the deadzone)', '')
        elif cur and (m := re.search(r'menu: test hook: calibration ended: (.+)$', ln)):
            cur['end'] = m.group(1).strip()
        elif m := PROBE.search(ln):
            v = [int(x) for x in m.groups()[1:]]
            out['probes'][m.group(1)] = dict(zip(('pad', 'raw_lx', 'raw_ly', 'raw_rx', 'raw_ry', 'lx', 'ly', 'rx', 'ry'),
                                                 v))
        elif m := ROW.search(ln):
            out['rows'].append(m.group(1))
        elif m := DONE.search(ln):
            out['done'] = (m.group(2), m.group(3))
    return out


def check_case(name, c, s, run):
    f = []
    for i, want in enumerate(c.get('cal', []), 1):
        if i > len(s['cals']):
            f.append(f'calibration {i} never ran')
            continue
        got = s['cals'][i - 1]
        if got['end'] != want['end']:
            f.append(f'calibration {i} ended {got["end"]!r}, expected {want["end"]!r}')
        # one sample each time the menu is laid out, for 1 s: 60 at 60 fps, fewer while the game stutters (a stretch
        # of the world streaming in once took it to 14); a handful still means the sampling ran
        if want['end'] == 'calibrated' and got['n'] < 5:
            f.append(f'calibration {i}: only {got["n"]} samples')
        if want['end'] != 'calibrated' and got['left'] is not None:
            f.append(f'calibration {i}: {want["end"]}, but centers were logged')
        for side in ('left', 'right'):
            if want[side] is not None and got[side] != want[side]:
                f.append(f'calibration {i}: {side} {got[side]!r}, expected {want[side]!r}')
        if want['clear'] and got['clear'] != want['clear']:
            f.append(f'calibration {i}: the Clear row {got["clear"]}, expected {want["clear"]}')
    for label, conds in c.get('probe', {}).items():
        p = s['probes'].get(label)
        if not p:
            f.append(f'probe {label} missing')
            continue
        for cond in conds:
            k, op, n = COND.match(cond).groups()
            if not OPS[op](p[k], int(n)):
                f.append(f'probe {label}: {k} is {p[k]}, not {op}{n}')
    for label, moving in [(x, True) for x in c.get('moves', [])] + [(x, False) for x in c.get('still', [])]:
        # the game names a picture menu-shot-<n>-<step>-<label>.png: the step's name keeps two steps' pairs apart
        a = list(run.glob(f'menu-shot-*-{name}-{label}-a.png'))
        b = list(run.glob(f'menu-shot-*-{name}-{label}-b.png'))
        d = picture_change(a[0], b[0]) if len(a) == 1 and len(b) == 1 else None
        if d is None:
            f.append(f'the pictures {label}-a/-b are missing or unreadable')
        elif moving and d <= MOVES:
            f.append(f'{label}: the view changed by {d:.1f}; expected it to move (over {MOVES})')
        elif not moving and d >= STILL:
            f.append(f'{label}: the view changed by {d:.1f}; expected it still (under {STILL})')
    at = 0
    for want in c.get('rows', []):
        if want in s['rows'][at:]:
            at = s['rows'].index(want, at) + 1
        else:
            f.append(f'the deadzone row never showed {want!r} in order (it showed {" | ".join(s["rows"])})')
    if c.get('final'):
        if not s['done']:
            f.append('no done line for the step')
        elif s['done'] != c['final']:
            f.append(f'centers after the step {s["done"]}, expected {c["final"]}')
    return [f'{name}: {x}' for x in f]


def ini_value(path, key):
    v = None
    try:
        for ln in path.read_text(encoding='utf-8', errors='replace').splitlines():
            m = re.match(rf'\s*{key}\s*=\s*(.*?)\s*$', ln)
            if m:
                v = m.group(1)
    except OSError:
        pass
    return v


def judge(runs):
    fails = []
    for unit, run in runs.items():
        lines = log_lines(run)
        if not any('input: gamepad "XCX fake pad' in ln for ln in lines):
            fails.append(f'{unit}: the fake pad was not opened')
            continue
        steps = step_lines(lines)
        clear_at, clear = {}, None   # the Clear row's state as each step starts
        for ln in lines:
            m = STEP.search(ln)
            if m and not m.group(2).startswith('done: '):
                clear_at.setdefault(m.group(1), clear)
            if m := CLEAR.search(ln):
                clear = m.group(1)
        last = None
        for name in UNIT_CASES[unit]:
            if name not in steps:
                fails.append(f'{unit}: {name}: the step never started')
                continue
            s = read_step(steps[name], clear_at.get(name))
            fails += [f'{unit}: {x}' for x in check_case(name, CASES[name], s, run)]
            last = s['done'] or last
        if last:   # the settings file keeps what the last step ended with
            for key, want in zip(('stick_center_l', 'stick_center_r'), last):
                got = ini_value(run / 'xcx.ini', key) or 'none'
                if got != want:
                    fails.append(f'{unit}: xcx.ini holds {key}={got}, the last step ended with {want}')
    return fails
