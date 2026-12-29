"""Made-up game tables for the save generator's tests (tests/savegen_state_test.py). No game data: every row and
value here is invented, only the table and column names the generator itself reads are the game's (they are in
tools/savegen's source). Plain names are hashed with murmur3, a name of 8 hex digits is taken as the hash itself.

    spec()        -> {table: (columns, {row id: {column: value}})}, a small made-up story; edit a copy to add rows
    tables(spec)  -> a gamefiles.Tables read from a BDAT file written from the spec (the seam for Game, build_state)
    bdat_bytes(spec) -> the BDAT file itself (write it for a --bdat command line)
    fake_game(dir, spec, files={}) -> dir: a game folder holding romfs/index.json and romfs/romfs.bin, the sts archive
                      (sts.arh, sts.ard) with bdat/common.bdat built from the spec and the extra files {path: bytes},
                      all stored raw (no xbc1 block, so no zstd)

Rows are dense from the lowest to the highest id (a gap is a row of zeros), unspecified cells are 0, a column that
holds a str anywhere is a string column. The invented story:
- missions: FLD_questlist rows 1..2520, each with state index 100 + row (a mission's own, or its step's); the prologue
  (row 1, step row 2), the 15 chapter missions of gameconst.CHAPTER_ROWS, each with one step row (the next row;
  chapter 1 has two); recommended level of the chapter after k chapters is 10 + 2 * (its position).
- story: FLD_ConditionList_Scenario row k (1..15) is the thousand k: min k * 1000, max k * 1000 + 20 + k, so a
  chapter ends at k * 1000 + 20 + k (13.1 -> 13033, 13.2 -> 14034, 13.3 -> 15035). Row 100 + k opens at (k - 1) * 1000.
- map hexes 3..11, 65, 66 and 67 (gameconst.CHAPTER_HEX): the condition row 100 + hex asks for the story to be past
  the previous thousand.
- members: MNU_MemberChange rows for pc 1 to 22; pc 1, 2, 3, 5, 7, 11, 12, 14 and 19 are listed by a 1-bit flag
  2000 + pc (MEMBER_PCS), the rest by nothing; pc 3 follows the story (4021..9020) and pc 2 is shown from 5000.
- gear: nobody joins with any (DEF_PcList is zeros).
- Skells: preset 51 (the License's) is frame 7, level 30, fuel 3000; Important Items 103 is the License.
- affinity: level n starts at 7 * n points.
- tips: BCB34762 row 186 (the online tip) has seen-byte index 7.
- map: place 1 (flag 2401) is in zone 4, place 2 (2402) in zone 5, place 3 has no flag; each of New LA's hex tables has
  two hexes, 2410 to 2421.
- member marks: member pc has the 2-bit flag 2500 + pc; row 30 is of another kind.
"""
import hashlib
import json
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
from bdat_fixture import Table, write_file  # noqa: E402
import gamefiles  # noqa: E402
import world  # noqa: E402

SEEN = world.SEEN_SITE, world.SEEN_FROM     # the real ones; the made-up tables have no such site
world.SEEN_FROM = 1 << 30
from gamefiles import Tables, murmur3, xxh64  # noqa: E402
import cleared  # noqa: E402
import fields  # noqa: E402
import gameconst as K  # noqa: E402
import grants  # noqa: E402
import held  # noqa: E402
import missions  # noqa: E402
import places  # noqa: E402
import relations  # noqa: E402

HEX_DIGITS = set('0123456789abcdefABCDEF')


def name_hash(name):
    """A plain name hashed, or a name of 8 hex digits taken as the hash."""
    if len(name) == 8 and set(name) <= HEX_DIGITS:
        return int(name, 16)
    return murmur3(name)


def cell(v, is_str):
    if is_str:
        return (v or '').encode()
    return v or 0


