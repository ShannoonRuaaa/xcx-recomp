// What a WebAssembly mod keeps and what its parts hand each other: the calls store_get, store_set, share and shared of tools/data/mod_calls.json.
//
// The store: whole numbers by key, kept with the save in the mod's own section of the mod state (mod_state.h) as "store/<key>". A mod that is
// off or gone keeps its section as it is. The script may ask, draw may not.
//
// The blocks: a part of the mod gives bytes a name and every part can read them; each part has a memory of its own. Never saved. They are gone
// when a save loads and when no part of the mod runs any more.
//
// Any thread: a mod's script runs on the mod thread, what it draws on the overlay's. Neither lock is held longer than one call.
#pragma once
#include "wasm_mod.h"

enum { MOD_STORE_KEYS = 2048, MOD_STORE_BLOCKS = 8, MOD_STORE_BLOCK = WASM_KEEP_BYTES, MOD_STORE_KEY = 48 /* bytes of a key or a block's name: a-z 0-9 . _ - / */ };

typedef struct ModStore ModStore;
// One for each part of a mod that runs, before its library is started; every part of a mod gets the same. NULL when there is no room.
ModStore *mod_store_open(const char *id);
void mod_store_close(ModStore *s);
// For a library's keep_host, with the store as mod.
void mod_store_answer(void *store, const WasmKeepAsk *ask, uint32_t *out);
// For the drawing, which is asked again when its mod shared something else: moves with each such share, of any mod and of this one. What draw
// itself shares does not count, or it would never rest.
uint32_t mod_store_shares(void);
uint32_t mod_store_shares_of(const ModStore *s);
