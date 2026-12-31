"""Hook sites for the question before a save that needs a missing mod loads (runtime/saves_need.c), XCX DE 2.0.0.

The title's row of choices (the state function at main+0x906ff8, once per frame) moves its cursor by the directions in W20
(main+0x907034), gets the buttons pressed in W0 and tests the confirm button (main+0x9070ac). The cursor must not move under
the question: the states after this one read it again, and New Game and Continue differ in nothing else there. Then it has the choice in W20 (main+0x9070c0) and drops one above the last, which is
how a held Continue is taken back. The Load screen's update (main+0x6660a0) tests cancel, confirm and Minus on W20 after
it moved the cursor (main+0x666294), with the screen object in X19. Every word below is checked against the pinned main.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'
TITLE_MOVE = 0x907034    # mov w8, #0x8000: the first half of the mask of the directions
TITLE_PAD = 0x9070ac     # tbz w0, #2
TITLE_CHOICE = 0x9070c0  # cmp w20, #3
LOAD_PAD = 0x666294      # tbnz w20, #9; the next one tests #2
SITES = {TITLE_MOVE: 'c->x[20] = rt_saves_ask_title_move((uint32_t)c->x[20]);',
         TITLE_PAD: 'c->x[0] = rt_saves_ask_title_pad((uint32_t)c->x[0]);',
         TITLE_CHOICE: 'c->x[20] = rt_saves_ask_title_choice(c->x[19], (uint32_t)c->x[20]);',
         LOAD_PAD: 'c->x[20] = rt_saves_ask_load(c->x[19], (uint32_t)c->x[20]);'}
WORDS = {TITLE_MOVE: 0x52900008, TITLE_MOVE + 4: 0x72a10008, TITLE_PAD: 0x3617fd20, TITLE_CHOICE: 0x71000e9f, LOAD_PAD: 0x37480234, LOAD_PAD + 4: 0x371004d4}


def verified(mod):
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Saves ask: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Saves ask: instruction mismatch at main+{offset:#x}')
    return True


def site(mod, address):
    """C emitted before the instruction at address, in plain assignments (recomp/regs.py recognizes no other)."""
    return SITES.get(address - mod.base, '')
