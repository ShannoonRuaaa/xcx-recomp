"""Missions by id or name, and a state with one of them in progress (savegen.py --mission; docs/save-generator.md).

Names are read at run time from the player's own game text (the quest text table of common_ms.bdat in the game's
language); none of it is stored here, and the report names missions by id only.

What the game data says (2.0.0):
- A mission is a FLD_questlist row without prt_quest_id. Column NAME_COL is its name's row in the quest text table;
  `category` is 1 story, 2 normal, 3 affinity, 4 basic, 0 hidden (system rows).
- The offer condition is the row's own GameCondition, else column OFFER_COL (normal missions). A mission with neither
  (affinity missions) has givers that test conditions which hold while it is not taken: the most demanding of those
  (highest story minimum) is used. Some have none at all, such as the small missions another mission's step hands out.
- A step's task (FLD_QuestTask) has up to three objectives: type 1 go, talk or event (by progress type 0, 1, 4), 2 fight
  (a FLD_QuestSuppress row: enemy, count, kill counter), 3 collect (FLD_QuestCollect: item type, id, count), 17 a
  FLD_GameCondition row that must hold (often small missions the step hands out).
- Taking a mission sets its state and its first step's to 1, the taken flags of both, and its ArrivalCheckflg. Each step
  passed is left as in a finished mission (rules.py): so it is in 76 real saves, with 411 missions in progress.
- The game rebuilds its list of missions in progress from the taken flags at every load, so a mission written by a state
  shows once the game has saved and loaded it.
"""
import difflib
import re
import struct
import unicodedata
from pathlib import Path

import rules
import sbv2dis
from didyoumean import fail, is_number, number, unknown
from gameconst import (CHAPTER_ROWS, MISSION_INDEX, LABEL, NEXT_B, OFFER_COL, STEP_INDEX, STORY_OPEN, TASK_ID,
                       TAKEN_BASE, ZONES)

NAME_COL, CLIENT_COL = 'F127BFEF', 'DBAF43F0'   # the client is a npc_union row
CATEGORIES = {0: 'hidden', 1: 'story', 2: 'normal', 3: 'affinity', 4: 'basic'}
QUEST_TEXT, TEXT_COL = '0C156506', 'DBAF43F0'     # murmur3('quest_ms'); the text column of a _ms table
# FLD_QuestTask, per objective: type, target, navigation target, progress type, progress target
OBJ_COLS = tuple(a + b for a, b in zip(rules.OBJECTIVES, (
    ('1AE7814B', '5404508B', 'EBFD4EAE'), ('4A0D9380', 'BDA112F1', '913EBBA2'), ('E9A26F86', '083A4CB8', 'FAB87AEF'))))
ENEMY = 'D1F99FB5'                                                      # FLD_QuestSuppress
ITEM_TYPE, ITEM, ITEM_COUNT = 'B80C1FB2', 'C863AF0C', '54EAC164'        # FLD_QuestCollect
IMPORTANT = 29                                                          # the item type of Important Items
# the game's language codes (xcx.ini lang) -> its text folder
LANG_DIRS = {'en': 'us', 'ja': 'jp', 'fr': 'fr', 'de': 'ge', 'it': 'it', 'es': 'sp', 'ko': 'kr', 'zh-hans': 'cn',
             'zh-cn': 'cn', 'zh-hant': 'tw', 'zh-tw': 'tw', 'zh': 'cn'}
CLOSE = 0.2             # a name scoring less is no suggestion
DAMAGED = (struct.error, IndexError, ValueError)      # what reading a cut or broken file raises


def lang_dir(code):
    """The text folder of a language code (en-US is en), or None."""
    code = code.lower()
    return LANG_DIRS.get(code) or LANG_DIRS.get(code.split('-')[0])


def ini_lang(game_dir):
    """`lang` of the game folder's xcx.ini, read as the game reads it (runtime/cfg.c): sections only group lines, the
    key's case and an XCX_ prefix don't matter, a value may be quoted, an empty one is unset."""
    ini, lang = Path(game_dir) / 'xcx.ini', None
    for line in ini.read_text(encoding='utf-8-sig', errors='replace').splitlines() if ini.is_file() else ():
        m = re.match(r'\s*(?:xcx_)?lang\s*=\s*("?)(.*?)\1\s*$', line, re.IGNORECASE)
        lang = m and m.group(2) or lang
    return lang


