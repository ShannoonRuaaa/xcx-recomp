"""Rows of another mod (runtime/bdat_merge.c, docs/mod-ids.md "Rows of another mod"): "$of": "<mod id>/<name>" in a
table of only some rows changes a row that mod adds by name. Made-up tables, as tests/row_keys_test.py has them.

    python tests/row_of_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import row_keys_test as rk   # noqa: E402
from row_keys_test import COND, H, POINTS, WEATHER, own, patch, row   # noqa: E402
from bdat_merge_test import Table, mm3, clang, write_file   # noqa: E402

TEXT = mm3(b'FLD_Text')
W = 'FLD_WeatherRefer'


def game():
    return rk.game() + [Table(TEXT, [(H['ID'], 9), (H['name'], 7), (H['n'], 2)],
                              [(mm3(b't%d' % i), b'text %d' % i, i) for i in range(4)])]


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class RowOf(unittest.TestCase):
    setUpClass = classmethod(rk.RowKeys.setUpClass.__func__)
    tearDownClass = classmethod(rk.RowKeys.tearDownClass.__func__)
    run_it = rk.RowKeys.run_it
    has = rk.RowKeys.has

    def merge(self, mods, ids=None, *more):
        return rk.RowKeys.merge(self, mods, ids, *more, tables=game())

    def texts(self, t):
        return [r[1:] for r in t[TEXT].rows[4:]]

    OWNER = {'FLD_Text': patch({'$key': 'hello', 'name': 'Hello', 'n': 7}, {'$key': 'bye', 'name': 'Bye', 'n': 8})}

    def translation(self, text='Bonjour', of='owner/hello'):
        return {'FLD_Text': patch({'$of': of, 'name': text})}

    def test_over_and_under_its_owner(self):
        for mods in ({'fr': self.translation(), 'owner': self.OWNER}, {'owner': self.OWNER, 'fr': self.translation()}):
            t, notes = self.merge(mods)
            self.assertEqual(self.texts(t), [(b'Bonjour', 7), (b'Bye', 8)])
            self.assertEqual(notes, ['patched: fr: table %08X: 1 row of owner' % TEXT])

    def test_a_named_row_and_its_number(self):
        ids = {'owner': [row('cond', COND, 9)], 'fix': []}
        for order in (('owner', 'fix'), ('fix', 'owner')):
            files = {'owner': {'FLD_NameCondition': patch({'$name': 'cond', 'n': 1})},
                     'fix': {'FLD_NameCondition': patch({'$of': 'owner/cond', 'n': 2})}}
            t, notes = self.merge({m: files[m] for m in order}, ids)
            self.assertEqual(t[COND].rows[8], (mm3(b'owner/cond'), 2))

    def test_the_patching_mods_own_names_in_its_cells(self):
        ids = {'owner': [row('cond', COND, 6)], 'fix': [row('mine', COND, 8)]}
        t, notes = self.merge({'owner': {W: patch({'$key': 'w', 'n': 1})},
                               'fix': {W: patch({'$of': 'owner/w', 'n': '@row:mine'}),
                                       'FLD_NameCondition': patch({'$name': 'mine', 'n': 5})}}, ids)
        self.assertEqual(t[WEATHER].rows[-1], (mm3(b'owner/w'), 8))

    def test_beside_rows_of_its_own_and_other_mods(self):
        t, notes = self.merge({'fix': {W: patch({'$key': 'a', 'n': 50}, {'$of': 'owner/w', 'n': 2}, {'$id': 1, 'n': 9})},
                               'owner': {W: patch({'$key': 'v', 'n': 3}, {'$key': 'w', 'n': 1})},
                               'third': {W: patch({'$key': 'w', 'n': 4}, {'$id': 2, 'n': 8})}})
        rows = {r[0]: r[1] for r in t[WEATHER].rows}
        self.assertEqual([rows[mm3(x)] for x in (b'fix/a', b'owner/v', b'owner/w', b'third/w', b'w0', b'w1')],
                         [50, 3, 2, 4, 9, 8])

    def test_a_row_whose_key_was_settled(self):
        # two names whose keys meet: the lower mod's row gets another key, and is still the row of its name
        a, b = self.meeting()
        t, notes = self.merge({'one': {W: patch({'$key': a, 'n': 1})}, 'two': {W: patch({'$key': b, 'n': 2})},
                               'fix': {W: patch({'$of': 'two/' + b, 'n': 20}, {'$of': 'one/' + a, 'n': 10})}})
        self.assertEqual([r[1] for r in t[WEATHER].rows[5:]], [10, 20])
        self.has(notes, 'caveat: two', 'gets key')

    def meeting(self):
        seen = {}
        for i in range(200000):
            seen[mm3(b'one/%d' % i)] = i
        for i in range(2000000):
            if mm3(b'two/%d' % i) in seen:
                return str(seen[mm3(b'two/%d' % i)]), str(i)
        self.fail('no two names meet')

    def test_two_mods_change_one_row(self):
        mods = {'hi': self.translation('Salut'), 'owner': self.OWNER,
                'lo': {'FLD_Text': patch({'$of': 'owner/hello', 'name': 'Bonjour', 'n': 70})}}
        t, notes = self.merge(mods)
        self.assertEqual(self.texts(t)[0], (b'Salut', 70))
        self.has(notes, 'priority: table %08X' % TEXT, "hi's value, not lo's")
        t, notes = self.merge(dict(mods, hi=self.translation('Bonjour')))   # alike: nothing to settle
        self.assertFalse([n for n in notes if n.startswith('priority')], notes)

    def test_a_row_twice_in_one_file(self):
        t, notes = self.merge({'owner': self.OWNER, 'fix': {'FLD_Text': patch(
            {'$of': 'owner/hello', 'name': 'one', 'n': 1}, {'$of': 'owner/hello', 'name': 'two'})}})
        self.assertEqual(self.texts(t)[0], (b'two', 1))
        self.assertEqual(notes, ['patched: fix: table %08X: 1 row of owner' % TEXT])

    def test_the_owner_off_or_without_the_row(self):
        fix = {'FLD_Text': patch({'$of': 'owner/hello', 'name': 'a'}, {'$of': 'owner/gone', 'name': 'b'},
                                 {'$of': 'owner/lost', 'name': 'c'}, {'$id': 1, 'name': 'used'})}
        t, notes = self.merge({'fix': fix})
        self.assertEqual((len(t[TEXT].rows), t[TEXT].rows[0][1]), (4, b'used'))
        self.assertEqual(len(notes), 1, notes)
        self.has(notes, 'left out: fix', '"owner/hello" and 2 more', 'that mod is off')
        t, notes = self.merge({'fix': fix, 'owner': self.OWNER})
        self.assertEqual(self.texts(t)[0], (b'a', 7))
        self.has(notes, 'left out: fix', '"owner/gone" and 1 more', 'no row that mod adds')

    def test_rows_of_many_mods_that_are_off(self):
        t, notes = self.merge({'fix': {W: patch(*[{'$of': 'm%d/x' % i, 'n': 1} for i in range(30)])}})
        self.assertEqual(len(notes), 9, notes)
        self.has(notes, '22 more of its rows for other mods')

    def test_a_file_that_is_not_used_leaves_nothing(self):
        # a good row before a bad one, in the patching mod and in the owner
        good, bad = {'$of': 'owner/hello', 'name': 'no'}, {'$of': 'owner/hello', 'nope': 1}
        t, notes = self.merge({'fix': {'FLD_Text': patch(good, bad)}, 'owner': self.OWNER})
        self.assertEqual(self.texts(t)[0], (b'Hello', 7))
        self.assertEqual(len(notes), 1, notes)
        owner = {'FLD_Text': patch({'$key': 'hello', 'name': 'Hello'}, {'$key': 'x', 'nope': 1}),
                 W: patch({'$key': 'w', 'n': 1})}
        t, notes = self.merge({'fix': {'FLD_Text': patch(good)}, 'owner': owner})
        self.assertEqual(len(t[TEXT].rows), 4)
        self.has(notes, 'left out: fix', 'no row that mod adds')

    def test_one_name_on_two_rows_of_the_owner(self):
        # a key written by hand keeps the two keys apart, but the name would be two rows
        t, notes = self.merge({'owner': {'FLD_NameCondition': patch({'$name': 'x', 'ID': 'hand', 'n': 1},
                                                                    {'$key': 'x', 'n': 2})}},
                              {'owner': [row('x', COND, 6)]})
        self.has(notes, 'left out: owner', 'row 1: another row has the name "x"')

    def full(self, name, change):
        tables = game()
        change(next(t for t in tables if t.name == TEXT))
        (self.dir / name).mkdir(exist_ok=True)
        p = self.dir / name / 'full.bdat'
        p.write_bytes(write_file(tables))
        return '%s=%s' % (name, p)

    def test_an_owner_with_a_whole_copy_too(self):
        more = self.full('owner', lambda t: t.rows.extend([(mm3(b'f1'), b'full 1', 1), (mm3(b'f2'), b'full 2', 2)]))
        t, notes = self.merge({'fix': self.translation(), 'owner': self.OWNER}, None, more)
        self.assertEqual([r[0] for r in self.texts(t)], [b'full 1', b'full 2', b'Bonjour', b'Bye'])

    def test_an_owner_whose_copy_has_other_columns(self):
        def wider(t):
            t.cols[1:2] = [(mm3(b'other'), 7)]
        more = self.full('owner', wider)
        own_rows = {'FLD_Text': patch({'$key': 'hello', 'other': 'Hello', 'n': 7})}
        t, notes = self.merge({'owner': own_rows, 'fix': {'FLD_Text': patch({'$of': 'owner/hello', 'name': 'x', 'n': 9})}},
                              None, more)
        self.has(notes, 'left out: fix', 'that copy has other columns')
        self.assertEqual(t[TEXT].rows[-1][1:], (b'Hello', 9))

    def test_two_folders_of_one_mod_id(self):
        t, notes = self.merge({'new': self.OWNER, 'old': self.OWNER, 'fix': self.translation()}, None,
                              '--id=new:owner', '--id=old:owner')
        self.assertEqual(self.texts(t), [(b'Bonjour', 7), (b'Bye', 8)])

    def test_a_row_of_another_table_is_not_it(self):
        t, notes = self.merge({'fix': {W: patch({'$of': 'owner/hello', 'n': 1})}, 'owner': self.OWNER})
        self.has(notes, 'left out: fix', 'no row that mod adds to the table')
        self.assertEqual(len(t[WEATHER].rows), 5)

    def test_english_standing_in(self):
        owner, en, fr = self.OWNER, self.translation('Hi'), self.translation('Salut')
        e = ['--english=fix:FLD_Text', '--english=owner:FLD_Text']
        # the fix and the owner both in English: it applies; the owner translated: its own text stays
        self.assertEqual(self.texts(self.merge({'fix': en, 'owner': owner}, None, *e)[0])[0][0], b'Hi')
        t, notes = self.merge({'fix': en, 'owner': owner}, None, e[0])
        self.assertEqual((self.texts(t)[0][0], len(notes)), (b'Hello', 1), notes)
        self.has(notes, 'patched: fix', '1 English row not used, as owner has it')
        # a translation wins over an English fix, whatever the order
        for order in (('fix', 'fr'), ('fr', 'fix')):
            files = {'fix': en, 'fr': fr}
            t, notes = self.merge(dict({m: files[m] for m in order}, owner=owner), None, *e)
            self.assertEqual(self.texts(t)[0][0], b'Salut')
            self.assertFalse([n for n in notes if n.startswith('priority')], notes)
            self.assertEqual(notes, ['patched: fr: table %08X: 1 row of owner' % TEXT])   # not the fix's

    def test_the_id_is_mod_jsons(self):
        t, notes = self.merge({'folder': self.OWNER, 'fr': self.translation(of='ashen/hello')}, None,
                              '--id=folder:ashen')
        self.assertEqual(self.texts(t)[0][0], b'Bonjour')

    def test_a_name_with_a_slash(self):
        t, notes = self.merge({'owner': {W: patch({'$key': 'a/b/c', 'n': 1})},
                               'fix': {W: patch({'$of': 'owner/a/b/c', 'n': 2})}})
        self.assertEqual(t[WEATHER].rows[-1][1], 2)

    def test_a_row_of_a_table_of_labels(self):
        t, notes = self.merge({'owner': {'Litemlist1501': patch({'$name': 'p', 'name': 'mine', 'n': 1})},
                               'fix': {'Litemlist1501': patch({'$of': 'owner/p', 'n': 2})}},
                              {'owner': [row('p', POINTS, 5)]})
        self.assertEqual(t[POINTS].rows[-1], (mm3(b'mine'), b'mine', 2))

    def test_a_row_whose_key_spells_a_name(self):
        # "<mod id>/<name>" by hand, as a mod made for 0.2.0 may have it, is the key of that name
        for fix in ('above', 'below'):
            files = {'fix': {W: patch({'$of': 'owner/a/w', 'n': 2})},
                     'owner': {W: patch({'ID': 'owner/a/w', 'n': 1}, {'ID': 'other', 'n': 3})}}
            t, notes = self.merge(files if fix == 'above' else dict(reversed(files.items())))
            self.assertEqual([r[1] for r in t[WEATHER].rows[5:]], [2, 3])
        t, notes = self.merge({'fix': {W: patch({'$of': 'owner/other', 'n': 2})}, 'owner': files['owner']})
        self.has(notes, 'left out: fix', 'no row that mod adds')
        # also the key of a row with a name of its own, and one written as its hash too
        own = {'FLD_NameCondition': patch({'$name': 'x', 'ID': 'owner/y', 'n': 1})}
        for of in ('owner/x', 'owner/y'):
            t, notes = self.merge({'fix': {'FLD_NameCondition': patch({'$of': of, 'n': 7})}, 'owner': own},
                                  {'owner': [row('x', COND, 6)], 'fix': []})
            self.assertIn((mm3(b'owner/y'), 7), t[COND].rows, notes)
        rows = {'ID': '<%08X>' % mm3(b'owner/z'), 'n': 1}, {'ID': 'owner/z', 'n': 2}
        for order in (rows, rows[::-1]):
            t, notes = self.merge({'fix': {W: patch({'$of': 'owner/z', 'n': 7})}, 'owner': {W: patch(*order)}})
            self.assertEqual([r[1] for r in t[WEATHER].rows[5:]], [7], notes)
        # edited once more in its own file: one row still
        t, notes = self.merge({'owner': {W: patch({'ID': 'owner/w', 'n': 1}, {'ID': 'owner/w', 'n': 4})},
                               'fix': {'FLD_NameCondition': patch({'$id': 1, 'n': 1})}})
        self.assertEqual([r[1] for r in t[WEATHER].rows[5:]], [4])

    def test_keys_that_spell_one_name_never_leave_a_file_out(self):
        fix = {'$id': 1, 'n': 1}
        # keys may repeat here: both rows stay, and "$of" names the first
        for rows in ([{'ID': 'owner/land', 'n': 6}, {'ID': 'owner/land', 'n': 7}],
                     [{'$key': 'land', 'n': 6}, {'ID': 'owner/land', 'n': 7}]):
            own = {'FLD_FormationList': patch(*rows)}
            t, notes = self.merge({'owner': own, 'fix': {'FLD_NameCondition': patch(fix)}})
            self.assertEqual([r[1] for r in t[rk.LANDING].rows[3:]], [6, 7], notes)
            t, notes = self.merge({'owner': own, 'fix': {'FLD_FormationList': patch({'$of': 'owner/land', 'n': 9})}})
            self.assertEqual([r[1] for r in t[rk.LANDING].rows[3:]], [9, 7], notes)
        # a table of labels: the key by hand spells the name of a row with another label
        rows = {'$name': 'x', 'name': 'ev7', 'n': 6}, {'ID': 'owner/x', 'name': 'ev8', 'n': 7}
        for order in (rows, rows[::-1]):
            t, notes = self.merge({'owner': {'%08X' % rk.EVENTS: patch(*order)}, 'fix': {'FLD_NameCondition': patch(fix)}},
                                  {'owner': [row('x', rk.EVENTS, 6)], 'fix': []})
            self.assertLessEqual({(b'ev7', 6), (b'ev8', 7)}, {r[1:] for r in t[rk.EVENTS].rows}, notes)

    def test_an_owner_with_many_rows_of_long_text(self):
        rows = [{'$key': 'k%d' % i, 'name': 'text %d ' % i + 'x' * 300, 'n': i} for i in range(400)]
        fix = [{'$of': 'owner/k%d' % i, 'name': 'new %d ' % i + 'y' * 400} for i in range(0, 400, 2)]
        t, notes = self.merge({'fix': {'FLD_Text': patch(*fix)}, 'owner': {'FLD_Text': patch(*rows)}})
        got = self.texts(t)
        self.assertEqual([g[0][:8] for g in got[:4]], [b'new 0 yy', b'text 1 x', b'new 2 yy', b'text 3 x'])
        self.assertEqual([g[1] for g in got], list(range(400)))

    def test_where_tables_end_counts_no_row(self):
        lines = self.run_it('ends', '%08X' % WEATHER, {'a': {W: patch({'$of': 'b/x', 'n': 1})}}, None, [], game())
        self.assertTrue(lines and lines[-1].split()[-1] == '6', lines)

    def test_rows_that_cant_be(self):
        for bad, why in (({'$of': 'owner', 'n': 1}, '$of is not'), ({'$of': '/x', 'n': 1}, '$of is not'),
                         ({'$of': 'owner/', 'n': 1}, '$of is not'), ({'$of': 5, 'n': 1}, '$of is not'),
                         ({'$of': 'owner/' + 'x' * 96, 'n': 1}, '$of is not'),
                         ({'$of': '\u00e9' * 40 + '/w', 'n': 1}, '$of is not'),
                         ({'$of': 'x' * 65 + '/w', 'n': 1}, '$of is not'),
                         ({'$of': 'owner/w', '$id': 1, 'n': 1}, 'no $id, $name or $key'),
                         ({'$of': 'owner/w', '$key': 'w', 'n': 1}, 'no $id, $name or $key'),
                         ({'$of': 'owner/w', '$name': 'w', 'n': 1}, 'no $id, $name or $key'),
                         ({'$of': 'owner/w', 'ID': 'x', 'n': 1}, "the row's key is its mod's"),
                         ({'$of': 'a/w', 'n': 1}, 'names a row of this mod'),
                         ({'$of': 'owner/w', 'nope': 1}, 'no column of that name'),
                         ({'$of': 'owner/w', 'n': 'x'}, 'not a value of its type'),
                         ({'$of': 'owner/w', 'n': '@row:x'}, 'column n:'),
                         ({'$of': 'owner/w'}, 'changes no column')):
            t, notes = self.merge({'a': {W: patch(bad)}, 'owner': {W: patch({'$key': 'w', 'n': 1})}})
            self.has(notes, 'left out: a: its table %s.json is not used' % W, why)
            self.assertEqual(t[WEATHER].rows[-1][1], 1)
        for stem, cell, why in (('Litemlist1501', 'name', "the row's label"), ('FLD_Location', '<9759C6FA>', 'own number')):
            t, notes = self.merge({'a': {stem: patch({'$of': 'owner/w', cell: 1 if cell[0] == '<' else 'x'})}})
            self.has(notes, 'left out: a: its table %s.json is not used' % stem, why)
        t, notes = self.merge({'a': {'t': own('ModTable', {'$of': 'owner/w', 'ID': 'x', 'n': 1})}})
        self.has(notes, '$of is for a table of only some rows')


if __name__ == '__main__':
    unittest.main()
