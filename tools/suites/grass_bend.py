"""Grass bending (runtime/grass_bend.c): the game's three grass card shaders are found and replaced, and only when the
setting is on.

The shaders are recognized by a hash of their translated code, so a change to the shader translator can make the
setting do nothing, or lose grass when only some of the three still match, without any error. This suite is what notices: the on unit wants all three log lines, the off unit
none. Both run a few seconds over grass and take pictures.
"""
import re

from run_suite import log_lines, picture_detail

CARDS = ('depth', 'gbuf', 'card2')
PLAN = ('nomenu\nworld 3\nhideui on\nwait 60\nshot stand\npad 0 -32767 0 0\nwait 180\nshot run\npad 0 0 0 0\nwait 30\n'
        'shot stop\nhideui off\n')


def unit(name, about, value):
    return dict(name=name, about=about, tier='core', start='fresh-prologue', plan=PLAN, env={'XCX_GRASS_BEND': value},
                reject=[r'plan line not understood'], tags=r'grass_bend|gfx_shader\.c|xlate|Ryujinx\.Graphics\.Shader')


UNITS = [
    unit('on', 'with the setting on, the three grass card shaders are ours and the game draws', '1'),
    unit('off', "with it off, the game's shaders stay", '0'),
]


def judge(runs):
    fails = []
    for name, want in (('on', set(CARDS)), ('off', set())):
        if name not in runs:
            continue
        got = {m[1] for ln in log_lines(runs[name]) if (m := re.search(r'grass bend: the grass card (\w+) shader is ours', ln))}
        if got != want:
            fails.append(f'{name}: our grass card shaders: {sorted(got) or "none"}, expected {sorted(want) or "none"}')
        shots = sorted(runs[name].glob('menu-shot-*-stop.png'))
        if not shots:
            fails.append(f'{name}: no picture')
        elif picture_detail(shots[-1]) < 64:
            fails.append(f'{name}: the picture {shots[-1].name} is black or flat')
    return fails
