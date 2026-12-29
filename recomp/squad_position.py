"""Verified XCX DE 2.0.0 sites for Party AI Positioning (runtime/squad_position.c, the mod positioning).

Three entry hooks, each a check or two while the mod is off:
- main+0x3d7550, the squad AI scripts' IsEnd native: the first call of a fighter's battle step every frame, x1 = its AI object.
- main+0x4dfc0, the engine's "queue this action" function behind the ReserveAct native: x0 = the AI object, w1 = the act (213 = use
  an art), w2..w4 = its arguments. A held request returns before the game's function runs.
- main+0x413f0, the AI mover's update (x0 = the mover, AI object +0x40): a member on its way gets our goal in place of the script's.
An instruction patch on a first instruction is fine: the hook stays in front of it. Another build gets no hooks.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

HOOKS = {0x3d7550: 'rt_squad_position_step(c);',
         0x4dfc0: 'if (rt_squad_position_queue(c)) return;',
         0x413f0: 'rt_squad_position_move(c->x[0]);'}
WORDS = {0x3d7550: 0xd10103ff, 0x4dfc0: 0xd10243ff, 0x413f0: 0xd10103ff}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Party AI Positioning: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Party AI Positioning: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')
