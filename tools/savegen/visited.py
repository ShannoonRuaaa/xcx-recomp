"""Where the finished missions took the player: places found, treasure boxes opened, map segments cleared.

All of it is read at run time from the player's own game files; none of it is stored here. gimmick/<map>/ has a
placement file for the places (arrangement_locationdata.gimk) and one for the treasure boxes
(arrangement_tboxpopdata.gimk): after a 16-byte `SPT ` header a `GIMK` section of 56-byte records (position, rotation
and size in three floats each at +8, the number of its label at +52), then a section with the labels, 16 bytes each.
Place and box have the same label in their tables.

The rules, checked against 77 real saves of 8 players, given only the missions and steps each has finished (4,485 of
4,491 places right, and every box, region and segment):
- a finished step's objectives mark spots, and whoever was at a spot has found the places whose trigger box holds it.
  Only the objectives the step was left by count (rules.met), and none that gathers items, since those can be had
  elsewhere.
- a step that gathers items right at a treasure box gathers them from it, so the box is open once the step is finished.
  A step before it can lead there too, and leaves it closed. None of these seven boxes has a segment of the map.
- whoever opened a box was there too.
- a segment a mission clears is cleared exactly when that mission is finished (world.py).
FrontierNav sites are left out: they are found with their probe, which world.py writes.
"""
import math
import struct

import places
from didyoumean import fail
from enemies import HEADER, POINT
from gameconst import BOX_OPENED, STEP_INDEX
from missions import DAMAGED, OBJ_COLS, TEXT_COL
from world import BOXES, CLEARED, HEX_TABLES, MISSION_CLEARS, finished

# FLD_TargetList zone -> its map: the one of its hexes, and two zones without any (an interior and Volitaris)
MAPS = {**{zone: int(table.removeprefix('SEG_Terminal')) for zone, table in HEX_TABLES.items()}, 17: 4000, 21: 6000}
SITE_PLACE = 5          # the kind of place that is a FrontierNav site
GATHER = 3              # the objective type that gathers items
AT_BOX = 3.0            # a marked spot this close to a treasure box, in meters, is the box
LABEL = 16


def placed(data):
    """[(label, position, rotation, size)] of a placement file with labels."""
    count, size = struct.unpack_from('<HI', data, HEADER + 6)
    if (data[:4], data[HEADER:HEADER + 4]) != (b'SPT ', b'GIMK') or size != HEADER + POINT * count:
        raise ValueError('not a placement file')
    n, = struct.unpack_from('<H', data, HEADER + size + 6)
    first, out = 2 * HEADER + size, []
    for i in range(count):
        at = 2 * HEADER + POINT * i
        v, (label,) = struct.unpack_from('<9f', data, at + 8), struct.unpack_from('<I', data, at + 52)
        if not all(map(math.isfinite, v)):
            raise ValueError('record %d is not a place' % i)
        if label < n:
            text, = struct.unpack_from('%ds' % LABEL, data, first + LABEL * label)
            out.append((text.split(b'\0')[0].decode('latin-1').upper(), v[:3], v[3:6], v[6:]))
    return out


class Area:
    """A place's trigger box: around its position, turned about the vertical axis, `size` from end to end."""

    def __init__(self, at, rotation, size):
        self.at, self.half = at, [x / 2 for x in size]
        self.cos, self.sin = math.cos(rotation[1]), math.sin(rotation[1])

    def holds(self, spot):
        x, y, z = (a - b for a, b in zip(spot, self.at))
        inside = x * self.cos - z * self.sin, y, x * self.sin + z * self.cos
        return all(abs(d) <= h for d, h in zip(inside, self.half))


class Visited:
    """ms: missions.Missions, for the steps, their objectives and the spots those mark."""

    def __init__(self, ms):
        self.ms, t = ms, ms.g.t
        flag = {r[TEXT_COL].upper(): r['flg'] for r in places.places(t) if r[places.KIND] != SITE_PLACE and r[TEXT_COL]}
        box = {r[TEXT_COL].upper(): i for i, r in t.by_id(BOXES, [TEXT_COL]).items() if r[TEXT_COL]}
        self.areas, self.boxes = {}, {}         # map -> [(place flag, Area)]; treasure box -> (map, position)
        for m in MAPS.values():
            self.areas[m] = [(flag[name], Area(*where)) for name, *where in self._file(m, 'location') if name in flag]
            self.boxes.update({box[name]: (m, at) for name, at, _, _ in self._file(m, 'tboxpop') if name in box})

    def _file(self, m, kind):
        path = 'gimmick/%d/arrangement_%sdata.gimk' % (m, kind)
        if not self.ms.archive.has(path):
            return []
        try:
            return placed(self.ms.archive.read(path))
        except DAMAGED as e:
            fail('%s in the game files is damaged: %s' % (path, e))

    def at(self, m, spot):
        """The flags of the places a spot of a map lies in."""
        return {f for f, area in self.areas[m] if area.holds(spot)}

    def step(self, row, value):
        """(place flags, treasure boxes) at the spots that a step left with this value (2 or 3) marks."""
        task, slots = self.ms.rules.objectives(row)
        found, opened = set(), set()
        for k in self.ms.rules.met(row, value) if slots else ():
            kind, _, marker, _, _ = OBJ_COLS[k]
            target = self.ms.target.get(task.get(marker) or 0)
            spot = target and tuple(target['pos%s1' % axis] for axis in 'XYZ')
            if not spot or not any(spot) or target['zone1'] not in MAPS:
                continue
            m = MAPS[target['zone1']]
            if task[kind] != GATHER:
                found |= self.at(m, spot)
                continue
            opened |= {b for b, (n, at) in self.boxes.items() if n == m and math.dist(at, spot) < AT_BOX}
        return found, opened


def apply(st, ms):
    """Write what follows from the state's finished missions and steps, and from the treasure boxes it has opened."""
    v, g = Visited(ms), st.g
    found, opened, segments = set(), set(), 0
    for row, r in g.q.items():
        value = st.flags.get((2, r[STEP_INDEX]), 0) if r['prt_quest_id'] and r[STEP_INDEX] else 0
        if value >= 2:
            places_there, boxes_there = v.step(row, value)
            found |= places_there
            opened |= boxes_there
    opened = {b for b in opened if not st.flags.get((1, BOX_OPENED + b))}
    st.flags.update({(1, BOX_OPENED + b): 1 for b in opened})
    for b, (m, at) in v.boxes.items():
        if st.flags.get((1, BOX_OPENED + b)):
            found |= v.at(m, at)
    new = [f for f in found if not st.flags.get((1, f))]
    st.flags.update({(1, f): 1 for f in new})
    for s in g.t.rows('SEG_NormalList', ['flg_evt_stat', 'evt_clear_type', 'evt_clear_value1']):
        if s['evt_clear_type'] == MISSION_CLEARS and s['flg_evt_stat'] and finished(st, s['evt_clear_value1']):
            segments += st.flags.get((2, s['flg_evt_stat'])) != CLEARED
            st.flags[(2, s['flg_evt_stat'])] = CLEARED
    places.mark_regions(st, places.places(g.t))
    if opened:
        st.bypassed.append(('finished missions', 'treasure boxes opened, contents not granted: %d' % len(opened)))
    st.notes.append('the finished missions led to (tools/savegen/visited.py): %d more places, %d treasure boxes, '
                    '%d map segments' % (len(new), len(opened), segments))
