"""The Mods page of the installer (installer/gui.py, the Mods tab): a list of the mod library joined with the
mods in the install folder, and buttons to install, update, turn on, turn off and remove them. installer/mods.py does
the work; downloads run on a worker thread and report back through a queue the page polls.

Adding an archive, or a library mod the player downloads from its page (mods.is_manual), reads it first
(mods.preview) and shows what will be installed where when the archive is not in the plain romfs layout
(mod_layout.needs_confirm); an archive with several versions of a mod asks which one.

An entry that comes in parts (a full version and optional pieces) is one row with a row per part under it. Install
on it takes every downloaded file the player picks, matches each to its part by SHA-256 and installs those; files
that are no part of it can be added as mods of their own. Turning on a part that contains another one that is on (or
the other way round) asks first."""
import os
import queue
import threading
import webbrowser
from pathlib import Path
from tkinter import filedialog

from . import mod_layout, mods, theme
from . import play as plays
from . import widgets as ui

POLL_MS = 100


def size_text(cat, n):
    """A download's size for the texts: MB, or KB under a megabyte (a small option file is not "1 MB")."""
    if n >= 1 << 20:
        return cat('mods.size_mb', n=round(n / (1 << 20)))
    return cat('mods.size_kb', n=max(1, round(n / 1024)))


