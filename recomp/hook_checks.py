"""The hook modules with a validate_patches, whose sites an instruction patch may not change, for the tools that make
patches.

gen.py calls each module's validate_patches itself and stops on a refused patch. Setup then builds the game without any
code cheat, so tools/cheats.py asks here first and leaves out only the cheat that would be refused.
"""
from types import SimpleNamespace

import avatar_beard
import avatar_hair
import cloth_step
import coop_hooks
import dev_warp
import file_cancel
import grass_empty
import load_menu
import mod_menu
import mod_state
import enemy_index
import field
import layout_files
import native_ui
import regions
import render_lists
import romfs_mods
import session_test
import stack_size
import tutorials

MODULES = (avatar_beard, avatar_hair, cloth_step, coop_hooks, enemy_index, field, file_cancel, grass_empty, layout_files,
           load_menu, dev_warp, mod_menu, mod_state, native_ui, regions, render_lists, romfs_mods, session_test, stack_size,
           tutorials)
BUILD = mod_state.BUILD   # the one build the hooks are for


def refusal(offsets):
    """Why gen.py would refuse patches at these offsets of the 2.0.0 main, or None.

    mod_menu is asked always, although gen.py asks it only with --mod-menu-hook: Setup passes that flag for every
    2.0.0 build (installer/steps.py, tools/dev_build.py).
    """
    table = SimpleNamespace(sites={'main': dict.fromkeys(offsets)})
    for hooks in MODULES:
        try:
            hooks.validate_patches(table)
        except ValueError as e:
            return str(e)
    return None
