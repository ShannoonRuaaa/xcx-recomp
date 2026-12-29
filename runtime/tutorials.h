// Tutorials of our own features and of mods, shown in the game's own tip window (runtime/tutorials.c; the game side is
// recomp/tutorials.py; a guide for feature authors in docs/tutorials.md). A feature registers a tutorial (a title and up
// to TUTORIAL_PAGES pages, each a picture and a text); it opens like the game's first-time tips, is listed in
// System > Gameplay Tips once it has been shown, and can be opened there again. What was shown is kept in the mod state
// (runtime/mod_state.c) under the feature's owner id, never in the game's save.
#pragma once
#include "cpu.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { TUTORIAL_PAGES = 8, TUTORIALS_MAX = 64 };
// The tabs of Gameplay Tips a tutorial may go on
enum { TUTORIAL_COMBAT, TUTORIAL_FIELD, TUTORIAL_MENU, TUTORIAL_SYSTEM };

typedef struct {
    const char *picture;   // a picture added with tutorials_picture; NULL (or one that couldn't be written) shows the
                           // game's own "no image" frame
    const char *text;      // lines ended by \n (the window doesn't wrap), three at most; the game's text tags work
} TutorialPage;

typedef struct {
    const char *owner;     // the mod state owner its marks are kept under; tutorials_add registers it (mod_state_owner)
    const char *id;        // unique among all features (prefix it with the feature's name), kept in the mod state:
                           // never change it
    const char *title;
    int category;          // TUTORIAL_COMBAT ... TUTORIAL_SYSTEM
    int npages;
    TutorialPage page[TUTORIAL_PAGES];
    const char *(*tr)(const char *english);   // the text in the game's language, which must stay valid; NULL keeps it
    const char *folder;    // of a player's mod: its folder in mods/. It opens, and is in Gameplay Tips, only while the mod
                           // is on. NULL: a feature's own
} Tutorial;

// At boot, or later on the game thread (the tables are made again). t stays the caller's and must live on. One with an
// empty, taken or over 86-byte id, another tab, no title or a page without text is left out (logged).
void tutorials_add(const Tutorial *t);
// A 704 x 400 baseline JPEG under a name of its own ([a-z0-9_], 1 to 40 bytes); the bytes must live on. At boot, before
// tutorials_init (boot.c), or later on the game thread, which then waits while the file is written.
void tutorials_picture(const char *name, const unsigned char *jpeg, size_t n);
// The tutorial a mod's folder declares (mod.json "tutorial", docs/mod-folders.md), its pictures and its texts. At boot,
// before tutorials_init, for each of our mods whose folder is there, on or off. The tutorial
// itself is added when `add` is 1, or by a later call when the feature comes on. 0 when the folder declares none that can
// be used (logged). Its owner in the mod state is the mod's id, so saves that have seen it don't show it again. Called by the
// feature's own init and frame on the game thread, nobody else (runtime/tutorials_mod.c).
int tutorials_from_mod(const char *mod, int add);
// The same for a mod with no code in the game (a player's, or one of ours without "features"), on the game thread while it is on (mod_tutorials.c): owner is its id in the mod state,
// and its tutorial's id is "mod.<owner>", whatever its mod.json says. Its files are read once in a run; one that couldn't be
// used is tried again when its mod.json has changed. *at_start: it asks to open the first time the mod is on in a save.
enum { TUTORIAL_MANIFEST_MAX = 1024 * 1024 };   // a mod.json up to this is read, as everywhere
int tutorials_from_folder(const char *folder, const char *owner, int *at_start);

// The pages of the same declaration by themselves, for the mod catalog's own viewer (ui/catalog_tutorial.cpp): on or off, at
// the title or in play, with nothing registered. Reads the mod's folder: once when the viewer opens, never on a draw path.
// Menu thread only. How many pages (those without a text are left out), 0 when the folder has none that can be read.
typedef struct {
    int npages;
    char picture[TUTORIAL_PAGES][80];   // in the mod's folder, "tutorial/<name>.jpg"; "" none. Neither it nor its size was looked at
    const void *texts;                  // tutorials_mod.c's
    int text[TUTORIAL_PAGES];
} TutorialView;
int tutorial_view(const char *mod, TutorialView *v);
// A page's text, or the title (page -1), in the menu's language now; NULL when there is none. As cheap as folder_text. Its
// buttons are the bytes 1 to 4 (folder_text.h) or the game's own tags ("[ST:icon p1=a ]").
const char *tutorial_view_text(const TutorialView *v, int page);

// On the game thread, inside a hook (they call the game). On another build than 2.0.0, and while a save is loading or
// before one is (the marks are the save's), they do nothing and answer 0.
int tutorial_there(const char *id);            // added, and its mod is on
int tutorial_seen(const char *id);             // shown before in this save (or this run, when the state can't be kept)
int tutorial_first(Cpu *c, const char *id);    // the first time only: opens its window over what is on screen and marks
                                               // it shown; 0 = shown before, it can't, or the player wants no tip
                                               // windows (then it is only listed in Gameplay Tips)
int tutorial_showing(Cpu *c);                  // 1 while a tip window is up
int tutorial_list_open(Cpu *c, const char *id);   // Gameplay Tips on the tutorial's tab, the cursor on it
int tutorial_list_showing(Cpu *c);                // 1 while Gameplay Tips is up

// fs_host.c: the host path of a picture of ours for a RomFS path; 0 when it isn't one.
int tutorials_file(const char *path, char *out, size_t cap);
void tutorials_init(void);   // boot.c: writes the pictures

#ifdef __cplusplus
}
#endif
