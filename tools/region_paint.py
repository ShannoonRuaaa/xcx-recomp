"""Write region paint files (docs/region-paint.md): the runs a region mod paints onto the world raster
(zone/zone0001.atr) instead of shipping the game's raster. Reads only what it is given (polygons, a mask image of the
mod's own); it never reads the game's raster.

    python tools/region_paint.py polygon OUT.json --region R (--points "X,Z X,Z X,Z ..." | --polygon POLY.json)
                                 [--into OLD.json] [--grid G | --chart CHART.json]
    python tools/region_paint.py mask OUT.json --region R --image MASK.png --affine A,B,C,D,E,F
                                 [--channel N] [--threshold T] [--into OLD.json] [--grid G | --chart CHART.json]
    python tools/region_paint.py info PAINT.json [--grid G | --chart CHART.json]

R: a region of the mod's own by name, "@region:<name>", or a game region's number (docs/region-paint.md). X,Z: world meters, in one quoted
argument, or a JSON file of [[x, z], ...]. A polygon paints
every cell whose center lies inside it (even-odd rule). A mask paints every cell whose center falls on a mask pixel of
at least T (default 128) in channel N (default: the last, alpha in RGBA, the gray in a gray image); the affine maps a
pixel's center (px + 0.5, py + 0.5) to world x = A px + B py + C, z = D px + E py + F. --into starts from an
existing paint file, so later shapes paint over earlier ones (one file can hold several regions).

The grid (--grid): "world" (default), the game's world raster, 2000 x 2000 cells of 10 m, where a point's cell is
col = trunc(trunc(x) / 10) + 1000 and row = trunc(trunc(z) / 10) + 1000 (rounded toward zero, as the game's lookup
does; the cells at 1000 are 20 m wide, from -10 to 10). Or "W,H": a raster of another size centered the same way.
Or --chart CHART.json: a chart raster past the world raster (a mod's zone/chart.json, docs/region-paint.md "Past the
world raster"), whose cell is col = floor((x - x0) / cell), row = floor((z - z0) / cell) from the manifest's origin.

Masks read 8-bit PGM/PPM files as they are, and other images (PNG...) through Pillow.
"""
import argparse
import json
import math
import os
import sys


