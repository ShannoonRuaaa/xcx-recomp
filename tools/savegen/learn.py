"""What the story leaves in a save by itself (savegen.py state --learned): the flags, named settings, seen marks, items
and small missions of the scenes it has played. Read from the player's own scripts; nothing is listed here.

- A scene has played when it moves the chapter: it sets a story value, ends a step of the chapter or takes it. So has a
  scene that leads into one of those, or that one of those leads into by itself. The others are optional, or left over
  from another version of the story. Of scenes that move it alike, one plays. Real saves have the scenes this finds.
- A scene writes flags (fld.setFlag<bits>) and named settings (evt_status.set: people met, chart links, achievements).
  Later play moves some of them on, so a value is the one the scene leaves. The settings go through the game's own
  setter, as grant lines; relations.py then takes over those of people met and chart links. What a scene writes only
  if a flag or a setting has some value is left out.
- The chapter's field script writes flags too. Those of a function that plays such a scene are lasting; one that an
  event point waits for is the script's own switch, and points.py sets it where a state needs it.
- A small mission is done when the scenes start it and end its last step. Ending a step of one nobody started does
  nothing: many real saves past such a scene don't have the mission.
- Between chapters a scene of its own (ROUTER) lets the player pick one of six city scenes, each once. A state has them
  picked in order.
"""
import re

import points
import rules
import sbv2dis
from gameconst import (CHAPTER_ROWS, CITY_TAKEN, FLAG_COLS, SCENE_LISTED_AGAIN, SCENE_SEEN, SCENE_SEEN_ROUTER)

ROUTER = '99'                           # the scenes xs99...: the router, then one for each city scene
STORY_SETTINGS = re.compile('SCENARIO|QUEST_|MONEY$')      # story and missions are the state's own, money is --funds
FLAG = re.compile(r'fld\.setFlag(\d+)')


def scenes(ms, prefix):
    """The scenes of a prefix the game has, in order."""
    return sorted(n for h, n in points.scene_files(prefix).items() if h in ms.archive.files)


