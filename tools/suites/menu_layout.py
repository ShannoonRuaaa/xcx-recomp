"""The F1 menu's settings rows are on the tabs they belong to.

For each settings tab (Display, Graphics, Game, Sound, Controls, Advanced) the unit opens it, pictures it and puts
the cursor on each row it always draws. `focus` looks for a row
on the open tab first, then on the next tabs in turn, and logs when it found the row elsewhere or nowhere, so a row
that moved or disappeared fails here. The last case opens a tab that lacks a row and checks that focus still finds it
on its own tab (a plan written before a row moved keeps working). The Controls tab's rows are on two pages behind its
Controller and Keyboard and mouse panes: a step goes into each with the fake pad and back out with B, and one
presses each page's reset (twice, as it asks) after a remapped key and button. Without the pad a button cell is
grayed: pressing it opens nothing.
"""
import re

from run_suite import log_lines, step_lines

# Rows each tab always draws on master (runtime/ui/menu.cpp tab_display, tab_graphics, tab_game, tab_sound,
# tab_controls, tab_advanced and the row_* helpers they call). A row the game build can't use is drawn greyed, so it is
# here too; rows drawn only under another setting (the Object LOD mode, Bokeh's sub-rows, the Mirror snapshot under
# Replay on its own thread) are left out.
TABS = {
    'display': ['XCX_FULLSCREEN', 'XCX_WINDOW_SIZE', 'XCX_OUTPUT_RES', 'XCX_VK_PRESENT', 'XCX_FPS_LIMIT',
                'XCX_CUTSCENE_30', 'XCX_GPU_INDEX', 'XCX_PICTURE_FIT', 'XCX_BRIGHTNESS',
                'XCX_COLOR_CONTRAST', 'XCX_COLOR_SATURATION', 'XCX_HDR',
                'XCX_HDR_PEAK_NITS', 'XCX_HDR_GAME_NITS', 'XCX_HDR_UI_NITS', 'XCX_HDR_HUE', 'XCX_HDR_GAMMA',
                'XCX_PERF_OVERLAY', 'XCX_PERF_OVERLAY_SCALE'],
    'graphics': ['XCX_OPERATION_MODE', 'XCX_RENDER_SCALE', 'XCX_UPSCALER', 'XCX_SHARPNESS', 'XCX_ANISO',
                 'XCX_GRASS_DISTANCE', 'XCX_GRASS_FAR', 'XCX_GRASS_BEND', 'XCX_OBJECT_LOD_RANGE',
                 'XCX_CROWD_DISTANCE', 'XCX_AO', 'XCX_BLOOM',
                 'XCX_RAIN_DROPLETS', 'XCX_BOKEH', 'XCX_WATER_REFLECTIONS'],
    'game': ['XCX_MENU_STYLE', 'XCX_CHEATS', 'XCX_LANG', 'XCX_MENU_LANG', 'XCX_DAY_LENGTH', 'XCX_DAWN_DUSK', 'XCX_DARK_NIGHTS',
             'XCX_BATTLE_RESULTS', 'XCX_ONLINE_MODE', 'XCX_SIM_ACTIVITY'],
    'sound': ['XCX_VOLUME', 'XCX_VOICE_LANG', 'XCX_BATTLE_MUSIC', 'XCX_OVERDRIVE_MUSIC'],
    'controls': ['XCX_GLYPH_STYLE', 'XCX_GLYPH_APPEARANCE', 'XCX_PAD_LAYOUT', 'XCX_MOTION', 'XCX_RUMBLE_STRENGTH',
                 'XCX_RUMBLE_CURVE', 'XCX_RUMBLE_TRIGGERS', 'XCX_STICK_DEADZONE_L', 'XCX_STICK_DEADZONE_R',
                 'XCX_STICK_DEADZONE_SHAPE', 'XCX_MOUSE_SENS', 'XCX_WALK_KEY', 'XCX_WALK_SCALE', 'XCX_KEY_LAYOUT'],
    'advanced': ['XCX_ASYNC_PREEMPT', 'XCX_REPLAY_ASYNC', 'XCX_VK_RECORDER', 'XCX_FREE_CORES', 'XCX_TIMER_1MS',
                 'XCX_FAST_CORES', 'XCX_PIPE_WAIT', 'XCX_PIPE_SKIP', 'XCX_LIB_PREBUILD', 'XCX_LIB_PREBUILD_THREADS',
                 'XCX_PIPE_PREBUILD', 'XCX_PREWARM_XLATE', 'XCX_GPL', 'XCX_SHADER_PREPARE',
                 'XCX_SHADER_PREPARE_THREADS', 'XCX_MEMORY', 'XCX_TEX_ALIAS', 'XCX_FIX_C0',
                 'XCX_FIX_ZERO', 'XCX_BIND_SKIP', 'XCX_SHADER_MEMO', 'XCX_PIPE_MEMO', 'XCX_DYN_DELTA', 'XCX_TEX_MEMO',
                 'XCX_DESC_TEMPLATE', 'XCX_PUSH_SKIP', 'XCX_SPLIT_DRAWS', 'XCX_VK_VALIDATION', 'XCX_VK_DYN_VERTEX',
                 'XCX_VK_DYN_A2C', 'XCX_VK_DRAW_BARRIER', 'XCX_VK_SUBGROUP_PIN', 'XCX_TRACE', 'XCX_FLIGHT',
                 'XCX_FLIGHT_SPIKE_MS', 'XCX_FREEZE_REPORT', 'XCX_INPUT_RECORD'],
}


