"""A mod's own drawn ground (runtime/map_ground.c, tools/map_pieces.py ground_group) on made-up ground files and the
small made-up prop group chunk of tests/map_place_test.py: no game data.

Each case runs the C code through tests/map_ground_check.c and the Python twin on the same files: both must give the
same group chunk, vertex data chunks and bounds, or refuse with the same reason. Then the result's layout is read back:
every tile's triangles and vertices, the model, LOD, prop and instance that draw them, the vertex data chunk and buffer
each names, a small top level of render nodes, and a stream box per vertex data chunk that reaches the draw distance.

    python tests/map_ground_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT / 'tests')]
import map_pieces as mp  # noqa: E402
import map_place_test as mpt  # noqa: E402

B = mpt.B
POS = (40000.5, -80.0, -3000.25)
ATTRS = [(0, 12), (28, 4), (5, 8), (17, 4), (29, 4)]   # the template's vertex: a layout of its own order


def group():
    """The place test's chunk, its first mesh on vertex buffer 1 and index buffer 1 and drawn in the depth pass too."""
    d = bytearray(mpt.group_chunk())
    struct.pack_into('<2I', d, mpt.MESHES + 8, 1, 1)
    struct.pack_into('<I', d, mpt.MESHES + 40, 1)
    return bytes(d)


def vertex_data(attrs=ATTRS, stride=None):
    """A vertex data chunk of two vertex and two index buffers; buffer 1's layout is attrs."""
    d = bytearray(48 + 48 + 24)
    struct.pack_into('<4I', d, 0, 48, 2, 96, 2)
    at = len(d)
    for a in attrs:
        d += struct.pack('<2H', *a)
    for k in range(2):
        struct.pack_into('<6I', d, 48 + 24 * k, 0, 3, sum(s for _, s in attrs) if stride is None else stride, at,
                         len(attrs), 0x77)
        struct.pack_into('<3I', d, 96 + 12 * k, 0, 3, 0x55)
    return bytes(d)


def tile(at, n, cell=10.0, seed=0):
    """(origin, vertices, indices) of an n x n patch of bumpy ground."""
    r = random.Random(seed)
    v = b''.join(struct.pack('<5f8b', i * cell, r.uniform(-5, 20), j * cell, i / 4, j / 4, r.randint(-90, 90), 127, 3, 0,
                             127, 0, 1, 127) for j in range(n) for i in range(n))
    ix = []
    for j in range(n - 1):
        for i in range(n - 1):
            a = j * n + i
            ix += [a, a + n, a + 1, a + 1, a + n, a + n + 1]
    return at, v, struct.pack('<%dH' % len(ix), *ix)


