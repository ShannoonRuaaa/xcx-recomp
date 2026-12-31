"""The look of XCX Setup: the F1 menu's Game style (runtime/ui/menu_look.h, docs/menu-style.md) as colours, sizes and
shapes for Tk canvases. installer/widgets.py draws the controls with it.

Sizes are in units, 1 unit = 1 px in a 1080-line window, and follow one scale (Look.u). Every shape is a flat fill; the
top-left and bottom-right corners of plates are cut at 45 degrees. Tk's canvas does not smooth slanted edges, so those
come from small images computed here (Look.image), which works in Tk 8.6 and 9 without another package.

Three styles share every control. 'game' follows the game's own menus: slate header bands, rows without plates, and a
glowing cyan cursor whose corners stick out. 'f1' is the F1 menu's slate plates with cut corners. 'glass' lays soft light and rings behind the same
controls (backdrop) and darkens it under the panels. The backdrop needs numpy, which the release has for the lifter;
without it the window takes the F1 menu's style."""
import ctypes
import ctypes.util
import os
import struct
import tkinter as tk
import zlib
from tkinter import font as tkfont

STYLES = ('f1', 'game', 'glass')   # the first is the default
SCALE = 0.64   # of a unit at 96 dpi: text of about 17 px


def mix(over, alpha, base):
    """The solid colour of over with alpha on base; all as '#rrggbb'."""
    a, b = (tuple(int(c[i:i + 2], 16) for i in (1, 3, 5)) for c in (over, base))
    return '#%02x%02x%02x' % tuple(round(x * alpha + y * (1 - alpha)) for x, y in zip(a, b))


# runtime/ui/menu_look.h; the translucent ones as they come out on the body
BODY = '#0f121a'
LABEL = '#7edbe5'        # group names, arrows
TITLE_TAB = '#343f50'
RULE = mix(LABEL, 0.55, BODY)
HAIRLINE = mix(LABEL, 0.27, BODY)
RIM = '#2df7fb'          # the cursor's edge and the open tab's underline, nothing else
CURSOR = '#104a52'
PLATE = mix('#2e3848', 0.6, BODY)
PLATE_HOVER = mix('#3c4a5e', 0.78, BODY)
BAND = mix('#1e2838', 0.7, BODY)
TAB_ON = '#206470'
TAB_TEXT = '#aab6c2'
PILL = '#207880'         # the mark before a group name, progress
TEXT = '#ecf0f4'
DIM = '#8c9ead'
DISABLED = '#606774'
CAP, CAP_TEXT = '#eceef1', '#1a1d22'
GOOD = '#60d696'
CAUTION = '#eda09f'
NOTICE = '#f2b950'        # a notice over a page: its bar, mark and heading
NOTICE_PLATE = mix(NOTICE, 0.15, BODY)
DIALOG = '#141922'
ON_BAND = '#c6d0db'      # a quiet word on a slate band
LOG = '#0a0e14'

# the glass style's own tones for the same parts: the blue of the game's ground gear screens in place of the slate
GLASS = {BODY: '#0e1624', LABEL: '#8ad4f5', TITLE_TAB: '#23405c', RULE: '#4a86a8', HAIRLINE: '#2b4a66',
         RIM: '#58f4ff', CURSOR: '#165672', PLATE: '#172438', PLATE_HOVER: '#213450', BAND: '#121d2e',
         TAB_ON: '#1a77a3', TAB_TEXT: '#a9bfd6', PILL: '#1b81b0', TEXT: '#eef6ff', DIM: '#95b0ca',
         DISABLED: '#5f7690', GOOD: '#52e39a', CAUTION: '#f5a9a0', DIALOG: '#111b2b', LOG: '#0a111d'}

