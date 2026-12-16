"""The game starts, plays a new game to the first field, loads that save and answers the test hooks.

The first unit makes the start state the others use: a new game played from the title up to the prologue's
autosave, kept as build/save-backup/fresh-prologue. Nothing here needs a save of your own. The prologue's clock stands
still (00:00), so the time and weather pins wait for a later start state.
"""
from run_suite import picture_detail

UNITS = [
    dict(
        name='new-game',
        about='New Game to the first field; its autosave becomes fresh-prologue',
        tier='smoke',
        start='new-game',
        makes='fresh-prologue',
        # the input script (tools/input/new_game.txt) plays the title and character creation; the plan only waits, and
        # the run ends once the game has written the prologue's autosave (a save at story 1, before character
        # creation, comes first and does not count)
        # the wait outlasts any run: the stop line or run_game.py's timeout (1200 s) ends it
        plan='nomenu\nwait 200000\n',
        stop_at=r'state: story 2,.*\(save, ',
        env={'XCX_SWKBD_ANSWER': 'Cross',     # the name box, answered without a window
             'XCX_HANG_DUMP': '30',           # loads after character creation show no frame for several seconds
             'XCX_SAVE_META': '1', 'XCX_SAVE_META_DIR': '{run}/meta'},
        tags=r'new_game\.txt|swkbd|save_meta|state_log',
    ),
    dict(
        name='load',
        about='fresh-prologue loads, at the story point and with the party it was made with',
        tier='smoke',
        start='fresh-prologue',
        # the state line comes once the game's clock reads as one after the load, up to 15 s (runtime/state_log.c)
        plan='nomenu\nworld 16\npos loaded\n',
        expect=[r'state: story 2,.*Cross Lv 1', r'menu: test pos loaded'],
        tags=r'state_log|world_probe',
    ),
    dict(
        name='menu',
        about="the F1 menu's tabs open and are pictured",
        tier='core',
        start='fresh-prologue',
        plan='tools/input/plans/menu_tour.txt',
        expect=[r'menu: test step 7/7 mods'],
        reject=[r'plan line not understood'],
        tags=r'(?i)menu_|cfg_rows',
    ),
    dict(
        name='warp',
        about='a warp arrives and a picture without the interface shows the scene',
        tier='core',
        start='fresh-prologue',
        plan='nomenu\nworld 3\npos before\nwarp +6,0,0\npos after\nhideui on\nshot clean\nhideui off\n',
        expect=[r'menu: test warp .*arrived'],
        reject=[r'plan line not understood', r'NOT moved'],
        tags=r'dev_warp|world_probe|hide_ui|XCX_HIDE_UI',
    ),
]


def judge(runs):
    """The picture the warp unit takes shows a scene, not a black or flat frame."""
    fails = []
    for name, label in (('warp', 'clean'),):
        if name not in runs:
            continue
        shots = sorted(runs[name].glob(f'menu-shot-*-{label}.png'))
        if not shots:
            fails.append(f'{name}: no picture {label}')
        elif picture_detail(shots[-1]) < 64:
            fails.append(f'{name}: the picture {shots[-1].name} is black or flat')
    return fails
