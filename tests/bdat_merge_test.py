"""runtime/bdat_merge.c on made-up BDAT files, one case per rule of docs/bdat-merge.md: cells and priority, opaque
changes, rows matched by key and renamed keys, row layouts, removed rows put back or not, references, unique keys,
tables without unique keys, files that can't be merged, and the writer's round trip. No game data: the tables are
written here.

    python tests/bdat_merge_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

With XCX_BDAT_FILES=<a.bdat;b.bdat;...> it also checks that the writer rebuilds every table of those files (mods'
copies of bdat/common.bdat, for example) byte for byte. With XCX_BDAT_MERGE_PY=<script> the merge cases run on a
script with tests/bdat_merge_check.c's command line instead (another implementation of the rules, to compare).
"""
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))
from bdat_fixture import Table, write_table, write_file, read_file  # noqa: E402


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


COLS = [(0x11111111, 9), (0x22222222, 1), (0x33333333, 5), (0x44444444, 8), (0x55555555, 7), (0x66666666, 13)]
LOCATIONS = 0xD12FB959   # FLD_Location: its rows are found by their label
REF_COLS = [(0x77777771, 9), (0x77777772, 9), (0x77777773, 1)]   # column 1 refers to rows of table 0 by key


def make_rows(n, seed):
    return [(0x1000 * (seed + 1) + r, r & 0xff, -r, r / 2, b'name%d' % (r % 3) if r % 4 else b'', r * 7)
            for r in range(n)]