# the game style: the game's palette. A row has no plate there, so PLATE is the window body's color
GAME = {BODY: '#0e0f17', TITLE_TAB: '#4f5e73', RULE: '#4f5e73', HAIRLINE: '#2b323e', RIM: '#2cffff', CURSOR: '#10454b',
        PLATE: '#0e0f17', PLATE_HOVER: '#1b222d', BAND: '#12151e', TAB_ON: '#1b6d74', TEXT: '#eaf4fb', DISABLED: '#606774',
        DIALOG: '#0e0f17', LOG: '#08090f'}
PALETTES = {'game': GAME, 'f1': {}, 'glass': GLASS}


def dpi_aware():
    """Windows: draw at the monitor's real pixels instead of a stretched, blurred window. Call before tk.Tk()."""
    if os.name == 'nt':
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except (OSError, AttributeError):
            pass


def load_font(path):
    """Makes the font file usable by this process only. Call before tk.Tk(); False when it did not work."""
    if not path.is_file():
        return False
    try:
        if os.name == 'nt':
            return bool(ctypes.windll.gdi32.AddFontResourceExW(str(path), 0x10, None))   # FR_PRIVATE
        lib = ctypes.CDLL(ctypes.util.find_library('fontconfig') or 'libfontconfig.so.1')
        lib.FcConfigAppFontAddFile.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        return bool(lib.FcConfigAppFontAddFile(None, os.fsencode(path)))
    except (OSError, AttributeError):
        return False


def png(w, h, rgba):
    """RGBA bytes as a PNG, the one format with transparency that Tk reads from memory."""
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    rows = b''.join(b'\0' + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows, 1)) + chunk(b'IEND', b''))


