// Written by tools/gen_builtin_mods.py from tools/data/builtin-mods/: run it again after a change there.
// Included by runtime/builtin_mods.c.

static const unsigned char builtin_file_0[] = {
#embed "../tools/data/builtin-mods/classic.enemy-index/library.ini"
    , 0
};
static const unsigned char builtin_file_1[] = {
#embed "../tools/data/builtin-mods/classic.enemy-index/mod.json"
    , 0
};
static const BuiltinFile builtin_files[] = {
    {"classic.enemy-index", "library.ini", builtin_file_0, sizeof builtin_file_0 - 1},
    {"classic.enemy-index", "mod.json", builtin_file_1, sizeof builtin_file_1 - 1},
    {0, 0, 0, 0}   // the end, and a valid array when no mod is built in
};
#define BUILTIN_COUNT 2