class ModsPage:
    """app: the setup window (gui.App). page and bar are the page and its footer buttons. load=False: nothing is
    fetched, for the selftest."""

    def __init__(self, app, dest, index=None, load=True):
        self.app, self.desk, self.look = app, app.desk, app.look
        self.cat, self.dest, self.index_source = app.cat, Path(dest), index
        self.root = app.root
        self.entries = []
        self.notes = []          # normalise's lines for the list on its way
        self.fresh = None        # the library's list, read again by an install (refetch)
        self.busy = self.changing = False
        self.fetched = False     # the library was read: opening the page again reads only the folder
        self.results = queue.Queue()
        self.rows = {}           # row id -> its entry, or ('part', entry, part row)
        self.shown = {}          # row id -> its ListRow
        self.picked = None       # the selected row's id
        self.waiting = None      # the control the cursor stayed on, because nothing on this page could take it yet
        self.opened = set()      # entries with parts the player opened
        p = self.look.px
        f = self.page = ui.Box(app.body, self.desk)
        self.build_notice()
        left, right = app.columns(f, row=1)
        self.head = app.group(left, 'ui.mods')
        if index:   # --mods-index: entries no one has checked, so say so above the list the whole time
            w = ui.Words(left, self.desk, tone=theme.CAUTION, font='small')
            app.bind_text(w, 'text', 'mods.custom_index', source=index)
            w.pack(fill='x', pady=(0, p(8)))
        self.list = ui.Scroller(left, self.desk)
        self.list.pack(fill='both', expand=True)

        self.title = ui.Group(right, self.desk)
        self.title.pack(fill='x')
        intro = ui.Words(right, self.desk, tone=theme.DIM, font='small')   # packed first: the description shrinks
        app.bind_text(intro, 'text', 'mods.intro', folder=str(self.dest / 'mods'))
        intro.pack(side='bottom', fill='x', pady=(p(12), 0))
        self.status = ui.Words(right, self.desk, font='button')
        self.status.pack(side='bottom', fill='x', pady=(p(12), 0))
        self.buttons = {}
        for keys in (('page',), ('install', 'toggle', 'remove')):
            line = ui.Box(right, self.desk)
            line.pack(side='bottom', fill='x', pady=(p(8), 0))
            for key in keys:
                b = self.buttons[key] = app.button(line, 'mods.' + key if key != 'toggle' else 'mods.turn_on',
                                                   getattr(self, 'on_' + key))
                b.pack(side='left', padx=(0, p(12)))
        about = ui.Scroller(right, self.desk)
        about.pack(fill='both', expand=True)
        self.detail = ui.Words(about.inner, self.desk, font='button')
        self.detail.pack(fill='x')
        self.bar = ui.Box(app.foot, self.desk)
        for key in ('refresh', 'add_zip'):
            b = self.buttons[key] = app.button(self.bar, 'mods.' + key, getattr(self, 'on_' + key))
            b.pack(side='left', padx=(p(12), 0))
        self.refresh_selection()
        if load:
            self.load()
        self.root.after(POLL_MS, self.poll)

    def build_notice(self):
        """Over the list the whole time: mods are looked after in the game now, and this tab goes away one day."""
        p, on = self.look.px, theme.NOTICE_PLATE
        self.notice = ui.Notice(self.page, self.desk)
        self.notice.grid(row=0, column=0, columnspan=2, sticky='ew', pady=(0, p(12)))
        self.notice_words = {}
        for id, tone, font in (('title', theme.NOTICE, 'text'), ('text', theme.TEXT, 'button'), ('way', theme.TEXT, 'button')):
            w = self.notice_words[id] = ui.Words(self.notice.inner, self.desk, tone=tone, font=font, fill=on)
            w.pack(fill='x', pady=(0 if id == 'title' else p(4), 0))
        self.refresh_notice()

    def refresh_notice(self):
        """Only a finished build of this release is known to have the catalog."""
        ready = plays.playable(self.dest, self.app.layout.release)
        for id, w in self.notice_words.items():
            w.set(text=self.cat('mods.catalog_' + ('way_build' if id == 'way' and not ready else id)))

    def first(self):
        """Where the cursor starts on the page. While the first list loads nothing here can take it: land() moves it."""
        self.waiting = self.desk.at if self.busy and not self.shown else None
        return self.shown.get(self.picked) or next(iter(self.shown.values()), None) or self.buttons['add_zip']

    def busy_changing(self):
        """True, and the status line says so, while an install, update or removal runs."""
        if self.busy and self.changing:
            self.set_status(self.cat('mods.busy_close'), error=True)
            return True
        return False

    def close(self):
        self.page.destroy()
        self.bar.destroy()

    def land(self):
        """A job ended: the cursor comes onto the page if nothing could take it when the page opened, unless the player
        has moved it since."""
        waiting, self.waiting = self.waiting, None
        if waiting is not None and waiting is self.desk.at and self.app.screen == 'mods' and not self.desk.dialog:
            self.root.update_idletasks()
            self.desk.move_to(self.first())

    # ---- worker --------------------------------------------------------------------------------------------------

    def run(self, message, work, then=None, failed=None, changing=True):
        """Runs work() on a worker thread. Its result goes to then(result) on the window's thread when given, else
        to the list or the status line; a ModError goes to failed(error) when that returns True, else to the status
        line. changing: it writes to the mods folder, so the window waits for it."""
        if self.busy:
            return
        self.busy, self.changing = True, changing
        self.set_status(message)
        self.refresh_selection()

        def body():
            try:
                value = work()
                self.results.put(('then', (then, value)) if then else ('ok', value))
            except mods.ModError as e:
                self.results.put(('failed', (failed, e)) if failed else ('error', e))
            except OSError as e:
                self.results.put(('error', mods.ModError('mods.failed', detail=str(e))))
            except Exception as e:   # anything else still ends the job, so the window is never left busy
                self.results.put(('error', mods.ModError('mods.failed', detail=f'{type(e).__name__}: {e}')))
        threading.Thread(target=body, daemon=True).start()

    def poll(self):
        try:
            self.take_results()
        finally:   # whatever a result's handler raised, the window keeps reading results
            if self.page.winfo_exists():
                self.root.after(POLL_MS, self.poll)

    def take_results(self):
        try:
            while True:
                kind, value = self.results.get_nowait()
                self.busy = False
                if kind not in ('progress', 'offline', 'notes') and self.status.text == self.cat('mods.busy_close'):
                    self.set_status('')   # the change it asked to wait for is done
                if kind == 'progress':
                    self.busy = True
                    self.set_status(self.cat('mods.downloading', done=value[0] >> 20, total=max(1, value[1] >> 20)))
                    continue
                if kind == 'offline':   # the installed mods are still being read
                    self.busy = True
                    self.set_status(self.cat('mods.offline'), error=True)
                    continue
                if kind == 'notes':   # normalise's lines; shown once the list they belong to arrives
                    self.busy = True
                    self.notes = value
                    continue
                if kind == 'then':
                    self.set_status('')
                    self.refresh_selection()
                    value[0](value[1])
                    continue
                if kind == 'failed':
                    if not value[0](value[1]):
                        self.set_status(self.cat(value[1].id, **value[1].params), error=True)
                    self.refresh_selection()
                    continue
                if kind == 'error':
                    self.set_status(self.cat(value.id, **value.params), error=True)
                else:
                    self.show(value)
                self.refresh_selection()
                self.land()
        except queue.Empty:
            pass

    def show(self, value):
        """A job's result on the window's thread: a new list (with the lines normalise left for it), or a line."""
        if isinstance(value, list):
            self.entries = value
            notes, self.notes = self.notes, []
            if notes:
                self.set_status('\n'.join(self.cat(i, **p) for i, p in notes),
                                error=any(i != 'mods.moved' for i, _ in notes))
            elif self.status.tone != theme.CAUTION:
                self.set_status('')   # the "reading" or "installing" line is done
        elif isinstance(value, str):
            self.set_status(value)
        self.fill()

    def progress(self, done, total):
        self.results.put(('progress', (done, total)))

    def load(self):
        def work():
            try:
                index = mods.fetch_index(self.index_source)
                self.fetched = True
            except mods.ModError:
                index = []   # offline: still list and switch the installed mods
                self.results.put(('offline', None))
            self.changing = True   # reading the folder can move mods in it (mods.normalise): the window waits for it
            return self.listed(index)
        self.run(self.cat('mods.loading'), work, changing=False)

    def reopen(self):
        """The page is opened again: mods may have been put in the folder, or an update changed what fits."""
        self.refresh_notice()
        if self.fetched:
            self.run(self.cat('mods.loading'), self.reload_now)
        else:
            self.load()

    # ---- list ----------------------------------------------------------------------------------------------------

    def state_text(self, row):
        return mods.state_text(self.cat, row)

    def entry_state(self, e):
        """The state of an entry's own row: for one with parts installed, how many of them are on, of those installed, as
        the game counts them (it knows only the installed ones)."""
        have = [p for p in e.get('parts') or () if p['installed']]
        if not have:
            return self.state_text(e)
        state = self.cat('mods.state_parts', on=sum(1 for p in have if p['enabled']), installed=len(have), total=len(have))
        return mods.with_lacks(self.cat, state, e.get('lacks'))

    def tone(self, row):
        """Green for on, the warning colour for on but left out by the game, else dim."""
        if not row['installed'] or not row['enabled']:
            return theme.DIM
        return theme.CAUTION if row.get('needs') or row.get('unfit') else theme.GOOD

    def fill(self):
        """Puts the entries in the list. Rows that stay are changed in place, so the cursor and the scroll position
        stay where they are."""
        self.rows = {}
        looks = []   # (row id, what its ListRow shows)
        for e in self.entries:
            parts = e.get('parts') or []
            state = self.entry_state(e)
            # an entry with parts starts shut, so one with many optional pieces takes a row; the player's opening or
            # shutting it lasts while the page is there
            # a row's id is its mod id, made unique when two rows have one (mods/<entry> left from before the entry
            # came in parts lists beside it)
            iid = self.free_iid(e['id'])
            self.rows[iid] = e
            sub = self.cat('mods.kind_' + e['kind'])
            if e.get('author'):
                sub += ' \u00b7 ' + self.cat('mods.by', author=e['author'])
            looks.append((iid, dict(name=e.get('name') or e['id'], sub=sub, state=state, tone=self.tone(e),
                                    opened=iid in self.opened if parts else None, indent=0)))
            for part in parts:
                pid = self.free_iid(part['mid'])
                self.rows[pid] = ('part', e, part)
                if iid in self.opened:
                    looks.append((pid, dict(name=part['name'], sub='', state=self.state_text(part),
                                            tone=self.tone(part), opened=None, indent=36)))
        old = self.desk.at
        here = next((i for i, w in self.shown.items() if w is old), None)
        if [i for i, _ in looks] != list(self.shown):
            self.desk.still()
            for w in self.shown.values():
                w.destroy()
            self.shown = {}
            for iid, look in looks:
                w = ui.ListRow(self.list.inner, self.desk, lambda i=iid: self.pick(i),
                               lambda on, i=iid: self.open_entry(i, on), tall=look['indent'] == 0,
                               on_enter=self.to_buttons)
                w.pack(fill='x', pady=(0, self.look.px(6)))
                self.shown[iid] = w
        for iid, look in looks:
            self.shown[iid].set(**look, selected=iid == self.picked)
        if self.picked not in self.shown:
            self.picked = None
            if self.shown:
                self.pick(next(iter(self.shown)))
        self.head.set(note=self.cat('mods.count_on', n=sum(1 for e in self.entries if e['enabled'])))
        if self.app.screen == 'mods' and (old is None or not old.winfo_exists()) and not self.desk.dialog:
            self.root.update_idletasks()   # the row with the cursor was made anew
            self.desk.move_to(self.shown.get(here) or self.first())
        self.refresh_selection()   # the selected mod's state may be another one now

    def to_buttons(self):
        """Enter on a row: to the first button that does something with it. The cursor picks each row it passes, so
        walking down to the buttons would end with the last row picked. False when no button can be used."""
        for key in ('install', 'toggle', 'remove', 'page'):
            if self.buttons[key].enabled:
                self.desk.move_to(self.buttons[key])
                return True
        return False

    def pick(self, iid):
        if iid != self.picked:
            for i in (self.picked, iid):
                if i in self.shown:
                    self.shown[i].set(selected=i == iid)
            self.picked = iid
            self.refresh_selection()

    def open_entry(self, iid, on):
        (self.opened.add if on else self.opened.discard)(iid)
        if not on and self.picked not in (None, iid) and self.picked not in self.shown:
            self.picked = iid
        self.fill()

    def free_iid(self, mid):
        iid, n = mid, 1
        while iid in self.rows:
            n += 1
            iid = f'{mid}#{n}'   # '#' is in no mod id
        return iid

    def selected_id(self):
        return self.picked

    def selected(self):
        """(entry, part): the selected row's entry, and its part row when a part is selected (else None)."""
        row = self.rows.get(self.selected_id())
        if isinstance(row, tuple):
            return row[1], row[2]
        return row, None

    def refresh_selection(self):
        e, part = self.selected()
        b = self.buttons
        usable = lambda on: bool(on) and not self.busy
        in_library = bool(e and (e.get('url') or e.get('files') or e.get('parts') or mods.is_manual(e)))
        target = part or e   # the row Turn on / Remove act on
        many = bool(e and e.get('parts')) and part is None
        if many:   # an entry with parts: Install adds parts, switching and removing are per part
            b['install'].set(text=self.cat('mods.install_parts'))
            b['install'].set(enabled=usable(in_library and not e.get('lacks')))
            b['toggle'].set(text=self.cat('mods.turn_on'))
            b['toggle'].set(enabled=usable(False))
            b['remove'].set(enabled=usable(False))
        else:
            b['install'].set(text=self.cat('mods.update' if target and target['installed'] else 'mods.install'))
            b['install'].set(enabled=usable(target and in_library and (not target['installed'] or target.get('update'))
                                            and not e.get('lacks')))
            b['toggle'].set(text=self.cat('mods.turn_off' if target and target['enabled'] else 'mods.turn_on'))
            b['toggle'].set(enabled=usable(target and target['installed']))
            b['remove'].set(enabled=usable(target and target['installed'] and not target.get('builtin')))
        b['add_zip'].set(enabled=usable(True))
        b['refresh'].set(enabled=usable(True))
        if not e:
            self.title.set(text=self.cat('mods.title'))
            self.detail.set(text=self.cat('mods.pick'))
            b['page'].set(enabled=False)
            self.keep_cursor()
            return
        text = e.get('descriptions', {}).get(self.cat.lang) or e.get('description') or ''
        if part:
            text = part.get('description') or ''
            inside = [p['name'] for p in e['parts'] if p['id'] in part.get('includes', ())]
            if inside:
                text += ('\n' if text else '') + self.cat('mods.part_includes', parts=', '.join(inside))
        if many:
            text += '\n' + self.cat('mods.has_parts', count=len(e['parts']))
        if e.get('notes'):
            text += '\n' + e['notes']
        if e['kind'] == 'lua':
            text += '\n' + self.cat('mods.lua_restart')
        if target and target.get('builtin'):
            text += '\n' + self.cat('mods.builtin_note')
        lacks = target.get('lacks')
        if many and lacks:
            text += '\n' + self.entry_state(e)
        elif not many and (target.get('needs') or target.get('unfit') or lacks and (not target['installed'] or target.get('update'))):
            text += ('\n' if text else '') + self.state_text(target)   # the whole line: State may cut it short
        self.title.set(text=target.get('name') or e['id'])
        self.detail.set(text=text)
        b['page'].set(enabled=str(e.get('homepage', '')).startswith('https://'))
        self.keep_cursor()

    def keep_cursor(self):
        """A button that went grey under the cursor passes it to the selected row."""
        at = self.desk.at
        if at in self.buttons.values() and not at.enabled and not self.busy and self.app.screen == 'mods' \
                and not self.desk.dialog:
            self.desk.move_to(self.first())

    def set_status(self, text, error=False):
        self.status.set(text=text, tone=theme.CAUTION if error else theme.TEXT)

    # ---- asking before a folder is replaced, and a list read again

    def run_install(self, message, work, then=None):
        """run() for an install, work(replace): when it stops before a folder that may be somebody's only copy
        (mods.AskReplace), Replace / Cancel, and once more with the yes."""
        yes = set()

        def ask(error):
            if not isinstance(error, mods.AskReplace):
                return False
            if replace_dialog(self, error):
                yes.add(error.mid)
                self.run(message, lambda: work(frozenset(yes)), then, ask)
            else:
                self.set_status('')
            return True
        self.run(message, lambda: work(frozenset(yes)), then, ask)

    def refetch(self):
        """The library's list read again, on the worker thread: the page shows it once the job is done."""
        self.fresh = mods.fetch_index(self.index_source)
        return self.fresh

    # ---- buttons -------------------------------------------------------------------------------------------------

    @staticmethod
    def bare(e):
        """A library entry as the index lists it, without the window's state."""
        out = {k: v for k, v in e.items() if k not in ('installed', 'enabled', 'update', 'needs', 'unfit', 'lacks')}
        if out.get('parts'):
            state = ('installed', 'enabled', 'update', 'needs', 'unfit', 'lacks', 'mid')
            out['parts'] = [{k: v for k, v in p.items() if k not in state}
                            for p in out['parts']]
        return out

    def on_install(self):
        e, part = self.selected()
        if not e:
            return
        entry = self.bare(e)
        if mods.is_manual(e):
            paths = manual_dialog(self, entry, part)
            if paths:
                self.check_manual(entry, paths)
            return
        parts = None
        if e.get('parts'):
            if part:
                parts = [part['id']]
            else:
                parts = parts_dialog(self, e)
                if not parts:
                    return
        size = mods.game_zip(entry) and mods.game_zip(entry)['size'] + sum(f['size'] for f in entry['files']) or sum(int(p['size'] or 0) for p in mods.parts_of(entry) if parts is None or p['id'] in parts)
        if (mods.game_zip(entry) or e['kind'] == 'romfs' and not e.get('files')) and not self.ask(
                'mods.download', name=e['name'], url=e['homepage'], size=size_text(self.cat, size)):
            return
        self.run_install(self.cat('mods.installing', name=e['name']),
                         lambda yes: (mods.install(self.dest, entry, self.progress, parts=parts, replace=yes,
                                                   refetch=self.refetch), self.reload_now())[1], self.show)

    def check_manual(self, entry, paths):
        """A manual library entry's downloads: each matched to a part by SHA-256 and read, then installed as the
        library lists them, after a look at the layout only when mod_layout could not check it against the game's
        files. Picked files that are no part of the entry can be added as mods of their own."""
        def work():
            now = entry
            matched, unknown = mods.match_files(now, paths)
            if not matched:   # a new version of the mod, and the list is from before it?
                now = next((m for m in self.refetch() if m['id'] == entry['id'] and mods.is_manual(m)), entry)
                matched, unknown = mods.match_files(now, paths)
            if not matched:
                raise mods.mismatch(paths[0], now)
            plans = {mid: mods.preview(self.dest, path) for mid, (_, path) in matched.items()}
            return now, matched, unknown, plans

        def then(value):
            entry, matched, unknown, plans = value
            for mid, plan in plans.items():
                if not plan.sure and not self.confirm_layout(plan):
                    return
            files = [path for _, path in matched.values()]
            names = ', '.join(part['name'] for part, _ in matched.values())

            def install(yes):
                mods.install(self.dest, entry, files=files, plans=plans, matched=matched, replace=yes)
                return self.reload_now()

            def done(listing):
                self.show(listing)
                if unknown and self.ask('mods.add', 'mods.unknown_files', name=entry['name'],
                                        files=', '.join(p.name for p in unknown)):
                    self.add_archives(list(unknown))
            self.run_install(self.cat('mods.installing', name=names), install, done)
        self.run(self.cat('mods.checking', name=', '.join(Path(p).name for p in paths)), work, then)

    def add_archives(self, paths):
        """Adds each archive in turn (Add archive's steps), the next once the one before is done."""
        if paths:
            self.add_archive(paths[0], after=lambda: self.add_archives(paths[1:]))

    def on_toggle(self):
        e, part = self.selected()
        target = part or e
        if not target or not target['installed']:
            return
        on = not target['enabled']
        mid = part['mid'] if part else e['id']
        # one part containing another that is on is fine (the bdat merge takes a value two mods set alike once);
        # the line only says so
        both = mods.overlaps(e, mid) if on and part else []
        note = self.cat('mods.overlap_note', name=part['name'], others=', '.join(both)) if both else ''

        # a mod whose saves will need it says so before it goes on, as the game's own Mods pages do
        need = mods.saves_need(mods.mods_dir(self.dest) / mid, self.cat.lang) if on else None
        if need and not self.ask('mods.turn_on', 'mods.confirm_saves_need', name=target['name'],
                                 text=need[1] or self.cat('mods.saves_need_' + need[0])):
            return

        def done(listing):
            self.show(listing)
            if note:
                self.show(note)
        self.run('', lambda: (mods.set_enabled(self.dest, mid, on), self.reload_now())[1], done)

    def on_remove(self):
        e, part = self.selected()
        target = part or e
        if not target or not self.ask('mods.remove', 'mods.confirm_remove', safe=True, name=target['name']):
            return
        mid = part['mid'] if part else e['id']
        self.run('', lambda: (mods.remove(self.dest, mid), self.reload_now())[1])

    def on_add_zip(self):
        path = filedialog.askopenfilename(parent=self.root, title=self.cat('mods.add_zip'),
                                          filetypes=[(self.cat('mods.type_zip'), ('*.zip', '*.rar')),
                                                     (self.cat('mods.type_all'), '*')])
        if path:
            self.add_archive(path)

    def add_archive(self, path, top=None, after=None):
        """Reads the archive, shows its layout when it needs a look, then installs it as read; after() then."""
        def then(plan):
            if mod_layout.needs_confirm(plan) and not self.confirm_layout(plan):
                return after and after()

            def done(listing):
                self.show(listing)
                if after:
                    after()
            self.run_install(self.cat('mods.installing', name=Path(path).name),
                             lambda yes: (mods.add_archive(self.dest, path, plan=plan, replace=yes),
                                          self.reload_now())[1], done)

        def failed(error):
            if error.id != 'layout.several':
                return False
            choice = pick_dialog(self, error.params['tops'])
            if choice is not None:
                self.add_archive(path, choice, after)
            elif after:
                after()
            return True

        def work():
            mods.refuse_listed(self.entries, path)
            return mods.preview(self.dest, path, top)
        self.run(self.cat('mods.checking', name=Path(path).name), work, then, failed)

    def confirm_layout(self, plan):
        lines = '\n'.join(mod_layout.describe(plan, self.cat))
        return self.ask('mods.install', 'mods.confirm_layout' if plan.sure else 'mods.confirm_layout_unsure',
                        center=False, width=1100, lines=lines)

    def ask(self, yes, text='mods.confirm_download', /, safe=False, center=True, width=800, **params):
        return ui.ask(self.desk, self.cat(text, **params), self.cat(yes), self.cat('mods.cancel'), safe, center, width)

    def on_refresh(self):
        self.load()

    def on_page(self):
        e, _ = self.selected()
        if e and str(e.get('homepage', '')).startswith('https://'):
            webbrowser.open(e['homepage'])

    def reload_now(self):
        """The list after a change, on the worker thread (the library entries stay as they were)."""
        fresh, self.fresh = self.fresh, None   # an install read the list again (refetch)
        index = fresh or [self.bare(e) for e in self.entries
                          if e.get('url') or e.get('files') or e.get('parts') or mods.is_manual(e)
                          or 'wants' in e]   # one that needs a newer version has none of those
        return self.listed(index)

    def listed(self, index):
        """mods.status on the worker thread; the lines about mods put in the folder by hand go to the status line."""
        notes = []
        out = mods.status(self.dest, index, notes)
        if notes:
            self.results.put(('notes', notes))
        return out


