"""What the game does once chapter 13 is finished: a save after it is a cleared one.

At the last scene's story value the game's field script gives five holofigures and shows three tips, then rewrites the
flags SYS_ClearRewriteFlags lists: the story goes back to the end of chapter 12, and chapter 13's missions, steps and
scene switches go back to 0, so that it can be played again. Then it saves and returns to the title. CLEARED tells such
a save from one that has finished chapter 12 only.

Checked against 5 cleared saves of 2 players: every row of the table but one holds in all of them. The other rewrite,
of what the steps leave (taken marks, objectives), is not in the table; those saves have it.
"""
from didyoumean import fail
from gameconst import CHAPTER_ROWS, MISSION_INDEX, STORY_OPEN, TAKEN_BASE

TABLE, WIDTH = 'SYS_ClearRewriteFlags', '57114EA0'      # columns: the flag's bits, flag_index, value
STORY = 16, 1                   # the story value, in the table like any other flag
CLEARED = 1, 41200              # set by the rewrite
NOT_IN_SAVES = {(1, 41202)}     # the table sets it, none of the 5 saves has it, and nothing in the game reads it
ACTS_DONE = (1, 40097), (1, 40098), (1, 40099)  # scenes set them (learn.py: as grants, which `--learned off` lacks)
SITES_DONE = 1, 40088           # one of act 3's scenes sets it whichever order the player takes them in
CITY_STATUS = 'CITY_MULTI_STS', 40022       # a named setting of scenes: number i is the 1-bit flag 40022 + i
LAST = max(CHAPTER_ROWS)

FIGURES, CLEAR_FIGURES = 0x9AC10, range(456, 461)       # game data: per ITM_FigList row u8 state (1: new), u8 count
CLEAR_TIPS = 250, 252, 255      # MNU_TipsList rows


def rewritten(tables):
    """{flag key: value} of the rewrite."""
    return {(r[WIDTH], r['flag_index']): r['value'] for r in tables.rows(TABLE, ['flag_index', 'value'])
            if (r[WIDTH], r['flag_index']) not in NOT_IN_SAVES}


def missions_reset(game):
    """The missions the rewrite sets back to not taken: chapter 13's own and what belongs to them."""
    new = rewritten(game.t)
    return {mid for mid, r in game.q.items() if not r['prt_quest_id'] and new.get((2, r[MISSION_INDEX])) == 0}


def apply(st, rules, see_tip):
    """Turn a finished state after chapter 13 into the cleared save the game makes of it. The last thing to do: what
    the chapter leaves is worked out at its own end. see_tip(row) marks a tip as seen."""
    new = rewritten(st.g.t)
    story = new.pop(STORY)
    reset = missions_reset(st.g)
    asked = reset & {*st.routes, st.mission and st.mission['id']}
    if asked:
        fail("mission %d can't be in a state after chapter 13: the cleared game resets it" % min(asked))
    for mid in reset:
        for key in left_behind(rules, mid):
            new.setdefault(key, 0)
        st.done.pop(mid, None)
    st.accept = [mid for mid in st.accept if mid not in reset]
    st.flags.update(new)
    st.flags.update(dict.fromkeys((*ACTS_DONE, SITES_DONE), 1))
    st.grants = [line for line in st.grants if city_flag(line) not in new]      # they come after the flags
    st.notes = [n for n in st.notes if not any(n.startswith('mission %d: ' % mid) for mid in reset)]
    st.data.update({FIGURES + 2 * i: ('u16', 0x101) for i in CLEAR_FIGURES})
    for row in CLEAR_TIPS:
        see_tip(row)
    for gid in st.mission_offer:
        for kind, sub in st.g.parts(gid):
            if kind == 1 and isinstance(sub, dict) and not (
                    sub['S_FLG_MIN'] <= story <= (sub['S_FLG_MAX'] or STORY_OPEN)):
                st.bypassed.append(('mission %d offer' % st.mission['id'], 'story %d..%d (cleared: %d)' % (
                    sub['S_FLG_MIN'], sub['S_FLG_MAX'], story)))
    st.notes.append('the game is cleared: story %d again instead of %d, and chapter 13 can be played again' % (
        story, st.story))
    st.story = story


def city_flag(line):
    """The flag key a grant line sets when it is a city status, else None."""
    word, name, number, *_ = *line.split(), '', ''
    return (1, CITY_STATUS[1] + int(number)) if (word, name) == ('status', CITY_STATUS[0]) else None


def left_behind(rules, mid):
    """The flags a mission and its steps leave besides their states: taken, objectives met, kills counted."""
    steps = [r['_id'] for r in rules.g.steps.get(mid, [])]
    return {(1, TAKEN_BASE + row) for row in (mid, *steps)}.union(*map(rules.step_objectives, steps))
