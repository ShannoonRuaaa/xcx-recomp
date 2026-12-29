// Test hooks: the creator's Mustache and Beard styles (runtime/avatar_beard.c, docs/character-creator-beards.md) and the
// hair fit in the field (runtime/avatar_hair.c, docs/character-creator.md). Any of these keys set turns the test hooks
// on. Rows: runtime/cfg_rows/README.md.
CFG_KEY("BEARD_TRACE")   // 1: log the picks, the records loaded, what the avatar draws and the hooks' calls every 600 ticks
CFG_KEY("HAIR_TRACE")    // 1: log which field models and skins are the player's, the other avatars' borrowed hairs and the fit's calls every 600 ticks