def text_dir(game_dir, lang=None):
    """The text folder of a language code, else of the game folder's xcx.ini, else English."""
    if lang and not lang_dir(lang):
        unknown('language', lang, LANG_DIRS)
    return lang_dir(lang or ini_lang(game_dir) or 'en') or LANG_DIRS['en']


def text_table(archive, game_dir, lang, table, what):
    """{row: text} of a table of common_ms.bdat in the game's language; what: whose names it holds, for the error."""
    folder = text_dir(game_dir, lang)
    path = 'bdat/%s/common_ms.bdat' % folder
    try:
        rows = archive.tables(path)[table][1]
    except KeyError:
        fail("the game files have no %s names in language folder '%s'" % (what, folder))
    except DAMAGED as e:
        fail('%s in the game files is damaged: %s' % (path, e))
    return {r['_id']: r[TEXT_COL] for r in rows}


def words(s):
    s = unicodedata.normalize('NFKC', s or '').lower().replace('\u2019', "'").replace('\u2018', "'")
    return [w for w in re.sub(r'[^\w\s]', ' ', re.sub(r"'s\b", '', s)).split() if w not in ('the', 'a', 'an')]


def score(query, name):
    """How well a typed name fits a mission's, 0 to 1 (1: the same words)."""
    q, n = words(query), words(name)
    if not q or not n:
        return 0.0
    if q == n:
        return 1.0
    ratio = lambda a, b: difflib.SequenceMatcher(None, a, b).ratio()

    def match(w, others):
        best = 0.0
        for x in others:
            if w == x:
                return 1.0
            if len(w) >= 3 and (x.startswith(w) or w.startswith(x)):
                best = max(best, 0.8)
            best = max(best, ratio(w, x) if min(len(w), len(x)) >= 4 else 0)
        return best if best >= 0.75 else 0.0
    return (0.45 * sum(match(w, n) for w in q) / len(q) + 0.25 * sum(match(w, q) for w in n) / len(n) +
            0.3 * ratio(' '.join(q), ' '.join(n)))


