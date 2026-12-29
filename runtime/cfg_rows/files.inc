// Game files and mods: RomFS, ExeFS, the Mods tab.
// Rows: runtime/cfg_rows/README.md.
CFG_ROW("BDAT_MERGE_AUTO", "files", "0", "0|1", LIVE)   // read by no one any more: the open Mod Catalog always merges ahead (romfs_mods_next)
CFG_CREDIT("BDAT_MERGE_AUTO", NULL, "TechnoOerba", NULL)
// The mods folder (romfs_mods.c mods_root): unset or empty is mods beside xcx.exe. The environment wins over
// xcx.ini (cfg_get). Read once, at the first mods lookup.
CFG_ROW("MOD_DIR", "files", "", NULL, RESTART)
CFG_CREDIT("MOD_DIR", NULL, "ShannoonRuaaa", "TotK Recomp")
CFG_KEY("EXEFS")
CFG_KEY("ROMFS")
CFG_KEY("ROMFS_INDEX")
CFG_KEY("ROMFS_MMAP")
CFG_KEY("ROMFS_MODS")
CFG_KEY("ROMFS_PATCHES")
CFG_KEY("ROMFS_PROOF_DIR")
CFG_KEY("ROMFS_VERIFY")
