"""The controls of XCX Setup's window, drawn in the F1 menu's Game style (installer/theme.py): group headings, rows,
choices with arrows, buttons, tabs, progress, key hints, questions over the dimmed window.

Each control paints itself from its attributes; set(name=value) changes them and repaints. One thing in the window has
the cursor (Desk.mark): the one with the keyboard focus, which keeps it while another window is in front."""
import tkinter as tk

from . import theme


class Desk:
    """The window as the controls see it: the cursor, the keys that move it, and the question that is open."""

    def __init__(self, root, look, on_mark=None):
        self.root, self.look, self.on_mark = root, look, on_mark
        self.at = None         # the control with the cursor
        self.dialog = None     # the open Dialog
        self.area = None       # the glass style's backdrop (theme.backdrop) at the window's size
        self.pictures = {}
        self.stamp = 0         # changes with the style and the backdrop: what was drawn before is out of date
        self.waiting = None
        self.cover = None      # the old picture over a change (still)
        self.queue = {}        # the controls to paint once Tk is idle (later)
        self.drawn = 0         # how many times a control was painted
        root.bind('<Configure>', lambda e: e.widget is root and self.resized(), add='+')
        for keys, step, rows in (('<Down>', 1, True), ('<Up>', -1, True), ('<Tab>', 1, False),
                                 ('<Shift-Tab>', -1, False), ('<ISO_Left_Tab>', -1, False)):
            try:
                root.bind(keys, lambda _e, s=step, r=rows: self.step(s, r))
            except tk.TclError:   # ISO_Left_Tab is X11's name for Shift+Tab
                pass
        root.bind('<FocusIn>', lambda e: self.mark(e.widget))
        root.bind('<Escape>', lambda _e: self.dialog and self.dialog.close())

    def items(self, rows=False):
        """The controls that can take the cursor now, in order; rows: without the buttons inside rows (Up and Down)."""
        out = []

        def walk(w):
            for c in w.winfo_children():
                if getattr(c, 'can_focus', None) and c.can_focus() and c.winfo_viewable():
                    if not (rows and getattr(c, 'in_row', False)):
                        out.append(c)
                walk(c)
        walk(self.dialog.win if self.dialog else self.root)
        return out

    def step(self, by, rows):
        items = self.items(rows)
        if items:
            at = self.at
            if rows and getattr(at, 'in_row', False):   # from a button in a row to the row's neighbour
                at = next((w for w in items if getattr(w, 'row', None) is at.master), at)
            i = items.index(at) + by if at in items else 0
            self.move_to(items[i % len(items)])
        return 'break'

    def move_to(self, widget):
        """The focus and the cursor; the cursor also when another program is in front (no focus event comes then)."""
        widget.focus_set()
        self.mark(widget)

    def mark(self, widget):
        # a focus event also reaches the areas around a control, which cannot take the cursor
        if not getattr(widget, 'can_focus', None) or not widget.can_focus() or (self.dialog and not str(widget).startswith(str(self.dialog.win))):
            return
        old, self.at = self.at, widget
        if old is not widget:
            for w, on in ((old, False), (widget, True)):
                shown = getattr(w, 'row', w)
                if shown is not None and shown.winfo_exists():
                    shown.set(cursor=on)
        area = widget
        while area is not None and not isinstance(area, Scroller):
            area = area.master
        if area:
            area.see(getattr(widget, 'row', widget))
        if self.on_mark and old is not widget:
            self.on_mark(widget)

    def still(self):
        """Call before a change to many controls: the window shows the old picture until all of it is done and drawn.
        It ends by itself, once Tk has handled the events the change causes."""
        if self.cover is None:
            self.cover = theme.Cover(self.root)
            self.again(8)

    def again(self, rounds):
        # a timer first: update_idletasks() in the middle of the change would run an idle call too early
        drawn = self.drawn
        self.root.after(1, lambda: self.root.after_idle(self.settle, drawn, rounds))

    def settle(self, drawn, rounds):
        """Lifts the cover once a round has drawn nothing: drawing can move controls, which draws others."""
        repaint(self.root)   # a control whose panel moved got no event of its own, but lies on another part of it
        self.cover.flush(self.root)
        if self.drawn != drawn and rounds:   # not for ever: a running setup always has something to draw
            self.again(rounds - 1)
        else:
            cover, self.cover = self.cover, None
            cover.lift()

    def later(self, widget):
        """Paints widget and what is in it, where that is out of date, once Tk is idle."""
        if not self.queue:
            self.root.after_idle(self.catch_up)
        self.queue[str(widget)] = widget

    def catch_up(self):
        queue, self.queue = self.queue, {}
        for w in [self.root] if str(self.root) in queue else queue.values():
            if w.winfo_exists():
                repaint(w)

    # ---- the backdrop ---------------------------------------------------------------------------------------------

    def resized(self):
        if self.look.glass and (self.area is None or self.area.shape[:2] !=
                                (self.root.winfo_height(), self.root.winfo_width())):
            if self.waiting:   # once the size stays, not at every step of a drag
                self.root.after_cancel(self.waiting)
            self.waiting = self.root.after(250, self.refresh)

    def restyle(self, style):
        """Switches to one of theme.STYLES."""
        self.look.style = style
        self.stamp += 1
        self.refresh()

    def refresh(self):
        """Fits the backdrop to the window and draws what is out of date on the shown page."""
        self.still()
        if self.waiting:
            self.root.after_cancel(self.waiting)
        self.waiting = None
        self.root.update_idletasks()
        w, h = self.root.winfo_width(), self.root.winfo_height()
        if self.look.glass and w > 1 and (self.area is None or self.area.shape[:2] != (h, w)):
            self.area = theme.backdrop(w, h, self.look.u)
            if self.area is None:
                self.look.style = theme.STYLES[0]
            self.pictures = {}
            self.stamp += 1
        repaint(self.root)

    def picture(self, widget, dimmed):
        """(image, x, y): what lies behind widget, and where the image starts in it; None in the flat style."""
        if self.area is None or not self.look.glass:
            return None
        base = widget
        while base is not self.root and not isinstance(base, Panel):
            base = base.master
        rx, ry = self.root.winfo_rootx(), self.root.winfo_rooty()
        x, y = base.winfo_rootx() - rx, base.winfo_rooty() - ry
        size = (x, y, base.winfo_width(), base.winfo_height()) if base is not self.root else None
        key = (size, dimmed)
        last = self.pictures.get(('last', base, dimmed))
        if last and self.area.shape[:2] != (self.root.winfo_height(), self.root.winfo_width()):
            # the window is being resized: the old picture stays until refresh() makes the new one
            found = last
        else:
            found = self.pictures.get(key)
        if found is None:
            area = self.area
            if size:
                area = area[max(0, y):y + size[3], max(0, x):x + size[2]]
                if not area.size:
                    return None
                area = theme.panel(area, self.look.px(18))
            found = self.pictures[key] = theme.photo(self.root, area, .28 if dimmed else 1)
        self.pictures['last', base, dimmed] = found
        return found, base.winfo_rootx() - widget.winfo_rootx(), base.winfo_rooty() - widget.winfo_rooty()

    def dim(self, on):
        self.still()
        self.look.dimmed = on
        repaint(self.root)