def backdrop(w, h, u):
    """The glass style's background as an h x w x 3 float array: a dark slope, blue light from the top corners, a warm
    one from below, thin rings. None without numpy."""
    try:
        import numpy as np
    except ImportError:
        return None
    f32 = np.float32
    # the slopes change by less than a level over 4 pixels: computed for every fourth one, then spread
    fy, fx = (np.arange(2, n + 4, 4, dtype=f32) / n for n in (h, w))
    fy, fx = fy[:, None], fx[None, :]
    slope = np.clip(fx * .35 + fy * .75, 0, 1)[..., None]
    a, b, c = (np.array(v, f32) for v in ((10, 16, 27), (15, 26, 43), (9, 14, 24)))
    out = np.where(slope < .52, a + (b - a) * slope / .52, b + (c - b) * (slope - .52) / .48)
    for cx, cy, rx, ry, color, strength in ((.08, .04, .39, .39, (36, 142, 200), .42),
                                            (.96, .12, .31, .37, (60, 180, 225), .27),
                                            (.82, 1.04, .31, .30, (232, 125, 53), .20)):
        far = np.sqrt(((fx - cx) / rx) ** 2 + ((fy - cy) / ry) ** 2)
        out += (np.array(color, f32) - out) * (np.clip(1 - far, 0, 1) * strength)[..., None]
    out = out.astype(f32).repeat(4, 0)[:h].repeat(4, 1)[:, :w]
    k = u / SCALE
    y, x = np.arange(h, dtype=f32)[:, None], np.arange(w, dtype=f32)[None, :]
    for cx, cy, rings in ((w - 170 * k, 90 * k, ((190, (126, 219, 229), .20, False), (276, (126, 219, 229), .13, True),
                                                 (380, (126, 219, 229), .08, False))),
                          (120 * k, h - 60 * k, ((170, (232, 125, 53), .18, False),))):
        far = np.sqrt((x - f32(cx)) ** 2 + (y - f32(cy)) ** 2)
        for r, color, strength, dashed in rings:
            at = np.nonzero(np.abs(far - f32(r * k)) < 1.2)   # only the ring's own pixels
            line = (1.2 - np.abs(far[at] - r * k)).clip(0, 1) * strength
            if dashed:
                line = line * ((np.arctan2(at[0] - cy, at[1] - cx) * r / 14) % 1 < .45)
            out[at] += (np.array(color, f32) - out[at]) * line[:, None].astype(f32)
    noise = np.random.default_rng(1).random((128, 128, 1), f32) - f32(.5)   # no visible steps in the slopes
    return out + np.tile(noise, (h // 128 + 1, w // 128 + 1, 1))[:h, :w]


def panel(area, cut):
    """A piece of the backdrop darkened for a panel, except in its two cut corners."""
    import numpy as np
    out = area + (np.array((13, 19, 29), np.float32) - area) * np.float32(.5)
    h, w = area.shape[:2]
    n = min(cut + 2, h, w)
    y, x = np.mgrid[0:n, 0:n]
    clear = 1 - np.clip(x + y - cut + .5, 0, 1).astype(np.float32)[..., None]
    out[:n, :n] += (area[:n, :n] - out[:n, :n]) * clear
    out[h - n:, w - n:] += (area[h - n:, w - n:] - out[h - n:, w - n:]) * clear[::-1, ::-1]
    return out


def photo(root, area, share=1.0):
    """The array as a Tk image; share < 1 darkens it."""
    import numpy as np
    h, w = area.shape[:2]
    data = np.clip(area * share, 0, 255).astype(np.uint8).tobytes()
    return tk.PhotoImage(master=root, data=b'P6\n%d %d\n255\n' % (w, h) + data, format='ppm')


class Look:
    """The scale, the fonts and the shapes for one window."""

    def __init__(self, root, lines):
        """lines: the window's height in units, which has to fit the screen."""
        self.root = root
        dpi = min(3.0, max(1.0, root.winfo_fpixels('1i') / 96))
        room = (root.winfo_screenheight() - 80) / lines   # the title bar and the task bar
        self.u = max(0.5, min(SCALE * dpi, room))
        self.style = STYLES[0]
        self.dimmed = False      # a question is open: everything but it draws darker
        self.images = {}
        families = {f.lower(): f for f in tkfont.families(root)}
        fallback = 'Segoe UI' if os.name == 'nt' else 'DejaVu Sans'
        family = next((families[f] for f in ('roboto medium', 'roboto') if f in families), fallback)
        mono = 'Consolas' if os.name == 'nt' else 'DejaVu Sans Mono'

        def make(name, units):
            return tkfont.Font(root, family=name, size=-max(9, round(units * self.u)))
        self.fonts = {'text': make(family, 26), 'tab': make(family, 24), 'button': make(family, 22),
                      'small': make(family, 20), 'cap': make(family, 16), 'log': make(mono, 19)}
        self.narrow = {}
        self.make, self.family = make, family

    def px(self, units):
        return max(1, round(units * self.u))

    @property
    def glass(self):
        return self.style == 'glass'

    @property
    def game(self):
        return self.style == 'game'

    def color(self, c, lit=False):
        c = PALETTES[self.style].get(c, c)
        return mix(c, 0.28, '#000000') if self.dimmed and not lit else c

    # ---- text -----------------------------------------------------------------------------------------------------

    def fit(self, text, name, width, end=False):
        """(text, font) that fit width: a name too long shrinks down to 75 %, then is cut, as in the F1 menu. end: its
        start is cut, not its end (a path, whose end tells folders apart)."""
        base = self.fonts[name]
        need = base.measure(text)
        if need <= width or width <= 0:
            return text, base
        size = -base.cget('size')
        small = max(round(size * 0.75), min(size, int(size * width / need)))
        font = self.narrow.get(small)
        if font is None:
            font = self.narrow[small] = tkfont.Font(self.root, family=self.family, size=-small)
        if font.measure(text) > width and end:
            while text and font.measure('\u2026' + text) > width:
                text = text[1:]
            text = '\u2026' + text
        elif font.measure(text) > width:
            while text and font.measure(text + '\u2026') > width:
                text = text[:-1]
            text = text.rstrip() + '\u2026'
        return text, font

    # ---- shapes ---------------------------------------------------------------------------------------------------

    def image(self, key, w, h, at):
        """A w x h image of at(x, y) -> colour or None for clear, smoothed with 4 x 4 samples per pixel; kept under
        key."""
        found = self.images.get(key)
        if found is None:
            rgb, out = {}, bytearray()
            for y in range(h):
                for x in range(w):
                    total, seen = [0, 0, 0], 0
                    for j in range(4):
                        for i in range(4):
                            c = at(x + (i + .5) / 4, y + (j + .5) / 4)
                            if c is None:
                                continue
                            if c not in rgb:
                                rgb[c] = tuple(int(c[k:k + 2], 16) for k in (1, 3, 5))
                            seen += 1
                            for k in range(3):
                                total[k] += rgb[c][k]
                    out += bytes((*(round(t / seen) for t in total), round(seen * 255 / 16))) if seen else b'\0\0\0\0'
            found = self.images[key] = tk.PhotoImage(master=self.root, data=png(w, h, bytes(out)), format='png')
        return found

    def plate(self, canvas, x, y, w, h, fill, cut=10, rim=None):
        """A plate with its cut corners, clear outside them; rim: the cursor's edge around it. In the
        game style it is a plain rectangle, and the cursor the game's own shape."""
        if self.game:
            if rim:
                self.cursor(canvas, x, y, w, h, fill, rim)
            else:
                canvas.create_rectangle(x, y, x + w, y + h, width=0, fill=fill)
            return
        c, t = self.px(cut), max(2, self.px(2)) if rim else 0
        n = c + t

        def box(x0, y0, x1, y1, color):
            canvas.create_rectangle(x + x0, y + y0, x + x1, y + y1, width=0, fill=color)
        for color, d in ((rim, 0), (fill, t)) if rim else ((fill, 0),):
            box(n, d, w - d, n, color)
            box(d, n, w - d, h - n, color)
            box(d, h - n, w - n, h - d, color)

        def corner(px, py):
            if px + py < c:
                return None
            return rim if rim and (px < t or py < t or px + py < c + 1.41 * t) else fill
        canvas.create_image(x, y, anchor='nw', image=self.image(('tl', n, fill, rim), n, n, corner))
        canvas.create_image(x + w, y + h, anchor='se',
                            image=self.image(('br', n, fill, rim), n, n, lambda px, py: corner(n - px, n - py)))

    def cursor(self, canvas, x, y, w, h, fill, rim):
        """The game's cursor: a square cyan outline with a soft glow, and corners that stick out."""
        glow, t = max(2, self.px(3.5)), max(2, self.px(3))
        back = canvas['background']
        for i in range(glow):
            canvas.create_rectangle(x + i, y + i, x + w - i, y + h - i, width=0,
                                    fill=mix(rim, .30 * ((i + 1) / glow) ** 2, back))
        a, b, c, d = x + glow, y + glow, x + w - glow, y + h - glow
        canvas.create_rectangle(a, b, c, d, width=0, fill=rim)
        canvas.create_rectangle(a + t, b + t, c - t, d - t, width=0, fill=fill)
        out, long, short = max(1, self.px(2.5)), min(self.px(26), w // 6), min(self.px(11), h // 4)
        for left, top in ((True, True), (False, True), (True, False), (False, False)):
            u = long if left != top else short   # the longer tabs sit at the lower left and the upper right
            px, py = (a - out, c + out - u)[not left], (b - out, d + out - t)[not top]
            canvas.create_rectangle(px, py, px + u, py + t, width=0, fill=rim)
            px, py = (a - out, c + out - t)[not left], (b - out, d + out - short)[not top]
            canvas.create_rectangle(px, py, px + t, py + short, width=0, fill=rim)

    def frame(self, canvas, w, h):
        """The game's pop-up: an outer line and a dimmer one inside it."""
        for d, color in ((0, TITLE_TAB), (self.px(9), HAIRLINE)):
            t = max(1, self.px(2))
            canvas.create_rectangle(d, d, w - d, h - d, width=0, fill=self.color(color, True))
            canvas.create_rectangle(d + t, d + t, w - d - t, h - d - t, width=0, fill=self.color(DIALOG, True))

    def marks(self, canvas, right, h, color):
        """The small bars and rings at the right end of the game's header bands; returns their left edge."""
        p, y = self.px, h - self.px(9)
        for i in range(3):
            self.ring(canvas, right - p(6) - i * p(14), y - p(4), color)
        x = right - p(74)
        for i, tall in enumerate((5, 9, 6, 12, 8)):
            canvas.create_rectangle(x + i * p(5), y - p(tall), x + i * p(5) + max(1, p(3)), y, width=0, fill=color)
        return x

    def slant(self, canvas, x, h, width, color, side, foot=None):
        """The slanted end, leaning right, of a shape in color that lies on the given side of it ('left' or 'right');
        foot: (height, colour) of an underline that follows the slant."""
        def at(px, py):
            if (px > width * (1 - py / h)) != (side == 'right'):
                return None
            return foot[1] if foot and py >= h - foot[0] else color
        canvas.create_image(x, 0, anchor='nw',
                            image=self.image(('slant', h, width, color, side, foot), width, h, at))

    def arrow(self, canvas, x, y, way, color, w=13, h=18):
        """A triangle centred on x, y that points left, right, up or down."""
        w, h = self.px(w), self.px(h)
        iw, ih = (w, h) if way in ('left', 'right') else (h, w)

        def at(px, py):
            along, across = (px, py) if way in ('left', 'right') else (py, px)
            if way in ('right', 'down'):
                along = w - along
            return color if abs(across - h / 2) <= h / 2 * along / w else None
        canvas.create_image(round(x - iw / 2), round(y - ih / 2), anchor='nw',
                            image=self.image(('arrow', way, w, h, color), iw, ih, at))

    def ring(self, canvas, x, y, color):
        n = max(5, self.px(9))

        def at(px, py):
            r = ((px - n / 2) ** 2 + (py - n / 2) ** 2) ** .5
            return color if n / 2 - 1 <= r <= n / 2 else None
        canvas.create_image(round(x - n / 2), round(y - n / 2), anchor='nw',
                            image=self.image(('ring', n, color), n, n, at))

    def cap(self, canvas, x, y, w, h, color):
        """A key cap: the one rounded shape of the style."""
        r = self.px(4)

        def at(px, py):
            dx, dy = max(r - px, px - (w - r), 0), max(r - py, py - (h - r), 0)
            return color if dx * dx + dy * dy <= r * r else None
        canvas.create_image(x, y, anchor='nw', image=self.image(('cap', w, h, color), w, h, at))


class Cover:
    """A picture of the window's content as it is now, laid over the window while the controls under it change, so a
    new page is seen at once and not control by control. Windows only; elsewhere, and for a window that is not on
    screen, nothing. Clicks go through it."""

    def __init__(self, window):
        self.hwnd = None
        if os.name != 'nt':
            return
        try:
            if window.state() in ('iconic', 'withdrawn') or float(window.attributes('-alpha')) < 1:
                return
            self.user32, gdi32, ptr, whole = ctypes.WinDLL('user32'), ctypes.WinDLL('gdi32'), ctypes.c_void_p, ctypes.c_int
            self.user32.DestroyWindow.argtypes = [ptr]
            for call, result, args in (
                    (self.user32.GetParent, ptr, [ptr]), (self.user32.GetDC, ptr, [ptr]),
                    (self.user32.ReleaseDC, whole, [ptr, ptr]), (self.user32.ShowWindow, whole, [ptr, whole]),
                    (self.user32.CreateWindowExW, ptr, [ctypes.c_uint32, ctypes.c_wchar_p, ctypes.c_wchar_p,
                                                        ctypes.c_uint32] + [whole] * 4 + [ptr] * 4),
                    (self.user32.UpdateLayeredWindow, whole, [ptr] * 6 + [ctypes.c_uint32, ptr, ctypes.c_uint32]),
                    (gdi32.CreateCompatibleDC, ptr, [ptr]), (gdi32.CreateCompatibleBitmap, ptr, [ptr, whole, whole]),
                    (gdi32.SelectObject, ptr, [ptr, ptr]), (gdi32.DeleteObject, whole, [ptr]),
                    (gdi32.DeleteDC, whole, [ptr]),
                    (gdi32.BitBlt, whole, [ptr] + [whole] * 4 + [ptr, whole, whole, ctypes.c_uint32])):
                call.restype, call.argtypes = result, args
            frame = self.user32.GetParent(window.winfo_id())
            w, h = window.winfo_width(), window.winfo_height()
            source = self.user32.GetDC(frame)
            dc = gdi32.CreateCompatibleDC(source)
            picture = gdi32.CreateCompatibleBitmap(source, w, h)
            old = gdi32.SelectObject(dc, picture)
            if gdi32.BitBlt(dc, 0, 0, w, h, source, 0, 0, 0x00CC0020):   # SRCCOPY
                # WS_EX_LAYERED, _NOACTIVATE, _TOOLWINDOW, _TRANSPARENT; WS_POPUP; the window owns it
                self.hwnd = self.user32.CreateWindowExW(0x080800A0, 'STATIC', None, 0x80000000, 0, 0, w, h, frame,
                                                        None, None, None)
                off = ctypes.c_int(1)   # DWMWA_TRANSITIONS_FORCEDISABLED: it neither fades in nor out
                ctypes.WinDLL('dwmapi').DwmSetWindowAttribute(ctypes.c_void_p(self.hwnd), 3, ctypes.byref(off), 4)
                two = ctypes.c_int * 2
                at = two(window.winfo_rootx(), window.winfo_rooty())
                self.user32.UpdateLayeredWindow(self.hwnd, None, at, two(w, h), dc, two(0, 0), 0, None, 4)   # ULW_OPAQUE
                self.user32.ShowWindow(self.hwnd, 4)   # SW_SHOWNOACTIVATE
            gdi32.SelectObject(dc, old)
            gdi32.DeleteObject(picture)
            gdi32.DeleteDC(dc)
            self.user32.ReleaseDC(frame, source)
        except (OSError, AttributeError, ValueError, tk.TclError):
            self.lift()

    def flush(self, window):
        """Windows asks for a control's first drawing when nothing else is left to do; under the cover it asks now."""
        if self.hwnd:
            self.user32.RedrawWindow(ctypes.c_void_p(window.winfo_id()), None, None, 0x80 | 0x100)   # _ALLCHILDREN, _UPDATENOW

    def lift(self):
        if self.hwnd:
            hwnd, self.hwnd = self.hwnd, None
            try:
                ctypes.WinDLL('dwmapi').DwmFlush()   # what was drawn under it is on screen first
            except (OSError, AttributeError):
                pass
            self.user32.DestroyWindow(hwnd)


def dark_title_bar(window):
    """Windows 10 1809 and later: a dark title bar to go with the window. Elsewhere, or when it fails, nothing."""
    if os.name != 'nt':
        return
    try:
        window.update_idletasks()
        hwnd = ctypes.windll.user32.GetParent(window.winfo_id())
        on = ctypes.c_int(1)
        for attribute in (20, 19):   # DWMWA_USE_IMMERSIVE_DARK_MODE, and its number before Windows 10 20H1
            if not ctypes.windll.dwmapi.DwmSetWindowAttribute(hwnd, attribute, ctypes.byref(on), ctypes.sizeof(on)):
                break
    except (OSError, AttributeError, tk.TclError):
        pass