def replace_dialog(owner, error):
    """Before an install replaces a folder that may be somebody's only copy (mods.AskReplace): True for Replace.
    Cancel has the cursor, and is what Escape does."""
    cat = owner.cat
    return ui.ask(owner.desk, cat('mods.ask_title') + '\n\n' + cat(error.id, **error.params) + '\n\n' + cat('mods.ask_kept', folder=os.path.join('mods', mods.KEPT)),
                  cat('mods.replace'), cat('mods.cancel'), safe=True, center=False, width=1000)


def manual_dialog(owner, entry, part=None):
    """How to get a mod whose site allows downloads only from its own page: the files to download there (each part
    of the entry, or the one part selected), a button that opens the page and one that picks the downloads.
    Returns the picked files' paths, or None."""
    cat = owner.cat
    parts = [p for p in mods.parts_of(entry) if part is None or p['mid'] == part['mid']]
    pages = [p.get('page') for p in parts if str(p.get('page') or '').startswith('https://')]
    site = mods.site_of(pages[0] if pages else entry.get('homepage'))

    def size(p):
        return size_text(cat, int(p['size']))
    if len(parts) == 1:
        text = cat('mods.manual_intro', name=entry['name'], site=site or '?',
                   file=parts[0].get('file') or parts[0]['name'], size=size(parts[0]))
    else:
        files = '\n'.join(cat('mods.manual_part_line', part=p['name'], file=p.get('file') or '', size=size(p))
                          for p in parts)
        text = cat('mods.manual_intro_parts', name=entry['name'], site=site or '?', files=files)

    def on_open():
        # the files of one Nexus mod share one page; open each distinct page once
        page = pages[0] if len(set(p.split('&file_id=')[0] for p in pages)) == 1 else None
        for url in ([page] if page else dict.fromkeys(pages)) or [entry.get('homepage') or '']:
            if url.startswith('https://'):
                webbrowser.open(url)

    def on_pick():
        kinds = sorted({'*' + Path(p.get('file') or '').suffix for p in mods.parts_of(entry)
                        if Path(p.get('file') or '').suffix} or {'*.zip', '*.rar'})
        paths = filedialog.askopenfilenames(parent=owner.root, title=cat('mods.manual_pick'),
                                            initialdir=str(Path.home() / 'Downloads'),
                                            filetypes=[(cat('mods.type_zip'), tuple(kinds)),
                                                       (cat('mods.type_all'), '*')])
        if paths:
            d.close(list(paths))
    d = ui.Dialog(owner.desk, text, width=1100, center=False)
    d.answer(cat('mods.manual_open'), command=on_open)
    d.answer(cat('mods.manual_pick' if len(parts) == 1 else 'mods.manual_pick_many'), command=on_pick)
    d.answer(cat('mods.cancel'))
    return d.run()