def repaint(w):
    """Draws w and what is in it where that changed. Pages that are not shown wait until they are."""
    if hasattr(w, 'paint'):
        getattr(w, 'renew', w.paint)()
    for c in w.winfo_children():
        if c.winfo_ismapped():
            repaint(c)


class Drawn(tk.Canvas):
    """A canvas that draws itself in draw(width, height)."""
    in_row = False
    lit = False       # part of an open question: never dimmed
    hovers = False    # looks different under the mouse; an area that does not must not redraw as the mouse crosses it

    def __init__(self, parent, desk, height, width=None, under=theme.BODY):
        look = desk.look
        super().__init__(parent, height=look.px(height), width=width or 1, borderwidth=0, highlightthickness=0)
        self.desk, self.look, self.under = desk, look, under
        self.cursor = self.hover = False
        self.enabled = True
        self.command = None
        self.painted = None    # what the drawing on it was made for (basis)
        self.bind('<Configure>', lambda _e: self.moved())
        if self.hovers:
            self.bind('<Enter>', lambda _e: self.set(hover=True))
            self.bind('<Leave>', lambda _e: self.set(hover=False))

    def moved(self):
        self.renew()
        if self.look.glass:   # what is inside gets no event, but lies on another part of the backdrop now
            self.desk.later(self.desk.root)

    def set(self, **kw):
        changed = {k: v for k, v in kw.items() if getattr(self, k, None) != v}
        if changed:
            self.__dict__.update(changed)
            self.changed(changed)
            self.stale()

    def stale(self):
        """Paints once Tk is idle: several changes in a row are one drawing."""
        self.painted = None
        self.desk.later(self)

    def changed(self, names):
        pass

    def c(self, color):
        return self.look.color(color, self.lit)

    def behind(self):
        return not self.lit and self.under == theme.BODY and self.desk.picture(self, self.look.dimmed) or None

    def basis(self):
        """Everything a drawing depends on besides the control's own values (set() makes it stale)."""
        return self.winfo_width(), self.winfo_height(), self.under, self.desk.stamp, self.look.dimmed, self.behind()

    def renew(self):
        """Paints only when the last drawing is out of date: a second one in a row is what flickers."""
        if self.basis() != self.painted:
            self.paint()

    def paint(self):
        w, h = self.winfo_width(), self.winfo_height()
        if w > 1:
            self.painted = self.basis()
            self.desk.drawn += 1
            behind = self.painted[-1]
            self.delete('all')
            color = self.c(self.under)
            if self['background'] != color:
                # Any configure() of a canvas asks for its width and height again. For one that holds other controls
                # those are 1: all of the layout would collapse and grow back on screen. So it asks for what it has.
                self.configure(background=color, width=self.winfo_reqwidth(), height=self.winfo_reqheight())
            if behind:
                self.create_image(behind[1], behind[2], anchor='nw', image=behind[0], tags='behind')
            self.draw(w, h)

    def draw(self, w, h):
        pass

    def can_focus(self):
        return False

    def pressable(self):
        """Mouse and keys run press(event) while the control is enabled."""
        self.bind('<Button-1>', lambda _e: self.enabled and self.desk.move_to(self))
        self.bind('<ButtonRelease-1>', self.released)
        for key in ('<Return>', '<KP_Enter>', '<space>'):
            self.bind(key, lambda _e: self.enabled and self.press(None))

    def released(self, e):
        if self.enabled and 0 <= e.x < self.winfo_width() and 0 <= e.y < self.winfo_height():
            self.press(e)

    def press(self, _event):
        if self.command:
            self.command()


