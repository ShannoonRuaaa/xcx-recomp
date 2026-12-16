"""The mod docs/making-a-region-mod.md builds, taken from the guide itself: every JSON block that follows a line with
its file's path is written as that file, and the real code looks at the result. The check for numbers of a mod's own
(runtime/mod_strict.c) lets it load, the data table merge and the placement merge take all of it, alone and beside a
second mod that has the same names inside, and the reason lines the guide explains are the ones the check says.

The game's tables are made up here: the columns the guide's rows use, with rows of nothing in particular. With
XCX_GUIDE_GAME=<folder with the game's common.bdat and common_ms.bdat> the same merges also run on those.

    python tests/region_guide_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import re
import struct
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
from bdat_merge_test import Table, clang, mm3, read_file, write_file   # noqa: E402
from gimk_merge_test import gimk, group   # noqa: E402
from gimk_ref import Gimk, label_of   # noqa: E402
import mod_strict_test as strict   # noqa: E402 (by module, so its own tests don't run here too)
from mod_strict_test import game as strict_game, patch, raster, zones   # noqa: E402
GUIDE = (ROOT / 'docs/making-a-region-mod.md').read_text(encoding='utf-8')
MOD = 'ashen-shoal'
KINDS = {'region': 'regions', 'flag': 'flags', 'reward': 'rewards', 'site': 'sites'}
COMMON, TEXT, SET = 'romfs/bdat/common/', 'romfs/bdat/us/common_ms/', 'romfs/gimmick/@shoal/'
# The game's tables the guide adds to: their first row's number, and each column the guide's rows fill with its type (1
# to 3 whole numbers of 1, 2 and 4 bytes, 4 to 6 the same with a sign, 7 text, 8 a fraction, 9 a key). A value of
# another type makes the merge leave the whole file out, so these are the game's own types.
TABLES = {
    '097D1D32': (1, '<DBEA0DF4>:9 <70F37937>:3'),
    '1035774A': (1, '<DBEA0DF4>:9 <70F37937>:3 <7B2A0557>:8'),
    'BTL_EnBook': (1, 'ID:9 <6AD989F7>:2 <BEF6C870>:2'),
    'BTL_EnBookZone': (1, 'ID:9 ZoneID:1'),
    'CHR_EnList': (0, 'ID:9 Name:2 ZoneID:1 BookID:2 LvMin:1 LvMax:1'),
    'FLD_FieldNameList': (1,
        'ID:9 name:2 nameCondition:2 zoneNo:2 <624D37A7>:7 map:7 <4254AA95>:1 flg:2 '
        '<0183F0E1>:7 <00DC74F8>:7 <206A03FE>:2 <7F563705>:1 script:7 <8A3E66B7>:1 '
        '<8B7D0C04>:1 <D877D87F>:1 <A34E7F21>:1 <2CC4F780>:1 <43774B66>:1 <875DEEE6>:1 '
        '<A9CD7C1F>:1 <DABBBDEC>:1'),
    'FLD_FormationList': (1,
        'ID:9 inner1_pos_x:8 inner1_pos_y:8 inner1_pos_z:8 <48EAB2C3>:5 <5A181CA9>:8 '
        '<A39E4142>:8 <6688C419>:8 <DF8FC905>:5 <5D833295>:8 <EC5FA31D>:8 <1A23344F>:8 '
        '<B98F55D2>:5 <C2362028>:8 <BA060BE2>:8 <70733B93>:8 <B627F8AD>:5'),
    'FLD_Location': (1, 'ID:9 name:7 Loc_name:2 Loc_type:1 flg:2 reward:2 F_spot:1'),
    'FLD_NameCondition': (1, 'ID:9 <B5FBED01>:2 <3D6B02F6>:2 <798D018C>:2'),
    'FLD_SkipTravel': (1, 'ID:9 type:1 zone_id:2 <63497156>:2 <DD60C642>:2 formationId:6 Loc_type:1'),
    'FLD_WeatherRefer': (1, 'ID:9 <8C44DF98>:2 <D4A59A9D>:2'),
    'FLD_ZoneEnvSe': (1, 'ID:9 ZoneID:2'),
    'FnetVeinList': (0,
        'ID:9 name:2 zone:1 type:1 miranium:3 value:3 battle:3 <3791D641>:1 offsetY:6 '
        'access:1 <C6721F98>:1 <BE82AACE>:1 <F14C0AAC>:1'),
    'MNU_MapZoneInfo': (1,
        'ID:9 zone_id:3 <3ADFAA3B>:8 <401C54D5>:8 <C5FB37C0>:8 <6D72234B>:8 <0451C2BA>:1 '
        '<826F32AB>:1 <B4083587>:8 <1B0FAB30>:8'),
    'MNU_ZoneNameConvert': (1, 'ID:9 <8C44DF98>:2 name:2 <AAB795A6>:1'),
    'SEG_ExploreReward': (1,
        'ID:9 zone:1 <9B731D66>:1 <C198C386>:1 <9E390E27>:2 <C863AF0C>:2 <A6B38080>:3 '
        '<91C93FAD>:2'),
    'SEG_ProbeList': (1, 'ID:9 flg_disp:1 zone:1 vein_id:2 seg_term_id1:1'),
    '23786F1B': (1, '<8C7DD24D>:9 <554EE944>:2 <DBAF43F0>:7'),
    'F05B0D47': (1, '<8C7DD24D>:9 <554EE944>:2 name:7'),
}
GIVEN = {MOD: 0, 'second-shoal': 1}   # each mod's place in the numbers given below


def guide_files():
    """{path in the mod: the JSON text the guide shows for it}."""
    out = {}
    for path, text in re.findall(r'^`%s/([^`\n]+\.json)`:\n\n```json\n(.*?)\n```$' % MOD, GUIDE, re.S | re.M):
        assert path not in out, path + ' is shown twice'
        out[path] = text
    return out


def h(name):
    m = re.fullmatch(r'<([0-9A-F]{8})>', name)
    return int(m[1], 16) if m else mm3(name.encode())


def stem_hash(path):
    stem = path.rsplit('/', 1)[1][:-5]
    return int(stem, 16) if re.fullmatch('[0-9A-F]{8}', stem) else mm3(stem.encode())


def names_in(obj):
    """Every "@kind:name" string in a JSON value."""
    if isinstance(obj, str):
        return [obj] if obj.startswith('@') else []
    if isinstance(obj, dict):
        obj = obj.values()
    return [n for v in obj for n in names_in(v)] if not isinstance(obj, (int, float)) else []


class Files(unittest.TestCase):
    """The guide's files, without the recomp's code."""

    def setUp(self):
        self.files = {p: json.loads(t) for p, t in guide_files().items()}

    def test_the_folder_listing_has_the_files_shown(self):
        tree = re.search(r'^mods/\n(.*?)^```', GUIDE, re.S | re.M)[1]
        listed, folder = {'mod.json'}, ''
        self.assertIn('    mod.json\n', tree)
        for line in tree.split('    romfs/\n')[1].splitlines():   # a folder, then its files, on lines of their own too
            m = re.match(r' {6}(\S+/) ', line)
            folder = 'romfs/' + m[1] if m else folder
            listed |= {folder + f for f in re.findall(r'(?<=\s)[\w/-]+\.json', line)}
        # the paint file isn't shown: a tool writes it
        self.assertEqual(listed, set(self.files) | {'romfs/zone/zone0001/shoal.json'})

    def test_every_name_is_declared_and_used(self):
        mod = self.files.pop('mod.json')
        self.assertEqual(mod['id'], MOD)
        rows = [r['name'] for r in mod['rows']]
        own = [r['$name'] for f in self.files.values() if 'table' in f for r in f['rows'] if '$name' in r]
        have = {'@%s:%s' % (k, e['name']) for k, l in KINDS.items() for e in mod[l]}
        have |= {'@row:' + n for n in rows + own} | {'@label:' + n for n in rows if n.startswith('loc/')}
        have |= {'@set:' + r['set'] for r in mod['regions']}
        used = {re.sub(r'^.*(?=@)', '', n) for f in self.files.values() for n in names_in(f)}
        used |= {'@%s' % f['table'].split('@')[1] for f in self.files.values() if 'table' in f}
        self.assertEqual(used - have, set())
        self.assertEqual(have - used, set())
        added = [r['$name'] for f in self.files.values() if f.get('patch') for r in f['rows'] if '$name' in r]
        self.assertEqual(set(added), set(rows) | {e['name'] for l in ('regions', 'sites') for e in mod[l]})

    def test_no_row_has_a_key_written_by_hand(self):
        for path, f in self.files.items():
            for r in f['rows'] if path.startswith(('romfs/bdat/',)) else ():
                self.assertFalse({'ID', '<8C7DD24D>', '<DBEA0DF4>'} & set(r), (path, r))
                named = sum(c in r for c in ('$id', '$name', '$key'))
                self.assertEqual(named, 0 if 'Litemlist' in path else 1, (path, r))

    def test_the_links_go_somewhere(self):
        for name, anchor in re.findall(r'\]\(([\w-]*(?:\.md)?)#?([\w-]*)\)', GUIDE):
            text = (ROOT / 'docs' / name).read_text(encoding='utf-8') if name else GUIDE
            heads = {re.sub(r'[^\w -]', '', x).strip().lower().replace(' ', '-')
                     for x in re.findall(r'^#+ (.*)$', text, re.M)}
            self.assertTrue(not anchor or anchor in heads, (name, anchor))
        for name, part in re.findall(r'\(\[[\w-]+\.md\]\(([\w-]+\.md)\),\s+"([^"]+)"\)', GUIDE):
            text = re.sub(r'\s+', ' ', (ROOT / 'docs' / name).read_text(encoding='utf-8'))
            self.assertRegex(text, r'(#+ |\*\*)%s' % re.escape(re.sub(r'\s+', ' ', part)))


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class Guide(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        strict.ModStrict.setUpClass.__func__(cls)   # the strict check, and the game files it may ask for
        cls.merger = Path(cls.build.name) / ('bdat_merge_check' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-Wall', '-Werror', '-I%s' % rt, str(ROOT / 'tests/bdat_merge_check.c'),
                        str(rt / 'bdat_merge.c'), str(rt / 'gimk_merge.c'), '-o', str(cls.merger)], check=True)
        # the mod, and one by another author with the same names: its own id, so its own keys
        cls.packs = {m: {p: json.loads(t.replace(MOD, m)) for p, t in guide_files().items()} for m in GIVEN}

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        strict.ModStrict.setUp(self)
        self.dir = Path(self.build.name) / self.id().rsplit('.', 1)[1]
        self.dir.mkdir()

    look = strict.ModStrict.look

    # ---- the check for numbers

    def test_it_loads(self):
        files = {p[6:]: f for p, f in self.packs[MOD].items() if p.startswith('romfs/')}
        files['zone/zone0001/shoal.json'] = {'runs': [[1770, 350, 40, '@region:shoal']]}
        bad, why, later, _ = self.look(files, self.packs[MOD]['mod.json'])
        self.assertFalse(bad, why)
        self.assertFalse(later)

    def test_the_lines_it_explains_are_the_ones_the_check_says(self):
        own = {'table': 'SEG_TerminalZone@region:isle', 'schema': [{'name': 'ID', 'type': 9}],
               'rows': [{'$id': 1, 'ID': 'h'}]}
        new = strict_game() + [Table(0x1A2B3C4D, [(h('ID'), 9)], [(1,)])]
        cases = [   # (files, mod.json, what the guide has of the line)
            ({}, {'regions': [{'name': 'shoal', 'id': 24}]}, 'region "shoal": leave "id" out, its name is enough'),
            ({}, {'regions': [24]}, 'region 24 has a number and no name; write {"name": "<name>"}'),
            ({}, {'regions': [{'name': 'harbor', 'id': 20}]},
             'region "harbor": write "game": 20 instead of "id" to take over a game region'),
            ({'bdat/common/hex.json': dict(own, table='SEG_TerminalZone24')}, {},
             'its table is named by a region\'s number; write "table": "SEG_TerminalZone@region:<name>"'),
            ({'bdat/common/hex.json': own}, {},
             'its rows are numbered ("$id"); leave "$id" out and give each row others point at a "$name"'),
            ({'bdat/common/FLD_FieldNameList.json': patch({'$id': 24, 'ID': 'x'})}, {},
             'adds row 24 by number; give the row a "$name" instead of "$id"'),
            ({'bdat/common/FLD_FieldNameList.json': {'schema': [], 'rows': [{'$id': 24, 'ID': 'x'}]}}, {},
             'adds row 24 by number; add rows with "patch": true and "$name"'),
            ({'bdat/common/BTL_EnBookZone.json': patch({'ID': 'x', 'ZoneID': 24})}, {},
             'row 0, ZoneID: region 24 by number; write "@region:<name>"'),
            ({'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [{'enemies': [[4174, 100]]}]}}, {},
             'group 1: added enemy row 4174 by number; write "@row:<name>"'),
            ({'zone/zone0001/s.json': {'runs': [[1, 2, 3, 24]]}}, {},
             'run 1: region 24 by number; write "@region:<name>"'),
            ({'zone/zone0001.atr': raster((5, 24))}, {},
             'holds region 24 by number; paint it with a paint file (zone/zone0001/<any>.json)'),
            ({'gimmick/world_info.bin': zones(32, last=24)}, {},
             "a row for region 24; a region's own objects are its region set's"),
            ({'bdat/common/set.json': dict(own, table='FLD_RegionSet@region:shoal')}, {},
             'a region set by number (FLD_RegionSet); write "set": "<name>" on its region in mod.json and put the '
             'set\'s files in romfs/gimmick/@<name>/'),
            ({'gimmick/20240/arrangement_itempopdata/points.json': {'records': []}}, {},
             'a region set by number (gimmick/20240/)'),
            ({'gimmick/@shoal/arrangement_itempopdata.gimk': b'SPT '}, {},
             'a whole file in a region set; write its records as JSON in arrangement_itempopdata/'),
            ({'bdat/common/list.json': dict(own, table='Litemlist20005')}, {},
             'its table is named by a region set\'s number; write "table": "Litemlist@set:<name>"'),
            ({'bdat/common/FLD_Location.json': patch({'ID': 'my_crest', 'name': 'my_crest'})}, {},
             'row 0: a new location with its label written by hand ("my_crest"); give the row "$name": "<name>" and '
             '"@label:<name>" as its name, leave its key out, and declare that name in mod.json\'s "rows"'),
            ({'gimmick/@shoal/arrangement_locationdata/places.json':
              {'records': [dict(label='my_crest', x=1, y=2, z=3, size=[5, 5, 0], kind=2, type=5)]}}, {},
             'record 1: a new location with its label written by hand ("my_crest"); write "@label:<name>" and declare '
             'the row of that name in mod.json\'s "rows"'),
            ({'bdat/common.bdat': write_file(sorted(new, key=lambda t: t.name))}, {},
             'adds table 1A2B3C4D in a whole copy; ship the table as JSON'),
            ({'bdat/common.bdat': write_file([Table(t.name, t.cols, t.rows + [(0x9999,) + t.rows[0][1:]], base=t.base)
                                              if t.name == h('FLD_FieldNameList') else t for t in strict_game()])}, {},
             'adds row 24 of table %08X by number; add rows as JSON, with "patch": true and "$name"'
             % h('FLD_FieldNameList')),
        ]
        said = []
        for files, manifest, line in cases:
            bad, why, _, _ = self.look(files, dict({'id': 'm'}, **manifest))
            self.assertTrue(bad, line)
            self.assertIn(line, why)
            said.append((line, why))
        self.the_guide_has('The line', said)
        # the Mods tab's own words before the line, from its source
        tab = (ROOT / 'runtime/ui_text.c').read_text(encoding='utf-8')
        for line in ('On, not loaded: what it adds must go by name alone.', 'On, not loaded: needs '):
            self.assertIn('"' + line, tab)
            self.assertIn(line, re.sub(r'\s+', ' ', GUIDE))

    def the_guide_has(self, head, said):
        """The table under head explains each line of said, [(what a case is about, all the code said)], and every line
        it quotes is, word for word, part of what the code said in the case it is about."""
        rows = re.search(r'^\| %s \|.*\n\|---\|---\|\n((?:\|.*\n)+)' % head, GUIDE, re.M)[1].splitlines()
        shown = [x for r in rows for x in re.findall(r'`([^`]+)`', re.sub(r'\(.*?\) *$', '', r.split(' | ')[0]))]
        shown = [re.sub('1A2B3C4D(?= by)', '%08X' % h('FLD_FieldNameList'), x) for x in shown]
        for line, _ in said:
            self.assertTrue([x for x in shown if line in x], line)
        for x in shown:
            self.assertTrue([line for line, all_of_it in said if line in x and x in all_of_it], x)

    # ---- the merges

    def ids(self, mod, ends):
        """What the hand-out would give mod's names (made up: the second mod's numbers come after the first's)."""
        m, k = self.packs[mod]['mod.json'], GIVEN[mod]
        out = [{'kind': 'region', 'name': 'shoal', 'number': 24 + k},
               {'kind': 'set', 'name': 'shoal', 'number': 20000 + k},
               {'kind': 'site', 'name': 'relay', 'number': 110 + k}]
        out += [{'kind': 'flag', 'name': f['name'], 'number': 0xC000 + 16 * k + i} for i, f in enumerate(m['flags'])]
        out += [{'kind': 'reward', 'name': r['name'], 'number': 0x8000 + 16 * k + i}
                for i, r in enumerate(m['rewards'])]
        seen = {}
        for r in m['rows']:
            t = h(r['table'])
            per = sum(h(x['table']) == t for x in m['rows'])
            n = ends[t] + per * k + seen.get(t, 0)
            seen[t] = seen.get(t, 0) + 1
            out.append({'kind': 'row', 'name': r['name'], 'table': '<%08X>' % t, 'number': n})
        return out

    def tables(self, folder, real):
        """The game's tables the guide's files in folder add to."""
        game = os.environ.get('XCX_GUIDE_GAME')
        if real:
            return read_file((Path(game) / ('common.bdat' if folder == COMMON else 'common_ms.bdat')).read_bytes())
        out = []
        for path in self.packs[MOD]:
            name = path.rsplit('/', 1)[-1][:-5]
            if not path.startswith(folder) or name not in TABLES:
                continue
            t, (base, cols) = stem_hash(path), TABLES[name]
            cols = [(h(c), int(ty)) for c, ty in (x.rsplit(':', 1) for x in cols.split())]
            if name == 'FnetVeinList':   # the site's number, which the merge writes, and its other links
                cols += [(0xBF16FE7D, 2), (0x38E329FD, 1), (0xD270368A, 1)]
            if name == 'FLD_Location':   # a number of its own, from the hand-out
                cols.append((0x9759C6FA, 2))
            n = 110 if name == 'FnetVeinList' else 23 if name == 'FLD_FieldNameList' else 30
            out.append(Table(t, cols, [tuple(0x1000 + i if ty == 9 else {7: b'', 8: 0.0}.get(ty, 0) for _, ty in cols)
                                       for i in range(n)], base=base))
        return sorted(out, key=lambda t: t.name)

    def merge(self, folder, mods, real=False, check=True):
        game = self.tables(folder, real)
        ends = {t.name: t.base + len(t.rows) for t in game}
        other = self.tables(TEXT if folder == COMMON else COMMON, real)
        ends.update({t.name: t.base + len(t.rows) for t in other})
        ids = {m: self.ids(m, ends) for m in mods}
        d = self.dir / ('real' if real else 'made')
        d.mkdir(exist_ok=True)
        (d / 'ids.json').write_text(json.dumps(ids))
        (d / 'game.bdat').write_bytes(write_file(game))
        args = [str(self.merger), 'merge', str(d / 'game.bdat'), str(d / 'out.bdat'), '--ids=%s' % (d / 'ids.json')]
        for m in mods:
            (d / m).mkdir(exist_ok=True)
            for path, f in self.packs[m].items():
                if path.startswith(folder):
                    p = d / m / path.rsplit('/', 1)[1]
                    p.write_text(json.dumps(f), encoding='utf-8')
                    args.append('%s=%s' % (m, p))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        notes = [x[5:] for x in r.stdout.splitlines() if x.startswith('note ')]
        if not check:
            return notes
        # a caveat is one only where a row without a "$name" moved: nothing can point at it, the guide says so
        bad = [n for n in notes if 'left out' in n or 'caveat' in n and 'have other row numbers than' not in n]
        self.assertFalse(bad, notes)
        return {t.name: t for t in read_file((d / 'out.bdat').read_bytes())}, ids

    def check(self, real):
        for mods in ([MOD], list(GIVEN)):
            for folder in (COMMON, TEXT):
                out, ids = self.merge(folder, mods, real)
                for m in mods:
                    self.rows_are_there(out, m, {i['name'] + '/' + i['kind']: i['number'] for i in ids[m]}, folder)
            vein = out_row(self.merge(COMMON, mods, real)[0][h('FnetVeinList')], 2)
            links = [vein[c] for c in (0x3791D641, 0xF14C0AAC, 0x38E329FD, 0xD270368A)]
            self.assertEqual([v for v in links if v >= 110], [110 + GIVEN[m] for m in mods])

    def rows_are_there(self, out, mod, number, folder):
        """Every row of mod's files in the merged tables, at its number, with the numbers its names were given."""
        for path, f in self.packs[mod].items():
            if not path.startswith(folder):
                continue
            kind, name = f['table'].split('@')[1].split(':') if 'table' in f else ('', '')
            own = '%s%d' % (f['table'].split('@')[0], number[name + '/' + kind]) if kind else ''
            t = out[mm3(own.encode()) if kind else stem_hash(path)]
            keys = {r[0]: i for i, r in enumerate(t.rows)}
            for i, r in enumerate(f['rows']):
                want = {h(c): v for c, v in r.items() if c[0] != '$'}
                if '$id' in r:
                    continue   # the links: looked at by check()
                if path.endswith('/FLD_Location.json'):   # found by its label, as a set's points are
                    key = label_of(mod, r['name'][7:])
                else:
                    key = r['name'] if kind == 'set' else '%s/%s' % (mod, r.get('$name') or r['$key'])
                at = keys[mm3(key.encode())]
                if kind:
                    self.assertEqual(at, i, path)
                elif '$name' in r:
                    k = {h('FLD_FieldNameList'): 'region', h('FnetVeinList'): 'site'}.get(t.name, 'row')
                    self.assertEqual(t.base + at, number[r['$name'] + '/' + k], path)
                got = out_row(t, t.base + at)
                for c, v in want.items():
                    if isinstance(v, str) and v.startswith('@label:'):
                        v = label_of(mod, v[7:]).encode()
                    elif isinstance(v, str) and v.startswith('@row:hex/'):
                        v = 1
                    elif isinstance(v, str) and v[0] == '@':
                        kd, nm = v[1:].split(':')
                        v = number[nm + '/' + kd]
                    elif isinstance(v, str):
                        v = v.encode()
                    if c != t.cols[0][0]:
                        self.assertEqual(got[c], struct.unpack('<f', struct.pack('<f', v))[0] if isinstance(v, float)
                                         and isinstance(got[c], float) else v, (path, '%08X' % c))

    def test_the_merge_takes_all_of_it(self):
        self.check(real=False)
        if os.environ.get('XCX_GUIDE_GAME'):   # the game's own tables too
            self.check(real=True)

    def test_the_lines_about_one_file_are_the_merges(self):
        """The same for the table about one file: one thing changed in a file of the guide, and what the merge says."""
        def cell(name, col, value):
            return lambda f: f['rows'][0].update({col: value}), name
        cases = [
            (*cell('FLD_FieldNameList', 'name', '@row:name/shol'),
             'it names @row:name/shol, which its mod.json does not declare or which got no number'),
            (*cell('FLD_NameCondition', '$name', 'cond/shol'),
             '$name cond/shol is no row of this table its mod.json names'),
            (lambda f: f['rows'][0].update(name='@label:loc/crst'), 'FLD_Location',
             'it names @label:loc/crst, which is not a location (a row of FLD_Location) its mod.json declares'),
            (*cell('FnetVeinList', 'offsetY', 150.0), 'row 0 column offsetY: not a value of its type'),
            (*cell('CHR_EnList', 'LvMaxx', 20), 'row 0: the table has no column LvMaxx'),
            (lambda f: f['rows'].append(f['rows'][0]), 'FLD_WeatherRefer',
             'row 1: another row has the key made of "weather"; give it another name'),
            (*cell('CHR_EnList', 'ID', '<00001001>'),   # a game row's, in the made-up table
             "row 0: a row with $name is a new row, and its key is one of the table's"),
            (lambda f: f.pop('patch'), 'FLD_WeatherRefer', 'no schema or rows'),
            (lambda f: f['rows'][0].pop(f['schema'][3]['name']), 'SEG_TerminalZone-shoal', 'no value for column 3'),
            (lambda f: f.pop('table'), 'SEG_TerminalZone-shoal', '$name is for rows of a new table without $id'),
            (lambda f: f.pop('table'), 'Litemlist-shoal', 'row 0: no $id'),
            (None, 'FLD_WeatherRefer', "the game's file has no such table"),
        ]
        whole, said = self.packs, []
        self.addCleanup(setattr, self, 'packs', whole)
        for change, name, line in cases:
            self.packs = json.loads(json.dumps(whole))
            if change:
                change(self.packs[MOD][COMMON + name + '.json'])
            else:   # a misspelled file name
                self.packs[MOD][COMMON + name + 's.json'] = self.packs[MOD].pop(COMMON + name + '.json')
            notes = self.merge(COMMON, [MOD], check=False)
            note = next((n for n in notes if 'left out' in n and line in n), None)
            self.assertTrue(note, (line, notes))
            said.append((line, note))
        # the mod state's line about a mod.json that isn't JSON, from its source (tests/mod_state_test.py has its cases)
        line = 'not readable as JSON'
        self.assertIn('"%s"' % line, (ROOT / 'runtime/mod_state.c').read_text(encoding='utf-8'))
        self.the_guide_has('The line has', said + [(line, 'mod.json: ' + line)])

    def test_the_placement_merge_takes_its_records(self):
        tables = [h(r['table']) for r in self.packs[MOD]['mod.json']['rows']]
        ids = {m: self.ids(m, dict.fromkeys(tables, 500)) for m in GIVEN}
        (self.dir / 'ids.json').write_text(json.dumps(ids))
        # its set: an empty base each, the set's number the folder's
        for kind, magic, n in (('itempopdata', 'GMIP', 5), ('locationdata', 'GMLD', 2), ('sepopdata', 'SEPO', 1)):
            subprocess.run([str(self.merger), 'gimk-empty', magic, str(self.dir / 'game.gimk')], check=True)
            g = self.gimk([MOD], '%sarrangement_%s/' % (SET, kind), '--zone=20000')
            self.assertEqual((g.nrec, g.nent), (n, n), kind)
            if kind == 'locationdata':
                self.assertEqual([g.ent(i).rstrip(b'\0').decode() for i in range(2)],
                                 [label_of(MOD, 'loc/crest'), label_of(MOD, 'loc/relay')])
            if kind == 'itempopdata':   # the set's own list for the first two, Primordia's for the rest
                self.assertEqual([struct.unpack_from('<I', g.ent(i), 16)[0] for i in range(5)],
                                 [20000] * 2 + [1501] * 3)
        # Primordia's spawn file, from both mods
        (self.dir / 'game.gimk').write_bytes(gimk([(i, float(i), i) for i in range(700)],
                                                  [group(enemy=i) for i in range(700)], 152, b'GMEP'))
        g = self.gimk(list(GIVEN), 'romfs/gimmick/1501/arrangement_enemypopdata/')
        self.assertEqual([struct.unpack_from('<I', g.ent(i), 0)[0] for i in (700, 701)], [500, 501])

    def gimk(self, mods, folder, *more):
        args = [str(self.merger), 'gimk', str(self.dir / 'game.gimk'), str(self.dir / 'out.gimk'),
                '--ids=%s' % (self.dir / 'ids.json'), *more]
        for m in mods:
            for path, f in self.packs[m].items():
                if path.startswith(folder):
                    p = self.dir / (m + '-' + path.rsplit('/', 1)[1])
                    p.write_text(json.dumps(f), encoding='utf-8')
                    args.append('%s=%s' % (m, p))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertFalse([x for x in re.findall(r'(\d+) left out|(left out:)', r.stdout) if x != ('0', '')], r.stdout)
        return Gimk((self.dir / 'out.gimk').read_bytes())


def out_row(t, number):
    return dict(zip((c for c, _ in t.cols), t.rows[number - t.base]))


if __name__ == '__main__':
    unittest.main()
