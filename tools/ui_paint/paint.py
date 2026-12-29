"""Paint our own UI pieces in the game's style from spec files.

Each piece is described in a TOML file under tools/ui_paint/pieces/ (format: tools/ui_paint/README.md). The painter
draws every shape large (supersampled), shrinks it by exact area averaging and writes straight-alpha RGBA PNGs to
assets/ui/, plus assets/ui/pieces.json. A piece with mod = "<id>" is that mod's artwork: its PNGs go to the mod's
folder instead (tools/data/builtin-mods/<id>/art/). A three-part piece (left end, stretched middle, right end) is painted as one
design and cut into three files.

Deterministic: the same spec gives the same bytes (PNGs carry no time stamps).

    py tools/ui_paint/paint.py                  # every piece
    py tools/ui_paint/paint.py spoils_side      # some pieces, by name
    py tools/ui_paint/paint.py --density 1.3333 --out <dir>   # e.g. a 1440p-native variant for testing
"""
import argparse
import json
import os
import sys
import tomllib

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, '..', '..'))
PIECES = os.path.join(HERE, 'pieces')
OUT = os.path.join(REPO, 'assets', 'ui')
MODS = os.path.join(REPO, 'tools', 'data', 'builtin-mods')

# Spec coordinates are game texels: the game's UI pictures are made for a 1920 x 1080 screen, so one texel is one
# pixel at 1080p. Our overlay unit is H / 720, so one unit is 1.5 texels at density 1.
TEXELS_PER_UNIT = 1.5


# ----------------------------------------------------------------------------------------------- geometry

def _stroke_polygon(pts, widths, cap0='butt', cap1='butt', miter_limit=4.0):
    """Outline of a stroked polyline (centered on the path) with per-point widths and miter joins."""
    pts = np.asarray(pts, float)
    widths = np.broadcast_to(np.asarray(widths, float), (len(pts),)).copy()
    d = np.diff(pts, axis=0)
    keep = np.hypot(d[:, 0], d[:, 1]) > 1e-9
    pts = np.concatenate([pts[:1], pts[1:][keep]])
    widths = np.concatenate([widths[:1], widths[1:][keep]])
    d = np.diff(pts, axis=0)
    seg = d / np.hypot(d[:, 0], d[:, 1])[:, None]
    nrm = np.stack([seg[:, 1], -seg[:, 0]], 1)          # left normal with y down
    vn = np.zeros_like(pts)
    vn[0], vn[-1] = nrm[0], nrm[-1]
    for i in range(1, len(pts) - 1):
        m = nrm[i - 1] + nrm[i]
        ln = np.hypot(*m)
        m = nrm[i] if ln < 1e-9 else m / ln
        c = max(np.dot(m, nrm[i]), 1.0 / miter_limit)
        vn[i] = m / c
    left = pts + vn * (widths / 2)[:, None]
    right = pts - vn * (widths / 2)[:, None]

    def cap(kind, a, b, direction, w):
        """Extra outline points from a to b around the end facing direction."""
        if kind == 'butt':
            return []
        if kind.startswith('point'):        # 'point' or 'point:<length>': taper to a point past the end
            ln = float(kind.split(':')[1]) if ':' in kind else w
            return [(a + b) / 2 + direction * ln]
        raise ValueError('cap ' + kind)

    end = cap(cap1, left[-1], right[-1], seg[-1], widths[-1])
    start = cap(cap0, right[0], left[0], -seg[0], widths[0])
    parts = [left] + ([np.array(end)] if end else []) + [right[::-1]] + ([np.array(start)] if start else [])
    return np.concatenate([np.asarray(q).reshape(-1, 2) for q in parts])


def shape_polygons(s):
    """A shape spec -> list of polygon points in texels."""
    k = s['kind']
    if k == 'polygon':
        return [np.asarray(s['points'], float)]
    if k == 'rect':
        x, y, w, h = s['rect']
        return [np.array([[x, y], [x + w, y], [x + w, y + h], [x, y + h]], float)]
    if k == 'polyline':
        pts = np.asarray(s['points'], float)
        return [_stroke_polygon(pts, np.full(len(pts), float(s.get('width', 2.0))), *_caps(s))]
    raise ValueError('unknown shape kind ' + k)


def _caps(s):
    return s.get('cap_start', 'butt'), s.get('cap_end', 'butt')


def _repeat(s):
    """Expand a shape's repeat = {count, step = [dx, dy]} into copies."""
    rep = s.get('repeat')
    if not rep:
        return [s]
    out = []
    dx, dy = rep.get('step', [0, 0])
    for i in range(int(rep['count'])):
        c = json.loads(json.dumps(s))
        c.pop('repeat')
        _shift(c, dx * i, dy * i)
        out.append(c)
    return out