class Box(Drawn):
    """An empty area that holds other controls; it takes the size they need."""

    def __init__(self, parent, desk, fill=theme.BODY, lit=False):
        super().__init__(parent, desk, 1, under=fill)
        self.configure(height=1)
        self.lit = lit


class Notice(Box):
    """A plate that stands out from the page: an amber bar and an exclamation mark at the left. Fill .inner, whose
    controls go on theme.NOTICE_PLATE."""

    def __init__(self, parent, desk):
        super().__init__(parent, desk)
        p = self.look.px
        self.inner = Box(self, desk, fill=theme.NOTICE_PLATE)
        self.inner.pack(fill='both', expand=True, padx=(p(78), p(22)), pady=p(14))

    def draw(self, w, h):
        p, amber = self.look.px, self.c(theme.NOTICE)
        self.look.plate(self, 0, 0, w, h, self.c(theme.NOTICE_PLATE))
        self.create_rectangle(0, 0 if self.look.game else p(10), p(6), h, width=0, fill=amber)
        side, left = p(38), p(23)
        top = (h - side) // 2
        self.look.plate(self, left, top, side, side, amber)
        self.create_text(left + side // 2, top + side // 2, text='!', font=self.look.fonts['text'],
                         fill=self.c(theme.CAP_TEXT))


class Panel(Box):
    """A part of a page. The glass style darkens the backdrop under it; the flat one shows no panel. Fill .inner."""

    def __init__(self, parent, desk):
        super().__init__(parent, desk)
        self.inner = Box(self, desk)
        self.inner.pack(fill='both', expand=True)

    def paint(self):
        pad = self.look.px(20) if self.look.glass else 0
        if str(self.inner.pack_info()['padx']) != str(pad):
            self.inner.pack_configure(padx=pad, pady=(self.look.px(4) if pad else 0, self.look.px(14) if pad else 0))
        super().paint()


class Words(Drawn):
    """Text that wraps at the width it is given and takes the height it needs."""

    def __init__(self, parent, desk, text='', tone=theme.TEXT, font='text', fill=theme.BODY, lit=False,
                 center=False):
        super().__init__(parent, desk, 1, under=fill)
        self.text, self.tone, self.font, self.lit, self.center = text, tone, font, lit, center
        self.settle(self.look.px(700))

    def settle(self, w):
        self.delete('all')
        if self.text:
            self.create_text(w // 2 if self.center else 0, 0, anchor='n' if self.center else 'nw', text=self.text,
                             width=w, font=self.look.fonts[self.font], fill=self.c(self.tone),
                             justify='center' if self.center else 'left', tags='words')
        box = self.bbox('words')
        height = box[3] if box else 1
        if int(self['height']) != height:
            self.configure(height=height)

    def changed(self, names):
        if 'text' in names and self.winfo_width() > 1:
            self.settle(self.winfo_width())

    def draw(self, w, h):
        behind = self.find_withtag('behind')
        picture = (self.itemcget(behind[0], 'image'), *self.coords(behind[0])) if behind else None
        self.settle(w)
        if picture:
            self.create_image(picture[1], picture[2], anchor='nw', image=picture[0], tags='behind')
            self.tag_lower('behind')


class Button(Drawn):
    hovers = True

    def __init__(self, parent, desk, text='', command=None, in_row=False, under=theme.BODY, lit=False):
        super().__init__(parent, desk, 36 if in_row else 44, under=under)
        self.in_row, self.lit = in_row, lit
        self.text, self.command = text, command
        self.changed({'text': text})
        self.pressable()

    def changed(self, names):
        if 'text' in names:
            font = self.look.fonts['button' if self.in_row else 'text']
            self.configure(width=font.measure(self.text) + 2 * self.look.px(16 if self.in_row else 26))

    def can_focus(self):
        return self.enabled

    def draw(self, w, h):
        on = self.cursor and self.enabled
        fill = theme.CURSOR if on else theme.PLATE_HOVER if self.hover and self.enabled else \
            theme.TITLE_TAB if self.in_row and self.enabled else theme.PLATE
        self.look.plate(self, 0, 0, w, h, self.c(fill), rim=self.c(theme.RIM) if on else None)
        if self.look.game and not on and not self.in_row and not self.lit:
            # outside a question the game's plain words would not read as buttons: its thin cell frame
            self.create_rectangle(0, 0, w - 1, h - 1, outline=self.c(theme.TITLE_TAB if self.enabled else theme.HAIRLINE))
        text, font = self.look.fit(self.text, 'button' if self.in_row else 'text', w - self.look.px(16))
        self.create_text(w // 2, h // 2, text=text, font=font,
                         fill=self.c(theme.TEXT if self.enabled else theme.DISABLED))