class Missions:
    """The mission rows of a savegen.Game: names, offers, routes and objectives."""

    def __init__(self, game, game_dir, lang=None):
        self.g, self.game_dir, self.archive = game, game_dir, game.t.archive
        self.lang, self._text = lang, None
        self.scripts = {}       # points.script()'s: {name: what it read}
        self.rules = rules.MissionRules(game)
        self.collect = game.t.by_id('FLD_QuestCollect')
        self.target = game.t.by_id('FLD_TargetList', ['posX1', 'posY1', 'posZ1', 'rad1', 'zone1'])
        self.missions = {i: r for i, r in game.q.items() if not r['prt_quest_id']}

    # names
    def name(self, mid):
        if self._text is None:
            self._text = text_table(self.archive, self.game_dir, self.lang, QUEST_TEXT, 'mission')
        return self._text.get(self.missions[mid][NAME_COL], '')

    def category(self, mid):
        c = self.missions[mid]['category']
        return CATEGORIES.get(c, str(c))

    def candidates(self, query, limit=8):
        """[(score, mission, name)] of the missions closest to a name, best first."""
        named = [(mid, self.name(mid)) for mid, r in self.missions.items() if r['category'] and r[NAME_COL]]
        return sorted(((score(query, nm), mid, nm) for mid, nm in named if nm), key=lambda x: (-x[0], x[1]))[:limit]

    def resolve(self, spec):
        """A mission from its id, a step's id, or the name the player sees (close is enough when only one is)."""
        s = str(spec).strip()
        if is_number(s):
            mid = int(s)
            mid = self.g.q.get(mid, {}).get('prt_quest_id') or mid
            if mid not in self.missions:
                fail('no mission %s (FLD_questlist rows %d to %d)' % (s, min(self.g.q), max(self.g.q)))
            return mid
        c = self.candidates(s)
        same = [x for x in c if x[0] == 1.0]
        if len(same) == 1 or (not same and c and c[0][0] >= 0.8 and (len(c) == 1 or c[0][0] - c[1][0] >= 0.1)):
            return c[0][1]
        fail("mission '%s' is not clear; name it by id:\n%s" % (s, '\n'.join(
            '  %-6d %-9s %s' % (m, self.category(m), nm) for sc, m, nm in c if sc > CLOSE) or '  (nothing close)'))

    # offer
    def offer(self, mid):
        """The FLD_GameCondition rows that gate taking a mission."""
        r = self.missions[mid]
        own = r['GameCondition'] or r[OFFER_COL]
        if own:
            return [own]
        best, top = [], -1
        for gid in self.g.cond:
            parts = [(ty, sub) for ty, sub in self.g.parts(gid) if isinstance(sub, dict)]
            if any(ty == 2 and any(q == mid and lo == 0 and hi <= 1 for q, lo, hi in self.g.quest_slots(sub))
                   for ty, sub in parts):
                lo = max([sub['S_FLG_MIN'] for ty, sub in parts if ty == 1] or [0])
                if lo > top:
                    best, top = [gid], lo
        return best

    def story_range(self, gids):
        lo, hi = 0, STORY_OPEN
        for gid in gids:
            for ty, sub in self.g.parts(gid):
                if ty == 1 and isinstance(sub, dict):
                    lo, hi = max(lo, sub['S_FLG_MIN']), min(hi, sub['S_FLG_MAX'] or STORY_OPEN)
        return lo, hi

    # steps
    def objectives(self, step):
        """What a step asks for: [{'slot', 'kind', ...}], the numbers as the tables have them."""
        t = self.rules.task.get(self.g.q[step].get(TASK_ID)) or {}
        out = []
        for slot, (ty, target, navi, progress, goal) in enumerate(OBJ_COLS):
            if not t.get(ty):
                continue
            o = {'slot': slot, 'kind': 'type %d' % t[ty], 'target': t[target]}
            if t[ty] == 1:
                o['kind'] = {0: 'go', 1: 'talk', 4: 'event'}.get(t[progress], 'go, progress %d' % t[progress])
                if t[progress] == 1:
                    o['npc'] = t[goal]
            elif t[ty] == rules.FIGHT:
                s = self.rules.fight.get(t[target], {})
                o.update(kind='fight', enemy=s.get(ENEMY), count=s.get(rules.FIGHT_COUNT) or 0,
                         counter=s.get(rules.FIGHT_COUNTER) or 0)
            elif t[ty] == 3:
                c = self.collect.get(t[target], {})
                o.update(kind='collect', item_type=c.get(ITEM_TYPE) or 0, item=c.get(ITEM) or 0,
                         count=c.get(ITEM_COUNT) or 0)
            elif t[ty] == 17:
                o['kind'] = 'condition'
            p = self.target.get(t[navi])
            if p:
                o['place'] = {'zone': p['zone1'], 'map': ZONES.get(p['zone1'], 'zone %d' % p['zone1']),
                              'pos': [round(p[k], 2) for k in ('posX1', 'posY1', 'posZ1')], 'radius': p['rad1']}
            out.append(o)
        return out

    def route(self, mid, choices=''):
        """[(step row, 2 or 3)] the choices lead through (rules.MissionRules.route); a choice too many is an error."""
        route = self.rules.route(mid, choices)[0]
        n = len(self.rules.decisions(route))
        if len(choices) > n:
            fail('mission %d: %d choices, but this route has %d' % (mid, len(choices), n))
        return route

    def pick_step(self, mid, route, spec):
        """The position on a route of a step: its number from 1, r<row>, first, last, first talk or last talk."""
        s = str(spec or 'first').strip().lower()
        rows = [r for r, _ in route]
        if not rows:
            fail('mission %d has no steps' % mid)
        if s[:1] == 'r' and is_number(s[1:]):
            if int(s[1:]) not in rows:
                fail('step row %s is not on the route %s of mission %d (--choices picks another)' % (s[1:], rows, mid))
            return rows.index(int(s[1:]))
        if is_number(s):
            return number('step', s, 1, len(rows)) - 1
        kinds = [[o['kind'] for o in self.objectives(r)] for r in rows]
        talks = [i for i, k in enumerate(kinds) if k and set(k) == {'talk'}]
        at = {'first': [0], 'last': [len(rows) - 1], 'first talk': talks[:1], 'last talk': talks[-1:]}.get(s)
        if at is None:
            fail("step '%s': a number, r<row>, first, last, first talk or last talk" % spec)
        if not at:
            fail('mission %d has no talk step on its route %s' % (mid, rows))
        return at[0]

    def describe(self, mid, choices=''):
        """The text of `mission show`."""
        gids = self.offer(mid)
        lo, hi = self.story_range(gids)
        out = ['mission %d (%s): %s' % (mid, self.category(mid), self.name(mid)),
               '  offered from story %d%s, conditions %s' % (lo, '' if hi == STORY_OPEN else ' to %d' % hi, gids)
               if gids else '  no offer condition in the tables',
               '  client npc %s' % self.missions[mid][CLIENT_COL]]
        route = self.route(mid, choices)
        both = self.rules.decisions(route)
        for i, (row, _) in enumerate(route, 1):
            obs = ', '.join(show(o) for o in self.objectives(row))
            r = self.g.q[row]
            out.append('  %2d  row %-5d %s%s' % (i, row, obs or '-', ' [choice: a row %d, b row %d]' % (
                r['next_quest_a'], r[NEXT_B]) if row in both else ''))
        return '\n'.join(out)

    def page_items(self, step):
        """[(item type, id, count)] the talk pages of a step look for. A page whose check names the step as active
        ('QUEST', row, 1) and an item ('TRANS', FLD_QuestCollect row; 'ITM_PRECIOUS', id) plays only while the player
        holds it; without it the talk falls back to an earlier page, which ends without the choice the step needs. In
        play the step before gives it. The game ignores the value a TRANS check is given. Pages can be alternatives:
        all their items are listed, each with the highest count."""
        label, out = self.g.q[step].get(LABEL) or '', {}
        for n in range(1, 41) if len(label) >= 4 else ():
            path = 'script/jp/qev%s%02d.sb' % (label[:4], n)
            if not self.archive.has(path):
                continue
            try:
                blocks = script_conditions(self.archive.read(path))
            except DAMAGED as e:
                fail('%s in the game files is damaged: %s' % (path, e))
            for block in blocks:
                if ('QUEST', step, 1) not in block:
                    continue
                for kind, i, v in block:
                    if kind == 'TRANS' and i in self.collect:
                        c = self.collect[i]
                        most(out, (c[ITEM_TYPE], c[ITEM]), c[ITEM_COUNT] or 1)
                    elif kind == 'ITM_PRECIOUS' and v:
                        most(out, (IMPORTANT, i), 1)
        return [(*k, n) for k, n in out.items()]


