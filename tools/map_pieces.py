"""Map mods as pieces (docs/map-mods.md): turn an edited world map into the pieces runtime/map_overlay.c serves, check
them, and combine several mods the way the game will.

The world map is two header + data pairs: map/ma9990.wismhd + .wismda (props, terrain, textures, lighting) and
map/ma9990.winvhe + .winvda (the enemy navmesh). A map mod made the usual way (append edited chunks to a copy of the
data file and repoint the header) is a whole header plus a data file of ~1 GB. Pieces are what it changed, keyed by
header table and entry, with the data those entries point at as files of their own:

  python tools/map_pieces.py make OUT --game GAME [--map HD SRC] [--nav HD SRC] [--coli WIHKAR]... [--place FILE]
      OUT: the mod's pieces folder (<mod>/romfs/map/ma9990.pieces). GAME: a folder with the game's own ma9990.wismhd,
      .wismda, .winvhe and .winvda (unpacked; map__ma9990.* names work too), and for --coli the game's collision files
      (<name>.wihkar, map__mapcoli__<name>.wihkar or mapcoli/<name>.wihkar, in any case). HD: the edited header; SRC:
      the edited data file, or a folder of chunk-<offset>.xbc1 / .bin files holding everything past the game's end.
      WIHKAR: an edited collision file (map/mapcoli/<name>.wihkar) that adds bodies to the game's or changes the game's
      own: they become a bodies-<name>.bin piece.
      --place FILE: the author's own place lines (game models by reference) and ground lines (drawn ground of the
      mod's own), copied into pieces.txt, with a made-from line for each collision file the place lines' coli tokens
      name (read from GAME) and the ground files (found beside FILE) copied into OUT.
  python tools/map_pieces.py props --game GAME [--group N] [--coli NAME]...
      the props a place line can name, per prop group: instance count, the first instance's spot and radius; with
      --coli, which of the named collision files (GAME's <name>.wihkar) hold each prop's own collision, and in how
      many body kinds (a place line's coli token names that file).
  python tools/map_pieces.py verify OUT --game GAME [--map HD SRC] [--nav HD SRC] [--coli WIHKAR]...
      builds the header from the game's and the pieces (as the game will), and checks every entry against the edited
      header and every piece's bytes against the edited data, and each collision file built from the game's and the
      bodies against the edited one, byte for byte. Prints the built files' xxh64, which the game logs.
  python tools/map_pieces.py provenance OUT --game GAME
      checks that every body a bodies-<name>.bin adds, and every mesh shape's header, was written from its fields
      (tools/havok_tag.py, tools/havok_mesh.py) and not copied from a game file: each record is rebuilt from its
      decoded fields and must give the same bytes (docs/map-mods.md, "Collision written from fields").
  python tools/map_pieces.py combine --game GAME MOD... [--out DIR]
      MOD: a pieces folder, the top (winning) mod first. Prints what each mod keeps and loses, and the headers' xxh64;
      --out writes the built headers and collision files and each data file's layout (piece offsets), never the
      data itself.

No game data is in this file: only where the tables are (header words) and their entry sizes.
"""
import argparse
import os
import struct
import sys
import zlib

MAP = 'ma9990'
FILES = ('wismhd', 'winvhe')
DATA = {'wismhd': 'wismda', 'winvhe': 'winvda'}
ALIGN = 4096

# name, header, kind, grows, link, entry size, a, b, chunk pointer fields (byte offsets of (offset, size) pairs)
#   words: count at header word a, offset at word b; desc: descriptor a of the list at header word b (count +8,
#   offset +12); cells: the cell table of nav grid a (grid words 9/10), u16 per cell
TABLES = [
    ('terrain', 'wismhd', 'words', 1, None, 76, 6, 7, (52,)),
    ('group', 'wismhd', 'words', 1, None, 64, 8, 9, (52,)),
    ('t10', 'wismhd', 'words', 1, None, 88, 10, 11, ()),
    ('t12', 'wismhd', 'words', 1, None, 60, 12, 13, (52,)),
    ('propvd', 'wismhd', 'words', 1, None, 8, 20, 21, (0,)),
    ('texture', 'wismhd', 'words', 1, None, 20, 22, 23, (0, 8)),
    ('t25', 'wismhd', 'words', 1, None, 60, 25, 26, (52,)),
    ('placement', 'wismhd', 'words', 1, None, 8, 27, 28, (0,)),
    ('t29', 'wismhd', 'words', 1, None, 8, 29, 30, (0,)),
    ('light', 'wismhd', 'words', 1, None, 56, 34, 35, (24,)),
    ('t36', 'wismhd', 'words', 1, None, 8, 36, 37, (0,)),
    ('t44', 'wismhd', 'words', 1, None, 8, 44, 45, (0,)),
    ('t46', 'wismhd', 'words', 1, None, 72, 46, 47, (40,)),
    ('t49', 'wismhd', 'words', 1, None, 8, 49, 50, (0,)),
    ('terrainvd', 'wismhd', 'words', 1, None, 8, 51, 52, (0,)),
    ('texture2', 'wismhd', 'desc', 0, 'texture', 20, 0, 56, (0, 8)),
    ('texture3', 'wismhd', 'desc', 0, 'texture', 20, 1, 56, (0, 8)),
    ('tile', 'winvhe', 'words', 1, None, 16, 3, 2, (4,)),
    ('grid', 'winvhe', 'words', 0, None, 64, 5, 4, ()),
    ('cells0', 'winvhe', 'cells', 0, None, 2, 0, 0, ()),
    ('cells1', 'winvhe', 'cells', 0, None, 2, 1, 0, ()),
    ('cells2', 'winvhe', 'cells', 0, None, 2, 2, 0, ()),
]
T = {t[0]: dict(zip(('name', 'file', 'kind', 'grows', 'link', 'esize', 'a', 'b', 'refs'), t)) for t in TABLES}


def readb(path):
    with open(path, 'rb') as f:
        return f.read()


def u32(b, o):
    return struct.unpack_from('<I', b, o)[0]


def table_words(h, name):
    t = T[name]
    if t['kind'] == 'words':
        return 4 * t['a'], 4 * t['b']
    if t['kind'] == 'desc':
        d = u32(h, 4 * t['b']) + 16 * t['a']
        return d + 8, d + 12
    gc, go = table_words(h, 'grid')
    g = u32(h, go) + 64 * t['a']
    return g + 40, g + 36


def table_at(h, name):
    cw, ow = table_words(h, name)
    return u32(h, cw), u32(h, ow)


def file_tables(f):
    return [n for n, t in T.items() if t['file'] == f]


# ---- xxh64, seed 0 (what the game logs for a built header)
M = (1 << 64) - 1
P1, P2, P3, P4, P5 = 0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9, 0x85EBCA77C2B2AE63, 0x27D4EB2F165667C5


def _rotl(x, r):
    return ((x << r) | (x >> (64 - r))) & M


def _round(acc, x):
    return _rotl((acc + x * P2) & M, 31) * P1 & M