def build(name, columns, rows):
    """A bdat_fixture.Table of one spec table: dense rows from the lowest id, unspecified cells 0, a column with a
    negative number signed."""
    ids = sorted(rows)
    strs = {c for r in rows.values() for c, v in r.items() if isinstance(v, str)}
    signed = {c for r in rows.values() for c, v in r.items() if isinstance(v, int) and v < 0}
    unknown = {c for r in rows.values() for c in r} - set(columns)
    if unknown:
        raise KeyError('%s has no column %s' % (name, ', '.join(sorted(unknown))))
    cols = [(name_hash(c), 7 if c in strs else 6 if c in signed else 3) for c in columns]
    out = []
    for i in range(ids[0], ids[-1] + 1):
        r = rows.get(i, {})
        out.append(tuple(cell(r.get(c), c in strs) for c in columns))
    return Table(name_hash(name), cols, out, base=ids[0])


def bdat_bytes(spec):
    """The BDAT file of a spec; the version guard takes it."""
    b = write_file([build(n, c, r) for n, (c, r) in spec.items()])
    gamefiles.COMMON_BDAT_SHA256.add(hashlib.sha256(b).hexdigest())
    return b


def tables(spec):
    """The Tables of a spec (a BDAT file in memory, read the way the game's common.bdat is)."""
    return Tables(data=bdat_bytes(spec))


def with_chart(spec):
    """The spec with the tables and columns of the Affinity Chart (relations.py) it does not have, empty."""
    out = {n: ([*columns], rows) for n, (columns, rows) in spec.items()}
    for name, columns in (('npc_relatelist', ['flagname', *relations.PEOPLE]),
                          ('npc_union', [relations.UNION_NAME]), ('FLD_questlist', relations.PLAYS),
                          ('FLD_EventPopList', ['name', 'gameCondId']),
                          ('FLD_BladeGuidePopList', ['name', 'gameCondId'])):
        have = out.setdefault(name, ([], {1: {}}))[0]
        have += [c for c in columns if c not in have]
    return out


ALIGN = 16


def fake_game(folder, spec, files=None):
    """A game folder gamefiles.Archive can read: romfs/index.json lists sts.arh and sts.ard inside romfs/romfs.bin.
    The archive holds bdat/common.bdat (the spec) and `files` ({path: bytes}), each stored as it is (a file that does
    not start with xbc1 is returned unchanged by Archive.read). Returns the folder as a str."""
    folder = Path(folder)
    entries = {'bdat/common.bdat': bdat_bytes(with_chart(spec))}
    entries.update({k.lstrip('/'): v for k, v in (files or {}).items()})
    arh = bytearray(struct.pack('<4sIII', b'sts\0', len(entries), ALIGN, 0))
    ard = bytearray()
    for path, data in entries.items():
        assert data[:4] != b'xbc1', path
        arh += struct.pack('<QII', xxh64(('/' + path).encode()), len(data), len(data))
        ard += data + b'\0' * (-len(data) % ALIGN)
    gamefiles.STS_ARH_SHA256.add(hashlib.sha256(arh).hexdigest())   # the version guard takes this game
    image = bytes(arh) + b'\0' * (-len(arh) % ALIGN)
    ard_off = len(image)
    image += bytes(ard)
    index = {'files': [{'path': '/sts.arh', 'offset': 0, 'size': len(arh)},
                       {'path': '/sts.ard', 'offset': ard_off, 'size': len(ard)}]}
    (folder / 'romfs').mkdir(parents=True, exist_ok=True)
    (folder / 'romfs' / 'romfs.bin').write_bytes(image)
    (folder / 'romfs' / 'index.json').write_text(json.dumps(index))
    return str(folder)


# ---- the invented story ---------------------------------------------------------------------------------------

