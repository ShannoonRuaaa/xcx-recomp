// A co-op room for tests/romfs_mods_check.c, in a file of its own: runtime/romfs_mods.c, which that check includes, has weak stand-ins for
// these two, and the ones linked beside it must win, as the game's do (runtime/online_route.c, runtime/mod_catalog_running.c).
#include <string.h>
#include "../runtime/mod_room.h"
int looks;                 // the script host was told to look at the lists
void rt_mods_look_again(void) { looks++; }
int in_room, room_opens;   // a room is on; one opens once that many looks at it have gone by
int room_gap;              // that look at a room finds none, once: it ended, and the next one is on
int for_coop;              // alone doesn't say it isn't for co-op now
int mod_room_on(void) {
    if (in_room) return !room_gap || --room_gap;
    if (room_opens && !--room_opens) in_room = 1;   // seen from the next look on
    return 0;
}
int mod_room_never(const char *folder) { return !for_coop && !strcmp(folder, "alone"); }