def most(counts, key, n):
    """Keep the higher count of a key."""
    counts[key] = max(counts.get(key, 0), n)


def show(o):
    extra = {'talk': ' to npc {npc}', 'fight': ' enemy {enemy} x{count}',
             'collect': ' item {item_type}:{item} x{count}', 'condition': ' {target}'}.get(o['kind'], '')
    return o['kind'] + extra.format(**o)


def script_conditions(data):
    """[[(kind, id, value)]] of a script: the evt_cond.state calls between each evt_cond.begin and evt_cond.exec."""
    lines, blocks, cur = sbv2dis.listing(data).splitlines(), [], None
    for i, line in enumerate(lines):
        if 'evt_cond.begin' in line:
            cur = []
        elif 'evt_cond.exec' in line and cur is not None:
            blocks.append(cur)
            cur = None
        elif 'evt_cond.state' in line and cur is not None and i >= 4:       # pushed: value, id, kind, the count
            kind = re.search(r"'([^']*)'", lines[i - 2])
            cur.append((kind.group(1) if kind else '?', pushed(lines[i - 3]), pushed(lines[i - 4])))
    return blocks


def pushed(line):
    """The number a push line of a listing leaves, or None."""
    t = line.split()
    op = t[1] if len(t) > 1 else ''
    if op.startswith('CONST_') and op[6:].isdigit():
        return int(op[6:])
    if op.startswith('CONST_I'):
        return int(t[2])
    if op.startswith('POOL_INT') and len(t) > 3:
        return int(t[3])
    return {'LD_TRUE': 1, 'LD_FALSE': 0}.get(op)


def choice_letters(text):
    """'ab' of --choices "a,b" or "ab"."""
    s = re.sub(r'[\s,]', '', str(text or '')).lower()
    if set(s) - set('ab'):
        fail("choices '%s': letters a and b, one for each branch in the order they come up" % text)
    return s


def chapter_before(game, story):
    """The earliest chapter whose end reaches a story value (0: none has to be done)."""
    if story <= 1001:
        return 0
    return next((k for k in sorted(CHAPTER_ROWS) if game.chapter_end[k] >= story), max(CHAPTER_ROWS))


