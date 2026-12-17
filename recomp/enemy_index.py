"""Enemy Index entries that fill in by defeats, as in the original release, a feature a mod switches on, for the verified
XCX DE 2.0.0 main (docs/enemy-index-stages.md; runtime/enemy_index.c answers the hooks).

The info pane of the Enemy Index is drawn by one function (main+0x617ccc) each time an entry is picked: page 1 (level,
EXP, region, time, weather, materials), page 2 (stats, resistances, wins and losses), page 3 (the texts). In it
x19 = the BTL_EnBook id, x20 = the pane, x22 = the entry's CHR_EnList row, for all three pages. After each of the first
two pages is filled, at the instruction that loads the page's layout handle to let go of it, the generated C lets
runtime/enemy_index.c put the game's own "???" over the fields the defeats haven't earned. Page 3 needs nothing: the
game still asks for one defeat before it shows an entry's extra description.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'
PAGES = {0x618a84: (1, 0xd0),    # add x0, sp, #0xd0: page 1's layout handle, filled
         0x618f74: (2, 0x78)}    # add x0, sp, #0x78: page 2's
WORDS = {0x617ccc: 0xfc180fea,   # str d10, [sp, #-0x80]!: the pane function's first instruction
         0x617cf4: 0x79402033,   # ldrh w19, [x1, #0x10]: the entry's id
         0x618a84: 0x910343e0,
         0x618a88: 0x97fd196d,   # bl main+0x55f03c: lets go of the handle
         0x618f74: 0x9101e3e0,
         0x618f78: 0x97fd1831}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Enemy Index: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Enemy Index: instruction mismatch at main+{offset:#x}')
    return True


def after(mod, address):
    """C to run after the instruction at address, or None."""
    page = PAGES.get(address - mod.base)
    if not page:
        return None
    # the registers as arguments: here they can be held in C locals, which c->x doesn't have yet
    return (f'enemy_index_page(c, c->sp, {page[0]}, c->sp + {page[1]:#x}ull, c->x[20], (uint32_t)c->x[19], '
            '(uint32_t)c->x[22]);')


def validate_patches(table):
    """An instruction patch on a hooked instruction would move the hook to code it wasn't written for."""
    for off in table.sites.get('main', {}):
        if off in WORDS:
            raise ValueError(f'Enemy Index: patch at the hooked instruction main+{off:#x}')
