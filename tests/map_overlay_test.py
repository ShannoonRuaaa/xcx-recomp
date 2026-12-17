"""Map mods as pieces (runtime/map_overlay.c, tools/map_pieces.py) on a small made-up map: no game data.

The test writes a game archive (sts.arh + sts.ard) holding a tiny world map, edits it the old way (chunks appended to
a copy of the data file, the header repointed, a texture added), turns that into pieces with map_pieces.py make,
checks them with verify, and adds a second mod by hand that clashes with the first on one entry, adds a texture of
its own (numbered after the first mod's, so its prop group chunk is served with the number fixed) and a nav tile with
a cell pointing at it. tests/map_overlay_check.c then serves the four map files from runtime/map_overlay.c, and every byte
it serves must equal map_pieces.py combine's headers and data layout. Also: no mod with pieces (the overlay stays
off), a mod made for another game version and one with a bad line (both left out), and a pieces.txt changed after
the start (applies at the next start).

    python tests/map_overlay_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import map_pieces as mp  # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def xbc1(data, name='test'):
    z = zlib.compress(data, 9)
    return b'xbc1' + struct.pack('<III', 1, len(data), len(z)) + b'\0' * 4 + name.encode().ljust(28, b'\0') + z


def group_chunk(texture, vd=(), links=()):
    """A prop group chunk the tool and the overlay understand: base 64, stream table at base + 40 (list A: vertex
    data 1, list B: texture `texture`), texture list at 200 (two entries: global `texture`, and 0xffff = none), the
    model -> vertex data list at 224 (u32 each, words 10/11) and the links to placement chunks at 256 (32 bytes each,
    the placement entry first; words 14/15)."""
    d = bytearray(256 + 32 * len(links))
    struct.pack_into('<I', d, 24, 64)                       # base
    struct.pack_into('<II', d, 32, 200, 2)                  # texture list
    struct.pack_into('<I', d, 64 + 56, 40)                  # stream table, from base
    struct.pack_into('<4I', d, 64 + 40, 30, 1, 34, 1)       # A at base+30 (1), B at base+34 (1)
    struct.pack_into('<H', d, 64 + 30, 1)
    struct.pack_into('<H', d, 64 + 34, texture)
    struct.pack_into('<4H', d, 200, 0xffff, 0xffff, texture, 2)
    struct.pack_into('<4H', d, 208, 0xffff, 0xffff, 0xffff, 2)
    if vd:
        struct.pack_into('<II', d, 40, 224, len(vd))
        struct.pack_into('<%dI' % len(vd), d, 224, *vd)
    if links:
        struct.pack_into('<II', d, 56, 256, len(links))
        for i, p in enumerate(links):
            struct.pack_into('<I', d, 256 + 32 * i, p)
    return xbc1(bytes(d), 'group')


def terrain_chunk(vds):
    """A terrain set chunk as the tool reads it: groups block at 64 (word 14), its groups at +8 (36 bytes each,
    terrain vertex data per level of detail at +24 and +28)."""
    d = bytearray(64 + 8 + 36 * len(vds))
    struct.pack_into('<I', d, 56, 64)
    struct.pack_into('<II', d, 64, 8, len(vds))
    for i, (a, b) in enumerate(vds):
        struct.pack_into('<II', d, 64 + 8 + 36 * i + 24, a, b)
    return xbc1(bytes(d), 'terrain')


def tag_sec(tag, flags, payload):
    return struct.pack('>I4s', (8 + len(payload)) | (flags << 30), tag.encode()) + payload


def coli_file(data, items, patches, entries):
    """A made-up region collision file: a '1RAS' archive whose first entry is a tagfile (SDKV, DATA, TYPE, INDX) of
    data, items [(type, offset, count)] and patches [(type, [offsets])]; entries: the archive's other entries, each
    padded to pad bytes as given [(bytes, pad)]."""
    item = b''.join(struct.pack('<III', *i) for i in items)
    ptch = b''.join(struct.pack('<II', t, len(p)) + struct.pack('<%dI' % len(p), *p) for t, p in patches)
    tag = tag_sec('TAG0', 0, tag_sec('SDKV', 0, b'20230200') + tag_sec('DATA', 1, data) + coli_types() +
                  tag_sec('INDX', 0, tag_sec('ITEM', 0, item) + tag_sec('PTCH', 0, ptch)))
    blobs = [(tag, 128)] + entries
    head = bytearray(160 + 64 * len(blobs))
    head[:16] = b'1RAS' + struct.pack('<III', 0, 0x101, len(blobs))
    head += bytes(-len(head) % 128)
    body, pos = bytearray(), len(head)
    for i, (b, pad) in enumerate(blobs):
        b = b + bytes(-len(b) % pad)
        struct.pack_into('<II', head, 160 + 64 * i, pos, len(b))
        head[168 + 64 * i:176 + 64 * i] = (b'ent%d' % i).ljust(8, b'\0')
        body += b
        pos += len(b)
    body += bytes(-pos % 2048)
    struct.pack_into('<I', head, 4, len(head) + len(body))
    return bytes(head + body)


def coli_types():
    """A TYPE section the tool reads the body array's type from: types 1-9 named t1..t9 but type 5, the body type
    (32 bytes; its size in TBDY), as a Havok 2023 tagfile lists them."""
    names = ['t%d' % i for i in range(10)]
    names[5] = mp.BODY_TYPE
    tst = b''.join(n.encode() + b'\0' for n in names)
    tna = bytes([10]) + b''.join(bytes([i, 0]) for i in range(1, 10))     # name i, no template arguments
    tbdy = bytes([5, 0, 8, 32, 8])                                          # type 5: no parent, flags 8: size 32, align 8
    return tag_sec('TYPE', 0, tag_sec('TST1', 0, tst) + tag_sec('TNA1', 0, tna) + tag_sec('TBDY', 0, tbdy))


# the made-up collision: a root (item 1) pointing at the body array (item 2: two 32-byte bodies, each pointing at its
# shape, item 3, and the name "ground", item 4), the shape after the array, and an empty array (item 5) at the end
COLI_ITEMS = [(0, 0, 0), (2 | 0x10 << 24, 0, 1), (5 | 0x20 << 24, 16, 2), (7 | 0x10 << 24, 80, 1),
              (8 | 0x20 << 24, 112, 6), (5 | 0x20 << 24, 128, 0)]
COLI_PATCHES = [(2, [0]), (5, [16, 48]), (8, [24, 56])]
COLI_ENTRIES = [(b'IDM\0' + b'm' * 36, 64), (b'IDV\0' + b'v' * 124, 128)]


def coli_data():
    d = bytearray(128)
    struct.pack_into('<Q', d, 0, 2)
    for i in range(2):
        struct.pack_into('<QQ4f', d, 16 + 32 * i, 3, 4, 1.0 + i, 2.0, 3.0, 0.0)
    d[80:112] = struct.pack('<I', 16) + b'game shape' + bytes(18)
    d[112:118] = b'ground'
    return bytes(d)


def coli_add(shapes, extra=None, move=(), reshape=()):
    """The made-up collision with one body per shape (32 bytes each, a copy of body 0 pointing at its shape), made
    the way the collision tool adds land: the body array grows in place, everything after it moves, the shapes go to
    the end with an item each. extra: (patch type, offset in the first shape, item) of one more pointer field. move:
    [(game body, x)] sets a game body's first float; reshape: [(game body, shape)] points a game body at one of the
    new shapes (by its place in shapes)."""
    d, items, patches = bytearray(coli_data()), [list(i) for i in COLI_ITEMS], [[t, list(p)] for t, p in COLI_PATCHES]
    ins, delta = 16 + 32 * 2, 32 * len(shapes)
    recs = b''.join(bytes(d[16:48]) for _ in shapes)
    d = d[:ins] + recs + d[ins:]
    for it in items[1:]:
        if it[1] >= ins:
            it[1] += delta
    items[2][2] += len(shapes)
    for p in patches:
        p[1] = [o + delta if o >= ins else o for o in p[1]]
    d += bytes(-len(d) % 16)
    first = len(items)
    for j, sh in enumerate(shapes):
        at = len(d)
        d += sh + bytes(-len(sh) % 16)
        struct.pack_into('<Q', d, ins + 32 * j, len(items))
        items.append([7 | 0x10 << 24, at, 1])
        patches[1][1].append(ins + 32 * j)
        patches[2][1].append(ins + 32 * j + 8)
        if extra and j == 0:
            t, off, target = extra
            struct.pack_into('<Q', d, at + off, target)
            patches.append([t, [at + off]])
    for i, x in move:
        struct.pack_into('<f', d, 16 + 32 * i + 16, x)
    for i, j in reshape:
        struct.pack_into('<Q', d, 16 + 32 * i, first + j)
    for p in patches:
        p[1].sort()
    return coli_file(bytes(d), [tuple(i) for i in items], [(t, p) for t, p in patches],
                     [(b, 128) for b, _ in COLI_ENTRIES])


class Game:
    """The made-up map: map header + data and nav header + data, and the archive holding them."""

    def __init__(self, folder, coli=None, more_coli=()):
        """coli: the sea-wide collision file (ma00a_grd) when not the made-up one; more_coli: [(name, bytes)] of other
        collision files."""
        self.dir = folder
        folder.mkdir(parents=True)
        # map data: chunks at 4 KB, then a tail that is not 4 KB long
        da, self.chunk = bytearray(), {}
        for name in ('terrain0', 'terrain1', 'group0', 'group1', 'pv0', 'pv1', 'tex0', 'tex1', 'tex2'):
            da += bytes(-len(da) % 4096)
            self.chunk[name] = (len(da), 1000 + len(name) * 17)
            da += xbc1(name.encode() * 60, name) if not name.startswith('group') else group_chunk(1)
        da += b'tail' * 25
        self.da = bytes(da)
        h = bytearray(800)
        struct.pack_into('<4s', h, 0, b'DMSM')

        def table(cw, ow, at, entries):
            struct.pack_into('<II', h, 4 * cw, len(entries), at)
            for i, e in enumerate(entries):
                h[at + i * len(e):at + (i + 1) * len(e)] = e

        def ref_entry(size, at, chunk, extra=0):
            e = bytearray(size)
            o, n = self.chunk[chunk]
            struct.pack_into('<II', e, at, o, 1000)
            struct.pack_into('<f', e, 0, 1.5 + extra)
            return bytes(e)
        table(6, 7, 256, [ref_entry(76, 52, 'terrain0'), ref_entry(76, 52, 'terrain1', 1)])
        table(8, 9, 416, [ref_entry(64, 52, 'group0'), ref_entry(64, 52, 'group1')])
        table(20, 21, 544, [struct.pack('<II', self.chunk['pv0'][0], 1000), struct.pack('<II', self.chunk['pv1'][0], 1000)])
        tex = [struct.pack('<5I', self.chunk['tex%d' % i][0], 1000, 0, 0, 32) for i in range(3)]
        table(22, 23, 560, tex)
        struct.pack_into('<II', h, 4 * 56, 624, 2)
        struct.pack_into('<4I', h, 624, 0, 0x31535453, 3, 656)
        struct.pack_into('<4I', h, 640, 1, 0x31535453, 3, 716)
        for k, at in enumerate((656, 716)):
            for i in range(3):
                h[at + 20 * i:at + 20 * (i + 1)] = tex[i] if k == 0 or i != 2 else struct.pack('<5I', *struct.unpack(
                    '<5I', tex[i])[:4], 33)   # copy 3 differs, as the game's does
        h[780:800] = b'not in any table....'
        self.hd = bytes(h)
        # nav: 3 tiles of 2048 bytes, 3 grids, cells
        nd = b''.join(bytes([65 + i]) * 2048 for i in range(3)) + b'navtail'
        # and grid 0's two long-range tables (listed at words 6/7, 24 bytes per grid): size words, two words of
        # their own, a u16 per cell
        nh = bytearray(464)
        struct.pack_into('<4sI', nh, 0, b'NVMS', 0x1013)
        struct.pack_into('<6I', nh, 8, 64, 3, 112, 3, 320, 3)
        for i in range(3):
            struct.pack_into('<4I', nh, 64 + 16 * i, 3, 2048 * i, 2048, 1024)
        for g, (at, n) in enumerate(((304, 4), (312, 1), (314, 1))):
            struct.pack_into('<IIf3f3f', nh, 112 + 64 * g, 2, 2, 300.0, 0.0, 1500.0, 0.0, -300.0, -1000.0, -300.0)   # max = min + (cols - 1) * tile, as the game's
            struct.pack_into('<II', nh, 112 + 64 * g + 36, at, n)
        struct.pack_into('<4H', nh, 304, 1, 2, 3, 0)
        struct.pack_into('<2I', nh, 320, 400, 432)
        for at, own in ((400, b'longA...'), (432, b'longB...')):
            struct.pack_into('<4I8s4H', nh, at, 2, 2, 24, 4, own, 7, 0, 8, 9)
        self.vd, self.vh = nd, bytes(nh)
        files = {'wismhd': self.hd, 'wismda': self.da, 'winvhe': self.vh, 'winvda': self.vd}
        for ext, b in files.items():
            (folder / ('ma9990.' + ext)).write_bytes(b)
        self.coli = coli or coli_file(coli_data(), COLI_ITEMS, COLI_PATCHES, COLI_ENTRIES)
        (folder / 'ma00a_grd.wihkar').write_bytes(self.coli)
        for name, b in more_coli:
            (folder / ('%s.wihkar' % name)).write_bytes(b)
        # the archive: an entry nobody asks for first, then the four, then the collision; 16-byte alignment
        entries = [('/other/file.bin', b'x' * 33, 33)] + [('/map/ma9990.' + e, b, len(b) if e.endswith('hd') or
                                                          e.endswith('he') else 0) for e, b in files.items()]
        entries.append(('/map/mapcoli/ma00a_grd.wihkar', self.coli, 0))
        entries += [('/map/mapcoli/%s.wihkar' % name, b, 0) for name, b in more_coli]
        arh = bytearray(b'arh2' + struct.pack('<III', len(entries), 16, 0))
        ard = bytearray()
        for path, data, un in entries:
            arh += struct.pack('<QII', mp.xxh64(path.encode()), len(data), un)
            ard += data + bytes(-len(data) % 16)
        (folder / 'sts.arh').write_bytes(arh)
        (folder / 'sts.ard').write_bytes(ard)


def edited_top(game, out):
    """The first mod, made the old way: terrain 0 repointed and its bounds moved, a texture and a vertex data entry
    added (the tables moved to the header's end, as the texture tool does) and prop group 1 using both (its texture
    lists and its model -> vertex data list), nav tile 1 replaced."""
    h, da = bytearray(game.hd), bytearray(game.da)

    def append(blob):
        da.extend(bytes(-len(da) % 4096))
        at = len(da)
        da.extend(blob)
        return at
    t0 = xbc1(b'our terrain' * 99)
    struct.pack_into('<II', h, 256 + 52, append(t0), 1089)
    struct.pack_into('<f', h, 256 + 4, 99.0)
    tex = xbc1(b'our texture' * 50)
    at_tex = append(tex)
    for k, (cw, ow) in enumerate(((88, 92), (624 + 8, 624 + 12), (640 + 8, 640 + 12))):
        n, o = struct.unpack_from('<II', h, cw)
        h.extend(bytes(-len(h) % 16))
        new = len(h)
        h += h[o:o + 20 * n] + struct.pack('<5I', at_tex, 550, 0, 0, 32)
        struct.pack_into('<II', h, cw, n + 1, new)
    n, o = struct.unpack_from('<II', h, 80)   # vertex data (words 20/21): one more entry, the table moved
    h.extend(bytes(-len(h) % 16))
    new = len(h)
    h += h[o:o + 8 * n] + struct.pack('<II', append(xbc1(b'our vertex data' * 30)), 450)
    struct.pack_into('<II', h, 80, n + 1, new)
    g1 = group_chunk(3, vd=[1, 2])
    struct.pack_into('<II', h, 416 + 64 + 52, append(g1), 256)
    vh, vd = bytearray(game.vh), bytearray(game.vd)
    vd += bytes(-len(vd) % 64)
    at = len(vd)
    vd += b'T' * 2048
    struct.pack_into('<4I', vh, 64 + 16, 3, at, 2048, 1000)
    for name, b in (('hd', h), ('da', da), ('vh', vh), ('vd', vd)):
        (out / name).write_bytes(b)


LOW = """xcx-map-pieces 1
made-from wismhd {hd_n} {hd_h:016x}
made-from winvhe {vh_n} {vh_h:016x}
# terrain 0 is the top mod's too: left out
set wismhd terrain 0 4 u32 77
chunk wismhd propvd 1 0 pv.xbc1 1199
add wismhd texture mine
chunk wismhd texture +mine 0 tex.xbc1 594
chunk wismhd texture2 +mine 0 tex.xbc1 594
chunk wismhd texture3 +mine 0 tex.xbc1 594
add wismhd propvd pvx
chunk wismhd propvd +pvx 0 pv2.xbc1 640
chunk wismhd group 0 52 g0.xbc1 256
fix g0.xbc1 98 u16 texture +mine 3
fix g0.xbc1 204 u16 texture +mine 3
fix g0.xbc1 228 u32 propvd +pvx 2
add winvhe tile far
chunk winvhe tile +far 4 tile.bin 2048
set winvhe tile +far 0 u32 3
set winvhe tile +far 12 u32 1024
set winvhe cells0 3 0 u16 @tile:+far 1
"""

# Mods each left out whole for one reason (after low, so low's numbers don't depend on them), and the line's end
MADE = "xcx-map-pieces 1\nmade-from wismhd {hd_n} {hd_h:016x}\n"
EDGES = [
    ('past-end', MADE + "set wismhd terrain 9 0 u32 5\n", {}, "pieces.txt line 3: no such entry in this game's terrain"),
    ('no-file', MADE + "chunk wismhd propvd 0 0 missing.xbc1 100\n", {}, 'missing.xbc1 is missing or not a file'),
    ('no-made', "xcx-map-pieces 1\nset wismhd terrain 1 0 u32 5\n", {}, 'pieces.txt has no made-from line for wismhd'),
    ('device', MADE + "chunk wismhd propvd 0 0 aux.xbc1 100\n", {}, 'pieces.txt line 3: file aux.xbc1: not a plain path'),
    ('tilde', MADE + "chunk wismhd propvd 0 0 con~1.bin 100\n", {}, 'pieces.txt line 3: file con~1.bin: not a plain'),
    ('subdir', MADE + "chunk wismhd propvd 0 0 sub/c.xbc1 100\n", {}, 'pieces.txt line 3: file sub/c.xbc1: not a plain'),
    ('wrong-size', MADE + "chunk wismhd propvd 0 0 c.xbc1 999\n", {'c.xbc1': 'chunk'},
     "pieces.txt line 3: c.xbc1 is not an xbc1 chunk of the line's unpacked size"),
    ('too-big', MADE + "add wismhd texture x\nset wismhd texture 1 16 u8 @texture:+x 300\n", {},
     "pieces.txt line 4: entry number 305 doesn't fit in 1 bytes"),
    ('newer', "xcx-map-pieces 2\n", {}, 'pieces.txt line 1: map pieces of a newer format (version 2)'),
]
def bodies_edit(data, edit):
    """A bodies file read, changed by edit(piece) and written again as version 2 (whole records: a hand-made file, for
    the checks); a version 3 file's changed records are first made from the made-up collision's own."""
    p = mp.read_bodies('b.bin', data)
    v = mp.coli_view(coli_file(coli_data(), COLI_ITEMS, COLI_PATCHES, COLI_ENTRIES))
    mp.expand_over(p, v['data'], v['items'][p['array']][1])
    edit(p)
    return mp.bodies_bytes(p)


def run_past(data):
    """A version 3 bodies file whose first changed body's first run reaches past its record."""
    p = mp.read_bodies('b.bin', data)
    assert p['runs'] and p['runs'][0], 'the low mod changes a game body as runs'
    o, b = p['runs'][0][0]
    p['runs'][0][0] = (p['esize'] - 1, b if len(b) > 1 else b + b)
    head = mp.COLI_HEAD + 4 + len(p['recs']) + 4 * len(p['over'])
    runs = b''.join(mp.runs_bytes(r) for r in p['runs'])
    end = head + mp.u32(data, 36)
    return data[:36] + struct.pack('<I', len(runs)) + data[40:head] + runs + data[end:]


