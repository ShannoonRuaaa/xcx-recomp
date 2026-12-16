"""Verified XCX DE 2.0.0 sites for grass empty blocks (runtime/grass_empty.c, on above Grass distance 1).

The fine grass loader main+0x996150 walks the 10 m slots within a layer's range. For a slot it has not loaded it tests
whether any density polygon of the layer reaches the slot (the polygon loop main+0x99684c..0x9968ec, against the slot
bounds the loader keeps at +0x88..+0x94), and when none does it allocates an empty marker cell (main+0x997130), 96 bytes
of the grass cell heap, so the slot is not tested again. A layer with no grass nearby fills its whole range with
markers: at Grass distance 3 they are about two thirds of the cells (by count; a cell with grass is larger).

These hooks test a 40 m block (4 x 4 slots) instead: the first slot of a block that runtime/grass_empty.c has not seen
yet runs the game's polygon test with the block's bounds. With no polygon there the block is remembered as empty and the
slot skips the marker, as do the block's other slots: they go on to the next slot as after a marker, and the next walk
finds them again (no cell marks them) and skips them again from the cache. With a polygon the slot's own bounds go back
and the game's test runs again on them. The block's bounds go both where the polygon loop's box filter reads them (s15,
s10, s9, s8) and where its two callees do (+0x88..), so a block found empty holds no slot a polygon reaches. The polygon
loop leaves only through HIT or MISS, so a probe always ends in the slot it started in.

The two jumps (to the next slot, and back to the loop's start) are edges the generator's register and flag planners must
know about: gen.py adds them with edges(). A skip goes where the marker path goes after its reloads, past that path's
check of the walk's budget of new cells (w12 against 26 at main+0x9971ec): the marker path never changes w12 (only a
loaded cell counts, at main+0x9970f4), and every way into a slot's test checks it first, so that check can't fire there.

The polygon list changes in place. Removing polygons needs nothing: a block no polygon reached stays one, and a block
remembered as reached only sends its slots down the game's path. Adding them does: main+0x9fe530 requests a load,
main+0x9fdf00 then stops the slot walk (loader +0x6c bit 0x40) until nothing loads any more, and before the next walk
calls main+0x993a60 to reset every layer's last pass. The hook there makes runtime/grass_empty.c forget its blocks too,
so a block found empty before the new polygons is tested again. Setting up a loader (main+0x9935d0, for the live grass
system and for the one at main+0x992e44, whose list never passes main+0x993a60) forgets them as well.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

ENTRY = 0x996150       # the fine grass loader
BOUNDS = 0x996854      # stp s9, s8, [x19, #0x90]: the slot's bounds are in place, the polygon loop follows (band 0)
LOOP = 0x996894        # the polygon loop's body: x24 = the list, x23 = the index, w22 = the count, w25 = 1
HIT = 0x9968f0         # mov x8, #0x100000000: a polygon reaches the bounds (also the entry of the bands past 0)
MISS = 0x997130        # ldr s0, [sp, #0x58]: no polygon reaches them, the empty marker follows
NEXT = 0x996640        # the next slot of the row (registers from the stack, as after the marker at main+0x997198)
RESCAN = 0x993a60      # ldr x8, [x0]: entry of the function that resets every layer's last pass
INIT = 0x9935d0        # str x2, [x0]: entry of the loader's set-up
WORDS = {BOUNDS: 0x2d122269, LOOP: 0xf8777b1a, HIT: 0xd2c00028, MISS: 0xbd405be0, NEXT: 0xb94027e8, RESCAN: 0xf9400008,
         INIT: 0xf9000002,
         0x996844: 0xb900aa68,   # str w8, [x19, #0xa8]: the band, 0 on the polygon path
         0x99684c: 0xb9406a76,   # ldr w22, [x19, #0x68]: the polygon count
         0x997198: 0xb94067e7}   # ldr w7, [sp, #0x64]: the marker path's reload of the row's registers

# The registers the loop at NEXT reads, as main+0x997198..0x9971b0 reload them (x29 = sp + 0xf0).
NEXT_RELOAD = ('c->x[7] = LD32(c->sp + 0x64); c->x[22] = LD64(c->sp + 0x68); c->x[12] = LD32(c->sp + 0x90); '
               'c->x[13] = LD32(c->sp + 0x50); c->x[14] = LD32(c->sp + 0x70); c->x[25] = LD32(c->sp + 0x5c);')
LOOP_START = 'c->x[22] = LD32(c->x[19] + 0x68); c->x[24] = LD64(c->x[19] + 0x60); c->x[23] = 0; c->x[25] = 1;'
# The loop's box filter reads the bounds from s15, s10, s9, s8 (x min, z min, x max, z max), the values the loader
# stores at +0x88..+0x94 just before. runtime/grass_empty.c keeps those words right (the block's while a probe runs, the
# slot's own after it), so the registers are loaded from there.
REGS = ('VSET(15, LD32(c->x[19] + 0x88)); VSET(10, LD32(c->x[19] + 0x8c)); VSET(9, LD32(c->x[19] + 0x90)); '
        'VSET(8, LD32(c->x[19] + 0x94));')
HOOKS = {   # offset: C; NEXT_LABEL and LOOP_LABEL become the generator's labels of the jump targets (named by address)
    BOUNDS: ('{ int r_ = grass_empty_block(c->x[19]); if (r_ == 2) { ' + NEXT_RELOAD + ' goto NEXT_LABEL; } '
             'if (r_ == 1) { ' + REGS + ' } }'),
    HIT: 'if (grass_empty_hit(c->x[19])) { ' + REGS + ' ' + LOOP_START + ' goto LOOP_LABEL; }',
    MISS: 'if (grass_empty_miss(c->x[19])) { ' + REGS + ' ' + NEXT_RELOAD + ' goto NEXT_LABEL; }',
    RESCAN: 'grass_empty_reset();',
    INIT: 'grass_empty_reset();',
}
JUMPS = ((BOUNDS, NEXT), (HIT, LOOP), (MISS, NEXT))   # (hook site, jump target): edges for the planners
# Code the hooks stand in for, so a patch there would make them wrong: the marker path's reloads that NEXT_RELOAD copies
# and the loop's start that LOOP_START copies.
COPIED = (range(0x997198, 0x9971b4, 4), range(0x99684c, 0x996870, 4))


def verified(mod):
    """True for the pinned 2.0.0 main, False for another module or build; the pinned build with other words is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Grass empty blocks: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Grass empty blocks: instruction mismatch at main+{offset:#x}')
    return True


def edges(mod, entry, end):
    """The hooks' jumps in the function at entry, as (site, target) addresses; an error when the loader is not whole."""
    if entry != mod.base + ENTRY:
        return ()
    jumps = tuple((mod.base + a, mod.base + b) for a, b in JUMPS)
    if not all(entry <= a < end and entry <= b < end for a, b in jumps):
        raise ValueError('Grass empty blocks: the fine loader is not one function')
    return jumps


def after(mod, address):
    """C to run after the instruction at address, or None."""
    hook = HOOKS.get(address - mod.base)
    return hook and (hook.replace('NEXT_LABEL', f'L_{mod.base + NEXT:x}')
                         .replace('LOOP_LABEL', f'L_{mod.base + LOOP:x}'))


def validate_patches(table):
    """A patch on a hooked instruction or a jump target would take the hook's place or change what it relies on."""
    for off in table.sites.get('main', {}):
        if off in WORDS or any(off in r for r in COPIED):
            raise ValueError(f'Grass empty blocks: patch at the hooked site main+{off:#x}')
