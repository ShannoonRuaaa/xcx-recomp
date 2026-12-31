"""Verified XCX DE 2.0.0 sites for fixed-30 Hz cloth physics with render-rate bone interpolation (runtime/cloth_step.c).

main+0x26df40(manager, root_mtx, dt) is the sole entry to the 2D/multi-link cloth solver loop (main+0x26dba0 ->
main+0x268f9c -> main+0x2669a0 -> main+0x267860), called only from main+0x26e850 in main+0x26e280. At high frame rates,
running this coupled solver and Euler-clamped position-only bone writeback at small dt breaks 30 Hz assumptions (causes
compression writeback jumps, Euler-coupling spin runaway, and stepped-anchor impulses).

This entry hook runs the solver loop in exact 1/30 s steps on a per-manager accumulator while letting main+0x26dba0 sync
non-cloth parent bones at full render rate every frame, and interpolates each simulated cloth bone's local 4x4 matrix
between the previous and current 30 Hz poses. A cloth that is off or bypassed by distance runs on every drawn frame.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

ENTRY = 0x26df40
REPLACED = range(ENTRY, 0x26e1bc, 4)  # entire body of f_700026df40, skipped when rt_cloth_step returns 1

WORDS = {
    ENTRY: 0xfc1c0fe8,     # str d8, [sp, #-0x40]!: main+0x26df40 entry
    0x26e160: 0x97fffe90,  # bl main+0x26dba0: sync non-cloth bones & reset cloth bones to bind
    0x26e164: 0xb9407288,  # ldr w8, [x20, #0x70]: manager->cloth_count
    0x26e170: 0xf9403688,  # ldr x8, [x20, #0x68]: manager->clothes array
    0x26e184: 0x97ffeb86,  # bl main+0x268f9c: particle solver (tail-calls main+0x2669a0)
    0x26e194: 0x97ffe5b3,  # bl main+0x267860: bone local-matrix & particle writeback
    0x26e850: 0x97fffdbc,  # bl main+0x26df40: sole caller in main+0x26e280
    0x26c520: 0xf9002000,  # str x0, [x0, #0x40]: cloth bone bind-pose pointer reset
    0x26c530: 0xa940282b,  # ldp x11, x10, [x1]: dynamic local matrix setter (+0x50)
    0x269e14: 0xa949a009,  # ldp x9, x8, [x0, #0x98]: skeleton bones_begin / bones_end (stride 0x330)
    0x26dcd4: 0x394be2a8,  # ldrb w8, [x21, #0x2f8]: cloth bone flag load in main+0x26dba0
    0x26dcd8: 0x360ffac8,  # tbz w8, #1, #0x700026dc30: cloth-bone classification branch in main+0x26dba0
    0x266b28: 0xb9408669,  # ldr w9, [x19, #0x84]: cloth transient bypass/init flag in main+0x2669a0
    0x266b14: 0xb9408269,  # ldr w9, [x19, #0x80]: cloth enable word in main+0x2669a0
    0x267bc4: 0x29502668,  # ldp w8, w9, [x19, #0x80]: enable and bypass words in the writeback main+0x267860
    0x266ca8: 0xb9408e68,  # ldr w8, [x19, #0x8c]: cloth hard-reset flag
}

HOOK = 'if (rt_cloth_step(c, f_700026dba0, f_7000268f9c, f_7000267860)) return;'


def verified(mod):
    """True for the pinned 2.0.0 main, False for another module or build; the pinned build with other words is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Cloth step: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Cloth step: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    """C to run at the entry of the function at address, or ''."""
    return HOOK if address - mod.base == ENTRY else ''


def validate_patches(table):
    """A patch on a hooked or relied-on instruction, or anywhere inside the replaced f_700026df40 body, would be ignored or break the hook."""
    for off in table.sites.get('main', {}):
        if off in WORDS or off in REPLACED:
            raise ValueError(f'Cloth step: patch at the hooked site main+{off:#x}')