class Story:
    """What the scenes of the chapters leave, for one game folder."""

    def __init__(self, ms):
        self.ms, self.g = ms, ms.g
        self._chapters, self._played = {}, {}       # what chapter() and played() worked out
        listed = [n for p in [*('%02d' % k for k in range(1, 13)), '30', '31', '32', '33'] for n in scenes(ms, p)]
        self.seen = {n: SCENE_SEEN + i + sum(more for after, more in SCENE_LISTED_AGAIN.items() if n > after)
                     for i, n in enumerate(listed)}
        self.router = scenes(ms, ROUTER)
        self.seen.update({n: SCENE_SEEN_ROUTER + i for i, n in enumerate(self.router)})
        self.waits, self.started = set(), set()     # 1-bit flags event points wait for; scenes field scripts start
        width, index, _ = FLAG_COLS
        fields = set()
        for e in self.g.t.rows('FLD_EventPopList', points.EVENT_COLS):
            fields.add(e['script_name'].replace('.sb', ''))
            self.waits.update(s[index] for ty, s in self.g.parts(e['gameCondId'])
                              if ty == 4 and isinstance(s, dict) and s[width] == 1)
        for name in sorted(fields - {''}):      # the names in its texts will do: listing them all takes long
            self.started.update(filter(points.SCENE.fullmatch, points.read_script(ms, name, sbv2dis.texts) or ()))
        self.city = {x for n in self.router for calls in self.script(n).values() for x in quits(calls)}

    def script(self, name):
        return points.script(self.ms, name)[0]

    def chapter(self, key):
        if key not in self._chapters:
            self._chapters[key] = points.Chapter(self.ms, key)
        return self._chapters[key]

    def played(self, key):
        """The chapter's scenes a player who finished it has seen, in order."""
        if key not in self._played:
            self._played[key] = self._scenes_played(key)
        return self._played[key]

    def _scenes_played(self, key):
        c, s = self.chapter(key), self.chapter(key).scenes
        into = {n: {m for m in s if n in s[m]['next'] and m != n} for n in s}
        does = {n: x['sets'] | {('ends', r) for r in x['ends'] & {*c.steps}} | ({'takes'} if x['takes'] else set())
                for n, x in s.items()}
        moves = {n for n in s if does[n]}
        started = {n for n in s if n in self.started or into[n]}

        def other(n):
            """Whether another scene does this one's work: one that something starts, or the first of them."""
            return any(does[n] == does[m] and (n not in started or m < n) for m in moves & started - {n})
        out = {n for n in moves if not other(n)}
        todo = list(out)
        while todo:
            n = todo.pop()
            then = {x for x in s[n]['next'] if x in s and x != n}
            on = {x for x in then if x in moves or s[x]['next']}       # the others are dead ends when there is a choice
            before = {m for m in into[n] if m in self.started or n not in self.started and len(into[n]) == 1}
            new = ((on or then) | before) - out
            out |= new
            todo += new
        return sorted(out)

    def before(self, key, story, row):
        """The scenes played when the chapter stands at a story value and an active step: those whose story values it
        has reached and whose steps are done. One that does neither goes with the scene it leads into or follows, else
        with the one before it."""
        c, names = self.chapter(key), self.played(key)
        done = set(c.steps[:c.steps.index(row)])
        out = {}
        for n in names:
            s = c.scenes[n]
            ends = s['ends'] & {*c.steps}
            if self.again(key, n):
                out[n] = bool(ends & done)
            elif s['sets'] or ends:
                out[n] = max(s['sets'], default=0) <= story and ends <= done
        for _ in names:
            for n in names:
                if n not in out:
                    near = [out[x] for x in names if x in out and x != n and (x in c.scenes[n]['next'] or
                                                                              n in c.scenes[x]['next'])]
                    if near:
                        out[n] = any(near)
        last = False
        for n in names:
            last = out.setdefault(n, last)
        return [n for n in names if out[n]]

    def again(self, key, name):
        """The steps a scene ends one by one, if it plays once for each: it has a function for every step and place."""
        c = self.chapter(key)
        by = c.scenes[name]['by']
        steps = [r for r in c.steps if r in by]
        return steps if len(steps) > 1 and all(len(by[r]) > 1 for r in steps) else []

    def writes(self, key, names, row=None):
        """The calls that write something, of these scenes and of the field script's functions that play them, up to
        the active step `row`. A scene that plays again for each step is seen at another place each time. What a
        function of the field script does before a scene, such as counting a fight, is done once that scene has played;
        what it does after its last scene, once that one has."""
        c, said, field = self.chapter(key), [], []
        done = c.steps[:c.steps.index(row)] if row else c.steps
        for n in names:
            by, steps = c.scenes[n]['by'], self.again(key, n)
            out = {f for r in steps for f in by[r]}
            out -= {by[r][i % len(by[r])] for i, r in enumerate(steps) if r in done}
            said += [call for f, calls in self.script(n).items() if f not in out for call in surely(calls)]
        plays = {'fld.playEvent', *(f for f, calls in c.functions.items() if ('fld.playEvent', ['?']) in calls)}
        for calls in c.functions.values():
            part, last = [], None
            for name, args in calls:
                if name in plays and args[:1] and args[0] in self.played(key):
                    last = args[0]
                    field += part if last in names else []
                    part = []
                elif not (name == 'fld.setFlag1' and args[-1] in self.waits):
                    part.append((name, args))
            field += part if last in names else []
        return said, field


def surely(calls):
    """The calls of a function outside an `if` on a flag or on what evt_cond.state asks. An `else` is not seen: what it
    holds would count as always done (no scene writes anything in one)."""
    depth = 0
    for call in calls:
        depth += {points.IF: 1, points.END: -1}.get(call[0], 0)
        if not depth:
            yield call


def quits(calls):
    return {x for name, args in calls if name == 'evt_quit.script' for x in args[:1] if isinstance(x, str)}


