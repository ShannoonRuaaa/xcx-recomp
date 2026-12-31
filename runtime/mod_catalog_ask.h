// --mod-catalog (docs/command-line.md): the mod catalog opens on Collections once, at the title screen. This file decides
// when; the menu does the opening (ui/catalog_ask.h).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CATALOG_ASK_MS 1000   // the title screen shows this long first

// main.c, while it reads the command line: --mod-catalog was given. Only the first start of the game takes it: a restart
// from the menu passes the whole command line on, so the option leaves a mark in the environment, which the restarted
// game has as well (Windows: a copy of this process, Linux: execve), and is ignored where the mark is.
void catalog_ask(void);
bool catalog_ask_waits(void);   // it may still open in this start; false: no need to ask below
// Once per menu frame: true once, when the menu should open the catalog now. title: the title screen shows; busy: no time
// for it (F1 is open, another box waits or is up, text entry, a co-op session). Menu thread only.
bool catalog_ask_tick(uint64_t now_ms, bool title, bool busy);

#ifdef __cplusplus
}
#endif
