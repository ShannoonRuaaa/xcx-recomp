"""The installer window: python -m installer.gui

A front end over the CLI (docs/installer.md): it collects the game, the game language and the
install folder, runs `python -m installer ...` as a subprocess and shows its JSON events. Decisions live in guilogic.py;
this file only puts installer/widgets.py's controls on the pages. The window text is in installer/text/en.json under "ui.*" and "launcher.*" ids.

    --selftest [--shots DIR]   build every screen and close by itself (PNG per screen with --shots)
    --lang LANG                accepted for older shortcuts; the window is in English
    --dest DIR                 the install folder to show (default: the one Setup finds, installer/play.py)
    --play                     start the game when this release built it in that folder, without a window; else open
                               the window there and start the game once the setup has finished
    any other argument         goes to the game when Setup starts it (also after --): --fullscreen, --set KEY=VALUE

On start, a finished build of this release in --dest, the remembered install folder (installer/recent.py) or
beside Setup (installer/play.py find) opens the Play screen: Play starts
the game, hides the window and waits for the game; Update / Reinstall opens the form for that folder.

The tabs are the screens: Setup (form), Build (run, and finish once it ended), Mods (gui_mods.py) and Play.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog

try:
    from PIL import ImageGrab   # only the screenshots of --selftest --shots need it; the release has no PIL
except ImportError:
    ImageGrab = None

try:
    from . import ini
    from . import play as plays
    from . import theme
    from . import widgets as ui
    from .events import GAME_EXE
    from .gui_mods import ModsPage
    from . import layout as layouts
    from . import recent
    from . import state as statefile
    from .shaders import CHOICES as SHADER_CHOICES   # the shader box's entries, in order
    from .guilogic import (DONE, FAILED, PENDING, RUNNING, SKIPPED, STEP_ORDER, Catalog, Form, Model, Process,
                           amount, default_game_language, describe_event, has_shaders, parse_line, skip_text, time_left,
                           windows_ui_language)
except Exception:   # a file of the release is missing, cut short or another release's: pythonw shows no traceback
    from . import whole
    bad = whole.problems(Path(__file__).resolve().parent.parent)
    if not bad:
        raise
    from tkinter import messagebox
    tk.Tk().withdraw()
    messagebox.showerror('XCX Setup', whole.message(bad))
    sys.exit(1)

POLL_MS = 100
KILL_AFTER = 10   # seconds a canceled run gets to clean up before closing the window again ends it by force
TONE = {PENDING: theme.DISABLED, RUNNING: theme.TEXT, DONE: theme.GOOD, SKIPPED: theme.DIM, FAILED: theme.CAUTION}
WIDTH, LINES = 1720, 900          # the window's smallest size in units (installer/theme.py)
TABS = ('form', 'run', 'mods', 'play')
FILES = ('base', 'dest')


def prepare_tk(layout):
    """What has to happen before the first window: real pixels, and the F1 menu's font."""
    theme.dpi_aware()
    theme.load_font(layout.runtime / 'ui' / 'fonts' / 'Roboto-Medium.ttf')


def fix_tcl_paths():
    """The embeddable Python keeps Tcl/Tk next to python.exe (python/tcl); point Tcl at it when it is not found."""
    tcl = Path(sys.executable).resolve().parent / 'tcl'
    if tcl.is_dir() and 'TCL_LIBRARY' not in os.environ:
        for lib, var in (('tcl9.0', 'TCL_LIBRARY'), ('tk9.0', 'TK_LIBRARY')):
            if (tcl / lib).is_dir():
                os.environ[var] = str(tcl / lib)


def free_space(folder):
    """Free bytes on the disk folder is or will be on, or None."""
    if not folder or not os.path.isabs(folder):
        return None
    for p in (Path(folder), *Path(folder).parents):
        try:
            return shutil.disk_usage(p).free
        except (OSError, ValueError):
            continue
    return None


