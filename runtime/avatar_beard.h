// Mustache and Beard styles in the character creator (docs/character-creator-beards.md; the sites are in
// recomp/avatar_beard.py). Built in every build; only builds of the 2.0.0 main call it, and it does
// nothing until the head mod of tools/beard_mod.py is on: its styles are served and an enabled mod.json names
// AVATAR_BEARD_FEATURE.
#pragma once
#include <stdint.h>
#include "cpu.h"

// The feature a mod.json names to turn the Mustache and Beard styles on, and the capability a build with the hooks has
// for it (runtime/boot.c; docs/mod-state.md). tools/beard_mod.py writes both into its mod.json.
#define AVATAR_BEARD_FEATURE "creator-facial-hair"

// The longest style lists tools/beard_mod.py builds (its DONORS_UPPER and DONORS_LOWER): a manifest's counts are limited
// to these (docs/facial-hair-mod.md, "The manifest").
#define AVATAR_BEARD_MAX_MUSTACHES 4
#define AVATAR_BEARD_MAX_BEARDS 8

// The bones of a head model that one style hangs on, from the head mod's manifest: copies of head bones numbered first to
// last, which nothing but the head's mustaches (or its beards) uses, so moving them moves the style and leaves the face.
// bones: how many the model has with them. x, y, z: the point a size and a tilt go about, in the model's space (mm).
typedef struct { uint16_t bones, first, last; int16_t x, y, z; } AvatarBeardBones;
// The bones of Mustache (beard 0) or Beard (beard 1) style on the male face (0 to 6): 0 when the installed mod does not name
// them (no mod, no such style, or a mod built by an older tools/beard_mod.py).
int avatar_beard_bones(uint32_t face, int beard, uint32_t style, AvatarBeardBones *out);

// Entry of the setter of one named head component's float (main+0x962e24: x0 the component finder, w1 the component's
// index, s0 the value): which facial-hair components of the head draw.
void avatar_beard_component(Cpu *c);
// Entry of the model controller's facial-hair loop (main+0x32c8a4, controller in x0): the controller whose components
// the setter sets next.
void avatar_beard_ctl(Cpu *c);
// Entry of the reader of a base face's HigeType (main+0x5461e8, x0 the face's row): asked by the creator's category list,
// a male face answers 2 (Mustache and Beard) while the head mod is on. 1 when it answered (x0 holds the answer and
// the reader returns at once).
int avatar_beard_hige(Cpu *c);
// The creator UI's per-frame update (main+0x768d50, called from runtime/creator_ui.c): the grid cursor's preview, the
// picked items kept in the UI's words, the reset at the base selection.
void avatar_beard_tick(uint64_t ui);

// Entry of the cell lookup of an icon id (main+0x546aec, x0 = {u32 id, u16 kind}): while the grids show our pictures
// (avatar_beard_icons.h), a Mustache or Beard id answers the cell of its picture on the face being edited. 1 when it
// answered (x0 holds the cell and the lookup returns at once).
int avatar_beard_icon_cell(Cpu *c);
// 1 while a head mod with styles is on, with its style counts (n[0] Mustache, n[1] Beard) and manifest styles
// hash (0 without the line). Any thread.
int avatar_beard_installed(uint32_t n[2], uint64_t *styles);

// The Mustache (kind 7) and Beard (kind 8) grids' item loop (main+0x76dd90, UI object ui): the number of items the grid
// has (real: the game's own count), and the id of item index of either grid when the game's id vector (begin and end at
// vec and vec + 8) has none for it.
uint32_t avatar_beard_count(uint64_t ui, int kind, uint32_t real);
uint32_t avatar_beard_item(uint64_t ui, int kind, uint32_t index, uint32_t cur, uint64_t vec);
// The player picked item index of the Mustache (upper = 1) or the Beard grid (main+0x778b90).
void avatar_beard_pick(uint64_t ui, int upper, uint32_t index);
// The record loader (main+0x769ee0) just set the creator's words from the avatar record rec: the picked items are put back.
void avatar_beard_loaded(uint64_t ui, uint64_t rec);
// Each present (runtime/boot.c rt_frame_presented): the picks file is written once the creator is gone, if it changed.
// One atomic load while nothing changed.
void avatar_beard_present(void);
// The game exits: the picks file is written if it changed.
void avatar_beard_flush(void);
// Test hooks, the plan line "facialhair" (runtime/test_avatar.c): from now on the player's model in the field wears
// Mustache and Beard style mustache and beard (0 none) instead of its line of the picks file, and each of the player's
// models seen so far draws them again (*redrawn: how many). 0 when the head mod is not on or has fewer styles.
int avatar_beard_test_styles(unsigned mustache, unsigned beard, int *redrawn);
// The styles picked for the player's avatar as the field shows them (style[0] the Mustache, style[1] the Beard, 0 none; never
// the creator's preview), and the styles hash they are numbers of: what a co-op game tells the others (coop_facial.c). 0
// when no head mod with a styles line is on, with style 0, 0.
int avatar_beard_picked(uint32_t style[2], uint64_t *styles);
// The model controller ctl runs its facial-hair loop again, which asks for its styles anew. 0 when it is no male avatar's
// (any more). Any thread. The game clears the request with others when it builds a model, so one can be lost.
int avatar_beard_redraw(uint64_t ctl);
// The male base face (0 to 6) of the player's avatar and the styles it has now (style[0] the Mustache, style[1] the Beard,
// 0 none): the ones on show while the creator is up, else the ones the field gives it. 0 when there is no male avatar or
// no head mod.
int avatar_beard_worn(uint32_t *face, uint32_t style[2]);
