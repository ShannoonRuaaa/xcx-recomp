"""What real saves hold after each chapter that learn.py does not find in the story's scenes: short lists of flags, and
a mark per party member.

The lists come from our own play runs and from public saves (77 saves of 8 players in all; ids and values only). At
least 9 in 10 of the saves past the chapter hold each value. From chapter 9 on that rests on 4 players, from chapter 12
on 2, and all the entries of those last chapters but one region were seen in our own play runs too.
"""
import places
from gameconst import FLAG_COLS

# {chapter: 1-bit flags that are on once it is finished}; 0 is the prologue, which every state has behind it
PROLOGUE = {
    0: [39450, 39451, 39452, 39453, 39454, 39455, 39456,    # the seen marks of its scenes (before SCENE_SEEN)
        35346],                                             # its script sets this one
}
# Found on the way: column flg of the place table. visited.py finds those the missions lead to, and a FrontierNav site
# is found with its probe.
PLACES = {
    4: [6527],
    5: [6595, 6596],
    6: [6551],
    8: [6841],
    10: [6670, 6846],
    11: [6740, 6749],
    12: [6850],
    13.1: [6608],
}
REGIONS = {     # discovered regions (REGION_FLAG + zone) without a place that places.mark_regions could go by
    7: [6167],
    12: [6160],
}
BOXES = {       # opened treasure boxes that no segment of the map asks for
    4: [7051, 7052],
    5: [7050],
}
SWITCHES = {    # set by the chapter's script; learn.py leaves them out because event points wait for them
    7: [32682, 32687],
}
UNEXPLAINED = {     # that the saves have them is all we know
    0: [39962, 40090],
    3: [35372],
}
# {chapter: {(bits, index): value}}: three people the player has met by then, each with name, face, character, job and
# a mark (the second one's character differs between saves and is left out). No scene of the story sets them.
PEOPLE = {
    1: {(1, 464): 1, (1, 2513): 1, (8, 1965): 1, (8, 4014): 1, (1, 30070): 1},
    4: {(1, 170): 1, (1, 2219): 1, (8, 3720): 1, (1, 29776): 1},
    5: {(1, 907): 1, (1, 2956): 1, (8, 2408): 1, (8, 4457): 1, (1, 30513): 1},
}

# The table with a 2-bit mark per party member: rows of kind 3, with the member and the mark's flag
MARK_TABLE, MARK_KIND, MARK_MEMBER, MARK_FLAG = 'E5D1B1BB', '746585E5', '26BDAEE5', 'D5700453'
# The story value from which recruited members have it (one save right at 3010 lacks one); before it none do
MARKS_FROM = 3010


def after(chapter):
    """{flag key: value} a chapter adds."""
    lists = (PROLOGUE, PLACES, REGIONS, BOXES, SWITCHES, UNEXPLAINED)
    return {**{(1, i): 1 for listed in lists for i in listed.get(chapter, ())}, **PEOPLE.get(chapter, {})}


def joined(st, game, pc):
    """Whether the member's own condition for being in the party holds: their recruit flag is set, their mission is
    done, or their story range has begun (Lao keeps the mark when he leaves)."""
    parts = game.parts(game.members[pc]['in_cond'])
    return bool(parts) and all(
        sub['S_FLG_MIN'] <= st.story if kind == 1 else
        all(q in st.done for q, lo, _ in game.quest_slots(sub) if lo >= 2) if kind == 2 else
        st.flags.get((1, sub[FLAG_COLS[1]])) == 1 for kind, sub in parts)


def mark_members(st, game):
    """Give every member of the party so far their mark."""
    if st.story >= MARKS_FROM:
        for r in game.t.rows(MARK_TABLE, [MARK_KIND, MARK_MEMBER, MARK_FLAG]):
            if r[MARK_KIND] == 3 and joined(st, game, r[MARK_MEMBER]):
                st.flags[(2, r[MARK_FLAG])] = 1


def apply(st, game):
    """Add what the finished chapters' lists say, where the state says nothing yet, and what follows from the state."""
    n, boxes = len(st.flags), 0
    for chapter in (0, *st.chapters_done):
        boxes += sum((1, i) not in st.flags for i in BOXES.get(chapter, ()))
        for key, value in after(chapter).items():
            st.flags.setdefault(key, value)
    if boxes:
        st.bypassed.append(('real saves', 'treasure boxes opened, contents not granted: %d' % boxes))
    listed = len(st.flags) - n
    mark_members(st, game)
    places.show_new_la(st, game.t)
    places.mark_regions(st, places.places(game.t))
    st.notes.append('real saves also hold (tools/savegen/held.py): %d listed flags, %d for party members, New LA\'s '
                    'hexes and regions' % (listed, len(st.flags) - n - listed))
