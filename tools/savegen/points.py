"""The points inside a story chapter a state can stand at (savegen.py state --at, savegen.py points): before each step,
before each scripted fight, and before a named cutscene. Worked out from the player's own tables and event scripts.

How the story moves:
- A chapter is a mission row of FLD_questlist; its steps are chained by next_quest_a. A step's task (FLD_QuestTask)
  has up to three objectives (missions.Missions.objectives).
- The scene scripts (xsCCSSnnnn: chapter, scene) set the story value, evt_status.set(0, value, SCENARIO), take the
  chapter, evt_quest.play(row), and name the scene that follows, evt_quit.script(scene).
- A step ends at a scene that completes it, evt_status.set(0, row, QUEST_COMP1), or sets the flag its row waits for,
  fld.setFlag1(1, waitComp). The game completes a step with neither by itself, and the story stays where it is.
- The chapter's field script (chaptN) runs scenes and scripted fights from event points (FLD_EventPopList: the script,
  its entry number and the condition it waits for: a story range, often script flags). _main_ switches from the entry
  number to one function per event point; `Chapter.sequence` is what that function goes through, in order.
- An event point that waits for a range of story values goes on from the story's value. After a lost fight, another one
  that waits for a flag the script then set starts that fight again.

A point stands where a player's save can stand: something in the game waits at its story value. When that takes a script
flag, the point has it (`flags`).
"""
import functools
import re

import missions
import sbv2dis
from didyoumean import fail, unknown
from gameconst import CHAPTER_ROWS, FLAG_COLS, STORY_THOUSANDS
from gamefiles import xxh64

# xs<prefix>...; the others are the chapter's two digits. Chapter 12 ends in the scenes xs30...
SCENE_PREFIX = {12: ('12', '30'), 13.1: ('31',), 13.2: ('32',), 13.3: ('33',)}
FIELD_SCRIPT = {13.1: 'chapt31', 13.2: 'chapt32', 13.3: 'chapt33'}      # the others are chapt<N>
EVENT_COLS = ('script_name', 'script_start_id', 'gameCondId')
SPAWNS = ('btl_func.RequestEnpop', 'btl_func.RequestEnpop2')
SCENE = re.compile(r'xs\d{8}')
IF, END = 'if', 'end if'     # functions(): around what a condition guards


@functools.cache
def scene_files(prefix):
    """{file hash: scene} of every scene name a chapter can have (the last three digits stay below 200)."""
    names = ('xs%s%03d%03d' % (prefix, a, b) for a in range(1000) for b in range(0, 200, 5))
    return {xxh64(('/script/jp/%s.sb' % name).encode()): name for name in names}


def functions(listing):
    """({function: [(native or function called, pushed constants, first pushed first; '?': not a constant)]},
    {entry number: function}) of a script's listing. What is done only when a condition holds, on a flag or on what
    evt_cond.state asks, stands between an (IF, []) and an (END, [])."""
    out, cases, called, stack, cur, asks, ends = {}, {}, {}, [], None, False, []
    for line in listing.split('\n'):
        p = line.split()
        if line.startswith('func '):
            cur, stack, asks, ends = p[1], [], False, []
            out[cur] = []
            continue
        if cur is None or len(p) < 2:
            continue
        op = p[1]
        while ends and p[0] not in ('case', 'default') and int(p[0], 16) >= ends[-1]:
            out[cur].append((END, []))
            ends.pop()
        if p[0] == 'case':
            if cur == '_main_':
                cases[int(p[3], 16)] = int(p[1])
        elif op.startswith('PLUGIN') or op == 'CALL':
            n = stack[-1] & 0xff if stack and isinstance(stack[-1], int) else 0
            out[cur].append((p[-1], stack[-1 - n:-1] if n else []))
            stack = []
            asks = (asks or p[-1] == 'evt_cond.state' or p[-1].startswith('fld.getFlag')) and p[-1] != 'evt_cond.begin'
            if op == 'CALL' and cur == '_main_':
                called[int(p[0], 16)] = p[-1]
        elif op.startswith('CONST_') and op[6:].isdigit():
            stack.append(int(op[6:]))
        elif op.startswith('CONST_I'):
            stack.append(int(p[2]))
        elif op.startswith('POOL_INT'):
            stack.append(int(p[3]))
        elif op.startswith('POOL_STR'):
            stack.append(' '.join(p[3:]).strip("'"))
        elif op in ('EQ', 'NE', 'LT', 'GT', 'LE', 'GE', 'JPF', 'JMP', 'RET'):
            stack = []
            if op == 'JPF':
                if asks:
                    out[cur].append((IF, []))
                    ends.append(int(p[-1], 16))
                asks = False
        else:
            stack.append('?')
    entries = {}
    # A case leads to a push of the argument count, then the call. The few that call with arguments run no story part.
    for at, number in cases.items():
        if at + 1 in called:
            entries[number] = called[at + 1]
    if not {*entries.values()} <= {*out}:
        raise ValueError('a call of no function')
    return out, entries


