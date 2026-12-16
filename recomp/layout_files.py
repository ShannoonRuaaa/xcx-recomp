"""Verified XCX DE 2.0.0 sites for layout nodes that outlive their layout file (runtime/layout_files.c).

The game keeps loaded files in a cache (main+0x924af0 lets go of one reference; after the last one the file's memory is
freed seven cache updates later). A layout node (vtable main+0x1c94318) takes no reference of its own, yet every draw
reads its layout file: the records its resource points into (main+0xa310a0), and on the first draw the record count
that sizes its per-frame buffers (main+0xa31e20). The reference belongs to the load request, which normally outlives
its nodes. A request let go early drops it in its destructor and its nodes are destroyed with it, except when a press
lands at the wrong moment during character creation: two nodes stay alive, hidden, and first draw a minute later in the
scene after the name box, reading freed memory (crash in main+0xa2ab38, main+0xa2c710 or main+0xa31e20).

Entry hooks: the node's setup and destructor count the live nodes of each layout file; the release keeps the last
reference of a file that live nodes still use, and the cache's per-frame update lets it go once the last of them is
destroyed. Another build gets no hooks and keeps the game's behavior.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

SETUP = 0xa2f7ec     # a layout node's setup: x0 = the node, its layout file at +0xe0
DESTROY = 0xa2fac0   # that node's destructor
RELEASE = 0x924af0   # the file cache lets go of one reference: x0 = the cache, w1 = the entry
UPDATE = 0x927e10    # the cache's per-frame update (its owner in x0)
HOOKS = {SETUP: 'rt_layout_files_setup(c);', DESTROY: 'rt_layout_files_destroy(c);',
         RELEASE: 'if (rt_layout_files_release(c)) return;', UPDATE: 'rt_layout_files_update(c);'}
WORDS = {SETUP: 0xd10183ff, DESTROY: 0xa9bd7bfd, RELEASE: 0xa9bb7bfd, UPDATE: 0xa9be7bfd}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Layout files: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Layout files: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def validate_patches(table):
    """An instruction patch on a hooked function's first instruction would replace what the hook sits in front of."""
    for off in table.sites.get('main', {}):
        if off in HOOKS:
            raise ValueError(f'Layout files: patch at the hooked entry main+{off:#x}')