CHAPTER_KEYS = sorted(K.CHAPTER_ROWS)
QUEST_COLS = ['prt_quest_id', 'next_quest_a', 'GameCondition', 'category', K.REC_LEVEL, K.MISSION_INDEX, K.STEP_INDEX]
COND_COLS = ['condType%d' % i for i in range(1, 4)] + ['cond%d' % i for i in range(1, 4)]
MEMBER_PCS = (1, 2, 3, 5, 7, 11, 12, 14, 19)
LAO_RANGE = (4021, 9020)     # pc 3 follows the story value here (inside the story ends of chapters 4 and 9)
# DEF_PcList: the column of each item type a member joins with
START_COLS = {6: '48D89D65', 7: '600A3E79', 1: 'CA2C1323', 2: '210EA692', 3: '8C5AF281', 4: 'D2D5A9C0', 5: 'C25D95D5'}
SHOWN_FROM = 5000            # pc 2's icon_cond: a story range from here


def thousand(key):
    return K.STORY_THOUSANDS.get(key, int(key))


def end_of(key):
    """The story value at the end of a chapter in this fixture."""
    k = thousand(key)
    return k * 1000 + 20 + k


def spec():
    quest = {}
    for r in range(1, 2521):
        quest[r] = {K.MISSION_INDEX: 100 + r}
    for i, key in enumerate(CHAPTER_KEYS):
        row = K.CHAPTER_ROWS[key]
        quest[row][K.REC_LEVEL] = 10 + 2 * (i + 1)
        steps = [row + 1, row + 2] if key == 1 else [row + 1]
        for s in steps:
            quest[s] = {'prt_quest_id': row, K.STEP_INDEX: 100 + s}
        chain = [row] + steps
        for a, b in zip(chain, chain[1:]):
            quest[a]['next_quest_a'] = b
    quest[2] = {'prt_quest_id': K.PROLOGUE_ROW, K.STEP_INDEX: 102}
    quest[K.PROLOGUE_ROW]['next_quest_a'] = 2
    scenario = {k: {'S_FLG_MIN': k * 1000, 'S_FLG_MAX': k * 1000 + 20 + k} for k in range(1, 16)}
    scenario.update({100 + k: {'S_FLG_MIN': (k - 1) * 1000, 'S_FLG_MAX': 0} for k in range(1, 16)})
    scenario[200] = {'S_FLG_MIN': LAO_RANGE[0], 'S_FLG_MAX': LAO_RANGE[1]}
    scenario[201] = {'S_FLG_MIN': SHOWN_FROM, 'S_FLG_MAX': 0}
    cond, hexes = {}, {}
    for key, h in K.CHAPTER_HEX.items():
        hexes[h] = {'gameCondId': 100 + h}
        cond[100 + h] = {'condType1': 1, 'cond1': 100 + thousand(key)}
    flags, members = {}, {}
    for pc in MEMBER_PCS:
        flags[pc] = {K.FLAG_COLS[0]: 1, K.FLAG_COLS[1]: 2000 + pc, K.FLAG_COLS[2]: 1}
        cond[300 + pc] = {'condType1': 4, 'cond1': pc}
        members[pc] = {'pc_id': pc, 'in_cond': 300 + pc}
    cond[303] = {'condType1': 1, 'cond1': 200}
    cond[400] = {'condType1': 1, 'cond1': 201}
    members[2]['icon_cond'] = 400
    for pc in range(1, 23):
        members.setdefault(pc, {})['pc_id'] = pc     # the rest of the roster: no conditions
    acts = [K.CHAPTER_ROWS[key] for key in CHAPTER_KEYS if key > 13]
    rewrite = [((16, 1), 12032), ((1, 41200), 1), ((1, 41202), 1), ((1, 35623), 0), ((1, 40065), 0),
               *(((2, 100 + row + n), 0) for row in acts for n in (0, 1))]
    return {
        'DEF_PcList': (list(START_COLS.values()), {pc: {} for pc in range(1, 23)}),
        'WPN_PcList': (['A'], {1: {}}),
        'AMR_PcList': (['A'], {1: {}}),
        world.BOXES: ([missions.TEXT_COL], {1: {}}),
        'SEG_NormalList': (['flg_evt_stat', 'evt_clear_type', 'evt_clear_value1'], {1: {}}),
        places.LOCATIONS: (['flg', places.KIND, places.MENU_ROW, missions.TEXT_COL],
                           {i: {'flg': f, places.KIND: 1, places.MENU_ROW: 10 + i}
                            for i, f in ((1, 2401), (2, 2402), (3, 0))}),
        held.MARK_TABLE: ([held.MARK_KIND, held.MARK_MEMBER, held.MARK_FLAG], {
            **{pc: {held.MARK_KIND: 3, held.MARK_MEMBER: pc, held.MARK_FLAG: 2500 + pc} for pc in range(1, 23)},
            30: {held.MARK_KIND: 1, held.MARK_MEMBER: 5, held.MARK_FLAG: 2530}}),
        places.LOCATION_MENU: ([places.MENU_ZONE], {10 + i: {places.MENU_ZONE: 3 + i} for i in (1, 2, 3)}),
        **{t: (['flg_open'], {i: {'flg_open': 2409 + 2 * n + i} for i in (1, 2)})
           for n, t in enumerate(places.NEW_LA_HEXES)},
        'FLD_questlist': (QUEST_COLS, quest),
        'FLD_GameCondition': (COND_COLS, cond),
        'FLD_ConditionList_Scenario': (['S_FLG_MIN', 'S_FLG_MAX'], scenario),
        'FLD_ConditionList_Quest': ([c for slot in K.QUEST_SLOTS[:2] for c in slot], {1: {}}),
        'FLD_ConditionList_Flag': (list(K.FLAG_COLS), flags),
        'FLD_EvtHexInfo': (['gameCondId'], hexes),
        'MNU_MemberChange': (['pc_id', 'in_cond', 'test_cond', 'icon_cond'], members),
        'DEF_DlList': ([grants.DEF_FRAME], {51: {grants.DEF_FRAME: 7}}),
        'CHR_DlList': ([grants.CHR_LEVEL, grants.CHR_FUEL], {7: {grants.CHR_LEVEL: 30, grants.CHR_FUEL: 3000}}),
        'ITM_PreciousList': (['A'], {K.LICENSE_ITEM: {}}),
        fields.AFF_TABLE: ([fields.AFF_START], {n: {fields.AFF_START: 7 * n} for n in range(51)}),
        'BCB34762': (['0DEC588C'], {i: {'0DEC588C': i - 179} for i in range(186, 256)}),
        cleared.TABLE: ([cleared.WIDTH, 'flag_index', 'value'], {i: dict(zip(
            (cleared.WIDTH, 'flag_index', 'value'), (*key, value))) for i, (key, value) in enumerate(rewrite, 1)}),
    }