def ground(nt=13, n=5, draw=8000.0):
    return mp.write_ground([tile((300.0 * (k % 4), 1.5 * k, 300.0 * (k // 4)), n, seed=k) for k in range(nt)], draw)


def put(data, at, fmt, *v):
    d = bytearray(data)
    struct.pack_into(fmt, d, at, *v)
    return bytes(d)


class MapGroundTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='map_ground_test_'))
        cls.exe = None
        if not mpt.clang():
            return
        exe = cls.tmp / 'map_ground_check.exe'
        rt = ROOT / 'runtime'
        # AddressSanitizer where the toolchain has it (Linux); on Windows the two builds are only compared
        san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g'] if os.name != 'nt' else []
        subprocess.run([mpt.clang(), '-std=gnu11', '-O1', '-Wall', *san, f'-I{rt}', str(ROOT / 'tests/map_ground_check.c'),
                        str(rt / 'map_ground.c'), *([] if os.name == 'nt' else ['-lm']), '-o', str(exe)], check=True)
        cls.exe = exe

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        if not self.exe:
            self.skipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')

    def both(self, g, src=None, svd=None, material=0, pos=POS, vdi=20):
        """Runs C and Python on the same files; (group chunk, vertex data chunks, lo, hi) or the reason, after checking
        that they agree."""
        src, svd = src or group(), svd or vertex_data()
        for old in self.tmp.glob('out*'):
            old.unlink()
        for name, b in (('src', src), ('svd', svd), ('g', g)):
            (self.tmp / name).write_bytes(b)
        r = subprocess.run([str(self.exe)] + [str(self.tmp / x) for x in ('src', 'svd', 'g')] +
                           [str(material), *(repr(p) for p in pos), str(vdi), str(self.tmp / 'out')],
                           capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        pos = tuple(mp.f32(p) for p in pos)
        try:
            mp.read_ground('g', g)
            tmpl = mp.ground_template(src, material)[2]
            d, vds, lo, hi = mp.ground_group(src, svd, g, material, pos, vdi)
        except mp.GroundError as e:
            why = e.args[0][3:] if e.args[0].startswith('g: ') else e.args[0]
            self.assertEqual(r.stdout, 'REFUSED %s\n' % why)
            return why
        got = r.stdout.split()
        self.assertEqual(got[:3], ['OK', str(tmpl), str(len(vds))], r.stdout)
        self.assertEqual([mp.f32(float(x)) for x in got[3:]], list(lo) + list(hi))
        self.assertEqual((self.tmp / 'out').read_bytes(), d)
        for k, v in enumerate(vds):
            self.assertEqual((self.tmp / ('out.%d' % k)).read_bytes(), v, 'vertex data chunk %d' % k)
        return d, vds, lo, hi

    def drawn(self, g, vdi=20, **kw):
        """The ground as built, read back through the group chunk as the game would find it: per tile (position of its
        instance, its vertices [(position, uv, normal, tangent, color)], its triangles)."""
        d, vds, lo, hi = self.both(g, vdi=vdi, **kw)
        U = lambda o, n=1: struct.unpack_from('<%dI' % n, d, o)
        mo, vl, vn = U(12)[0], U(40)[0], U(44)[0]
        ml, mc = U(mo + 24, 2)
        _, props, n_prop, lods, n_lod, n_inst, inst = U(B, 7)[0:1] + (U(B + 8)[0], U(B + 12)[0], U(B + 16)[0], U(B + 12)[0],
                                                                      U(B + 20)[0], U(B + 24)[0])
        self.assertEqual((vn, n_prop, n_lod, U(B + 4)[0]), (mc, mc, mc, mc))
        self.assertEqual(n_inst, mc)
        self.assertNotEqual(struct.unpack_from('<I', kw.get('src') or group(), B + 88)[0], 0)
        self.assertEqual(U(B + 88)[0], 0)                        # the source's condition table is not taken over
        out = []
        for k in range(n_inst):
            r = B + inst + 108 * k
            prop = struct.unpack_from('<H', d, r + 92)[0]
            self.assertEqual(struct.unpack_from('<H', d, r + 102)[0], 0)
            lod, cnt = U(B + props + 8 * prop, 2)
            self.assertEqual(cnt, 1)
            model = U(B + lods + 36 * lod + 32)[0]
            at, count = U(mo + ml + 68 * model, 2)
            self.assertEqual(count, 1)
            mesh = mo + at
            vb, ib = U(mesh + 8, 2)
            depth = U(mesh + 40)[0]
            self.assertEqual(struct.unpack_from('<H', d, mesh + 20)[0], 0)
            v = vds[U(vl + 4 * model)[0] - vdi]
            vo, vc, io, ic = struct.unpack_from('<4I', v)
            self.assertLess(vb, vc)
            self.assertLess(ib, ic)
            self.assertTrue(0 < depth < ic)                      # 0: the mesh casts no shadow
            self.assertEqual(v[io + 12 * depth:io + 12 * depth + 12], v[io + 12 * ib:io + 12 * ib + 12])
            p, nv, stride, ao, an, tail = struct.unpack_from('<6I', v, vo + 24 * vb)
            self.assertEqual((stride, [struct.unpack_from('<2H', v, ao + 4 * q) for q in range(an)], tail), (32, ATTRS, 0x77))
            q, ni, tail = struct.unpack_from('<3I', v, io + 12 * ib)
            self.assertEqual((p % 16, q % 16, tail), (0, 0, 0x55))
            self.assertLessEqual(p + stride * nv, len(v))
            verts = []
            for i in range(nv):
                x, y, z, nor, u0, u1, col, tan = struct.unpack_from('<3f4s2f4s4s', v, p + stride * i)
                verts.append(((x, y, z), (u0, u1), nor, tan, col))
            out.append((struct.unpack_from('<3f', d, r + 48), verts, v[q:q + 2 * ni]))
        return d, vds, out

    def test_tiles_read_back(self):
        tiles = [tile((300.0 * k, -2.0 * k, 50.0), 4 + k, seed=k) for k in range(6)]
        _, vds, got = self.drawn(mp.write_ground(tiles, 8000.0))
        self.assertEqual(len(vds), 1)
        self.assertEqual(len(got), 6)
        for (at, v, ix), (pos, verts, tri) in zip(tiles, got):
            self.assertEqual(pos, tuple(mp.f32(mp.f32(p) + a) for p, a in zip(POS, at)))
            self.assertEqual(tri, ix)
            want = [struct.unpack_from('<5f4s4s', v, 28 * i) for i in range(len(v) // 28)]
            self.assertEqual([(*p, *uv, n, t) for p, uv, n, t, _ in verts], want)
            self.assertEqual({c for *_, c in verts}, {b'\xff' * 4})

    def test_one_tile(self):
        # one tile, and one tile alone in its vertex data chunk
        _, vds, got = self.drawn(ground(nt=1))
        self.assertEqual((len(vds), len(got)), (1, 1))
        big = [tile((2000.0 * k, 0.0, 0.0), 104, cell=8.0, seed=k) for k in range(8)]
        g = mp.write_ground(big, 3000.0)
        count = mp.ground_chunks(mp.read_ground('g', g)[1])[0][1]
        _, vds, got = self.drawn(mp.write_ground(big[:count + 1], 3000.0))
        self.assertEqual((len(vds), len(got)), (2, count + 1))

    def test_materials(self):
        src = group()
        self.assertEqual(mp.ground_materials(src, lambda v: vertex_data())[:1], [0])
        self.assertEqual(mp.ground_materials(src, lambda v: vertex_data(ATTRS + [(6, 8)])), [])
        self.assertEqual(mp.ground_materials(src, lambda v: None), [])

    def test_tree_and_boxes(self):
        g = ground(nt=70, draw=5000.0)
        d, vds, lo, hi = self.both(g)
        total, at, top = struct.unpack_from('<3I', d, B + 36)
        self.assertLessEqual(top, 4)                     # as a placed group (many top nodes crashed the game)
        nodes = [struct.unpack_from('<5f3I', d, B + at + 32 * k) for k in range(total)]
        leaves = [n for n in nodes if n[7] >> 16]
        self.assertEqual(len(leaves), 70)
        for x, y, z, r, dv, *_ in leaves:
            self.assertAlmostEqual(dv, (5000.0 + r) ** 2, delta=dv * 1e-6)
        st = struct.unpack_from('<I', d, B + 76)[0]
        la, na, lb, nb, c, nc, _ = struct.unpack_from('<7I', d, B + st)
        self.assertEqual((na, nc), (len(vds), len(vds)))
        box = struct.unpack_from('<6f', d, B + c)
        for q in range(3):
            self.assertLess(abs(box[q] - box[3 + q] - (lo[q] - 5000.0)), 0.1)
            self.assertLess(abs(box[q] + box[3 + q] - (hi[q] + 5000.0)), 0.1)
        self.assertEqual(list(struct.unpack_from('<%dH' % nb, d, B + lb)), [9])   # material 0's one texture

    def test_vertex_data_splits(self):
        # six tiles near the index limit, then small ones: several chunks, the last shared
        g = mp.write_ground([tile((2000.0 * k, 0.0, 0.0), 104 if k < 6 else 6, cell=8.0, seed=k) for k in range(9)], 3000.0)
        d, vds, got = self.drawn(g)
        self.assertEqual(len(got), 9)
        chunks = mp.ground_chunks(mp.read_ground('g', g)[1])
        self.assertGreater(len(chunks), 1)
        self.assertEqual(len(chunks), len(vds))
        self.assertEqual([c[0] for c in chunks], [sum(n for _, n in chunks[:k]) for k in range(len(chunks))])
        self.assertEqual(sum(n for _, n in chunks), 9)
        for v in vds:
            self.assertLessEqual(len(v), mp.GROUND_CHUNK + 3 * 4096)
        st = struct.unpack_from('<I', d, B + 76)[0]
        la, na, _, _, c, nc, _ = struct.unpack_from('<7I', d, B + st)
        self.assertEqual(struct.unpack_from('<%dH' % na, d, B + la), tuple(range(20, 20 + len(vds))))
        for k in range(nc):                                      # each box streams its own chunk
            ia, _, w = struct.unpack_from('<3I', d, B + c + 44 * k + 28)
            self.assertEqual((struct.unpack_from('<H', d, B + ia)[0], w >> 16), (k, 1))

    def test_refused_files(self):
        g = ground(nt=3)
        t1 = 16 + 24                                             # tile 1's record
        nv = 25
        vat, iat = 16 + 72, 16 + 72 + 28 * 3 * nv
        nan = float('nan')
        for data, why in [
                (b'', 'not a ground file'), (b'XGRD', 'not a ground file'), (b'XGRE' + g[4:], 'not a ground file'),
                (put(g, 4, '<I', 2), 'ground format version 2; this build reads version 1'),
                (put(g, 8, '<I', 0), 'its tile count or draw distance is out of range'),
                (put(g, 8, '<I', 5000), 'its tile count or draw distance is out of range'),
                (put(g, 8, '<I', 4000), 'its tile count or draw distance is out of range'),
                (put(g, 12, '<f', nan), 'its tile count or draw distance is out of range'),
                (put(g, 12, '<f', 1.0), 'its tile count or draw distance is out of range'),
                (put(g, 12, '<f', 1e9), 'its tile count or draw distance is out of range'),
                (put(g, t1, '<f', nan), 'tile 1: a number out of range'),
                (put(g, t1 + 4, '<f', 2e6), 'tile 1: a number out of range'),
                (put(g, t1 + 12, '<I', 2), 'tile 1: a number out of range'),
                (put(g, t1 + 12, '<I', 0x10000), 'tile 1: a number out of range'),
                (put(g, t1 + 16, '<I', 0xffffffff), 'tile 1: a number out of range'),
                (put(g, t1 + 16, '<I', 0x10002), 'tile 1: a number out of range'),
                (put(g, t1 + 16, '<I', 97), 'tile 1: a number out of range'),
                (put(g, t1 + 20, '<I', 1), 'tile 1: a number out of range'),
                (g[:-2], "its counts don't add up to its length"), (g + b'\0\0', "its counts don't add up to its length"),
                (put(g, t1 + 12, '<I', nv + 1), "its counts don't add up to its length"),
                (put(g, vat + 28 * nv + 4, '<f', nan), 'tile 1: a vertex out of range'),
                (put(g, vat + 28 * nv + 16, '<f', -1e6), 'tile 1: a vertex out of range'),
                (put(g, iat + 2 * 96 + 6, '<H', nv), 'tile 1: a triangle names a vertex it does not have')]:
            self.assertEqual(self.both(data), why)

    def test_too_much_vertex_data(self):
        # 109 tiles of the most vertices: 191 MB as a file, past the limit as built at 32 bytes a vertex
        nt, nv = 109, mp.GROUND_MAX_VERTS
        g = b'XGRD' + struct.pack('<IIf', 1, nt, 8000.0) + struct.pack('<3f3I', 0, 0, 0, nv, 3, 0) * nt + bytes(
            28 * nt * nv + 6 * nt)
        self.assertLess(len(g), mp.GROUND_MAX_DATA)
        self.assertEqual(self.both(g), 'its vertex data would pass 192 MB')
        self.assertEqual(self.both(g + bytes(mp.GROUND_MAX_DATA + 1 - len(g))), 'over 192 MB')

    def test_endless_mesh_lists(self):
        # a chunk whose 4,096 models all list the same 4,096 meshes, none of them in the material: refused, not scanned
        src = bytearray(group())
        mo, vl = struct.unpack_from('<I', src, 12)[0], len(src) + -len(src) % 16
        src += bytes(vl - len(src)) + bytes(4 * 4096)
        struct.pack_into('<2I', src, 40, vl, 4096)
        meshes = len(src)
        src += (bytes(20) + struct.pack('<H', 2) + bytes(42)) * 4096
        models = len(src)
        src += (struct.pack('<2I', meshes - mo, 4096) + bytes(60)) * 4096
        struct.pack_into('<2I', src, mo + 24, models - mo, 4096)
        self.assertEqual(self.both(ground(nt=1), src=bytes(src)), "a prop group chunk this build doesn't read")

    def test_refused_templates(self):
        g = ground(nt=2)
        self.assertEqual(self.both(g, material=3), 'the group has no material 3')
        src = bytearray(group())
        for k in range(3):                                       # every mesh on material 2
            struct.pack_into('<H', src, mpt.MESHES + 64 * k + 20, 2)
        self.assertEqual(self.both(g, src=bytes(src)), 'no model of the group uses material 0')
        odd = "vertex data this build doesn't read"
        more = "material 0's vertices hold more than a ground file does (attribute %d)"
        for svd, why in [(b'\0' * 20, odd), (b'\0' * 200, odd), (vertex_data(stride=36), odd),
                         (vertex_data([(5, 8)]), odd), (vertex_data(ATTRS + [(6, 8)]), more % 6),
                         (vertex_data([(0, 16)]), more % 0), (vertex_data([(0, 12), (0, 12)]), more % 0)]:
            self.assertEqual(self.both(g, svd=svd), why)
        self.assertEqual(self.both(g, vdi=0xffff), 'its vertex data passes entry 65534 of the map')
        self.assertIsInstance(self.both(g, vdi=0xfffe), tuple)
        self.assertEqual(self.both(g, src=b'\0' * 20), 'not a prop group chunk')

    def test_hostile_chunks(self):
        # random words of the source group and of its vertex data overwritten: both twins say the same, whatever it is
        g = ground(nt=2, n=3)
        r, src, svd = random.Random(7), group(), vertex_data()
        refused = 0
        for _ in range(250):
            s, v = bytearray(src), bytearray(svd)
            for _ in range(r.randint(1, 3)):
                b = s if r.random() < 0.7 else v
                at = r.randrange(len(b) // 4) * 4
                struct.pack_into('<I', b, at, r.choice([0, 1, 0xffff, 0x7fffffff, 0xffffffff, 0x80000000, len(b),
                                                        len(b) - 4, r.randrange(len(b))]))
            refused += isinstance(self.both(g, src=bytes(s), svd=bytes(v)), str)
        self.assertGreater(refused, 10)
        self.assertLess(refused, 250)


if __name__ == '__main__':
    unittest.main()