def long_list(d, count):
    """Where a dialog's rows go: straight into it, or into a scrolling list when there are many."""
    if count <= 6:
        return d.middle
    area = ui.Scroller(d.middle, d.desk, theme.DIALOG, lit=True, height=380)
    area.pack(fill='x')
    return area.inner


def parts_dialog(owner, entry):
    """Which parts of an entry to download (entries whose parts the manager downloads itself): part ids, or None."""
    cat, parts = owner.cat, entry['parts']
    d = ui.Dialog(owner.desk, cat('mods.parts_title', name=entry['name']) + '\n' + cat('mods.parts_pick'), width=1000)
    area, rows = long_list(d, len(parts)), []
    for p in parts:
        r = ui.ChoiceRow(area, d.desk, lit=True, share=.3)
        r.under = theme.DIALOG
        r.set(name=f"{p['name']} ({size_text(cat, int(p['size']))})",
              values=((True, cat('ui.on')), (False, cat('ui.off'))),
              key=not p['installed'] and not any(p['id'] in q.get('includes', ()) for q in parts))
        r.pack(fill='x', pady=(owner.look.px(8), 0))
        rows.append(r)
    d.answer(cat('mods.install'), command=lambda: d.close([p['id'] for p, r in zip(parts, rows) if r.key]))
    d.answer(cat('mods.cancel'))
    return d.run()


def pick_dialog(owner, tops):
    """Which of an archive's mod versions to install: the chosen folder, or None."""
    d = ui.Dialog(owner.desk, owner.cat('mods.pick_top'), width=1000)
    tops = list(tops)
    area, buttons = long_list(d, len(tops)), []
    for top in tops:
        b = ui.Button(area, d.desk, str(top), lambda t=top: d.close(t), under=theme.DIALOG, lit=True)
        b.pack(fill='x', pady=(owner.look.px(8), 0))
        buttons.append(b)
    d.answer(owner.cat('mods.cancel'))
    d.first = buttons[0] if buttons else d.first
    return d.run()
