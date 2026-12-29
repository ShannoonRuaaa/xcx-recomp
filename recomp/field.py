"""Verified XCX DE 2.0.0 sites that features of the field share (runtime/game_field.c, runtime/game_watch.c,
runtime/chest_roll.c), and the Feats' menu row.

Seven entry hooks and two inside functions:
- main+0x17dad0, the game's enemy-defeated report (it tells the squad tasks about every defeat; w1 = the enemy's
  CHR_EnList row): Feats counts it, and mods hear it as enemy.defeated.
- main+0x1d45f0, the game counting a defeat toward the enemy's family (x0 = the enemy's battle part, *(actor+0x200); the family's play
  statistic id is its u16 at +0x3d66, as the game passes it on to the statistics): the game watch (runtime/game_watch.c) notes the
  family by that object for the enemy's report.
- main+0x1a4248 (after), where the game handles an enemy's death and is about to report the defeat to main+0x17dad0: x0
  is that enemy, its battle part (the object above) at +0x200. The game watch takes from it whose count the report is.
- main+0x12f960 and main+0x130340, the game's two map jumps (x0 = the request): every door, story or mission warp and
  fast travel ends in one of them (main+0x130258 picks between them, the fast travel and some scripts call them
  directly). The game watch tells a move to another zone when one lands the party there.
- main+0x84d04, the rank roll of a chest a defeated enemy leaves (w1 = its DRP_BoxTable row, w2 = a bonus in percentage
  points on each rank's chance): mods' answers to "chest-bonus" are added to w2.
- main+0x8ec808, the update of the window that shows the game's own top-left notices (x0; its state is the u16 at +0x6a,
  how many wait at +0x58): our cards in that corner wait while one is up.
- main+0x84c4c (after), in the maker of a defeated enemy's chest record (main+0x84bc0): the rank roll came back with a
  rank (w21: 1 gold, 2 silver, 3 bronze; none leaves the function before this) and the record is made next. x23 is the
  enemy's group of records, its u16 at +8 the enemy's CHR_EnList row. Mods hear it as chest.dropped. The cheats that
  raise a chest's rank rewrite 0x84c3c, 0x84c44 and 0x84c48, so this is the first word where the rank is the final one.
- main+0x838fc0, the handler of the main menu's plain parent rows (x0 = the menu, w1 = what is asked, docs/menu-rows.md):
  it answers for the Feats row, whose x0 carries a mark (runtime/feats_tutorial.c rt_feats_row).
Another build gets no hook.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

HOOKS = {0x17dad0: 'rt_field_defeat(c);', 0x8ec808: 'rt_field_notice(c);', 0x838fc0: 'if (rt_feats_row(c)) return;',
         0x1d45f0: 'rt_watch_family(c);', 0x12f960: 'rt_watch_jump(c);', 0x130340: 'rt_watch_jump(c);',
         0x84d04: 'rt_chest_roll(c);'}
AFTER = {0x84c4c: 'rt_field_chest(LD16(c->x[23] + 8), (uint32_t)c->x[21] & 0xff);',
         0x1a4248: 'rt_watch_dying(LD64(c->x[0] + 0x200));'}
# 0x84c3c to 0x84c44: the test for no rank and the move to w21 that the site relies on
WORDS = {0x17dad0: 0x79403808, 0x8ec808: 0xa9bd7bfd, 0x838fc0: 0x71000c3f,
         0x1d45f0: 0x5287acc8, 0x12f960: 0xd10203ff, 0x130340: 0xd10503ff, 0x84d04: 0xa9bb7bfd,
         0x84c3c: 0x72001c1f, 0x84c40: 0x54000540, 0x84c44: 0x2a0003f5, 0x84c4c: 0x910c9000,
         0x1a4244: 0x97fa8f91, 0x1a4248: 0x39434008, 0x1a4264: 0x97fd2d0b}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('field hooks: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'field hooks: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def after(mod, address):
    return AFTER.get(address - mod.base, '')


def validate_patches(table):
    """At a patched site the generator emits the patch and no after hook, so chest.dropped, or a
    defeat's family, would be gone without a word. The
    entry hooks run ahead of the function's first instruction whether it is patched or not."""
    for off in table.sites.get('main', {}):
        if off in AFTER:
            raise ValueError(f'field hooks: patch at the hooked site main+{off:#x}')