def _shift(s, dx, dy):
    if 'points' in s:
        s['points'] = [[x + dx, y + dy] for x, y in s['points']]
    if 'rect' in s:
        s['rect'] = [s['rect'][0] + dx, s['rect'][1] + dy] + s['rect'][2:]


def _scale_shape(s, k):
    """Scale every length in a shape by k (for --density)."""
    s = json.loads(json.dumps(s))
    if 'points' in s:
        s['points'] = [[x * k, y * k] for x, y in s['points']]
    if 'rect' in s:
        s['rect'] = [v * k for v in s['rect']]
    if 'width' in s:
        s['width'] *= k
    for key in ('cap_start', 'cap_end'):
        if key in s and str(s[key]).startswith('point:'):
            s[key] = 'point:%g' % (float(s[key].split(':')[1]) * k)
    return s


# ----------------------------------------------------------------------------------------------- raster

def _fill(mask, contours, ss):
    """Even-odd fill of contours (texel coordinates) into a supersampled bool mask, sampling at sample centers, so
    every edge lands exactly (no inclusive-edge bias)."""
    H, W = mask.shape
    edges = []
    for c in contours:
        c = np.asarray(c, float) * ss
        edges.append(np.stack([c, np.roll(c, -1, 0)], 1))
    e = np.concatenate(edges)                      # (E, 2, 2): start, end
    y0, y1 = e[:, 0, 1], e[:, 1, 1]
    lo, hi = np.minimum(y0, y1), np.maximum(y0, y1)
    r0 = max(0, int(np.floor(lo.min() - 0.5)))
    r1 = min(H, int(np.ceil(hi.max() + 0.5)))
    if r1 <= r0:
        return
    yc = np.arange(r0, r1)[:, None] + 0.5          # sample centers
    hit = (yc >= lo) & (yc < hi) & (hi > lo)
    t = (yc - y0) / np.where(y1 != y0, y1 - y0, 1)
    xs = e[:, 0, 0] + t * (e[:, 1, 0] - e[:, 0, 0])
    xs = np.where(hit, xs, np.inf)
    xs.sort(axis=1)
    n = hit.sum(1)
    k = n.max()
    xs = xs[:, :k - (k % 2)]
    diff = np.zeros((r1 - r0, W + 1), np.int32)
    for j in range(0, xs.shape[1], 2):
        a_, b_ = xs[:, j], xs[:, j + 1]
        ok = np.isfinite(b_)
        ia = np.clip(np.ceil(a_[ok] - 0.5), 0, W).astype(int)
        ib = np.clip(np.ceil(b_[ok] - 0.5), 0, W).astype(int)
        rows = np.nonzero(ok)[0]
        np.add.at(diff, (rows, ia), 1)
        np.add.at(diff, (rows, ib), -1)
    mask[r0:r1] |= np.cumsum(diff, 1)[:, :W] > 0


def _coverage(shapes, w, h, ss):
    """Union of shapes -> coverage (h, w) float 0..1, exact area at 1/ss texel."""
    big = np.zeros((h * ss, w * ss), bool)
    for s in shapes:
        for p in shape_polygons(s):
            _fill(big, [p], ss)
    return big.reshape(h, ss, w, ss).mean(axis=(1, 3), dtype=np.float32)


def paint(spec, density=1.0):
    """Spec dict -> (h, w, 4) uint8 straight-alpha RGBA of the whole design."""
    w0, h0 = spec['size']
    w, h = int(round(w0 * density)), int(round(h0 * density))
    ss = 16 if w * h <= 300_000 else 8
    color = np.asarray(spec.get('color', [255, 255, 255]), np.float32) / 255
    shapes = []
    for s in spec.get('shape', []):
        for c in _repeat(s):
            shapes.append(_scale_shape(c, density) if density != 1.0 else c)
    # All shapes are unioned at supersampled resolution (clean joins) and drawn in the piece's one color.
    cov = _coverage(shapes, w, h, ss)
    prem = color * cov[..., None]
    alpha = cov
    alpha = alpha * spec.get('alpha', 1.0)
    prem = prem * spec.get('alpha', 1.0)
    rgb = np.where(alpha[..., None] > 1e-6, prem / np.maximum(alpha, 1e-6)[..., None], color)
    out = np.dstack([np.clip(rgb, 0, 1), np.clip(alpha, 0, 1)[..., None]])
    return np.rint(out * 255).astype(np.uint8)


def cut(spec, img, density=1.0):
    """Whole design -> {suffix: image}. slices = {left = <texels>, middle = <texels>}; the right end is the rest."""
    sl = spec.get('slices')
    if not sl:
        return {'': img}
    l = int(round(sl['left'] * density))
    m = int(round(sl['middle'] * density))
    return {'_l': img[:, :l], '_m': img[:, l:l + m], '_r': img[:, l + m:]}


