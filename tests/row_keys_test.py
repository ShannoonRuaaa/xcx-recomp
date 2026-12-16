"""The keys of rows a mod adds by name (runtime/bdat_merge.c, docs/mod-ids.md "Row keys"): "$key" rows, "$name" rows
that give no key, keys made of a row's label in the tables found by one, and what happens when two keys meet. Made-up
tables under the names of the game's that the rules know.

    python tests/row_keys_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

With XCX_ROW_KEYS_GAME=<the game's bdat/common.bdat> it also checks the list of tables found by a label against it.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bdat_merge_test import ROOT, Table, write_file, read_file, mm3, clang   # noqa: E402
from gimk_ref import label_of   # noqa: E402

WEATHER, COND, POINTS, LANDING = (mm3(x) for x in (b'FLD_WeatherRefer', b'FLD_NameCondition', b'Litemlist1501',
                                                   b'FLD_FormationList'))
LOCATIONS, LOC_MENU, EVENTS, UNION, GUEST = 0xD12FB959, 0x06FBB0CF, 0x8BE24393, 0x9850FB7C, 0x7FF89852
H = {n: mm3(n.encode()) for n in ('ID', 'name', 'n', 'unionID')}
NAMED = 100   # the number the named row of each test is given


def game():
    return [
        Table(WEATHER, [(H['ID'], 9), (H['n'], 2)],
              [(mm3(b'w%d' % i), i) for i in range(4)] + [(mm3(b'g/x'), 4)]),   # the key a mod g's "x" would have
        Table(COND, [(H['ID'], 9), (H['n'], 2)], [(mm3(b'c%d' % i), i) for i in range(5)]),
        Table(POINTS, [(H['ID'], 9), (H['name'], 7), (H['n'], 2)],
              [(mm3(b'point%d' % i), b'point%d' % i, i) for i in range(5)]),
        Table(LANDING, [(H['ID'], 9), (H['n'], 2)], [(0, 1), (0, 2), (mm3(b'l'), 3)]),   # keys that repeat
        Table(LOCATIONS, [(H['ID'], 9), (H['name'], 7), (0x9759C6FA, 2)],
              [(mm3(b'LOC%d' % i), b'LOC%d' % i, i + 1) for i in range(5)]),
        Table(LOC_MENU, [(H['ID'], 9), (H['n'], 2)], [(mm3(b'm%d' % i), i) for i in range(5)]),
        # rows without a label, and two with another label's key
        Table(EVENTS, [(H['ID'], 9), (H['name'], 7), (H['n'], 2)],
              [(0, b'', 0), (0, b'', 1), (mm3(b'ev2'), b'ev2', 2), (mm3(b'ev5'), b'ev3', 3),
               (mm3(b'ev6'), b'ev5', 5)]),
        Table(UNION, [(H['ID'], 9), (H['unionID'], 7), (H['n'], 2)], [(mm3(b'uni0001'), b'uni0001', 1)]),
        Table(GUEST, [(H['ID'], 9), (H['n'], 2)], [(mm3(b'look'), 1)]),
        Table(mm3(b'NoKeys'), [(H['n'], 2)], [(1,), (2,)]),
    ]


def patch(*rows):
    return {'patch': True, 'rows': list(rows)}


def own(table, *rows, cols=(('ID', 9), ('n', 2))):
    return {'table': table, 'schema': [{'name': n, 'type': t} for n, t in cols], 'rows': list(rows)}


def row(name, table, number=NAMED, **more):
    return dict({'kind': 'row', 'name': name, 'table': '<%08X>' % table, 'number': number}, **more)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class RowKeys(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)
        cls.exe = cls.dir / ('bdat_merge_check' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-Wall', '-Werror', '-I%s' % rt, str(ROOT / 'tests/bdat_merge_check.c'),
                        str(rt / 'bdat_merge.c'), str(rt / 'gimk_merge.c'), '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_it(self, command, third, mods, ids, more, tables=None):
        """mods: {name: {stem: JSON object}}, highest priority first; ids: {name: entries}."""
        d = self.dir
        (d / 'game.bdat').write_bytes(write_file(tables or game()))
        (d / 'ids.json').write_text(json.dumps(ids or {}))
        args = [str(self.exe), command, str(d / 'game.bdat'), third, '--ids=' + str(d / 'ids.json'), *more]
        for name, files in mods.items():
            (d / name).mkdir(exist_ok=True)
            for stem, data in files.items():
                p = d / name / (stem + '.json')
                p.write_text(json.dumps(data))
                args.append('%s=%s' % (name, p))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def merge(self, mods, ids=None, *more, tables=None):
        lines = self.run_it('merge', str(self.dir / 'out.bdat'), mods, ids, more, tables)
        self.bytes = (self.dir / 'out.bdat').read_bytes()
        return {t.name: t for t in read_file(self.bytes)}, [x[5:] for x in lines if x.startswith('note ')]

    def added(self, tables, name):
        return tables[name].rows[len(next(t for t in game() if t.name == name).rows):]

    def has(self, notes, *parts):
        self.assertTrue(any(all(p in n for p in parts) for n in notes), '%s not in %s' % (parts, notes))

    def refused(self, stem, data, why, *more, ids=None):
        t, notes = self.merge({'a': {stem: data}}, ids, *more)
        self.has(notes, 'left out: a: its table %s.json is not used' % stem, why)
        return notes

    # ---- made keys

    def test_two_mods_rows_of_one_name_both_stay(self):
        w = {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': 30})}
        v = {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': 31})}
        t, notes = self.merge({'a': w, 'b': v})
        self.assertEqual(self.added(t, WEATHER), [(mm3(b'a/weather'), 30), (mm3(b'b/weather'), 31)])
        self.assertEqual(notes, [])

    def test_a_made_key_is_the_one_written_by_hand_with_the_mods_id(self):
        self.merge({'a': {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': 30})}})
        made = self.bytes
        self.merge({'a': {'FLD_WeatherRefer': patch({'ID': 'a/weather', 'n': 30})}})
        self.assertEqual(made, self.bytes)

    def test_the_id_is_mod_jsons_not_the_folders(self):
        w = {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': 30})}
        t, notes = self.merge({'a': w}, None, '--id=a:ashen-shoal')
        self.assertEqual(self.added(t, WEATHER), [(mm3(b'ashen-shoal/weather'), 30)])

    def test_a_named_row_needs_no_key(self):
        ids = {'a': [row('cond', COND, 6)], 'b': [row('cond', COND, 7)]}
        t, notes = self.merge({m: {'FLD_NameCondition': patch({'$name': 'cond', 'n': n})}
                               for m, n in (('a', 1), ('b', 2))}, ids)
        self.assertEqual([r[0] for r in self.added(t, COND)], [mm3(b'a/cond'), mm3(b'b/cond')])
        self.assertFalse([n for n in notes if 'key' in n], notes)

    def test_the_rows_of_a_mods_own_table(self):
        t, notes = self.merge({'a': {'hex': own('ModTable', {'$name': 'hex/1', 'n': 1}, {'$key': 'hex/2', 'n': 2},
                                                {'ID': 'by hand', 'n': 3})}})
        self.assertEqual(t[mm3(b'ModTable')].rows, [(mm3(b'a/hex/1'), 1), (mm3(b'a/hex/2'), 2), (mm3(b'by hand'), 3)])

    def test_a_table_whose_keys_repeat(self):
        f = {'FLD_FormationList': patch({'$key': 'land', 'n': 8})}
        t, notes = self.merge({'a': f, 'b': f})
        self.assertEqual(self.added(t, LANDING), [(mm3(b'a/land'), 8), (mm3(b'b/land'), 8)])
        self.refused('FLD_FormationList', patch({'$key': 'land', 'n': 8}, {'$key': 'land', 'n': 9}),
                     'row 1: another row has the key made of "land"')

    def test_where_tables_end_counts_rows_with_made_keys(self):
        f = {'a': {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': 30}, {'$key': 'more', 'n': 31})}}
        self.assertEqual(self.run_it('ends', '%08X' % WEATHER, f, None, ()), ['end %08X 8' % WEATHER])

    # ---- tables found by a label

    NO_LABEL = 'row 0: no name; an added row of this table is found by it'

    def test_a_label_is_the_key(self):
        f = {'Litemlist1501': patch({'name': 'my_point', 'n': 9})}
        t, notes = self.merge({'a': f})
        self.assertEqual(self.added(t, POINTS), [(mm3(b'my_point'), b'my_point', 9)])
        made = self.bytes
        self.merge({'a': {'Litemlist1501': patch({'ID': 'my_point', 'name': 'my_point', 'n': 9})}})
        self.assertEqual(made, self.bytes)

    def test_a_label_the_game_has_is_that_row(self):
        t, notes = self.merge({'a': {'Litemlist1501': patch({'name': 'point3', 'n': 99})}})
        self.assertEqual(self.added(t, POINTS), [])
        self.assertEqual(t[POINTS].rows[3], (mm3(b'point3'), b'point3', 99))

    def test_a_label_and_a_made_key(self):
        self.refused('Litemlist1501', patch({'$key': 'x', 'name': 'my_point'}),
                     'row 0: $key in a table whose rows are found by their label; leave it out')
        self.refused('Litemlist1501', patch({'n': 1}), self.NO_LABEL)
        self.refused('Litemlist1501', patch({'$name': 'p', 'n': 1}), self.NO_LABEL, ids={'a': [row('p', POINTS)]})

    def test_a_table_of_labels_whose_keys_repeat_or_are_not_the_labels(self):
        f = {'8BE24393': patch({'name': 'ev2', 'n': 22}, {'name': 'ev3', 'n': 33}, {'name': 'ev4', 'n': 4},
                               {'name': 'ev4', 'n': 44})}
        t, notes = self.merge({'a': f})
        self.assertEqual(t[EVENTS].rows, [(0, b'', 0), (0, b'', 1), (mm3(b'ev2'), b'ev2', 22),
                                          (mm3(b'ev5'), b'ev3', 33), (mm3(b'ev6'), b'ev5', 5),
                                          (mm3(b'ev4'), b'ev4', 44)])
        self.assertEqual(notes, [])
        t, notes = self.merge({'a': {'8BE24393': patch({'name': 'ev5', 'n': 55})}})   # its hash is ev3's key
        self.assertEqual([r[2] for r in t[EVENTS].rows], [0, 1, 2, 3, 55])
        self.refused('8BE24393', patch({'name': 'ev6', 'n': 6}),
                     'row 0: another row has the key made of its label "ev6"; give it another label')
        meet = patch(*({'name': '%s/%s' % x} for x in self.MEET.items()))   # two new labels of one hash
        for table in ('8BE24393', 'Litemlist1501'):
            self.refused(table, meet, 'row 1: another row has the key made of its label "b/row103722"')

    def test_a_named_row_with_a_label_the_table_has(self):
        self.refused('Litemlist1501', patch({'$name': 'p', 'name': 'point3'}),
                     'row 0: a row with $name is a new row, and its label "point3" is one the table has',
                     ids={'a': [row('p', POINTS)]})

    def test_a_name_starts_no_line_of_the_report(self):
        f = patch({'$key': 'x\nleft out: b: no'}, {'$key': 'x\nleft out: b: no'})
        self.refused('FLD_WeatherRefer', f, 'the key made of "x left out: b: no"')

    def test_npc_union_has_its_own_label_column(self):
        f = patch({'unionID': 'uni9999', 'n': 9}, {'unionID': 'uni0001', 'n': 5})
        t, notes = self.merge({'a': {'npc_union': f}})
        self.assertEqual(t[UNION].rows, [(mm3(b'uni0001'), b'uni0001', 5), (mm3(b'uni9999'), b'uni9999', 9)])
        self.refused('npc_union', patch({'$key': 'x', 'n': 1}), "the key is made of the row's unionID")

    def test_a_table_found_by_its_key(self):
        why = "row 0: the game finds this table's rows by their key; write it (its first column)"
        self.refused('MNU_GuestNpc', patch({'$key': 'x', 'n': 1}), why)
        self.refused('MNU_GuestNpc', patch({'$name': 'x', 'n': 1}), why, ids={'a': [row('x', GUEST)]})
        t, notes = self.merge({'a': {'MNU_GuestNpc': patch({'ID': 'my_look', 'n': 2})}})
        self.assertEqual(self.added(t, GUEST), [(mm3(b'my_look'), 2)])

    def test_a_sets_item_list(self):
        cols = (('ID', 9), ('name', 7), ('n', 2))
        ids = {'a': [{'kind': 'set', 'name': 's', 'number': 20000}]}
        t, notes = self.merge({'a': {'items': own('Litemlist@set:s', {'name': 'p1', 'n': 1}, cols=cols)}}, ids)
        self.assertEqual(t[mm3(b'Litemlist20000')].rows, [(mm3(b'p1'), b'p1', 1)])
        self.refused('items', own('Litemlist@set:s', {'$key': 'p1', 'name': 'p1', 'n': 1}, cols=cols),
                     'row 0: $key in a table whose rows are found by their label', ids=ids)

    def test_a_location_and_its_menu_row(self):
        label = label_of('a', 'loc/shore')
        ids = {'a': [row('loc/shore', LOCATIONS, 6)]}
        t, notes = self.merge({'a': {'D12FB959': patch({'$name': 'loc/shore', 'name': '@label:loc/shore'}),
                                     '06FBB0CF': patch({'$name': 'loc/shore', 'n': 5})}}, ids)
        self.assertEqual(self.added(t, LOCATIONS), [(mm3(label.encode()), label.encode(), 6)])
        self.assertEqual(self.added(t, LOC_MENU), [(mm3(b'a/loc/shore'), 5)])
        self.refused('D12FB959', patch({'$name': 'loc/shore'}), self.NO_LABEL, ids=ids)

    # ---- rows left out

    def test_rows_that_cant_have_a_made_key(self):
        w = 'FLD_WeatherRefer'
        self.refused(w, patch({'$key': 'x', '$id': 2}), 'row 0: a row with $key is a new row (no $id)')
        self.refused(w, patch({'$key': 'x', 'ID': 'y'}), "row 0: $key beside the table's key (its first column)")
        self.refused(w, patch({'n': 2}), "row 0: an added row gives the table's key (its first column), or \"$key\"")
        for bad in ('', 5, 'x' * 96):
            self.refused(w, patch({'$key': bad}), 'row 0: $key is not a name of 1 to 95 bytes')
        self.refused(w, patch({'$key': 'x'}), "row 0: a key is made of the mod's id, and it has no mod.json", '--id=a:')
        self.refused('NoKeys', patch({'$key': 'x', 'n': 2}), 'row 0: $key in a table without keys')
        self.refused('FLD_NameCondition', patch({'$name': 'c', '$key': 'x'}), 'row 0: $key beside $name',
                     ids={'a': [row('c', COND)]})
        self.refused('hex', own('ModTable', {'$key': 'x', 'ID': 'y', 'n': 1}), "row 0: $key beside the table's key")
        self.refused('hex', own('ModTable', {'$id': 1, '$key': 'x', 'n': 1}),
                     'row 0: $key is for rows of a new table')
        self.refused('hex', own('ModTable', {'$key': 'x', 'n': 1}, {'$key': 'x', 'n': 1}),
                     'row 1: another row has the key made of "x"; give it another name')
        self.refused('hex', own('ModTable', {'$name': 'x', 'n': 1}, {'$key': 'x', 'n': 1}),
                     'another row has the key made of "x"; give it another name')
        self.refused('hex', own('ModTable', {'$key': 'x', '$name': 'y', 'n': 1}), 'row 0: $key beside $name')
        self.refused('hex', own('ModTable', {'$key': 'x', 'n': 1}, cols=(('n', 2),)), 'row 0: $key in a table without')
        # a key the schema's column name doesn't reach is not made up for
        self.refused('hex', own('ModTable', {'$name': 'x', '<%08X>' % H['ID']: 'y', 'n': 1}), 'no value for column 0')
        self.refused('hex', own('ModTable', {'n': 1}), 'row 1: no value for column 0')

    def test_one_name_twice(self):
        w = 'FLD_WeatherRefer'
        twice = 'row 1: another row has the key made of "x"; give it another name'
        self.refused(w, patch({'$key': 'x'}, {'$key': 'x'}), twice)
        self.refused('FLD_NameCondition', patch({'$name': 'x'}, {'$key': 'x'}), twice, ids={'a': [row('x', COND)]})
        self.refused(w, patch({'ID': 'a/x'}, {'$key': 'x'}), twice)
        self.refused(w, patch({'$key': 'x'}, {'ID': 'a/x'}),
                     "row 1: its key is the one made of another added row's name")

    def test_a_made_key_that_is_a_game_rows(self):
        self.refused('FLD_WeatherRefer', patch({'$key': 'x'}), 'row 0: another row has the key made of "x"', '--id=a:g')

    # ---- keys of two mods that meet: these names have one hash, 0xB6F828A0

    MEET = {'a': 'row72886', 'b': 'row103722'}
    THIRD = 'row4917745504'   # and c's

    def test_two_made_keys_that_meet_both_stay(self):
        self.assertEqual(mm3(b'a/row72886'), mm3(b'b/row103722'))
        t, notes = self.merge({m: {'FLD_WeatherRefer': patch({'$key': k, 'n': ord(m)})} for m, k in self.MEET.items()})
        rows = self.added(t, WEATHER)
        self.assertEqual([r[1] for r in rows], [ord('a'), ord('b')])
        self.assertEqual(rows[0][0], 0xB6F828A0)
        self.assertNotEqual(rows[1][0], 0xB6F828A0)
        self.has(notes, 'caveat: b: table %08X: its added row (key B6F828A0) gets key %08X' % (WEATHER, rows[1][0]))

    def test_two_named_rows_whose_keys_meet(self):
        ids = {'a': [row(self.MEET['a'], COND, 7)], 'b': [row(self.MEET['b'], COND, 6)]}
        t, notes = self.merge({m: {'FLD_NameCondition': patch({'$name': k, 'n': ord(m)})}
                               for m, k in self.MEET.items()}, ids)
        rows = self.added(t, COND)
        self.assertEqual([r[1] for r in rows], [ord('b'), ord('a')])
        self.assertEqual(rows[1][0], 0xB6F828A0)   # the higher mod's keeps it, whatever the numbers
        self.assertNotEqual(rows[0][0], 0xB6F828A0)

    def test_three_mods_and_one_between_two_that_meet(self):
        self.assertEqual(mm3(b'c/%s' % self.THIRD.encode()), 0xB6F828A0)
        names = dict(self.MEET, c=self.THIRD)
        files = {m: {'FLD_WeatherRefer': patch({'$key': 'own', 'n': 1}, {'$key': k, 'n': ord(m)})}
                 for m, k in names.items()}
        files = {'a': files['a'], 'other': {'FLD_WeatherRefer': patch({'$key': 'own', 'n': 2})}, 'b': files['b'],
                 'hand': {'FLD_WeatherRefer': patch({'ID': 'by hand', 'n': 3})}, 'c': files['c']}
        t, notes = self.merge(files, None, '--id=hand:')
        rows = self.added(t, WEATHER)
        self.assertEqual([r[1] for r in rows], [1, ord('a'), 2, 1, ord('b'), 3, 1, ord('c')])
        self.assertEqual(len({r[0] for r in rows}), 8)
        self.assertEqual(rows[1][0], 0xB6F828A0)
        self.assertEqual(sum('gets key' in n for n in notes), 2)

    def test_a_key_by_hand_still_goes_by_priority(self):
        hand = {'FLD_WeatherRefer': patch({'ID': 'b/weather', 'n': 1})}
        made = {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': 2})}
        t, notes = self.merge({'a': hand, 'b': made})
        self.assertEqual(self.added(t, WEATHER), [(mm3(b'b/weather'), 1)])
        self.has(notes, "priority: table %08X: added row" % WEATHER, "a's, not b's")

    def test_two_folders_of_one_mod_id_are_one_mod(self):
        f = lambda n: {'FLD_WeatherRefer': patch({'$key': 'weather', 'n': n})}
        t, notes = self.merge({'a': f(1), 'b': f(2)}, None, '--id=b:a')
        self.assertEqual(self.added(t, WEATHER), [(mm3(b'a/weather'), 1)])

    def test_a_key_column_given_twice(self):   # by name and by hash: the last one is the key
        h = '<%08X>' % H['ID']
        t, notes = self.merge({'a': {'FLD_WeatherRefer': patch({'ID': 'new', 'n': 50, h: 'w1'})}})
        self.assertEqual(self.added(t, WEATHER), [])
        self.assertEqual(t[WEATHER].rows[1], (mm3(b'w1'), 50))
        self.refused('FLD_WeatherRefer', patch({'$id': 1, 'ID': 'w1', h: 'other'}), 'a row with $id keeps its key')

    # ---- the list of tables

    def listed(self):
        """The game's tables, and the names of those LABEL_TABLES has."""
        path = os.environ.get('XCX_ROW_KEYS_GAME')
        if not path:
            self.skipTest('XCX_ROW_KEYS_GAME not set')
        src = (ROOT / 'runtime/bdat_merge.c').read_text(encoding='utf-8')
        block = re.search(r'LABEL_TABLES\[\] = \{(.*?)\n\};', src, re.S).group(1)
        listed = {int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})u', block)} | {LOCATIONS, UNION}
        return read_file(Path(path).read_bytes()), listed

    def test_the_label_tables_are_the_games(self):
        tables, listed = self.listed()
        self.assertEqual(listed - {t.name for t in tables}, set())
        kinds = {tuple(t.cols) for t in tables if t.name in listed}
        for t in tables:
            label = H['unionID'] if t.name == UNION else H['name']
            c = next((i for i, (h, ty) in enumerate(t.cols) if ty == 7 and h == label), None)
            if t.name in listed:
                self.assertTrue(c is not None and t.cols[0][1] == 9, '%08X' % t.name)
                continue
            # no table of the same columns as a listed one, and none whose keys are its texts' hashes, is missing
            self.assertNotIn(tuple(t.cols), kinds, '%08X' % t.name)
            texts = [(r[0], r[c]) for r in t.rows if r[c]] if c is not None else []
            self.assertFalse(texts and sum(mm3(s) == k for k, s in texts) > len(texts) / 2, '%08X' % t.name)

    def test_the_key_columns_are_the_games(self):
        # KEY_COL and KEY_COL2: the first column of every table, and of no table another one (the check of keys written
        # by hand tells the column by its name alone; the English text file beside common.bdat is looked at too)
        tables, _ = self.listed()
        text = Path(os.environ['XCX_ROW_KEYS_GAME']).parent / 'us/common_ms.bdat'
        for t in tables + (read_file(text.read_bytes()) if text.exists() else []):
            self.assertEqual(t.cols[0][1], 9, '%08X' % t.name)
            self.assertEqual([i for i, (h, _) in enumerate(t.cols) if h in (H['ID'], 0x8C7DD24D)], [0], '%08X' % t.name)

    def test_every_label_of_the_games_finds_its_own_row(self):
        tables, listed = self.listed()
        tables = [t for t in tables if t.name in listed]
        files, want = {}, {}
        for t in tables:
            label = next(i for i, (h, ty) in enumerate(t.cols) if h == H['unionID' if t.name == UNION else 'name'])
            c = next(i for i, (h, ty) in enumerate(t.cols) if i and ty in (1, 2, 3))   # a whole number to change
            at = {}
            for r, cells in enumerate(t.rows):
                if cells[label]:
                    at.setdefault(cells[label], r)
            files['%08X' % t.name] = patch(*({'<%08X>' % t.cols[label][0]: s.decode(), '<%08X>' % t.cols[c][0]: r % 100}
                                             for s, r in at.items()))
            rows = [list(r) for r in t.rows]
            for r in at.values():
                rows[r][c] = r % 100
            want[t.name] = [tuple(r) for r in rows]
        out, notes = self.merge({'a': files}, tables=tables)
        self.assertFalse([n for n in notes if 'left out' in n])
        for name, rows in want.items():
            self.assertEqual(out[name].rows, rows, '%08X' % name)


if __name__ == '__main__':
    unittest.main()