def start(st, ms, mid, step=None, choices='', objectives='done'):
    """Put a mission in progress at a step into a state, and what it asks for (see the module notes); returns the
    report's entry. Objectives: 'done' leaves the active step's to the player, 'full' meets them too, 'none' also leaves
    out the small missions earlier steps asked for and the items a talk needs; else kill counts, one per objective."""
    index = ms.missions[mid][MISSION_INDEX]
    if not index:
        fail("mission %d has no state in the game's flags, so it can't be in progress" % mid)
    same = [m for m in [*CHAPTER_ROWS.values(), *st.done] if m != mid and st.g.q[m][MISSION_INDEX] == index]
    if same:
        fail("mission %d shares its state with mission %d, so it can't be in progress on its own" % (mid, same[0]))
    objectives = str(objectives or 'done').strip().lower()
    route = ms.route(mid, choices)
    at = ms.pick_step(mid, route, step)
    row, why = route[at][0], 'mission %d' % mid
    passed = route[:at]
    for r in st.g.steps.get(mid, []):
        if r[STEP_INDEX]:
            st.flags[(2, r[STEP_INDEX])] = 0
    met = {}
    for r, v in passed:
        rules.merge(met, ms.rules.finished_step(r, v))
        slots = ms.rules.met(r, v)
        for o in ms.objectives(r) if objectives != 'none' else ():
            if o['kind'] == 'condition' and o['slot'] in slots:
                st.require_condition(o['target'], '%s step row %d' % (why, r))
    st.flags.update({k: v for k, v in met.items() if v or k in st.flags})
    st.flags.update({(2, index): 1, (1, TAKEN_BASE + mid): 1, (1, TAKEN_BASE + row): 1})
    if st.g.q[row][STEP_INDEX]:
        st.flags[(2, st.g.q[row][STEP_INDEX])] = 1
    if ms.rules.flag(mid, rules.ARRIVAL):
        st.flags[(1, ms.rules.flag(mid, rules.ARRIVAL))] = 1
    st.done.pop(mid, None)
    obs = ms.objectives(row)
    meet_objectives(st, obs, objectives, '%s step row %d' % (why, row))
    if mid in st.accept:            # after what it asks for, as State.require_mission lists a finished one
        st.accept.remove(mid)
    st.take(mid)
    if objectives != 'none':
        for item in ms.page_items(row):
            most(st.mission_items, item[:2], item[2])
            st.notes.append('%s step row %d: its talk looks for item %d:%d x%d, granted' % (why, row, *item))
    st.grants += ['item %d %d %d' % (*k, n) for k, n in st.mission_items.items()]
    for r in ms.rules.decisions(passed)[len(choices):]:
        st.notes.append('%s: branch at step row %d passed with choice a (--choices picks b)' % (why, r))
    st.notes.append('%s: in progress at step %d of %d (row %d); it shows after the game has saved and loaded it' % (
        why, at + 1, len(route), row))
    return {'id': mid, 'step': at + 1, 'step_row': row, 'route': [r for r, _ in route], 'choices': choices,
            'client_npc': ms.missions[mid][CLIENT_COL], 'objectives': obs,
            'place': next((o['place'] for o in obs if 'place' in o), None)}


def meet_objectives(st, obs, how, why):
    """The active step's objectives: all of them ('full'), or kill counts of its fights ('2', ',3')."""
    if how in ('done', 'none'):
        return
    counts = [] if how == 'full' else [x.strip() for x in how.split(',')]
    if len(counts) > len(obs):
        fail('objectives %s: %s has %d (done, full, none, or kill counts)' % (how, why, len(obs)))
    counts += ['' if counts else 'full'] * (len(obs) - len(counts))
    kills = {}
    for o, n in zip(obs, counts):
        if not n or (n == 'full' and o['kind'] in ('talk', 'go', 'event')):
            continue
        if o['kind'] == 'fight' and o['counter'] and o['count']:
            most(kills, (8, o['counter']), o['count'] if n == 'full' else number('kills', n, 0, o['count']))
        elif n != 'full':
            number('kills', n, 0, 255)
            fail('objectives %s: objective %d of %s is no fight with a kill count' % (how, o['slot'] + 1, why))
        elif o['kind'] == 'condition':
            st.require_condition(o['target'], why)
        elif o['kind'] == 'collect' and o['item'] and o['count']:
            most(st.mission_items, (o['item_type'], o['item']), o['count'])
        else:
            st.bypassed.append((why, 'objective %d (%s) is not written' % (o['slot'] + 1, show(o))))
    st.flags.update(kills)          # two fights can share a counter
