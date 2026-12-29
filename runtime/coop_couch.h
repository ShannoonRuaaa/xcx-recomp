// "Add a player on this PC" (#396, piece 6): the game starts a second copy of itself for the second player, with a
// folder of its own for its settings, log and save, and the copy joins this game's room by its port.
#ifndef COOP_COUCH_H
#define COOP_COUCH_H
#include <stdlib.h>

// The three kinds of game, from the environment alone (the first game sets it, or --set): a line in xcx.ini makes none.
// The second player's copy: 1 when this process is one (COUCH_DIR names its folder).
static inline int coop_couch_guest(void) {
    const char *dir = getenv("XCX_COUCH_DIR");
    return dir && *dir;
}
// 1 when this is a first game that restarted into the top half (COUCH_SPLIT: the size of its picture).
static inline int coop_couch_split(void) {
    const char *size = getenv("XCX_COUCH_SPLIT");
    return size && *size && !coop_couch_guest();
}
static inline int coop_couch_half(void) { return coop_couch_guest() || coop_couch_split(); }   // either
// Second copy, before anything of its folder is used, the log included (main.c): the folder is this game's until it
// ends. Another game that plays that save has it: this one exits.
void coop_couch_lock(void);
// Second copy, after the window settings are read (main.c): follows the first game, and closes when that one ends.
void coop_couch_init(void);
// Adds the second player: restarts this game into the top half of the screen, since the shape of the game's picture is
// fixed at its start. The restarted game makes a room, and the room starts the second copy. The second player's folder is
// made before that: 0 when it could not be, and this game goes on. 1 when it restarts. What was not saved is lost, so
// the caller asks first.
int coop_couch_add(void);
// The save could not be copied; a game could not be started; the setting couch_player names this player's own folder.
enum { COUCH_DONE, COUCH_NO_COPY, COUCH_NO_START, COUCH_OWN_FOLDER };
int coop_couch_failed(void);   // how the last try to add a player went (the menu says so)
// Split, and the second player's game has ended: starts it again, with no restart of this one. 1 when it started.
int coop_couch_reopen(void);
// Why a player can't be added now: COUCH_OK when one can.
enum { COUCH_OK, COUCH_NO_SPLIT, COUCH_GAME, COUCH_IN_ROOM, COUCH_THERE, COUCH_KEPT_OUT };   // no split window on this system; another
                                // game version; in a room; added already; a mod that is on is not for co-op (mod_catalog_running.h)
int coop_couch_blocked(void);
// Who plays with which controller, as pad_choice.h writes them. The first game alone decides (ui/menu.cpp asks): it
// keeps them in the second player's folder, where the restarted game and the second copy read them, the copy also while
// it runs. 1 when they were kept.
int coop_couch_pads(const char *top, const char *bottom);
// 1 when this game's window may take the keyboard at its start. The second player's does so only when they chose the
// keyboard: the system sends keys to the window in front, whoever's half that is.
int coop_couch_takes_focus(void);
// 1 when the other half belongs in front of this one: its player has the keyboard and mouse, this one a controller.
// Reads the kept controllers again, so the two games never decide on different ones.
int coop_couch_gives_focus(void);
// Second copy: the process of the first game, 0 in any other game.
unsigned coop_couch_first(void);
// main.c, right after the command line, before any setting is read or thread runs: the settings of such a game.
void coop_couch_env(void);
#define COUCH_ENV_NAMES "XCX_COUCH_SPLIT", "XCX_COUCH_AT", "XCX_OUTPUT_RES", "XCX_COOP_START", "XCX_COOP_ADDON", "XCX_COOP_NETWORK", \
                        "XCX_ONLINE_MODE"
// At the game's end, before the update's helper starts: it starts the game again, as an ordinary one.
void coop_couch_plain(void);
// First copy: this game made a room on this computer, on `port`. Starts the second copy when split and it does not run.
void coop_couch_room(unsigned port);

#endif