class App:
    def __init__(self, root, ui_lang, layout, run_args=None, remember=True, game_args=(), dest=None, auto_play=False):
        self.root, self.layout = root, layout
        self.remember = remember         # read and write the per-user file of the last install (installer/recent.py)
        self.cat = Catalog(ui_lang)
        self.model = Model()
        self.process = None
        self.closing = None              # when the player closed the window during a run, which is canceled first
        self.run_args = run_args or {}   # extra options: temp and verify for tests, mods_index (--mods-index)
        self.bound = []                  # (widget, option, id, params) of each fixed text (bind_text, rename)
        self.vars = {n: tk.StringVar() for n in FILES}
        self.lang_code = default_game_language(ui_lang)
        self.screen = None
        self.fitted = None               # the (width, height) fit last gave the window
        self.game_args = list(game_args)  # passed to the game by Play
        self.auto_play = auto_play       # --play on a folder that needed the setup first: play once it finished
        self.game = None                 # the game Play started; the hidden window waits for it
        self.exit_code = 0

        root.title(self.cat('ui.title'))
        icon = layout.runtime / 'xcx.ico'
        png = layout.runtime / 'xcx.png'   # Tk loads no .ico off Windows; the Linux release converts it
        if os.name == 'nt' and icon.is_file():
            root.iconbitmap(default=str(icon))
        elif png.is_file():
            self.icon = tk.PhotoImage(file=str(png))
            root.iconphoto(True, self.icon)
        root.protocol('WM_DELETE_WINDOW', self.on_close)
        self.look = theme.Look(root, LINES)
        root.configure(background=theme.BODY)
        theme.dark_title_bar(root)
        self.desk = ui.Desk(root, self.look, self.marked)
        self.mods = None                 # the Mods page, made when it is first opened for a folder
        self.dots = 0
        p = self.look.px

        # behind every page, so the glass style's backdrop also shows between them
        ui.Box(root, self.desk).place(relwidth=1, relheight=1)
        self.title = ui.Title(root, self.desk)
        self.title.pack(fill='x')
        self.bind_text(self.title, 'text', 'ui.title')
        self.bind_text(self.title, 'version', 'ui.version', version=layout.release)

        band = ui.Box(root, self.desk, theme.BAND)
        band.pack(fill='x', padx=p(28), pady=(p(20), 0))
        self.tabs = {}
        for i, (name, id) in enumerate(zip(TABS, ('ui.tab_setup', 'ui.tab_build', 'ui.mods', 'ui.tab_play'))):
            t = self.tabs[name] = ui.Tab(band, self.desk, lambda n=name: self.open_tab(n),
                                         self.need_install if name == 'mods' else None)
            self.bind_text(t, 'text', id)
            t.grid(row=0, column=i, sticky='ew')
            band.columnconfigure(i, weight=1, uniform='tab')
        self.foot = ui.Box(root, self.desk)
        self.foot.pack(side='bottom', fill='x', padx=p(28), pady=(0, p(16)))
        ui.Line(self.foot, self.desk).pack(fill='x', pady=(0, p(12)))
        for keys, id in ((('up', 'down'), 'ui.key_move'), (('left', 'right'), 'ui.key_change'),
                         (('Enter',), 'ui.key_select')):
            h = ui.Hint(self.foot, self.desk, keys)
            self.bind_text(h, 'text', id)
            h.pack(side='left', padx=(0, p(24)))
        self.bars = {}                   # the footer's buttons, by screen
        self.body = ui.Box(root, self.desk)
        self.body.pack(fill='both', expand=True, padx=p(28), pady=(p(10), p(12)))
        self.frames = {'form': self.build_form(), 'run': self.build_run(), 'play': self.build_play()}
        self.frames['finish'] = self.frames['run']
        self.bars['finish'] = self.build_finish_bar()
        self.show_words()
        self.vars['dest'].trace_add('write', lambda *_: self.fill_from_folder())
        self.vars['dest'].trace_add('write', lambda *_: self.refresh_form())
        for name in ('base',):
            self.vars[name].trace_add('write', lambda *_: self.refresh_form())
        # The remembered install (installer/recent.py) fills the form, and a finished build of this release in it, in
        # --dest or beside Setup (installer/play.py find) opens the Play screen instead
        last = recent.load_bounded() if remember else {}
        self.set_style(recent.read().get('style') if remember else None)
        for name in recent.SOURCES:
            if name in last:
                self.vars[name].set(last[name])
        ready, known = plays.find(layout, dest, last.get('dest'))
        chosen = dest or ready or known or last.get('dest')
        if chosen:   # dest goes last: its traces fill the empty fields from the folder's record and refresh the form
            self.vars['dest'].set(os.path.normpath(str(chosen)))
        if ready is not None and not auto_play:
            self.refresh_play()
            self.show('play')
        else:
            self.show('form')

    # ---- text -----------------------------------------------------------------------------------------------------

    def bind_text(self, widget, option, id, **params):
        self.bound.append((widget, option, id, params))
        widget.set(**{option: self.cat(id, **params)})

    def button(self, parent, id, command, **kw):
        w = ui.Button(parent, self.desk, '', command, **kw)
        self.bind_text(w, 'text', id)
        return w

    def group(self, parent, id):
        w = ui.Group(parent, self.desk)
        self.bind_text(w, 'text', id)
        w.pack(fill='x')
        return w

    def row(self, parent, id, sub=None, buttons=()):
        """A row with a second line and buttons, for things to open."""
        w = ui.Row(parent, self.desk, tall=True)
        self.bind_text(w, 'name', id)
        if sub:
            self.bind_text(w, 'sub', sub)
        for text, command in buttons:
            self.bind_text(w.button('', command), 'text', text)
        w.pack(fill='x', pady=(0, self.look.px(5)))
        return w

    def set_style(self, style):
        """One of theme.STYLES, else the first one. The player's pick is saved (pick_style), not what was only read."""
        self.look.style = style if style in theme.STYLES else theme.STYLES[0]
        self.desk.still()
        self.desk.restyle(self.look.style)
        self.style_row.set(key=self.look.style)
        self.show_words()
        self.fit()

    def pick_style(self, style):
        self.set_style(style)
        if self.remember:
            recent.save_style(self.look.style)

    def show_words(self):
        """Keep room at the right of the title for the version label."""
        right = self.look.px(48) + self.look.fonts['small'].measure(self.title.version)
        self.title.set(side=right)

    def fill_choices(self):
        on_off = ((True, self.cat('ui.on')), (False, self.cat('ui.off')))
        self.lang_row.set(values=tuple((c, self.cat('lang.' + c)) for c in ini.PLAYABLE))
        self.shader_row.set(values=tuple((v, self.cat(f'ui.prepare_shaders_{v}')) for v in SHADER_CHOICES))
        for r in (self.again_row, self.dlss_row, self.fsr4_row):
            r.set(values=on_off)
        self.style_row.set(values=tuple((v, self.cat('ui.style_' + v)) for v in theme.STYLES))

    def fill_shaders(self):
        """Rebuild is always there, so a player knows it exists, but grey (and off) until the install folder has
        shaders, and while they are not prepared at all."""
        if self.shader_row.key != 'off' and has_shaders(self.vars['dest'].get()):
            self.again_row.set(enabled=True)
        else:
            self.again_row.set(key=False, enabled=False)

    def selected_lang(self):
        return self.lang_row.key

    # ---- screens --------------------------------------------------------------------------------------------------

    def show(self, name):
        self.desk.still()
        for f in set(self.frames.values()):
            f.pack_forget()
        for b in self.bars.values():
            b.pack_forget()
        self.frames[name].pack(fill='both', expand=True)
        self.bars[name].pack(side='right')
        self.screen = name
        self.refresh_tabs()
        self.fit()
        for part in self.frames[name].winfo_children():   # Tk can leave the columns of a page shown again unmapped
            if part.winfo_manager() == 'grid':
                part.grid()
        self.desk.refresh()
        start = self.first_control(name)
        if start is not None:
            self.desk.move_to(start)

    def first_control(self, name):
        """Where the cursor starts: what the player most likely does next."""
        if name == 'form':
            missing = self.problem_rows()
            return missing[0].entry if missing else self.start_button
        if name == 'finish':
            return self.finish_play if self.finish_play.winfo_ismapped() else self.back_button
        if name == 'mods':
            return self.mods.first()
        return self.cancel_button if name == 'run' else self.play_button

    def refresh_tabs(self):
        """Which tabs can be opened: only Build while the setup runs; Build once something ran; Mods and Play with a
        game in the install folder."""
        busy = self.process is not None
        dest = self.vars['dest'].get().strip()
        can = {'form': not busy, 'run': busy or self.model.result is not None,
               'mods': not busy and bool(dest) and (Path(dest) / GAME_EXE).is_file(),
               'play': not busy and bool(dest) and plays.playable(dest, self.layout.release)}
        shown = 'run' if self.screen == 'finish' else self.screen
        for name, tab in self.tabs.items():
            tab.set(on=name == shown, enabled=can[name] or name == shown)

    def open_tab(self, name):
        if name == 'mods':
            self.open_mods()
        elif name == 'run':
            self.show('run' if self.process else 'finish')
        else:
            if name == 'play':
                self.refresh_play()
            self.show(name)

    def marked(self, widget):
        """The control with the cursor changed: its help goes into the help pane."""
        row = getattr(widget, 'row', None) or (widget.master if widget.in_row else widget)
        id = getattr(row, 'help', None)
        if id and self.screen == 'form':
            self.form_error.set(text='')
            self.help_text.set(text=self.cat(id))
            self.help_id = id
        if hasattr(row, 'on_pick'):
            row.on_pick()

    def fit(self):
        """Size the window to its largest screen (an unpacked page still reports the size its content asks for), so a
        screen switch neither cuts text nor moves the buttons. The window only grows, and a size the user
        dragged it to stays. Every text change that can add lines calls it again."""
        self.root.update_idletasks()
        chrome = self.root.winfo_reqheight() - self.body.winfo_reqheight()
        need = max(f.winfo_reqheight() for f in self.frames.values())
        w = min(self.look.px(WIDTH), self.root.winfo_screenwidth())
        h = min(max(self.look.px(LINES), chrome + need), self.root.winfo_screenheight() - 60)
        if (w, h) == self.fitted:   # refresh_run calls it on every poll: leave the window alone while nothing grew
            return
        self.fitted = (w, h)
        self.root.minsize(w, h)
        self.root.geometry(f'{max(w, self.root.winfo_width())}x{max(h, self.root.winfo_height())}')

    def columns(self, page, left=115, right=100, row=0):
        """Two panels side by side that share the page's width. They are the page's own children: show() maps those."""
        p = self.look.px
        a, b = ui.Panel(page, self.desk), ui.Panel(page, self.desk)
        a.grid(row=row, column=0, sticky='nsew', padx=(0, p(11)))
        b.grid(row=row, column=1, sticky='nsew', padx=(p(11), 0))
        page.rowconfigure(row, weight=1)
        page.columnconfigure(0, weight=left, uniform='c')
        page.columnconfigure(1, weight=right, uniform='c')
        return a.inner, b.inner

    def build_form(self):
        f = ui.Box(self.body, self.desk)
        p, gap = self.look.px, (0, self.look.px(5))
        left, right = self.columns(f)
        bar = self.bars['form'] = ui.Box(self.foot, self.desk)
        self.start_button = self.button(bar, 'ui.start', self.start)
        self.start_button.pack(side='right')

        self.group(left, 'ui.files')
        self.form_rows = {}
        for name in FILES:
            r = self.form_rows[name] = ui.FileRow(left, self.desk, self.vars[name], f'ui.{name}_help')
            self.bind_text(r, 'name', 'ui.' + name)
            self.bind_text(r, 'hint', 'ui.hint_' + name)
            pick = self.pick_dest if name == 'dest' else lambda n=name: self.pick_file(n)
            self.bind_text(r.button('', pick), 'text', 'ui.browse')
            if name == 'base':   # an extracted game folder instead of a .nup (issue #175)
                self.bind_text(r.button('', self.pick_game_folder), 'text', 'ui.browse_folder')
            r.pack(fill='x', pady=gap)

        self.group(right, 'ui.options')
        self.lang_touched = False
        rows = {}
        # Windows: AMD's DLLs hold FSR 3.1 too, for most cards. Linux: the row is FSR 4 alone, for AMD's
        ffx = 'ui.ffx' if layouts.ffx_windows() else 'ui.fsr4'
        for name, id, help_id, key, command in (
                ('lang', 'ui.game_language', 'ui.lang_help', self.lang_code,
                 lambda _k: setattr(self, 'lang_touched', True)),
                ('shader', 'ui.prepare_shaders', 'ui.shaders_help', 'now', lambda _k: self.fill_shaders()),
                ('again', 'ui.prepare_again', 'ui.again_help', False, None),
                ('dlss', 'ui.dlss', 'ui.dlss_help', True, None),
                ('fsr4', ffx, ffx + '_help', True, None),
                ('style', 'ui.style', 'ui.style_help', self.look.style, self.pick_style)):
            r = rows[name] = ui.ChoiceRow(right, self.desk, command, help_id)
            r.key = key
            self.bind_text(r, 'name', id)
            r.pack(fill='x', pady=gap)
        self.lang_row, self.shader_row, self.again_row = rows['lang'], rows['shader'], rows['again']
        self.dlss_row, self.fsr4_row, self.style_row = rows['dlss'], rows['fsr4'], rows['style']
        self.fill_choices()
        self.fill_shaders()
        # what Setup noticed about the folder or the game; else what it does
        self.about_group = ui.Group(right, self.desk)
        self.about_text = ui.Words(right, self.desk, font='button')
        self.about_text.pack(fill='x', pady=(p(12), 0))

        help_pane = ui.Panel(f, self.desk)
        help_pane.grid(row=1, column=0, columnspan=2, sticky='nsew', pady=(p(18), 0))
        f.rowconfigure(0, weight=0)
        f.rowconfigure(1, weight=1)
        self.form_error = ui.Words(help_pane.inner, self.desk, tone=theme.CAUTION)
        self.form_error.pack(fill='x', pady=(p(8), 0))
        self.help_id = 'ui.base_help'
        self.help_text = ui.Words(help_pane.inner, self.desk, self.cat(self.help_id))
        self.help_text.pack(fill='x')
        notice = ui.Words(help_pane.inner, self.desk, tone=theme.DIM, font='small')
        self.bind_text(notice, 'text', 'ui.notice')
        notice.pack(fill='x', pady=(p(8), 0))
        return f

    def build_run(self):
        """The Build page: the steps and the progress beside the log; once the run ended, its result over the log."""
        f = ui.Box(self.body, self.desk)
        p = self.look.px
        left, right = self.columns(f)
        bar = self.bars['run'] = ui.Box(self.foot, self.desk)
        self.cancel_button = self.button(bar, 'ui.cancel', self.ask_cancel)
        self.cancel_button.pack(side='right')

        self.run_header = ui.Group(left, self.desk)
        self.run_header.pack(fill='x')
        self.step_rows = {}
        self.steps_box = ui.Box(left, self.desk)
        self.steps_box.pack(fill='x')
        self.bar = ui.Progress(left, self.desk)
        self.bar.pack(fill='x', pady=(p(4), p(10)))
        self.space_label = ui.Words(left, self.desk, tone=theme.DIM, font='small')
        self.space_label.pack(fill='x')
        self.warn_label = ui.Words(left, self.desk, tone=theme.CAUTION, font='small')
        self.warn_label.pack(fill='x')

        self.finish_title = ui.Group(right, self.desk)
        self.finish_text = ui.Words(right, self.desk, font='button')
        self.finish_text.pack(fill='x', pady=(p(12), p(6)))
        self.log_group = self.group(right, 'ui.log')
        frame = ui.Box(right, self.desk, theme.LOG)
        frame.pack(fill='both', expand=True)
        self.log = ui.Log(frame, self.desk, height=8, width=20, wrap='word', state='disabled', font=self.look.fonts['log'],
                          relief='flat', borderwidth=0, highlightthickness=0, padx=p(16), pady=p(12), spacing3=p(4), takefocus=0)
        self.log.bind('<Button-1>', lambda _e: self.log.focus_set())   # so Ctrl+C copies what is selected
        for key, by in (('<Prior>', -1), ('<Next>', 1)):
            self.root.bind(key, lambda _e, n=by: self.scroll_log(n))
        scroll = ui.Bar(frame, self.desk, self.log)
        scroll.under = theme.LOG
        self.log.configure(yscrollcommand=scroll.put)
        scroll.pack(side='right', fill='y')
        self.log.pack(side='left', fill='both', expand=True)
        self.finish_notice = ui.Words(right, self.desk, tone=theme.DIM, font='small')
        self.bind_text(self.finish_notice, 'text', 'ui.notice')
        return f

    def build_finish_bar(self):
        bar, gap = ui.Box(self.foot, self.desk), (self.look.px(12), 0)
        self.back_button = self.button(bar, 'ui.back', lambda: self.show('form'))
        self.back_button.pack(side='left')
        self.open_button = self.button(bar, 'ui.open_folder', self.open_folder)
        self.open_button.pack(side='left', padx=gap)
        self.finish_close = self.button(bar, 'ui.close', self.on_close)
        self.finish_close.pack(side='left', padx=gap)
        self.finish_play = self.button(bar, 'ui.play', self.play)
        self.finish_play.pack(side='left', padx=gap)
        return bar

    def build_play(self):
        """The first screen when the folder holds a finished build of this release (installer/play.py)."""
        f = ui.Box(self.body, self.desk)
        p = self.look.px
        left, right = self.columns(f)
        bar = self.bars['play'] = ui.Box(self.foot, self.desk)
        self.button(bar, 'ui.close', self.on_close).pack(side='left')
        self.play_button = self.button(bar, 'ui.play', self.play)
        self.play_button.pack(side='left', padx=(p(12), 0))
        self.group(left, 'ui.play_title')
        self.play_row = self.row(left, 'ui.dest', buttons=[('ui.open_folder', self.open_folder)])
        self.play_row.set(tone=theme.GOOD, sub_end=True)
        self.bind_text(self.play_row, 'state', 'ui.ready')
        self.row(left, 'ui.reinstall', 'ui.reinstall_sub', [('ui.open', lambda: self.show('form'))])
        self.row(left, 'ui.mods', 'ui.mods_sub', [('ui.open', self.open_mods)])
        if sys.platform == 'linux':
            self.group(left, 'ui.shortcuts')
            self.shortcut_buttons(left).pack(anchor='w')
        self.play_text = ui.Words(right, self.desk)
        self.play_text.pack(fill='x', pady=(p(14), 0))
        self.play_error = ui.Words(right, self.desk, tone=theme.CAUTION)
        self.play_error.pack(fill='x', pady=(p(12), 0))
        hint = ui.Words(right, self.desk, tone=theme.DIM, font='button')
        self.bind_text(hint, 'text', 'ui.play_hint')
        hint.pack(fill='x', pady=(p(12), 0))
        return f

    # ---- form -----------------------------------------------------------------------------------------------------

    def form(self):
        return Form(base=self.vars['base'].get(), lang=self.selected_lang(), dest=self.vars['dest'].get(),
                    dlss=self.dlss_row.key, fsr4=self.fsr4_row.key, prepare_shaders=self.shader_row.key,
                    prepare_again=self.again_row.key)

    def refresh_form(self):
        form = self.form()
        state, game, nup = form.installed_state(), form.extracted_game(), form.nup_game()
        if state is not None and state.get('lang') in ini.PLAYABLE and not self.lang_touched:
            self.lang_row.set(key=state['lang'])
        notes = [(id, text) for id, text, on in (('ui.earlier', 'ui.update_mode', state is not None),
                                                 ('ui.extracted', 'ui.extracted_game', game),
                                                 ('ui.nup', 'ui.nup_game', nup)) if on]
        self.about_text.set(text='\n'.join(self.cat(text) for _, text in notes) or self.cat('ui.intro'),
                            tone=theme.TEXT if notes else theme.DIM)
        if notes:
            self.about_group.set(text=self.cat(notes[0][0]))
            self.about_group.pack(fill='x', before=self.about_text)
            self.about_text.pack_configure(pady=0)
        else:
            self.about_group.pack_forget()
            self.about_text.pack_configure(pady=(self.look.px(12), 0))
        problems = form.problems()
        for name in FILES:
            word, tone = self.file_state(name, getattr(form, name).strip(), problems)
            self.form_rows[name].set(state=word, tone=tone)
        self.form_error.set(text='')   # it was about the form as it was
        self.help_text.set(text=self.cat(self.help_id))
        self.fill_shaders()   # Rebuild follows the install folder
        self.refresh_tabs()
        self.fit()

    def file_state(self, name, value, problems):
        """The word at the end of a file's row, and its colour."""
        if any(id in problems for id in self.row_problems(name)):
            return self.cat('ui.file_missing'), theme.CAUTION
        if name == 'dest':
            free = free_space(value)
            return (self.cat('ui.free', n=round(free / 1e9)) if free is not None else ''), theme.DIM
        return (self.cat('ui.file_found') if value else ''), theme.GOOD

    @staticmethod
    def row_problems(name):
        """The problem ids (Form.problems) that are about a file's row."""
        return [f'ui.need_{name}', f'ui.missing_{name}',
                *(('ui.base_not_extracted', 'ui.base_not_supported') if name == 'base' else ())]

    def problem_rows(self):
        problems = self.form().problems()
        return [self.form_rows[n] for n in FILES if any(id in problems for id in self.row_problems(n))]

    def fill_from_folder(self):
        """An install folder typed or picked fills the empty game field with the path it recorded (xcx-install.json
        "paths") while that still names a game; a field the player filled stays as it is."""
        dest = self.vars['dest'].get().strip()
        if not self.remember or not dest:
            return
        for name, value in recent.from_folder(dest).items():
            if not self.vars[name].get().strip():
                self.vars[name].set(value)
        shaders = recent.recorded_shaders(dest)   # a rerun keeps the shader choice the folder was set up with
        if shaders:
            self.shader_row.set(key=shaders)
            self.fill_shaders()

    def pick_file(self, name):
        types = [(self.cat('ui.type_game'), '*.nup'), (self.cat('ui.type_all'), '*.*')]
        path = filedialog.askopenfilename(title=self.cat('ui.pick_game'), filetypes=types)
        if path:
            self.vars[name].set(os.path.normpath(path))

    def pick_game_folder(self):
        path = filedialog.askdirectory(title=self.cat('ui.pick_game_folder'), mustexist=True)
        if path:
            self.vars['base'].set(os.path.normpath(path))

    def pick_dest(self):
        path = filedialog.askdirectory(title=self.cat('ui.pick_dest'), mustexist=False)
        if path:
            self.vars['dest'].set(os.path.normpath(path))

    # ---- run ------------------------------------------------------------------------------------------------------

    def start(self):
        if self.mods_busy():
            return
        form = self.form()
        problems = form.problems()
        if problems:
            self.refresh_form()   # a window just opened shows no "Missing" yet
            rows = self.problem_rows()
            if rows:
                self.desk.move_to(rows[0].entry)
            self.help_text.set(text='')
            self.form_error.set(text=' '.join(self.cat(p) for p in problems))
            self.fit()
            return
        self.form_error.set(text='')
        if self.remember:
            recent.save(form.dest, {name: getattr(form, name) for name in recent.SOURCES})
        command = form.command(self.layout.python, root=self.layout.root if self.layout.dev else None,
                               temp=self.run_args.get('temp'), verify=self.run_args.get('verify', False))
        self.again_row.set(key=False)   # once: a second Start in this window does not delete the shaders again
        self.begin(command, self.layout.root)

    def begin(self, command, cwd):
        self.model = Model()
        self.model.dest = self.vars['dest'].get().strip()
        self.clear_log()
        self.build_step_rows(self.model.steps)
        self.cancel_button.set(enabled=True)
        self.rename(self.cancel_button, 'ui.cancel')
        self.process = Process(command, cwd=cwd, helper_python=self.layout.python)
        self.refresh_run()
        self.refresh_finish()
        self.show('run')
        self.root.after(POLL_MS, self.poll)

    def build_step_rows(self, steps):
        for w in self.steps_box.winfo_children():
            w.destroy()
        self.step_rows = {}
        for s in steps:
            row = self.step_rows[s] = ui.Row(self.steps_box, self.desk)
            row.pack(fill='x', pady=(0, self.look.px(5)))

    def rename(self, widget, id):
        self.bound = [b for b in self.bound if b[0] is not widget]
        self.bind_text(widget, 'text', id)

    def poll(self):
        if self.process is None:
            return
        try:
            while True:
                line = self.process.lines.get_nowait()
                if line is not None:
                    self.feed(line)
        except Exception:
            pass
        code = self.process.poll()
        self.refresh_run()
        if code is None or self.desk.dialog:
            if code is not None:   # the open question is about a run that is over: it closes before the page changes
                self.desk.dialog.close()
            self.root.after(POLL_MS, self.poll)
            return
        self.model.finish(code)
        self.process = None
        self.refresh_run()
        self.refresh_finish()
        self.refresh_play()
        self.show('finish')
        if self.closing:
            self.root.destroy()
        elif self.auto_play and self.model.result == 'ok':
            self.play()

    def feed(self, line):
        """One stdout line of the CLI: an event updates the model and the log, anything else goes to the log as is."""
        event = parse_line(line)
        if event is None:
            if line.strip():
                self.append_log(line.rstrip())
            return
        before = list(self.model.steps)
        self.model.apply(event)
        if self.model.steps != before:
            self.build_step_rows(self.model.steps)
        self.append_log(describe_event(self.cat, event))

    def refresh_run(self):
        m = self.model
        for s, row in self.step_rows.items():
            state = m.states.get(s, PENDING)
            word = self.cat('ui.state_' + state)
            tone, why = TONE[state], m.reasons.get(s) if state == SKIPPED else ''
            if why == 'failed':   # it ran and only warned: neither done nor left out on purpose
                word, tone = skip_text(self.cat, why), theme.CAUTION
            elif why:
                word += ': ' + skip_text(self.cat, why)
            row.set(name=self.cat('step.' + s), state=word[:1].upper() + word[1:], tone=tone,
                    enabled=state != PENDING)
        mode = m.mode or 'install'
        self.run_header.set(text=self.cat('ui.running_' + mode if mode in ('install', 'resume', 'update')
                                          else 'ui.running_install'))
        if m.current and m.phase:
            text = self.cat(f'phase.{m.current}.{m.phase}')
            if m.total:
                text += '  ' + amount(self.cat, m.done, m.total, m.unit)
            if m.left is not None:
                text += ', ' + time_left(self.cat, m.left)
        elif m.current:
            text = self.cat('step.' + m.current)
        else:
            text = ''
        share = m.fraction()
        if self.process and text and share is None:   # no known size: moving dots show that it still runs
            self.dots = (self.dots + 1) % 24
            text = text.rstrip('.') + ' ' + ('.' * (self.dots // 6)).ljust(3)
        self.bar.set(text=text if m.result is None else self.cat('ui.result_' + m.result),
                     share=1.0 if m.result == 'ok' else share)
        self.space_label.set(text=m.need_text(self.cat))
        self.warn_label.set(text='\n'.join(self.cat(i, **p) for i, p in m.warnings))
        self.fit()   # new step rows and warnings make the screen taller

    def clear_log(self):
        self.log.configure(state='normal')
        self.log.delete('1.0', 'end')
        self.log.follow = True
        self.log.configure(state='disabled')

    def append_log(self, text):
        if text:
            self.log.configure(state='normal')
            self.log.add(text + '\n')
            self.log.configure(state='disabled')

    def scroll_log(self, by):
        """Page Up and Page Down on the Build tab; a log with the focus scrolls by itself."""
        if self.screen in ('run', 'finish') and not self.desk.dialog and self.root.focus_get() is not self.log:
            self.log.yview_scroll(by, 'pages')

    def ask_cancel(self):
        if ui.ask(self.desk, self.cat('ui.confirm_stop'), self.cat('ui.stop_setup'), self.cat('ui.keep_running'),
                  safe=True):
            self.cancel()

    def cancel(self):
        if self.process:
            self.cancel_button.set(enabled=False)
            self.rename(self.cancel_button, 'ui.cancelling')
            self.process.cancel()

    def on_close(self):
        if self.desk.dialog:   # closing the window answers an open question with no
            self.desk.dialog.close()
            return
        if self.mods_busy():
            return
        if self.closing:   # the run is being canceled, and the window goes with it; one that hangs is ended by force
            if self.process and time.monotonic() - self.closing > KILL_AFTER:
                self.process.kill()
            return
        if self.process:
            if not ui.ask(self.desk, self.cat('ui.confirm_cancel'), self.cat('ui.stop_setup'),
                          self.cat('ui.keep_running'), safe=True):
                return
            if self.process:   # it can have ended while the question was open
                self.closing = time.monotonic()
                self.cancel()
                return
        self.root.destroy()

    # ---- finish ---------------------------------------------------------------------------------------------------

    def refresh_finish(self):
        m = self.model
        result = m.result or 'ok'
        if m.result is None:
            self.finish_title.pack_forget()
            self.finish_notice.pack_forget()
            self.finish_text.set(text=self.cat('ui.run_help'), tone=theme.TEXT)
            return
        self.finish_title.set(text=self.cat('ui.result_' + result))
        self.finish_title.pack(fill='x', before=self.finish_text)
        self.finish_notice.pack(fill='x', pady=(self.look.px(12), 0))
        if result == 'ok':
            text = self.cat('ui.done_text', dest=m.dest)
        elif result == 'cancelled':
            text = self.cat('ui.cancelled_text')
        else:
            err = m.error or ('ui.process_died', {'code': m.exit_code}, None)
            text = self.cat(err[0], **err[1])
            if m.log_path:
                text += '\n\n' + self.cat('ui.log_file', path=m.log_path)
        self.finish_text.set(text=text, tone=theme.CAUTION if result == 'failed' else theme.TEXT)
        self.open_button.set(enabled=Path(m.dest or '.').is_dir())
        if result == 'ok' and m.dest and plays.playable(m.dest, self.layout.release):
            self.finish_play.pack(side='left', padx=(self.look.px(12), 0))
        else:
            self.finish_play.pack_forget()
        self.fit()

    # ---- play -----------------------------------------------------------------------------------------------------

    def refresh_play(self):
        dest = self.vars['dest'].get().strip()
        self.play_text.set(text=self.cat('ui.play_text', release=self.layout.release, dest=dest))
        self.play_row.set(sub=dest)

    def shortcut_buttons(self, parent):
        bar = ui.Box(parent, self.desk)
        self.button(bar, 'ui.shortcut_desktop', lambda: self.add_shortcut(True)).pack(side='left')
        self.button(bar, 'ui.shortcut_menu', lambda: self.add_shortcut(False)).pack(side='left',
                                                                                   padx=(self.look.px(12), 0))
        return bar

    def say(self, id, **params):
        ui.say(self.desk, self.cat(id, **params), self.cat('ui.ok'))

    def add_shortcut(self, desktop):
        from . import shortcuts
        dest = self.model.dest if self.screen == 'finish' else self.vars['dest'].get().strip()
        try:
            path = shortcuts.create(dest, desktop, self.layout.runtime / 'xcx.png')
        except shortcuts.NoDesktopError:
            self.say('ui.shortcut_no_desktop')
        except FileExistsError as e:
            self.say('ui.shortcut_exists', path=e.filename)
        except (OSError, ValueError, subprocess.SubprocessError) as e:
            self.say('ui.shortcut_failed', detail=str(e))
        else:
            self.say('ui.shortcut_created', path=str(path))

    def play(self):
        """Start the game in the install folder with the arguments Setup did not know, hide the window and wait for the
        game: Setup ends with it, with its exit code."""
        dest = self.model.dest if self.screen == 'finish' and self.model.dest else self.vars['dest'].get().strip()
        if self.mods_busy():
            return
        try:
            statefile.note_setup(dest, plays.setup_place(self.layout))
            self.game = plays.start(dest, self.game_args)
        except OSError as e:
            self.vars['dest'].set(dest)
            self.refresh_play()
            self.play_error.set(text=self.cat('ui.play_failed', path=str(Path(dest) / GAME_EXE),
                                                    detail=str(e)))
            self.show('play')
            return
        self.root.withdraw()
        self.root.after(500, self.wait_game)

    def wait_game(self):
        code = self.game.poll()
        if code is None:
            self.root.after(500, self.wait_game)
            return
        self.exit_code = code
        self.root.destroy()

    def need_install(self):
        self.say('ui.mods_need_install')

    def open_mods(self):
        """The Mods page (installer/gui_mods.py) for the install folder in the form, which must hold the game."""
        dest = self.vars['dest'].get().strip()
        if not dest or not (Path(dest) / GAME_EXE).is_file():
            self.need_install()
            return
        if self.mods is None or str(self.mods.dest) != str(Path(dest)):
            if self.mods_busy():   # the page of the other folder still installs: it stays until that is done
                return
            self.put_mods(ModsPage(self, dest, index=self.run_args.get('mods_index')))
        else:
            self.mods.reopen()
        self.show('mods')

    def put_mods(self, page):
        if self.mods:
            self.mods.close()
        self.mods = page
        self.frames['mods'], self.bars['mods'] = page.page, page.bar

    def mods_busy(self):
        """True, with the Mods page saying so, while a mod is being installed or removed: starting, playing or closing
        now would race it in the mods folder."""
        if self.mods and self.mods.busy_changing():
            if self.screen != 'mods':
                self.show('mods')
            return True
        return False

    def open_folder(self):
        dest = self.model.dest if self.screen == 'finish' else self.vars['dest'].get().strip()
        if dest and Path(dest).is_dir():
            if os.name == 'nt':
                os.startfile(dest)
            else:
                subprocess.Popen(['xdg-open', dest], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                 start_new_session=True)


# ---- self test ---------------------------------------------------------------------------------------------------

SAMPLE_START = {'type': 'start', 'release': 'selftest', 'mode': 'install', 'dest': 'Z:/selftest/XCX', 'log': 'D:\\log.txt',
                'steps': list(STEP_ORDER)}
SAMPLE_RUN = [
    SAMPLE_START,
    {'type': 'plan', 'run': ['check', 'extract'], 'skip': {}},
    {'type': 'step', 'step': 'check', 'state': 'started'},
    {'type': 'progress', 'step': 'check', 'phase': 'inputs'},
    {'type': 'space', 'dest': 'Z:/selftest/XCX', 'need': 36_400_000_000, 'free': 210_000_000_000, 'temp': 'C:\\t',
     'temp_need': 0, 'temp_free': 0, 'same_disk': True},
    {'type': 'warning', 'id': 'warn.lang_needs_fonts', 'params': {'lang': 'ko'}},
    {'type': 'step', 'step': 'check', 'state': 'done', 'seconds': 12.0},
    {'type': 'step', 'step': 'extract', 'state': 'started'},
    {'type': 'progress', 'step': 'extract', 'phase': 'copy', 'done': 6_000_000_000, 'total': 16_000_000_000,
     'unit': 'bytes'},
]


SAMPLE_OK = [SAMPLE_START, {'type': 'plan', 'run': ['check', 'extract'], 'skip': {'lift': 'current', 'compile': 'current',
                                                                       'mods': 'current', 'prepare': 'current', 'cleanup': 'not_needed'}},
             {'type': 'step', 'step': 'check', 'state': 'started'},
             {'type': 'step', 'step': 'check', 'state': 'done', 'seconds': 1.0},
             {'type': 'step', 'step': 'extract', 'state': 'started'},
             {'type': 'step', 'step': 'extract', 'state': 'done', 'seconds': 1.0},
             {'type': 'step', 'step': 'lift', 'state': 'skipped', 'reason': 'current'},
             {'type': 'step', 'step': 'compile', 'state': 'skipped', 'reason': 'current'},
             {'type': 'step', 'step': 'mods', 'state': 'skipped', 'reason': 'current'},
             {'type': 'step', 'step': 'prepare', 'state': 'skipped', 'reason': 'current'},
             {'type': 'step', 'step': 'dlss', 'state': 'started'},
             {'type': 'step', 'step': 'dlss', 'state': 'skipped', 'reason': 'off'},
             {'type': 'step', 'step': 'ffx', 'state': 'started'},
             {'type': 'step', 'step': 'ffx', 'state': 'skipped', 'reason': 'no_amd'},
             {'type': 'step', 'step': 'cleanup', 'state': 'done', 'seconds': 0.1},
             {'type': 'end', 'result': 'ok', 'seconds': 3}]


SAMPLE_MODS = [
    {'id': 'cut', 'name': 'Example Mod', 'kind': 'romfs', 'author': 'someone', 'installed': True, 'enabled': True,
     'homepage': 'https://example.org', 'description': 'What the mod changes.', 'url': 'https://example.org/a.zip'},
    {'id': 'set', 'name': 'Mod in Parts', 'kind': 'romfs', 'author': 'someone else', 'installed': True,
     'enabled': True, 'homepage': 'https://example.org', 'description': 'Comes in parts.', 'parts': [
         {'id': 'a', 'mid': 'set.a', 'name': 'First part', 'size': 5 << 20, 'installed': True, 'enabled': True},
         {'id': 'b', 'mid': 'set.b', 'name': 'Second part', 'size': 5 << 20, 'installed': False, 'enabled': False}]},
    {'id': 'lua', 'name': 'Script Mod', 'kind': 'lua', 'author': 'XCX Recomp', 'installed': False, 'enabled': False,
     'homepage': '', 'description': 'A Lua mod.', 'files': []},
]


def grab(root, path):
    """A picture of the window. On Windows it asks the window to draw itself, so it can stay behind others."""
    if ImageGrab is None:
        raise SystemExit('--shots needs Pillow')
    root.update()
    w, h = root.winfo_width(), root.winfo_height()
    if os.name == 'nt':
        import ctypes
        from PIL import Image
        user, gdi = ctypes.WinDLL('user32'), ctypes.WinDLL('gdi32')
        handle = ctypes.c_void_p
        for f, args in ((user.GetDC, [handle]), (gdi.CreateCompatibleDC, [handle]),
                        (gdi.CreateCompatibleBitmap, [handle, ctypes.c_int, ctypes.c_int]),
                        (gdi.SelectObject, [handle, handle])):
            f.restype, f.argtypes = handle, args
        hwnd = root.winfo_id()
        screen = user.GetDC(None)
        dc = gdi.CreateCompatibleDC(screen)
        bitmap = gdi.CreateCompatibleBitmap(screen, w, h)
        gdi.SelectObject(dc, bitmap)
        user.PrintWindow(handle(hwnd), handle(dc), 2)   # PW_RENDERFULLCONTENT: Tk draws outside WM_PAINT
        head = (ctypes.c_uint32 * 10)(40, w, 2 ** 32 - h, 1 | 32 << 16)   # BITMAPINFOHEADER: top down, 32 bits
        data = ctypes.create_string_buffer(w * h * 4)
        gdi.GetDIBits(handle(dc), handle(bitmap), 0, h, data, head, 0)
        gdi.DeleteDC(handle(dc))
        gdi.DeleteObject(handle(bitmap))
        user.ReleaseDC(None, handle(screen))
        Image.frombuffer('RGB', (w, h), data, 'raw', 'BGRX', 0, 1).save(path)
        return
    x, y = root.winfo_rootx(), root.winfo_rooty()
    ImageGrab.grab(bbox=(x, y, x + w, y + h)).save(path)


def unmapped(widget):
    """The parts of a shown page that have a place on it but are not on screen."""
    out = []
    for c in widget.winfo_children():
        if c.winfo_manager() and not c.winfo_ismapped():
            out.append(str(c))
        elif c.winfo_ismapped():
            out += unmapped(c)
    return out


def selftest(layout, shots=None):
    """Every screen in every style; the window closes itself. Returns 0 when nothing raised."""
    fix_tcl_paths()
    prepare_tk(layout)
    root = tk.Tk()
    root.geometry('+60+40')
    app = App(root, 'en', layout, remember=False)   # the screenshots show no path of the player's
    steps, raised = [], []

    def failed(kind, value, trace):
        import traceback
        raised.append(kind)
        traceback.print_exception(kind, value, trace)
        root.after_idle(root.destroy)
    root.report_callback_exception = failed

    def shot(name):
        root.update()
        while app.desk.cover:   # the change is still being drawn
            root.update()
        gone = unmapped(app.frames[app.screen])
        if gone:
            print(f'{name}: not on screen: {gone}', file=sys.stderr)
            raised.append(name)
        if shots:
            Path(shots).mkdir(parents=True, exist_ok=True)
            grab(root, Path(shots) / f'{name}.png')

    def question(tag):
        """The question over the window: a picture of it, then its safe answer."""
        root.after(50, lambda: (shot(f'question-{tag}'), app.desk.dialog.close()))
        app.ask_cancel()

    def run_all():
        for style in theme.STYLES:
            app.set_style(style)
            screens(style)
        root.destroy()

    def screens(tag):
        app.vars['dest'].set('Z:/selftest/XCX')
        app.vars['base'].set('Z:/selftest/xcx.nup')
        app.model = Model()
        app.show('form')
        app.desk.move_to(app.dlss_row)
        shot(f'form-{tag}')
        app.start()   # missing files: shows the problems
        shot(f'problems-{tag}')
        steps.append(app.form_error.text)   # after shot(): the events of the cursor's move must not clear it
        app.clear_log()
        app.build_step_rows(app.model.steps)
        app.refresh_finish()
        app.show('run')
        for e in SAMPLE_RUN:
            app.feed(json.dumps(e))
        app.refresh_run()
        shot(f'run-{tag}')
        question(tag)
        error = {'type': 'error', 'id': 'check.disk_space', 'step': 'check',
                 'params': {'path': 'Z:/selftest/XCX', 'need_gb': 36.4, 'free_gb': 20.1}}
        for name, events, code in (('ok', SAMPLE_OK, 0), ('cancelled', [], 3),
                                   ('failed', SAMPLE_RUN[:3] + [error, {'type': 'end', 'result': 'failed'}], 1)):
            app.model = Model()
            for e in events:
                app.model.apply(e)
            app.model.dest = 'Z:/selftest/XCX'
            app.model.finish(code)
            app.build_step_rows(app.model.steps)
            app.refresh_run()
            app.refresh_finish()
            app.show('finish')
            shot(f'finish-{name}-{tag}')
        app.refresh_play()
        app.show('play')
        shot(f'play-{tag}')
        app.put_mods(ModsPage(app, 'Z:/selftest/XCX', load=False))
        app.mods.show(SAMPLE_MODS)
        app.mods.open_entry('set', True)
        app.show('mods')
        shot(f'mods-{tag}')

    root.after(200, run_all)
    root.after(120000, root.destroy)   # never leaves a window open
    root.mainloop()
    return 0 if not raised and len(steps) == len(theme.STYLES) and all(steps) else 1


def split_args(argv):
    """(Setup's arguments, the game's): everything after a lone -- is the game's."""
    argv = list(sys.argv[1:] if argv is None else argv)
    if '--' in argv:
        i = argv.index('--')
        return argv[:i], argv[i + 1:]
    return argv, []


def parse(argv=None):
    """(Setup's options, the game's arguments): what Setup does not know goes to the game (runtime/main.c usage)."""
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0], allow_abbrev=False)
    ap.add_argument('--selftest', action='store_true')
    ap.add_argument('--shots', type=Path)
    ap.add_argument('--lang', help='accepted for older shortcuts (en, ru); the window is in English')
    ap.add_argument('--root', type=Path)
    ap.add_argument('--dest', type=Path, help='install folder')
    ap.add_argument('--play', action='store_true', help='start the game (after the setup, when it is needed)')
    ap.add_argument('--mods-index', help='mod library index (format 2, 3 or 4), an https URL or a file '
                                         '(default: the library on GitHub); '
                                         'for trying library entries before they are published')
    own, after = split_args(argv)
    args, unknown = ap.parse_known_args(own)
    return args, unknown + after


def main(argv=None):
    args, game_args = parse(argv)
    layout = layouts.find(args.root)
    if args.selftest:
        return selftest(layout, args.shots)
    if args.play:
        ready, _ = plays.find(layout, args.dest, recent.load_bounded().get('dest'))
        if ready is not None:
            statefile.note_setup(ready, plays.setup_place(layout))
            return plays.run(ready, game_args)
    fix_tcl_paths()
    prepare_tk(layout)
    root = tk.Tk()
    root.attributes('-alpha', 0)   # not visible until the first page is drawn
    root.after(1, lambda: root.after_idle(root.attributes, '-alpha', 1))
    app = App(root, args.lang or windows_ui_language(), layout, game_args=game_args, dest=args.dest,
              auto_play=args.play, run_args={'mods_index': args.mods_index} if args.mods_index else None)
    root.mainloop()
    return app.exit_code


if __name__ == '__main__':
    sys.exit(main())