class Row(Drawn):
    """A slate plate: a name, an optional second line, a word of state and small buttons at the right."""
    hovers = True
    HEIGHT, TALL = 50, 64

    def __init__(self, parent, desk, name='', tall=False, help=None, lit=False):
        super().__init__(parent, desk, self.TALL if tall else self.HEIGHT)
        self.name, self.tall, self.help, self.lit = name, tall, help, lit
        self.sub, self.state, self.tone = '', '', theme.DIM
        self.sub_end = False   # a second line too long shows its end (a path)
        self.selected = False
        self.indent = 0
        self.buttons = []

    def button(self, text, command):
        b = Button(self, self.desk, text, command, in_row=True, under=theme.PLATE, lit=self.lit)
        self.buttons.append(b)
        return b

    def fill_color(self):
        return theme.CURSOR if self.cursor else theme.PLATE_HOVER if self.hover or self.selected else theme.PLATE

    def draw(self, w, h):
        p = self.look.px
        left = p(self.indent)
        fill = self.fill_color()
        self.look.plate(self, left, 0, w - left, h, self.c(fill),
                        rim=self.c(theme.RIM) if self.cursor else None)
        right = w - p(16)
        for b in reversed(self.buttons):
            b.set(under=fill)
            b.place(x=right, y=h // 2, anchor='e')
            right -= b.winfo_reqwidth() + p(10)
        if self.state:
            room = (right - left) // 2 if self.tall else right - left - p(60)
            text, font = self.look.fit(self.state, 'small', room)
            self.create_text(right, h // 2, anchor='e', text=text, font=font,
                             fill=self.c(self.tone if self.enabled else theme.DISABLED))
            right -= font.measure(text) + p(14)
        self.draw_name(left + p(16), max(right, left + p(80)), h, fill)

    def second(self, h):
        """The middle of the second line; higher in the game style, whose cursor has a thicker edge inside the row."""
        return round(h * (.70 if self.look.game else .74))

    def draw_name(self, left, right, h, _fill):
        text, font = self.look.fit(self.name, 'text', right - left)
        color = self.c(theme.TEXT if self.enabled else theme.DISABLED)
        if not self.tall:
            self.create_text(left, h // 2, anchor='w', text=text, font=font, fill=color)
            return
        self.create_text(left, round(h * (.25 if self.look.game else .31)), anchor='w', text=text, font=font, fill=color)
        if self.sub:
            text, font = self.look.fit(self.sub, 'small', right - left, self.sub_end)
            self.create_text(left, self.second(h), anchor='w', text=text, font=font,
                             fill=self.c(theme.DIM if self.enabled else theme.DISABLED))


class FileRow(Row):
    """A file or folder: the path is the second line and can be typed or pasted there."""

    def __init__(self, parent, desk, variable, help=None):
        super().__init__(parent, desk, tall=True, help=help)
        look = self.look
        self.hint = ''   # shown in place of an empty path
        self.entry = tk.Entry(self, textvariable=variable, font=look.fonts['small'], borderwidth=0,
                              highlightthickness=0, relief='flat', insertofftime=0)   # no blinking line
        self.entry.row, self.entry.can_focus = self, lambda: True
        self.empty = tk.Label(self, font=look.fonts['small'], borderwidth=0, padx=0, pady=0, anchor='w')
        self.variable = variable
        variable.trace_add('write', lambda *_: self.stale())
        self.bind('<Button-1>', lambda _e: desk.move_to(self.entry))
        self.empty.bind('<Button-1>', lambda _e: desk.move_to(self.entry))
        for key in ('<Return>', '<KP_Enter>'):
            self.entry.bind(key, lambda _e: self.buttons and self.buttons[0].press(None))

    def draw_name(self, left, right, h, fill):
        super().draw_name(left, right, h, fill)
        text, bg = self.c(theme.TEXT if self.cursor else theme.DIM), self.c(fill)
        self.entry.configure(background=bg, foreground=text,
                             # an empty path has no text cursor: it would be a line in front of the hint
                             insertbackground=self.c(theme.TEXT) if self.variable.get() else bg,
                             selectbackground=self.c(theme.PILL), selectforeground=self.c(theme.TEXT))
        self.entry.place(x=left - 1, y=self.second(h), anchor='w', width=right - left)
        if not self.cursor:   # a path too long shows its end, which tells folders apart
            self.after_idle(lambda: self.entry.winfo_exists() and self.entry.xview_moveto(1))
        if self.variable.get():
            self.empty.place_forget()
        else:
            hint, font = self.look.fit(self.hint, 'small', right - left - 6)
            self.empty.configure(background=bg, foreground=self.c(theme.DIM), text=hint, font=font)
            self.empty.place(x=left, y=self.second(h), anchor='w')
            self.empty.lift()


class ChoiceRow(Row):
    """A choice: arrow, value, arrow. values are (key, text) pairs; command(key) runs when the player changes it."""

    def __init__(self, parent, desk, command=None, help=None, lit=False, share=.56):
        super().__init__(parent, desk, help=help, lit=lit)
        self.values, self.key, self.command, self.share = (), None, command, share
        self.pressable()
        self.bind('<Left>', lambda _e: self.turn(-1))
        self.bind('<Right>', lambda _e: self.turn(1))

    def can_focus(self):
        return self.enabled

    def turn(self, by):
        keys = [k for k, _ in self.values]
        if self.enabled and keys:
            key = keys[(keys.index(self.key) + by) % len(keys)] if self.key in keys else keys[0]
            self.set(key=key)
            if self.command:
                self.command(key)
        return 'break'

    def press(self, event):
        """The value's left half goes back, its right half and Enter go on; a click on the name only takes the cursor."""
        if event is None:
            self.turn(1)
        elif event.x >= self.value_left:
            self.turn(1 if event.x > (self.value_left + self.winfo_width()) / 2 else -1)

    def draw_name(self, left, right, h, fill):
        p = self.look.px
        w = self.winfo_width()
        self.value_left = start = w - round((w - left) * self.share)
        color = theme.DISABLED if not self.enabled else theme.RIM if self.cursor else theme.LABEL
        self.look.arrow(self, start + p(14), h // 2, 'left', self.c(color))
        self.look.arrow(self, right - p(8), h // 2, 'right', self.c(color))
        text, font = self.look.fit(dict(self.values).get(self.key, ''), 'text', right - start - p(60))
        self.create_text((start + p(14) + right - p(8)) // 2, h // 2, text=text, font=font,
                         fill=self.c(theme.TEXT if self.enabled else theme.DISABLED))
        super().draw_name(left, start - p(8), h, fill)


class ListRow(Row):
    """A row of a list: it can be picked, and opened when it has rows under it (opened is None when it has none)."""

    def __init__(self, parent, desk, on_pick, on_open=None, lit=False, tall=True, on_enter=None):
        """on_enter: what Enter does instead of a click's work; it returns False when there was nothing to do."""
        super().__init__(parent, desk, tall=tall, lit=lit)
        self.opened, self.on_pick, self.on_open, self.on_enter = None, on_pick, on_open, on_enter
        self.pressable()
        self.bind('<Left>', lambda _e: self.open(False))
        self.bind('<Right>', lambda _e: self.open(True))

    def can_focus(self):
        return True

    def open(self, on):
        if self.opened is not None and self.opened != on:
            self.on_open(on)

    def press(self, event):
        if event is None and self.on_enter and self.on_enter():
            return
        if self.opened is not None:
            self.open(not self.opened)
        elif event is None:
            self.on_pick()

    def draw_name(self, left, right, h, fill):
        p = self.look.px
        if self.opened is not None:
            self.look.arrow(self, left + p(8), h // 2, 'down' if self.opened else 'right', self.c(theme.LABEL))
            left += p(32)
        super().draw_name(left, right, h, fill)


class Group(Drawn):
    """A group heading: a teal mark, the name and a thin line to the end; note: a dim word at the right."""

    def __init__(self, parent, desk, text='', note=''):
        super().__init__(parent, desk, 44)
        self.text, self.note = text, note

    def draw(self, w, h):
        p = self.look.px
        y = h // 2
        if self.look.game:   # a header band, as over each section of a game window
            top, end = p(4), h - p(6)
            y = (top + end) // 2
            self.create_rectangle(0, top, w, end, width=0, fill=self.c(theme.TITLE_TAB))
            text, font = self.look.fit(self.text, 'text', w - p(130))
            self.create_text(p(12), y, anchor='w', text=text, font=font, fill=self.c(theme.TEXT))
            if self.note:
                self.create_text(w - p(12), y, anchor='e', text=self.note, font=self.look.fonts['small'],
                                 fill=self.c(theme.TEXT))
            else:
                self.look.marks(self, w - p(8), end, self.c('#66758a'))
            return
        self.create_rectangle(0, y - p(4), p(22), y - p(4) + p(7), width=0, fill=self.c(theme.PILL))
        text, font = self.look.fit(self.text, 'text', w - p(60))
        self.create_text(p(34), y, anchor='w', text=text, font=font, fill=self.c(theme.LABEL))
        start = p(34) + font.measure(text) + p(12)
        if self.note:
            note, small = self.look.fit(self.note, 'small', w - start - p(60))
            self.create_text(w, y, anchor='e', text=note, font=small, fill=self.c(theme.DIM))
            w -= small.measure(note) + p(12)
        if w > start:
            self.create_rectangle(start, y, w, y + 1, width=0, fill=self.c(theme.HAIRLINE))


class Line(Drawn):
    def __init__(self, parent, desk, color=theme.HAIRLINE, upright=False):
        super().__init__(parent, desk, 1)
        self.color = color
        self.configure(**({'width': 1} if upright else {'height': 1}))

    def paint(self):
        self.painted = self.basis()
        if self['background'] != self.c(self.color):
            self.configure(background=self.c(self.color))


class Title(Drawn):
    """The slanted title tab with the line under it."""

    def __init__(self, parent, desk):
        super().__init__(parent, desk, 48)
        self.text = ''
        self.version = ''
        self.side = 0   # px the version and the language words take at the right

    def draw(self, w, h):
        p, look = self.look.px, self.look
        h -= 1
        font = look.fonts['text']
        if look.game:   # a band over the full width with a small raised tab at its left
            band, step = self.c(theme.TITLE_TAB), p(5)
            self.create_rectangle(0, step, w, h + 1, width=0, fill=band)
            self.create_polygon(0, 0, p(190), 0, p(190) + step, step, 0, step, fill=band)
            self.create_text(p(14), (h + step) // 2, anchor='w', text=self.text, font=font, fill=self.c(theme.TEXT))
            self.create_text(w - p(24), (h + step) // 2, anchor='e', text=self.version, font=look.fonts['small'],
                             fill=self.c(theme.ON_BAND))
            look.marks(self, w - self.side - p(16), h, self.c('#66758a'))
            return
        end = p(26) + font.measure(self.text) + p(20)
        tab = self.c(theme.TITLE_TAB)
        self.create_rectangle(0, 0, end, h, width=0, fill=tab)
        look.slant(self, end, h, p(26), tab, 'left')
        self.create_text(p(26), h // 2, anchor='w', text=self.text, font=font, fill=self.c(theme.TEXT))
        for i in range(3):
            look.ring(self, end + p(46) + i * p(16), h // 2, self.c(theme.mix(theme.LABEL, .45, theme.BODY)))
        self.create_text(w - p(24), h // 2, anchor='e', text=self.version, font=look.fonts['small'],
                         fill=self.c(theme.DIM))
        self.create_rectangle(0, h, w, h + 1, width=0, fill=self.c(theme.RULE))


class Word(Drawn):
    """A word that can be picked, with a line under it while it is on (the window's languages)."""
    hovers = True

    def __init__(self, parent, desk, text, command):
        super().__init__(parent, desk, 34, width=desk.look.fonts['small'].measure(text) + 2 * desk.look.px(8))
        self.text, self.command, self.on = text, command, False
        self.pressable()

    def changed(self, names):
        if 'text' in names:
            self.configure(width=self.look.fonts['small'].measure(self.text) + 2 * self.look.px(8))

    def can_focus(self):
        return True

    def draw(self, w, h):
        if self.cursor:
            self.look.plate(self, 0, 0, w, h, self.c(theme.CURSOR), cut=6, rim=self.c(theme.RIM))
        self.create_text(w // 2, h // 2, text=self.text, font=self.look.fonts['small'],
                         fill=self.c(theme.TEXT if self.on or self.hover or self.cursor else
                                     theme.ON_BAND if self.under == theme.TITLE_TAB else theme.DIM))
        if self.on and not self.cursor:
            self.create_rectangle(self.look.px(6), h - 2, w - self.look.px(6), h, width=0, fill=self.c(theme.LABEL))


class Tab(Drawn):
    """One tab of the band; the open one is a slanted teal plate with a cyan underline. A tab that is not available yet
    is gray; denied() runs when it is pressed."""
    hovers = True

    def __init__(self, parent, desk, command, denied=None):
        super().__init__(parent, desk, 44, under=theme.BAND)
        self.text, self.on = '', False
        self.command, self.denied = command, denied
        self.pressable()
        self.bind('<ButtonRelease-1>', lambda e: self.released(e) if self.enabled else self.denied and self.denied())

    def can_focus(self):
        return self.enabled

    def draw(self, w, h):
        look, s = self.look, self.look.px(18)
        if self.on or self.cursor:
            fill = self.c(theme.CURSOR if self.cursor else theme.TAB_ON)
            foot = (look.px(5 if self.cursor else 3), self.c(theme.RIM))
            self.create_rectangle(s, 0, w - s, h, width=0, fill=fill)
            self.create_rectangle(s, h - foot[0], w - s, h, width=0, fill=foot[1])
            look.slant(self, 0, h, s, fill, 'right', foot)
            look.slant(self, w - s, h, s, fill, 'left', foot)
        text, font = look.fit(self.text, 'tab', w - 2 * s)
        color = theme.DISABLED if not self.enabled else theme.TEXT if self.on or self.hover or self.cursor \
            else theme.TAB_TEXT
        self.create_text(w // 2, h // 2, text=text, font=font, fill=self.c(color))


class Progress(Drawn):
    """A plate that fills, with the text on it; share None: the size is not known, so it stays empty."""

    def __init__(self, parent, desk):
        super().__init__(parent, desk, 48)
        self.text, self.share = '', None

    def draw(self, w, h):
        self.create_rectangle(0, 0, w, h, width=0, fill=self.c(theme.PLATE))
        if self.share:
            self.create_rectangle(0, 0, round(w * self.share), h, width=0, fill=self.c(theme.PILL))
        if self.look.game:   # its plate has the window's color
            self.create_rectangle(0, 0, w - 1, h - 1, outline=self.c(theme.TITLE_TAB))
        text, font = self.look.fit(self.text, 'text', w - self.look.px(24))
        self.create_text(w // 2, h // 2, text=text, font=font, fill=self.c(theme.TEXT))


class Hint(Drawn):
    """Key caps and what they do. keys: words, or left, right, up, down for an arrow."""

    def __init__(self, parent, desk, keys):
        super().__init__(parent, desk, 44)
        self.keys_shown, self.text = keys, ''

    def cap_width(self, key):
        p = self.look.px
        return p(31) if key in ('left', 'right', 'up', 'down') else \
            max(p(31), self.look.fonts['cap'].measure(key) + 2 * p(8))

    def changed(self, names):
        if 'text' in names:
            p = self.look.px
            self.configure(width=sum(self.cap_width(k) + p(6) for k in self.keys_shown) + p(4)
                           + self.look.fonts['button'].measure(self.text))

    def draw(self, w, h):
        p, x, ch = self.look.px, 0, self.look.px(28)
        for key in self.keys_shown:
            cw = self.cap_width(key)
            self.look.cap(self, x, (h - ch) // 2, cw, ch, self.c(theme.CAP))
            if key in ('left', 'right', 'up', 'down'):
                self.look.arrow(self, x + cw / 2, h / 2, key, self.c(theme.CAP_TEXT), 9, 13)
            else:
                self.create_text(x + cw // 2, h // 2, text=key, font=self.look.fonts['cap'],
                                 fill=self.c(theme.CAP_TEXT))
            x += cw + p(6)
        self.create_text(x + p(4), h // 2, anchor='w', text=self.text, font=self.look.fonts['button'],
                         fill=self.c(theme.TEXT))


class Bar(Drawn):
    """A flat scroll bar for a widget with yview; it draws nothing while everything fits."""
    hovers = True

    def __init__(self, parent, desk, target):
        super().__init__(parent, desk, 10, width=desk.look.px(14))
        self.target, self.span = target, (0.0, 1.0)
        self.bind('<Button-1>', self.jump)
        self.bind('<B1-Motion>', self.jump)

    def put(self, first, last):
        self.set(span=(float(first), float(last)))

    def jump(self, e):
        first, last = self.span
        self.target.yview_moveto(e.y / max(1, self.winfo_height()) - (last - first) / 2)

    def draw(self, w, h):
        first, last = self.span
        if last - first < 1:
            self.create_rectangle(0, 0, w, h, width=0, fill=self.c(theme.BAND))
            self.create_rectangle(0, round(h * first), w, round(h * last), width=0,
                                  fill=self.c(theme.PLATE_HOVER if self.hover else theme.TITLE_TAB))


class Log(tk.Text):
    """Text to read and copy, in the window's colours."""

    def __init__(self, parent, desk, **kw):
        super().__init__(parent, **kw)
        self.look = desk.look
        self.follow = True   # new lines are scrolled to, until the player scrolls away from the end
        self.bind('<Configure>', lambda _e: self.follow and self.see('end'))   # the result's text makes it shorter
        for event in ('<MouseWheel>', '<Button-4>', '<Button-5>', '<KeyPress>', '<B1-Motion>', '<ButtonRelease-1>'):
            self.bind(event, lambda _e: self.after_idle(self.scrolled), add='+')   # after Tk itself has scrolled
        self.paint()

    def add(self, text):
        self.insert('end', text)
        if self.follow:
            self.see('end')

    def scrolled(self):
        """The player scrolled."""
        self.follow = self.yview()[1] >= 1

    def yview_moveto(self, fraction):
        super().yview_moveto(fraction)
        self.scrolled()

    def yview_scroll(self, number, what):
        super().yview_scroll(number, what)
        self.scrolled()

    def paint(self):
        c = self.look.color
        self.configure(background=c(theme.LOG), foreground=c(theme.DIM), selectbackground=c(theme.PILL),
                       selectforeground=c(theme.TEXT))


class Scroller(Box):
    """A column that scrolls: put the content in .inner."""

    def __init__(self, parent, desk, fill=theme.BODY, lit=False, height=100):
        super().__init__(parent, desk, fill, lit)
        self.at = None
        self.view = tk.Canvas(self, borderwidth=0, highlightthickness=0, width=1, height=desk.look.px(height),
                              yscrollincrement=desk.look.px(20))
        self.bar = Bar(self, desk, self.view)
        self.bar.lit, self.bar.under = lit, fill
        self.bar.pack(side='right', fill='y', padx=(desk.look.px(8), 0))
        self.view.pack(side='left', fill='both', expand=True)
        self.inner = Box(self.view, desk, fill, lit)
        self.view.create_window(0, 0, anchor='nw', window=self.inner, tags='inner')
        self.view.configure(yscrollcommand=self.scrolled)
        self.view.bind('<Configure>', lambda e: self.view.itemconfigure('inner', width=e.width))
        self.inner.bind('<Configure>', lambda _e: self.resized())
        root = desk.root   # the wheel goes to the scroller under the mouse
        for event, by in (('<MouseWheel>', None), ('<Button-4>', -3), ('<Button-5>', 3)):
            root.bind(event, lambda e, n=by: self.wheel(e, n), add='+')

    def scrolled(self, first, last):
        self.bar.put(first, last)
        if self.look.glass and self.at not in (None, first):   # the backdrop stays while the content moves over it
            self.desk.still()
            self.after_idle(lambda: self.winfo_exists() and repaint(self.inner))
        self.at = first
        self.paint_view()

    def resized(self):
        self.view.configure(scrollregion=(0, 0, 1, self.inner.winfo_reqheight()))
        self.paint_view()

    def wheel(self, e, by):
        if self.winfo_exists() and self.winfo_viewable() and str(e.widget).startswith(str(self)) \
                and self.bar.span != (0.0, 1.0):
            self.view.yview_scroll(by or (-3 if e.delta > 0 else 3), 'units')

    def see(self, w):
        """Scrolls just enough to show w, a widget in .inner."""
        self.update_idletasks()
        total, height = self.inner.winfo_reqheight(), self.view.winfo_height()
        if not w.winfo_ismapped() or total <= height:
            return
        top = w.winfo_rooty() - self.inner.winfo_rooty()
        at = self.view.canvasy(0)
        if top < at:
            self.view.yview_moveto(top / total)
        elif top + w.winfo_height() > at + height:
            self.view.yview_moveto((top + w.winfo_height() - height + self.look.px(20)) / total)

    def paint(self):
        super().paint()
        if hasattr(self, 'inner'):
            self.view.configure(background=self.c(self.under))
            self.paint_view()

    def paint_view(self):
        """The backdrop where the content is shorter than the view; it does not scroll."""
        self.view.delete('behind')
        behind = not self.lit and self.under == theme.BODY and self.desk.picture(self.view, self.look.dimmed)
        if behind:
            self.view.create_image(self.view.canvasx(0) + behind[1], self.view.canvasy(0) + behind[2], anchor='nw',
                                   image=behind[0], tags='behind')
            self.view.tag_lower('behind')


class Dialog:
    """A question over the dimmed window. Fill .body, add answers with answer(), then run() returns what was picked;
    Escape and closing the window give None. It is part of the window, so nothing can be behind it."""

    def __init__(self, desk, text, width=720, center=True):
        self.desk, self.look = desk, desk.look
        desk.still()
        self.result = None
        self.before = desk.at
        self.width = self.look.px(width)
        self.win = Drawn(desk.root, desk, 100)
        self.win.draw = self.draw_window
        self.body = Box(self.win, desk, theme.DIALOG, lit=True)
        pad = self.look.px(34)
        self.body.place(x=pad, y=pad, width=self.width - 2 * pad)
        self.words = Words(self.body, desk, text, fill=theme.DIALOG, lit=True, center=center)
        self.words.settle(self.width - 2 * pad)
        self.words.pack(fill='x')
        self.middle = Box(self.body, desk, theme.DIALOG, lit=True)
        self.middle.pack(fill='x')
        self.answers = Box(self.body, desk, theme.DIALOG, lit=True)
        self.answers.pack(side='bottom', fill='x')
        line = Line(self.answers, desk)
        line.lit = True
        line.paint()
        line.pack(fill='x', pady=self.look.px(24))
        self.first = None
        self.done = tk.BooleanVar(desk.root, False)

    def draw_window(self, w, h):
        if self.look.game:
            self.look.frame(self.win, w, h)
        else:
            self.look.plate(self.win, 0, 0, w, h, self.look.color(theme.DIALOG, True), cut=18)

    def answer(self, text, value=None, command=None, first=False):
        """A button that ends the question with value, or runs command and leaves it open."""
        b = Button(self.answers, self.desk, text, command or (lambda: self.close(value)), under=theme.DIALOG, lit=True)
        b.pack(pady=(0, self.look.px(8)))
        b.configure(width=max(b.winfo_reqwidth(), round(self.width * .55)))
        if first or self.first is None:
            self.first = b
        return b

    def close(self, value=None):
        self.result = value
        self.done.set(True)

    def run(self):
        desk = self.desk
        outer, desk.dialog = desk.dialog, self
        pad = self.look.px(34)
        self.win.place(relx=.5, rely=.5, anchor='center', width=self.width)
        desk.root.update_idletasks()
        over = self.body.winfo_reqheight() + 2 * pad - desk.root.winfo_height()
        if over > 0:   # a long text scrolls, so the answers stay on screen
            old = self.words
            area = Scroller(self.body, desk, theme.DIALOG, lit=True)
            area.view.configure(height=max(self.look.px(80), old.winfo_reqheight() - over))
            area.pack(fill='x', before=old)
            self.words = Words(area.inner, desk, old.text, fill=theme.DIALOG, lit=True, center=old.center)
            self.words.pack(fill='x')
            old.destroy()
            desk.root.update_idletasks()
        self.win.place_configure(height=min(self.body.winfo_reqheight() + 2 * pad, desk.root.winfo_height()))
        desk.dim(True)
        desk.root.update_idletasks()
        desk.move_to(self.first)
        try:
            self.win.grab_set()
        except tk.TclError:   # the window is not on screen yet, or hidden
            pass
        try:
            desk.root.wait_variable(self.done)
        finally:
            desk.dialog = outer
            self.win.grab_release()
            self.win.destroy()
            desk.at = None
            desk.dim(outer is not None)
            back = self.before
            if back is not None and back.winfo_exists() and back.can_focus() and back.winfo_viewable():
                desk.move_to(back)
        return self.result


def say(desk, text, ok):
    d = Dialog(desk, text)
    d.answer(ok)
    d.run()


def ask(desk, text, yes, no, safe=False, center=True, width=720):
    """True for yes. safe: the question is about losing something, so no comes first and has the cursor."""
    d = Dialog(desk, text, width, center)
    for label, value in ((no, False), (yes, True)) if safe else ((yes, True), (no, False)):
        d.answer(label, value)
    return bool(d.run())