def unaligned(p):
    t, r, o, v = p['ptrs'][0]
    p['ptrs'][0] = (t, r, o + 4, v)


def unlisted(p):   # top's pointer field in its changed body 1 (its shape) moved to a float the game doesn't patch;
    # the shape field itself names a game item again, so only the patch lists can tell
    p['ptrs'] = [(t, r, o + 16 if r == 2 else o, v) for t, r, o, v in p['ptrs']]
    i, rec = p['over'][1]
    p['over'][1] = (i, struct.pack('<Q', 3) + rec[8:])


def wild(p):   # low's changed body 1 naming item 99 (the file has 6) in a field the game's patch list holds
    i, rec = p['over'][0]
    p['over'][0] = (i, rec[:8] + struct.pack('<Q', 99) + rec[16:])


# Collision: mods left out whole for one reason (each with a copy of low's bodies file, b.bin, unless it brings its own:
# bytes, or a function of low's and top's bodies files)
COLI_MADE = "xcx-map-pieces 1\nmade-from mapcoli/ma00a_grd {cn} {ch:016x}\n"
COLI_BODIES = COLI_MADE + "bodies mapcoli/ma00a_grd b.bin {bn}\n"
COLI_EDGES = [
    ('coli-old', "xcx-map-pieces 1\nmade-from mapcoli/ma00a_grd {cn} 0123456789abcdef\nbodies mapcoli/ma00a_grd b.bin {bn}\n",
     None, "made for another game version (its mapcoli/ma00a_grd differs from this game's)"),
    ('coli-size', COLI_MADE + "bodies mapcoli/ma00a_grd b.bin 7\n", None, "pieces.txt line 3: b.bin is not the line's size"),
    ('coli-magic', COLI_BODIES, b'XCXA' + bytes(36), 'b.bin: not a collision bodies file'),
    ('coli-v1', COLI_BODIES, lambda lo, top: lo[:4] + struct.pack('<I', 1) + lo[8:],
     'b.bin: made by an older tools/map_pieces.py (bodies version 1); make it again'),
    ('coli-made2', COLI_MADE + COLI_BODIES[COLI_BODIES.index('made-from'):], None,
     'pieces.txt line 3: a second made-from line for mapcoli/ma00a_grd'),
    ('coli-unaligned', COLI_BODIES, lambda lo, top: bodies_edit(lo, unaligned),
     'b.bin: an item or pointer outside its bodies'),
    ('coli-twice', COLI_BODIES, lambda lo, top: bodies_edit(lo, lambda p: p.update(over=p['over'] * 2)),
     'b.bin: it changes a game body of mapcoli/ma00a_grd twice'),
    ('coli-unlisted', COLI_BODIES, lambda lo, top: bodies_edit(top, unlisted),
     "b.bin: a pointer field of a changed mapcoli/ma00a_grd body isn't the game's"),
    ('coli-wild', COLI_BODIES, lambda lo, top: bodies_edit(lo, wild),
     "b.bin: a pointer field of a changed mapcoli/ma00a_grd body isn't the game's"),
    ('coli-empty', COLI_BODIES, lambda lo, top: bodies_edit(lo, lambda p: p.update(array=5, over=[])),
     "b.bin: its bodies don't fit this game's mapcoli/ma00a_grd"),
    ('coli-many', COLI_BODIES, lambda lo, top: bodies_edit(lo, lambda p: p.update(over=p['over'] * 3)),
     "b.bin: its bodies don't fit this game's mapcoli/ma00a_grd"),
    ('coli-run', COLI_BODIES, lambda lo, top: run_past(lo), 'b.bin: a changed body run outside its record'),
    # its reason stays the one said though its placement starts a site
    ('coli-site', "xcx-map-pieces 1\nmade-from mapcoli/ma00a_grd {cn} 0123456789abcdef\nbodies mapcoli/ma00a_grd b.bin {bn}\n"
     "made-from wismhd {hd_n} {hd_h:016x}\nplace wismhd group 1 0 1 2 3 0 1 origin\n",
     None, "made for another game version (its mapcoli/ma00a_grd differs from this game's)"),
    ('coli-none', "xcx-map-pieces 1\nmade-from mapcoli/ma09a_grd 1 0123456789abcdef\nbodies mapcoli/ma09a_grd b.bin {bn}\n",
     None, 'this game has no map/mapcoli/ma09a_grd.wihkar it can read'),
]


class MapOverlayTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp())
        cls.exe = None
        if not clang():
            return
        exe = cls.tmp / 'map_overlay_check.exe'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        rt = ROOT / 'runtime'
        stub = cls.tmp / 'stub'
        (stub / 'SDL3').mkdir(parents=True)
        (stub / 'zstd.h').write_text('#include <stddef.h>\nsize_t ZSTD_decompress(void *dst, size_t cap, const void '
                                     '*src, size_t n);\nunsigned ZSTD_isError(size_t code);\n')
        extra = []
        if os.name != 'nt':
            (stub / 'SDL3' / 'SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char '
                                                           '*text);\n')
            (stub / 'sdl_stub.c').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *text) '
                                             '{ (void)text; return 0; }\n')
            extra = [str(stub / 'sdl_stub.c')]
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall',
                        f'-I{stub}', f'-I{rt}', f'-I{rt / "platform"}', *extra, str(ROOT / 'tests/map_overlay_check.c'),
                        str(rt / 'map_place.c'), str(rt / 'map_place_coli.c'), str(rt / 'map_ground.c'),
                        str(rt / 'mod_zip.c'),
                        str(rt / f'platform/{plat}.c'), str(rt / 'platform/common.c'), *libs,
                        '-o', str(exe)], check=True)
        cls.exe = exe
        cls.game = Game(cls.tmp / 'game')

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def run_check(self, mods, out, touch=None, put=None, extra=None, log=False, game=None):
        out.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, GAME=str((game or self.game).dir), MODS=str(mods), **(extra or {}))
        if touch:
            env['TOUCH'] = str(touch)
        if put:
            env['PUT'] = str(put)
        r = subprocess.run([str(self.exe), str(out)], env=env, capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertNotIn('FAIL', r.stdout, r.stdout + r.stderr)
        return r.stdout + r.stderr if log else r.stdout

    def setUp(self):
        if not self.exe and self._testMethodName != 'test_chunk_numbers':
            self.skipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')

    def test_chunk_numbers(self):
        # where make looks for numbers of other tables inside a chunk (needs no clang)
        d, nums = mp.chunk_numbers('group', group_chunk(5, vd=[7, 8], links=[3, 4]))
        self.assertEqual(sorted(nums), sorted([(204, 'texture', 2), (212, 'texture', 2), (94, 'propvd', 2),
                                               (98, 'texture', 2), (224, 'propvd', 4), (228, 'propvd', 4),
                                               (256, 'placement', 4), (288, 'placement', 4)]))
        d, nums = mp.chunk_numbers('terrain', terrain_chunk([(1, 2), (3, 4)]))
        self.assertEqual(nums, [(96, 'terrainvd', 4), (132, 'terrainvd', 4), (100, 'terrainvd', 4),
                                (136, 'terrainvd', 4)])
        self.assertEqual([struct.unpack_from('<I', d, at)[0] for at, _, _ in nums], [1, 3, 2, 4])
        # lists that don't fit the chunk give nothing; other tables' chunks are not read
        bad = bytearray(zlib.decompress(group_chunk(5, vd=[7])[48:]))
        struct.pack_into('<I', bad, 44, 10 ** 6)
        self.assertNotIn('propvd', [t for _, t, w in mp.chunk_numbers('group', xbc1(bytes(bad)))[1] if w == 4])
        self.assertEqual(mp.chunk_numbers('light', group_chunk(5))[1], [])

    def test_no_pieces_leaves_the_map_alone(self):
        mods = self.tmp / 'none'
        (mods / 'plain' / 'romfs' / 'bdat').mkdir(parents=True)
        (mods / 'romfs-enabled.txt').write_text('plain\n')
        out = self.run_check(mods, self.tmp / 'none-out')
        self.assertIn('other 0 built 0', out)
        self.assertIn('claims 0', out)
        self.assertIn('state -1', out)
        for f in ('wismhd', 'winvhe', 'wismda', 'winvda'):
            self.assertIn('closed ' + f, out)
        self.assertIn('rom-opens 0', out)   # the archive was not even opened

    def test_two_mods_combine(self):
        g = self.game
        mods = self.tmp / 'mods'
        edited = self.tmp / 'edited'
        edited.mkdir()
        edited_top(g, edited)
        # collision: the top mod adds two bodies, the low one a third whose shape also points at the root (a patch
        # type the game's file doesn't have)
        (edited / 'top' / 'mapcoli').mkdir(parents=True)
        (edited / 'top' / 'mapcoli' / 'ma00a_grd.wihkar').write_bytes(coli_add([b'top shape A'.ljust(32, b'.'),
                                                                                b'top shape B'.ljust(48, b'.')],
                                                                               move=[(0, 500.0)], reshape=[(1, 1)]))
        (edited / 'low' / 'mapcoli').mkdir(parents=True)
        (edited / 'low' / 'mapcoli' / 'MA00A_GRD.wihkar').write_bytes(coli_add([b'low shape'.ljust(32, b'.')],
                                                                               extra=(9, 16, 1), move=[(1, -9.0)]))
        tool = [sys.executable, str(ROOT / 'tools/map_pieces.py')]
        top = mods / 'top' / 'romfs' / 'map' / 'ma9990.pieces'
        top.mkdir(parents=True)
        # an earlier make's pieces.txt and piece, and a file make didn't write: make deletes only the earlier piece
        (top / 'pieces.txt').write_text('xcx-map-pieces 1\nchunk wismhd terrain 1 52 stale.xbc1 10\n')
        (top / 'stale.xbc1').write_bytes(b'old')
        (top / 'keep.bin').write_bytes(b'not a piece of this tool')
        edits = ['--game', str(g.dir), '--map', str(edited / 'hd'), str(edited / 'da'), '--nav', str(edited / 'vh'),
                 str(edited / 'vd'), '--coli', str(edited / 'top' / 'mapcoli' / 'ma00a_grd.wihkar')]
        r = subprocess.run(tool + ['make', str(top)] + edits, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse((top / 'stale.xbc1').exists())
        self.assertTrue((top / 'keep.bin').exists())
        (top / 'keep.bin').unlink()
        text = (top / 'pieces.txt').read_text()
        self.assertIn('add wismhd texture n0', text)
        self.assertIn('fix group-1-52.xbc1 204 u16 texture +n0 3', text)   # the texture list
        self.assertIn('fix group-1-52.xbc1 98 u16 texture +n0 3', text)    # stream list B (base 64 + 34)
        self.assertNotIn('65535', text)
        self.assertIn('fix group-1-52.xbc1 228 u32 propvd +n0 2', text)   # the model -> vertex data list
        self.assertIn('bodies mapcoli/ma00a_grd bodies-ma00a_grd.bin', text)
        r = subprocess.run(tool + ['verify', str(top)] + edits, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('ok:', r.stdout)
        self.assertIn('mapcoli/ma00a_grd: built', r.stdout)
        # a collision change that isn't only added bodies can't be pieces, and make says so
        changed = bytearray(g.coli)
        changed[changed.index(b'game shape')] ^= 1
        (edited / 'ma00a_grd.wihkar').write_bytes(bytes(changed))
        r = subprocess.run(tool + ['make', str(self.tmp / 'nope'), '--game', str(g.dir), '--coli',
                                   str(edited / 'ma00a_grd.wihkar')], capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn('ship this collision file whole', r.stderr)
        # the low mod's bodies, made by the tool on their own; its other pieces are written by hand below
        lowcoli = self.tmp / 'lowcoli'
        r = subprocess.run(tool + ['make', str(lowcoli), '--game', str(g.dir), '--coli',
                                   str(edited / 'low' / 'mapcoli' / 'MA00A_GRD.wihkar')], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        coli_lines = [ln for ln in (lowcoli / 'pieces.txt').read_text().splitlines() if 'mapcoli/' in ln]
        bodies = (lowcoli / 'bodies-ma00a_grd.bin').read_bytes()
        # in folders named with other case: found as romfs_mods.c finds mod files (it matters on Linux)
        low = mods / 'low' / 'romfs' / 'Map' / 'MA9990.pieces'
        low.mkdir(parents=True)
        (low / 'pieces.txt').write_text(LOW.format(hd_n=len(g.hd), hd_h=mp.xxh64(g.hd), vh_n=len(g.vh),
                                                   vh_h=mp.xxh64(g.vh)) + '\n'.join(coli_lines) + '\n')
        (low / 'bodies-ma00a_grd.bin').write_bytes(bodies)
        (low / 'pv.xbc1').write_bytes(xbc1(b'vertex data' * 109))
        (low / 'tex.xbc1').write_bytes(xbc1(b'low texture' * 54))
        (low / 'g0.xbc1').write_bytes(group_chunk(3, vd=[0, 2]))
        (low / 'pv2.xbc1').write_bytes(xbc1(b'more vertex data' * 40))
        (low / 'tile.bin').write_bytes(b'F' * 2048)
        bad = mods / 'bad' / 'romfs' / 'map' / 'ma9990.pieces'
        bad.mkdir(parents=True)
        (bad / 'pieces.txt').write_text('xcx-map-pieces 1\nchunk wismhd terrain 1 52 ../../escape.xbc1 10\n')
        old = mods / 'old' / 'romfs' / 'map' / 'ma9990.pieces'
        old.mkdir(parents=True)
        (old / 'pieces.txt').write_text('xcx-map-pieces 1\nmade-from wismhd %d 0123456789abcdef\n'
                                        'set wismhd terrain 1 0 u32 5\n' % len(g.hd))
        edges = []
        for name, text, files, _ in EDGES:
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True)
            (d / 'pieces.txt').write_text(text.format(hd_n=len(g.hd), hd_h=mp.xxh64(g.hd)))
            for fn in files:
                (d / fn).write_bytes(xbc1(b'x' * 300))
            edges.append(d)
        cn, ch = len(g.coli), mp.xxh64(g.coli)
        top_bodies = (top / 'bodies-ma00a_grd.bin').read_bytes()
        for name, text, own, _ in COLI_EDGES:
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True)
            data = own(bodies, top_bodies) if callable(own) else own if own is not None else bodies
            (d / 'pieces.txt').write_text(text.format(cn=cn, ch=ch, bn=len(data), hd_n=len(g.hd), hd_h=mp.xxh64(g.hd)))
            (d / 'b.bin').write_bytes(data)
            edges.append(d)
        (top.parent / 'mapcoli').mkdir()   # top ships its whole file beside its pieces, for builds without them
        (top.parent / 'mapcoli' / 'ma00a_grd.wihkar').write_bytes(g.coli)
        (top.parent / 'mapcoli' / 'ma00a_grd.wihkar.xpatch').write_bytes(b'XPCH')   # likewise its patch
        whole = mods / 'whole' / 'romfs' / 'map'
        (whole / 'mapcoli').mkdir(parents=True)
        (whole / 'ma9990.wismhd').write_bytes(g.hd)
        (whole / 'mapcoli' / 'ma00a_grd.wihkar').write_bytes(g.coli)
        (whole / 'mapcoli' / 'ma02a_grd.wihkar').write_bytes(g.coli)   # no pieces for it: loads as before
        # file patches (runtime/file_patch.c) of a served file are left out too; one of a file not served stays the
        # patch code's
        (whole / 'mapcoli' / 'ma00a_grd.wihkar.xpatch').write_bytes(b'XPCH')
        (whole / 'mapcoli' / 'ma02a_grd.wihkar.xpatch').write_bytes(b'XPCH')
        names = [e[0] for e in EDGES] + [e[0] for e in COLI_EDGES]
        order = ['top', 'bad', 'low', 'old'] + names + ['whole']
        (mods / 'romfs-enabled.txt').write_text(''.join(m + '\n' for m in order))
        out = self.run_check(mods, self.tmp / 'out', touch=low / 'pieces.txt')
        self.assertIn('state 1', out)
        self.assertIn('other 0', out)
        self.assertIn('claims-coli 1 0', out)   # ma00a_grd served, ma02a_grd (no bodies for it) not claimed
        # the reference gets every enabled mod with pieces, in the same order, and must leave out the same ones
        heads, layout, report, gsize, built, _ = mp.combine(str(g.dir), [str(top), str(bad), str(low), str(old)] +
                                                         [str(e) for e in edges])
        out_ref = sorted(r.split(':')[0] for r in report if 'map pieces left out' in r)
        self.assertEqual(out_ref, sorted(['bad', 'old'] + names), report)
        lost = "low: terrain 0 is top's (a higher mod); low's change to it is left out"
        lost_body = "low: mapcoli/ma00a_grd body 1 is top's (a higher mod); low's change to it is left out"
        self.assertEqual([r for r in report if 'higher mod' in r], [lost, lost_body], report)
        self.assertIn('line! ' + lost_body, out)
        for name, _, _, why in EDGES + COLI_EDGES:   # each twin says the same about each
            self.assertTrue(any(r.startswith('%s: map pieces left out: %s' % (name, why)) for r in report),
                            (name, report))
            self.assertIn('line! %s: map pieces left out: %s' % (name, why), out)
        served = self.tmp / 'out'
        # collision: the game's two bodies, then top's two, then low's; every byte as the tool builds it
        self.assertEqual((served / 'ma00a_grd.wihkar').read_bytes(), built['ma00a_grd'][0])
        self.assertEqual(built['ma00a_grd'][1:], (3, 2, 2))
        v = mp.coli_view(built['ma00a_grd'][0])
        self.assertEqual(v['items'][2][2], 5)
        bodies_at = v['items'][2][1]
        firsts = [struct.unpack_from('<Q', v['data'], bodies_at + 32 * i)[0] for i in range(5)]
        self.assertEqual(firsts, [3, 7, 6, 7, 8])   # body 1 points at top's second shape; top's two, low's one
        xs = [struct.unpack_from('<f', v['data'], bodies_at + 32 * i + 16)[0] for i in range(5)]
        self.assertEqual(xs[:2], [500.0, 2.0])      # top moved body 0; low's move of body 1 is left out
        shape = v['items'][8]
        self.assertEqual(v['data'][shape[1]:shape[1] + 9], b'low shape')
        self.assertEqual(struct.unpack_from('<Q', v['data'], shape[1] + 16)[0], 1)   # low's own pointer field
        self.assertEqual(v['patches'][-1], [9, [shape[1] + 16]])
        self.assertIn('line low: 8 map entries (3 added), 1 lost to higher mods; 1 collision body', out)
        self.assertIn('2 collision bodies, 2 game collision bodies changed', out)
        self.assertIn('line! whole: its whole map/mapcoli/ma00a_grd.wihkar is left out', out)
        self.assertIn('line top: its whole map/mapcoli/ma00a_grd.wihkar is for builds without map pieces; its pieces '
                      'are used', out)
        self.assertIn('line! whole: its patch map/mapcoli/ma00a_grd.wihkar.xpatch is left out (map pieces are on)', out)
        self.assertIn('line top: its patch map/mapcoli/ma00a_grd.wihkar.xpatch is for builds without map pieces; its '
                      'pieces are used', out)
        self.assertNotIn('ma02a_grd', out)
        for f in ('wismhd', 'winvhe'):
            self.assertEqual((served / ('ma9990.' + f)).read_bytes(), heads[f], f)
            data = bytearray(mp.readb(mp.game_file(str(g.dir), mp.DATA[f])))
            for p, n, m, fn, blob, _ in layout[f]:
                data.extend(bytes(p - len(data)))
                data[p:p + n] = blob
            self.assertEqual((served / ('ma9990.' + mp.DATA[f])).read_bytes(), bytes(data), mp.DATA[f])
        # the second mod's texture is numbered after the first's (too-big's was given back), and its chunk says so
        h = heads['wismhd']
        self.assertEqual(struct.unpack_from('<I', h, 88)[0], 5)
        g0 = [blob for p, n, m, fn, blob, patched in layout['wismhd'] if fn == 'g0.xbc1' and patched][0]
        d = zlib.decompress(g0[48:])
        self.assertEqual(struct.unpack_from('<H', d, 204)[0], 4)
        self.assertEqual(struct.unpack_from('<H', d, 98)[0], 4)
        self.assertEqual(struct.unpack_from('<2I', d, 224), (0, 3))   # vertex data: after the game's 2 and top's 1
        # the nav cell points at the added tile (1-based: tile 3 is 4)
        vh = heads['winvhe']
        self.assertEqual(struct.unpack_from('<H', vh, 304 + 6)[0], 4)
        self.assertIn('line! ' + lost, out)
        self.assertIn('line! bad: map pieces left out: pieces.txt line 2', out)
        self.assertIn('line! old: map pieces left out: pieces.txt line 2: made for another game version', out)
        self.assertIn('line! whole: its whole map/ma9990.wismhd is left out', out)
        self.assertIn('line low: 8 map entries (3 added), 1 lost to higher mods', out)
        self.assertIn('open 0 after the closes', out)
        self.assertIn('changed 0', out)
        self.assertIn('changed-after 1', out)


    def test_placed_models(self):
        # game models by reference: a top mod serves group 1 with a chunk the place code reads (the place test's), five
        # mods place its props at one spot (a site, one added group entry, its log line naming four mods and how many
        # more) and one of them at a second spot 9 km away (a second site), with a line naming a prop the group has no
        # instance of (left out alone); a mod places from group 0, whose chunk the place code doesn't read (its site
        # draws nothing: an empty group made from group 1); a last mod's placements would pass the site cap and leave
        # it out. The overlay must serve what map_pieces.py combine builds.
        sys.path.insert(0, str(ROOT / 'tests'))
        import map_place_test as mpt
        g = self.game
        mods = self.tmp / 'placed'
        head = 'xcx-map-pieces 1\nmade-from wismhd %d %016x\n' % (len(g.hd), mp.xxh64(g.hd))
        chunk = mpt.group_chunk()
        folders = []

        def mod(name, lines, files=()):
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True)
            (d / 'pieces.txt').write_text(head + ''.join(x + '\n' for x in lines))
            for fn, data in files:
                (d / fn).write_bytes(data)
            folders.append(d)
        mod('src', ['chunk wismhd group 1 52 place.xbc1 %d' % len(chunk)], [('place.xbc1', xbc1(chunk))])
        for i in range(1, 6):
            mod('p%d' % i, ['place wismhd group 1 0 %d 20 -400 30 1 base' % (1000 + 10 * i),
                            'place wismhd group 1 1 %d 0 -380 90 2 origin' % (1000 + 10 * i)] +
                (['place wismhd group 1 0 9000 5 9000 0 1 base', 'place wismhd group 1 2 1000 0 -400 0 1 origin']
                 if i == 1 else []))
        mod('bad', ['place wismhd group 0 0 -5000 0 -5000 0 1 origin'])
        mod('many', ['place wismhd group 1 0 %d 0 20000 0 1 origin' % (20000 + 4000 * k) for k in range(15)])
        (mods / 'romfs-enabled.txt').write_text(''.join(f.parent.parent.parent.name + '\n' for f in folders))
        out = self.run_check(mods, self.tmp / 'placed-out')
        heads, layout, report, gsize, built, _ = mp.combine(str(g.dir), [str(f) for f in folders])
        self.assertIn('p1, p2, p3, p4 and 1 more: 10 models placed from group 1 at (1010, -400) as group 2', report)
        self.assertIn('p1: 1 model placed from group 1 at (9000, 9000) as group 3', report)
        self.assertIn('p1: pieces.txt line 6 left out: prop 2 has no instance in this group to place (group 1)', report)
        bad = [r for r in report if r.startswith('bad: 1 placement from group 0 left out: ')]
        self.assertEqual(len(bad), 1, report)
        self.assertTrue(bad[0].endswith('; group 4 draws nothing'), bad)
        self.assertIn('the empty group built from group 1 (%d bytes)' % len(mp.place_group(chunk, [])[0]), report)
        self.assertIn('many: map pieces left out: its placements and grounds would make more than 16 sites '
                      'with the mods above it', report)
        for r in report:
            if 'placed from group' in r or 'left out' in r or 'draws nothing' in r:
                self.assertIn('line', out)
                self.assertTrue(any(ln.endswith(r) for ln in out.splitlines()), (r, out))
        served = self.tmp / 'placed-out'
        f = 'wismhd'
        self.assertEqual((served / 'ma9990.wismhd').read_bytes(), heads[f])
        data = bytearray(mp.readb(mp.game_file(str(g.dir), mp.DATA[f])))
        for p, n, m, fn, blob, _ in layout[f]:
            data.extend(bytes(p - len(data)))
            data[p:p + n] = blob
        self.assertEqual((served / 'ma9990.wismda').read_bytes(), bytes(data))
        c, off = mp.table_at(heads[f], 'group')
        self.assertEqual(c, 5)   # the game's two, then the three sites
        site = [blob for p, n, m, fn, blob, _ in layout[f] if fn == 'group-2'][0]
        d = zlib.decompress(site[48:])
        self.assertEqual(struct.unpack_from('<I', d, mpt.B + 20)[0], 10)   # the ten placements of the five mods
        empty = [p for p, n, m, fn, blob, _ in layout[f] if fn == 'empty']
        self.assertEqual(len(empty), 1)
        e = heads[f][off + 64 * 4:off + 64 * 5]
        self.assertEqual((e[:36], struct.unpack_from('<I', e, 52)[0]), (bytes(36), empty[0]))

    def test_drawn_ground(self):
        # a mod's own ground: a top mod serves group 1 and propvd 1 with chunks the ground code reads, adds a vertex data
        # entry of its own and, through make --place, places a prop and draws two grounds (two sites, whose vertex data
        # entries come after every mod's own). A second mod draws the same ground file twice: in a material the group
        # has, and in one it hasn't (that site draws nothing, its entries copies of the first). Mods with a broken
        # ground file, a missing one, a line short of a number or a group the game lacks are left out whole. The overlay
        # must serve what map_pieces.py combine builds, and verify must count the sites' entries.
        sys.path.insert(0, str(ROOT / 'tests'))
        import map_ground_test as mgt
        import map_place_test as mpt
        g = self.game
        mods = self.tmp / 'ground'
        head = 'xcx-map-pieces 1\nmade-from wismhd %d %016x\n' % (len(g.hd), mp.xxh64(g.hd))
        chunk = bytearray(mgt.group())
        struct.pack_into('<I', chunk, mpt.VL, 1)         # model 0 draws vertex data 1
        chunk, svd = bytes(chunk), mgt.vertex_data()
        folders = []

        def mod(name, text, files=()):
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True, exist_ok=True)
            (d / 'pieces.txt').write_text(text)
            for fn, data in files:
                (d / fn).write_bytes(data)
            folders.append(d)
        small, big = mgt.ground(nt=3), mp.write_ground(
            [mgt.tile((900.0 * k, 0.0, 0.0), 104, seed=k) for k in range(8)], 20000.0)
        self.assertEqual(len(mp.ground_chunks(mp.read_ground('big', big)[1])), 2)
        work = self.tmp / 'ground-work'
        work.mkdir()
        (work / 'small.xgm').write_bytes(small)
        (work / 'big.xgm').write_bytes(big)
        (work / 'lines.txt').write_text('# ours\nplace wismhd group 1 0 10 0 10 0 1 origin\n'
                                        'ground  wismhd group 1 0 small.xgm 5000 -80 5000   # near\n'
                                        'ground wismhd group 1 0 big.xgm 40000.5 -80 -3000.25\n')
        # make: the lines and the ground files they name, beside an earlier make's ground file it no longer writes
        made = self.tmp / 'ground-made'
        made.mkdir()
        (made / 'pieces.txt').write_text('xcx-map-pieces 1\nground wismhd group 1 0 stale.xgm 0 0 0\n')
        (made / 'stale.xgm').write_bytes(small)
        hd, da = work / 'hd', work / 'da'
        hd.write_bytes(g.hd)
        da.write_bytes(g.da)
        tool = [sys.executable, str(ROOT / 'tools/map_pieces.py')]
        opts = ['--game', str(g.dir), '--map', str(hd), str(da)]
        r = subprocess.run(tool + ['make', str(made), '--place', str(work / 'lines.txt')] + opts, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(sorted(p.name for p in made.iterdir()), ['big.xgm', 'pieces.txt', 'small.xgm'])
        self.assertEqual((made / 'big.xgm').read_bytes(), big)
        r = subprocess.run(tool + ['verify', str(made)] + opts, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('ok:', r.stdout)
        (work / 'bad.txt').write_text('ground wismhd group 1 0 hd.xgm 0 0 0\n')
        for data, why in ((None, 'no ground file hd.xgm beside it'), (b'XGRD', 'hd.xgm: not a ground file')):
            if data:
                (work / 'hd.xgm').write_bytes(data)
            r = subprocess.run(tool + ['make', str(self.tmp / 'nope2'), '--place', str(work / 'bad.txt')] + opts,
                               capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn(why, r.stderr)
        # the author's ground files are never in the folder a make cleans up
        (made / 'lines.txt').write_text('ground wismhd group 1 0 small.xgm 0 0 0\n')
        (work / 'case.txt').write_text('ground wismhd group 1 0 small.xgm 0 0 0\nground wismhd group 1 0 Small.xgm 0 0 0\n')
        (work / 'many.txt').write_text('ground wismhd group 1 0 small.xgm 0 0 0\n' * 17)
        for place, why in ((made / 'lines.txt', 'keep the ground files in another folder'),
                           (work / 'many.txt', 'more than 16 ground lines'),
                           (work / 'case.txt', 'but for the case of a letter')):
            r = subprocess.run(tool + ['make', str(made), '--place', str(place)] + opts, capture_output=True, text=True)
            self.assertNotEqual(r.returncode, 0)
            self.assertIn(why, r.stderr)
        self.assertEqual((made / 'small.xgm').read_bytes(), small)
        text = (made / 'pieces.txt').read_text()
        mod('top', text + 'chunk wismhd group 1 52 group.xbc1 %d\nchunk wismhd propvd 1 0 vd.xbc1 %d\n'
            'add wismhd propvd own\nchunk wismhd propvd +own 0 vd.xbc1 %d\n' % (len(chunk), len(svd), len(svd)),
            [('group.xbc1', xbc1(chunk)), ('vd.xbc1', xbc1(svd)), ('small.xgm', small), ('big.xgm', big)])
        mod('two', head + 'ground wismhd group 1 7 g.xgm 1 2 3\nground wismhd group 1 0 g.xgm 1 2 3\n', [('g.xgm', small)])
        broken = [('cut', 'ground wismhd group 1 0 g.xgm 1 2 3', small[:-2], "g.xgm: its counts don't add up to its length"),
                  ('gone', 'ground wismhd group 1 0 g.xgm 1 2 3', None, 'g.xgm is missing or not a file'),
                  ('short', 'ground wismhd group 1 0 g.xgm 1 2', small,
                   'pieces.txt line 3: ground wismhd group <entry> <material> <file> <x> <y> <z>'),
                  ('path', 'ground wismhd group 1 0 ../g.xgm 1 2 3', small, 'pieces.txt line 3: file ../g.xgm: not a plain'),
                  ('nogroup', 'ground wismhd group 9 0 g.xgm 1 2 3', small,
                   "pieces.txt line 3: no such entry in this game's group"),
                  ('crowd', '\n'.join(['ground wismhd group 1 0 g.xgm 1 2 3'] * 12), small,
                   'its placements and grounds would make more than 16 sites with the mods above it'),
                  ('lines', '\n'.join(['ground wismhd group 1 0 g.xgm 1 2 3'] * 17), None,
                   'pieces.txt line 19: more than 16 ground lines')]
        for name, line, data, _ in broken:
            mod(name, head + line + '\n', [('g.xgm', data)] if data else [])
        (mods / 'romfs-enabled.txt').write_text(''.join(f.parent.parent.parent.name + '\n' for f in folders))
        served = self.tmp / 'ground-out'
        out = self.run_check(mods, served)
        sites = []
        heads, layout, report, gsize, built, _ = mp.combine(str(g.dir), [str(f) for f in folders], sites)
        for name, _, _, why in broken:
            self.assertTrue(any(x.startswith('%s: map pieces left out: %s' % (name, why)) for x in report), (name, report))
        self.assertIn('top: ground big.xgm (8 tiles) drawn at (40000, -3000) with material 0 of group 1 as group 4', report)
        self.assertIn('two: pieces.txt line 3 left out: the group has no material 7; group 5 draws nothing', report)
        self.assertIn('two: ground g.xgm (3 tiles) drawn at (1, 3) with material 0 of group 1 as group 6', report)
        for x in report:
            if 'drawn at' in x or 'left out' in x or 'placed from' in x:
                self.assertTrue(any(ln.endswith(x) for ln in out.splitlines()), (x, out))
        f = 'wismhd'
        self.assertEqual((served / 'ma9990.wismhd').read_bytes(), heads[f])
        data = bytearray(mp.readb(mp.game_file(str(g.dir), mp.DATA[f])))
        for p, n, m, fn, blob, _ in layout[f]:
            data.extend(bytes(p - len(data)))
            data[p:p + n] = blob
        self.assertEqual((served / 'ma9990.wismda').read_bytes(), bytes(data))
        self.assertEqual([(t['dst'], t['ground'] and (t['ground']['vdi'], t['ground']['nvd'])) for t in sites],
                         [(2, None), (3, (3, 1)), (4, (4, 2)), (5, (6, 1)), (6, (7, 1))])
        c, off = mp.table_at(heads[f], 'propvd')
        self.assertEqual(c, 8)                           # the game's two, top's own, then the sites' five
        pair = lambda e: struct.unpack_from('<II', heads[f], off + 8 * e)
        self.assertEqual(pair(6), pair(0))
        out_g, vds, *_ = mp.ground_group(chunk, svd, big, 0, (40000.5, -80.0, -3000.25), 4)
        for k, v in enumerate(vds):
            at, n = pair(4 + k)
            self.assertEqual((n, zlib.decompress(bytes(data[at + 48:at + 48 + mp.u32(data, at + 12)]))), (len(v), v))
        c, off = mp.table_at(heads[f], 'group')
        self.assertEqual(c, 7)
        reach = lambda e: struct.unpack_from('<f', heads[f], off + 64 * e + 48)[0]   # noqa: E731
        self.assertEqual([reach(e) for e in (2, 3, 4)], [reach(1), 8000.0, 20000.0])    # the files' draw distances
        self.assertLess(reach(1), 8000.0)
        at, n = struct.unpack_from('<II', heads[f], off + 64 * 4 + 52)
        self.assertEqual((n, zlib.decompress(bytes(data[at + 48:at + 48 + mp.u32(data, at + 12)]))), (len(out_g), out_g))
        # the ground file changed after the start applies at the next one
        out = self.run_check(mods, self.tmp / 'ground-out2', touch=folders[1] / 'g.xgm')
        self.assertIn('changed 0', out)
        self.assertIn('changed-after 1', out)

    def test_placed_collision(self):
        # game models by reference with their collision: a game whose sea-wide collision file and a region one are the
        # made-up files of tests/map_place_coli_test.py (bodies at the place test chunk's two instance spots). A top
        # mod serves group 1 with that chunk; 'outpost' places prop 0 twice (one at twice the size) and prop 1 with
        # coli lines, prop 0 once without, and prop 2 (no instance: left out, so no collision either); 'bodies' adds a
        # body of its own to the sea-wide file with a bodies line (in before the placed ones); 'old' names a region file
        # made for another game version (its models placed without collision); 'noline' names one without a made-from
        # line (left out whole); 'both' adds bodies to the region file it copies from (the build's own copy is used). The
        # served collision file must be what map_pieces.py combine builds.
        sys.path.insert(0, str(ROOT / 'tests'))
        import map_place_coli_test as mpc
        import map_place_test as mpt
        src, dst = mpc.source_file(), mpc.target_file()
        g = Game(self.tmp / 'game-placed-coli', coli=dst, more_coli=[('ma01a_grd', src)])
        mods = self.tmp / 'placed-coli'
        head = 'xcx-map-pieces 1\nmade-from wismhd %d %016x\n' % (len(g.hd), mp.xxh64(g.hd))
        made = 'made-from mapcoli/ma01a_grd %d %016x\n' % (len(src), mp.xxh64(src))
        chunk = mpt.group_chunk()
        folders = []

        def mod(name, lines, files=()):
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True)
            (d / 'pieces.txt').write_text(head + ''.join(x + '\n' for x in lines))
            for fn, data in files:
                (d / fn).write_bytes(data)
            folders.append(d)
        mod('src', ['chunk wismhd group 1 52 place.xbc1 %d' % len(chunk)], [('place.xbc1', xbc1(chunk))])
        body = mp.bodies_bytes({'array': 1, 'esize': 176, 'count': 1, 'recs': bytes(176), 'over': [], 'items': [],
                                'ptrs': [], 'tail': b''})
        mod('bodies', ['made-from mapcoli/ma00a_grd %d %016x' % (len(dst), mp.xxh64(dst)),
                       'bodies mapcoli/ma00a_grd b.bin %d' % len(body)], [('b.bin', body)])
        mod('outpost', [made.strip(),
                        'place wismhd group 1 0 1000 20 -400 30 1 base coli ma01a_grd',
                        'place wismhd group 1 0 1100 0 -400 90 2 origin coli ma01a_grd',
                        'place wismhd group 1 1 1200 0 -400 0 1 origin coli ma01a_grd',
                        'place wismhd group 1 0 1300 0 -400 0 1 origin',
                        'place wismhd group 1 2 1400 0 -400 0 1 origin coli ma01a_grd'])
        mod('old', ['made-from mapcoli/ma01a_grd %d 0123456789abcdef' % len(src),
                    'place wismhd group 1 1 1500 0 -400 0 1 origin coli ma01a_grd'])
        mod('noline', ['place wismhd group 1 1 1600 0 -400 0 1 origin coli ma01a_grd'])
        mod('both', [made.strip(), 'bodies mapcoli/ma01a_grd b.bin %d' % len(body),   # the build's own copy of the file
                     'place wismhd group 1 1 1700 0 -400 0 1 origin coli ma01a_grd'], [('b.bin', body)])
        (mods / 'romfs-enabled.txt').write_text(''.join(f.parent.parent.parent.name + '\n' for f in folders))
        out = self.run_check(mods, self.tmp / 'placed-coli-out', game=g)
        heads, layout, report, gsize, built, _ = mp.combine(str(g.dir), [str(f) for f in folders])
        self.assertIn('noline: map pieces left out: pieces.txt has no made-from line for mapcoli/ma01a_grd', report)
        self.assertIn("old: its placed models' collision from mapcoli/ma01a_grd is left out: made for another game "
                      "version (its mapcoli/ma01a_grd differs from this game's)", report)
        self.assertIn('outpost: pieces.txt line 8 left out: prop 2 has no instance in this group to place (group 1)',
                      report)
        mine = [r for r in report if r.startswith('outpost: collision for')]
        self.assertEqual(len(mine), 1, report)
        self.assertTrue(mine[0].startswith('outpost: collision for 3 placed models: 6 bodies (6 compounds, 4 meshes '
                                           'copied, '), mine[0])
        for r in report:
            if 'collision' in r or 'left out' in r or 'placed from group' in r:
                self.assertTrue(any(ln.endswith(r) for ln in out.splitlines()), (r, out))
        self.assertIn('claims-coli 1 0', out)
        self.assertEqual((self.tmp / 'placed-coli-out' / 'ma00a_grd.wihkar').read_bytes(), built['ma00a_grd'][0])
        self.assertIn('both: collision for 1 placed model: 2 bodies (2 compounds, 2 meshes copied, ', ' '.join(report))
        self.assertEqual(built['ma00a_grd'][1:], (1 + 6 + 2, 0, 3))
        self.assertEqual(built['ma01a_grd'][1:], (1, 0, 1))
        v = mp.coli_view(built['ma00a_grd'][0])
        self.assertEqual(v['items'][1][2], 2 + 1 + 6 + 2)   # the game's two bodies, the bodies line's, the placed 6 + 2
        self.assertIn('line outpost: 0 map entries (0 added), 0 lost to higher mods; 6 collision bodies', out)
        # make --place writes the made-from line for each collision file the place lines name, once
        places = self.tmp / 'placed-coli-places.txt'
        places.write_text('place wismhd group 1 0 1000 20 -400 30 1 base coli ma01a_grd\n'
                          'place wismhd group 1 1 1200 0 -400 0 1 origin coli ma01a_grd  # a sign\n'
                          'place wismhd group 1 0 1300 0 -400 0 1 origin\n')
        made_dir = self.tmp / 'placed-coli-made'
        r = subprocess.run([sys.executable, str(ROOT / 'tools' / 'map_pieces.py'), 'make', str(made_dir), '--game',
                            str(g.dir), '--place', str(places)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        txt = (made_dir / 'pieces.txt').read_text()
        self.assertEqual(txt.count('made-from mapcoli/'), 1, txt)
        self.assertIn(made, txt)

    def test_collision_only_and_a_mod_left_out_later(self):
        # first: collision bodies for the scene root's array, and a map line this game can't take (plan leaves it
        # out); second: collision only, bodies for the body array. Only used mods decide the body array, so second
        # is used once first is out, and the map stays the game's (no used mod changes it).
        g = self.game
        mods = self.tmp / 'later'
        cn, ch = len(g.coli), mp.xxh64(g.coli)

        def piece(array, esize):
            return mp.bodies_bytes({'array': array, 'esize': esize, 'count': 1, 'recs': b'R' * esize, 'over': [],
                                    'items': [], 'ptrs': [], 'tail': b''})
        made = 'xcx-map-pieces 1\nmade-from mapcoli/ma00a_grd %d %016x\n' % (cn, ch)
        dirs = []
        for name, extra, data in (
                ('first', 'made-from wismhd %d %016x\nset wismhd terrain 9 0 u32 5\n' % (len(g.hd), mp.xxh64(g.hd)),
                 piece(1, 16)),
                ('second', '', piece(2, 32))):
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True)
            (d / 'b.bin').write_bytes(data)
            (d / 'pieces.txt').write_text(made + extra + 'bodies mapcoli/ma00a_grd b.bin %d\n' % len(data))
            dirs.append(str(d))
        (mods / 'romfs-enabled.txt').write_text('first\nsecond\n')
        out = self.run_check(mods, self.tmp / 'later-out')
        heads, layout, report, gsize, built, map_on = mp.combine(str(g.dir), dirs)
        why = "first: map pieces left out: pieces.txt line 4: no such entry in this game's terrain"
        self.assertEqual([r for r in report if 'left out' in r], [why], report)
        self.assertIn('line! ' + why, out)
        self.assertNotIn('another body array', out)
        self.assertFalse(map_on)
        self.assertIn('claims 0', out)          # the map is the game's
        self.assertIn('claims-coli 1 0', out)   # the collision file is served, built as the tool builds it
        self.assertEqual((self.tmp / 'later-out' / 'ma00a_grd.wihkar').read_bytes(), built['ma00a_grd'][0])
        self.assertEqual(built['ma00a_grd'][1:], (1, 0, 1))
        self.assertIn('line second: 0 map entries (0 added), 0 lost to higher mods; 1 collision body', out)

    def test_one_pair_and_a_missing_piece(self):
        # a mod that changes only the map: the navmesh pair is not served (a whole copy of it would load); a mod left
        # out for a missing piece: putting the piece in while the game runs asks for a restart
        g = self.game
        mods = self.tmp / 'pair'
        made = 'xcx-map-pieces 1\nmade-from wismhd %d %016x\n' % (len(g.hd), mp.xxh64(g.hd))
        d = mods / 'maponly' / 'romfs' / 'map' / 'ma9990.pieces'
        d.mkdir(parents=True)
        (d / 'pieces.txt').write_text(made + 'set wismhd terrain 1 0 u32 5\n')
        m = mods / 'gone' / 'romfs' / 'map' / 'ma9990.pieces'
        m.mkdir(parents=True)
        (m / 'pieces.txt').write_text(made + 'chunk wismhd propvd 0 0 p.xbc1 100\n')
        (mods / 'romfs-enabled.txt').write_text('maponly\ngone\n')
        out = self.run_check(mods, self.tmp / 'pair-out', put=m / 'p.xbc1')
        self.assertIn('state 1', out)
        self.assertNotIn('closed wismhd', out)
        self.assertNotIn('closed wismda', out)
        self.assertIn('closed winvhe', out)
        self.assertIn('closed winvda', out)
        self.assertIn('line! gone: map pieces left out: p.xbc1 is missing or not a file', out)
        self.assertIn('changed 0', out)
        self.assertIn('changed-put 1', out)

    def test_nav_grid_grows(self):
        # wide (made by make from an edited header): grid 0 grown to 5 x 3, a tile added at (4, 2) and game cell (1, 1)
        # set; narrow (no grow line, the game's 2 x 2) sets cell (1, 1) too and loses it; mid grows to 3 x 4 and sets
        # (2, 3). The built grid is 5 x 4 and each mod's cells land at their own col, row.
        g = self.game
        mods = self.tmp / 'grow'
        edited = self.tmp / 'grow-edited'
        edited.mkdir()
        vh = mp.nav_grow(g.vh, 5, 3)
        vd = bytearray(g.vd)
        vd += bytes(-len(vd) % 64)
        at = len(vd)
        vd += b'W' * 2048
        o, n = struct.unpack_from('<II', vh, 8)   # tile entries: offset, count
        vh += bytes(-len(vh) % 16)
        new = len(vh)
        vh += vh[o:o + 16 * n] + struct.pack('<4I', 3, at, 2048, 1024)
        struct.pack_into('<II', vh, 8, new, n + 1)
        cells = struct.unpack_from('<I', vh, 112 + 36)[0]
        struct.pack_into('<H', vh, cells + 2 * 14, n + 1)
        struct.pack_into('<H', vh, cells + 2 * 6, 1)
        (edited / 'vh').write_bytes(vh)
        (edited / 'vd').write_bytes(vd)
        tool = [sys.executable, str(ROOT / 'tools/map_pieces.py')]
        wide = mods / 'wide' / 'romfs' / 'map' / 'ma9990.pieces'
        edits = ['--game', str(g.dir), '--nav', str(edited / 'vh'), str(edited / 'vd')]
        r = subprocess.run(tool + ['make', str(wide)] + edits, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        text = (wide / 'pieces.txt').read_text()
        self.assertIn('grow winvhe grid 0 5 3', text)
        self.assertIn('set winvhe cells0 14 0 u16 @tile:+n0 1', text)
        self.assertIn('set winvhe cells0 6 0 u16 1', text)
        self.assertNotIn('set winvhe grid', text)
        r = subprocess.run(tool + ['verify', str(wide)] + edits, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('ok:', r.stdout)
        # a long-range table changed beyond the growth can't be a grow line
        bent = bytearray(vh)
        lr = struct.unpack_from('<I', bent, 320)[0]
        bent[lr + 16] ^= 1
        (edited / 'bent').write_bytes(bent)
        r = subprocess.run(tool + ['make', str(self.tmp / 'grow-bent')] + edits[:2] + ['--nav', str(edited / 'bent'),
                                                                                       str(edited / 'vd')],
                           capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("a grow line can't say that", r.stderr)
        # a far corner other than the grow's (here min + cols * tile) is refused: the grow owns it
        bent = bytearray(vh)
        struct.pack_into('<f', bent, 112 + 12, 1200.0)
        (edited / 'bent').write_bytes(bent)
        r = subprocess.run(tool + ['make', str(self.tmp / 'grow-bent')] + edits[:2] + ['--nav', str(edited / 'bent'),
                                                                                       str(edited / 'vd')],
                           capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("far corner is not what a grow to 5 x 3 builds", r.stderr)
        made = 'xcx-map-pieces 1\nmade-from winvhe %d %016x\n' % (len(g.vh), mp.xxh64(g.vh))
        hand = [('narrow', 'set winvhe cells0 3 0 u16 2\n', None),
                ('mid', 'grow winvhe grid 0 3 4\nset winvhe cells0 11 0 u16 2\n', None),
                ('shrink', 'grow winvhe grid 0 1 2\n', "its grow line makes navmesh grid 0 smaller than this game's "
                                                       "(2 x 2)"),
                ('grid1', 'grow winvhe grid 1 3 3\n', 'pieces.txt line 3: only navmesh grid 0 grows'),
                ('outside', 'set winvhe cells0 4 0 u16 1\n', "pieces.txt line 3: no such entry in this game's cells0"),
                ('twice', 'grow winvhe grid 0 3 3\ngrow winvhe grid 0 4 4\n', 'pieces.txt line 4: a second grow line'),
                # a bigger grow from a mod left out later counts for nothing
                ('bigbad', 'grow winvhe grid 0 6 6\nset winvhe tile 9 0 u32 1\n',
                 "pieces.txt line 4: no such entry in this game's tile"),
                # below wide's grow its set of the far corner is left out, the rest of it stays
                ('gridset', 'set winvhe grid 0 12 u32 5\nset winvhe tile 0 8 u32 3\n', None),
                ('cellref', 'set winvhe tile 0 12 u32 @cells0:1\n',
                 "pieces.txt line 3: value: a navmesh cell's number is not a value a field holds"),
                ('fixcell', 'fix a.bin 0 u16 cells0 1 0\n',
                 "pieces.txt line 3: fix: a navmesh cell's number is not a value a file holds")]
        dirs = [str(wide)]
        for name, lines, _ in hand:
            d = mods / name / 'romfs' / 'map' / 'ma9990.pieces'
            d.mkdir(parents=True)
            (d / 'pieces.txt').write_text(made + lines)
            dirs.append(str(d))
        (mods / 'romfs-enabled.txt').write_text('wide\n' + ''.join(h[0] + '\n' for h in hand))
        out = self.run_check(mods, self.tmp / 'grow-out')
        self.assertIn('state 1', out)
        heads, layout, report, gsize, built, _ = mp.combine(str(g.dir), dirs)
        for name, _, why in hand:
            if why:
                line = '%s: map pieces left out: %s' % (name, why)
                self.assertIn(line, report)
                self.assertIn('line! ' + line, out)
        self.assertEqual(sorted(r.split(':')[0] for r in report if 'left out:' in r),
                         sorted(h[0] for h in hand if h[2]), report)
        lost = "narrow: cells0 3 is wide's (a higher mod); narrow's change to it is left out"
        self.assertIn(lost, report)
        self.assertIn('line! ' + lost, out)
        lost = ("gridset: %s are built by wide's grow line (a higher mod); gridset's change to them is left out" %
                "navmesh grid 0's size, tile, corners and cell table")
        self.assertIn(lost, report)
        self.assertIn('line! ' + lost, out)
        served = self.tmp / 'grow-out'
        self.assertEqual((served / 'ma9990.winvhe').read_bytes(), heads['winvhe'])
        data = bytearray(g.vd)
        for p, n, m, fn, blob, _ in layout['winvhe']:
            data.extend(bytes(p - len(data)))
            data[p:p + n] = blob
        self.assertEqual((served / 'ma9990.winvda').read_bytes(), bytes(data))
        h = heads['winvhe']
        self.assertEqual(struct.unpack_from('<IIf', h, 112), (5, 4, 300.0))
        self.assertEqual(struct.unpack_from('<3f', h, 112 + 12), (900.0, 1500.0, 600.0))
        at, count = struct.unpack_from('<II', h, 112 + 36)
        self.assertEqual(count, 20)
        want = [0] * 20
        want[0:2], want[5:7], want[14], want[17] = [1, 2], [3, 1], 4, 2
        self.assertEqual(list(struct.unpack_from('<20H', h, at)), want)
        for k, own, arr in ((0, b'longA...', (7, 0, 8, 9)), (1, b'longB...', (7, 0, 8, 9))):
            src = struct.unpack_from('<I', h, 320 + 4 * k)[0]
            self.assertGreaterEqual(src, len(g.vh))
            c, rows, a, n = struct.unpack_from('<4I', h, src)
            self.assertEqual((c, rows, n), (5, 4, 20))
            self.assertEqual(h[src + 16:src + 24], own)
            cells = struct.unpack_from('<20H', h, src + a)
            self.assertEqual((cells[0], cells[1], cells[5], cells[6]), arr)
            self.assertEqual(sum(cells), sum(arr))
        self.assertEqual(struct.unpack_from('<I', h, 112 + 64 + 36)[0], 312)   # grids 1 and 2 as they were
        # when no used mod grows the grid, a set of grid 0's corner is an ordinary line
        still = self.tmp / 'grow-none'
        d = still / 'gridset' / 'romfs' / 'map' / 'ma9990.pieces'
        d.mkdir(parents=True)
        (d / 'pieces.txt').write_text(made + 'set winvhe grid 0 12 u32 5\n')
        (still / 'romfs-enabled.txt').write_text('gridset\n')
        out = self.run_check(still, self.tmp / 'grow-none-out')
        self.assertIn('state 1', out)
        self.assertNotIn('left out', out)
        heads, _, report, _, _, _ = mp.combine(str(g.dir), [str(d)])
        self.assertEqual(report, [])
        self.assertEqual((self.tmp / 'grow-none-out' / 'ma9990.winvhe').read_bytes(), heads['winvhe'])
        self.assertEqual(struct.unpack_from('<II', heads['winvhe'], 112 + 12)[0], 5)
        self.assertEqual(struct.unpack_from('<II', heads['winvhe'], 112), (2, 2))
        # grid 0's built fields are one mod's, as an entry is, and the lower mod's lines over them are left out line by
        # line: clash: pinned (sets the near corner) has them, so grower's grow line and its cell change go while its
        # tile change stays (bigbad is left out for its own line). both: its own set of the rows goes,
        # its grow stays. late: grows, but is left out when its value is placed, so lowset keeps its corner.
        game_cells = struct.unpack_from('<I', g.vh, 112 + 36)[0]
        for case, order, lost, size in (
                ('clash', [('pinned', 'set winvhe grid 0 24 u32 5\n', None),
                           ('bigbad', 'grow winvhe grid 0 6 6\nset winvhe tile 9 0 u32 1\n',
                            "pieces.txt line 4: no such entry in this game's tile"),
                           ('grower', 'grow winvhe grid 0 3 3\nset winvhe cells0 4 0 u16 9\nset winvhe tile 0 12 u32 7\n',
                            None)],
                 ["grower: navmesh grid 0's size, tile, corners and cell table are pinned's (a higher mod); grower's grow line and navmesh cell changes are left "
                  "out"], (2, 2)),
                ('both', [('both', 'grow winvhe grid 0 3 3\nset winvhe grid 0 4 u32 2\n', None)],
                 ["both: navmesh grid 0's size, tile, corners and cell table are built by its own grow line; its change to them is left out"], (3, 3)),
                ('late', [('late', 'grow winvhe grid 0 3 3\nset winvhe tile 0 12 u8 @tile:0 300\n',
                           "pieces.txt line 4: entry number 300 doesn't fit in 1 bytes"),
                          ('lowset', 'set winvhe grid 0 24 u32 5\n', None)], [], (2, 2))):
            root = self.tmp / ('grow-' + case)
            dirs = []
            for name, lines, _ in order:
                d = root / name / 'romfs' / 'map' / 'ma9990.pieces'
                d.mkdir(parents=True)
                (d / 'pieces.txt').write_text(made + lines)
                dirs.append(str(d))
            (root / 'romfs-enabled.txt').write_text(''.join(o[0] + '\n' for o in order))
            out = self.run_check(root, self.tmp / ('grow-%s-out' % case))
            self.assertIn('state 1', out)
            heads, _, report, _, _, _ = mp.combine(str(g.dir), dirs)
            for name, _, why in order:
                if why:
                    line = '%s: map pieces left out: %s' % (name, why)
                    self.assertIn(line, report)
                    self.assertIn('line! ' + line, out)
            self.assertEqual(sorted(r.split(':')[0] for r in report if 'left out:' in r),
                             sorted(o[0] for o in order if o[2]), report)
            self.assertEqual([r for r in report if 'grid 0' in r], lost, report)
            self.assertEqual([x for x in out.splitlines() if x.startswith('line! ') and 'grid 0' in x],
                             ['line! ' + x for x in lost], out)   # an attempt redone leaves none of its lines
            h = heads['winvhe']
            self.assertEqual((self.tmp / ('grow-%s-out' % case) / 'ma9990.winvhe').read_bytes(), h)
            self.assertEqual(struct.unpack_from('<II', h, 112), size)
            if case != 'both':
                self.assertEqual(struct.unpack_from('<I', h, 112 + 24)[0], 5)
            if case == 'clash':
                self.assertEqual(struct.unpack_from('<I', h, 112 + 36)[0], game_cells)
                self.assertEqual(h[game_cells:game_cells + 8], g.vh[game_cells:game_cells + 8])
                self.assertEqual(struct.unpack_from('<I', h, mp.table_at(h, 'tile')[1] + 12)[0], 7)

    def test_nav_tiles_open_at_first_read(self):
        # navmesh tiles are found by one listing and opened at their first read: none at start; four threads reading
        # at once (two on the same tiles at the same time) get the same bytes as the tool, each tile opened once; a
        # tile replaced after the start at the same size is read as it is now, one of another size reads as zeros (one
        # log line each, no end of the game), and the Mods tab sees both
        g = self.game
        n = 40

        def tile(i):   # tile 5 starts like an xbc1 chunk whose header claims more than the file: a tile is checked by
            # its size alone, in C and in the tool, so the mod stays in
            b = bytes([i + 1]) * 1000 + bytes(range(256)) * 4 + bytes([i + 1]) * 24
            return b'xbc1' + struct.pack('<III', 1, 99999, 99999) + b[16:] if i == 5 else b
        mods = self.tmp / 'navmany'
        d = mods / 'tiles' / 'romfs' / 'map' / 'ma9990.pieces'
        d.mkdir(parents=True)
        lines = ['xcx-map-pieces 1', 'made-from winvhe %d %016x' % (len(g.vh), mp.xxh64(g.vh))]
        for i in range(n):
            lines += ['add winvhe tile t%d' % i, 'chunk winvhe tile +t%d 4 T%02d.bin 2048' % (i, i)]
            (d / ('t%02d.bin' % i)).write_bytes(tile(i))
        (d / 'pieces.txt').write_text('\n'.join(lines) + '\n')   # names in another case: found as before
        (mods / 'romfs-enabled.txt').write_text('tiles\n')
        heads, layout, report, gsize, built, map_on = mp.combine(str(g.dir), [str(d)])
        self.assertFalse([r for r in report if 'left out' in r], report)
        data = bytearray(mp.readb(mp.game_file(str(g.dir), 'winvda')))
        tiles = {}
        for at, size, m, fn, blob, _ in layout['winvhe']:
            data.extend(bytes(at - len(data)))
            data[at:at + size] = blob
            tiles[fn.lower()] = (at, size)
        out = self.run_check(mods, self.tmp / 'navmany-out', extra={'THREADS': '1', 'SLOW_OPEN': '1',
                                                                     'PREFETCH_OFF': '1'})
        self.assertIn('opened-at-start 0', out)
        self.assertIn('line tiles: %d map entries (%d added), 0 lost to higher mods' % (n, n), out)
        self.assertIn('threads ok, same 1, opened %d' % n, out)
        self.assertIn('opened %d\n' % n, out)
        self.assertEqual((self.tmp / 'navmany-out' / 'ma9990.winvda').read_bytes(), bytes(data))
        self.assertIn('changed 0', out)
        # an open-file limit the mod's tiles don't fit in (with the 256 the game keeps): left out at start, as when
        # every piece was opened there, and nothing is opened
        out = self.run_check(mods, self.tmp / 'navcap-out', extra={'OPEN_MAX': str(256 + n - 1)})
        self.assertIn("line! tiles: map pieces left out: T39.bin can't be opened (too many open files?)", out)
        self.assertIn('state -1', out)
        self.assertIn('opened 0' + chr(10), out)
        out = self.run_check(mods, self.tmp / 'navcap2-out', extra={'OPEN_MAX': str(256 + n)})
        self.assertIn('state 1', out)
        # the background opens: every tile, each once, while four threads read (the same bytes)
        out = self.run_check(mods, self.tmp / 'navpre-out', extra={'THREADS': '1', 'SLOW_OPEN': '1'}, log=True)
        self.assertIn('threads ok, same 1', out)
        self.assertIn('opened %d\n' % n, out)
        self.assertIn('opened in the background', out)
        self.assertEqual((self.tmp / 'navpre-out' / 'ma9990.winvda').read_bytes(), bytes(data))
        # each change alone, in its own run, so the Mods tab check is seen to notice each
        for env, line in (({'GROWN': str(d / 't07.bin')}, 'changed-grown 1'),
                          ({'SWAP': str(d / 't03.bin')}, 'changed-swap 1'),
                          ({'GONE': str(d / 't11.bin')}, 'changed-gone 1')):
            for i in range(n):   # the tiles as they were
                (d / ('t%02d.bin' % i)).write_bytes(tile(i))
            out = self.run_check(mods, self.tmp / 'navone-out', extra=dict(env, PREFETCH_OFF='1', RETRY_MS='60000'),
                                 log=True)
            self.assertIn(line, out)
            if 'GONE' in env:   # its reads come within the pause after the failed open: one try, the rest zeros
                self.assertEqual(out.count("t11.bin can't be opened (gone, or held by another program); tried again"),
                                 1, out)
                self.assertNotIn('until the next start', out)
        for i in range(n):
            (d / ('t%02d.bin' % i)).write_bytes(tile(i))
        out = self.run_check(mods, self.tmp / 'navswap-out', extra={'SWAP': str(d / 't03.bin'),
                                                                    'GROWN': str(d / 't07.bin'),
                                                                    'GONE': str(d / 't11.bin'),
                                                                    'PREFETCH_OFF': '1', 'RETRY_MS': '0'}, log=True)
        self.assertNotIn('FATAL', out)
        self.assertEqual(out.count('at the same size: it is read as it is now'), 1, out)
        self.assertEqual(out.count('changed size since the game started; it reads as zeros'), 1, out)
        self.assertEqual(out.count("t11.bin can't be opened (gone, or held by another program); tried again"), 2, out)
        self.assertEqual(out.count("t11.bin can't be opened (gone, or held by another program); it reads as zeros"), 1,
                         out)
        at, size = tiles['t03.bin']
        data[at:at + size] = b'Z' * size
        for name in ('t07.bin', 't11.bin'):
            at, size = tiles[name]
            data[at:at + size] = bytes(size)
        self.assertEqual((self.tmp / 'navswap-out' / 'ma9990.winvda').read_bytes(), bytes(data))


if __name__ == '__main__':
    unittest.main()