def load_specs(names=None):
    specs = []
    for fn in sorted(os.listdir(PIECES)):
        if fn.endswith('.toml'):
            with open(os.path.join(PIECES, fn), 'rb') as f:
                s = tomllib.load(f)
            s.setdefault('name', fn[:-5])
            if not names or s['name'] in names:
                specs.append(s)
    return specs


def save_png(arr, path):
    Image.fromarray(arr, 'RGBA').save(path, optimize=True)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('names', nargs='*', help='pieces to paint (default: all)')
    ap.add_argument('--out', default=OUT)
    ap.add_argument('--density', type=float, default=1.0, help='texels per game texel (1 = 1080p native)')
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    man_path = os.path.join(a.out, 'pieces.json')
    manifest = {}
    if os.path.exists(man_path):
        manifest = json.load(open(man_path)).get('pieces', {})
    specs = load_specs(a.names)
    if not specs:
        print('no pieces matched', a.names)
        return 1
    for spec in specs:
        img = paint(spec, a.density)
        to_mod = spec.get('mod') and os.path.abspath(a.out) == os.path.abspath(OUT)
        to = os.path.join(MODS, spec['mod'], 'art') if to_mod else a.out
        os.makedirs(to, exist_ok=True)
        files = {}
        for suf, part in cut(spec, img, a.density).items():
            fn = spec['name'] + suf + '.png'
            save_png(part, os.path.join(to, fn))
            files[suf.strip('_') or 'whole'] = {'file': fn, 'size': [part.shape[1], part.shape[0]]}
        print('%-24s %4d x %-4d %s' % (spec['name'], img.shape[1], img.shape[0], ' '.join(f['file'] for f in files.values())))
        if to_mod:
            manifest.pop(spec['name'], None)
            continue
        manifest[spec['name']] = {
            'what': spec.get('what', ''),
            'blend': spec.get('blend', 'add'),
            'ship': bool(spec.get('ship', False)),
            'parts': files,
            'design_size': [img.shape[1], img.shape[0]],
            'units': [round(img.shape[1] / (TEXELS_PER_UNIT * a.density), 2),
                      round(img.shape[0] / (TEXELS_PER_UNIT * a.density), 2)],
        }
    with open(man_path, 'w', newline='\n') as f:
        json.dump({'density': a.density, 'texels_per_unit': TEXELS_PER_UNIT * a.density,
                   'note': 'painted by tools/ui_paint/paint.py from tools/ui_paint/pieces/*.toml; do not edit by hand',
                   'pieces': dict(sorted(manifest.items()))}, f, indent=1)
        f.write('\n')
    if os.path.abspath(a.out) == os.path.abspath(OUT) and a.density == 1.0:
        write_builtin(manifest)
    return 0


BUILTIN = os.path.join(REPO, 'runtime', 'ui', 'ui_pieces_builtin.inc')


def write_builtin(manifest):
    """runtime/ui/ui_pieces_builtin.inc: the pieces marked ship = true, built into xcx.exe with #embed, so the game has
    them without a folder next to it (runtime/ui/ui_pieces.cpp, load_png; a folder named by XCX_UI_PIECES still wins)."""
    files = sorted(p['file'] for m in manifest.values() if m.get('ship') for p in m['parts'].values())
    lines = ['// Written by tools/ui_paint/paint.py from tools/ui_paint/pieces/*.toml (ship = true); do not edit by hand.',
             '// Our own painted UI pieces, built into the exe (runtime/ui/ui_pieces.cpp includes this file).',
             '#pragma clang diagnostic push',
             '#pragma clang diagnostic ignored "-Wc23-extensions"   // #embed in C++']
    for i, fn in enumerate(files):
        lines += ['static const unsigned char kPiece%d[] = {' % i, '#embed "../../assets/ui/%s"' % fn, '};']
    lines.append('#pragma clang diagnostic pop')
    lines.append('static const struct { const char *file; const unsigned char *data; unsigned size; } kBuiltinPieces[] = {')
    lines += ['    {"%s", kPiece%d, (unsigned)sizeof kPiece%d},' % (fn, i, i) for i, fn in enumerate(files)]
    if not files:
        lines.append('    {"", 0, 0},')
    lines.append('};')
    with open(BUILTIN, 'w', newline='\n') as f:
        f.write('\n'.join(lines) + '\n')
    print('built-in pieces: %d files -> %s' % (len(files), os.path.relpath(BUILTIN, REPO)))


if __name__ == '__main__':
    sys.exit(main())