def game():
    """0, 1: keyed; 2: keyed, base id 10; 3: keyed, three columns; 4: duplicate keys (matched by row number);
    5: keyed, column 1 refers to table 0's keys."""
    return [Table(0xA0000001, COLS, make_rows(8, 0), debug=True, extra=0x12345678),
            Table(0xA0000002, COLS, make_rows(6, 1), debug=True, extra=0x9abcdef0),
            Table(0xA0000003, [(0x77777777, 9), (0x88888888, 2)], [(0x5000 + r, r) for r in range(5)], base=10,
                  debug=True),
            Table(0xA0000004, COLS[:3], [(0x6000 + r, r, r) for r in range(4)], debug=True),
            Table(0xA0000005, COLS[:3], [(0x6100 + r // 2, r, r) for r in range(6)], debug=True),
            Table(0xA0000006, REF_COLS, [(0x7000 + r, 0x1000 + r, r) for r in range(3)], debug=True)]


def mod_of(tables):
    """A mod tool's copy: the same tables without the debug block and with the kept word cleared."""
    out = []
    for t in tables:
        c = t.copy()
        c.debug, c.extra = False, 0
        out.append(c)
    return out


def edit(t, r, c, v):
    row = list(t.rows[r])
    row[c] = v
    t.rows[r] = tuple(row)


def keys(t):
    return [r[0] for r in t.rows]


def engine():
    """('c', clang), ('py', a script with the same command line), or None."""
    py = os.environ.get('XCX_BDAT_MERGE_PY')
    if py:
        return 'py', py
    return ('c', clang()) if clang() else None




def mm3(d):
    """murmur3 (32 bits, seed 0): bdat-toolset's hash of plain names."""
    c1, c2, h, n, M = 0xcc9e2d51, 0x1b873593, 0, len(d), 0xffffffff
    rot = lambda x, k: ((x << k) | (x >> (32 - k))) & M
    for i in range(0, n - n % 4, 4):
        k = rot(struct.unpack_from('<I', d, i)[0] * c1 & M, 15) * c2 & M
        h = (rot(h ^ k, 13) * 5 + 0xe6546b64) & M
    k = 0
    for j, b in enumerate(d[n - n % 4:]):
        k |= b << (8 * j)
    if n % 4:
        h ^= rot(k * c1 & M, 15) * c2 & M
    h ^= n
    h ^= h >> 16
    h = h * 0x85ebca6b & M
    h ^= h >> 13
    h = h * 0xc2b2ae35 & M
    return h ^ (h >> 16)


PLAIN = {mm3(s.encode()): s for s in ('Id', 'Count', 'FirstRow', 'T0')}   # made-up names and their hashes


def named(tables):
    """The made-up game with table 0, its first two columns and its first row's key named by PLAIN's hashes."""
    t = tables[0]
    t.name = mm3(b'T0')
    t.cols = [(mm3(b'Id'), t.cols[0][1]), (mm3(b'Count'), t.cols[1][1])] + t.cols[2:]
    t.rows[0] = (mm3(b'FirstRow'),) + tuple(t.rows[0][1:])
    tables[3].name = mm3(b'DEADBEEF')   # a plain name that is 8 hex digits: not a table's hash, so its murmur3
    return tables


# bdat-toolset names a table known only by its hash with the 8 hex digits, no brackets (toolset/src/convert/schema.rs,
# AsFileName for Label); the reader also takes <8 hex digits>.
HASH_STEM = '%08X'


def to_json(t, plain=False):
    """Table t as bdat-toolset writes it with -f json; plain: the names and hash cells PLAIN knows as plain text."""
    import json as _json
    name = lambda h: PLAIN[h] if plain and h in PLAIN else '<%08X>' % h
    cols = [name(h) for h, _ in t.cols]
    rows = []
    for i, r in enumerate(t.rows):
        row = {'$id': t.base + i}
        for n, (_, ty), v in zip(cols, t.cols, r):
            row[n] = name(v) if ty == 9 else v.decode('utf-8') if ty in (7, 11) else v
        rows.append(row)
    return _json.dumps({'schema': [{'name': n, 'type': ty} for n, (_, ty) in zip(cols, t.cols)], 'rows': rows},
                       indent=2)


@unittest.skipUnless(engine(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class BdatMerge(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)
        kind, path = engine()
        if kind == 'py':
            cls.cmd = [sys.executable, path]
            return
        exe = cls.dir / ('bdat_merge_check' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        subprocess.run([path, '-O1', '-Wall', '-Werror', f'-I{rt}', str(ROOT / 'tests/bdat_merge_check.c'),
                        str(rt / 'bdat_merge.c'), str(rt / 'gimk_merge.c'), '-o', str(exe)], check=True)
        cls.cmd = [str(exe)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def put(self, name, data):
        p = self.dir / name
        p.write_bytes(data)
        return str(p)

    def merge(self, base, *mods, expect=0):
        """mods: (name, tables or bytes) highest priority first. Returns (tables, notes, summary)."""
        args = self.cmd + ['merge', self.put('game.bdat', write_file(base)), str(self.dir / 'out.bdat')]
        for name, tables in mods:
            data = tables if isinstance(tables, bytes) else write_file(tables)
            args.append('%s=%s' % (name, self.put(name + '.bdat', data)))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, expect, r.stdout + r.stderr)
        lines = r.stdout.splitlines()
        notes = [x[5:] for x in lines if x.startswith('note ')]
        if expect:
            return None, notes, lines
        summary = dict(kv.split('=', 1) for kv in next(x for x in lines if x.startswith('summary ')).split()[1:])
        summary = {k: v if k == 'file' else int(v) for k, v in summary.items()}
        return read_file((self.dir / 'out.bdat').read_bytes()), notes, summary

    def has(self, notes, *parts):
        self.assertTrue(any(all(p in n for p in parts) for n in notes), '%s not in %s' % (parts, notes))

    # ---- the writer

    def test_round_trip(self):
        if self.cmd[0] == sys.executable:
            self.skipTest('the C writer only')
        tables = mod_of(game())
        edit(tables[0], 2, 4, b'')
        path = self.put('rt.bdat', write_file(tables))
        out = subprocess.run(self.cmd + ['rewrite', path], capture_output=True, text=True, check=True).stdout
        self.assertEqual(out.split()[-1], '0')

    def test_real_files_round_trip(self):
        files = [f for f in os.environ.get('XCX_BDAT_FILES', '').split(';') if f]
        if not files or self.cmd[0] == sys.executable:
            self.skipTest('XCX_BDAT_FILES not set (the C writer only)')
        out = subprocess.run(self.cmd + ['rewrite', *files], capture_output=True, text=True, check=True).stdout
        for line in out.splitlines():
            self.assertTrue(line.endswith(' 0'), line)

    # ---- cells and whole tables

    def test_cells_merge_and_the_top_mod_wins_a_clash(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 1, 2, 100)            # both set table 0 row 1 column 2
        edit(b[0], 1, 2, 200)
        edit(b[0], 2, 3, 9.5)            # only B
        edit(a[0], 3, 4, b'from a')      # only A, a string
        edit(b[0], 4, 4, b'name1')       # B reuses a string that is already there
        edit(b[0], 5, 1, 9)              # both set the same value: no clash
        edit(a[0], 5, 1, 9)
        for order, winner in (((('a', a), ('b', b)), 100), ((('b', b), ('a', a)), 200)):
            out, notes, s = self.merge(g, *order)
            t = out[0]
            self.assertEqual(t.rows[1][2], winner)
            self.assertEqual((t.rows[2][3], t.rows[3][4], t.rows[4][4], t.rows[5][1]), (9.5, b'from a', b'name1', 9))
            self.assertEqual(t.rows[6], g[0].rows[6])
            self.assertEqual((s['changed'], s['merged'], s['priority'], s['leftout'], s['caveat']), (1, 1, 1, 0, 0))
            self.has(notes, 'priority', "column 2: %s's value, not %s's" % (order[0][0], order[1][0]))
            self.assertEqual([x.rows for x in out[1:]], [x.rows for x in g[1:]])

    def test_many_mods_merge_and_the_order_holds(self):
        # up to 256 mods: every one's own cell and its own added row are in, and the top one wins the cell all set
        for n in (32, 33, 64, 65, 256):
            with self.subTest(mods=n):
                g = game()
                g[0].rows = make_rows(300, 0)
                mods = []
                for k in range(n):
                    m = mod_of(g)
                    edit(m[0], k, 2, 1000 + k)            # its own row's column
                    edit(m[0], 299, 5, 5000 + k)          # a cell every mod sets, each to another value
                    m[0].rows.append((0x90000 + k, 1, 1, 1.0, b'new', k))
                    mods.append(('m%03d' % k, m))
                out, notes, s = self.merge(g, *mods)
                t = out[0]
                self.assertEqual([t.rows[k][2] for k in range(n)], [1000 + k for k in range(n)])
                self.assertEqual(t.rows[299][5], 5000)
                self.assertEqual([(r[0], r[5]) for r in t.rows[300:]], [(0x90000 + k, k) for k in range(n)])
                self.assertEqual(s['merged'], 1)

    def test_the_last_of_256_mods_alone_changes_a_table(self):
        g = game()
        last = mod_of(g)
        edit(last[1], 3, 2, 77)
        last[1].rows.append((0x90001, 1, 1, 1.0, b'last', 5))
        out, _, _ = self.merge(g, *[('m%03d' % k, mod_of(g)) for k in range(255)], ('m255', last))
        self.assertEqual((out[1].rows[3][2], out[1].rows[-1][0], out[1].rows[-1][4]), (77, 0x90001, b'last'))

    def test_more_than_256_mods_are_refused(self):
        g = game()
        self.merge(g, *[('m%03d' % k, mod_of(g)) for k in range(257)], expect=2)

    def test_three_mods_on_one_value_name_the_winner(self):
        g = game()
        a, b, c = mod_of(g), mod_of(g), mod_of(g)
        edit(a[0], 1, 1, 101)
        edit(b[0], 1, 1, 102)
        edit(c[0], 1, 1, 103)
        out, notes, _ = self.merge(g, ('a', a), ('b', b), ('c', c))
        self.assertEqual(out[0].rows[1][1], 101)
        self.has(notes, "a's value, not b's")
        self.has(notes, "a's value, not c's")

    def overlaps(self, notes):
        """The overlap lines as {(lower, higher, table): (same, differ, higher's fingerprint, lower's)}; the column of
        those that name one (every value set differently is in it) into self.cols."""
        got, self.cols = {}, {}
        for n in notes:
            if not n.startswith('overlap: '):
                continue
            lo, rest = n[9:].split(': with ', 1)
            hi, rest = rest.split(': table ', 1)
            table, rest = rest.split(': ', 1)
            same, differ, fps, *col = rest.split(', ')
            fhi, flo = fps.split()
            got[(lo, hi, table)] = (int(same.split()[0]), int(differ.split()[0]), fhi, flo)
            if col:
                self.assertEqual(col[0][:7], 'column ')
                self.cols[(lo, hi, table)] = int(col[0][7:], 16)
        return got

    def test_overlaps_count_values_set_alike_and_differently(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 1, 2, 100)            # set differently
        edit(b[0], 1, 2, 200)
        edit(a[0], 5, 1, 9)              # set alike, twice
        edit(b[0], 5, 1, 9)
        edit(a[0], 6, 1, 4)
        edit(b[0], 6, 1, 4)
        edit(b[0], 2, 3, 9.5)            # only b: no overlap
        edit(a[1], 0, 1, 7)              # table 1: alike only
        edit(b[1], 0, 1, 7)
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        o = self.overlaps(notes)
        t0, t1 = '%08X' % g[0].name, '%08X' % g[1].name
        self.assertEqual(sorted(o), [('b', 'a', t0), ('b', 'a', t1)])
        self.assertEqual(o[('b', 'a', t0)][:2], (2, 1))
        self.assertEqual(o[('b', 'a', t1)][:2], (1, 0))
        # every value set differently is in column 2: the line names it; alike only: no column
        self.assertEqual(self.cols, {('b', 'a', t0): g[0].cols[2][0]})
        self.assertEqual(o[('b', 'a', t1)][2], o[('b', 'a', t1)][3])   # alike: one fingerprint
        self.assertNotEqual(o[('b', 'a', t0)][2], o[('b', 'a', t0)][3])
        self.assertEqual((s['priority'], s['leftout'], s['caveat']), (1, 0, 0))   # overlaps are no events
        # a value of either mod changes there: its fingerprint changes, the other's stays
        edit(b[0], 1, 2, 300)
        _, notes2, _ = self.merge(g, ('a', a), ('b', b))
        o2 = self.overlaps(notes2)
        self.assertEqual(o2[('b', 'a', t0)][2], o[('b', 'a', t0)][2])
        self.assertNotEqual(o2[('b', 'a', t0)][3], o[('b', 'a', t0)][3])
        # a change elsewhere in the table leaves both alone
        edit(b[0], 3, 1, 5)
        _, notes3, _ = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(self.overlaps(notes3)[('b', 'a', t0)], o2[('b', 'a', t0)])
        # the other order: b is above, and the pair turns round
        _, notes4, _ = self.merge(g, ('b', b), ('a', a))
        self.assertEqual(sorted(self.overlaps(notes4)), [('a', 'b', t0), ('a', 'b', t1)])
        # values set differently in two columns: no column
        edit(a[0], 3, 3, 7.5)
        edit(b[0], 3, 3, 8.5)
        _, notes5, _ = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(self.overlaps(notes5)[('b', 'a', t0)][1], 2)
        self.assertEqual(self.cols, {})

    def test_overlaps_of_three_mods_pair_each_with_the_winner(self):
        g = game()
        a, b, c = mod_of(g), mod_of(g), mod_of(g)
        edit(a[0], 1, 1, 101)
        edit(b[0], 1, 1, 102)
        edit(c[0], 1, 1, 103)
        _, notes, _ = self.merge(g, ('a', a), ('b', b), ('c', c))
        t0 = '%08X' % g[0].name
        self.assertEqual(sorted(self.overlaps(notes)), [('b', 'a', t0), ('c', 'a', t0)])
        self.has(notes, "a's value, not b's")
        self.has(notes, "a's value, not c's")
        for lower in (('b', b), ('c', c)):                          # each pair says what the two say alone
            for pair, line in self.overlaps(self.merge(g, ('a', a), lower)[1]).items():
                self.assertEqual(self.overlaps(notes)[pair], line)
        # a removed row: with who removes it, or, where it is kept, with who changes it
        g = self.with_blanks()
        rem = [('T0', self.patch('{"$id": 3, "$remove": true}'))]
        e, f = mod_of(g), mod_of(g)
        edit(e[0], 2, 1, 33)
        edit(f[0], 2, 1, 34)
        E, F, R, S = ('e', e, []), ('f', f, []), ('r', None, rem), ('s', None, rem)
        for order, want in (((R, E, F), [('e', 'r'), ('f', 'r')]), ((R, S, E), [('e', 'r'), ('s', 'r')]),
                            ((E, R, F), [('f', 'e'), ('r', 'e')]), ((E, F, R), [('f', 'e'), ('r', 'e')]),
                            ((E, R, S), [('r', 'e'), ('s', 'e')])):
            with self.subTest([m[0] for m in order]):
                _, notes, _ = self.merge_json(g, *order)
                self.assertEqual(sorted(p[:2] for p in self.overlaps(notes)), want)

    def test_more_pairs_than_are_kept_are_said(self):
        g = game()
        mods = [(f'm{i:02}', mod_of(g)) for i in range(67)]
        for i, (_, m) in enumerate(mods):
            edit(m[0], 1, 1, 100 + i)
        _, notes, _ = self.merge(g, *mods)
        self.has(notes, 'overlap: table', 'more than 64 pairs of mods')
        _, notes, _ = self.merge(g, *mods[:65])
        self.assertEqual(len(self.overlaps(notes)), 64)   # all of them

    def test_tables_keep_their_bytes(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[1], 0, 1, 7)
        b[2].rows.append((0x5555, 5))    # one mod only: its own table is used
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        got = (self.dir / 'out.bdat').read_bytes()
        self.assertEqual((s['changed'], s['merged']), (2, 0))
        self.assertEqual((out[1].rows, out[2].rows), (a[1].rows, b[2].rows))
        for t in (g[0], g[3], a[1], b[2]):   # unchanged tables are the game's bytes, debug block included
            self.assertIn(write_table(t), got)
        self.assertNotIn(write_table(g[1]), got)

    def test_opaque_changes(self):
        for top in ('a', 'b'):
            with self.subTest(top=top):
                g = game()
                a, b = mod_of(g), mod_of(g)
                edit(a[1], 2, 2, 77)
                b[1].cols = b[1].cols + [(0x0BADC01A, 1)]        # B adds a column
                b[1].rows = [r + (3,) for r in b[1].rows]
                order = (('a', a), ('b', b)) if top == 'a' else (('b', b), ('a', a))
                out, notes, s = self.merge(g, *order)
                if top == 'b':
                    self.assertEqual((out[1].cols, out[1].rows), (b[1].cols, b[1].rows))
                    self.assertEqual(s['whole'], 1)
                    self.has(notes, 'left out: a:', "b's whole table is (other columns)")
                else:
                    self.assertEqual((out[1].cols, out[1].rows), (a[1].cols, a[1].rows))
                    self.has(notes, 'left out: b:', 'other columns')
                self.assertEqual(s['leftout'], 1)

    # ---- rows

    def test_rows_added_by_several_mods(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 0, 1, 50)
        b[0].rows += [(0x9001, 1, 2, 3.0, b'new row', 4), (0x9002, 5, 6, 7.0, b'', 8)]
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(out[0].rows, a[0].rows + b[0].rows[-2:])
        self.assertEqual(s['merged'], 1)
        a[0].rows += [b[0].rows[-2]]                          # the same row from both: kept once, silently
        a[0].rows += [(0x9002, 9, 9, 9.0, b'a', 9)]           # the same key, other cells: the higher mod's
        a[0].rows += [(0x9003, 0, 0, 0.0, b'', 0)]            # another key: kept too
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(out[0].rows, a[0].rows)
        self.assertEqual((s['priority'], s['leftout']), (1, 0))
        self.has(notes, 'priority', "added row (key 00009002): a's, not b's")

    def test_a_renamed_key_is_the_same_row(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 3, 0, 0xdeadbeef)     # A renames row 3; its other cells stay
        edit(b[0], 3, 2, 99)             # B edits row 3 under its old key
        b[0].rows.insert(0, (0x9000, 0, 0, 0.0, b'', 0))     # and adds a row at the top, so the match is by key
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        t = out[0]
        k = keys(t).index(0xdeadbeef)
        self.assertEqual(t.rows[k][2], 99)
        self.assertNotIn(0x1003, keys(t))
        self.assertEqual(len(t.rows), 9)

    # ---- what a whole table lacks (docs/bdat-merge.md, "What a whole table lacks")

    def lacks(self, base, *files):
        """The numbers bdat_merge_lacks gives for one mod: tables or bytes, or (stem, JSON text)."""
        args = self.cmd + ['lacks', self.put('game.bdat', write_file(base)), '-']
        for f in files:
            if isinstance(f, tuple):
                args.append('m=' + self.put(f[0] + '.json', f[1].encode('utf-8')))
            else:
                args.append('m=' + self.put('m.bdat', f if isinstance(f, bytes) else write_file(f)))
        r = subprocess.run(args, capture_output=True, text=True)
        if r.returncode:
            self.assertEqual(r.returncode, 2, r.stdout + r.stderr)
            return None
        return {k: int(v) for k, v in (x.split('=') for x in r.stdout.split()[1:])}

    def nothing_lost(self, notes):
        self.assertFalse([n for n in notes if n.startswith(('left out', 'caveat'))], notes)

    def test_rows_lacking_in_the_middle(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        del b[0].rows[3]                 # B's table is older: it lacks row 3
        edit(b[0], 5, 2, 66)             # its own row 5, the game's row 6
        edit(a[0], 5, 1, 55)             # A edits a row after it, by key
        edit(a[0], 3, 1, 33)             # and the row B lacks
        for order in ((('a', a), ('b', b)), (('b', b), ('a', a))):
            out, notes, s = self.merge(g, *order)
            t = out[0]
            self.assertEqual(keys(t), keys(g[0]))
            self.assertEqual((t.rows[3][1], t.rows[5][1], t.rows[6][2]), (33, 55, 66))
            self.nothing_lost(notes)
            self.has(notes, 'kept: b: table A0000001', "1 of the game's 8 rows (row 4 (key 00001003))")

    def test_rows_lacking_with_one_mod_only(self):
        g = game()
        b = mod_of(g)
        del b[0].rows[6:]
        del b[1].rows[1:3]
        edit(b[1], 1, 1, 77)             # the game's row 3
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(s['file'], 'copied:b')
        self.assertEqual(out[0].rows, g[0].rows)
        self.assertEqual(keys(out[1]), keys(g[1]))
        self.assertEqual([r[1] for r in out[1].rows], [r[1] if i != 3 else 77 for i, r in enumerate(g[1].rows)])
        self.nothing_lost(notes)
        self.assertEqual(self.lacks(g, b), dict(rows=4, tables=2, whole=0, columns=0, lost=0, old=0,
                                                of=sum(len(t.rows) for t in g)))
        self.assertEqual(self.lacks(g, mod_of(g))['rows'], 0)

    def test_two_old_tables_in_both_orders(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        del a[0].rows[2]
        del b[0].rows[4]
        edit(a[0], 0, 1, 11)
        edit(b[0], 1, 1, 22)
        for order in ((('a', a), ('b', b)), (('b', b), ('a', a))):
            out, notes, s = self.merge(g, *order)
            self.assertEqual(keys(out[0]), keys(g[0]))
            self.assertEqual((out[0].rows[0][1], out[0].rows[1][1]), (11, 22))
            self.nothing_lost(notes)

    def test_rows_added_where_rows_are_lacking_go_to_the_end(self):
        g = game()
        b = mod_of(g)
        del b[0].rows[6:]                # older by two rows, with one of its own at their numbers
        b[0].rows.append((0x9009, 1, 1, 1.0, b'b', 1))
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), keys(g[0]) + [0x9009])
        self.has(notes, 'caveat: b: table A0000001: 1 of the rows it adds comes after', 'row 9 is its row 7')
        self.assertEqual(s['leftout'], 0)

    def test_a_renamed_key_is_not_a_lacking_row(self):
        g = game()
        b = mod_of(g)
        edit(b[0], 3, 0, 0xABCD)
        self.assertEqual(self.lacks(g, b)['rows'], 0)
        del b[0].rows[6]                 # and beside a row that is lacking
        self.assertEqual(self.lacks(g, b)['rows'], 1)
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), keys(g[0])[:3] + [0xABCD] + keys(g[0])[4:])

    def test_lacking_rows_keep_their_numbers_in_a_mods_own_order(self):
        g = game()
        b = mod_of(g)
        b[0].rows[1], b[0].rows[6] = b[0].rows[6], b[0].rows[1]
        del b[0].rows[4]
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), [0x1000, 0x1006, 0x1002, 0x1003, 0x1004, 0x1005, 0x1001, 0x1007])
        self.nothing_lost(notes)

    def test_lacking_rows_without_unique_keys(self):
        g = game()
        b = mod_of(g)
        del b[4].rows[4:]                # keys twice: known by what is in them
        edit(b[4], 0, 2, 9)
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(out[4].rows, [(0x6100, 0, 9)] + g[4].rows[1:])
        g[3].cols = [(0x11111111, 3)] + g[3].cols[1:]    # no keys at all: by number
        b = mod_of(g)
        del b[3].rows[1]
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(out[3].rows, g[3].rows[:1] + g[3].rows[2:] + g[3].rows[3:])
        self.assertEqual(self.lacks(g, b)['rows'], 1)

    def test_a_column_name_twice(self):
        # game A (key), B (number); mod A, B, B as text, and a row the game lacks before one the mod lacks: the text
        # column must never be read from the game's numbers
        def tables(cols, rows):
            g = game()
            g[1].cols, g[1].rows = cols, rows
            return g
        two = [(0x11111111, 9), (0x22222222, 3)]
        g = tables(two, [(0x2000 + r, 0x7FFFFFF0 + r) for r in range(4)])
        b = mod_of(tables(two + [(0x22222222, 7)], [(0x2000, 1, b'x'), (0x9009, 2, b'own'), (0x2002, 3, b'y'), (0x2003, 4, b'')]))
        for extra in ([], [(0x0BADC01A, 1)]):      # and with a column of its own beside it
            b[1].cols = b[1].cols[:3] + extra
            b[1].rows = [r[:3] + (0,) * len(extra) for r in b[1].rows]
            out, notes, s = self.merge(g, ('b', b))
            self.assertEqual(out[1].rows, b[1].rows)
            self.has(notes, 'left out: b: table A0000002: its whole table is used without', 'a column is in it twice')
            self.assertGreater(self.lacks(g, b)['lost'], 0)
        # both have the same columns, one of them twice: each is itself
        g = tables(two + [(0x22222222, 7)], [(0x2000 + r, 0x7FFFFFF0 + r, b'text %d' % r) for r in range(4)])
        b = mod_of(g)
        del b[1].rows[1]
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(out[1].rows, g[1].rows)

    def test_rows_added_in_a_table_that_lacks_any_go_to_the_end(self):
        g = game()
        b = mod_of(g)
        del b[0].rows[2]
        b[0].rows.insert(1, (0x9009, 1, 1, 1.0, b'b', 1))      # between two rows both have, not where one is lacking
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), keys(g[0]) + [0x9009])
        self.has(notes, 'caveat: b: table A0000001: 1 of the rows it adds comes after', 'row 9 is its row 2')
        b[0].rows[4], b[0].rows[5] = b[0].rows[5], b[0].rows[4]      # and in an order of its own
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), [0x1000, 0x1001, 0x1002, 0x1003, 0x1005, 0x1004, 0x1006, 0x1007, 0x9009])
        b = mod_of(g)      # nothing lacking: its layout is its own
        b[0].rows.insert(1, (0x9009, 1, 1, 1.0, b'b', 1))
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), [0x1000, 0x9009] + keys(g[0])[1:])

    def test_a_copied_row_at_the_number_of_the_games_last_is_no_renamed_one(self):
        g = game()
        b = mod_of(g)
        b[0].rows[7] = (0x9009, 99) + b[0].rows[7][2:]      # made before the game had row 8: a changed copy of a row like it
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(out[0].rows, g[0].rows + [b[0].rows[7]])
        self.has(notes, 'kept: b: table A0000001', "1 of the game's 8 rows (row 8")
        self.assertEqual(self.lacks(g, b)['rows'], 1)
        b[0].rows[7] = (0x9009,) + g[0].rows[7][1:]         # all else the same: its key was changed
        self.assertEqual(self.lacks(g, b)['rows'], 0)
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(keys(out[0]), keys(g[0])[:7] + [0x9009])
        b = mod_of(g)
        b[0].rows[4] = (0x9009, 99) + b[0].rows[4][2:]      # and in the middle still, with a cell changed too
        self.assertEqual(self.lacks(g, b)['rows'], 0)

    def test_moved_rows_whose_keys_repeat_are_not_lacking(self):
        g = game()
        k = [0x3001, 0, 0x3002, 0, 0x3003]
        g[0].rows = [(k[r],) + r0[1:] for r, r0 in enumerate(g[0].rows[:5])]
        b = mod_of(g)
        b[0].rows = [b[0].rows[r] for r in (2, 3, 0, 4, 1)]
        self.assertEqual(self.lacks(g, b)['rows'], 0)
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(out[0].rows, b[0].rows)
        del b[0].rows[1]                                    # one of the two is lacking: the one it doesn't have
        self.assertEqual(self.lacks(g, b)['rows'], 1)
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(sorted(out[0].rows), sorted(g[0].rows))
        self.assertEqual(out[0].rows[3], g[0].rows[3])

    def test_columns_lacking(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[1], 2, 5, 77)
        b[1].cols, b[1].rows = b[1].cols[:2] + b[1].cols[3:], [r[:2] + r[3:] for r in b[1].rows]
        edit(b[1], 3, 1, 88)
        del b[1].rows[4]                                 # a row too
        b[1].rows.append((0x9009, 1, 1.0, b'b', 1))      # its own row has nothing in the column it doesn't know
        out, notes, s = self.merge(g, ('b', b), ('a', a))
        self.assertEqual(out[1].cols, g[1].cols)
        want = [list(r) for r in g[1].rows]
        want[2][5], want[3][1] = 77, 88
        self.assertEqual(out[1].rows, [tuple(r) for r in want] + [(0x9009, 1, 0, 1.0, b'b', 1)])
        self.has(notes, 'kept: b: table A0000002', "1 of the game's 6 rows", "and 1 of the game's columns")
        self.assertEqual({k: self.lacks(g, b)[k] for k in ('rows', 'columns', 'lost')}, dict(rows=1, columns=1, lost=0))

    def test_a_column_of_its_own_stays_with_rows_put_back(self):
        g = game()
        b = mod_of(g)
        b[2].cols = b[2].cols + [(0x0BADC01A, 7)]
        b[2].rows = [r + (b'x',) for r in b[2].rows]
        del b[2].rows[1]
        out, notes, s = self.merge(g, ('b', b))
        self.assertEqual(out[2].cols, b[2].cols)
        self.assertEqual(out[2].rows, [r + (b'' if i == 1 else b'x',) for i, r in enumerate(g[2].rows)])

    def test_what_cant_be_put_back_is_said(self):
        for name, change in {
                'another number': lambda t: setattr(t, 'base', t.base + 1),
                'another type': lambda t: (setattr(t, 'cols', t.cols[:1] + [(t.cols[1][0], 3)] + t.cols[2:])),
                'its first column is another one': lambda t: (setattr(t, 'cols', [(0x0BADC01A, 9)] + t.cols[1:])),
                'other columns in their place': lambda t: (setattr(t, 'cols', t.cols[:1] + [(0x0BADC01A, 1)] + t.cols[2:]))}.items():
            with self.subTest(name):
                g = game()
                b = mod_of(g)
                del b[0].rows[2]
                change(b[0])
                out, notes, s = self.merge(g, ('b', b))
                self.assertEqual((out[0].rows, out[0].base), (b[0].rows, b[0].base))
                self.has(notes, 'left out: b: table A0000001: its whole table is used without', name)
                x = self.lacks(g, b)
                self.assertEqual(x['lost'], x['rows'] + x['columns'])
                self.assertGreater(x['lost'], 0)

    def test_tables_lacking_or_in_another_order(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[5], 0, 2, 7)
        edit(b[0], 0, 2, 2)
        for order in ((('a', a), ('b', b[4::-1])), (('b', b[4::-1]), ('a', a))):   # five tables, the last one first
            out, notes, s = self.merge(g, *order)
            self.assertEqual((s['file'], [t.name for t in out]), ('merged', [t.name for t in g]))
            self.assertEqual((out[0].rows[0][2], out[5].rows[0][2]), (2, 7))
            self.has(notes, "kept: b: its whole file lacks 1 of the game's tables (A0000006)")
            self.nothing_lost(notes)
        out, notes, s = self.merge(g, ('b', b[:5]))
        self.assertEqual((s['file'], out[5].rows), ('copied:b', g[5].rows))
        self.assertEqual({k: self.lacks(g, b[:5])[k] for k in ('rows', 'tables', 'whole', 'lost')},
                         dict(rows=0, tables=0, whole=1, lost=0))
        twice = b[:5] + [b[0]]
        out, notes, s = self.merge(g, ('b', twice), ('a', a))      # a list that names a table twice: used whole
        self.assertEqual((s['file'], len(out)), ('whole:b', 6))
        self.has(notes, "left out: b: its whole file is used without 1 of the game's tables")
        self.assertEqual(self.lacks(g, twice)['lost'], 1)

    def old_args(self, tables, version, *which):
        """--old arguments that say tables[i], i in which, are as that version of the game had them."""
        nothing = [Table(t.name, t.cols, [], t.base) for t in tables]
        r = subprocess.run(self.cmd + ['sums', '%d=%s' % (version, self.put('old.bdat', write_file(tables))),
                                       self.put('none.bdat', write_file(nothing))], capture_output=True, text=True, check=True)
        sums = dict(re.findall(r'\{0x(\w+)u, %d, 0x(\w+)ull\}' % version, r.stdout))
        return ['--old=%08X:%d:%s' % (tables[i].name, version, sums['%08X' % tables[i].name]) for i in which]

    @unittest.skipIf(os.environ.get('XCX_BDAT_MERGE_PY'), 'the list of older versions is the C engine\'s')
    def test_tables_of_an_older_version_are_no_change(self):
        g, was = game(), game()
        del was[0].rows[3]                                   # the update added a row, ...
        edit(was[1], 2, 1, 50)                               # corrected a value ...
        was[2].cols, was[2].rows = was[2].cols[:1], [r[:1] for r in was[2].rows]      # ... and added a column
        old = self.old_args(was, 101, 0, 1, 2)
        b = mod_of(was)                                      # written by a mod tool: no debug names, another kept word
        edit(b[3], 1, 1, 77)                                 # its one change
        out, notes, s = self.merge_json(g, ('b', b, []), extra=old)
        self.assertEqual([t.rows for t in out[:3]], [t.rows for t in g[:3]])
        self.assertEqual(out[3].rows, b[3].rows)
        self.assertEqual(notes, ['kept: b: 3 of its tables (A0000001, ...) are as version 1.0.1 of the game had them or an '
                                 "earlier one: the game's own are used"])
        a = mod_of(g)                                        # a lower mod's change to one of them counts, in both orders
        edit(a[1], 2, 1, 9)
        for order in ((('b', b, []), ('a', a, [])), (('a', a, []), ('b', b, []))):
            out, notes, s = self.merge_json(g, *order, extra=old)
            self.assertEqual((out[1].rows, out[3].rows, s['priority'], s['leftout']), (a[1].rows, b[3].rows, '0', '0'))
        edit(b[0], 0, 1, 5)                                  # a table it changed is its change, old values and all
        edit(b[1], 0, 1, 5)
        out, notes, s = self.merge_json(g, ('b', b, []), extra=old)
        self.assertEqual((keys(out[0]), out[0].rows[0][1]), (keys(g[0]), 5))
        self.assertEqual((out[1].rows[0][1], out[1].rows[2][1]), (5, 50))
        self.has(notes, 'kept: b: 1 of its tables (A0000003) is as version 1.0.1 of the game had it')

    @unittest.skipIf(os.environ.get('XCX_BDAT_MERGE_PY'), 'the list of older versions is the C engine\'s')
    def test_what_an_older_versions_table_does_not_stand_for(self):
        g, was, first = game(), game(), game()
        edit(was[1], 2, 1, 50)
        edit(first[1], 2, 1, 40)
        old = self.old_args(first, 100, 1) + self.old_args(was, 101, 1)
        stem = '%08X' % g[1].name                            # a JSON table is given on purpose: used as it is
        out, notes, s = self.merge_json(g, ('b', None, [(stem, to_json(was[1]))]), extra=old)
        self.assertEqual(out[1].rows[2][1], 50)
        # a game that is an older version itself: a newer table than its own is the mod's, an older one isn't
        for mine, theirs, want in ((first, was, 50), (was, first, 50), (was, was, 50), (g, first, g[1].rows[2][1])):
            out, notes, s = self.merge_json(mine, ('b', mod_of(theirs), []), extra=old)
            self.assertEqual(out[1].rows[2][1], want)

    def test_whole_json_tables_lack_rows_too(self):
        g = named(game())
        t = mod_of(g)[0]
        del t.rows[5]
        edit(t, 1, 1, 42)
        for full in (None, mod_of(g)):
            out, notes, s = self.merge_json(g, ('m', full, [('T0', to_json(t))]))
            self.assertEqual(keys(out[0]), keys(g[0]))
            self.assertEqual(out[0].rows[1][1], 42)
            self.has(notes, 'kept: m: table %08X' % mm3(b'T0'))
        self.assertEqual({k: self.lacks(g, ('T0', to_json(t)))[k] for k in ('rows', 'of')}, dict(rows=1, of=8))
        old = mod_of(g)
        del old[0].rows[2:4]             # the JSON table stands in for the file's: only what it lacks counts
        self.assertEqual(self.lacks(g, old, ('T0', to_json(t)))['rows'], 1)
        patch = ('T0', '{"patch": true, "rows": [{"$id": 1, "Count": 3}]}')
        self.assertEqual(self.lacks(g, patch), dict(rows=0, tables=0, whole=0, columns=0, lost=0, of=0, old=0))
        out, notes, s = self.merge_json(g, ('m', old, [patch]))      # a patch on an old whole copy
        self.assertEqual((keys(out[0]), out[0].rows[0][1]), (keys(g[0]), 3))
        self.assertIsNone(self.lacks(g, b'XDAT'))

    # ---- "$remove"

    def with_blanks(self):
        """The made-up game with an empty row between filled ones in table 0 (row 5) and none in table 1."""
        g = named(game())
        g[0].rows[4] = (0x1004, 0, 0, 0.0, b'', 0)
        g[1].name = mm3(b'T1')
        return g

    @staticmethod
    def patch(*rows, more=''):
        return '{"patch": true%s, "rows": [%s]}' % (more, ', '.join(rows))

    GONE = (0, 0, 0.0, b'', 0)

    def test_remove_empties_the_row_and_moves_none(self):
        for row in ('{"$id": 3, "$remove": true}', '{"Id": "<00001002>", "$remove": true}',
                    '{"$id": 3, "Id": "<00001002>", "$remove": true}', '{"$id": 3, "$remove": true}, {"$id": 3, "$remove": true}'):
            with self.subTest(row):
                g = self.with_blanks()
                out, notes, s = self.merge_json(g, ('m', None, [('T0', self.patch(row, '{"$id": 4, "Count": 9}'))]))
                self.assertEqual(out[0].rows[2], (0x1002,) + self.GONE)
                self.assertEqual((keys(out[0]), out[0].rows[3][1]), (keys(g[0]), 9))
                self.assertEqual(notes, [])

    def test_remove_false_is_as_if_not_there(self):
        g = self.with_blanks()
        out, notes, s = self.merge_json(g, ('m', None, [('T0', self.patch('{"$id": 3, "$remove": false, "Count": 9}'))]))
        self.assertEqual(out[0].rows[2][1], 9)
        self.assertEqual(notes, [])

    def test_what_remove_refuses(self):
        g = self.with_blanks()
        cases = {
            'not true or false': '{"$id": 3, "$remove": 1}',
            'has no cells (column Count)': '{"$id": 3, "$remove": true, "Count": 1}',
            'no $id or key says which row': '{"$remove": true}',
            "for a row the table doesn't have": '{"Id": "<00001fff>", "$remove": true}',
            "is not one of the table's rows": '{"$id": 99, "$remove": true}',
            'for a row this file adds': '{"Id": "<00001fff>", "Count": 1}, {"Id": "<00001fff>", "$remove": true}',
            'changes the row it removes': '{"$id": 3, "Count": 1}, {"$id": 3, "$remove": true}',
            'removes the row it changes': '{"$id": 3, "$remove": true}, {"$id": 3, "Count": 1}',
            '$remove beside $like': '{"$id": 3, "$remove": true, "$like": 1}',
            '$remove beside $key': '{"$key": "x", "$remove": true}',
            '$remove beside $name': '{"$name": "x", "$remove": true}',
            '$remove beside $of': '{"$of": "x/y", "$remove": true}'}
        for reason, rows in cases.items():
            with self.subTest(reason):
                out, notes, s = self.merge_json(g, ('m', None, [('T0', self.patch(rows))]))
                self.has(notes, 'left out: m: its table T0.json is not used', reason)
                self.assertEqual(out[0].rows, g[0].rows)
        out, notes, s = self.merge_json(g, ('m', None, [('T1', self.patch('{"$id": 2, "$remove": true}'))]))
        self.has(notes, 'left out: m:', "rows of this table can't be removed")
        self.assertEqual(out[1].rows, g[1].rows)
        t = to_json(mod_of(g)[0]).replace('"$id": 3,', '"$id": 3, "$remove": true,')
        out, notes, s = self.merge_json(g, ('m', None, [('T0', t)]))
        self.has(notes, 'left out: m:', '$remove is for a table of only some rows')
        own = mod_of(g)
        own[0].rows.append((0x9009, 1, 1, 1.0, b'b', 1))
        out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch('{"$id": 9, "$remove": true}'))]))
        self.has(notes, 'left out: m:', "this one is the mod's own")
        # an empty row at the start or the end alone says nothing
        for at in (0, -1):
            g2 = named(game())
            g2[0].rows[at] = (g2[0].rows[at][0],) + self.GONE
            out, notes, s = self.merge_json(g2, ('m', None, [('T0', self.patch('{"$id": 3, "$remove": true}'))]))
            self.has(notes, 'left out: m:', "can't be removed")

    def test_remove_names_one_row_of_the_games(self):
        g = self.with_blanks()
        own = mod_of(g)      # a row of the mod's own before the end, at a number below the game's count
        own[0].rows.insert(1, (0x9009, 1, 1, 1.0, b'b', 1))
        out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch('{"$id": 2, "$remove": true}'))]))
        self.has(notes, 'left out: m:', "this one is the mod's own")
        self.assertEqual(out[0].rows[1], own[0].rows[1])
        own = mod_of(g)      # the game's row under another key is the game's, and has the game's key again
        edit(own[0], 2, 0, 0x9009)
        out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch('{"$id": 3, "$remove": true}'))]))
        self.assertEqual(out[0].rows[2], (0x1002,) + self.GONE)
        # a table whose rows are found by their label
        g[0].name, g[0].cols = LOCATIONS, [g[0].cols[0], (mm3(b'name'), 7)]
        g[0].rows = [(mm3(b'Loc%d' % r), b'Loc%d' % r if r != 4 else b'') for r in range(8)]
        stem = '%08X' % LOCATIONS
        for label, gone in (('Loc2', True), ('Loc5', False)):
            row = '{"$id": 3, "<%08X>": "<%08X>", "name": "%s", "$remove": true}' % (g[0].cols[0][0], g[0].rows[2][0], label)
            out, notes, s = self.merge_json(g, ('m', None, [(stem, self.patch(row))]))
            self.assertEqual(out[0].rows[2][1], b'' if gone else b'Loc2', notes)
            if not gone:
                self.has(notes, 'left out: m:', 'the $id of one row and the label of another')

    def test_remove_and_other_mods_edits(self):
        g = self.with_blanks()
        rem = ('r', None, [('T0', self.patch('{"$id": 3, "$remove": true}'))])
        a = mod_of(g)
        edit(a[0], 2, 1, 33)
        edit(a[0], 6, 1, 66)
        out, notes, s = self.merge_json(g, rem, ('a', a, []))        # the higher mod removes it
        self.assertEqual((out[0].rows[2], out[0].rows[6][1]), ((0x1002,) + self.GONE, 66))
        self.has(notes, 'left out: a:', 'its edits to 1 row that r removes (row 3 (key 00001002))')
        self.has(notes, 'overlap: a: with r:', '0 same, 1 differ')
        out, notes, s = self.merge_json(g, ('a', a, []), rem)        # the higher mod changes it
        self.assertEqual(out[0].rows[2], a[0].rows[2])
        self.has(notes, 'caveat: r:', 'row 3 (key 00001002) is kept, although it removes it, for a')
        self.assertEqual(s['leftout'], '0')
        out, notes, s = self.merge_json(g, rem, ('q',) + rem[1:])    # both remove it
        self.assertEqual(out[0].rows[2], (0x1002,) + self.GONE)
        self.nothing_lost(notes)

    def test_a_removed_row_another_mod_refers_to_is_kept(self):
        g = self.with_blanks()
        rem = ('r', None, [('T0', self.patch('{"$id": 3, "$remove": true}, {"$id": 4, "$remove": true}'))])
        c = mod_of(g)
        c[5].rows.append((0x7003, 0x1002, 3))                       # C's own row refers to it
        for order in ((rem, ('c', c, [])), (('c', c, []), rem)):
            out, notes, s = self.merge_json(g, *order)
            self.assertEqual(out[0].rows[2], g[0].rows[2])
            self.assertEqual(out[0].rows[3], (0x1003,) + self.GONE)
            self.has(notes, 'caveat: r:', 'row 3 (key 00001002) is kept, although it removes it, for c')

    def test_a_removed_row_a_table_used_whole_refers_to_is_kept(self):
        g = self.with_blanks()
        rem = ('r', None, [('T0', self.patch('{"$id": 3, "$remove": true}, {"$id": 4, "$remove": true}'))])
        c = mod_of(g)
        c[5].cols = c[5].cols + [(0x0BADC01A, 1)]                    # another column: C's table is used whole
        c[5].rows = [r + (3,) for r in c[5].rows] + [(0x7003, 0x1002, 3, 3)]
        for order in ((rem, ('c', c, [])), (('c', c, []), rem)):
            out, notes, s = self.merge_json(g, *order)
            self.assertEqual((out[5].cols, out[5].rows), (c[5].cols, c[5].rows))
            self.assertEqual(out[0].rows[2], g[0].rows[2])
            self.has(notes, 'caveat: r:', 'row 3 (key 00001002) is kept, although it removes it, for c')
        top = mod_of(g)
        edit(top[5], 0, 2, 9)                                       # a higher mod changes that table: C's isn't used
        out, notes, s = self.merge_json(g, ('t', top, []), rem, ('c', c, []))
        self.assertEqual(out[5].rows, top[5].rows)
        self.assertEqual(out[0].rows[2], (0x1002,) + self.GONE)

    def test_remove_and_an_old_whole_table(self):
        g = self.with_blanks()
        rem = ('r', None, [('T0', self.patch('{"$id": 3, "$remove": true}'))])
        old = mod_of(g)
        del old[0].rows[2]                                          # lacks the very row, and one more
        del old[0].rows[5]
        for order in ((rem, ('o', old, [])), (('o', old, []), rem)):
            out, notes, s = self.merge_json(g, *order)
            self.assertEqual(out[0].rows, g[0].rows[:2] + [(0x1002,) + self.GONE] + g[0].rows[3:])
            self.nothing_lost(notes)
        # a mod whose own whole table lacks the row, and that says so: the way to remove one
        out, notes, s = self.merge_json(g, ('o', old, rem[2]))
        self.assertEqual(out[0].rows[2], (0x1002,) + self.GONE)
        self.assertEqual(self.lacks(g, old, rem[2][0])['rows'], 1)

    def test_remove_a_row_the_mods_own_table_gave_another_key(self):
        g = self.with_blanks()
        own = mod_of(g)
        edit(own[0], 2, 0, 0x9009)
        edit(own[0], 6, 1, 66)
        m = ('m', own, [('T0', self.patch('{"$id": 3, "$remove": true}'))])
        o = mod_of(g)
        edit(o[0], 5, 1, 55)
        want = [r for r in g[0].rows]
        want[2] = (0x1002,) + self.GONE
        want[6] = own[0].rows[6]
        for order in ((m, ('o', o, [])), (('o', o, []), m)):
            with self.subTest([x[0] for x in order]):
                out, notes, s = self.merge_json(g, *order)
                self.nothing_lost(notes)
                self.assertEqual(out[0].rows, want[:5] + [o[0].rows[5]] + want[6:])
        out, notes, s = self.merge_json(g, m)
        self.assertEqual(out[0].rows, want)
        want[5] = o[0].rows[5]
        edit(o[0], 2, 1, 33)                                        # the other one changes the row
        out, notes, s = self.merge_json(g, m, ('o', o, []))
        self.assertEqual(out[0].rows, want)
        self.has(notes, 'left out: o:', 'its edits to 1 row that m removes (row 3 (key 00001002))')
        out, notes, s = self.merge_json(g, ('o', o, []), m)
        self.assertEqual(out[0].rows[2], o[0].rows[2])
        self.has(notes, 'caveat: m:', 'row 3 (key 00001002) is kept, although it removes it, for o')
        # the key the row had is a new row's of the same file
        out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch('{"$id": 3, "$remove": true}',
                                                                         '{"Id": "<00001002>", "Count": 5}'))]))
        self.has(notes, 'left out: m:', 'the key of a row this file removes')

    def test_remove_a_row_whose_old_key_another_row_of_the_mods_has(self):
        g = self.with_blanks()
        given, added = mod_of(g), mod_of(g)
        for own in (given, added):
            edit(own[0], 2, 0, 0x9009)
        edit(given[0], 5, 0, 0x1002)                                # the old key: another of the game's rows has it ...
        added[0].rows.append((0x1002, 1, 1, 1.0, b'b', 1))          # ... or one the mod adds
        o = mod_of(g)
        edit(o[0], 6, 1, 66)
        for name, own in (('given', given), ('added', added)):
            m = ('m', own, [('T0', self.patch('{"$id": 3, "$remove": true}'))])
            for order in ((m,), (m, ('o', o, [])), (('o', o, []), m)):
                with self.subTest(name, order=[x[0] for x in order]):
                    out, notes, s = self.merge_json(g, *order)
                    self.assertEqual(len(set(keys(out[0]))), len(out[0].rows))      # no key twice, no row emptied
                    self.assertEqual({r[0] for r in out[0].rows[1:] if r[1:] == self.GONE}, {0x1004})   # (row 1 has no values)
                    self.has(notes, 'left out: m: its table T0.json is not used')

    def test_a_table_that_lacks_a_row_adds_one_and_fills_the_last_empty_one(self):
        g = self.with_blanks()
        g[0].rows[7] = (0,) + self.GONE                             # the game's last row is an empty one
        own = mod_of(g)
        own[0].rows[7] = (0x7777, 7, 7, 7.0, b'fill', 7)
        del own[0].rows[5]                                          # lacks key 1005
        own[0].rows.insert(3, (0x9009, 9, 9, 9.0, b'own', 9))
        o = mod_of(g)
        edit(o[0], 2, 1, 66)
        alone = self.merge(g, ('m', own))[0][0].rows
        self.assertEqual([r[0] for r in alone[1:]], [0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x1006, 0x7777, 0x9009])
        want = list(alone)
        want[2] = want[2][:1] + (66,) + want[2][2:]
        for order in ((('m', own), ('o', o)), (('o', o), ('m', own))):
            with self.subTest([x[0] for x in order]):
                out, notes = self.merge(g, *order)[:2]
                self.assertEqual(out[0].rows, want)                 # both mods' changes are in
                self.assertFalse([n for n in notes if n.startswith('left out')])

    def test_an_id_that_could_be_two_rows(self):
        g = self.with_blanks()
        own = mod_of(g)      # its own order, a row of its own in the middle, and one of the game's (key 1005) lacking
        own[0].rows = [own[0].rows[r] for r in (0, 1, 3, 2, 4, 6, 7)]
        own[0].rows.insert(1, (0x9009, 9, 9, 9.0, b'own', 9))
        for row in ('{"$id": 2, "$remove": true}', '{"$id": 3, "Count": 77}', '{"$id": 9, "Count": 77}',
                    '{"Id": "<00001fff>", "$like": 3, "Count": 1}'):
            with self.subTest(row):
                plain, _, _ = self.merge_json(g, ('m', own, []))
                out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch(row))]))
                if '"$id": 2' in row:                               # the game's row 2 is at its number
                    self.assertEqual(out[0].rows[1], (0x1001,) + self.GONE)
                    continue
                self.has(notes, 'left out: m: its table T0.json is not used', 'name the row by its key')
                self.assertEqual(out[0].rows, plain[0].rows)
        out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch('{"Id": "<00001002>", "$remove": true}'))]))
        self.assertEqual({r[0] for r in out[0].rows[1:] if r[1:] == self.GONE}, {0x1002, 0x1004})
        own[0].rows.append(g[0].rows[5])                            # lacks nothing: its own numbers, as it has them
        out, notes, s = self.merge_json(g, ('m', own, [('T0', self.patch('{"$id": 4, "Count": 77}'))]))
        self.assertEqual((out[0].rows[3][:2], out[0].rows[2]), ((0x1003, 77), own[0].rows[2]))

    def test_a_removed_row_a_mods_new_table_refers_to_is_kept(self):
        g = self.with_blanks()
        rem = ('r', None, [('T0', self.patch('{"$id": 3, "$remove": true}'))])
        new = Table(mm3(b'my_new_table'), [(0x11111111, 9), (0x77777772, 9)], [(0x9100, 0x1002)])
        text = to_json(new).replace('{', '{"table": "my_new_table", ', 1)
        for order in ((rem, ('n', None, [('my_new_table', text)])), (('n', None, [('my_new_table', text)]), rem)):
            out, notes, s = self.merge_json(g, *order)
            self.assertEqual(out[0].rows[2], g[0].rows[2])
            self.has(notes, 'caveat: r:', 'row 3 (key 00001002) is kept, although it removes it, for n')

    def test_an_added_row_is_the_higher_mods_also_in_a_lower_ones_order(self):
        g = game()
        a, b, c = mod_of(g), mod_of(g), mod_of(g)
        a[0].rows.append((0x9009, 1, 1, 1.0, b'a', 1))
        b[0].rows[1], b[0].rows[2] = b[0].rows[2], b[0].rows[1]     # the order of the rows is b's
        b[0].rows.insert(4, (0x9009, 2, 2, 2.0, b'b', 2))
        c[0].rows.append((0x9009, 3, 3, 3.0, b'c', 3))
        out, notes, s = self.merge(g, ('a', a), ('b', b), ('c', c))
        self.assertEqual(out[0].rows, b[0].rows[:4] + [a[0].rows[-1]] + b[0].rows[5:])
        t0 = '%08X' % g[0].name
        self.has(notes, "added row (key 00009009): a's, not b's")
        self.has(notes, "added row (key 00009009): a's, not c's")
        self.assertEqual(sorted(self.overlaps(notes)), [('b', 'a', t0), ('c', 'a', t0)])

    def test_two_row_layouts(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        a[0].rows[1], a[0].rows[2] = a[0].rows[2], a[0].rows[1]
        b[0].rows[4], b[0].rows[5] = b[0].rows[5], b[0].rows[4]
        b[0].rows.append((0x9009, 1, 1, 1.0, b'b', 1))
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(keys(out[0]), keys(a[0]) + [0x9009])
        self.has(notes, 'left out: b:', "its order of the rows is not used; a's is")

    def test_the_same_row_layout_twice_loses_nothing(self):
        g = game()
        a, b = mod_of(g), mod_of(g)   # a whole copy and one of its pieces have the same order
        for t in (a, b):
            t[0].rows[1], t[0].rows[2] = t[0].rows[2], t[0].rows[1]
        edit(a[1], 0, 1, 7)
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(keys(out[0]), keys(a[0]))
        self.assertFalse([n for n in notes if n.startswith('left out')], notes)
        self.assertEqual(s['leftout'], 0)

    def test_a_mod_a_higher_one_already_contains_adds_nothing(self):
        g = game()
        whole, piece, other = mod_of(g), mod_of(g), mod_of(g)
        edit(whole[0], 1, 1, 7)
        edit(whole[1], 2, 1, 8)
        edit(piece[1], 2, 1, 8)      # the piece: one of the whole version's tables, alike
        edit(other[1], 2, 1, 8)
        edit(other[3], 0, 1, 9)      # alike in one table, its own change in another
        out, notes, s = self.merge(g, ('whole', whole), ('piece', piece), ('other', other))
        self.has(notes, 'adds nothing: piece:', 'every table it changes is the same in whole')
        self.has(notes, 'partly alike: other:', '1 of the 2 tables it changes is the same in whole')
        self.assertFalse([n for n in notes if n.startswith('adds nothing: other')], notes)
        self.assertFalse([n for n in notes if ': whole:' in n], notes)
        self.assertEqual((s['nothing'], s['alike'], s['leftout'], s['priority']), (1, 1, 0, 0))

    @unittest.skipIf(os.environ.get('XCX_BDAT_MERGE_PY'), 'canceling is the C engine\'s')
    def test_a_long_look_can_be_canceled(self):
        cols = COLS[:2]
        for repeat in (0, 1):      # every row of another key; and rows in another order whose keys repeat
            g = [Table(0xA0000001, cols, [(7 if repeat and r > 1 else 0x1000 + r, r & 0xff or 1) for r in range(3000)])]
            m = [Table(0xA0000001, cols, [(7 if repeat and r > 1 else 0x90000 + r, 255 - (r & 0x7f)) for r in range(2900)])]
            if repeat:
                m[0].rows[:2] = g[0].rows[1::-1]
            args = [*self.cmd, 'lacks', self.put('game.bdat', write_file(g)), '-', 'm=' + self.put('m.bdat', write_file(m))]
            asked = int(subprocess.run(args + ['--stop=99999999'], capture_output=True, text=True, check=True).stdout.split()[1])
            self.assertGreater(asked, 10)
            for n in (1, 5):
                r = subprocess.run(args + ['--stop=%d' % n], capture_output=True, text=True)
                self.assertEqual((r.returncode, r.stdout.split()), (2, ['asked', str(n)]))

    def test_debug_names_are_not_changes(self):
        def with_labels():
            return game() + [Table(0xA0000007, [(0x11111111, 9), (0x22222222, 1), (0x99999999, 11)],
                                   [(0x8000 + r, r, b'label%d' % r) for r in range(4)], debug=True)]
        def blanked(m):
            m[6].rows = [r[:2] + (b'',) for r in m[6].rows]
            return m
        g = with_labels()
        a, b = blanked(mod_of(g)), mod_of(g)       # a mod tool's empty labels, and nothing else, in a's table 6
        edit(b[0], 1, 1, 50)
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual([r[2] for r in out[6].rows], [r[2] for r in g[6].rows])
        self.assertEqual((s['changed'], s['merged']), (1, 0))
        a, b = blanked(mod_of(g)), blanked(mod_of(g))   # both change table 6 for real: the game's labels stay
        edit(a[6], 1, 1, 50)
        edit(b[6], 2, 1, 60)
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual([r[1:] for r in out[6].rows], [(0, b'label0'), (50, b'label1'), (60, b'label2'),
                                                        (3, b'label3')])
        self.assertEqual((s['changed'], s['merged'], s['priority']), (1, 1, 0))

    def test_keys_stay_unique(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 3, 0, 0x9999)                          # A renames row 3 to 9999
        b[0].rows.append((0x9999, 1, 2, 3.0, b'b', 4))     # B adds a row 9999
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(keys(out[0]).count(0x9999), 1)
        self.assertEqual(out[0].rows[3][0], 0x9999)
        self.has(notes, 'left out: b:', 'its added row (key 00009999): another row has that key')
        out, notes, s = self.merge(g, ('b', b), ('a', a))
        self.assertEqual(keys(out[0]).count(0x9999), 1)
        self.assertEqual(out[0].rows[3][0], 0x1003)
        self.has(notes, 'left out: a:', 'its new key 00009999 for row 4')

    def test_tables_without_unique_keys(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        a[4].rows.append((0x6200, 1, 1))
        b[4].rows.append((0x6201, 2, 2))
        edit(b[4], 1, 2, 5)
        out, notes, s = self.merge(g, ('a', a), ('b', b))
        self.assertEqual(out[4].rows[6:], [a[4].rows[-1], b[4].rows[-1]])
        self.assertEqual(out[4].rows[1][2], 5)
        self.has(notes, 'caveat: b:', '1 of its rows have other row numbers')
        b2 = mod_of(g)
        edit(b2[4], 0, 0, 0x6102)        # a row given another row's key: rows moved, B's table can't be matched
        out, notes, s = self.merge(g, ('a', a), ('b', b2))
        self.assertEqual(out[4].rows, a[4].rows)
        self.has(notes, 'left out: b:', 'rows moved')

    # ---- files

    def test_files_that_cant_be_merged(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 0, 1, 1)
        edit(b[0], 0, 2, 2)
        twice = b[:5] + [b[0]]           # a table named twice: another list
        out, notes, s = self.merge(g, ('a', a), ('b', twice))
        self.assertEqual(s['file'], 'copied:a')
        self.assertEqual(out[0].rows, a[0].rows)
        self.has(notes, 'left out: b:', 'another list of tables')
        out, notes, s = self.merge(g, ('b', twice), ('a', a))      # on top: its whole file
        self.assertEqual(s['file'], 'whole:b')
        self.has(notes, 'left out: a:', "b's copy has another list of tables and is used whole")
        good = write_file(b)
        t0 = struct.unpack_from('<I', good, 16)[0]
        ro = struct.unpack_from('<I', good, t0 + 32)[0]
        bad_string = bytearray(good)     # row 0's string cell (column 4, byte 11 of the row) points past the strings
        struct.pack_into('<I', bad_string, t0 + ro + 11, 0xffffff00)
        for name, data in (('short', good[:100]), ('magic', b'XDAT' + good[4:]),
                           ('offset', good[:16] + struct.pack('<I', len(good) + 8) + good[20:]),
                           ('string', bytes(bad_string))):
            with self.subTest(name):
                out, notes, s = self.merge(g, ('a', a), ('b', data))
                self.assertEqual(s['file'], 'copied:a')
                self.has(notes, 'left out: b:', "can't be read")
        _, notes, lines = self.merge(g, ('a', good[:100]), ('b', good[:50]), expect=2)
        self.assertTrue(any(x.startswith('unmergeable') for x in lines), lines)

    def test_a_tables_offsets_and_sizes_are_checked(self):
        g = game()
        a, b = mod_of(g), mod_of(g)
        edit(a[2], 0, 1, 1)
        good = write_file(b)
        t = struct.unpack_from('<I', good, 24)[0]           # table 2
        co, ho, ro, rl, so = struct.unpack_from('<5I', good, t + 24)
        patch = [('%08X' % g[2].name, '{"patch": true, "rows": [{"$id": 11, "<88888888>": 9}]}')]
        for name, at, v in (('rows', 32, 0), ('rows', 32, 47), ('rows', 32, co + 1), ('rows', 32, so - rl),
                            ('columns', 24, 40), ('columns', 24, so - 1), ('strings', 40, ro)):
            data = bytearray(good)
            struct.pack_into('<I', data, t + at, v)
            for jsons in ([], patch):
                with self.subTest(name, offset=v, patch=bool(jsons)):
                    out, notes, s = self.merge_json(g, ('a', a, []), ('b', bytes(data), jsons))
                    self.assertEqual((s['file'], out[2].rows), ('copied:a', a[2].rows))
                    self.has(notes, 'left out: b:', "can't be read", 'table 2 is damaged')
        none = mod_of(g)                                    # without rows, their offset says nothing
        none[2].rows = []
        data = bytearray(write_file(none))
        t = struct.unpack_from('<I', data, 24)[0]
        struct.pack_into('<I', data, t + 32, 0)
        out, notes, s = self.merge_json(g, ('a', a, []), ('b', bytes(data), []))
        self.assertFalse([x for x in notes if "can't be read" in x], notes)

    # ---- bdat-toolset JSON tables

    def merge_json(self, base, *mods, expect=0, extra=()):
        """mods: (name, tables or None, {table index: json text}) highest priority first; extra: more arguments."""
        args = self.cmd + ['merge', self.put('game.bdat', write_file(base)), str(self.dir / 'out.bdat'), *extra]
        for name, tables, jsons in mods:
            if tables is not None:
                data = tables if isinstance(tables, bytes) else write_file(tables)
                args.append('%s=%s' % (name, self.put(name + '.bdat', data)))
            for stem, text in jsons:
                d = self.dir / name
                d.mkdir(exist_ok=True)
                args.append('%s=%s' % (name, self.put('%s/%s.json' % (name, stem), text.encode('utf-8')
                                                      if isinstance(text, str) else text)))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, expect, r.stdout + r.stderr)
        lines = r.stdout.splitlines()
        notes = [x[5:] for x in lines if x.startswith('note ')]
        summary = dict(kv.split('=', 1) for kv in next(x for x in lines if x.startswith('summary ')).split()[1:])
        return read_file((self.dir / 'out.bdat').read_bytes()), notes, summary

    def test_json_tables_merge_like_tables(self):
        g = named(game())
        part1, part2, full = g[0].copy(), g[0].copy(), mod_of(g)
        edit(part1, 1, 1, 11)                      # two parts of one mod, other cells of the same table
        edit(part2, 2, 2, 22)
        edit(full[0], 1, 1, 11)                    # a full copy that has part 1's change too, and one of its own
        edit(full[0], 5, 3, 0.5)
        part3 = g[3].copy()
        edit(part3, 0, 1, 33)
        out, notes, s = self.merge_json(g, ('p1', None, [('T0', to_json(part1, plain=True))]),
                                        ('p2', None, [(HASH_STEM % g[0].name, to_json(part2)),
                                                      ('DEADBEEF', to_json(part3))]),
                                        ('all', full, []))
        t = out[0]
        self.assertEqual((t.rows[1][1], t.rows[2][2], t.rows[5][3]), (11, 22, 0.5))
        self.assertEqual(out[3].rows[0][1], 33)
        out[3] = g[3]
        self.assertEqual((s['priority'], s['leftout'], s['caveat'], s['file']), ('0', '0', '0', 'merged'))
        self.assertEqual([x.rows for x in out[1:]], [x.rows for x in g[1:]])
        out, notes, s = self.merge_json(g, ('p1', None, [('T0', to_json(part1, plain=True))]))
        self.assertEqual(s['file'], 'copied:p1')             # one JSON mod alone: the game's file with its table
        self.assertEqual(out[0].rows, part1.rows)
        self.assertIn(write_table(g[1]), (self.dir / 'out.bdat').read_bytes())

    def test_overlaps_name_a_table_a_json_table_names(self):
        g = named(game())
        part, full = g[0].copy(), mod_of(g)
        edit(part, 1, 1, 11)
        edit(full[0], 1, 1, 12)
        _, notes, _ = self.merge_json(g, ('all', full, []), ('p', None, [('T0', to_json(part, plain=True))]))
        o = self.overlaps(notes)
        self.assertEqual(list(o), [('p', 'all', '%08X T0' % g[0].name)])
        self.assertEqual(o[('p', 'all', '%08X T0' % g[0].name)][:2], (0, 1))

    def test_json_table_with_no_change_is_no_change(self):
        g = named(game())
        a = mod_of(g)
        edit(a[0], 1, 1, 9)
        out, notes, s = self.merge_json(g, ('p', None, [('T0', to_json(g[0], plain=True))]), ('a', a, []))
        self.assertEqual((s['changed'], s['merged'], notes), ('1', '0', []))

    def test_json_tables_that_cant_be_used(self):
        g = named(game())
        a = mod_of(g)
        edit(a[0], 1, 1, 9)
        t = g[0].copy()
        edit(t, 3, 1, 7)
        good = to_json(t, plain=True)
        cases = {
            'not valid JSON': good[:-3],
            'no schema or rows': '{"schema": [], "row": []}',
            'not numbered one after another': good.replace('"$id": 3', '"$id": 30'),
            'not a value of its type': good.replace('"Count": 7', '"Count": 700'),
            "has no such table": None,
        }
        for reason, text in cases.items():
            with self.subTest(reason):
                stem = 'T0' if text is not None else 'NoSuchTable'
                out, notes, s = self.merge_json(g, ('p', None, [(stem, text if text is not None else good)]),
                                                ('a', a, []))
                self.has(notes, 'left out: p:', 'is not used', reason)
                self.assertEqual(out[0].rows, a[0].rows)

    # ---- tables of only some rows ("patch": true)

    def test_a_table_of_only_some_rows(self):
        g = named(game())
        patch = json.dumps({'patch': True, 'rows': [
            {'$id': 3, 'Count': 7},                                       # a row by its id (base 1: row 2)
            {'Id': 'FirstRow', '<33333333>': -9},                         # a row by its key
            {'Id': 'NewRow', 'Count': 5, '<55555555>': 'hello'},          # a key the table lacks: added
            {'Id': 'NewRow', 'Count': 6}]})                               # the same key again: edits that row
        a = mod_of(g)
        edit(a[0], 5, 1, 55)                                              # another mod's change to the same table
        out, notes, s = self.merge_json(g, ('p', None, [('T0', patch)]), ('a', a, []))
        t = out[0]
        self.assertEqual((t.rows[2][1], t.rows[0][2], t.rows[5][1]), (7, -9, 55))
        self.assertEqual(len(t.rows), len(g[0].rows) + 1)
        self.assertEqual(t.rows[-1], (mm3(b'NewRow'), 6, 0, 0.0, b'hello', 0))
        self.assertEqual([r for i, r in enumerate(t.rows[:-1]) if i not in (0, 2, 5)],
                         [r for i, r in enumerate(g[0].rows) if i not in (0, 2, 5)])
        self.assertEqual((s['leftout'], s['caveat']), ('0', '0'))
        out, notes, s = self.merge_json(g, ('p', None, [(HASH_STEM % g[0].name, patch)]))   # by its hash, alone
        self.assertEqual(out[0].rows[2][1], 7)
        self.assertEqual([x.rows for x in out[1:]], [x.rows for x in g[1:]])

    def test_english_rows_on_another_languages_text(self):
        # A mod's English table standing in for a language it has no copy for (runtime/romfs_mods.c, gather): the same
        # JSON put on that language's file. Every language's file has the same tables and row ids, so the rows it
        # names are the same rows, its text replaces only theirs, and an added row gets the id it gets in English.
        def text(lang):
            t = named(game())
            for i in range(len(t[0].rows)):
                edit(t[0], i, 4, b'%s text %d' % (lang, i))
            return t
        patch = json.dumps({'patch': True, 'rows': [
            {'$id': 3, '<55555555>': 'English three'},
            {'Id': 'NewRow', 'Count': 5, '<55555555>': 'English new'}]})
        us, us_notes, _ = self.merge_json(text(b'us'), ('m', None, [('T0', patch)]))
        jp, jp_notes, s = self.merge_json(text(b'jp'), ('m', None, [('T0', patch)]))
        self.assertEqual((s['leftout'], s['caveat']), ('0', '0'))
        self.assertEqual(jp[0].rows[2][4], b'English three')
        self.assertEqual((len(jp[0].rows), jp[0].rows[-1][4]), (len(us[0].rows), b'English new'))
        self.assertEqual([r[0] for r in jp[0].rows], [r[0] for r in us[0].rows])   # the same row keys, in order
        self.assertEqual([r[4] for i, r in enumerate(jp[0].rows[:-1]) if i != 2],
                         [b'jp text %d' % i for i in range(len(jp[0].rows) - 1) if i != 2])

    def test_remove_in_english_removes_in_every_language(self):
        # an English table standing in for another language's text: the row goes there too, its neighbors stay
        g = self.with_blanks()
        for i, r in enumerate(g[0].rows):
            if r[4]:
                edit(g[0], i, 4, b'jp text %d' % i)
        out, notes, s = self.merge_json(g, ('m', None, [('T0', self.patch('{"$id": 3, "$remove": true}'))]),
                                        extra=['--english=m:T0'])
        self.assertEqual(s['leftout'], '0', notes)
        self.assertEqual(out[0].rows[2][1:], (0, 0, 0.0, b'', 0))
        self.assertEqual([r for i, r in enumerate(out[0].rows) if i != 2], [r for i, r in enumerate(g[0].rows) if i != 2])

    def test_a_removed_row_a_language_cant_lose_leaves_the_rest(self):
        patch = [('T0', self.patch('{"$id": 3, "$remove": true}', '{"Id": "<00001006>", "$remove": true}', '{"$id": 4, "Count": 9}'))]
        g = self.with_blanks()
        edit(g[0], 4, 4, b'jp text')                        # this language has no empty row
        out, notes, s = self.merge_json(g, ('m', None, patch), extra=['--english=m:T0'])
        self.assertEqual((out[0].rows[2], out[0].rows[6], out[0].rows[3][1]), (g[0].rows[2], g[0].rows[6], 9))
        self.has(notes, 'left out: m: its English table T0.json leaves 2 rows it removes', 'row 0', 'no empty row')
        g = self.with_blanks()
        edit(g[0], 6, 0, 0x1FFF)                            # and one lacks the key
        out, notes, s = self.merge_json(g, ('m', None, patch), extra=['--english=m:T0'])
        self.assertEqual((out[0].rows[2], out[0].rows[6], out[0].rows[3][1]), ((0x1002,) + self.GONE, g[0].rows[6], 9))
        self.has(notes, 'left out: m: its English table T0.json leaves 1 row it removes', 'row 1', 'no such row')
        out, notes, s = self.merge_json(g, ('m', None, patch))      # its own language's file is refused as before
        self.has(notes, 'left out: m: its table T0.json is not used')

    def test_only_tables_of_only_some_rows_stand_in(self):
        # bdat_json_is_patch: the serve lets an English table stand in for another language only when it is one
        if self.cmd[0] == sys.executable:
            self.skipTest('a C-only check')
        cases = [('{"patch": true, "rows": []}', 1), ('{"patch": false, "rows": []}', 0),
                 (to_json(named(game())[0]), 0), ('{"patch": "yes"}', 0), ('not json', 0), ('\udcff', 0)]
        for i, (text, want) in enumerate(cases):
            path = self.put('ispatch%d.json' % i, text.encode('utf-8', 'surrogateescape'))
            r = subprocess.run(self.cmd + ['ispatch', path], capture_output=True, text=True)
            self.assertEqual(r.stdout.strip(), 'ispatch %d' % want, text[:40])

    def test_table_values_from_a_setting(self):
        """"@setting:<name>" in a number cell: the value the mod's settings page started with (docs/mod-settings.md,
        "Table values from a setting"); every value the setting can hold must fit the column"""
        if self.cmd[0] == sys.executable:
            self.skipTest('a C-only check')
        g = named(game())
        sets = ['--setting=m:timer=wiiu:1:0:1', '--setting=m:level:-5:-10:10', '--setting=m:big:3:0:300']
        patch = json.dumps({'patch': True, 'rows': [
            {'$id': 2, 'Count': '@setting:timer=wiiu', '<33333333>': '@setting:level', '<44444444>': '@setting:level'}]})
        out, notes, s = self.merge_json(g, ('m', None, [('T0', patch)]), extra=sets)
        self.assertEqual(out[0].rows[1][1:4], (1, -5, -5.0), notes)
        self.assertEqual(s['leftout'], '0', notes)
        cases = {
            '"Count": "@setting:big"': '"@setting:big" can hold 0 to 300, which its column can\'t',
            '"Count": "@setting:gone"': 'and no next-start field of its page has that name',
            '"Id": "@setting:timer=wiiu"': '"@setting:timer=wiiu" stands in a column of text or hashes',
            '"<55555555>": "@setting:level"': '"@setting:level" stands in a column of text or hashes',   # a text column
        }
        for cell, why in cases.items():
            patch = '{"patch": true, "rows": [{"$id": 2, %s}]}' % cell
            out, notes, s = self.merge_json(g, ('m', None, [('T0', patch)]), extra=sets)
            self.assertEqual(s['leftout'], '1', (cell, notes))
            self.has(notes, 'left out', why)
            self.assertEqual(out[0].rows[1], g[0].rows[1], 'the row as the game has it')
        out, notes, s = self.merge_json(g, ('m', None, [('T0', '{"patch": true, "rows": [{"$id": 2, '
                                                                 '"Count": "@setting:timer=wiiu"}]}')]))
        self.has(notes, 'left out', 'no next-start field')   # a mod with no settings: none to name

    def test_a_table_of_only_some_rows_on_the_mods_own_copy(self):
        g = named(game())
        full = mod_of(g)
        edit(full[0], 4, 1, 44)                                           # its full copy's own change
        patch = json.dumps({'patch': True, 'rows': [{'$id': 2, 'Count': 12}, {'Id': 'Added', 'Count': 3}]})
        out, notes, s = self.merge_json(g, ('m', full, [('T0', patch)]))
        t = out[0]
        same_key = '{"patch": true, "rows": [{"$id": 1, "Id": "FirstRow", "Count": 21}]}'   # its own key: fine
        self.assertEqual(self.merge_json(g, ('m', None, [('T0', same_key)]))[0][0].rows[0][1], 21)
        self.assertEqual((t.rows[1][1], t.rows[4][1], t.rows[-1][:2]), (12, 44, (mm3(b'Added'), 3)))

    def test_a_table_of_only_some_rows_that_repeats_the_game_is_no_change(self):
        g = named(game())
        a = mod_of(g)
        edit(a[0], 1, 1, 9)
        same = '{"patch": true, "rows": [{"$id": 2, "Count": %d}]}' % g[0].rows[1][1]
        out, notes, s = self.merge_json(g, ('p', None, [('T0', same)]), ('a', a, []))
        self.assertEqual((s['changed'], s['merged'], notes), ('1', '0', []))

    def test_tables_of_only_some_rows_that_cant_be_used(self):
        g = named(game())
        a = mod_of(g)
        edit(a[0], 1, 1, 9)
        cases = {
            'no column': '{"patch": true, "rows": [{"$id": 2, "Nope": 1}]}',
            "not one of the table's rows": '{"patch": true, "rows": [{"$id": 99, "Count": 1}]}',
            'not a value of its type': '{"patch": true, "rows": [{"$id": 2, "Count": 700}]}',
            'names no table of its own': '{"patch": true, "table": "Other", "rows": [{"$id": 2, "Count": 1}]}',
            'no rows': '{"patch": true, "rows": []}',
            'is not true or false': '{"patch": 1, "rows": [{"$id": 2, "Count": 1}]}',
            'has no schema': '{"patch": true, "schema": [{"name": "Count", "type": 1}], '
                             '"rows": [{"$id": 2, "Count": 1}]}',
            'keeps its key': '{"patch": true, "rows": [{"$id": 2, "Id": "Other"}]}',
            'is not an object': '{"patch": true, "rows": [5]}',
            'its key is not a hash': '{"patch": true, "rows": [{"Id": true}]}',
        }
        for reason, text in cases.items():
            with self.subTest(reason):
                out, notes, s = self.merge_json(g, ('p', None, [('T0', text)]), ('a', a, []))
                self.has(notes, 'left out: p:', 'is not used', reason)
                self.assertEqual(out[0].rows, a[0].rows)
        out, notes, s = self.merge_json(g, ('p', None, [('NoSuchTable', '{"patch": true, "rows": [{"Id": "X"}]}')]),
                                        ('a', a, []))
        self.has(notes, 'left out: p:', 'NoSuchTable.json is not used', 'has no such table')

    # ---- new tables

    def new_table(self, name, v):
        return Table(mm3(name), [(mm3(b'Id'), 9), (0x22222222, 1)], [(0x99990002, v), (0x99990003, v + 1)], base=1)

    def test_a_json_table_naming_a_new_table_is_added(self):
        g = named(game())
        new = self.new_table(b'ModTable', 4)
        patch = '{"patch": true, "rows": [{"$id": 2, "Count": 12}]}'
        out, notes, s = self.merge_json(g, ('m', None, [('rows', to_json(new)[:-1] + ', "table": "ModTable"}'),
                                                        ('T0', patch)]))
        self.assertEqual(s['file'], 'copied:m')
        self.assertEqual(len(out), len(g) + 1)
        self.assertEqual((out[-1].name, out[-1].rows), (mm3(b'ModTable'), new.rows))
        self.assertEqual(out[0].rows[1][1], 12)
        self.assertEqual([x.rows for x in out[1:len(g)]], [x.rows for x in g[1:]])
        a = mod_of(g)                                                     # with another mod: merged, kept at the end
        edit(a[1], 2, 1, 77)
        out, notes, s = self.merge_json(g, ('m', None, [('rows', to_json(new)[:-1] + ', "table": "ModTable"}')]),
                                        ('a', a, []))
        self.assertEqual((s['file'], len(out), out[1].rows[2][1]), ('merged', len(g) + 1, 77))
        self.assertEqual((out[-1].name, out[-1].rows), (mm3(b'ModTable'), new.rows))

    def test_a_json_table_naming_a_game_table_stands_for_it(self):
        g = named(game())
        t = g[1].copy()
        edit(t, 2, 1, 66)
        out, notes, s = self.merge_json(g, ('m', None, [('any', to_json(t)[:-1] + ', "table": "<A0000002>"}')]))
        self.assertEqual((len(out), out[1].rows[2][1]), (len(g), 66))

    def test_a_new_table_two_mods_add_is_the_higher_ones(self):
        g = named(game())
        js = lambda v: [('n', to_json(self.new_table(b'ModTable', v))[:-1] + ', "table": "ModTable"}')]
        out, notes, s = self.merge_json(g, ('x', None, js(1)), ('y', None, js(5)))
        self.assertEqual(len(out), len(g) + 1)
        self.assertEqual(out[-1].rows[0][1], 1)
        self.has(notes, 'left out: y: its new table %08X is not used' % mm3(b'ModTable'), "x's is")

    def test_a_mod_alike_but_for_a_new_table_is_partly_alike(self):
        g = named(game())
        a = mod_of(g)
        edit(a[0], 1, 1, 9)
        b = [t.copy() for t in a] + [self.new_table(b'NewB', 1)]
        out, notes, s = self.merge_json(g, ('a', a, []), ('b', b, []))
        self.assertEqual((s['nothing'], s['alike'], out[-1].name), ('0', '1', mm3(b'NewB')))
        self.has(notes, 'partly alike: b:', '1 of the 2 tables it changes is the same in a')

    def test_a_new_table_two_mods_add_alike_is_no_loss(self):
        g = named(game())
        js = [('n', to_json(self.new_table(b'ModTable', 1))[:-1] + ', "table": "ModTable"}')]
        out, notes, s = self.merge_json(g, ('x', None, js), ('y', None, js))
        self.assertEqual((len(out), s['leftout'], s['nothing']), (len(g) + 1, '0', '1'))
        self.has(notes, 'adds nothing: y:', "the same in x")

    def test_a_copy_used_whole_keeps_its_json_new_tables(self):
        g = named(game())
        a = mod_of(g)[1:]
        a.append(a[0])                                                    # a table twice: used whole
        js = [('n', to_json(self.new_table(b'ModTable', 1))[:-1] + ', "table": "ModTable"}')]
        out, notes, s = self.merge_json(g, ('a', a, js))
        self.assertEqual((s['file'], [x.name for x in out]), ('whole:a', [x.name for x in a] + [mm3(b'ModTable')]))
        out, notes, s = self.merge_json(g, ('a', a, js), ('b', mod_of(g), []))
        self.assertEqual(s['file'], 'whole:a')
        self.assertEqual([x.name for x in out], [x.name for x in a] + [mm3(b'ModTable')])

    def test_a_copy_with_new_tables_among_the_games_keeps_every_table_aligned(self):
        g = named(game())
        a = mod_of(g)
        edit(a[0], 1, 1, 9)
        a.insert(1, self.new_table(b'NewA', 1))
        mod = write_file(a, gap={0: b'\0\0'})                          # its tables after the first: 2 bytes off
        self.assertEqual([o % 4 for o in struct.unpack_from('<3I', mod, 16)], [0, 2, 2])
        out, notes, s = self.merge_json(g, ('a', mod, []))              # g1 moves up, before NewA
        data = (self.dir / 'out.bdat').read_bytes()
        count = struct.unpack_from('<I', data, 8)[0]
        offs = struct.unpack_from('<%dI' % count, data, 16)
        self.assertEqual((s['file'], [o % 4 for o in offs]), ('copied:a', [0] * count))
        self.assertEqual([x.name for x in out], [x.name for x in g] + [mm3(b'NewA')])

    def test_a_patch_row_added_to_a_keyed_table_gives_its_key(self):
        g = named(game())
        out, notes, s = self.merge_json(g, ('p', None, [('T0', '{"patch": true, "rows": [{"Count": 1}]}')]),
                                        ('a', mod_of(g), []))
        self.has(notes, 'left out: p:', 'is not used', "an added row gives the table's key")

    def test_two_json_tables_for_one_table_use_the_first(self):
        g = named(game())
        one = '{"patch": true, "rows": [{"$id": 2, "Count": 12}]}'
        two = '{"patch": true, "rows": [{"$id": 3, "Count": 13}]}'
        whole = to_json(g[0])[:-1] + ', "table": "T0"}'
        out, notes, s = self.merge_json(g, ('p', None, [(HASH_STEM % g[0].name, one), ('T0', two), ('x', whole)]))
        self.assertEqual((out[0].rows[1][1], out[0].rows[2][1]), (12, g[0].rows[2][1]))
        self.has(notes, 'left out: p:', 'T0.json is not used', 'another of its tables is for that table')
        self.has(notes, 'left out: p:', 'x.json is not used', 'another of its tables is for that table')

    def test_a_table_name_whose_file_name_is_another_table_is_left_out(self):
        g = named(game())
        new = to_json(self.new_table(b'ModTable', 1))[:-1] + ', "table": "ModTable"}'
        out, notes, s = self.merge_json(g, ('m', None, [('T0', new)]), ('a', mod_of(g), []))
        self.has(notes, 'left out: m:', 'T0.json is not used', "its file name is another table's")
        self.assertEqual(len(out), len(g))
        out, notes, s = self.merge_json(g, ('m', None, [('ModTable', new)]))   # its own name as the file name: fine
        self.assertEqual(out[-1].name, mm3(b'ModTable'))

    def test_a_mods_two_tables_of_one_new_name_keep_the_first(self):
        g = named(game())
        js = lambda v: to_json(self.new_table(b'ModTable', v))[:-1] + ', "table": "ModTable"}'
        out, notes, s = self.merge_json(g, ('x', None, [('a', js(1)), ('b', js(5))]))
        self.assertEqual((len(out), out[-1].rows[0][1]), (len(g) + 1, 1))
        self.has(notes, 'left out: x: its table b.json is not used', 'another of its tables has that name')

    def test_a_binary_copy_with_new_tables_keeps_them_and_merges_the_rest(self):
        g = named(game())
        a, b = mod_of(g), mod_of(g)
        edit(a[0], 1, 1, 11)
        edit(b[0], 2, 1, 22)
        a.insert(2, self.new_table(b'NewA', 1))                           # among the game's tables, not only after
        b.append(self.new_table(b'NewB', 2))
        b.append(self.new_table(b'NewA', 9))                              # a's name: a is higher, a's is kept
        out, notes, s = self.merge_json(g, ('a', a, []), ('b', b, []))
        self.assertEqual(s['file'], 'merged')
        self.assertEqual([x.name for x in out[:len(g)]], [x.name for x in g])
        self.assertEqual((out[0].rows[1][1], out[0].rows[2][1]), (11, 22))
        news = {x.name: x.rows for x in out[len(g):]}
        self.assertEqual(news, {mm3(b'NewA'): self.new_table(b'NewA', 1).rows,
                                mm3(b'NewB'): self.new_table(b'NewB', 2).rows})
        self.has(notes, 'left out: b: its new table %08X is not used' % mm3(b'NewA'), "a's is")

    def test_a_copy_without_one_of_the_games_tables_gets_it_back(self):
        g = named(game())
        a = mod_of(g)[1:] + [self.new_table(b'NewA', 1)]                  # a game table missing, one of its own
        out, notes, s = self.merge_json(g, ('a', a, []), ('b', mod_of(g), []))
        self.assertEqual((s['file'], [x.name for x in out]), ('merged', [x.name for x in g] + [mm3(b'NewA')]))
        self.assertEqual(out[0].rows, g[0].rows)

    def test_a_table_name_that_cant_be_used(self):
        g = named(game())
        new = to_json(self.new_table(b'ModTable', 1))[:-1]
        for reason, text in {'is not a name': new + ', "table": 5}', 'not a name': new + ', "table": ""}'}.items():
            with self.subTest(text[-14:]):
                out, notes, s = self.merge_json(g, ('m', None, [('n', text)]), ('a', mod_of(g), []))
                self.has(notes, 'left out: m:', 'is not used', reason)
                self.assertEqual(len(out), len(g))


if __name__ == '__main__':
    unittest.main()
