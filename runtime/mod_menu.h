// Copied menu registrations and requests. No guest/controller pointer enters the registry.
#pragma once
#include <stdint.h>
typedef struct {char owner[65],entry[65],page[65],label[33];uint64_t epoch;} ModMenuEntry;
void mod_menu_reset(void);
void mod_menu_support(int available);
int rt_mod_menu_capable(void);   // mod_menu_adapter.c: this build has the menu's hooks and runs the game they are for
const char *mod_menu_register(const ModMenuEntry *entry);
int mod_menu_snapshot(ModMenuEntry *entry);
int mod_menu_request(void);
int mod_menu_take(ModMenuEntry *entry);
uint64_t mod_menu_epoch(void);
void mod_menu_invalidate(void);
// A row of the runtime's own in the main menu's Online list, after the mod's row (co-op's Return to Squad Leader,
// coop_game.c). The adapter (mod_menu_adapter.c) asks its callbacks on the menu's thread: shown (0 leaves the row out of
// the list), enabled (0 greys it, as the game greys a row it refuses) and choose (the row was pressed while enabled).
typedef struct {const char *label;int (*shown)(void);int (*enabled)(void);void (*choose)(void);} ModMenuRow;
void mod_menu_runtime_row(const ModMenuRow *row);   // the row, or NULL for none; kept, so a static row
const ModMenuRow *mod_menu_runtime_row_get(void);
