// "Install from a file": the button in the catalog's footer line, the list of archives in Downloads and the mods folder, and the
// question before one is installed. A file the mod library knows installs as that mod; any other says that nobody checked it.
// The files: mod_file_list.h; the install: mod_catalog_queue.h. Menu thread only.
#pragma once
#include "imgui.h"

// The button, at the right end of the footer's line, with the pad's or keyboard's own button for it; *w: the room it takes there.
// keys: that button counts now (no box is up, nobody types). focused: the cursor is on it.
void catalog_file_button(float scale, bool pad, bool keys, float *w, bool *focused);
// The boxes, each frame.
void catalog_file_boxes(float scale, bool pad);
// The menu was closed.
void catalog_file_menu_closed(void);