def xxh64(d):
    n, i = len(d), 0
    if n >= 32:
        v = [(P1 + P2) & M, P2, 0, (-P1) & M]
        q = struct.unpack_from('<%dQ' % (n // 8), d)
        while i + 32 <= n:
            k = i // 8
            v = [_round(v[0], q[k]), _round(v[1], q[k + 1]), _round(v[2], q[k + 2]), _round(v[3], q[k + 3])]
            i += 32
        h = (_rotl(v[0], 1) + _rotl(v[1], 7) + _rotl(v[2], 12) + _rotl(v[3], 18)) & M
        for x in v:
            h = ((h ^ _round(0, x)) * P1 + P4) & M
    else:
        h = P5
    h = (h + n) & M
    while i + 8 <= n:
        h = (_rotl(h ^ _round(0, struct.unpack_from('<Q', d, i)[0]), 27) * P1 + P4) & M
        i += 8
    if i + 4 <= n:
        h = (_rotl(h ^ (u32(d, i) * P1 & M), 23) * P2 + P3) & M
        i += 4
    while i < n:
        h = _rotl(h ^ (d[i] * P5 & M), 11) * P1 & M
        i += 1
    h ^= h >> 33
    h = h * P2 & M
    h ^= h >> 29
    h = h * P3 & M
    return h ^ (h >> 32)


# ---- inputs
def game_file(game, ext):
    for name in ('%s.%s' % (MAP, ext), 'map__%s.%s' % (MAP, ext)):
        p = os.path.join(game, name)
        if os.path.exists(p):
            return p
    sys.exit('no %s.%s in %s' % (MAP, ext, game))


class Source:
    """The edited data: a whole data file, or a folder of chunk-<offset> files (everything past the game's end)."""

    def __init__(self, path):
        self.path = path
        self.parts = []
        if os.path.isdir(path):
            for n in os.listdir(path):
                if n.startswith('chunk-') and n.endswith(('.xbc1', '.bin')):
                    self.parts.append((int(n[6:n.rindex('.')]), os.path.getsize(os.path.join(path, n)), n))
            self.parts.sort()

    def read(self, off, n):
        if not self.parts:
            with open(self.path, 'rb') as f:
                f.seek(off)
                b = f.read(n)
        else:
            b = None
            for at, size, name in self.parts:
                if at <= off and off + n <= at + size:
                    with open(os.path.join(self.path, name), 'rb') as f:
                        f.seek(off - at)
                        b = f.read(n)
                    break
        if b is None or len(b) != n:
            sys.exit('%s has no %d bytes at %d' % (self.path, n, off))
        return b


def blob_at(src, off, file, entry, field):
    """The bytes a pointer at off points at: a whole xbc1 chunk (its header and packed data), or a nav tile (its
    length field)."""
    if file == 'wismhd':
        head = src.read(off, 48)
        if head[:4] != b'xbc1':
            sys.exit('no xbc1 chunk at %d' % off)
        return src.read(off, 48 + u32(head, 12))
    return src.read(off, u32(entry, field + 4))


# ---- fix-ups: numbers inside a chunk that name entries of other tables
def chunk_numbers(table, blob):
    """(unpacked chunk, [(byte offset in it, table, width)]) for each number in a chunk of table that names an entry
    of a header table (each checked on the game's own map: every such number is in range):
      group    the texture list (chunk words 8/9: offset, count; 8 bytes each, the global texture at +4, u16), the
               stream table (base = word 6, table at base + base word 14: list A = prop vertex data, list B =
               textures, u16), the model -> vertex data list (words 10/11: offset, count; u32) and the links to
               placement chunks (words 14/15: offset, count; 32 bytes each, the placement entry at +0, u32)
      terrain  the groups (word 14 -> (offset, count) relative to it; 36 bytes each, terrain vertex data per level of
               detail at +24 and +28, u32)
    Anything outside the chunk is skipped. Only zlib xbc1 chunks (the game's kind for both) are read."""
    if blob[:4] != b'xbc1' or u32(blob, 4) != 1 or table not in ('group', 'terrain'):
        return None, []
    d = zlib.decompress(blob[48:48 + u32(blob, 12)])
    out = []

    def run(at, n, step, field, tab, width):
        if n and 0 <= at and at + step * n <= len(d) and field + width <= step:
            out.extend((at + step * i + field, tab, width) for i in range(n))
    if len(d) < 64:
        return d, out
    if table == 'group':
        run(u32(d, 32), u32(d, 36), 8, 4, 'texture', 2)
        base = u32(d, 24)
        if base + 60 <= len(d):
            t = base + u32(d, base + 56)
            if t + 16 <= len(d):
                a_o, a_n, b_o, b_n = struct.unpack_from('<4I', d, t)
                run(base + a_o, a_n, 2, 0, 'propvd', 2)
                run(base + b_o, b_n, 2, 0, 'texture', 2)
        run(u32(d, 40), u32(d, 44), 4, 0, 'propvd', 4)
        run(u32(d, 56), u32(d, 60), 32, 0, 'placement', 4)
    else:
        g = u32(d, 56)
        if g + 8 <= len(d):
            go, gc = struct.unpack_from('<II', d, g)
            run(g + go, gc, 36, 24, 'terrainvd', 4)
            run(g + go, gc, 36, 28, 'terrainvd', 4)
    return d, out


# ---- make
def long_range(h, nv):
    """Grid 0's two long-range tables in nav header h, as what a grow keeps or rebuilds: the size words, the table's
    bytes past its first 16 up to the game's table size (nv: nav_read of the game's header), and the per-cell array."""
    out = []
    for k in range(2):
        src = u32(h, u32(h, 24) + 4 * k)
        c, r, arr, n = struct.unpack_from('<4I', h, src)
        out.append((c, r, n, bytes(h[src + 16:src + nv['size'][k]]), bytes(h[src + arr:src + arr + 2 * n])))
    return out


def nav_edited(gh, mh):
    """An edited nav header whose grid 0 is bigger than the game's: (the game's header grown the same way, the edited
    header with its long-range list pointing where the grown one's does, the edited header's ranges the grow
    accounts for, (cols, rows)); None when grid 0 has the game's size. Exits when the edited header changes grid 0's
    long-range tables in a way a grow line can't say."""
    nv = nav_read(gh)
    try:
        go = table_at(mh, 'grid')[1]
        c, r = struct.unpack_from('<II', mh, go)
    except struct.error:
        return None
    if not isinstance(nv, dict) or (c, r) == (nv['gc'], nv['gr']):
        return None
    if c < nv['gc'] or r < nv['gr'] or c > NAV_GROW_MAX or r > NAV_GROW_MAX:
        sys.exit("winvhe: navmesh grid 0 is %d x %d; a grow takes it from the game's %d x %d up to %d x %d" % (
            c, r, nv['gc'], nv['gr'], NAV_GROW_MAX, NAV_GROW_MAX))
    g2 = nav_grow(gh, c, r)
    g = nv['grid']
    if any(mh[go + a:go + b] != g2[g + a:g + b] for a, b in ((0, 8), (12, 16), (20, 24), (40, 44))):
        sys.exit("winvhe: grid 0's size or far corner is not what a grow to %d x %d builds (the corner moves by a "
                 "tile per added column or row)" % (c, r))
    try:
        same = long_range(mh, nv) == long_range(g2, nv)
    except struct.error:
        same = False
    if not same:
        sys.exit("winvhe: grid 0 grew, but its long-range tables are not the game's grown (columns and rows set, the "
                 "per-cell array rebuilt, the rest unchanged): a grow line can't say that")
    m2 = bytearray(mh)
    known = []
    for k in range(2):
        src = u32(mh, nv['list'] + 4 * k)
        arr = u32(mh, src + 8)
        known += [(src, src + nv['size'][k]), (src + arr, src + arr + 2 * c * r)]
        struct.pack_into('<I', m2, nv['list'] + 4 * k, u32(g2, nv['list'] + 4 * k))
    return g2, bytes(m2), known, (c, r)


def make_file(f, gh, gsize, mh, src, lines, files, game_len=None, known=(), quiet=()):
    """game_len: the game header's own length when gh is it with grid 0 grown (nav_grow); known: (start, end) ranges of
    mh that are accounted for (the edited long-range tables); quiet: (table, entry, field) that differ but make no line
    (the grown grid's cell table offset)."""
    tabs = file_tables(f)
    covered = bytearray(len(mh))    # mod header bytes a table (or its words) accounts for
    for a, b in known:
        covered[a:b] = b'\1' * (b - a)
    added = {}                      # table -> number of added entries
    for name in tabs:
        cw, ow = table_words(mh, name)
        for w in (cw, ow):
            covered[w:w + 4] = b'\1' * 4
        gc, go = table_at(gh, name)
        mc, mo = table_at(mh, name)
        if mc < gc:
            sys.exit('%s: table %s has fewer entries than the game\'s' % (f, name))
        if mc > gc:
            t = T[name]
            if t['link']:
                if mc - gc != added.get(t['link'], -1):
                    sys.exit('%s: %s grew by %d, %s by %d: the copies must grow together' % (f, name, mc - gc,
                             t['link'], added.get(t['link'], 0)))
            elif not t['grows']:
                sys.exit('%s: table %s can\'t grow' % (f, name))
            else:
                added[name] = mc - gc
                for k in range(mc - gc):
                    lines.append('add %s %s n%d' % (f, name, k))
        covered[mo:mo + mc * T[name]['esize']] = b'\1' * (mc * T[name]['esize'])
        if (mo, mc) != (go, gc):
            covered[go:go + gc * T[name]['esize']] = b'\1' * (gc * T[name]['esize'])   # the game's copy, unused
    for i in range(game_len or len(gh)):
        if not covered[i] and mh[i] != gh[i]:
            sys.exit('%s: the edited header changes byte %d, outside every table the tool knows' % (f, i))
    # past the game's end, bytes no table uses are earlier copies of tables that grew more than once (each texture
    # added one at a time can copy all three tables again): nothing points at them, so they are left behind
    dead = sum(1 for i in range(game_len or len(gh), len(mh)) if not covered[i] and mh[i])
    if dead:
        print('%s: %d bytes past the end of the game header belong to no table (old copies of grown tables): left out' %
              (f, dead))
    names = {}                      # (table, index) -> "+nK" for added entries
    for name, n in added.items():
        gc = table_at(gh, name)[0]
        for k in range(n):
            names[(name, gc + k)] = '+n%d' % k
            for t in T.values():
                if t['link'] == name:
                    names[(t['name'], gc + k)] = '+n%d' % k

    def entry_name(name, i):
        return names.get((name, i), str(i))

    def index_ref(name, v, bias=0):   # a number naming an entry: added ones by name
        n = names.get((name, v - bias))
        return ('@%s:%s' % (name, n) + (' %d' % bias if bias else '')) if n else None

    fixes = []
    for name in tabs:
        t = T[name]
        gc, go = table_at(gh, name)
        mc, mo = table_at(mh, name)
        es = t['esize']
        for i in range(mc):
            e = mh[mo + i * es:mo + (i + 1) * es]
            g = gh[go + i * es:go + (i + 1) * es] if i < gc else bytes(es)
            if e == g:
                continue
            en = entry_name(name, i)
            skip = set()
            for r in t['refs']:
                o, s = struct.unpack_from('<II', e, r)
                skip |= {r, r + 4}
                if (o, s) == struct.unpack_from('<II', g, r):
                    continue
                if o < gsize:     # pointed at another place of the game's own data
                    lines.append('set %s %s %s %d u32 %d' % (f, name, en, r, o))
                    lines.append('set %s %s %s %d u32 %d' % (f, name, en, r + 4, s))
                    continue
                blob = blob_at(src, o, f, e, r)
                fn = '%s-%s-%d.%s' % (name, en.lstrip('+'), r, 'xbc1' if f == 'wismhd' else 'bin')
                files[fn] = blob
                lines.append('chunk %s %s %s %d %s %d' % (f, name, en, r, fn, s))
                d, nums = chunk_numbers(name, blob)
                for at, tt, w in nums:
                    v = struct.unpack_from('<H' if w == 2 else '<I', d, at)[0]
                    ref = names.get((tt, v))   # a number naming an added entry (0xffff = none)
                    if ref:
                        fixes.append('fix %s %d u%d %s %s %d' % (fn, at, 8 * w, tt, ref, v))
            if t['kind'] == 'cells':
                v = struct.unpack_from('<H', e)[0]
                ref = index_ref('tile', v, 1) if v else None
                lines.append('set %s %s %s 0 u16 %s' % (f, name, en, ref or v))
                continue
            for w in range(0, es, 4):
                if w in skip or e[w:w + 4] == g[w:w + 4] or (name, i, w) in quiet:
                    continue
                lines.append('set %s %s %s %d u32 %d' % (f, name, en, w, u32(e, w)))
    lines += fixes
    return added


def named_before(out):
    """The piece files the folder's own pieces.txt names (a file this tool wrote), to delete the ones a new make no
    longer writes; empty when there is no such pieces.txt. Nothing else in the folder is touched."""
    try:
        with open(os.path.join(out, 'pieces.txt'), 'rb') as f:
            text = f.read(MAX_PIECES_TXT).decode('ascii', 'replace')
    except OSError:
        return set()
    if not text.startswith('xcx-map-pieces '):
        return set()
    return {t for line in text.split('\n') for t in tokens(line.split('#')[0])
            if t.endswith(('.xbc1', '.bin', '.xgm')) and safe_path(t)}


def cmd_make(a):
    os.makedirs(a.out, exist_ok=True)
    old_files = named_before(a.out)
    lines = ['xcx-map-pieces 1', '# made by tools/map_pieces.py']
    files = {}
    for f, opt in (('wismhd', a.map), ('winvhe', a.nav)):
        if not opt:
            continue
        gh = readb(game_file(a.game, f))
        gsize = os.path.getsize(game_file(a.game, DATA[f]))
        mh = readb(opt[0])
        lines.append('made-from %s %d %016x' % (f, len(gh), xxh64(gh)))
        grown = nav_edited(gh, mh) if f == 'winvhe' else None
        if grown:
            g2, mh, known, (c, r) = grown
            lines.append('grow winvhe grid 0 %d %d' % (c, r))
            make_file(f, g2, gsize, mh, Source(opt[1]), lines, files, len(gh), known, {('grid', 0, 36)})
        else:
            make_file(f, gh, gsize, mh, Source(opt[1]), lines, files)
    if a.place:   # the author's own place and ground lines (pieces.txt is written anew by each make): the place lines
                  # are checked when they are used, the ground files here
        try:
            with open(a.place, encoding='ascii') as f:
                places = [x.split('#')[0].strip() for x in f]
        except (OSError, UnicodeDecodeError) as e:
            sys.exit('%s: %s' % (a.place, e))
        places = [x for x in places if x]
        places = [' '.join(t for t in tokens(x) if t) for x in places]
        bad = next((x for x in places if tokens(x)[0] not in ('place', 'ground')), None)
        if bad:
            sys.exit('%s: not a place or ground line: %s' % (a.place, bad[:80]))
        if sum(tokens(x)[0] == 'ground' for x in places) > MAX_SITES:
            sys.exit('%s: more than %d ground lines' % (a.place, MAX_SITES))
        for x in places:
            t = tokens(x)
            if t[0] != 'ground':
                continue
            if len(t) != 9 or not safe_path(t[5]) or not t[5].endswith('.xgm'):
                sys.exit('%s: ground wismhd group <entry> <material> <file>.xgm <x> <y> <z>: %s' % (a.place, x[:80]))
            beside = os.path.dirname(os.path.abspath(a.place))
            if os.path.samefile(beside, a.out):   # a later make deletes the pieces it no longer names
                sys.exit('%s: keep the ground files in another folder than %s, which holds their copies' % (a.place, a.out))
            if t[5] not in files and t[5].lower() in {fn.lower() for fn in files}:
                sys.exit('%s: two ground files named %s but for the case of a letter' % (a.place, t[5]))
            path = find_ci(beside, t[5])
            if not path or not os.path.isfile(path):
                sys.exit('%s: no ground file %s beside it' % (a.place, t[5]))
            files[t[5]] = readb(path)
            try:
                read_ground(t[5], files[t[5]])
            except GroundError as e:
                sys.exit(e.args[0])
        if not a.map:
            gh = readb(game_file(a.game, 'wismhd'))
            lines.append('made-from wismhd %d %016x' % (len(gh), xxh64(gh)))
        lines += places
    named = {coli_name(p) for p in a.coli or ()}
    for name in sorted({tokens(x)[12] for x in places if len(tokens(x)) == 13} if a.place else ()):
        if name in named:   # (its bodies line's made-from line names it)
            continue
        game = game_coli(a.game, name)
        if game is None:
            sys.exit('a place line names collision file %s: no %s.wihkar (or map__mapcoli__%s.wihkar) in %s' % (
                name, name, name, a.game))
        lines.append('made-from mapcoli/%s %d %016x' % (name, len(game), xxh64(game)))
    for path in a.coli or ():
        name = coli_name(path)
        game = game_coli(a.game, name)
        if game is None:
            sys.exit('no %s.wihkar (or map__mapcoli__%s.wihkar) in %s' % (name, name, a.game))
        try:
            piece = coli_split(game, readb(path))
        except Unsplittable as e:
            sys.exit('%s: %s; ship this collision file whole (a whole copy loads when no enabled mod adds or changes '
                     'bodies in it as pieces)' % (path, e))
        fn = 'bodies-%s.bin' % name
        files[fn] = bodies_bytes(piece, game_records(game, piece))
        lines.append('made-from mapcoli/%s %d %016x' % (name, len(game), xxh64(game)))
        lines.append('bodies mapcoli/%s %s %d' % (name, fn, len(files[fn])))
        print(provenance_line(name, game, read_bodies(fn, files[fn]))[0])   # judged as written (version 3 runs)
        print('mapcoli/%s: %d bodies added, %d game bodies changed, %d items, %d pointer fields, %d bytes of shapes'
              % (name, piece['count'], len(piece['over']), len(piece['items']), len(piece['ptrs']), len(piece['tail'])))
    # each file written beside its place and moved over it: a game that has the old one open keeps reading the old one
    # (until its next start), never a file half rewritten
    def put(fn, data):
        tmp = os.path.join(a.out, fn + '.new')
        with open(tmp, 'wb') as w:
            w.write(data)
        os.replace(tmp, os.path.join(a.out, fn))
    for fn, blob in files.items():
        put(fn, blob)
    put('pieces.txt', ('\n'.join(lines) + '\n').encode('ascii'))
    written = {fn.lower() for fn in files}   # names compared as Windows does, so a new file is never the one deleted
    for old in sorted(old_files):   # the earlier make's pieces this one doesn't write
        if old.lower() in written or not os.path.isfile(os.path.join(a.out, old)):
            continue
        try:
            os.remove(os.path.join(a.out, old))
        except OSError as e:
            print('%s: not deleted (%s)' % (old, e.strerror), file=sys.stderr)
    print('%s: %d lines, %d files, %d bytes of pieces' % (a.out, len(lines), len(files),
                                                        sum(len(b) for b in files.values())))


# ---- collision: a region's map/mapcoli/<name>.wihkar ('1RAS' archive around a Havok tagfile), as the bodies a mod
# adds and the game bodies it changes
MAX_COLI = 8
MAX_COLI_FILE = 256 << 20
COLI_CHARS = set('abcdefghijklmnopqrstuvwxyz0123456789_')


class Unsplittable(Exception):
    """A mod's collision file changes more than adding bodies and changing game bodies: it can't be pieces."""


def _sec(b, o, end, tag):
    """(size, flags) of the tagfile section at o (header included), or None when it isn't tag or doesn't fit."""
    if o + 8 > end or b[o + 4:o + 8] != tag.encode():
        return None
    w = struct.unpack_from('>I', b, o)[0]
    size = w & 0x3FFFFFFF
    return (size, w >> 30) if size >= 8 and o + size <= end else None


def coli_view(b):
    """The parts of a collision file, as runtime/map_overlay.c coli_view finds them; None for any other layout."""
    n = len(b)
    if n < 160 or b[:4] != b'1RAS':
        return None
    nent = u32(b, 12)
    if not nent or nent > 64 or 160 + 64 * nent > n:
        return None
    ents = [struct.unpack_from('<II', b, 160 + 64 * i) for i in range(nent)]
    if any(o + s > n or o < 160 + 64 * nent for o, s in ents):
        return None
    t = ents[0][0]
    top = _sec(b, t, t + ents[0][1], 'TAG0')
    if not top:
        return None
    end, o, v = t + top[0], t + 8, {'ents': ents, 'top_flags': top[1]}
    s = _sec(b, o, end, 'SDKV')
    if not s:
        return None
    v['sdkv'] = b[o:o + s[0]]
    o += s[0]
    s = _sec(b, o, end, 'DATA')
    if not s:
        return None
    v['data'], v['data_flags'] = b[o + 8:o + s[0]], s[1]
    o += s[0]
    s = _sec(b, o, end, 'TYPE')
    if not s:
        return None
    v['type'] = b[o:o + s[0]]
    o += s[0]
    ix = _sec(b, o, end, 'INDX')
    if not ix or o + ix[0] != end:
        return None
    v['indx_flags'], iend, io = ix[1], o + ix[0], o + 8
    s = _sec(b, io, iend, 'ITEM')
    if not s or (s[0] - 8) % 12:
        return None
    v['items'] = [list(struct.unpack_from('<III', b, io + 8 + 12 * i)) for i in range((s[0] - 8) // 12)]
    v['item_flags'] = s[1]
    io += s[0]
    s = _sec(b, io, iend, 'PTCH')
    if not s or io + s[0] != iend:
        return None
    v['ptch_flags'], pb, p, v['patches'] = s[1], b[io + 8:io + s[0]], 0, []
    while p + 8 <= len(pb):
        ti, cnt = struct.unpack_from('<II', pb, p)
        if p + 8 + 4 * cnt > len(pb):
            return None
        v['patches'].append([ti, list(struct.unpack_from('<%dI' % cnt, pb, p + 8))])
        p += 8 + 4 * cnt
    return v if v['items'] else None


BODY_TYPE = 'hknpPhysicsSystemData::ExtendedBodyCinfo'   # the scene's body array: one element per body


def _varint(b, o):
    x = b[o]
    if x & 0x80 == 0:
        return x, o + 1
    if x & 0xC0 == 0x80:
        return ((x & 0x3F) << 8) | b[o + 1], o + 2
    if x & 0xE0 == 0xC0:
        return ((x & 0x1F) << 16) | (b[o + 1] << 8) | b[o + 2], o + 3
    if x & 0xF8 == 0xE0:
        return ((x & 0x07) << 24) | int.from_bytes(b[o + 1:o + 4], 'big'), o + 4
    if x & 0xF8 == 0xE8:
        return ((x & 0x07) << 32) | int.from_bytes(b[o + 1:o + 5], 'big'), o + 5
    if x & 0xF8 == 0xF0:
        return ((x & 0x07) << 56) | int.from_bytes(b[o + 1:o + 8], 'big'), o + 8
    raise ValueError('varint')


def body_array(v):
    """(item number, element size) of the body array: the item whose type is BODY_TYPE, its size from the type
    bodies (TYPE: TST1 names, TNA1 name per type, TBDY flags/parent/size), or None. Only names and sizes are read."""
    try:
        t, subs, o = v['type'], {}, 8
        while o + 8 <= len(t):
            w, tag = struct.unpack_from('>I4s', t, o)
            subs[tag.decode('latin1')] = t[o + 8:o + (w & 0x3FFFFFFF)]
            o += w & 0x3FFFFFFF
        names = subs['TST1'].split(b'\0')
        b = subs['TNA1']
        n, o = _varint(b, 0)
        tname = [None] * n
        for i in range(1, n):
            k, o = _varint(b, o)
            tname[i] = names[k].decode('latin1')
            nt, o = _varint(b, o)
            for _ in range(2 * nt):
                _, o = _varint(b, o)
        b, o, parent, size = subs['TBDY'], 0, {}, {}
        while o < len(b):
            ti, o = _varint(b, o)
            if ti == 0:
                continue
            parent[ti], o = _varint(b, o)
            fl, o = _varint(b, o)
            for bit in (1, 2, 4):
                if fl & bit:
                    _, o = _varint(b, o)
            if fl & 8:
                size[ti], o = _varint(b, o)
                _, o = _varint(b, o)
            if fl & 16:
                _, o = _varint(b, o)
            if fl & 32:
                nm, o = _varint(b, o)
                for _ in range(nm):
                    _, o = _varint(b, o)
                    ff, o = _varint(b, o)
                    if ff & 0x80:
                        _, o = _varint(b, o)
                    _, o = _varint(b, o)
                    _, o = _varint(b, o)
            if fl & 64:
                ni, o = _varint(b, o)
                for _ in range(2 * ni):
                    _, o = _varint(b, o)
            if fl & 128:
                _, o = _varint(b, o)
        ti = next(i for i in range(1, n) if tname[i] == BODY_TYPE)
        es = ti
        while es not in size and parent.get(es):
            es = parent[es]
        k = next(k for k in range(1, len(v['items'])) if v['items'][k][0] & 0xFFFFFF == ti)
        return k, size[es]
    except (KeyError, IndexError, StopIteration, ValueError, struct.error):
        return None


def coli_split(game, mod):
    """The collision bodies a mod's whole collision file adds to the game's, and the game bodies it changes:
    {'array', 'esize', 'count', 'recs', 'over', 'items', 'ptrs', 'tail'} (over: [(game body, record)]), or
    Unsplittable when it changes anything else. Checked by building it back (coli_build) and comparing byte for
    byte, so a mod is pieces only when the pieces give exactly its file."""
    g, m = coli_view(game), coli_view(mod)
    if not g or not m:
        raise Unsplittable('not a collision file this tool reads (1RAS + a Havok tagfile)')
    if len(g['ents']) != len(m['ents']):
        raise Unsplittable('a different number of archive entries')
    for i in range(1, len(g['ents'])):   # the same bytes; a rewrite pads each entry to 128 (the game's may pad less)
        a = game[g['ents'][i][0]:sum(g['ents'][i])]
        b = mod[m['ents'][i][0]:sum(m['ents'][i])]
        if len(b) < len(a) or b != a + bytes(len(b) - len(a)):
            raise Unsplittable('archive entry %d differs' % i)
    if (g['sdkv'], g['type']) != (m['sdkv'], m['type']):
        raise Unsplittable('the type table differs')
    gi, mi, ng = g['items'], m['items'], len(g['items'])
    if len(mi) < ng:
        raise Unsplittable('fewer items than the game')
    ba = body_array(g)
    if not ba or body_array(m) != ba:
        raise Unsplittable('no body array this tool can find')
    kb, es = ba
    _, boff, bcnt = gi[kb]
    if mi[kb][:2] != gi[kb][:2] or mi[kb][2] < bcnt:
        raise Unsplittable('the body array moved or shrank')
    added = mi[kb][2] - bcnt
    gd, md = g['data'], m['data']
    ins, delta = boff + es * bcnt, es * added
    if ins > len(gd) or md[:boff] != gd[:boff] or md[ins + delta:ins + delta + len(gd) - ins] != gd[ins:]:
        raise Unsplittable("the game's data is not kept around the body array")
    end = len(gd) + delta
    tail_at = end + (-end % 16)
    if any(md[end:tail_at]):
        raise Unsplittable('the padding before the added data is not zero')
    for k in range(1, ng):
        if k != kb and mi[k] != [gi[k][0], gi[k][1] + (delta if gi[k][1] >= ins else 0), gi[k][2]]:
            raise Unsplittable('game item %d changed' % k)
    over = [i for i in range(bcnt) if md[boff + es * i:boff + es * (i + 1)] != gd[boff + es * i:boff + es * (i + 1)]]
    if not added and not over:
        raise Unsplittable('it adds or changes no body')
    items = []
    for t, off, cnt in mi[ng:]:
        if ins <= off <= ins + delta:
            items.append((t, 0, off - ins, cnt))
        elif off >= tail_at:
            items.append((t, 1, off - tail_at, cnt))
        else:
            raise Unsplittable("a new item points into the game's data")
    old = {}
    for ti, pl in g['patches']:
        old.setdefault(ti, set()).update(o + (delta if o >= ins else 0) for o in pl)
    ptrs = []
    for ti, pl in m['patches']:
        for o in pl:
            v = struct.unpack_from('<Q', md, o)[0]
            if v >= len(mi):
                raise Unsplittable('a pointer past the items')
            target = (1 << 31) | (v - ng) if v >= ng else v
            if o in old.get(ti, ()):
                # a game pointer field: in a changed game body it may now name one of the mod's new items
                i = (o - boff) // es if boff <= o < ins else -1
                if i in over and v >= ng:
                    ptrs.append((ti, 2, over.index(i) * es + (o - boff - es * i), target))
                elif v >= ng:
                    raise Unsplittable("a game pointer field outside the body array names a new item")
                continue
            if ins <= o and o + 8 <= ins + delta:
                ptrs.append((ti, 0, o - ins, target))
            elif o >= tail_at:
                ptrs.append((ti, 1, o - tail_at, target))
            else:
                raise Unsplittable("a new pointer field in the game's data")
    piece = {'array': kb, 'esize': es, 'count': added, 'recs': md[ins:ins + delta],
             'over': [(i, md[boff + es * i:boff + es * (i + 1)]) for i in over], 'items': items, 'ptrs': ptrs,
             'tail': md[tail_at:]}
    if coli_build(game, [piece])[0] != mod:
        raise Unsplittable('built back from the game and the bodies, it is not the same file')
    return piece


COLI_HEAD = 36       # version 2; version 3 adds one u32: the size of the changed bodies' runs


def game_records(game, piece):
    """{game body: the game's record} of the bodies a piece changes."""
    v = coli_view(game)
    boff, es = v['items'][piece['array']][1], piece['esize']
    return {i: v['data'][boff + es * i:boff + es * (i + 1)] for i, _ in piece['over']}


def change_runs(game_rec, rec):
    """The bytes a changed game body changes: [(offset, bytes)], each run a maximal stretch of bytes that differ."""
    runs, k = [], 0
    while k < len(rec):
        if rec[k] == game_rec[k]:
            k += 1
            continue
        j = k
        while j < len(rec) and rec[j] != game_rec[j]:
            j += 1
        runs.append((k, bytes(rec[k:j])))
        k = j
    return runs


def runs_bytes(runs):
    """One changed body's runs as a bodies file holds them: u32 count, then per run u16 offset, u16 length, the bytes,
    padded to 4."""
    out = struct.pack('<I', len(runs))
    for o, b in runs:
        out += struct.pack('<HH', o, len(b)) + b + bytes(-len(b) % 4)
    return out


def bodies_bytes(p, game_recs=None):
    """A bodies file (runtime/map_overlay.c, "Collision"): 'XCXB', the version, the counts, then the added body records,
    the changed game bodies' numbers and their changes, the new items, the pointer fields and the tail. Version 3
    (written when a game body is changed and game_recs {body: the game's record} is given) holds each changed body as
    the runs of bytes it changes, applied at load onto the player's own record, so no game record is shipped; version 2
    holds the whole records (and is written when no game body changes, so older builds keep reading such files)."""
    over = p['over']
    if over and game_recs is not None:
        runs = b''.join(runs_bytes(change_runs(game_recs[i], r)) for i, r in over)
        head = struct.pack('<9I', 3, p['array'], p['esize'], p['count'], len(p['items']), len(p['ptrs']),
                           len(p['tail']), len(over), len(runs))
        changes = runs
    else:
        head = struct.pack('<8I', 2, p['array'], p['esize'], p['count'], len(p['items']), len(p['ptrs']),
                           len(p['tail']), len(over))
        changes = b''.join(r for _, r in over)
    return (b'XCXB' + head + p['recs'] + b''.join(struct.pack('<I', i) for i, _ in over) + changes +
            b''.join(struct.pack('<4I', *i) for i in p['items']) + b''.join(struct.pack('<4I', *q) for q in p['ptrs']) +
            p['tail'])


def read_runs(name, data, at, end, nover, esize):
    """The changed bodies' runs of a version 3 file: [[(offset, bytes)]] per changed body; Left when a run is outside
    its record, out of order or past the section."""
    out = []
    for _ in range(nover):
        if at + 4 > end:
            raise Left("%s: its changed bodies' runs don't fit their size" % name)
        n, at, runs, last = u32(data, at), at + 4, [], 0
        for _ in range(n):
            if at + 4 > end:
                raise Left("%s: its changed bodies' runs don't fit their size" % name)
            o, ln = struct.unpack_from('<HH', data, at)
            at += 4
            if not ln or o < last or o + ln > esize or at + ln + (-ln % 4) > end:
                raise Left('%s: a changed body run outside its record' % name)
            runs.append((o, data[at:at + ln]))
            at += ln + (-ln % 4)
            last = o + ln
        out.append(runs)
    if at != end:
        raise Left("%s: its changed bodies' runs don't fill their size" % name)
    return out


def apply_runs(game_rec, runs):
    """A changed game body's record: the player's own record with the mod's runs written over it."""
    r = bytearray(game_rec)
    for o, b in runs:
        r[o:o + len(b)] = b
    return bytes(r)


def read_bodies(name, data):
    """A bodies file read and checked as runtime/map_overlay.c coli_bodies does; Left otherwise. A version 3 file's
    changed bodies come as 'over' [(game body, None)] with 'runs' [[(offset, bytes)]]; expand_over makes the records
    once the game's collision file is at hand."""
    if len(data) > MAX_COLI_FILE:
        raise Left("%s is too big or can't be read" % name)
    if len(data) < COLI_HEAD or data[:4] != b'XCXB':
        raise Left('%s: not a collision bodies file' % name)
    ver = u32(data, 4)
    if ver < 2:
        raise Left('%s: made by an older tools/map_pieces.py (bodies version %d); make it again' % (name, ver))
    if ver > 3:
        raise Left('%s: a newer bodies format (version %d); this build reads versions 2 and 3' % (name, ver))
    head = COLI_HEAD + 4 * (ver == 3)
    if len(data) < head:
        raise Left('%s: not a collision bodies file' % name)
    array, esize, count, ni, nptr, tail, nover = struct.unpack_from('<7I', data, 8)
    recs = esize * count
    csize = u32(data, 36) if ver == 3 else esize * nover
    if head + recs + 4 * nover + csize + 16 * ni + 16 * nptr + tail != len(data):
        raise Left("%s: its counts don't add up to its length" % name)
    if not esize or not (count or nover) or esize % 16 or esize > 4096:
        raise Left('%s: its element size or count is out of range' % name)
    at = head + recs
    idx = list(struct.unpack_from('<%dI' % nover, data, at))
    at += 4 * nover
    if ver == 3:
        runs = read_runs(name, data, at, at + csize, nover, esize)
        over = [(i, None) for i in idx]
    else:
        runs = None
        over = list(zip(idx, [data[at + esize * k:at + esize * (k + 1)] for k in range(nover)]))
    at += csize
    items = [struct.unpack_from('<4I', data, at + 16 * k) for k in range(ni)]
    ptrs = [struct.unpack_from('<4I', data, at + 16 * ni + 16 * k) for k in range(nptr)]
    size = (recs, tail, esize * nover)
    if any(r > 1 or o > size[r] for _, r, o, _ in items) or \
            any(r > 2 or o % 8 or o + 8 > size[r] or (v >> 31 and v & 0x7fffffff >= ni) for _, r, o, v in ptrs):
        raise Left('%s: an item or pointer outside its bodies' % name)
    return {'array': array, 'esize': esize, 'count': count, 'recs': data[head:head + recs], 'over': over,
            'runs': runs, 'items': items, 'ptrs': ptrs, 'tail': data[at + 16 * ni + 16 * nptr:]}


def expand_over(b, data, boff):
    """A version 3 bodies' changed records, from the game's body array (data at boff) and the runs."""
    if b.get('runs') is not None:
        es = b['esize']
        b['over'] = [(i, apply_runs(data[boff + es * i:boff + es * (i + 1)], r)) for (i, _), r in zip(b['over'],
                                                                                                    b['runs'])]
        b['runs'] = None
    return b


def _havok():
    """tools/havok_tag.py and tools/havok_mesh.py (beside this file; python -I leaves its folder off the path)."""
    here = os.path.dirname(os.path.abspath(__file__))
    if here not in sys.path:
        sys.path.insert(0, here)
    import havok_mesh
    import havok_tag
    return havok_tag, havok_mesh


def coli_provenance(piece, mesh_type):
    """Whether a bodies piece's added bodies and mesh shapes were written from fields (tools/havok_tag.py,
    tools/havok_mesh.py) rather than copied from a game file. A Havok record is mostly format constants (no velocity,
    mass -1, ids 0xffff / 0x00ffffff / 0x7fffffff, a mesh's type 7, flags 4, scale 512), so a record written from
    scratch shares byte runs with every game file and a "no game byte runs" rule can't tell copied from written.
    Instead each record is decoded into its fields and rebuilt from them: equal bytes prove that nothing else (a game
    body's material, user data, quality or other fields) came along. A changed game body passes as the runs of bytes it
    changes (bodies version 3); a whole game record (version 2) doesn't. Mesh shapes: the 160-byte header is rebuilt from
    its key bits; the rest of a mesh is its own triangles, sections and trees. mesh_type: the hknpMeshShape type number
    in the game's file. Returns {'bodies', 'bodies_ok', 'meshes', 'meshes_ok', 'other_shapes', 'changed'}."""
    havok_tag, havok_mesh = _havok()
    es, ok = piece['esize'], 0
    for k in range(piece['count'] if es == havok_tag.BODY_SIZE else 0):   # another record size: none rebuilds
        r = piece['recs'][es * k:es * (k + 1)]
        shape, cfi, name = struct.unpack_from('<Q', r, 0)[0], u32(r, 16), struct.unpack_from('<Q', r, 24)[0]
        ok += havok_tag.body_record(
            shape, name, struct.unpack_from('<3f', r, 48), cfi, struct.unpack_from('<4f', r, 64)) == r
    tail, meshes, mok, other = piece['tail'], 0, 0, 0
    for ty, region, off, _ in piece['items']:
        if region != 1 or not (ty >> 24) & havok_tag.ITEM_OBJECT:   # the shapes: objects in the tail
            continue
        if ty & 0xffffff != mesh_type:
            other += 1
            continue
        meshes += 1
        if off + 160 > len(tail):
            continue
        h = havok_mesh._header(tail[off + 28])    # the fields, then the array references as havok_mesh.build sets them
        ref = lambda at: struct.unpack_from('<i', tail, off + at)[0]
        struct.pack_into('<iI', h, 112, ref(112), 2)
        struct.pack_into('<iIII', h, 120, ref(120), 0, u32(tail, off + 128), 0)
        struct.pack_into('<II', h, 136, 0, 1)
        struct.pack_into('<iI', h, 144, ref(144), u32(tail, off + 148))
        mok += tail[off:off + 160] == h
    whole = sum(r is not None for _, r in piece['over']) if piece.get('runs') is None else 0
    return {'bodies': piece['count'], 'bodies_ok': ok, 'meshes': meshes, 'meshes_ok': mok, 'other_shapes': other,
            'changed': len(piece['over']), 'changed_whole': whole}


def provenance_good(v):
    """coli_provenance's verdict: every added record and mesh header written from fields, no other shape type (the
    writer makes mesh shapes only) and no changed game body as a whole record."""
    return v['bodies_ok'] == v['bodies'] and v['meshes_ok'] == v['meshes'] and not v['changed_whole'] and \
        not v['other_shapes']


def provenance_line(name, game, piece):
    """coli_provenance for a piece against the game's collision file, as one report line; (line, all written)."""
    havok_tag, _ = _havok()
    try:
        ents = havok_tag.read_archive(game)
        t = havok_tag.Tag(game[ents[0][0]:ents[0][0] + ents[0][1]])
        mesh_type = t.type_index('hknpMeshShape')
    except (KeyError, ValueError, IndexError, struct.error) as e:
        return 'mapcoli/%s provenance: not judged (the game file has no type table this tool reads: %r)' % (name, e), False
    v = coli_provenance(piece, mesh_type)
    good = provenance_good(v)
    return ('mapcoli/%s provenance: %d of %d added bodies and %d of %d mesh headers written from fields; %d other '
            'shapes; %d game bodies changed%s' % (
                name, v['bodies_ok'], v['bodies'], v['meshes_ok'], v['meshes'], v['other_shapes'], v['changed'],
                ', %d of them as whole game records (bodies version 2: make it again)' % v['changed_whole']
                if v['changed_whole'] else ' (as runs of the bytes they change)' if v['changed'] else ''), good)


def tag_section(tag, flags, payload):
    """A Havok tagfile section: big-endian u32 size | flags << 30, the 4-character tag, the payload."""
    return struct.pack('>I4s', (8 + len(payload)) | (flags << 30), tag.encode()) + payload


def coli_archive(game, ents, tag):
    """A collision file: the game's '1RAS' archive (entries ents) with its first entry replaced by tag; entries padded
    to 128 (sizes count the padding), the file to 2048."""
    hdr = bytearray(game[:ents[0][0]])
    body, pos = bytearray(), len(hdr)
    for i, bl in enumerate([tag] + [game[o:o + s] for o, s in ents[1:]]):
        bl = bytes(bl) + bytes(-len(bl) % 128)
        struct.pack_into('<II', hdr, 160 + 64 * i, pos, len(bl))
        body += bl
        pos += len(bl)
    body += bytes(-pos % 2048)
    struct.pack_into('<I', hdr, 4, len(hdr) + len(body))
    return bytes(hdr) + bytes(body)


def coli_build(game, pieces):
    """The game's collision file with each piece's bodies, top mod first, as runtime/map_overlay.c coli_build: the
    body array grows in place, the game's data after it moves along, each tail goes to the end (16-aligned, or the
    piece's 'align': place_coli's are 64); a game body two pieces change is the higher one's. Returns (file, lost
    [(piece, game body, owner piece)])."""
    g = coli_view(game)
    gi, ng = g['items'], len(g['items'])
    kb, es = pieces[0]['array'], pieces[0]['esize']
    _, boff, bcnt = gi[kb]
    ins = boff + es * bcnt
    delta = sum(len(p['recs']) for p in pieces)
    data, rec_at, tail_at = bytearray(g['data'][:ins]), [], []
    for p in pieces:
        rec_at.append(len(data))
        data += p['recs']
    data += g['data'][ins:]
    for p in pieces:
        data += bytes(-len(data) % p.get('align', 16))
        tail_at.append(len(data))
        data += p['tail']
    data += bytes(-len(data) % 16)
    items = [list(i) for i in gi]
    for k in range(1, ng):
        if items[k][1] >= ins:
            items[k][1] += delta
    items[kb][2] += sum(p['count'] for p in pieces)
    first_new = []
    for j, p in enumerate(pieces):
        first_new.append(len(items))
        for t, r, off, cnt in p['items']:
            items.append([t, (tail_at[j] if r else rec_at[j]) + off, cnt])
    owner, lost = {}, []
    for j, p in enumerate(pieces):   # changed game bodies: the top piece's
        for k, (i, rec) in enumerate(p['over']):
            if owner.setdefault(i, (j, k))[0] != j:
                lost.append((j, i, owner[i][0]))
            else:
                data[boff + es * i:boff + es * (i + 1)] = rec
    lists = [[ti, [o + delta if o >= ins else o for o in pl]] for ti, pl in g['patches']]
    where = {}
    for i, (ti, _) in enumerate(lists):
        where.setdefault(ti, i)
    for j, p in enumerate(pieces):
        for ti, r, off, target in p['ptrs']:
            v = first_new[j] + (target & 0x7fffffff) if target >> 31 else target
            if r == 2:   # in a changed game body: listed already; only the top piece's change is in
                i, k = p['over'][off // es][0], off // es
                if owner[i] == (j, k):
                    struct.pack_into('<Q', data, boff + es * i + off % es, v)
                continue
            at = (tail_at[j] if r else rec_at[j]) + off
            struct.pack_into('<Q', data, at, v)
            if ti not in where:
                where[ti] = len(lists)
                lists.append([ti, []])
            lists[where[ti]][1].append(at)

    sec = tag_section
    item = b''.join(struct.pack('<III', *i) for i in items)
    ptch = b''.join(struct.pack('<II', ti, len(pl)) + struct.pack('<%dI' % len(pl), *sorted(pl)) for ti, pl in lists)
    tag = sec('TAG0', g['top_flags'], g['sdkv'] + sec('DATA', g['data_flags'], bytes(data)) + g['type'] +
              sec('INDX', g['indx_flags'], sec('ITEM', g['item_flags'], item) + sec('PTCH', g['ptch_flags'], ptch)))
    return coli_archive(game, g['ents'], tag), lost


def game_coli(game, name):
    """The game's copy of map/mapcoli/<name>.wihkar in the --game folder, or None."""
    for rel in ('%s.wihkar' % name, 'map__mapcoli__%s.wihkar' % name, 'mapcoli/%s.wihkar' % name):
        p = find_ci(game, rel)
        if p and os.path.isfile(p):
            return readb(p)
    return None


def coli_name(path):
    """mapcoli/<name> for a collision file's path (its name as the archive keys it: lowercase)."""
    base = os.path.basename(path).lower()
    if not base.endswith('.wihkar') or not 0 < len(base) - 7 < 33 or set(base[:-7]) - COLI_CHARS:
        sys.exit('%s: not a map/mapcoli/<name>.wihkar file name' % path)
    return base[:-7]


# ---- reading pieces and combining (the same rules as runtime/map_overlay.c)
WIDTH = {'u8': 1, 'u16': 2, 'u32': 4}
MAX_HEADER = 64 << 20
MAX_PIECES_TXT = 16 << 20
NAV_GROW_MAX = 255    # our own cap (76.5 km at 300 m), well past a region's needs: cell numbers stay under 0xffff
DEVICES = ({'con', 'prn', 'aux', 'nul', 'conin$', 'conout$'} | {'com%d' % i for i in range(10)}
           | {'lpt%d' % i for i in range(10)})


def number(s):
    """A decimal number (digits only), as runtime/map_overlay.c number() reads them; None otherwise."""
    return int(s) if s and len(s) <= 19 and all('0' <= c <= '9' for c in s) else None


def f32(v):
    """v rounded to a 32-bit float, as C's (float) cast."""
    return struct.unpack('<f', struct.pack('<f', v))[0]


def real(s):
    """A plain decimal number (optional sign and fraction, no exponent), at most 1,000,000 in size, as a 32-bit float
    (runtime/map_overlay.c real()); None otherwise."""
    p = s[1:] if s[:1] in '+-' else s
    digits = sum(c.isdigit() and c.isascii() for c in p)
    if not p or any(not (c.isascii() and c.isdigit()) and c != '.' for c in p) or p.count('.') > 1 or \
            not 0 < digits <= 16:
        return None
    d = float(s)
    return f32(d) if -1e6 <= d <= 1e6 else None


def safe_path(p):
    """One plain file name in the pieces folder (runtime/map_overlay.c safe_path): ASCII, no '/' or '~', not '.',
    '..', ending in a dot or space, or a Windows device name (spaces before the extension dropped, as Windows does)."""
    if not p or '/' in p or '~' in p or len(p) >= 200:
        return False
    for seg in p.split('/'):
        if not seg or seg in ('.', '..') or seg[-1] in '. ':
            return False
        if any(ord(c) < 32 or ord(c) > 126 or c in ':\\*?"<>|' for c in seg):
            return False
        if seg.split('.')[0].rstrip(' ').lower() in DEVICES:
            return False
    return True


def safe_name(s):
    return 0 < len(s) < 48 and all(c.isascii() and (c.isalnum() or c in '_.-') for c in s)


def find_ci(base, rel):
    """base/rel with each name matched case-insensitively when the exact one isn't there (map_overlay.c find_ci and
    its listing lookup, listed)."""
    out = base
    for seg in rel.split('/'):
        nxt = os.path.join(out, seg)
        if not os.path.exists(nxt):
            try:
                hit = [n for n in os.listdir(out) if n.lower() == seg.lower()]
            except OSError:
                return None
            if not hit:
                return None
            nxt = os.path.join(out, hit[0])
        out = nxt
    return out


class Left(Exception):
    """A mod's pieces left out, with the reason the game gives."""


def tokens(line):
    return line.replace('\t', ' ').replace('\r', ' ').split(' ')


def parse(folder, game_hash):
    """(ops, adds) of a pieces folder, checked as runtime/map_overlay.c parse checks them; Left('pieces.txt line N:
    ...') for the first bad line. game_hash: {header: (size, xxh64)} of the game's headers."""
    ops, adds, names, made, uses = [], [], set(), set(), set()
    coli = {}   # name -> {'made': (size, xxh64) or None, 'bodies': (file, size, line) or None}, in first-seen order

    def coli_use(s):
        if not s.startswith('mapcoli/'):
            return None
        s = s[8:]
        if not 0 < len(s) < 33 or set(s) - COLI_CHARS:
            return None
        if s not in coli:
            if len(coli) == MAX_COLI:
                return None
            coli[s] = {'made': None, 'bodies': None, 'placed': False}
        return coli[s]
    txt = find_ci(folder, 'pieces.txt')   # found as the runtime finds it
    if not txt or not os.path.isfile(txt):
        raise Left('no pieces.txt')
    try:
        raw = readb(txt) if os.path.getsize(txt) <= MAX_PIECES_TXT else None
    except OSError:
        raw = None
    if raw is None or len(raw) > MAX_PIECES_TXT or b'\0' in raw:
        raise Left("pieces.txt can't be read, is over %d MB or has a NUL byte" % (MAX_PIECES_TXT >> 20))
    first = True
    for n, line in enumerate(raw.split(b'\n'), 1):
        def bad(why):
            raise Left('pieces.txt line %d: %s' % (n, why))
        try:
            line = line.decode('ascii')
        except UnicodeDecodeError:
            line = line.decode('latin-1')   # the C reads bytes: a non-ASCII token fails its own check below
        tok = [t for t in tokens(line.split('#')[0]) if t]
        if not tok:
            continue

        def entry_ok(table, e):
            link = T[table]['link'] or table
            if e.startswith('+'):
                return (link, e[1:]) in names
            v = number(e)
            return v is not None and v <= 0x7fffffff
        if first:
            if len(tok) != 2 or tok[0] != 'xcx-map-pieces':
                bad('not "xcx-map-pieces 1"')
            if tok[1] != '1':
                bad('map pieces of a newer format (version %s); this build reads version 1' % tok[1][:20])
            first = False
        elif tok[0] == 'made-from' and len(tok) == 4 and tok[1].startswith('mapcoli/'):
            u = coli_use(tok[1])
            if u is None:
                bad('collision file %s: a name of [a-z0-9_], and at most %d files' % (tok[1][:48], MAX_COLI))
            if number(tok[2]) is None or len(tok[3]) != 16 or any(c not in '0123456789abcdefABCDEF' for c in tok[3]):
                bad('made-from mapcoli/<name> <size> <xxh64>')
            if u['made']:
                bad('a second made-from line for %s' % tok[1][:48])
            u['made'] = (number(tok[2]), int(tok[3], 16))
        elif tok[0] == 'bodies':
            u = coli_use(tok[1]) if len(tok) == 4 else None
            if u is None or not safe_path(tok[2]) or number(tok[3]) is None:
                bad('bodies mapcoli/<name> <file> <size>')
            if u['bodies']:
                bad('a second bodies line for %s' % tok[1][:48])
            u['bodies'] = (tok[2], number(tok[3]), n)
            ops.append(('bodies', tok[1][8:], tok[2], n))
        elif tok[0] == 'made-from':
            if len(tok) != 4 or tok[1] not in FILES or number(tok[2]) is None or len(tok[3]) != 16 or \
                    any(c not in '0123456789abcdefABCDEF' for c in tok[3]):
                bad('made-from <hd> <size> <xxh64>')
            if (number(tok[2]), int(tok[3], 16)) != game_hash[tok[1]]:
                bad("made for another game version (its %s differs from this game's)" % tok[1])
            made.add(tok[1])
        elif tok[0] == 'grow':
            if len(tok) != 6 or tok[1] != 'winvhe' or tok[2] != 'grid' or number(tok[4]) is None or \
                    number(tok[5]) is None:
                bad('grow winvhe grid 0 <cols> <rows>')
            if tok[3] != '0':
                bad('only navmesh grid 0 grows')
            c, r = number(tok[4]), number(tok[5])
            if not 0 < c <= NAV_GROW_MAX or not 0 < r <= NAV_GROW_MAX:
                bad('grid size: 1 to %d columns and rows' % NAV_GROW_MAX)
            if any(op[0] == 'grow' for op in ops):
                bad('a second grow line')
            ops.append(('grow', c, r, n))
            uses.add('winvhe')
        elif tok[0] == 'add':
            if len(tok) != 4 or tok[2] not in T or T[tok[2]]['file'] != tok[1] or not T[tok[2]]['grows']:
                bad("add <hd> <table> <name>: no such table, or one that can't grow")
            if not safe_name(tok[3]) or (tok[2], tok[3]) in names:
                bad('added name: [A-Za-z0-9_.-], under 48, once')
            names.add((tok[2], tok[3]))
            adds.append((tok[1], tok[2], tok[3]))
            uses.add(tok[1])
        elif tok[0] in ('set', 'chunk'):
            chunk = tok[0] == 'chunk'
            if not (len(tok) == 7 or (len(tok) == 8 and not chunk)):
                bad('%s: wrong number of fields' % tok[0])
            if tok[2] not in T or T[tok[2]]['file'] != tok[1]:
                bad('no table %s in %s' % (tok[2][:40], tok[1][:10]))
            uses.add(tok[1])
            es = T[tok[2]]['esize']
            if not entry_ok(tok[2], tok[3]):
                bad('entry %s: not a number or an added name' % tok[3][:48])
            at = number(tok[4])
            if at is None or at >= es:
                bad('field %s outside the entry' % tok[4][:20])
            if chunk:
                if at + 8 > es:
                    bad("the pair at %d doesn't fit in the entry" % at)
                if not safe_path(tok[5]):
                    bad('file %s: not a plain path in the pieces folder' % tok[5][:60])
                if number(tok[6]) is None or number(tok[6]) > 0xffffffff:
                    bad('size %s' % tok[6][:20])
            else:
                w = WIDTH.get(tok[5])
                if not w or at + w > es:
                    bad('width %s at %d' % (tok[5][:8], at))
                if tok[6].startswith('@'):
                    vt, colon, ve = tok[6][1:].partition(':')
                    if not colon:
                        bad('value %s: @<table>:<entry>' % tok[6][:60])
                    if vt not in T or T[vt]['file'] != tok[1] or not entry_ok(vt, ve):
                        bad('value: no entry %s' % ve[:48])
                    if T[vt]['kind'] == 'cells':
                        bad("value: a navmesh cell's number is not a value a field holds")
                    if len(tok) == 8 and (number(tok[7]) is None or number(tok[7]) > 0xffff):
                        bad('bias %s (0 to 65535)' % tok[7][:20])
                else:
                    if len(tok) != 7 or number(tok[6]) is None:
                        bad('value %s' % tok[6][:20])
                    if number(tok[6]) >> (8 * w):
                        bad('value %s too big for %s' % (tok[6][:20], tok[5]))
            ops.append(tuple(tok + [n]))
        elif tok[0] == 'place':
            # place wismhd group <entry> <prop> <x> <y> <z> <yaw> <scale> <base|origin> [coli <name>]
            shape = len(tok) == 11 or (len(tok) == 13 and tok[11] == 'coli')
            v = [real(t) for t in tok[5:10]] if shape else [None]
            prop = number(tok[4]) if shape else None
            if not shape or tok[1] != 'wismhd' or tok[2] != 'group' or not entry_ok('group', tok[3]) or \
                    prop is None or prop > 0xffff or tok[10] not in ('base', 'origin') or None in v:
                bad('place wismhd group <entry> <prop> <x> <y> <z> <yaw> <scale> <base|origin> [coli <name>] '
                    '(numbers like -5200.5)')
            if not f32(0.01) <= v[4] <= f32(100.0):
                bad('place: scale %s outside 0.01 to 100' % tok[9][:20])
            cn = None
            if len(tok) == 13:   # the collision file the prop's collision is in, a game group's (whose instance it is)
                u = coli_use('mapcoli/' + tok[12][:40])
                if u is None:
                    bad('place: coli %s: a name of [a-z0-9_], and at most %d files' % (tok[12][:40], MAX_COLI))
                if tok[3].startswith('+'):
                    bad("place: coli copies a game group's collision; %s is an added group" % tok[3][:48])
                u['placed'] = True
                cn = tok[12]
            ops.append(('place', tok[3], prop) + tuple(v) + (tok[10] == 'base', cn, n))
            uses.add('wismhd')
        elif tok[0] == 'ground':
            # ground wismhd group <entry> <material> <file> <x> <y> <z>
            v = [real(t) for t in tok[6:9]] if len(tok) == 9 else [None]
            mat = number(tok[4]) if len(tok) == 9 else None
            if None in v or tok[1] != 'wismhd' or tok[2] != 'group' or not entry_ok('group', tok[3]) or \
                    mat is None or mat > 0xffff:
                bad('ground wismhd group <entry> <material> <file> <x> <y> <z> (numbers like -5200.5)')
            if not safe_path(tok[5]):
                bad('file %s: not a plain path in the pieces folder' % tok[5][:60])
            if sum(op[0] == 'ground' for op in ops) == MAX_SITES:
                bad('more than %d ground lines' % MAX_SITES)
            ops.append(('ground', tok[3], mat, tok[5], tuple(v), n))
            uses.add('wismhd')
        elif tok[0] == 'fix':
            if len(tok) != 7 or tok[4] not in T:
                bad('fix <file> <at> <u16|u32> <table> <entry> <recorded>')
            if T[tok[4]]['kind'] == 'cells':
                bad("fix: a navmesh cell's number is not a value a file holds")
            if not safe_path(tok[1]):
                bad('file %s' % tok[1][:60])
            if number(tok[2]) is None or number(tok[2]) > 0xffffffff or tok[3] not in ('u16', 'u32'):
                bad('at %s / width %s' % (tok[2][:20], tok[3][:8]))
            rec = number(tok[6])
            if not entry_ok(tok[4], tok[5]) or rec is None or rec >> (8 * WIDTH[tok[3]]):
                bad('entry %s / recorded %s' % (tok[5][:48], tok[6][:20]))
            ops.append(tuple(tok + [n]))
        else:
            bad('unknown line "%s"' % tok[0][:20])
    if first:
        raise Left('pieces.txt is empty')
    for f in FILES:
        if f in uses and f not in made:
            raise Left('pieces.txt has no made-from line for %s' % f)
    for name, u in coli.items():
        if (u['bodies'] or u['placed']) and not u['made']:
            raise Left('pieces.txt has no made-from line for mapcoli/%s' % name)
    # a place line's collision file with the made-from line naming it: (name, (size, xxh64))
    ops = [op[:9] + ((op[9], coli[op[9]]['made']), op[10]) if op[0] == 'place' and op[9] else op for op in ops]
    return ops, adds, {k: v for k, v in coli.items() if v['bodies']}


def check_files(folder, ops):
    """{file: info} for every file the lines name, checked as runtime/map_overlay.c check_files checks them; Left
    otherwise. Only the files whose bytes the runtime looks at in its build (map chunks, fix targets, bodies and ground
    files) have their xbc1 header checked; a navmesh tile is checked by its size."""
    eager = {op[5] for op in ops if op[0] == 'chunk' and op[1] == 'wismhd'} | \
        {op[1] for op in ops if op[0] == 'fix'} | {op[2] for op in ops if op[0] == 'bodies'} | \
        {op[3] for op in ops if op[0] == 'ground'}
    info = {}
    for op in ops:
        name = op[5] if op[0] == 'chunk' else op[1] if op[0] == 'fix' else op[2] if op[0] == 'bodies' else \
            op[3] if op[0] == 'ground' else None
        if name is None or name in info:
            continue
        path = find_ci(folder, name)
        if not path or not os.path.isfile(path):
            raise Left('%s is missing or not a file' % name)
        data = readb(path)
        if not data:
            raise Left("%s is empty or can't be read" % name)
        x = {'path': path, 'data': data, 'xbc1': False, 'zlib': False, 'un': 0}
        if name in eager and len(data) >= 48 and data[:4] == b'xbc1':
            if 48 + u32(data, 12) > len(data):
                raise Left('%s: its xbc1 header says more data than the file has' % name)
            x.update(xbc1=True, zlib=u32(data, 4) == 1, un=u32(data, 8))
        info[name] = x
    chunked = {op[5] for op in ops if op[0] == 'chunk'}
    for op in ops:
        why = None
        if op[0] == 'chunk':
            x = info[op[5]]
            if op[1] == 'wismhd' and (not x['xbc1'] or x['un'] != int(op[6])):
                why = "is not an xbc1 chunk of the line's unpacked size"
            elif op[1] == 'winvhe' and int(op[6]) > len(x['data']):
                why = "is shorter than the line's size"
            name = op[5]
        elif op[0] == 'fix':
            x, name = info[op[1]], op[1]
            if name not in chunked:
                why = 'has a fix line but no chunk line'
            elif int(op[2]) + WIDTH[op[3]] > (x['un'] if x['xbc1'] else len(x['data'])):
                why = 'has a fix line past its end'
            elif x['xbc1'] and not x['zlib']:
                why = 'has a fix line but is not a zlib xbc1 chunk'
        if why:
            raise Left('pieces.txt line %d: %s %s' % (op[-1], name, why))
    return info


def check_bodies(info, coli):
    """{name: bodies} of the mod's bodies lines, each file checked as runtime/map_overlay.c check_files does."""
    out = {}
    for name, u in coli.items():
        fn, size, line = u['bodies']
        if len(info[fn]['data']) != size:
            raise Left("pieces.txt line %d: %s is not the line's size" % (line, fn))
        out[name] = dict(read_bodies(fn, info[fn]['data']), made=u['made'], file=fn)
    return out


def check_grounds(info, ops):
    """The mod's ground files, each checked as runtime/map_overlay.c check_files does; info gets the vertex data chunks
    each is built into ('chunks') and
    their size at 32 bytes a vertex ('size')."""
    for op in ops:
        if op[0] == 'ground' and 'chunks' not in info[op[3]]:
            try:
                tiles = read_ground(op[3], info[op[3]]['data'])[1]
                info[op[3]].update(chunks=ground_chunks(tiles), size=ground_size(tiles))
            except GroundError as e:
                raise Left(e.args[0])


def mod_id(folder):
    """<mod>/romfs/map/ma9990.pieces -> <mod> (the id the game's lines name)."""
    return os.path.basename(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(folder)))))


# ---- growing navmesh grid 0 (runtime/map_overlay.c "Growing the navmesh grid")
def nav_read(h):
    """Grid 0 and its two long-range tables in the game's nav header h, as runtime/map_overlay.c nav_read: a dict; the
    string 'none' when the header has no grid 0; None when it isn't laid out as the grow expects (the why is the
    caller's)."""
    try:
        if len(h) < 32:
            return 'none'
        gcount, goff = table_at(h, 'grid')
    except struct.error:   # as the overlay's table_at: no grid table
        return 'none'
    try:
        if not gcount or goff + 64 * gcount > len(h):
            return 'none'
        gc, gr, tile = struct.unpack_from('<IIf', h, goff)
        cells, ncells = struct.unpack_from('<II', h, goff + 36)
        loff, lcount = struct.unpack_from('<II', h, 24)
        if not (gc and gr and ncells == gc * gr and cells + 2 * ncells <= len(h) and lcount and
                loff + 24 * lcount <= len(h) and 0 < tile < 1e6):
            return None
        marks = list(struct.unpack_from('<%dI' % (6 * lcount), h, loff))
        marks += [u32(h, goff + 64 * g + w) for g in range(gcount) for w in (36, 48)]
        marks += [u32(h, 4 * w) for w in (2, 4, 6)]
        nv = {'gc': gc, 'gr': gr, 'c': gc, 'r': gr, 'tile': tile, 'grid': goff, 'list': loff, 'src': [], 'size': []}
        for k in range(2):
            src = u32(h, loff + 4 * k)
            end = min([v for v in marks if src < v < len(h)] + [len(h)])
            if not (src >= 32 and src + 16 <= end and struct.unpack_from('<2I', h, src) == (gc, gr) and
                    u32(h, src + 12) == ncells and u32(h, src + 8) >= 16 and src + u32(h, src + 8) + 2 * ncells <= end):
                return None
            nv['src'].append(src)
            nv['size'].append(end - src)
        return nv
    except struct.error:
        return None


def nav_end(nv, end):
    """The header's end after nav_build puts the grown grid's tables after end."""
    if not nv or (nv['c'], nv['r']) == (nv['gc'], nv['gr']):
        return end
    cells = 2 * nv['c'] * nv['r']
    end += -end % 16 + cells
    for k in range(2):
        end += -end % 16 + nv['size'][k]
        end += -end % 16 + cells
    return end


def nav_cell(nv, grow, e):
    """cells0 entry e of a mod whose grow line is grow ((cols, rows) or None), as the built grid's entry; 0xffffffff
    for a cell outside the mod's grid."""
    if not nv or (nv['c'], nv['r']) == (nv['gc'], nv['gr']):
        return e
    w, hgt = grow or (nv['gc'], nv['gr'])
    return 0xffffffff if e >= w * hgt else e // w * nv['c'] + e % w


def nav_build(h, game, nv):
    """Grid 0 grown in header h (a bytearray, appended to): its cell table and long-range tables after the end, as
    runtime/map_overlay.c nav_build. The cell table's offset, or None when nothing grows."""
    if not nv or (nv['c'], nv['r']) == (nv['gc'], nv['gr']):
        return None
    c, r, gc, gr = nv['c'], nv['r'], nv['gc'], nv['gr']

    def rebuilt(old_at):
        out = bytearray(2 * c * r)
        for y in range(gr):
            out[2 * y * c:2 * y * c + 2 * gc] = game[old_at + 2 * y * gc:old_at + 2 * (y + 1) * gc]
        return out
    g = nv['grid']
    h += bytes(-len(h) % 16)
    at = len(h)
    h += rebuilt(u32(game, g + 36))
    mx = struct.unpack_from('<f', h, g + 12)[0] + (c - gc) * nv['tile']
    mz = struct.unpack_from('<f', h, g + 20)[0] + (r - gr) * nv['tile']
    struct.pack_into('<II', h, g, c, r)
    struct.pack_into('<f', h, g + 12, mx)
    struct.pack_into('<f', h, g + 20, mz)
    struct.pack_into('<II', h, g + 36, at, c * r)
    for k in range(2):
        src, size = nv['src'][k], nv['size'][k]
        h += bytes(-len(h) % 16)
        dst = len(h)
        h += game[src:src + size]
        h += bytes(-len(h) % 16)
        arr = len(h)
        h += rebuilt(src + u32(game, src + 8))
        struct.pack_into('<4I', h, dst, c, r, arr - dst, c * r)
        struct.pack_into('<I', h, nv['list'] + 4 * k, dst)
    return at


NAV_FIELDS = ((0, 16), (20, 28), (32, 44))   # grid 0's size, tile, corners and cell table: the grow builds them


def nav_field(op):
    """A set or chunk line on a field of grid 0 the grow builds, as runtime/map_overlay.c nav_field."""
    if op[0] not in ('set', 'chunk') or op[2] != 'grid' or number(op[3]) != 0:
        return False
    at = int(op[4])
    end = at + (8 if op[0] == 'chunk' else WIDTH[op[5]])
    return any(at < hi and end > lo for lo, hi in NAV_FIELDS)


def nav_owner(gh, parsed, names, report):
    """runtime/map_overlay.c nav_owner: the top used mod that grows grid 0 or sets its built fields has them; the
    lower mods' lines over them are left out, line by line. (nav_read's dict or None, the set of (mod, line) left
    out)."""
    nav, top, top_grows, drop = None, None, False, set()
    for k, (ops, _, _) in enumerate(parsed):
        g = next((op for op in ops if op[0] == 'grow'), None)
        if g and nav is None:
            nv = nav_read(bytes(gh['winvhe']))
            nav = nv if isinstance(nv, dict) else None
        grows = bool(g) and nav is not None and (g[1] > nav['gc'] or g[2] > nav['gr'])
        sets = [op for op in ops if nav_field(op)]
        if top is None:
            if not grows and not sets:
                continue
            top, top_grows = k, grows
            if grows and sets:
                drop |= {(k, op[-1]) for op in sets}
                report.append("%s: navmesh grid 0's size, tile, corners and cell table are built by its own grow "
                              "line; its change to them is left out" % names[k])
        elif top_grows and sets:
            drop |= {(k, op[-1]) for op in sets}
            report.append("%s: navmesh grid 0's size, tile, corners and cell table are built by %s's grow line (a "
                          "higher mod); %s's change to them is left out" % (names[k], names[top], names[k]))
        elif not top_grows and grows:
            drop |= {(k, op[-1]) for op in ops if op[0] == 'grow' or (op[0] == 'set' and op[2] == 'cells0')}
            report.append("%s: navmesh grid 0's size, tile, corners and cell table are %s's (a higher mod); %s's "
                          "grow line and navmesh cell changes are left out" % (names[k], names[top], names[k]))
    return nav, drop


def nav_grow(game, cols, rows):
    """The game's nav header with grid 0 grown to cols x rows and nothing else changed (what make compares an edited
    header against)."""
    nv = nav_read(game)
    if not isinstance(nv, dict):
        return None
    nv['c'], nv['r'] = cols, rows
    h = bytearray(game)
    nav_build(h, game, nv)
    return h


def plan(gh, gsize, mods, parsed, report):
    """One attempt, as runtime/map_overlay.c plan(): (count, off, extra, owner, placed, blobs) or Left(k, why) naming
    the mod to leave out before trying again."""
    count = {}
    for n in T:
        try:
            count[n] = table_at(gh[T[n]['file']], n)
        except struct.error:
            count[n] = None
    extra, index = {n: 0 for n in T}, {}
    nav, drop = nav_owner(gh, parsed, [mod_id(m) for m in mods], report)
    grows = {}   # each mod's grow line; nav: grid 0 (nav_read, with the built size)
    for k, (ops, adds, info) in enumerate(parsed):
        for f, name, nm in adds:
            if count[name] is None or any(t['link'] == name and (count[t['name']] or (None,))[0] != count[name][0]
                                          for t in T.values()):
                raise Left(k, "adds to %s, which this game's header can't grow" % name)
            index[(k, name, nm)] = count[name][0] + extra[name]
            extra[name] += 1
        grow = [op for op in ops if op[0] == 'grow' and (k, op[-1]) not in drop]
        if grow:
            if nav is None:
                nav = nav_read(bytes(gh['winvhe']))
                if nav == 'none':
                    raise Left(k, "grows navmesh grid 0, but this game's navmesh header has no grid 0")
                if nav is None:
                    raise Left(k, "grows navmesh grid 0, but this game's navmesh header isn't laid out as the grow "
                                  "expects")
            c, r = grow[0][1], grow[0][2]
            if c < nav['gc'] or r < nav['gr']:
                raise Left(k, "its grow line makes navmesh grid 0 smaller than this game's (%d x %d)" % (nav['gc'],
                                                                                                       nav['gr']))
            nav['c'], nav['r'] = max(nav['c'], c), max(nav['r'], r)
            grows[k] = (c, r)
        for f in FILES:
            size = len(gh[f])
            for n in file_tables(f):
                e = extra[T[n]['link']] if T[n]['link'] else extra[n]
                if e:
                    size += (-size % 16) + (count[n][0] + e) * T[n]['esize']
            if f == 'winvhe':
                size = nav_end(nav, size)
            if size > MAX_HEADER:
                raise Left(k, 'its added entries would make the %s header too big' % f)
    # sites (runtime/map_overlay.c plan_sites): the placements, top mod first, by source group and spot; each site
    # gets the next added group entry. After a mod's placements, each of its ground lines is a site of its own, which gets
    # the next added propvd entries too
    sites, total = [], 0

    def site_new(k, src, x, z):
        if len(sites) == MAX_SITES:
            raise Left(k, 'its placements and grounds would make more than %d sites with the mods above it' % MAX_SITES)
        sites.append({'src': src, 'dst': count['group'][0] + extra['group'], 'x': x, 'z': z, 'p': [], 'who': [],
                      'mods': [], 'coli': [], 'ground': None})
        extra['group'] += 1
        return sites[-1]
    for k, (ops, _, info) in enumerate(parsed):
        for op in ops:
            if op[0] != 'place':
                continue
            if count['group'] is None or (not op[1].startswith('+') and int(op[1]) >= count['group'][0]):
                raise Left(k, "pieces.txt line %d: no such entry in this game's group" % op[-1])
            total += 1
            if total > MAX_PLACES:
                raise Left(k, 'its placements would pass %d with the mods above it' % MAX_PLACES)
            src = index[(k, 'group', op[1][1:])] if op[1].startswith('+') else int(op[1])
            x, z = op[3], op[5]
            t = next((t for t in sites if not t['ground'] and t['src'] == src and abs(t['x'] - x) <= SITE_REACH and
                      abs(t['z'] - z) <= SITE_REACH), None)
            if t is None:
                t = site_new(k, src, x, z)
            t['p'].append(op[2:9])
            t['who'].append((k, op[-1]))
            t['coli'].append(op[9])
            if k not in t['mods']:
                t['mods'].append(k)
        for op in ops:
            if op[0] != 'ground':
                continue
            if count['group'] is None or (not op[1].startswith('+') and int(op[1]) >= count['group'][0]):
                raise Left(k, "pieces.txt line %d: no such entry in this game's group" % op[-1])
            if count['propvd'] is None:
                raise Left(k, "pieces.txt line %d: this game's header has no propvd table" % op[-1])
            src = index[(k, 'group', op[1][1:])] if op[1].startswith('+') else int(op[1])
            t = site_new(k, src, op[4][0], op[4][2])
            t['mods'].append(k)
            nvd = len(info[op[3]]['chunks'])
            t['ground'] = dict(material=op[2], file=op[3], data=info[op[3]]['data'], pos=op[4], line=op[-1],
                               size=info[op[3]]['size'],
                               vdi=count['propvd'][0] + extra['propvd'], nvd=nvd)
            extra['propvd'] += nvd
    if sites:
        size = len(gh['wismhd'])
        for n in file_tables('wismhd'):
            e = extra[T[n]['link']] if T[n]['link'] else extra[n]
            if e:
                size += (-size % 16) + (count[n][0] + e) * T[n]['esize']
        if size > MAX_HEADER:
            raise Left(sites[-1]['mods'][0], 'its placements and grounds would make the wismhd header too big')
    for n, t in T.items():
        if t['link']:
            extra[n] = extra[t['link']]
    if nav and (nav['c'], nav['r']) != (nav['gc'], nav['gr']):
        count['cells0'] = (nav['c'] * nav['r'], count['cells0'][1])

    def idx(k, name, e):
        if e.startswith('+'):
            return index[(k, T[name]['link'] or name, e[1:])]
        return int(e)

    def ent(k, name, e):   # the entry a line changes, as numbered in the built header (a cell of the grown grid)
        if name == 'cells0' and not e.startswith('+'):
            return nav_cell(nav, grows.get(k), int(e))
        return idx(k, name, e)
    owner, told = {}, set()
    for k, (ops, _, _) in enumerate(parsed):
        for op in ops:
            if op[0] not in ('set', 'chunk') or (k, op[-1]) in drop:
                continue
            ref = op[0] == 'set' and op[6].startswith('@')
            vt, _, ve = op[6][1:].partition(':') if ref else (None, None, None)
            if count[op[2]] is None or (not op[3].startswith('+') and ent(k, op[2], op[3]) >= count[op[2]][0]) or \
                    (ref and not ve.startswith('+') and int(ve) >= count[vt][0]):
                raise Left(k, "pieces.txt line %d: no such entry in this game's %s" % (
                    op[-1], vt if ref and not ve.startswith('+') and int(ve) >= count[vt][0] else op[2]))
            if op[3].startswith('+'):
                continue
            key = (op[2], ent(k, op[2], op[3]))
            if owner.setdefault(key, k) != k and (key, k) not in told:
                told.add((key, k))
                report.append("%s: %s %d is %s's (a higher mod); %s's change to it is left out" % (
                    mod_id(mods[k]), op[2], int(op[3]), mod_id(mods[owner[key]]), mod_id(mods[k])))
    end = dict(gsize)
    placed, blobs = {}, {}
    for k, (ops, _, info) in enumerate(parsed):
        def kept(op):
            return (k, op[-1]) not in drop and (op[3].startswith('+') or owner[(op[2], ent(k, op[2], op[3]))] == k)
        for op in ops:
            ref = op[0] == 'fix' or (op[0] == 'set' and op[6].startswith('@') and kept(op))
            if not ref:
                continue
            if op[0] == 'fix':
                vt, ve, w, bias = op[4], op[5], WIDTH[op[3]], 0
            else:
                (vt, _, ve), w = op[6][1:].partition(':'), WIDTH[op[5]]
                bias = int(op[7]) if len(op) > 8 else 0
            if not ve.startswith('+') and int(ve) >= count[vt][0]:
                raise Left(k, "pieces.txt line %d: no such entry in this game's %s" % (op[-1], vt))
            v = idx(k, vt, ve) + bias
            if v >= (0xffffffff if w == 4 else (1 << (8 * w)) - 1):
                raise Left(k, "pieces.txt line %d: entry number %d doesn't fit in %d bytes" % (op[-1], v, w))
        fixes = [op for op in ops if op[0] == 'fix']
        for op in ops:
            if op[0] != 'chunk' or not kept(op) or (k, op[1], op[5]) in placed:
                continue
            fn = op[5]
            mine = [x for x in fixes if x[1] == fn]
            blob, patched = info[fn]['data'], False
            if any(idx(k, x[4], x[5]) != int(x[6]) for x in mine):
                try:
                    blob = patch(blob, [(int(x[2]), x[3], idx(k, x[4], x[5])) for x in mine])
                except (zlib.error, struct.error):
                    raise Left(k, "%s can't be read or unpacked" % fn)
                patched = True
            p = end[op[1]] + (-end[op[1]] % ALIGN)
            if p + len(blob) > 0xffffffff:
                raise Left(k, 'its pieces would take the %s data past 4 GB' % op[1])
            placed[(k, op[1], fn)] = p
            end[op[1]] = p + len(blob)
            blobs[(k, op[1], fn)] = (blob, patched)
    return count, extra, (idx, ent, nav, drop), owner, placed, blobs, sites


def build_sites(game, gsize, head, layout, sites, mods, report, creqs=None):
    """runtime/map_overlay.c place_sites: each site's chunk built from its source group's chunk (as the built header
    has it) into an added group entry, its chunk served after the data; sites in source group order. Updates head and
    layout; False when map pieces go off (no group reads to make a site's entry one that draws nothing). creqs gets
    the placements made whose collision is wanted: (mod, line, group, (coli name, made), place, place_source)."""
    c, off = table_at(head, 'group')
    end = [max([gsize['wismhd']] + [p + n for p, n, *_ in layout['wismhd']])]

    def data_read(at, n):   # map_overlay.c data_read: inside the game's bytes or one piece, else None
        if at + n <= gsize['wismhd']:
            with open(game_file(game, 'wismda'), 'rb') as f:
                f.seek(at)
                b = f.read(n)
            return b if len(b) == n else None
        for p, ln, m, fn, blob, _ in layout['wismhd']:
            if p <= at and at + n <= p + ln:
                return blob[at - p:at - p + n]
        return None

    def entry_chunk(table, pair, g):   # map_overlay.c entry_chunk: (unpacked chunk, None) or (None, why)
        cnt, at0 = table_at(head, table)
        if g >= cnt:
            return None, '%s %d is not in the header' % (table, g)
        at = u32(head, at0 + T[table]['esize'] * g + pair)
        head_ = data_read(at, 48)
        if head_ is None or head_[:4] != b'xbc1' or u32(head_, 4) != 1 or u32(head_, 8) > MAX_CHUNK or \
                not 6 <= u32(head_, 12) <= MAX_PACKED:
            return None, "%s %d's chunk is not a zlib xbc1 chunk" % (table, g)
        more = data_read(at + 48, u32(head_, 12))
        if more is None:
            return None, "%s %d's chunk can't be read or unpacked" % (table, g)
        chunk = head_ + more
        un, packed = u32(chunk, 8), u32(chunk, 12)
        z = zlib.decompressobj(-15)   # the deflate stream alone, as mod_inflate reads it
        try:
            body = z.decompress(chunk[50:48 + packed - 4], un + 1) if len(chunk) >= 48 + packed else None
        except zlib.error:
            body = None
        if body is None or len(body) != un or not z.eof:
            return None, "%s %d's chunk can't be read or unpacked" % (table, g)
        return body, None

    def group_chunk(g):
        return entry_chunk('group', 52, g)

    def serve(blob, name):   # map_overlay.c serve_site: the offset, or None past 4 GB
        p = end[0] + (-end[0] % ALIGN)
        if p + len(blob) > 0xffffffff:
            return None
        end[0] = p + len(blob)
        layout['wismhd'].append((p, len(blob), 'placed', name, blob, False))
        return p

    def site_entry(t, lo, hi, reach, p, n):   # map_overlay.c site_entry
        e = bytearray(head[off + 64 * t['src']:off + 64 * t['src'] + 64])
        ce = [f32(f32(lo[i] + hi[i]) / 2) for i in range(3)]
        struct.pack_into('<9f', e, 0, *(list(hi) + list(lo) + ce))
        if reach > struct.unpack_from('<f', e, 48)[0]:
            struct.pack_into('<f', e, 48, reach)
        struct.pack_into('<II', e, 52, p, n)
        head[off + 64 * t['dst']:off + 64 * t['dst'] + 64] = e

    def ground_site(t, src):   # map_overlay.c ground_site: why it isn't made, or None
        nonlocal bytes_
        g = t['ground']
        try:
            tmpl = ground_template(src, g['material'])[2]
            if bytes_ + g['size'] > MAX_SITE_BYTES:
                return 'the sites would hold more than %d MB' % (MAX_SITE_BYTES >> 20)
            svd, why = entry_chunk('propvd', 0, tmpl)
            if svd is None:
                return why
            out, vds, lo, hi = ground_group(src, svd, g['data'], g['material'], g['pos'], g['vdi'])
        except GroundError as e:
            return e.args[0]
        blobs = [stored_xbc1(b, b'placed') for b in [out] + vds]
        if bytes_ + sum(map(len, blobs)) > MAX_SITE_BYTES:
            return 'the sites would hold more than %d MB' % (MAX_SITE_BYTES >> 20)
        p = end[0]
        for b in blobs:
            p += -p % ALIGN + len(b)
        if p > 0xffffffff:
            return 'the map data would pass 4 GB'
        at = [serve(b, 'group-%d' % t['dst'] if not i else 'propvd-%d' % (g['vdi'] + i - 1)) for i, b in enumerate(blobs)]
        bytes_ += sum(map(len, blobs))
        site_entry(t, lo, hi, struct.unpack_from('<f', g['data'], 12)[0], at[0], len(out))
        for i, v in enumerate(vds):
            struct.pack_into('<II', head, voff + 8 * (g['vdi'] + i), at[1 + i], len(v))
        report.append('%s: ground %s (%d tiles) drawn at (%.0f, %.0f) with material %d of group %d as group %d' % (
            mod_id(mods[t['mods'][0]]), g['file'], u32(g['data'], 8), t['x'], t['z'], g['material'], t['src'], t['dst']))
        report.append('group %d built (%d bytes, xxh64 %016x), with vertex data %d to %d (%d bytes)' % (
            t['dst'], len(out), xxh64(blobs[0]), g['vdi'], g['vdi'] + g['nvd'] - 1, sum(map(len, blobs[1:]))))
        return None

    def site_nothing(t, src):   # map_overlay.c site_nothing: t's entry made one that draws nothing; False if it can't be
        nonlocal empty
        cands = [-1] + list(range(len(order)))
        for ci in cands:   # the empty group: from this source, else the others in turn
            if empty is not None:
                break
            g = t['src'] if ci < 0 else sites[order[ci]]['src']
            if (src is None) if ci < 0 else (g == t['src'] or (ci > 0 and g == sites[order[ci - 1]]['src'])):
                continue
            gc = src if ci < 0 else group_chunk(g)[0]
            try:
                eo = place_group(gc, [])[0] if gc is not None else None
            except PlaceError:
                eo = None
            if eo is None:
                continue
            p = serve(stored_xbc1(eo, b'placed'), 'empty')
            if p is None:
                break
            empty = (p, len(eo), g)
            report.append('the empty group built from group %d (%d bytes)' % (g, len(eo)))
        if empty is None:
            report.append("group %d can't be made one that draws nothing; map pieces off" % t['dst'])
            return False
        dst_e = off + 64 * t['dst']
        e = bytearray(head[off + 64 * empty[2]:off + 64 * empty[2] + 64])
        e[0:36] = bytes(36)
        struct.pack_into('<II', e, 52, empty[0], empty[1])
        head[dst_e:dst_e + 64] = e
        if t['ground'] and t['ground']['vdi']:   # its vertex data entries: copies of the first
            at = voff + 8 * t['ground']['vdi']
            head[at:at + 8 * t['ground']['nvd']] = head[voff:voff + 8] * t['ground']['nvd']
        return True
    voff = table_at(head, 'propvd')[1] if any(t['ground'] for t in sites) else 0
    order = sorted(range(len(sites)), key=lambda k: sites[k]['src'])
    src, why_src, bytes_, empty = None, '', 0, None   # empty: (offset, unpacked size, group made from)
    for oi, k in enumerate(order):
        t = sites[k]
        ids = [mod_id(mods[m]) for m in t['mods']]
        who = ', '.join(ids[:4]) + (' and %d more' % (len(ids) - 4) if len(ids) > 4 else '')
        if not oi or t['src'] != sites[order[oi - 1]]['src']:
            src, why_src = group_chunk(t['src'])
        if t['ground']:
            why = ground_site(t, src) if src is not None else why_src
            if why is not None:
                report.append('%s: pieces.txt line %d left out: %s; group %d draws nothing' % (
                    who, t['ground']['line'], why, t['dst']))
                if not site_nothing(t, src):
                    return False
            continue
        why, out, left = why_src, None, []
        if src is not None:
            try:
                out, lo, hi, left = place_group(src, t['p'])
            except PlaceError as e:
                why = e.args[0]
        made = sum(1 for v in left if not v)
        for j, v in enumerate(left):
            if v:
                m, line = t['who'][j]
                report.append('%s: pieces.txt line %d left out: %s (group %d)' % (
                    mod_id(mods[m]), line, PLACE_LEFT_WHY[v] % t['p'][j][0], t['src']))
        reqs = []   # the placements made whose collision is wanted, kept once the site is served
        for j, v in enumerate(left):
            if out is not None and not v and t['coli'][j]:
                s = place_source(src, t['p'][j])
                if s is not None:
                    reqs.append((t['who'][j][0], t['who'][j][1], t['src'], t['coli'][j], t['p'][j], s))
        if out is not None and not made:
            why = 'none of them can be made'
        if out is not None and made:
            blob = stored_xbc1(out, b'placed')
            p = None if bytes_ + len(blob) > MAX_SITE_BYTES else serve(blob, 'group-%d' % t['dst'])
            if p is not None:
                bytes_ += len(blob)
                site_entry(t, lo, hi, 0, p, len(out))
                report.append('%s: %d model%s placed from group %d at (%.0f, %.0f) as group %d' % (
                    who, made, '' if made == 1 else 's', t['src'], t['x'], t['z'], t['dst']))
                report.append('group %d built (%d bytes, xxh64 %016x)' % (t['dst'], len(out), xxh64(blob)))
                if creqs is not None:
                    creqs += reqs
                continue
            why = 'the sites would hold more than %d MB' % (MAX_SITE_BYTES >> 20) if \
                bytes_ + len(blob) > MAX_SITE_BYTES else 'the map data would pass 4 GB'
        np_ = len(t['p'])
        report.append('%s: %d placement%s from group %d left out: %s; group %d draws nothing' % (
            who, np_, '' if np_ == 1 else 's', t['src'], why, t['dst']))
        if not site_nothing(t, src):
            return False
    layout['wismhd'].sort(key=lambda r: r[0])
    return True


def combine(game, mods, built_sites=None):
    """mods: pieces folders, top first. The same rules as runtime/map_overlay.c: a mod is used whole or left out (a bad
    line, a file that is missing or doesn't match its line, an entry this game's header lacks, a number too big for its
    field, a size limit), an entry two mods change is the higher one's. Returns (headers {f: bytes}, layout {f:
    [(offset, len, folder, file, bytes, patched)]}, report lines, game data sizes, collision {name: (file, bodies,
    mods)}). Collision bodies never clash: every kept mod's are in, top mod first. built_sites: a list that gets the
    sites (plan) whose entries the header holds."""
    gh = {f: bytearray(readb(game_file(game, f))) for f in FILES}
    gsize = {f: os.path.getsize(game_file(game, DATA[f])) for f in FILES}
    ghash = {f: (len(gh[f]), xxh64(bytes(gh[f]))) for f in FILES}
    report, parsed, used, bodies = [], [], [], []
    for m in mods:
        try:
            ops, adds, coli = parse(m, ghash)
            info = check_files(m, ops)
            b = check_bodies(info, coli)
            check_grounds(info, ops)
            parsed.append((ops, adds, info))
            bodies.append(b)
            used.append(m)
        except Left as e:
            report.append('%s: map pieces left out: %s' % (mod_id(m), e.args[0]))
    mods = used
    colis = {}   # name -> the game's copy and its parts, read when a used mod first names it

    def game_copy(name):
        if name not in colis:
            raw = game_coli(game, name)
            view = coli_view(raw) if raw is not None else None
            colis[name] = {'game': raw, 'view': view, 'hash': xxh64(raw) if view else None,
                           'fields': {(o, ti) for ti, pl in view['patches'] for o in pl} if view else set()}
        return colis[name]

    def coli_check():
        """runtime/map_overlay.c coli_check: each mod's bodies against the game's copy, given the mods above it;
        Left(k, why) for the first to leave out."""
        first, names = {}, []
        for k in range(len(mods)):
            for name in bodies[k]:
                if name not in names:
                    names.append(name)
            if len(names) > MAX_COLI:
                raise Left(k, 'more than %d collision files in all' % MAX_COLI)
            for name, b in bodies[k].items():
                c, fn = game_copy(name), b['file']
                if c['view'] is None:
                    raise Left(k, 'this game has no map/mapcoli/%s.wihkar it can read' % name)
                if b['made'] != (len(c['game']), c['hash']):
                    raise Left(k, "made for another game version (its mapcoli/%s differs from this game's)" % name)
                gi, es = c['view']['items'], b['esize']
                fits = 0 < b['array'] < len(gi) and gi[b['array']][2] > 0 and \
                    gi[b['array']][1] + es * gi[b['array']][2] <= len(c['view']['data']) and \
                    all(v >> 31 or v < len(gi) for _, _, _, v in b['ptrs']) and \
                    len(b['over']) <= gi[b['array']][2] and all(i < gi[b['array']][2] for i, _ in b['over'])
                if not fits:
                    raise Left(k, "%s: its bodies don't fit this game's mapcoli/%s" % (fn, name))
                expand_over(b, c['view']['data'], gi[b['array']][1])
                if b['over']:
                    # each game body changed once; a changed body's pointer fields are the game's: a region 2 field is
                    # in the game's patch list of its type at its place, and the others hold a game item's number
                    boff, idx = gi[b['array']][1], [i for i, _ in b['over']]
                    mine = {o for _, r, o, _ in b['ptrs'] if r == 2}
                    wrong = any((boff + es * idx[o // es] + o % es, ti) not in c['fields']
                                for ti, r, o, _ in b['ptrs'] if r == 2)
                    if len(set(idx)) != len(idx):
                        raise Left(k, '%s: it changes a game body of mapcoli/%s twice' % (fn, name))
                    for j, (i, rec) in enumerate(b['over']):
                        lo = boff + es * i
                        for o, _ in c['fields']:
                            if lo <= o < lo + es and es * j + o - lo not in mine and \
                                    struct.unpack_from('<Q', rec, o - lo)[0] >= len(gi):
                                wrong = True
                    if wrong:
                        raise Left(k, "%s: a pointer field of a changed mapcoli/%s body isn't the game's" % (fn, name))
                f = first.get(name)
                if f and (b['array'], es) != (f[1], f[2]):
                    raise Left(k, "%s: its bodies are for another body array than %s's" % (fn, f[0]))
            for name, b in bodies[k].items():
                first.setdefault(name, (mod_id(mods[k]), b['array'], b['esize']))
            for name in bodies[k]:   # the file as built with this mod's bodies and those of the mods above
                who = [j for j in range(k + 1) if name in bodies[j]]
                if len(coli_build(colis[name]['game'], [bodies[j][name] for j in who])[0]) > MAX_COLI_FILE:
                    raise Left(k, 'its collision bodies would make mapcoli/%s too big' % name)
    while True:   # each attempt: the higher of the mods the two checks refuse is left out (plan's reason for a tie)
        lost, refused = [], []
        for check in (coli_check, lambda: plan(gh, gsize, mods, parsed, lost)):
            try:
                got = check()
            except Left as e:
                refused.append(e.args)
        if not refused:
            count, extra, (idx, ent, nav, drop), owner, placed, blobs, sites = got
            break
        k, why = min(refused, key=lambda kw: (kw[0], -refused.index(kw)))
        report.append('%s: map pieces left out: %s' % (mod_id(mods[k]), why))
        del mods[k], parsed[k], bodies[k]
    report += lost
    built = {}   # name -> (file, bodies added, game bodies changed, mods), each file a kept mod adds to or changes
    for name, c in colis.items():
        who = [k for k, b in enumerate(bodies) if name in b]
        if who:
            data, lost_c = coli_build(c['game'], [bodies[k][name] for k in who])
            for j, i, o in lost_c:
                report.append("%s: mapcoli/%s body %d is %s's (a higher mod); %s's change to it is left out" % (
                    mod_id(mods[who[j]]), name, i, mod_id(mods[who[o]]), mod_id(mods[who[j]])))
            built[name] = (data, sum(bodies[k][name]['count'] for k in who),
                           len({i for k in who for i, _ in bodies[k][name]['over']}), len(who))
    heads, off = {}, {n: (count[n] or (0, 0))[1] for n in T}
    for f in FILES:
        h = bytearray(gh[f])
        for n in file_tables(f):
            if not extra[n]:
                continue
            h += bytes(-len(h) % 16)
            at = len(h)
            c, o = count[n]
            es = T[n]['esize']
            h += gh[f][o:o + c * es] + bytes(extra[n] * es)
            cw, ow = table_words(h, n)
            struct.pack_into('<I', h, cw, c + extra[n])
            struct.pack_into('<I', h, ow, at)
            off[n] = at
        if f == 'winvhe':
            at = nav_build(h, gh[f], nav)
            if at is not None:
                off['cells0'] = at
        heads[f] = h
    layout = {f: [] for f in FILES}
    for k, (ops, _, _) in enumerate(parsed):
        for op in ops:
            if op[0] not in ('set', 'chunk'):
                continue
            f, name, e = op[1], op[2], op[3]
            if (k, op[-1]) in drop or (not e.startswith('+') and owner[(name, ent(k, name, e))] != k):
                continue
            base = off[name] + ent(k, name, e) * T[name]['esize']
            at = int(op[4])
            if op[0] == 'set':
                v = op[6]
                if v.startswith('@'):
                    vt, _, ve = v[1:].partition(':')
                    v = idx(k, vt, ve) + (int(op[7]) if len(op) > 8 else 0)
                else:
                    v = int(v)
                w = WIDTH[op[5]]
                struct.pack_into({1: '<B', 2: '<H', 4: '<I'}[w], heads[f], base + at, v)
                continue
            struct.pack_into('<II', heads[f], base + at, placed[(k, f, op[5])], int(op[6]))
    for (k, f, fn), p in sorted(placed.items(), key=lambda kv: kv[1]):
        blob, patched = blobs[(k, f, fn)]
        layout[f].append((p, len(blob), mods[k], fn, blob, patched))
    creqs = []
    if sites and not build_sites(game, gsize, heads['wismhd'], layout, sites, mods, report, creqs):
        return {f: bytes(h) for f, h in gh.items()}, {f: [] for f in FILES}, report, gsize, {}, False
    if built_sites is not None:
        built_sites += sites
    pcoli = _place_coli_mods(game, creqs, mods, bodies, colis, game_copy, report)
    if pcoli:   # the target file built again with the placed models' bodies (a mod's bodies line first, then those)
        who = [k for k in range(len(mods)) if COLI_TARGET in bodies[k] or k in pcoli]
        pieces = [p for k in who for p in ([bodies[k][COLI_TARGET]] if COLI_TARGET in bodies[k] else []) +
                  ([pcoli[k]] if k in pcoli else [])]
        data, _ = coli_build(colis[COLI_TARGET]['game'], pieces)
        built[COLI_TARGET] = (data, sum(p['count'] for p in pieces),
                              len({i for k in who if COLI_TARGET in bodies[k] for i, _ in bodies[k][COLI_TARGET]['over']}),
                              len(who))
    map_on = any(adds or any(op[0] in ('set', 'chunk', 'fix', 'grow', 'place', 'ground') for op in ops) for ops, adds, _ in parsed)
    return {f: bytes(h) for f, h in heads.items()}, layout, report, gsize, built, map_on


# ---- collision for placed models (runtime/map_place_coli.c, the same steps and the same bytes)
COLI_TARGET = 'ma00a_grd'        # map_place_coli.h MAP_COLI_TARGET: the sea-wide collision file the bodies go into
COLI_MAX_BODIES = 2048
COLI_MAX_INSTANCES = 4096
COLI_MAX_TAIL = 64 << 20
COLI_SRC_LIMIT = 1e12   # map_place_coli.h MAP_COLI_SRC_LIMIT
_BODY, _INST, _CNODE, _COMPOUND, _CDATA, _MESH_MAX = 176, 64, 128, 192, 88, 16 << 20
_FMAX = 3.40282e38


class ColiError(Exception):
    pass


def _type_table(v):
    """map_place_coli.c types_read: ([name per type], [size per type or -1], [parent per type]) of a coli_view's TYPE
    section, or None."""
    try:
        t, subs, o = v['type'], {}, 8
        while o + 8 <= len(t):
            w, tag = struct.unpack_from('>I4s', t, o)
            sz = w & 0x3FFFFFFF
            if sz < 8 or o + sz > len(t):
                return None
            subs.setdefault(tag.decode('latin1'), t[o + 8:o + sz])
            o += sz
        ts, na, bd = subs['TST1'], subs['TNA1'], subs['TBDY']
        if b'\0' not in ts:   # the NUL-ended strings (the section is padded after the last)
            return None
        strs = [s.decode('latin1') for s in ts[:ts.rindex(b'\0')].split(b'\0')]
        n, o = _varint(na, 0)
        if not n or n > 65536:
            return None
        names, size, parent = [None] * n, [-1] * n, [0] * n
        for i in range(1, n):
            k, o = _varint(na, o)
            nt, o = _varint(na, o)
            if k >= len(strs) or nt >= 256:
                return None
            names[i] = strs[k]
            for _ in range(2 * nt):
                _, o = _varint(na, o)
        o = 0
        while o < len(bd):
            ti, o = _varint(bd, o)
            if not ti:
                continue
            p, o = _varint(bd, o)
            if ti >= n or p >= n:
                return None
            fl, o = _varint(bd, o)
            parent[ti] = p
            for bit in (1, 2, 4):
                if fl & bit:
                    _, o = _varint(bd, o)
            if fl & 8:
                size[ti], o = _varint(bd, o)
                _, o = _varint(bd, o)
            if fl & 16:
                _, o = _varint(bd, o)
            if fl & 32:
                nm, o = _varint(bd, o)
                for _ in range(nm):
                    _, o = _varint(bd, o)
                    ff, o = _varint(bd, o)
                    if ff & 0x80:
                        _, o = _varint(bd, o)
                    _, o = _varint(bd, o)
                    _, o = _varint(bd, o)
            if fl & 64:
                ni, o = _varint(bd, o)
                if ni >= 1 << 20:
                    return None
                for _ in range(2 * ni):
                    _, o = _varint(bd, o)
            if fl & 128:
                _, o = _varint(bd, o)
        return names, size, parent
    except (KeyError, IndexError, ValueError, struct.error):
        return None


def _coli_body_array(v, tt):
    """map_place_coli.c body_array: (item, offset, count, element size) or None."""
    names, size, parent = tt
    ti = next((i for i in range(1, len(names)) if names[i] == BODY_TYPE), 0)
    if not ti:
        return None
    es, g = ti, 0
    while size[es] < 0 and parent[es] and g < 64:
        es, g = parent[es], g + 1
    for k in range(1, len(v['items'])):
        w, off, cnt = v['items'][k]
        if w & 0xFFFFFF == ti:
            return (k, off, cnt, size[es]) if off <= len(v['data']) and cnt * _BODY <= len(v['data']) - off else None
    return None


def _qturn(q, v):
    tx, ty, tz = 2 * (q[1] * v[2] - q[2] * v[1]), 2 * (q[2] * v[0] - q[0] * v[2]), 2 * (q[0] * v[1] - q[1] * v[0])
    return (v[0] + q[3] * tx + (q[1] * tz - q[2] * ty), v[1] + q[3] * ty + (q[2] * tx - q[0] * tz),
            v[2] + q[3] * tz + (q[0] * ty - q[1] * tx))


def _placed_box(m, q, sc, tr):
    import math
    lo, hi = [math.inf] * 3, [-math.inf] * 3
    for c in range(8):
        o = _qturn(q, [(m['hi'][a] if (c >> a) & 1 else m['lo'][a]) * sc[a] for a in range(3)])
        for a in range(3):
            x = o[a] + tr[a]
            lo[a], hi[a] = min(lo[a], x), max(hi[a], x)
    return lo, hi


def _dist3(a, b):
    import math
    s = 0.0
    for i in range(3):
        d = a[i] - b[i]
        s += d * d
    return math.sqrt(s)


def _is_mine(c, h, sphere, others):
    """map_place_coli.c is_mine: the sphere the box (center c, half-diagonal h) fits best is the copied instance's."""
    best, mine = _dist3(c, sphere) + abs(h - sphere[3]), True
    for o in others:
        e = _dist3(c, o) + abs(h - o[3])
        if e < best:
            best, mine = e, False
    return mine


class _ColiSrc:
    """map_place_coli.c Src: a source file's items in offset order, its bodies' compounds, the meshes looked at."""

    def __init__(self, v, tt):
        import bisect
        self.v, self.tt, self.d = v, tt, v['data']
        it = v['items']
        self.ord = sorted(range(1, len(it)), key=lambda k: (it[k][1], k))
        self.offs = [it[k][1] for k in self.ord]
        self._bis = bisect
        self.fields = sorted(v['fields']) if 'fields' in v else []
        self.meshes = {}
        ba = _coli_body_array(v, tt)
        if ba is None or ba[3] != _BODY:
            raise ColiError('a source collision file: no body array of %d-byte records' % _BODY)
        _, boff, cnt, _ = ba
        d, names = self.d, tt[0]
        self.bodies = []
        for b in range(cnt):
            r = boff + _BODY * b
            k = struct.unpack_from('<Q', d, r)[0] & 0xFFFFFFFF
            sb = None
            if k and k < len(it) and self._named(it[k][0] & 0xFFFFFF, 'hknpCompoundShape'):
                origin = struct.unpack_from('<3f', d, r + 48) == (0.0, 0.0, 0.0) and \
                    struct.unpack_from('<4f', d, r + 64) == (0.0, 0.0, 0.0, 1.0)
                o = it[k][1]
                if origin and o + _COMPOUND <= len(d):
                    ia = o + 72 + struct.unpack_from('<q', d, o + 72)[0]
                    n, free, nal = struct.unpack_from('<iiI', d, o + 80)[0], struct.unpack_from('<i', d, o + 88)[0], \
                        struct.unpack_from('<I', d, o + 92)[0]
                    da = o + 176 + struct.unpack_from('<q', d, o + 176)[0]
                    if n >= 0 and free == -1 and nal == n and 0 <= ia and ia + _INST * n <= len(d) and \
                            0 <= da and da + _CDATA <= len(d):
                        na = da + 56 + struct.unpack_from('<q', d, da + 56)[0]
                        w = (it[k][0], self.word(ia), self.word(da), self.word(na) if na >= 0 else 0)
                        if all(w[1:]):
                            sb = {'ia': ia, 'cnt': n, 'filter': struct.unpack_from('<I', d, r + 16)[0],
                                  'name': _coli_body_name(v, r), 'words': w}
            self.bodies.append(sb)

    def _named(self, ti, name):
        return 0 < ti < len(self.tt[0]) and self.tt[0][ti] == name

    def at(self, off):
        return self._bis.bisect_left(self.offs, off)

    def word(self, off):
        i = self.at(off)
        return self.v['items'][self.ord[i]][0] if i < len(self.ord) and self.offs[i] == off else 0

    def mesh(self, mo):
        """map_place_coli.c mesh_at: the mesh shape at mo, read once ('ok' False when it doesn't read)."""
        import math
        if mo in self.meshes:
            return self.meshes[mo]
        m = {'mo': mo, 'ok': False, 'tail_at': None}
        self.meshes[mo] = m
        d, it, n = self.d, self.v['items'], len(self.d)
        first = self.at(mo)
        i, is_mesh = first, False
        while i < len(self.ord) and self.offs[i] == mo and not is_mesh:
            is_mesh = self._named(it[self.ord[i]][0] & 0xFFFFFF, 'hknpMeshShape')
            i += 1
        if not is_mesh or mo + 160 > n or d[mo + 28] > 32 or struct.unpack_from('<Q', d, mo + 152)[0]:
            return m
        i32 = lambda o: struct.unpack_from('<i', d, o)[0]
        U = lambda o: struct.unpack_from('<I', d, o)[0]
        nodes, secs = U(mo + 128), U(mo + 148)
        gs = mo + 144 + i32(mo + 144)
        if nodes < 2 or secs > 4096 or not (0 <= gs <= n and 64 * secs <= n - gs):
            return m
        parts = [(mo, 160), (mo + 112 + i32(mo + 112), 8 * U(mo + 116)), (mo + 120 + i32(mo + 120), _CNODE * nodes),
                 (gs, 64 * secs)]
        for g in range(secs):
            for a, unit in enumerate((28, 4, 1, 1)):
                e = gs + 64 * g + 8 * a
                parts.append((e + i32(e), unit * U(e + 4)))
        starts = {s for s, _ in parts}
        i = first
        while i < len(self.ord) and self.offs[i] in starts:
            i += 1
        end = self.offs[i] if i < len(self.ord) else n
        m.update(end=end, first=first, last=i)
        fi = self._bis.bisect_left(self.fields, (mo, 0))
        fits = end <= n and end - mo <= _MESH_MAX and not (fi < len(self.fields) and self.fields[fi][0] < end)
        fits = fits and all(s >= mo and s <= end and ln <= end - s for s, ln in parts)
        if not fits:
            return m
        root = parts[2][0] + _CNODE
        lo, hi = [], []
        for a in range(3):
            ls = [x for x in struct.unpack_from('<4f', d, root + 32 * a) if x < 1e30]
            hs = [x for x in struct.unpack_from('<4f', d, root + 32 * a + 16) if x > -1e30]
            lo.append(min(ls) if ls else math.inf)
            hi.append(max(hs) if hs else -math.inf)
            if not lo[a] <= hi[a] or not math.isfinite(lo[a]) or not math.isfinite(hi[a]):
                return m
        m.update(lo=lo, hi=hi, keybits=d[mo + 28], ok=True)
        return m


def _coli_body_name(v, rec):
    """map_place_coli.c body_name: the body's name string (bytes), or None."""
    d, it = v['data'], v['items']
    nm = struct.unpack_from('<Q', d, rec + 24)[0] & 0xFFFFFFFF
    if not nm or nm >= len(it):
        return None
    at, cnt = it[nm][1], it[nm][2]
    if not (at <= len(d) and cnt <= len(d) - at) or cnt > 256:
        return None
    return d[at:at + cnt].split(b'\0')[0]


def _coli_node_bytes(n):
    out = bytearray(_CNODE)
    for a in range(3):
        for l in range(4):
            has = n is not None and l < len(n['kids'])
            struct.pack_into('<f', out, 32 * a + 4 * l, n['lo'][l][a] if has else _FMAX)
            struct.pack_into('<f', out, 32 * a + 16 + 4 * l, n['hi'][l][a] if has else -_FMAX)
    if n is None:
        return bytes(out)
    for l in range(4):
        struct.pack_into('<I', out, 96 + 4 * l, n['kids'][l] if l < len(n['kids']) else 0xFFFFFFFF if n['leaf'] else 0)
    out[116], out[117] = int(n['leaf']), n['depth']
    struct.pack_into('<II', out, 120, n['parent'], n['leaves'])
    return bytes(out)


def place_coli(srcs, dst, places):
    """runtime/map_place_coli.c map_place_coli: (bodies file bytes or None, bodies per placement, meshes copied,
    compounds built) or ColiError(why). srcs: coli_view of each source collision file, each with 'fields' {(offset,
    patch type)}; dst: the same of the target (ma00a_grd). places: dicts src, group, prop, at, yaw, scale, from, sphere,
    others (numbers already 32-bit floats)."""
    import math
    tt = _type_table(dst)
    if tt is None:
        raise ColiError("mapcoli/%s: a type table this build doesn't read" % COLI_TARGET)
    ba = _coli_body_array(dst, tt)
    if ba is None or ba[3] != _BODY or not ba[2]:
        raise ColiError('mapcoli/%s: no body array of %d-byte records' % (COLI_TARGET, _BODY))
    dkb, dboff, dcnt, _ = ba
    dfield = {}
    for o, ti in sorted(dst['fields']):
        dfield.setdefault(o, ti)
    shape_pt = dfield.get(dboff, 0)
    name_pt = next((dfield[dboff + _BODY * b + 24] for b in range(dcnt) if dboff + _BODY * b + 24 in dfield), 0)
    if not shape_pt:
        raise ColiError("mapcoli/%s: its bodies' shape field isn't a listed pointer" % COLI_TARGET)
    src = [None] * len(srcs)
    built = {}
    recs, items, ptrs, tail = bytearray(), [], [], bytearray()
    bodies, meshes, compounds = [0] * len(places), 0, 0

    def put(b, data, align=1):
        b.extend(bytes(-len(b) % align))
        at = len(b)
        b.extend(data)
        return at
    for k, p in enumerate(places):
        if not 0 <= p['src'] < len(srcs):
            raise ColiError('a placement names no collision file')
        if src[p['src']] is None:
            if srcs[p['src']]['type'] != dst['type']:
                raise ColiError("a source collision file's type table differs from mapcoli/%s's" % COLI_TARGET)
            src[p['src']] = _ColiSrc(srcs[p['src']], tt)
        s = src[p['src']]
        d = s.d
        K = p['scale']
        for b, sb in enumerate(s.bodies):
            if sb is None:
                continue
            key = (p['src'], p['group'], p['prop'], struct.pack('<f', p['scale']), b)
            if key not in built:
                match = []
                for i in range(sb['cnt']):
                    e = sb['ia'] + _INST * i
                    tr = struct.unpack_from('<3f', d, e + 16)
                    d2 = 0.0
                    for q in range(3):
                        dd = tr[q] - p['from'][q]
                        d2 += dd * dd
                    if not d2 <= PLACE_SAME_SPOT * PLACE_SAME_SPOT:
                        continue
                    nums = struct.unpack_from('<7f', d, e) + struct.unpack_from('<3f', d, e + 32)
                    if not all(math.isfinite(v) and abs(v) <= COLI_SRC_LIMIT for v in nums):
                        continue
                    mo = e + 48 + struct.unpack_from('<q', d, e + 48)[0]
                    if mo < 0:
                        continue
                    m = s.mesh(mo)
                    if not m['ok']:
                        continue
                    lo, hi = _placed_box(m, struct.unpack_from('<4f', d, e), struct.unpack_from('<3f', d, e + 32), tr)
                    h2 = 0.0
                    for q in range(3):
                        h2 += (hi[q] - lo[q]) * (hi[q] - lo[q])
                    if not _is_mine([(lo[q] + hi[q]) / 2 for q in range(3)], math.sqrt(h2) / 2, p['sphere'],
                                    p['others']):
                        continue
                    if len(match) == COLI_MAX_INSTANCES:
                        raise ColiError('prop %d: more than %d collision instances' % (p['prop'], COLI_MAX_INSTANCES))
                    match.append(i)
                built[key] = None
                if not match:
                    continue
                keys, box, inst = 0, [], []
                for i in match:
                    e = sb['ia'] + _INST * i
                    m = s.mesh(e + 48 + struct.unpack_from('<q', d, e + 48)[0])
                    if m['tail_at'] is None:
                        put(tail, bytes((m['mo'] + 64 - len(tail) % 64) % 64))
                        at = put(tail, d[m['mo']:m['end']])
                        m['tail_at'] = at
                        for q in range(m['first'], m['last']):
                            w, off, cnt = s.v['items'][s.ord[q]]
                            items.append((w, 1, at + off - m['mo'], cnt))
                        meshes += 1
                        if len(tail) > COLI_MAX_TAIL:
                            raise ColiError("the placed models' collision passes %d MB" % (COLI_MAX_TAIL >> 20))
                    keys += 1 << m['keybits']
                    t2 = [f32(K * (struct.unpack_from('<f', d, e + 16 + 4 * q)[0] - p['from'][q])) for q in range(3)]
                    s2 = [f32(K * struct.unpack_from('<f', d, e + 32 + 4 * q)[0]) for q in range(3)]
                    box.append(_placed_box(m, struct.unpack_from('<4f', d, e), s2, t2))
                    if not all(abs(v) <= COLI_SRC_LIMIT for c in box[-1] for v in c):
                        raise ColiError("prop %d: its collision holds numbers this build doesn't read" % p['prop'])
                    inst.append((e, m, t2, s2))
                if keys > 0x7FFFFFFF:
                    raise ColiError('prop %d: its collision has too many shape keys' % p['prop'])
                co = put(tail, bytes(_COMPOUND), 64)
                ia = put(tail, bytes(_INST * len(match)))
                L, H = [math.inf] * 3, [-math.inf] * 3
                for j, (e, m, t2, s2) in enumerate(inst):
                    fl = d[e + 28] | 0x60
                    for q in range(3):
                        if abs(t2[q]) > 1e-6:
                            fl |= 0x02
                        if abs(s2[q] - 1.0) > 1e-5:
                            fl |= 0x08
                    if abs(struct.unpack_from('<f', d, e + 12)[0]) < 0.99999:
                        fl |= 0x04
                    w = ia + _INST * j
                    tail[w:w + 16] = d[e:e + 16]
                    struct.pack_into('<3f', tail, w + 16, *t2)
                    tail[w + 28] = fl
                    struct.pack_into('<3f', tail, w + 32, *s2)
                    tail[w + 44:w + 48] = d[e + 44:e + 48]
                    struct.pack_into('<q', tail, w + 48, m['tail_at'] - (w + 48))
                    tail[w + 56:w + 64] = d[e + 56:e + 64]
                    for q in range(3):
                        L[q], H[q] = min(L[q], box[j][0][q]), max(H[q], box[j][1][q])
                nodes = [None]

                def make(a, b_, parent):
                    me = len(nodes)
                    nodes.append(None)
                    if b_ - a <= 4:
                        nodes[me] = {'leaf': True, 'kids': list(range(a, b_)), 'parent': parent, 'depth': 1,
                                     'leaves': b_ - a, 'lo': [box[i][0] for i in range(a, b_)],
                                     'hi': [box[i][1] for i in range(a, b_)]}
                        return me
                    ln, kids, lo, hi, depth = b_ - a, [], [], [], 0
                    for g in range(4):
                        ga, gb = a + g * ln // 4, a + (g + 1) * ln // 4
                        c = make(ga, gb, me)
                        kids.append(c)
                        depth = max(depth, nodes[c]['depth'])
                        lo.append([min(box[i][0][q] for i in range(ga, gb)) for q in range(3)])
                        hi.append([max(box[i][1][q] for i in range(ga, gb)) for q in range(3)])
                    nodes[me] = {'leaf': False, 'kids': kids, 'parent': parent, 'depth': depth + 1, 'leaves': ln,
                                 'lo': lo, 'hi': hi}
                    return me
                make(0, len(match), 0)
                da = put(tail, bytes(_CDATA), 16)
                na = put(tail, b''.join(_coli_node_bytes(x) for x in nodes), 64)
                struct.pack_into('<qI', tail, da + 56, na - (da + 56), len(nodes))
                struct.pack_into('<I', tail, da + 72, 0)
                tail[da + 76], tail[da + 80], tail[da + 81] = 1, 2, 1
                n = len(match)
                tail[co + 24], tail[co + 25] = 9, 2
                struct.pack_into('<H', tail, co + 26, 4)
                tail[co + 28] = n.bit_length()
                struct.pack_into('<I', tail, co + 64, 0xFFFFFFFF)
                struct.pack_into('<qIIII', tail, co + 72, ia - (co + 72), n, 0, 0xFFFFFFFF, n)
                dg = 0.0
                for q in range(3):
                    dg += (H[q] - L[q]) * (H[q] - L[q])
                struct.pack_into('<3f', tail, co + 112, *L)
                struct.pack_into('<3f', tail, co + 128, *H)
                struct.pack_into('<f', tail, co + 144, math.sqrt(dg) / 2)
                tail[co + 148] = 1
                struct.pack_into('<I', tail, co + 152, keys)
                struct.pack_into('<q', tail, co + 176, da - (co + 176))
                built[key] = len(items)
                w = sb['words']
                items += [(w[0], 1, co, 1), (w[1], 1, ia, n), (w[2], 1, da, 1), (w[3], 1, na, len(nodes))]
                compounds += 1
                if len(tail) > COLI_MAX_TAIL:
                    raise ColiError("the placed models' collision passes %d MB" % (COLI_MAX_TAIL >> 20))
            if built[key] is None:
                continue
            if len(recs) // _BODY == COLI_MAX_BODIES:
                raise ColiError('more than %d collision bodies' % COLI_MAX_BODIES)
            at = len(recs)
            a = p['yaw'] * 3.14159265358979323846 / 180.0
            rec = bytearray(_BODY)
            struct.pack_into('<I', rec, 16, sb['filter'])
            struct.pack_into('<3f', rec, 48, *p['at'])
            struct.pack_into('<f', rec, 68, math.sin(a / 2))
            struct.pack_into('<f', rec, 76, math.cos(a / 2))
            struct.pack_into('<f', rec, 112, -1.0)
            struct.pack_into('<H', rec, 136, 0xFFFF)
            struct.pack_into('<fII', rec, 140, 1.0, 0x00FFFFFF, 0x7FFFFFFF)
            struct.pack_into('<i', rec, 172, -1)
            recs += rec
            ptrs.append((shape_pt, 0, at, 0x80000000 | built[key]))
            nm = 0
            if sb['name'] is not None and name_pt:
                for db in range(dcnt):
                    r = dboff + _BODY * db
                    if dfield.get(r + 24) == name_pt and _coli_body_name(dst, r) == sb['name']:
                        nm = struct.unpack_from('<Q', dst['data'], r + 24)[0] & 0xFFFFFFFF
                        break
            if nm:
                ptrs.append((name_pt, 0, at + 24, nm))
            bodies[k] += 1
    if not recs:
        return None, bodies, meshes, compounds
    p = {'array': dkb, 'esize': _BODY, 'count': len(recs) // _BODY, 'recs': bytes(recs), 'over': [],
         'items': items, 'ptrs': ptrs, 'tail': bytes(tail)}
    return bodies_bytes(p), bodies, meshes, compounds


def _place_coli_mods(game, creqs, mods, bodies, colis, game_copy, report):
    """runtime/map_overlay.c place_coli: {mod: bodies of its placed models' collision (a read_bodies dict, 'align'
    64)} from build_sites' requests, top mod first; the lines it writes go to report."""
    if not creqs:
        return {}
    named = {n for b in bodies for n in b}   # (as coli_slot: the files used mods name)
    if COLI_TARGET not in named and len(named) >= MAX_COLI:
        report.append("the placed models' collision is left out: more than %d collision files in all" % MAX_COLI)
        return {}
    c = game_copy(COLI_TARGET)
    if c['view'] is None:
        report.append("the placed models' collision is left out: this game has no map/mapcoli/%s.wihkar it can read"
                      % COLI_TARGET)
        return {}
    dst = dict(c['view'], fields=c['fields'])
    first = next(((mod_id(mods[k]), b[COLI_TARGET]['array'], b[COLI_TARGET]['esize'])
                  for k, b in enumerate(bodies) if COLI_TARGET in b), None)
    out = {}
    for k in range(len(mods)):
        mid = mod_id(mods[k])
        files, fi, pl, pq = [], {}, [], []
        for q in creqs:
            if q[0] != k:
                continue
            name, made = q[3]
            if name not in fi:
                raw = game_coli(game, name)
                view = coli_view(raw) if raw is not None else None
                if view is None:
                    report.append("%s: its placed models' collision from mapcoli/%s is left out: this game has no "
                                  "map/mapcoli/%s.wihkar it can read" % (mid, name, name))
                    fi[name] = -2
                elif made != (len(raw), xxh64(raw)):
                    report.append("%s: its placed models' collision from mapcoli/%s is left out: made for another game "
                                  "version (its mapcoli/%s differs from this game's)" % (mid, name, name))
                    fi[name] = -2
                else:
                    view['fields'] = {(o, ti) for ti, pl_ in view['patches'] for o in pl_}
                    files.append(view)
                    fi[name] = len(files) - 1
            if fi[name] < 0:
                continue
            at, frm, sph, others = q[5]
            pl.append({'src': fi[name], 'group': q[2], 'prop': q[4][0], 'at': at, 'yaw': q[4][4], 'scale': q[4][5],
                       'from': frm, 'sphere': sph, 'others': others})
            pq.append(q)
        if not pl:
            continue
        try:
            b, nb, meshes, compounds = place_coli(files, dst, pl)
        except ColiError as e:
            report.append("%s: its placed models' collision is left out: %s" % (mid, e.args[0]))
            continue
        for q, n in zip(pq, nb):
            if not n:
                report.append('%s: pieces.txt line %d: prop %d has no collision of its own in mapcoli/%s; it is placed '
                              'without' % (mid, q[1], q[4][0], q[3][0]))
        if b is None:
            continue
        p = dict(read_bodies("the placed models' collision", b), align=64)
        drop = None
        if first and (p['array'], p['esize']) != first[1:]:
            drop = "its bodies are for another body array than %s's" % first[0]
        else:
            pieces = [x for j in range(len(mods))   # every used mod's, lower mods' too
                      for x in ([bodies[j][COLI_TARGET]] if COLI_TARGET in bodies[j] else []) +
                      ([out[j]] if j in out else []) + ([p] if j == k else [])]
            if len(coli_build(c['game'], pieces)[0]) > MAX_COLI_FILE:
                drop = 'it would make mapcoli/%s too big' % COLI_TARGET
        if drop:
            report.append("%s: its placed models' collision is left out: %s" % (mid, drop))
            continue
        if not first:
            first = (mid, p['array'], p['esize'])
        out[k] = p
        w = sum(1 for n in nb if n)
        report.append('%s: collision for %d placed model%s: %d bod%s (%d compound%s, %d mesh%s copied, %d KB) in '
                      'mapcoli/%s' % (mid, w, '' if w == 1 else 's', p['count'], 'y' if p['count'] == 1 else 'ies',
                                      compounds, '' if compounds == 1 else 's', meshes, '' if meshes == 1 else 'es',
                                      (len(p['tail']) + 1023) // 1024, COLI_TARGET))
    return out


# ---- game models placed by reference (runtime/map_place.c, the same steps and the same bytes)
PLACE_REC, PLACE_NODE, PLACE_BOX = 108, 32, 44
PLACE_TOP_NODES, PLACE_FAN, PLACE_MAX_LEVELS = 4, 8, 16
SITE_REACH = 3000.0
PLACE_SAME_SPOT = 0.05     # map_place.h MAP_PLACE_SAME_SPOT: instances this close share a spot (meters)
MAX_PLACES = 4096
MAX_SITES = 16              # sites, all mods together (runtime/map_overlay.c): each holds its chunk in memory
MAX_SITE_BYTES = 512 << 20  # their built chunks, all together
MAX_CHUNK = 256 << 20
MAX_PACKED = MAX_CHUNK + (MAX_CHUNK >> 12)
# map_place.c's limits on the source chunk
PLACE_MAX_INSTANCES, PLACE_MAX_BOXES = 1 << 20, 65536
PLACE_MAX_LODS, PLACE_MAX_MESHES, PLACE_MAX_REFS, PLACE_LIST_STEPS = 64, 4096, 256, 1 << 24
PLACE_SRC_LIMIT = 1e12
PLACE_LEFT_WHY = {1: 'prop %d has no instance in this group to place',
                  2: 'prop %d: a number of the line is out of range',
                  3: 'prop %d: its LOD list is outside the chunk',
                  4: 'prop %d: its model is outside the chunk',
                  5: "prop %d: its instance holds numbers this build doesn't read"}


class PlaceError(Exception):
    pass


def _turn(v, c, s, k):
    return [(v[0] * c + v[2] * s) * k, v[1] * k, (-v[0] * s + v[2] * c) * k]


def _copy_matrix(src, B, place, so, c, sn):
    """map_place.c copy_matrix: the matrix of a placement's copy of the source instance at so, as stored."""
    import math
    prop, px, py, pz, yaw, scale, base = place
    U = lambda o: struct.unpack_from('<I', src, o)[0]
    m = list(struct.unpack_from('<16f', src, so))
    for i in range(3):
        m[4 * i:4 * i + 3] = _turn(m[4 * i:4 * i + 3], c, sn, scale)
    y = py
    if base:   # the lowest corner of the model's box (LOD 0's model), turned, goes to pos[1]
        lb = U(B + U(B + 8) + 8 * prop) & 0x0fffffff
        model = U(B + U(B + 16) + 36 * lb + 32) & 0xffffff
        mo = U(12)
        md = mo + U(mo + 24) + 68 * model
        mx, mn = struct.unpack_from('<3f', src, md + 12), struct.unpack_from('<3f', src, md + 24)
        low = math.inf
        for cc in range(8):
            h = 0.0
            for i in range(3):
                h += (mx[i] if (cc >> i) & 1 else mn[i]) * m[4 * i + 1]
            if h < low:
                low = h
        y -= low
    m[12], m[13], m[14] = px, y, pz
    return [f32(v) for v in m]


def place_source(src, place):
    """runtime/map_place.c map_place_source: (at, from, sphere, others) for a placement place_group made, or None when
    its prop has no instance. at: the copy's position as stored; from and sphere: the copied (first) instance's position
    and bounds sphere (center xyz, radius); others: the bounds spheres of other props' instances at that position."""
    import math
    n = len(src)
    U = lambda o: struct.unpack_from('<I', src, o)[0]
    if n < 28 or not (U(24) <= n and 80 <= n - U(24)):
        return None
    B = U(24)
    ic, io = U(B + 20), U(B + 24)
    if ic > PLACE_MAX_INSTANCES or not (B + io <= n and ic * PLACE_REC <= n - (B + io)):
        return None
    prop = place[0]
    so = next((B + io + PLACE_REC * i for i in range(ic)
               if struct.unpack_from('<H', src, B + io + PLACE_REC * i + 92)[0] == prop), None)
    if so is None:
        return None
    a = place[4] * 3.14159265358979323846 / 180.0
    m = _copy_matrix(src, B, place, so, math.cos(a), math.sin(a))
    frm = struct.unpack_from('<3f', src, so + 64)
    others = []
    for i in range(ic):
        r = B + io + PLACE_REC * i
        d2 = 0.0
        for q in range(3):
            d = struct.unpack_from('<f', src, r + 64 + 4 * q)[0] - frm[q]
            d2 += d * d
        if struct.unpack_from('<H', src, r + 92)[0] != prop and d2 <= PLACE_SAME_SPOT * PLACE_SAME_SPOT:
            others.append(struct.unpack_from('<4f', src, r + 76))
    return tuple(m[12:15]), frm, struct.unpack_from('<4f', src, so + 76), others


def _fine(v):
    import math
    return math.isfinite(v) and abs(v) <= PLACE_SRC_LIMIT


class _Models:
    """map_place.c Models: the chunk's models part, the models and materials a used_sets call has read, the steps."""

    def __init__(self, src):
        n = len(src)
        U = lambda o: struct.unpack_from('<I', src, o)[0]

        def ok(at, ln):
            return at <= n and ln <= n - at
        self.ok = False
        self.mo, self.mh, self.tl, self.tn, self.vl, self.vn = (U(4 * w) for w in (3, 4, 8, 9, 10, 11))
        if ok(self.mo, 32) and ok(self.mh, 8) and ok(self.tl, self.tn * 8) and ok(self.vl, self.vn * 4):
            self.ml, self.mc, self.al, self.ac = U(self.mo + 24), U(self.mo + 28), U(self.mh), U(self.mh + 4)
            self.ok = ok(self.mo + self.ml, self.mc * 68) and ok(self.mh + self.al, self.ac * 136)
        self.model_seen, self.mat_seen, self.stamp, self.steps = {}, {}, 0, 0


def place_used(src, B, props, M):
    """runtime/map_place.c used_sets: (vertex data numbers, texture numbers) the models of props (distinct prop
    numbers) use, every LOD, or None when any of it is outside the chunk or past a limit (the twin then keeps the
    source's lists whole)."""
    if not M.ok:
        return None
    n = len(src)
    U = lambda o: struct.unpack_from('<I', src, o)[0]
    H = lambda o: struct.unpack_from('<H', src, o)[0]

    def ok(at, ln):
        return at <= n and ln <= n - at
    nprops, prop_off, lods, lod_off = U(B + 4), U(B + 8), U(B + 12), U(B + 16)
    M.stamp += 1
    vd, tex = set(), set()
    for prop in props:
        if prop >= nprops:
            return None
        lb, lc = U(B + prop_off + 8 * prop) & 0x0fffffff, U(B + prop_off + 8 * prop + 4)
        if lb > lods or lc > lods - lb or lc > PLACE_MAX_LODS:
            return None
        for lv in range(lc):
            M.steps += 1
            if M.steps > PLACE_LIST_STEPS:
                return None
            model = U(B + lod_off + 36 * (lb + lv) + 32) & 0xffffff
            if model >= M.mc or model >= M.vn or U(M.vl + 4 * model) >= 0x10000:
                return None
            vd.add(U(M.vl + 4 * model))
            if M.model_seen.get(model) == M.stamp:
                continue
            M.model_seen[model] = M.stamp
            md = M.mo + M.ml + 68 * model
            meshes, count = U(md), U(md + 4)
            if count > PLACE_MAX_MESHES or not ok(M.mo + meshes, count * 64):
                return None
            for j in range(count):
                M.steps += 1
                if M.steps > PLACE_LIST_STEPS:
                    return None
                mat = H(M.mo + meshes + 64 * j + 20)
                if mat >= M.ac:
                    return None
                if M.mat_seen.get(mat) == M.stamp:
                    continue
                M.mat_seen[mat] = M.stamp
                ma = M.mh + M.al + 136 * mat
                ro, rc = U(ma + 60), U(ma + 64)
                if rc > PLACE_MAX_REFS or not ok(M.mh + ro, rc * 4):
                    return None
                for r in range(rc):
                    M.steps += 1
                    if M.steps > PLACE_LIST_STEPS:
                        return None
                    t = H(M.mh + ro + 4 * r)
                    if t >= M.tn:
                        return None
                    g = U(M.tl + 8 * t + 4) & 0xffff
                    if g != 0xffff:
                        tex.add(g)
    return vd, tex


def _render_tree(d, put, B, spheres, leaf_dv):
    """runtime/map_chunk.h render_tree: a render tree over one leaf per instance (spheres: center xyz, radius; leaf_dv:
    the leaves' draw values), appended to chunk d by put. Returns (nodes' offset, node count, top-level count)."""
    import math
    nk = len(spheres)
    at_level = [nk]
    while at_level[-1] > PLACE_TOP_NODES and len(at_level) < PLACE_MAX_LEVELS:
        at_level.append((at_level[-1] + PLACE_FAN - 1) // PLACE_FAN)
    levels, total = len(at_level), sum(at_level)
    if total > 0xffff:
        raise PlaceError('too many render nodes')
    first, at = [0] * levels, 0
    for lv in range(levels - 1, -1, -1):
        first[lv] = at
        at += at_level[lv]
    ids_at = put(b''.join(struct.pack('<I', k) for k in range(nk)), 4)
    kids_at = {}
    for lv in range(1, levels):
        for q in range(at_level[lv]):
            nc = min(PLACE_FAN, at_level[lv - 1] - PLACE_FAN * q)
            kids_at[first[lv] + q] = put(struct.pack('<%dH' % nc, *[first[lv - 1] + PLACE_FAN * q + c
                                                                     for c in range(nc)]), 4)
    nodes_at = put(bytes(total * PLACE_NODE), 16)
    for k in range(nk):
        struct.pack_into('<5f3I', d, nodes_at + PLACE_NODE * (first[0] + k), *spheres[k], leaf_dv[k], 0,
                         ids_at + 4 * k - B, 1 << 16)
    for lv in range(1, levels):
        for q in range(at_level[lv]):
            nc = min(PLACE_FAN, at_level[lv - 1] - PLACE_FAN * q)
            ch = [struct.unpack_from('<5f', d, nodes_at + PLACE_NODE * (first[lv - 1] + PLACE_FAN * q + e))
                  for e in range(nc)]
            lo2, hi2 = [math.inf] * 3, [-math.inf] * 3
            for e in ch:
                for a in range(3):
                    lo2[a] = e[a] - e[3] if e[a] - e[3] < lo2[a] else lo2[a]
                    hi2[a] = e[a] + e[3] if e[a] + e[3] > hi2[a] else hi2[a]
            c = [(lo2[a] + hi2[a]) / 2 for a in range(3)]
            rr, dv = 0.0, 0.0
            for e in ch:
                dx, dy, dz = e[0] - c[0], e[1] - c[1], e[2] - c[2]
                dist = math.sqrt(dx * dx + dy * dy + dz * dz)
                reach = dist + e[3]
                far = math.sqrt(e[4]) + dist
                if reach > rr:
                    rr = reach
                if far * far > dv:
                    dv = far * far
            struct.pack_into('<5f3I', d, nodes_at + PLACE_NODE * (first[lv] + q), *c, rr, f32(dv),
                             kids_at[first[lv] + q] - B, 0, nc)
    return nodes_at, total, at_level[-1]


def _condition(src, B):
    """runtime/map_place.c chunk_condition: the entry (from 1) with the fewest conditions of the group's condition table, 0
    without one (u16 +102 of an instance)."""
    n = len(src)
    U = lambda o: struct.unpack_from('<I', src, o)[0]

    def ok(at, ln):
        return at <= n and ln <= n - at
    ct = U(B + 88) if ok(B + 88, 4) else 0
    cond, best = 0, 0xffffffff
    if ct and ok(B + ct, 8):
        eo, en = U(B + ct), U(B + ct + 4)
        if en and en < 0x10000 and ok(B + eo, en * 8):
            for e in range(en):
                if U(B + eo + 8 * e + 4) < best:
                    best, cond = U(B + eo + 8 * e + 4), e + 1
    return cond


def place_group(src, places):
    """runtime/map_place.c map_place_group: (chunk, lo, hi, left) or PlaceError(why). places: [(prop, x, y, z, yaw,
    scale, base)], numbers already 32-bit floats; left: per placement 0 (placed) or why it was left out
    (PLACE_LEFT_WHY)."""
    import math
    n = len(src)
    F = lambda o: struct.unpack_from('<f', src, o)[0]
    U = lambda o: struct.unpack_from('<I', src, o)[0]
    H16 = lambda o: struct.unpack_from('<H', src, o)[0]

    def inside_src(at, ln):
        return at <= n and ln <= n - at
    np_ = len(places)
    if n < 28 or not inside_src(U(24), 80):
        raise PlaceError('not a prop group chunk')
    B = U(24)
    props, prop_off, lods, lod_off = U(B + 4), U(B + 8), U(B + 12), U(B + 16)
    ic, io, cnt, noff, top, st = U(B + 20), U(B + 24), U(B + 36), U(B + 40), U(B + 44), U(B + 76)
    if not inside_src(B + io, ic * PLACE_REC) or not inside_src(B + noff, cnt * PLACE_NODE) or top > cnt or \
            not inside_src(B + st, 28) or not inside_src(B + prop_off, props * 8) or \
            not inside_src(B + lod_off, lods * 36) or ic > PLACE_MAX_INSTANCES or cnt > 0xffff:
        raise PlaceError("a prop group chunk this build doesn't read")
    if sum(U(B + noff + PLACE_NODE * j + 28) >> 16 for j in range(cnt)) > PLACE_MAX_INSTANCES:
        raise PlaceError("a prop group chunk this build doesn't read")
    if np_ > 0x7fffffff // PLACE_REC:
        raise PlaceError('too many instances')
    cond = _condition(src, B)
    a_off, a_n, b_off, b_n, c_off, c_n = struct.unpack_from('<6I', src, B + st)
    if not inside_src(B + c_off, c_n * PLACE_BOX) or not inside_src(B + a_off, a_n * 2) or \
            not inside_src(B + b_off, b_n * 2) or c_n > PLACE_MAX_BOXES:
        raise PlaceError("a stream table this build doesn't read")
    for i in range(c_n):
        x = B + c_off + PLACE_BOX * i
        if not inside_src(B + U(x + 28), (U(x + 36) >> 16) * 2) or \
                not inside_src(B + U(x + 32), (U(x + 40) & 0xffff) * 2) or \
                not all(_fine(F(x + 4 * q)) for q in range(6)):
            raise PlaceError("a stream box this build doesn't read")
    M = _Models(src)
    first_si = {}
    for i in range(ic):
        first_si.setdefault(H16(B + io + PLACE_REC * i + 92), i)
    # which placements can be made, each on its own
    left, kept, need = [0] * np_, [], set()
    for k, (prop, px, py, pz, yaw, scale, base) in enumerate(places):
        si = first_si.get(prop) if prop < props else None
        code = 0
        if si is None:
            code = 1
        elif not (f32(0.001) < scale < f32(1000.0)) or not all(math.isfinite(v) for v in (px, py, pz, yaw)):
            code = 2
        elif not all(_fine(F(B + io + PLACE_REC * si + 4 * q)) for q in range(23)):
            code = 5
        if not code and base:
            lb = U(B + prop_off + 8 * prop) & 0x0fffffff
            mo = U(12)
            mlist, mcount = (U(mo + 24), U(mo + 28)) if inside_src(mo, 32) else (0, 0)
            model = U(B + lod_off + 36 * lb + 32) & 0xffffff if lb < lods else 0
            if lb >= lods:
                code = 3
            elif model >= mcount or not inside_src(mo + mlist + 68 * model, 68):
                code = 4
            elif not all(_fine(F(mo + mlist + 68 * model + 12 + 4 * q)) for q in range(6)):
                code = 5
        left[k] = code
        if not code:
            kept.append(k)
            need.add(si)
    # each copied instance's leaf (the smallest node listing it, the first of equals): one pass over the nodes
    leaf = {si: [math.inf, 290000.0] for si in need}
    for j in range(cnt):
        nd = B + noff + PLACE_NODE * j
        ni, ids = U(nd + 28) >> 16, U(nd + 24)
        if not ni or not inside_src(B + ids, ni * 4):
            continue
        r = F(nd + 12)
        for q in range(ni):
            e = leaf.get(U(B + ids + 4 * q))
            if e is not None and r < e[0]:
                e[0], e[1] = r, F(nd + 16)
    k2 = []
    for k in kept:   # a placement whose leaf's draw value can't be used is left out too
        dv = leaf[first_si[places[k][0]]][1]
        if math.isfinite(dv) and 0 <= dv <= PLACE_SRC_LIMIT:
            k2.append(k)
        else:
            left[k] = 5
    kept = k2
    nk = len(kept)
    dprops, pk = [], {}
    for q, k in enumerate(kept):
        pr = places[k][0]
        if pr not in pk:
            dprops.append(pr)
            pk[pr] = []
        pk[pr].append(q)
    d = bytearray(src)

    def put(blob, align):
        d.extend(bytes(-len(d) % align))
        at = len(d)
        d.extend(blob)
        return at
    new_io = put(bytes(nk * PLACE_REC), 16)
    L, H = [math.inf] * 3, [-math.inf] * 3
    leaf_dv, spot = [], []

    def in_box(rec, x):   # map_place.c in_box: the source instance's position inside stream box x
        return all(abs(F(rec + 64 + 4 * q) - F(x + 4 * q)) <= F(x + 12 + 4 * q) for q in range(3))
    for q, k in enumerate(kept):
        prop, px, py, pz, yaw, scale, base = places[k]
        si = first_si[prop]
        so = B + io + PLACE_REC * si
        r = bytearray(src[so:so + PLACE_REC])
        struct.pack_into('<I', r, 96, 0)
        if cond:
            struct.pack_into('<H', r, 102, cond)
        a = yaw * 3.14159265358979323846 / 180.0
        c, sn, K = math.cos(a), math.sin(a), scale
        m = _copy_matrix(src, B, places[k], so, c, sn)
        struct.pack_into('<16f', r, 0, *m)
        struct.pack_into('<3f', r, 64, *m[12:15])
        p0 = struct.unpack_from('<3f', src, so + 64)
        d1 = _turn([F(so + 76 + 4 * i) - p0[i] for i in range(3)], c, sn, K)
        rad = f32(F(so + 88) * K)
        for i in range(3):
            ce = f32(m[12 + i] + d1[i])
            struct.pack_into('<f', r, 76 + 4 * i, ce)
            if f32(ce - rad) < L[i]:
                L[i] = f32(ce - rad)
            if f32(ce + rad) > H[i]:
                H[i] = f32(ce + rad)
        struct.pack_into('<f', r, 88, rad)
        d[new_io + PLACE_REC * q:new_io + PLACE_REC * (q + 1)] = r
        leaf_dv.append(f32(leaf[si][1] * K * K))
        spot.append((m[12], m[13], m[14], c, sn))
    # the twins: each stream box holding a copied instance, over every placement's copy of it
    twins = {}
    for i in range(c_n):
        x = B + c_off + PLACE_BOX * i
        for pr in dprops:
            so = B + io + PLACE_REC * first_si[pr]
            if not in_box(so, x):
                continue
            u = twins.setdefault(i, [math.inf] * 3 + [-math.inf] * 3)
            e = struct.unpack_from('<3f', src, x + 12)
            off = [F(x + 4 * q) - F(so + 64 + 4 * q) for q in range(3)]
            for q in pk[pr]:
                sx, sy, sz, c, sn = spot[q]
                o2 = _turn(off, c, sn, 1.0)
                ce = [sx + o2[0], sy + o2[1], sz + o2[2]]
                re = [abs(c) * e[0] + abs(sn) * e[2], e[1], abs(sn) * e[0] + abs(c) * e[2]]
                for a in range(3):
                    if ce[a] - re[a] < u[a]:
                        u[a] = ce[a] - re[a]
                    if ce[a] + re[a] > u[3 + a]:
                        u[3 + a] = ce[a] + re[a]
    spheres = [struct.unpack_from('<4f', d, new_io + PLACE_REC * k + 76) for k in range(nk)]
    nodes_at, total, top_n = _render_tree(d, put, B, spheres, leaf_dv)
    boxes_at = put(bytes(len(twins) * PLACE_BOX), 4)
    for k, i in enumerate(sorted(twins)):
        u = twins[i]
        x = B + c_off + PLACE_BOX * i
        t = bytearray(src[x:x + PLACE_BOX])
        struct.pack_into('<6f', t, 0, *[f32((u[q] + u[3 + q]) / 2) for q in range(3)],
                         *[f32((u[3 + q] - u[q]) / 2) for q in range(3)])
        n1, n2 = struct.unpack_from('<I', t, 36)[0] >> 16, struct.unpack_from('<I', t, 40)[0] & 0xffff
        o1, o2 = struct.unpack_from('<2I', t, 28)
        l1 = put(src[B + o1:B + o1 + n1 * 2], 4)
        l2 = put(src[B + o2:B + o2 + n2 * 2], 4)
        # the props whose copied instance this box holds (the same test that made the twin)
        sub = [pr for pr in dprops if in_box(B + io + PLACE_REC * first_si[pr], x)]
        used = place_used(src, B, sub, M)
        if used is not None:
            for at, n_, base, cnt_, keep, word in ((l1, n1, a_off, a_n, used[0], 36), (l2, n2, b_off, b_n, used[1], 40)):
                vals = struct.unpack_from('<%dH' % n_, d, at)
                kept_v = [v for v in vals if v < cnt_ and struct.unpack_from('<H', src, B + base + 2 * v)[0] in keep]
                d[at:at + 2 * n_] = struct.pack('<%dH' % len(kept_v), *kept_v) + bytes(2 * (n_ - len(kept_v)))
                w_ = struct.unpack_from('<I', t, word)[0]
                struct.pack_into('<I', t, word, len(kept_v) << 16 | (w_ & 0xffff) if word == 36 else
                                 (w_ & 0xffff0000) | len(kept_v))
            n1, n2 = struct.unpack_from('<I', t, 36)[0] >> 16, struct.unpack_from('<I', t, 40)[0] & 0xffff
        struct.pack_into('<2I', t, 28, l1 - B if n1 else a_off, l2 - B if n2 else b_off)
        d[boxes_at + PLACE_BOX * k:boxes_at + PLACE_BOX * (k + 1)] = t
    table_at = put(struct.pack('<7I', a_off, a_n, b_off, b_n, boxes_at - B, len(twins), len(twins)), 4)
    put(b'', 16)
    if len(d) > 0xffffffff:
        raise PlaceError('the chunk would pass 4 GB')
    struct.pack_into('<2I', d, B + 20, nk, new_io - B)
    struct.pack_into('<3I', d, B + 36, total, nodes_at - B, top_n)
    if U(B + 56) == U(B + 76):   # word 14: only where it is the table too
        struct.pack_into('<I', d, B + 56, table_at - B)
    struct.pack_into('<I', d, B + 76, table_at - B)
    for wd in (7, 8, 15, 16, 17, 18):   # the group's other lists name its own instances: none here
        struct.pack_into('<I', d, B + 4 * wd, 0)
    if inside_src(B + 80, 4):   # word 20: a list naming the group's own instances by number (map_place.c)
        struct.pack_into('<I', d, B + 80, 0)
    return bytes(d), L, H, left


# ---- ground of the mod's own, drawn (runtime/map_ground.c, the same steps and the same bytes)
# A ground file, little-endian: 'XGRD', u32 version 1, u32 tile count, f32 draw distance (meters); per tile 24 bytes:
# f32 origin xyz (from the ground line's spot), u32 vertex count, u32 index count, u32 0; then every tile's vertices in
# tile order (28 bytes: f32 position xyz from the tile's origin, f32 uv, s8 normal xyz 0, s8 tangent xyz and its
# handedness), then every tile's triangles (u16 vertex numbers, counter-clockwise seen from above).
GROUND_HEAD, GROUND_TILE, GROUND_VERT = 16, 24, 28
GROUND_MAX_TILES = 4096
GROUND_MAX_VERTS = 0xffff       # a tile's vertices (u16 indices)
GROUND_MAX_INDICES = 0xffff     # and its indices (the game's biggest mesh: 65,532)
GROUND_CHUNK = 5 << 19          # a vertex data chunk's tiles, at most (2.5 MB; the game's biggest chunk is 2.8 MB)
GROUND_MAX_DATA = 192 << 20     # a ground's vertex data, all chunks
GROUND_DRAW = (100.0, 60000.0)  # the draw distance a file may ask for
GROUND_MAX_AT = 1e6             # a tile's origin, at most this from the line's spot (m)
GROUND_MAX_POS = 1e5            # a vertex from its tile's origin (m), and a uv
GROUND_FILLS = {0: (12, 0), 5: (8, 12), 17: (4, None), 28: (4, 20), 29: (4, 24)}   # vertex attribute type: (size, where
                                # in a ground file's vertex; None: white)


class GroundError(Exception):
    pass


def write_ground(tiles, draw):
    """A ground file: tiles [(origin xyz, vertices bytes, indices bytes)], draw: the draw distance."""
    head = bytearray(b'XGRD') + struct.pack('<IIf', 1, len(tiles), draw)
    for at, v, ix in tiles:
        head += struct.pack('<3f3I', *at, len(v) // GROUND_VERT, len(ix) // 2, 0)
    return bytes(head) + b''.join(t[1] for t in tiles) + b''.join(t[2] for t in tiles)


def read_ground(name, b):
    """runtime/map_ground.c map_ground_check: (draw distance, [(origin, vertex count, vertices at, index count, indices
    at)]) of ground file b, or GroundError(why)."""
    import math
    if len(b) > GROUND_MAX_DATA:
        raise GroundError('%s: over %d MB' % (name, GROUND_MAX_DATA >> 20))
    if len(b) < GROUND_HEAD or b[:4] != b'XGRD':
        raise GroundError('%s: not a ground file' % name)
    ver, nt = struct.unpack_from('<2I', b, 4)
    draw = struct.unpack_from('<f', b, 12)[0]
    if ver != 1:
        raise GroundError('%s: ground format version %d; this build reads version 1' % (name, ver))
    if not 1 <= nt <= GROUND_MAX_TILES or not GROUND_DRAW[0] <= draw <= GROUND_DRAW[1] or \
            len(b) < GROUND_HEAD + GROUND_TILE * nt:
        raise GroundError('%s: its tile count or draw distance is out of range' % name)
    tiles, nv, ni = [], 0, 0
    for k in range(nt):
        x, y, z, v, i, zero = struct.unpack_from('<3f3I', b, GROUND_HEAD + GROUND_TILE * k)
        if not all(math.isfinite(q) and abs(q) <= GROUND_MAX_AT for q in (x, y, z)) or \
                not 3 <= v <= GROUND_MAX_VERTS or not 3 <= i <= GROUND_MAX_INDICES or i % 3 or zero:
            raise GroundError('%s: tile %d: a number out of range' % (name, k))
        tiles.append(((x, y, z), v, nv, i, ni))
        nv += v
        ni += i
    vat = GROUND_HEAD + GROUND_TILE * nt
    iat = vat + GROUND_VERT * nv
    if iat + 2 * ni != len(b):
        raise GroundError("%s: its counts don't add up to its length" % name)
    if ground_size(tiles) > GROUND_MAX_DATA:
        raise GroundError('%s: its vertex data would pass %d MB' % (name, GROUND_MAX_DATA >> 20))
    out = []
    for k, (at, v, v0, i, i0) in enumerate(tiles):
        for q in struct.iter_unpack('<5f8x', b[vat + GROUND_VERT * v0:vat + GROUND_VERT * (v0 + v)]):
            if not all(-GROUND_MAX_POS <= c <= GROUND_MAX_POS for c in q):   # (a NaN fails too)
                raise GroundError('%s: tile %d: a vertex out of range' % (name, k))
        if max(struct.unpack_from('<%dH' % i, b, iat + 2 * i0)) >= v:
            raise GroundError('%s: tile %d: a triangle names a vertex it does not have' % (name, k))
        out.append((at, v, vat + GROUND_VERT * v0, i, iat + 2 * i0))
    return draw, out


def ground_size(tiles):
    """runtime/map_ground.c map_ground_size: the tiles' vertex data as built, at 32 bytes a vertex."""
    return sum(32 * v + 2 * i + 64 for _, v, _, i, _ in tiles)


def ground_chunks(tiles):
    """runtime/map_ground.c map_ground_chunks: the tiles' vertex data in chunks, [(first tile, count)]: tiles in file
    order, as many as fit GROUND_CHUNK at 32 bytes a vertex (the biggest layout a ground fills)."""
    out, size = [], 0
    for k, (_, v, _, i, _) in enumerate(tiles):
        s = 32 * v + 2 * i + 64
        if not out or size + s > GROUND_CHUNK:
            out.append([k, 0])
            size = 0
        out[-1][1] += 1
        size += s
    return [tuple(c) for c in out]


def ground_template(src, material):
    """runtime/map_ground.c map_ground_template: what a ground drawn with a material of prop group chunk src copies:
    (the material's first mesh's offset, its model's offset, its vertex data number), or GroundError(why)."""
    U = lambda o: struct.unpack_from('<I', src, o)[0]
    n = len(src)
    if n < 48 or not (U(24) <= n and 80 <= n - U(24)):
        raise GroundError('not a prop group chunk')
    M = _Models(src)
    if not M.ok or M.vn < M.mc:
        raise GroundError("a prop group chunk this build doesn't read")
    if material >= M.ac:
        raise GroundError('the group has no material %d' % material)
    steps = 0
    for m in range(M.mc):
        md = M.mo + M.ml + 68 * m
        at, count = M.mo + U(md), U(md + 4)
        steps += 1 + count
        if count > PLACE_MAX_MESHES or not (at <= n and 64 * count <= n - at) or steps > PLACE_LIST_STEPS:
            raise GroundError("a prop group chunk this build doesn't read")
        for j in range(count):
            if struct.unpack_from('<H', src, at + 64 * j + 20)[0] == material:
                return at + 64 * j, md, U(M.vl + 4 * m)
    raise GroundError("no model of the group uses material %d" % material)


def ground_layout(src, svd, mesh, material):
    """The vertex layout of the template mesh (at mesh of group chunk src) in its vertex data chunk svd, as
    map_ground_group reads it: (stride, attribute list offset, attribute count, the vertex buffer's last word, the index
    buffer's, [(type, size, offset in the vertex)]). GroundError(why) when an attribute is one a ground file doesn't
    fill."""
    vn = len(svd)

    def vok(at, ln):
        return at <= vn and ln <= vn - at
    vb, ib = struct.unpack_from('<2I', src, mesh + 8)
    if vn < 48:
        raise GroundError("vertex data this build doesn't read")
    vo, vc, iio, iic = struct.unpack_from('<4I', svd, 0)
    if vb >= vc or ib >= iic or not vok(vo + 24 * vb, 24) or not vok(iio + 12 * ib, 12):
        raise GroundError("vertex data this build doesn't read")
    _, _, stride, ao, an, vtail = struct.unpack_from('<6I', svd, vo + 24 * vb)
    if not 1 <= an <= 16 or not vok(ao, 4 * an):
        raise GroundError("vertex data this build doesn't read")
    attrs, at = [], 0
    for q in range(an):
        t, size = struct.unpack_from('<2H', svd, ao + 4 * q)
        if t not in GROUND_FILLS or GROUND_FILLS[t][0] != size or t in [a[0] for a in attrs]:
            raise GroundError("material %d's vertices hold more than a ground file does (attribute %d)" % (material, t))
        attrs.append((t, size, at))
        at += size
    if at != stride or 0 not in [a[0] for a in attrs]:
        raise GroundError("vertex data this build doesn't read")
    return stride, ao, an, vtail, struct.unpack_from('<I', svd, iio + 12 * ib + 8)[0], attrs


def ground_group(src, svd, ground, material, pos, vdi):
    """runtime/map_ground.c map_ground_group: a prop group chunk and the vertex data chunks it draws, for ground file
    ground (bytes read_ground accepts) at pos (3 32-bit floats): (group chunk, [vertex data chunk], lo, hi) or
    GroundError(why). src: the group chunk whose material it wears; svd: the vertex data chunk
    ground_template names; vdi: the number the first new chunk gets in the map's propvd table (the others follow)."""
    import math
    n = len(src)
    U = lambda o: struct.unpack_from('<I', src, o)[0]

    def ok(at, ln):
        return at <= n and ln <= n - at
    mesh, model, _ = ground_template(src, material)
    B = U(24)
    M = _Models(src)
    lods, lod_off, ic, io, st = U(B + 12), U(B + 16), U(B + 20), U(B + 24), U(B + 76)
    if not ok(B + lod_off, lods * 36) or not lods or not ok(B + io, ic * PLACE_REC) or not ic or not ok(B + st, 28):
        raise GroundError("a prop group chunk this build doesn't read")
    c_off, c_n = struct.unpack_from('<2I', src, B + st + 16)
    if not c_n or not ok(B + c_off, PLACE_BOX):
        raise GroundError("a stream table this build doesn't read")
    stride, ao, an, vtail, itail, attrs = ground_layout(src, svd, mesh, material)
    # the material's textures, as the map numbers them: what the stream box lists besides the vertex data
    ma = M.mh + M.al + 136 * material
    ro, rc = U(ma + 60), U(ma + 64)
    if rc > PLACE_MAX_REFS or not ok(M.mh + ro, 4 * rc):
        raise GroundError("a material this build doesn't read")
    tex = []
    for r in range(rc):
        t = struct.unpack_from('<H', src, M.mh + ro + 4 * r)[0]
        if t >= M.tn:
            raise GroundError("a material this build doesn't read")
        g = U(M.tl + 8 * t + 4) & 0xffff
        if g != 0xffff and g not in tex:
            tex.append(g)
    draw, tiles = read_ground('the ground', ground)
    nt = len(tiles)
    # the vertex data: one vertex buffer and one index buffer per tile, in the template's layout
    chunks, vds, boxes, where = ground_chunks(tiles), [], [], []   # where: per tile (chunk, buffer number in it, its tiles)
    if vdi + len(chunks) > 0xffff:
        raise GroundError('its vertex data passes entry 65534 of the map')
    for c, (c0, cn) in enumerate(chunks):
        # tile 0's index buffer is listed again last, as its depth pass's: that can't be number 0 (no depth pass)
        v = bytearray(60 + 36 * cn)
        struct.pack_into('<4I', v, 0, 48, cn, 48 + 24 * cn, cn + 1)

        def vput(blob, align):
            v.extend(bytes(-len(v) % align))
            at = len(v)
            v.extend(blob)
            return at
        attr_at = vput(svd[ao:ao + 4 * an], 4)
        vput(b'', 4096)
        for k, (_, nv, va, ni, ia) in enumerate(tiles[c0:c0 + cn]):
            lo, hi, far, out = [math.inf] * 3, [-math.inf] * 3, 0.0, bytearray(stride * nv)
            for i in range(nv):
                e = ground[va + GROUND_VERT * i:va + GROUND_VERT * (i + 1)]
                p = struct.unpack_from('<3f', e)
                for q in range(3):
                    lo[q], hi[q] = min(lo[q], p[q]), max(hi[q], p[q])
                far = max(far, p[0] * p[0] + p[1] * p[1] + p[2] * p[2])
                for t, size, o in attrs:
                    f = GROUND_FILLS[t][1]
                    out[stride * i + o:stride * i + o + size] = b'\xff' * 4 if f is None else e[f:f + size]
            boxes.append((lo, hi, f32(math.sqrt(far))))
            where.append((c, k, cn))
            struct.pack_into('<6I', v, 48 + 24 * k, vput(out, 16), nv, stride, attr_at, an, vtail)
            struct.pack_into('<3I', v, 48 + 24 * cn + 12 * k, vput(ground[ia:ia + 2 * ni], 16), ni,
                             itail)
        v[48 + 36 * cn:60 + 36 * cn] = v[48 + 24 * cn:60 + 24 * cn]
        vput(b'', 4096)
        vds.append(bytes(v))
    if sum(map(len, vds)) > GROUND_MAX_DATA:
        raise GroundError('its vertex data passes %d MB' % (GROUND_MAX_DATA >> 20))
    # the group: the source's chunk with its own models, LODs, props, instances, render tree and stream box
    d = bytearray(src)

    def put(blob, align):
        d.extend(bytes(-len(d) % align))
        at = len(d)
        d.extend(blob)
        return at
    tmesh, depth = bytearray(src[mesh:mesh + 64]), U(mesh + 40)
    meshes = put(bytes(64 * nt), 16)
    for k in range(nt):
        bn = where[k][1]
        struct.pack_into('<2I', tmesh, 8, bn, bn)
        if depth:   # the depth and shadow pass's index buffer
            struct.pack_into('<I', tmesh, 40, bn or where[k][2])
        d[meshes + 64 * k:meshes + 64 * k + 64] = tmesh
    models = put(bytes(68 * nt), 16)
    all_lo, all_hi = [math.inf] * 3, [-math.inf] * 3
    for k, (lo, hi, far) in enumerate(boxes):
        r = bytearray(src[model:model + 68])
        struct.pack_into('<2I', r, 0, meshes + 64 * k - M.mo, 1)
        struct.pack_into('<7f', r, 12, *hi, *lo, far)
        d[models + 68 * k:models + 68 * k + 68] = r
        for q in range(3):
            all_lo[q], all_hi[q] = min(all_lo[q], lo[q]), max(all_hi[q], hi[q])
    struct.pack_into('<6f', d, M.mo, *all_hi, *all_lo)
    struct.pack_into('<2I', d, M.mo + 24, models - M.mo, nt)
    struct.pack_into('<2I', d, 40, put(b''.join(struct.pack('<I', vdi + c) for c, *_ in where), 4), nt)
    lod_at = put(bytes(36 * nt), 4)
    prop_at = put(b''.join(struct.pack('<2I', k, 1) for k in range(nt)), 4)
    inst = put(bytes(PLACE_REC * nt), 16)
    tinst = bytearray(src[B + io:B + io + PLACE_REC])
    struct.pack_into('<I', tinst, 96, 0)
    struct.pack_into('<H', tinst, 102, 0)      # no entry of a condition table (below)
    L, H = [math.inf] * 3, [-math.inf] * 3
    spheres, dvs = [], []
    cbox = [([math.inf] * 3, [-math.inf] * 3) for _ in chunks]     # each vertex data chunk's tiles
    for k, ((lo, hi, _), t) in enumerate(zip(boxes, tiles)):
        c = [f32((lo[q] + hi[q]) / 2) for q in range(3)]
        h = [f32((hi[q] - lo[q]) / 2) for q in range(3)]
        rad = f32(math.sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]))
        struct.pack_into('<8fI', d, lod_at + 36 * k, *c, *h, rad, draw, k)
        p = [f32(pos[q] + t[0][q]) for q in range(3)]
        w = [f32(p[q] + c[q]) for q in range(3)]
        struct.pack_into('<16f', tinst, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, *p, 1)
        struct.pack_into('<7f', tinst, 64, *p, *w, rad)
        struct.pack_into('<H', tinst, 92, k)
        d[inst + PLACE_REC * k:inst + PLACE_REC * (k + 1)] = tinst
        for q in range(3):
            a0, a1, (cl, ch) = f32(p[q] + lo[q]), f32(p[q] + hi[q]), cbox[where[k][0]]
            L[q], H[q], cl[q], ch[q] = min(L[q], a0), max(H[q], a1), min(cl[q], a0), max(ch[q], a1)
        spheres.append((*w, rad))
        far = float(draw) + rad     # as the game's leaves: drawn to the last LOD's distance from the sphere
        dvs.append(f32(far * far))
    nodes, total, top = _render_tree(d, put, B, spheres, dvs)
    # a stream box per vertex data chunk: while the camera is within the draw distance of its tiles
    nc, ntx = len(chunks), len(tex)
    la = put(struct.pack('<%dH' % nc, *range(vdi, vdi + nc)), 4)
    lb = put(struct.pack('<%dH' % ntx, *tex), 4)
    ia_ = put(struct.pack('<%dH' % nc, *range(nc)), 4)
    ib_ = put(struct.pack('<%dH' % ntx, *range(ntx)), 4)
    sbox = put(bytes(PLACE_BOX * nc), 4)
    for c, (cl, ch) in enumerate(cbox):
        box = bytearray(src[B + c_off:B + c_off + PLACE_BOX])
        for q in range(3):
            struct.pack_into('<f', box, 4 * q, f32((cl[q] + ch[q]) / 2))
            struct.pack_into('<f', box, 12 + 4 * q, f32((ch[q] - cl[q]) / 2 + draw))
        k1, k2 = struct.unpack_from('<2I', box, 36)
        struct.pack_into('<4I', box, 28, ia_ + 2 * c - B, ib_ - B, 1 << 16 | k1 & 0xffff, k2 & 0xffff0000 | ntx)
        d[sbox + PLACE_BOX * c:sbox + PLACE_BOX * (c + 1)] = box
    table = put(struct.pack('<7I', la - B, nc, lb - B, ntx, sbox - B, nc, nc), 4)
    put(b'', 16)
    struct.pack_into('<6I', d, B + 4, nt, prop_at - B, nt, lod_at - B, nt, inst - B)
    struct.pack_into('<3I', d, B + 36, total, nodes - B, top)
    if U(B + 56) == U(B + 76):   # as place_group
        struct.pack_into('<I', d, B + 56, table - B)
    struct.pack_into('<I', d, B + 76, table - B)
    for wd in (7, 8, 15, 16, 17, 18):
        struct.pack_into('<I', d, B + 4 * wd, 0)
    if ok(B + 80, 4):
        struct.pack_into('<I', d, B + 80, 0)
    if ok(B + 88, 4):    # no condition table: the source's would hide the ground at some points of the story
        struct.pack_into('<I', d, B + 88, 0)
    return bytes(d), vds, L, H


def zlib_stored(data):
    """data as a zlib stream of stored blocks (runtime/map_overlay.c zlib_stored)."""
    z = bytearray(b'\x78\x01')
    i = 0
    while True:
        k = min(65535, len(data) - i)
        z += bytes([1 if i + k == len(data) else 0]) + struct.pack('<HH', k, k ^ 0xffff) + data[i:i + k]
        i += k
        if i == len(data):
            break
    z += struct.pack('>I', zlib.adler32(bytes(data)))
    return bytes(z)


def stored_xbc1(data, name=b''):
    """data as an xbc1 chunk whose zlib stream is stored blocks (runtime/map_overlay.c site_chunk), padded to 16."""
    z = zlib_stored(data)
    head = bytearray(48)
    head[:4] = b'xbc1'
    struct.pack_into('<III', head, 4, 1, len(data), len(z))
    head[20:20 + len(name)] = name
    out = bytes(head) + z
    return out + bytes(-len(out) % 16)


def patch(blob, fixes):
    """The file with its fix lines applied (an xbc1 chunk unpacked and stored again, as runtime/map_overlay.c)."""
    xb = blob[:4] == b'xbc1'
    d = bytearray(zlib.decompress(blob[48:48 + u32(blob, 12)]) if xb else blob)
    for at, w, v in fixes:
        struct.pack_into('<H' if w == 'u16' else '<I', d, at, v)
    if not xb:
        return bytes(d)
    z = zlib_stored(d)
    head = bytearray(blob[:48])
    struct.pack_into('<II', head, 4, 1, len(d))
    struct.pack_into('<I', head, 12, len(z))
    out = bytes(head) + z
    return out + bytes(-len(out) % 16)


def cmd_verify(a):
    sites = []
    heads, layout, report, gsize, built, _ = combine(a.game, [a.out], sites)
    bad = 0
    for f, opt in (('wismhd', a.map), ('winvhe', a.nav)):
        if not opt:
            continue
        mh, src, h = readb(opt[0]), Source(opt[1]), heads[f]
        by_at = {p: blob for p, n, m, fn, blob, _ in layout[f]}
        for name in file_tables(f):
            t = T[name]
            c1, o1 = table_at(h, name)
            c2, o2 = table_at(mh, name)
            if name == 'group':   # the sites' entries, after the edited header's
                c1 -= len(sites)
            elif name == 'propvd':
                c1 -= sum(t['ground']['nvd'] for t in sites if t['ground'])
            if c1 != c2:
                print('FAIL %s %s: %d entries, the edited header has %d' % (f, name, c1, c2))
                bad += 1
                continue
            es = t['esize']
            for i in range(c1):
                e1, e2 = h[o1 + i * es:o1 + (i + 1) * es], mh[o2 + i * es:o2 + (i + 1) * es]
                for r in t['refs']:
                    p1, s1 = struct.unpack_from('<II', e1, r)
                    p2, s2 = struct.unpack_from('<II', e2, r)
                    if s1 != s2 or (p1 < gsize[f]) != (p2 < gsize[f]) or (p1 < gsize[f] and p1 != p2):
                        print('FAIL %s %s %d: pointer (%d, %d), edited (%d, %d)' % (f, name, i, p1, s1, p2, s2))
                        bad += 1
                    elif p1 >= gsize[f]:
                        blob = by_at.get(p1)
                        if blob is None or blob != blob_at(src, p2, f, e2, r):
                            print('FAIL %s %s %d: the piece at %d differs from the edited data at %d' % (f, name, i,
                                                                                                         p1, p2))
                            bad += 1
                    e1 = e1[:r] + bytes(8) + e1[r + 8:]
                    e2 = e2[:r] + bytes(8) + e2[r + 8:]
                if name == 'grid':   # where a grid's cell table is: the cells are compared as a table of their own
                    e1, e2 = e1[:36] + bytes(4) + e1[40:], e2[:36] + bytes(4) + e2[40:]
                if e1 != e2:
                    print('FAIL %s %s %d: fields differ' % (f, name, i))
                    bad += 1
        nv = nav_read(readb(game_file(a.game, f))) if f == 'winvhe' else None
        if isinstance(nv, dict):
            try:
                same = long_range(h, nv) == long_range(mh, nv)
            except struct.error:
                same = False
            if not same:
                print("FAIL winvhe: grid 0's long-range tables differ from the edited header's")
                bad += 1
        print('%s: built %d bytes, xxh64 %016x; data %d + %d bytes in %d pieces' % (
            f, len(h), xxh64(h), gsize[f], sum(n for _, n, *_ in layout[f]), len(layout[f])))
    for path in a.coli or ():
        name = coli_name(path)
        got = built.get(name)
        if got is None or got[0] != readb(path):
            print('FAIL mapcoli/%s: built from the game and the bodies, it is not %s' % (name, path))
            bad += 1
        else:
            print('mapcoli/%s: built %d bytes, xxh64 %016x; %d bodies added, %d changed' % (
                name, len(got[0]), xxh64(got[0]), got[1], got[2]))
    for r in report:
        print(r)
    if bad:
        sys.exit('%d differences' % bad)
    print('ok: every entry and every piece matches the edited map')


def cmd_provenance(a):
    bad, n = 0, 0
    txt = find_ci(a.out, 'pieces.txt')   # found and read as parse() reads it
    if not txt or not os.path.isfile(txt):
        sys.exit('%s: no pieces.txt' % a.out)
    for line in readb(txt).decode('latin-1').splitlines():
        w = [t for t in tokens(line.split('#')[0]) if t]
        if len(w) != 4 or w[0] != 'bodies' or not w[1].startswith('mapcoli/'):
            continue
        name = w[1][len('mapcoli/'):]
        game = game_coli(a.game, name)
        if game is None:
            sys.exit('no %s.wihkar (or map__mapcoli__%s.wihkar) in %s' % (name, name, a.game))
        n += 1
        fn = find_ci(a.out, w[2]) if safe_path(w[2]) else None
        try:
            if not fn or not os.path.isfile(fn):
                raise Left('%s: not a plain file in the pieces folder, or not there' % w[2][:60])
            text, good = provenance_line(name, game, read_bodies(w[2], readb(fn)))
        except (Left, OSError) as e:
            text, good = 'mapcoli/%s provenance: not judged (%s)' % (name, e), False
        print(text)
        bad += not good
    if not n:
        sys.exit('%s: pieces.txt has no bodies line, so nothing to judge' % a.out)
    if bad:
        sys.exit('%d bodies file(s) failed or could not be judged (see the lines above)' % bad)
    print('ok: %d bodies file(s), every added body and mesh header written from fields' % n)


def cmd_combine(a):
    heads, layout, report, gsize, built, map_on = combine(a.game, a.mods)
    for r in report:
        print(r)
    for f in FILES if map_on else ():   # (collision only: the map stays the game's, as the game logs it)
        for p, n, m, fn, blob, patched in layout[f]:
            if patched:
                print('%s: %s served with its numbers fixed (%d bytes, xxh64 %016x)' % (mod_id(m), fn, n,
                                                                                         xxh64(blob)))
        print('%s: %d bytes, xxh64 %016x; data %d + %d bytes in %d pieces' % (
            f, len(heads[f]), xxh64(heads[f]), gsize[f], sum(n for _, n, *_ in layout[f]), len(layout[f])))
    for name, (data, n, ch, k) in built.items():
        print('mapcoli/%s: %d bytes, xxh64 %016x; %d bod%s added, %d changed, from %d mod%s' % (
            name, len(data), xxh64(data), n, 'y' if n == 1 else 'ies', ch, k, '' if k == 1 else 's'))
    if a.out:
        os.makedirs(a.out, exist_ok=True)
        for f in FILES:
            with open(os.path.join(a.out, '%s.%s' % (MAP, f)), 'wb') as w:
                w.write(heads[f])
            with open(os.path.join(a.out, '%s.layout.txt' % DATA[f]), 'w', newline='\n') as w:
                for p, n, m, fn, _, _ in layout[f]:
                    w.write('%d %d %s/%s\n' % (p, n, m, fn))
        for name, (data, *_) in built.items():
            with open(os.path.join(a.out, '%s.wihkar' % name), 'wb') as w:
                w.write(data)


def read_chunk(f, head, table, at):
    """The chunk the (offset, size) pair at byte at of a header table's entries points at in data file f, unpacked;
    None when it isn't a zlib xbc1 chunk."""
    _, off = table_at(head, table)
    f.seek(struct.unpack_from('<I', head, off + at)[0])
    hd = f.read(48)
    if len(hd) < 48 or hd[:4] != b'xbc1' or u32(hd, 4) != 1:
        return None
    return zlib.decompress(f.read(u32(hd, 12)))


def ground_materials(src, vertex_data):
    """The materials of prop group chunk src that suit ground: a ground line can name them (ground_layout) and their first
    mesh is in the depth pass (one that isn't is see-through: water, mist). vertex_data(n): vertex data chunk n."""
    out, seen = [], {}
    for m in range(_Models(src).ac):
        try:
            mesh, _, v = ground_template(src, m)
            if v not in seen:
                seen[v] = vertex_data(v)
            if seen[v] is not None and u32(src, mesh + 40):
                ground_layout(src, seen[v], mesh, m)
                out.append(m)
        except GroundError:
            pass
    return out


def cmd_props(a):
    """The props a place line can name: per prop group, each prop with an instance of its own, its instance count,
    the first instance's spot (what a copy starts from) and bounding radius; with --coli, the named collision files
    that hold its own collision (place_coli's match: the body kinds a copy would get). With --materials, the materials
    that suit drawn ground instead."""
    head = readb(game_file(a.game, 'wismhd'))
    c, off = table_at(head, 'group')
    colis = []
    for name in a.coli or ():
        raw = game_coli(a.game, name)
        v = coli_view(raw) if raw is not None else None
        if v is None:
            sys.exit('no collision file %s.wihkar this reads in %s' % (name, a.game))
        v['fields'] = {(o, ti) for ti, pl in v['patches'] for o in pl}
        colis.append((name, v))
    with open(game_file(a.game, 'wismda'), 'rb') as f:
        for e in (a.group if a.group else range(c)):
            if not 0 <= e < c:
                sys.exit('no group %d (the header has %d)' % (e, c))
            at, n = struct.unpack_from('<II', head, off + 64 * e + 52)
            f.seek(at)
            hd = f.read(48)
            if len(hd) < 48 or hd[:4] != b'xbc1' or u32(hd, 4) != 1:
                print('group %d: chunk not read' % e)
                continue
            ch = zlib.decompress(f.read(u32(hd, 12)))
            B = u32(ch, 24)
            ic, io = u32(ch, B + 20), u32(ch, B + 24)
            first, count = {}, {}
            for i in range(ic):
                r = B + io + PLACE_REC * i
                prop = struct.unpack_from('<H', ch, r + 92)[0]
                count[prop] = count.get(prop, 0) + 1
                first.setdefault(prop, struct.unpack_from('<3f', ch, r + 64) + struct.unpack_from('<f', ch, r + 88))
            if a.materials:
                # ground in a group with an id at +36 or the flag 0x80000 stayed hidden in the game (3 such groups
                # tried, 6 others showed it); what the two mean is not traced
                odd = u32(head, off + 64 * e + 36) or u32(head, off + 64 * e + 60) & 0x80000
                print('group %d: materials for drawn ground: %s%s' % (e, ', '.join(map(str, ground_materials(
                    ch, lambda v: read_chunk(f, head, 'propvd', 8 * v)))) or 'none', ' (a group whose ground may stay '
                    'hidden: take another)' if odd else ''))
                continue
            print('group %d: %d props with instances, %d instances' % (e, len(first), ic))
            kinds = {}   # prop -> [(file, body kinds)]
            props = sorted(first)
            for name, v in colis:
                pl = []
                for prop in props:
                    _, frm, sph, others = place_source(ch, (prop, 0.0, 0.0, 0.0, 0.0, 1.0, False))
                    pl.append({'src': 0, 'group': e, 'prop': prop, 'at': (0.0, 0.0, 0.0), 'yaw': 0.0, 'scale': 1.0,
                               'from': frm, 'sphere': sph, 'others': others})
                try:
                    _, nb, _, _ = place_coli([v], v, pl)
                except ColiError as err:
                    sys.exit('%s: %s' % (name, err.args[0]))
                for prop, n in zip(props, nb):
                    if n:
                        kinds.setdefault(prop, []).append((name, n))
            for prop in props:
                x, y, z, rad = first[prop]
                where = ''.join(', collision in %s (%d kind%s)' % (nm, n, '' if n == 1 else 's')
                                for nm, n in kinds.get(prop, ()))
                print('  prop %d: %d instance%s, first at (%.1f, %.1f, %.1f), radius %.1f%s' % (
                    prop, count[prop], '' if count[prop] == 1 else 's', x, y, z, rad, where))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    for c in ('make', 'verify'):
        p = sub.add_parser(c)
        p.add_argument('out')
        p.add_argument('--game', required=True)
        p.add_argument('--map', nargs=2, metavar=('HD', 'SRC'))
        p.add_argument('--nav', nargs=2, metavar=('HD', 'SRC'))
        p.add_argument('--coli', action='append', metavar='WIHKAR')
        p.add_argument('--place', metavar='TXT', help='a file of place and ground lines to write into pieces.txt')
    p = sub.add_parser('provenance')
    p.add_argument('out')
    p.add_argument('--game', required=True)
    p = sub.add_parser('props')
    p.add_argument('--game', required=True)
    p.add_argument('--group', type=int, action='append')
    p.add_argument('--coli', action='append', metavar='NAME', help='a collision file (mapcoli/<NAME>) to look up')
    p.add_argument('--materials', action='store_true', help='list the materials that suit a ground line instead')
    p = sub.add_parser('combine')
    p.add_argument('--game', required=True)
    p.add_argument('mods', nargs='+')
    p.add_argument('--out')
    a = ap.parse_args()
    {'make': cmd_make, 'verify': cmd_verify, 'provenance': cmd_provenance, 'combine': cmd_combine,
     'props': cmd_props}[a.cmd](a)


if __name__ == '__main__':
    main()
