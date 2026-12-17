// Enemy Index entries that fill in by defeats, a feature a mod switches on (docs/enemy-index-stages.md).
#pragma once
#include "cpu.h"

#define ENEMY_INDEX_FEATURE "enemy-index-stages"

// From the info pane's function (recomp/enemy_index.py), right after it filled a page: sp = its stack pointer, page 1
// or 2, layout = the page's layout handle, entry = the BTL_EnBook id, enemy = its CHR_EnList row. Keeps every register.
void enemy_index_page(Cpu *c, uint64_t sp, int page, uint64_t layout, uint64_t pane, uint32_t entry, uint32_t enemy);