def apply(st, ms, inside=None):
    """Add to a savegen State what its finished chapters left, and the scenes of a chapter under way: `inside` is
    (chapter key, active step row). Flags the state has stay, and so does the mission it is made for. Returns the small
    missions the scenes started and did not end, {mission: its active step}."""
    story, flags, status, items, left = Story(ms), {}, {}, [], []
    ended, begun = {}, {}       # step row, mission -> the chapter whose scene ends, starts it
    parts = [(k, story.played(k), None) for k in st.chapters_done]
    if inside:
        parts.append((inside[0], story.before(inside[0], st.story, inside[1]), inside[1]))
    st.story_rules, st.scenes = story, [(key, names) for key, names, _ in parts]
    picked = 0
    for key, names, row in parts:
        said, field = story.writes(key, names, row)
        for name, args in said + field:
            const = all(isinstance(x, int) for x in args[:2])
            m = FLAG.fullmatch(name)
            if m and len(args) == 2 and const:
                flags[int(m[1]), args[1]] = args[0]
            elif name == 'evt_status.set' and len(args) == 3 and const:
                if args[2] == 'QUEST_COMP1':
                    ended.setdefault(args[1], key)
                elif not STORY_SETTINGS.match(args[2]):
                    status[args[2], args[1]] = args[0]
            elif name == 'evt_quest.play' and args[-1:]:
                begun.setdefault(args[-1], key)
            elif name == 'fld.addItem' and len(args) == 3 and const:
                items.append((args[2], args[1], args[0]))
            elif name in ('fld.addMiranium', 'fld.addInnerEquipToItemBox'):
                left.append('%s %s' % (name, args[0]))
            elif name == 'fld.removeInnerEquipFromItemBox':
                left = [x for x in left if x != 'fld.addInnerEquipToItemBox %s' % args[0]]
        flags.update({(1, story.seen[n]): 1 for n in names})
        if story.city & {*names}:
            picked += 1
            status['CITY_MULTI', CITY_TAKEN + picked - 1] = 1
            flags.update({(1, story.seen[n]): 1 for n in story.router[:1] + story.router[picked:picked + 1]})
    for k, v in flags.items():
        st.flags.setdefault(k, v)
    st.grants += ['status %s %d %d' % (name, i, v) for (name, i), v in status.items()]
    st.grants += ['item %d %d %d' % x for x in items]
    for ty, i, n in items:
        st.mission_items[ty, i] = st.mission_items.get((ty, i), 0) + n      # for the report's `expect`
    open_, left_by, log = {}, rules.MissionRules(st.g), {}
    own = {*CHAPTER_ROWS.values(), *([st.mission['id']] if st.mission else ())}

    def logged(key, take):
        """Do `take`, and move the missions it adds to the log behind the chapter that has them."""
        n = len(st.accept)
        take()
        new = st.accept[n:]
        if new:
            del st.accept[n:]
            at = st.accept.index(log.get(key, CHAPTER_ROWS[key])) + 1
            st.accept[at:at] = new
            log[key] = new[-1]
    for row, key in sorted(ended.items()):
        mid = st.g.q[row]['prt_quest_id'] if row in st.g.q else 0
        if mid in begun and mid not in own and row == st.g.chain(mid)[-1]['_id']:
            logged(begun[mid], lambda: st.require_mission(mid, 'the story ends it'))
            st.uncounted.update(k for k in left_by.step_objectives(row) if k[0] == 8)    # the scene ends it, not kills
    for mid, key in begun.items():
        if mid in st.g.q and not st.g.q[mid]['prt_quest_id'] and mid not in st.done and mid not in own:
            open_[mid] = next((r['_id'] for r in st.g.chain(mid) if r['_id'] not in ended), None)
            logged(key, lambda: st.take(mid))
    st.notes.append('the story scenes (tools/savegen/learn.py): %d played, %d flags, %d named settings, %d items' % (
        sum(len(names) for _, names, _ in parts), len(flags), len(status), len(items)))
    if left:
        st.notes.append('the story also gives, with no grant line for it: %s' % ', '.join(left))
    return open_
