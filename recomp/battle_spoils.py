"""Verified XCX DE 2.0.0 sites for Battle spoils (runtime/battle_spoils.c, XCX_BATTLE_SPOILS): at Streamlined the Battle
Spoils window is never shown; at Original each hook reads one flag and goes on. Another build gets no hooks."""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

HOOKS = {
    0x79c830: 'if (rt_battle_spoils_step(c)) return;',     # the window's steps
    0x60a8d4: 'if (rt_battle_spoils_open(c)) return;',     # its layout's opening animation
    0x60a8d8: 'if (rt_battle_spoils_open(c)) return;',     # its closing animation
    0x60a8dc: 'if (rt_battle_spoils_busy(c)) return;',     # is it still moving
    0x40d4fc: 'if (rt_battle_spoils_hud(c)) return;',      # the HUD hidden at its step 1
    0x40f4a4: 'if (rt_battle_spoils_hud(c)) return;',
}
WORDS = {0x79c830: 0xa9bb7bfd, 0x60a8d4: 0x17fdd966, 0x60a8d8: 0x17fdd98f, 0x60a8dc: 0x3940a008,
         0x40d4fc: 0xf000ca28, 0x40f4a4: 0xa9bd7bfd}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Battle spoils: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Battle spoils: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')
