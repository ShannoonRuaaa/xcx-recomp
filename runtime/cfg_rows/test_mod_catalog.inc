// The test hooks of the mod catalog (docs/testing.md, docs/mod-catalog-code.md). Setting one turns the test hooks on.
// Rows: runtime/cfg_rows/README.md.
CFG_KEY("CATALOG_DUMP")         // 1: the log lists every mod the game knows once the list is built (runtime/mod_catalog_dump.c)
CFG_KEY("CATALOG_COLLECTIONS")  // <mods folder>: the collections are read from there (ui/catalog_collections_tab.cpp)
CFG_KEY("CATALOG_PROFILES")     // <folder>: the profiles are kept there, not beside the player's own (ui/catalog_profiles_tab.cpp)
CFG_KEY("CATALOG_NOTES")        // <file>: stands for mod-collections.json, what each collection turned on (runtime/mod_catalog_collection_off.c)
CFG_KEY("CATALOG_DOWNLOADS")    // <folder>: stands for the player's Downloads folder (runtime/ui/catalog_queue.cpp)
CFG_KEY("SAFE_START")           // 1: the safe start runs in a test boot too (runtime/mod_safestart.h); off otherwise
CFG_KEY("MOD_AUTO_UPDATE")      // <seconds>: mods update by themselves in a test boot too, that long after the world is up (runtime/mod_auto_update.c)