class Grid:
    def __init__(self, spec, chart=None):
        self.origin = None
        if chart:
            if spec:
                raise SystemExit('give --grid or --chart, not both')
            with open(chart, 'rb') as f:
                raw = f.read()
            if len(raw) > 4096:
                raise SystemExit('%s: a chart manifest is a short file (4096 bytes at most)' % chart)

            def pairs(kv):
                keys = [k for k, _ in kv]
                if len(set(keys)) != len(keys):
                    raise SystemExit('%s: a key comes twice' % chart)
                return dict(kv)
            try:
                m = json.loads(raw.decode('utf-8'), object_pairs_hook=pairs)
            except ValueError as e:   # bad UTF-8 or not JSON (UnicodeDecodeError is a ValueError)
                raise SystemExit('%s: not a JSON file: %s' % (chart, e))
            if not (isinstance(m, dict) and set(m) == {'origin', 'cell', 'size'}):
                raise SystemExit('%s: a chart manifest has exactly "origin", "cell" and "size"' % chart)
            # The same rules as the runtime's reader (runtime/bdat_merge.c bdat_chart_manifest).
            whole = lambda v: isinstance(v, int) and not isinstance(v, bool)
            o, c, s = m['origin'], m['cell'], m['size']
            if not (isinstance(o, list) and len(o) == 2 and all(isinstance(v, (int, float)) and not isinstance(v, bool)
                                                                 and -1e9 <= v <= 1e9 for v in o)
                    and whole(c) and 0 < c <= 1000 and isinstance(s, list) and len(s) == 2 and all(map(whole, s))
                    and 0 < s[0] <= 16384 and 0 < s[1] <= 16384 and s[0] * s[1] <= 16 << 20):
                raise SystemExit('%s: origin is [x0, z0], cell a whole 1..1000, size 1..16384 each and at most '
                                 '16777216 cells' % chart)
            self.origin = (float(o[0]), float(o[1]))
            self.cell, (self.w, self.h) = c, s
        elif spec in (None, 'world'):
            self.w = self.h = 2000
        else:
            self.w, self.h = (int(v) for v in spec.split(','))
        if not (0 < self.w <= 65535 and 0 < self.h <= 65535):
            raise SystemExit('grid: width and height are 1..65535')

    def col(self, x):
        """The column of world x (clamped to the raster's edge, as the game does)."""
        if self.origin:
            return min(max(math.floor((x - self.origin[0]) / self.cell), 0), self.w - 1)
        return min(max(int(math.trunc(x) / 10) + self.w // 2, 0), self.w - 1)

    def row(self, z):
        if self.origin:
            return min(max(math.floor((z - self.origin[1]) / self.cell), 0), self.h - 1)
        return min(max(int(math.trunc(z) / 10) + self.h // 2, 0), self.h - 1)

    @staticmethod
    def center(k):
        """The world coordinate of the middle of cell k cells from the center one (k = col - w // 2)."""
        return 0.0 if k == 0 else 10.0 * k + (5.0 if k > 0 else -5.0)

    def x_of(self, col):
        if self.origin:
            return self.origin[0] + (col + 0.5) * self.cell
        return self.center(col - self.w // 2)

    def z_of(self, row):
        if self.origin:
            return self.origin[1] + (row + 0.5) * self.cell
        return self.center(row - self.h // 2)


def region_value(text):
    if text.startswith('@region:'):
        if len(text) <= 8:
            raise SystemExit('a region name is "@region:<name>"')
        return text
    v = int(text)
    if not 0 <= v <= 255:
        raise SystemExit('a region number is 0..255')
    return v


# ---- cells as {row: {col: region}}, and runs

def load(path, grid):
    cells = {}
    if not path:
        return cells
    with open(path, encoding='utf-8') as f:
        paint = json.load(f)
    if 'size' in paint and list(paint['size']) != [grid.w, grid.h]:
        raise SystemExit('%s is for a %sx%s raster, the grid is %dx%d' % (path, *paint['size'], grid.w, grid.h))
    for row, col, n, region in paint['runs']:
        line = cells.setdefault(row, {})
        for c in range(col, min(col + n, grid.w)):
            line[c] = region
    return cells


def runs_of(cells):
    runs = []
    for row in sorted(cells):
        line = cells[row]
        cols = sorted(line)
        i = 0
        while i < len(cols):
            j = i
            while j + 1 < len(cols) and cols[j + 1] == cols[j] + 1 and line[cols[j + 1]] == line[cols[i]]:
                j += 1
            runs.append([row, cols[i], j - i + 1, line[cols[i]]])
            i = j + 1
    return runs


def write(path, grid, cells):
    runs = runs_of(cells)
    # A mod's paint file usually goes to romfs/zone/zone0001/land.json in a fresh mod folder: create missing folders.
    folder = os.path.dirname(path)
    if folder:
        os.makedirs(folder, exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('{"size": [%d, %d], "runs": [\n' % (grid.w, grid.h))
        f.write(',\n'.join(json.dumps(r) for r in runs))
        f.write('\n]}\n')
    n = sum(r[2] for r in runs)
    print('%s: %d run(s), %d cell(s)' % (path, len(runs), n))


# ---- shapes

def paint_polygon(cells, grid, pts, region):
    """Every cell whose center lies inside pts (even-odd), row by row from the edges' crossings."""
    zs = [p[1] for p in pts]
    r0, r1 = grid.row(min(zs)), grid.row(max(zs))
    n = 0
    for row in range(r0, r1 + 1):
        z = grid.z_of(row)
        xs = []
        for (ax, az), (bx, bz) in zip(pts, pts[1:] + pts[:1]):
            if (az <= z) != (bz <= z):   # the edge crosses this row's center line (half-open: a vertex counts once)
                xs.append(ax + (z - az) * (bx - ax) / (bz - az))
        xs.sort()
        for a, b in zip(xs[0::2], xs[1::2]):
            c0, c1 = grid.col(a), grid.col(b)
            for col in range(c0, c1 + 1):
                if a < grid.x_of(col) < b:
                    cells.setdefault(row, {})[col] = region
                    n += 1
    return n


class Image8:
    """An 8-bit image: w x h pixels of ch bytes, rows top to bottom."""

    def __init__(self, w, h, ch, data):
        self.w, self.h, self.ch, self.data = w, h, ch, data


def read_pnm(path, data, head):
    fields, pos = [], 2
    while len(fields) < 3:
        while pos < len(data) and data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b'#':
            nl = data.find(b'\n', pos)
            pos = len(data) if nl < 0 else nl
            continue
        end = pos
        while end < len(data) and data[end:end + 1].isdigit():
            end += 1
        if end == pos:
            raise SystemExit('%s: not a readable PGM/PPM header' % path)
        fields.append(int(data[pos:end]))
        pos = end
    w, h, top = fields
    if w <= 0 or h <= 0 or not 0 < top <= 255:
        raise SystemExit('%s: only 8-bit PGM/PPM with a width and height' % path)
    ch = 1 if head == b'P5' else 3
    need = w * h * ch
    if pos >= len(data) or len(data) - pos - 1 < need:
        raise SystemExit('%s: the file is shorter than its header says' % path)
    return Image8(w, h, ch, data[pos + 1:pos + 1 + need])


def read_image(path):
    with open(path, 'rb') as f:
        data = f.read()
    if data[:2] in (b'P5', b'P6'):   # PGM / PPM, 8-bit
        return read_pnm(path, data, data[:2])
    try:
        from PIL import Image
    except ImportError:
        raise SystemExit('%s: images other than PGM/PPM need Pillow (pip install pillow)' % path)
    im = Image.open(path)
    if im.mode in ('P', 'PA', 'LA', 'CMYK', 'YCbCr', '1'):
        im = im.convert('RGBA')
    ch = {'L': 1, 'RGB': 3, 'RGBA': 4}.get(im.mode)
    if ch is None:
        raise SystemExit('%s: only 8-bit images (this one is %s)' % (path, im.mode))
    return Image8(im.width, im.height, ch, im.tobytes())


def paint_mask(cells, grid, img, affine, region, channel, threshold):
    a, b, c, d, e, f = affine
    det = a * e - b * d
    if abs(det) < 1e-12:
        raise SystemExit('the affine has no inverse')
    w, h, ch, data = img.w, img.h, img.ch, img.data
    if not -ch <= channel < ch:
        raise SystemExit('--channel %d: the image has %d channel(s)' % (channel, ch))
    channel %= ch
    # the cells to look at: those under the mask's corners' box
    cx = [a * px + b * py + c for px in (0, w) for py in (0, h)]
    cz = [d * px + e * py + f for px in (0, w) for py in (0, h)]
    c0, c1, r0, r1 = grid.col(min(cx)), grid.col(max(cx)), grid.row(min(cz)), grid.row(max(cz))
    xs = [(k, grid.x_of(k) - c) for k in range(c0, c1 + 1)]
    floor = math.floor
    n = 0
    for row in range(r0, r1 + 1):
        dz = grid.z_of(row) - f
        line = None
        for col, dx in xs:
            # world -> pixel: the inverse of the affine, then the pixel the point falls in
            ix = floor((e * dx - b * dz) / det)
            iy = floor((-d * dx + a * dz) / det)
            if 0 <= ix < w and 0 <= iy < h and data[(iy * w + ix) * ch + channel] >= threshold:
                if line is None:
                    line = cells.setdefault(row, {})
                line[col] = region
                n += 1
    return n


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    for name in ('polygon', 'mask'):
        p = sub.add_parser(name)
        p.add_argument('out')
        p.add_argument('--region', required=True)
        p.add_argument('--into')
        p.add_argument('--grid')
        p.add_argument('--chart')
        if name == 'polygon':
            p.add_argument('--points')
            p.add_argument('--polygon')
        else:
            p.add_argument('--image', required=True)
            p.add_argument('--affine', required=True)
            p.add_argument('--channel', type=int, default=-1)
            p.add_argument('--threshold', type=int, default=128)
    p = sub.add_parser('info')
    p.add_argument('paint')
    p.add_argument('--grid')
    p.add_argument('--chart')
    a = ap.parse_args(argv)
    grid = Grid(a.grid, a.chart)
    if a.cmd == 'info':
        cells = load(a.paint, grid)
        by = {}
        rows, cols = list(cells), [c for line in cells.values() for c in line]
        for line in cells.values():
            for v in line.values():
                by[v] = by.get(v, 0) + 1
        print('%d cell(s)' % sum(by.values()))
        for v, k in sorted(by.items(), key=lambda t: str(t[0])):
            print('  region %s: %d cell(s), ~%.2f km2' % (v, k, k * 100 / 1e6))
        if rows:
            print('  world x %.0f..%.0f, z %.0f..%.0f (cell centers)' % (
                grid.x_of(min(cols)), grid.x_of(max(cols)), grid.z_of(min(rows)), grid.z_of(max(rows))))
        return 0
    region = region_value(a.region)
    cells = load(a.into, grid)
    if a.cmd == 'polygon':
        if bool(a.points) == bool(a.polygon):
            raise SystemExit('give --points or --polygon')
        if a.polygon:
            with open(a.polygon, encoding='utf-8') as f:
                pts = [tuple(float(v) for v in p) for p in json.load(f)]
        else:
            pts = [tuple(float(v) for v in p.split(',')) for p in a.points.split()]
        if len(pts) < 3 or any(len(p) != 2 for p in pts):
            raise SystemExit('a polygon is 3 or more X,Z points')
        if not all(math.isfinite(v) for p in pts for v in p):
            raise SystemExit('polygon points must be finite numbers')
        n = paint_polygon(cells, grid, pts, region)
    else:
        affine = [float(v) for v in a.affine.split(',')]
        if len(affine) != 6:
            raise SystemExit('--affine is A,B,C,D,E,F')
        if not all(math.isfinite(v) for v in affine):
            raise SystemExit('--affine values must be finite numbers')
        img = read_image(a.image)
        n = paint_mask(cells, grid, img, affine, region, a.channel, a.threshold)
    print('%d cell(s) painted %s' % (n, region))
    write(a.out, grid, cells)
    return 0


if __name__ == '__main__':
    sys.exit(main())