def plan():
    lines = ['title Menu layout test', 'nomenu', f'count 1 {len(TABS) + 4}', 'world 8', 'scriptdone 1', 'wait 120']
    for tab, keys in TABS.items():
        lines += [f'step {tab} the {tab} tab has its rows', f'tab {tab}', 'wait 20', f'shot {tab}']
        for k in keys:
            lines += [f'tab {tab}', 'wait 3', f'focus {k}', 'wait 3']
    lines += ['step panes the Controls panes open their pages and B goes back', 'tab controls', 'wait 20', 'shot panes',
              'padpress Keyboard and mouse', 'wait 20', 'shot keyboard', 'button B', 'wait 20', 'shot back',
              'padpress Controller', 'wait 20', 'shot controller', 'button B', 'wait 20']
    lines += ['step resets each reset puts back its own device', 'set XCX_BIND_Y=key:g, pad:north', 'wait 20',
              'focus ##binds_reset_pad', 'wait 20', 'button A', 'wait 20', 'shot reset-ask', 'probe pressed-once',
              'focus BIND_A#2', 'wait 20', 'focus ##binds_reset_pad', 'wait 20', 'button A', 'wait 20',
              'probe left-and-pressed', 'tab display', 'wait 5', 'focus ##binds_reset_pad', 'wait 20', 'button A',
              'wait 40', 'probe other-tab-and-pressed', 'button A', 'wait 20', 'shot reset-controller',
              'focus ##binds_reset_keys', 'wait 20', 'button A', 'wait 40', 'button A', 'wait 20', 'shot reset-keys']
    lines += ['step no-pad a button cell takes a press only with a controller', 'unplug', 'wait 90', 'focus BIND_X#2',
              'wait 20', 'shot no-pad', 'enter', 'wait 20', 'probe unplugged', 'plug', 'wait 150', 'focus BIND_X#2',
              'wait 20', 'enter', 'wait 20', 'shot waiting', 'wait 420']
    lines += ['step moved-row a row looked for on the wrong tab is found on its own', 'tab game', 'wait 20',
              'focus XCX_RAIN_DROPLETS', 'wait 10', 'shot moved-row', 'tab off', 'wait 10']
    return '\n'.join(lines) + '\n'


UNITS = [
    dict(name='layout', tier='smoke', start='fresh-prologue', plan=plan(),
         about='the rows each settings tab always draws are on it; focus finds a row from another tab',
         expect=[r'the plan ended and XCX_INI was written'], reject=[r'plan line not understood'],
         tags=r'(?i)ui/menu|option_rows|binds_page|input_map|cfg_rows|menu_text|ui_text'),
]


def judge(runs):
    run = runs.get('layout')
    if run is None:
        return []
    fails = []
    steps = step_lines(log_lines(run))
    for tab, keys in TABS.items():
        lines = steps.get(tab)
        if lines is None:
            fails.append(f'layout: {tab}: the step never started')
            continue
        for ln in lines:
            m = re.search(r'focus (XCX_\w+): (found on the \w+ tab|no tab has that row)', ln)
            if m:
                fails.append(f'layout: {tab}: {m.group(1)} {m.group(2)}, not on the {tab} tab')
        if not list(run.glob(f'menu-shot-*-{tab}.png')):
            fails.append(f'layout: {tab}: no picture of the tab')
    pages = re.findall(r'Controls page: (\w+)', '\n'.join(steps.get('panes', [])))
    if pages[-4:] != ['keyboard', 'panes', 'controller', 'panes']:
        fails.append(f'layout: panes: the pages opened were {pages}, not each device and back to the panes')
    lines = [ln.split('menu: bind_Y = ')[1].strip() for ln in steps.get('resets', []) if 'menu: bind_Y = ' in ln]
    if lines != ['key:g, pad:default', '(default)']:
        fails.append(f'layout: resets: bind_Y became {lines}, not the controller button back first and then the key')
    asks = [m.group(1) for ln in steps.get('resets', [])
            if (m := re.search(r'menu: (?:test probe )?(pressed-once|left-and-pressed|other-tab-and-pressed|reset the \w+)', ln))]
    if asks != ['pressed-once', 'left-and-pressed', 'other-tab-and-pressed', 'reset the controller', 'reset the keyboard']:
        fails.append(f'layout: resets: the order was {asks}: a reset takes two presses in a row')
    waits = [m.group(1) for ln in steps.get('no-pad', [])
             if (m := re.search(r'menu: (?:test probe )?(unplugged|bind_X: waiting for a button)', ln))]
    if waits != ['unplugged', 'bind_X: waiting for a button']:
        fails.append(f'layout: no-pad: {waits}: the cell must take a press only once the controller is back')
    moved = steps.get('moved-row', [])
    if not any('focus XCX_RAIN_DROPLETS: found on the graphics tab' in ln for ln in moved):
        fails.append('layout: moved-row: focus did not find XCX_RAIN_DROPLETS on the graphics tab from the game tab')
    return fails