def read_script(ms, name, read=lambda data: functions(sbv2dis.listing(data))):
    """`functions` of a script, or what `read` makes of its bytes; None when the game has no such script."""
    path = 'script/jp/%s.sb' % name
    try:
        return read(ms.archive.read(path)) if ms.archive.has(path) else None
    except missions.DAMAGED as e:
        fail('%s in the game files is damaged: %s' % (path, e))


def script(ms, name):
    """`functions` of a script; nothing when the game has no such script. Read once for each Missions, which keeps it:
    a functools.cache here would keep every Missions, and the game tables with it, until the program ends."""
    if name not in ms.scripts:
        ms.scripts[name] = read_script(ms, name) or ({}, {})
    return ms.scripts[name]


class Chapter:
    """One chapter's points: `points`, a list of {'name', 'row', 'story', 'place', 'flags'} (`row`: the active step), in
    the order they are listed."""

    def __init__(self, ms, key):
        self.ms, self.g, self.key, self.name = ms, ms.g, key, 'ch%s' % key
        self.first = STORY_THOUSANDS.get(key, int(key)) * 1000 + 1
        self.steps = [r['_id'] for r in self.g.chain(CHAPTER_ROWS[key])]
        self.asks = {row: ms.objectives(row) for row in self.steps}
        self.scenes = self._scenes()
        self.functions, entries = self.script(FIELD_SCRIPT.get(key, 'chapt%s' % key))
        self.events = self._events(entries)
        self.fights = self._fights()        # step row: its scripted fights in order, (story value, enemies)
        self.start = self._walk()           # step row: story value
        self.at = self._step_points()
        self.points = list(self.at.values()) + self._fight_points()
        self._scene_points()

    def script(self, name):
        return script(self.ms, name)

    def _scenes(self):
        """{scene: {'sets': story values, 'ends': step rows (other missions' too), 'takes': whether it takes the
        chapter, 'next': the scenes that can follow, 'by': {step row: its functions that end it}}} of the chapter's
        scenes, by name."""
        flags = {r['waitComp']: r['_id'] for r in self.g.t.rows('FLD_questlist', ['waitComp'])
                 if r['_id'] in self.steps and r['waitComp']}
        out = {}
        prefixes = SCENE_PREFIX.get(self.key, ('%02d' % self.key,))
        for h, name in (x for p in prefixes for x in scene_files(p).items()):
            if h not in self.ms.archive.files:
                continue
            s = out[name] = {'sets': set(), 'ends': set(), 'takes': False, 'next': set(), 'by': {}}
            for fn, native, args in ((f, *call) for f, calls in self.script(name)[0].items() for call in calls):
                if native == 'evt_status.set' and len(args) >= 2 and isinstance(args[-2], int):
                    if args[-1] == 'SCENARIO':
                        s['sets'].add(args[-2])
                    elif args[-1] == 'QUEST_COMP1':
                        s['ends'].add(args[-2])
                        s['by'].setdefault(args[-2], []).append(fn)
                elif native == 'fld.setFlag1' and args[:1] == [1] and args[-1] in flags:
                    s['ends'].add(flags[args[-1]])
                    s['by'].setdefault(flags[args[-1]], []).append(fn)
                elif native == 'evt_quest.play' and args[-1:] == [CHAPTER_ROWS[self.key]]:
                    s['takes'] = True
                elif native == 'evt_quit.script':
                    s['next'].update(args[:1])
        return out

    def run(self, scene):
        """The scene and the chapter's scenes that follow it by themselves."""
        out, todo = [], [scene]
        while todo:
            name = todo.pop()
            if name in self.scenes and name not in out:
                out.append(name)
                todo += self.scenes[name]['next']
        return out

    def story_after(self, scene, story):
        """The story value once the scene and the ones that follow it have played at `story`."""
        return max([story, *(v for n in self.run(scene) for v in self.scenes[n]['sets'])])

    def ended(self, scene):
        """The chapter's steps that end while the scene and the ones that follow it play, in order."""
        ends = {row for n in self.run(scene) for row in self.scenes[n]['ends']}
        return [row for row in self.steps if row in ends]

    # what the field script does

    def _events(self, entries):
        """The chapter's event points, by their story values: [{'id', 'lo', 'hi', 'flags': {1-bit flag: value it waits
        for}, 'plays': [(story value, part)] of its sequence}]."""
        out, field = [], FIELD_SCRIPT.get(self.key, 'chapt%s' % self.key)
        width, index, value = FLAG_COLS
        for i, e in sorted(self.g.t.by_id('FLD_EventPopList', EVENT_COLS).items()):
            fn = entries.get(e['script_start_id'])
            if e['script_name'].replace('.sb', '') != field or not fn:
                continue
            parts = [(ty, sub) for ty, sub in self.g.parts(e['gameCondId']) if isinstance(sub, dict)]
            spans = [(s['S_FLG_MIN'], s['S_FLG_MAX']) for ty, s in parts if ty == 1]
            if spans:
                out.append({'id': i, 'lo': spans[0][0], 'hi': spans[0][1],
                            'plays': self._dated(spans[0][0], self.sequence(fn)),
                            'flags': {s[index]: s[value] for ty, s in parts if ty == 4 and s[width] == 1}})
        return sorted(out, key=lambda e: (e['lo'], e['hi']))

    def sequence(self, fn):
        """What a function goes through, in order: scenes (names) and scripted fights (tuples of the enemies' script
        ids; none for a fight the scripts name no id for). It calls the function of the next part itself, and one that
        goes on from the story's value has the same parts more than once."""
        out = []
        for x in self._parts(fn, {fn}):
            if x not in out or (x == () and isinstance(out[-1], str)):
                out.append(x)
        return out

    def _parts(self, fn, inside):
        out, enemies = [], []

        def fight():
            if enemies:
                out.append(tuple(x for x in enemies if x != '?'))
                enemies.clear()
        for name, args in self.functions[fn]:
            scene = next((x for x in args if isinstance(x, str) and SCENE.fullmatch(x)), None)
            if name in SPAWNS:
                enemies += args[-1:] or ['?']
            elif scene and 'fld.playEvent' in (name, *(n for n, _ in self.functions.get(name, ()))):
                fight()
                out.append(scene)
            elif name in self.functions and name not in inside:
                inner = self._parts(name, inside | {name})
                if any(isinstance(x, str) for x in inner):
                    fight()
                    out += inner
                elif inner:                     # a helper that spawns the enemies it is given
                    enemies += [y for x in inner for y in x] or ['?']
        fight()
        return out

    def _dated(self, now, plays):
        """[(story value, part)] of a sequence that starts at the story value `now`."""
        out = []
        for x in plays:
            out.append((now, x))
            if isinstance(x, str):
                now = self.story_after(x, now)
        return out

    def _waiting(self, story, fight=None, targets=()):
        """The flags an event point needs at a story value ({}: none), or None when none waits there. With `fight`, one
        that starts that fight at this value, before any other. `targets`: the event points the step asks for."""
        found = [e for e in self.events if e['lo'] <= story <= e['hi'] and (fight is None or fight == next(
            (x for at, x in e['plays'] if at == story and isinstance(x, tuple)), None))]
        found.sort(key=lambda e: (e['id'] not in targets, any(e['flags'].values()), len(e['flags'])))
        return found[0]['flags'] if found else None

    # the steps

    def _fights(self):
        """{step row: its scripted fights, [(story value it starts at, enemies)]}. A fight belongs to the step that ends
        next; with another fight right after it, to the step before that one's."""
        out = {}
        for e in self.events:
            row, later = None, None         # the step that ends next, the part played next
            for part in reversed(e['plays']):
                if isinstance(part[1], str):
                    if any(self.scenes[n]['ends'] for n in self.run(part[1])):
                        row = next(iter(self.ended(part[1])), None)     # None: a step off the chapter's chain
                elif row:
                    if isinstance(later, tuple):
                        row = self.steps[self.steps.index(row) - 1]
                    out.setdefault(row, set()).add(part)
                later = part[1]
        return {row: sorted(out[row]) for row in self.steps if row in out}

    def _walk(self):
        """{step row: the story value it starts at}."""
        out = {}
        story = max((self.story_after(n, 0) for n, s in self.scenes.items() if s['takes']), default=self.first)
        for row in self.steps:
            ends = [n for n, s in self.scenes.items() if row in s['ends']]
            # No event point waits here: another script's scene leads to the one that ends the step (chapter 2's start,
            # where a door plays it).
            if self._waiting(story) is None:
                story = max(story, min((e['lo'] for e in self.events if e['plays'] and e['plays'][0][1] in ends),
                                       default=0))
            out[row] = story
            # a scene that ends several steps sets the story when it ends the last
            story = max([story, *(self.story_after(n, story) for n in ends if self.ended(n)[-1] == row)])
        return out

    # the points

    def _step_points(self):
        out = {}
        for i, row in enumerate(self.steps, 1):
            story = self.start[row]
            # A step that only asks to go, with no target and no place, lasts while the scene that ends it plays
            # (chapter 10's last): loading a save at it finishes the chapter, so it gets no point.
            if self.asks[row] and all(o['kind'] == 'go' and not o['target'] and 'place' not in o
                                      for o in self.asks[row]):
                continue
            fight = next((enemies for at, enemies in self.fights.get(row, ()) if at == story), None)
            flags = self._waiting(story, fight, [o['target'] for o in self.asks[row] if o['kind'] == 'event'])
            if fight is not None and flags is None:
                continue
            out[row] = {'name': '%s-step%02d' % (self.name, i), 'row': row, 'story': story, 'flags': flags or {},
                        'place': next((o['place'] for o in self.asks[row] if 'place' in o), None)}
        return out

    def _point(self, name, row, story, flags):
        """The step's point at another story value; None when the step has none."""
        return dict(self.at[row], name='%s-before-%s' % (self.name, name), story=story,
                    flags=flags) if row in self.at else None

    def _fight_points(self):
        """Before each step's first scripted fight: where its event point waits, when it plays a scene and then the
        fight, else right at the fight."""
        out = []
        for row, fights in self.fights.items():
            lead = next((e for e in self.events
                         if e['plays'][1:2] == fights[:1] and self.ended(e['plays'][0][1])), None)
            if lead:
                at, story, flags = self.ended(lead['plays'][0][1])[0], lead['lo'], lead['flags']
            else:
                at, story, flags = row, fights[0][0], self._waiting(*fights[0])
            if flags is not None:
                out.append(self._point('fight-%d' % row, at, story, flags))
        out = [p for p in out if p]
        return out + [dict(p, name=self.name + '-before-boss') for p in out[-1:]]

    def _scene_points(self):
        """Add the points before a cutscene, <chapter>-before-<scene>."""
        seen = set()

        def add(scene, row, story, flags):
            p = scene not in seen and flags is not None and self._point(scene, row, story, flags)
            if p:
                seen.add(scene)
                self.points.append(p)
        for e in self.events:
            fight = None
            for story, x in e['plays']:
                if isinstance(x, tuple):
                    fight = (story, x)
                    continue
                values = [v for n in self.run(x) for v in self.scenes[n]['sets']]
                if x not in self.scenes or values and max(values) <= story:
                    continue            # another chapter's, or another version of the scene before
                # the step it ends first (the next one can start at the same value), else the last one that has started
                row = next(iter(self.ended(x) or [r for r in reversed(self.steps) if self.start[r] <= story]), None)
                if fight:               # won first
                    add(x, row, story, self._waiting(*fight))
                elif row not in self.fights or story <= self.fights[row][-1][0]:    # else the state has its fight unwon
                    add(x, row, story, e['flags'])
        # scenes that something else plays, such as a talk or arriving, and that end a step, themselves or through those
        # that follow
        led = {n for e in self.events for _, x in e['plays'] if isinstance(x, str) for n in self.run(x)}
        led.update(x for n, s in self.scenes.items() for x in s['next'] if x != n)
        for scene in self.scenes:
            row = next(iter(self.ended(scene)), None)
            if scene not in led and row in self.at:
                add(scene, row, self.at[row]['story'], self.at[row]['flags'])


def find(ms, name):
    """(chapter key, point) of a point's name."""
    name = str(name).strip()
    key = {'ch%s' % k: k for k in CHAPTER_ROWS}.get(name.partition('-')[0])
    if key is None:
        fail("no point '%s': a name is ch<chapter>-step<number> and the like (savegen.py points lists them)" % name)
    points = {p['name']: p for p in Chapter(ms, key).points}
    if name not in points:
        unknown('point', name, points, 'savegen.py points %s lists them' % key)
    return key, points[name]
