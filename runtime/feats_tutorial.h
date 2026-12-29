// The Feats' tutorial, shown once per save in the game's own tip window, and the game menu's Intel > Feats row
// (feats_tutorial.c).
#pragma once
#include "cpu.h"
#ifdef __cplusplus
extern "C" {
#endif

void feats_tutorial_init(void);    // boot.c, before tutorials_init
void feats_tutorial_frame(void);   // every game frame, on the game thread (dev_warp.c rt_dev_warp_frame)
enum { FEATS_ROW_TAG = 2 };        // the mark of the Feats row (mod_menu_adapter.c): its handler's this is the menu + 2

#ifdef __cplusplus
}
#endif