# ---- editing a spec -------------------------------------------------------------------------------------------

def put(sp, table, row_id, **cells):
    """Set cells of a row (added when new); a column the table does not have is an error. Columns whose names are
    not Python names (the hashed ones) go through put_cells()."""
    return put_cells(sp, table, row_id, cells)


def put_cells(sp, table, row_id, cells):
    columns, rows = sp[table]
    bad = set(cells) - set(columns)
    if bad:
        raise KeyError('%s has no column %s' % (table, ', '.join(sorted(bad))))
    rows.setdefault(row_id, {}).update(cells)


def cond(sp, cond_id, *parts):
    """A FLD_GameCondition row of (type, sub row id) parts."""
    cells = {}
    for i, (ty, sub) in enumerate(parts, 1):
        cells['condType%d' % i], cells['cond%d' % i] = ty, sub
    sp['FLD_GameCondition'][1][cond_id] = cells


def quest_cond(sp, row_id, *slots):
    """A FLD_ConditionList_Quest row of (mission, min state, max state) slots (two at most)."""
    cells = {}
    for (q, lo, hi), cols in zip(slots, K.QUEST_SLOTS):
        cells.update(dict(zip(cols, (q, lo, hi))))
    sp['FLD_ConditionList_Quest'][1][row_id] = cells
