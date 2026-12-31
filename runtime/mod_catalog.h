// The list of mods the game knows: one CatRow per mod, installed, ours or in the library, with what its card says
// (mod.json, docs/mod-catalog-cards.md), its state and its health, plus filter, sort and search over the rows and over
// every mod's settings. mod_catalog_card.h reads a mod.json into a row, mod_catalog_deps.h works out what mods need of each
// other, mod_catalog_source.h says where the rows come from.
//
// Threading: every cat_* call here belongs to one thread, the reader's. The rows are built elsewhere (mod_catalog_source.c)
// and a finished set is copied in by cat_refresh, so the reader never sees a half-built one. Rows are plain copies: no Lua,
// engine or ImGui objects. Strings are UTF-8, already in the menu language, and never NULL ("" when absent).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Rows in one set: the game-file mods that can be on (ROMFS_MODS_MAX) and as many again that are off or not
// installed; the library lists 512 (MODLIB_ROWS). The first past them is named in the log. Each set of rows (three are kept)
// reserves about 10 MB, and 13 MB for their settings, once the list is turned on (cat_source_install); only what is filled is used.
#define CAT_MODS_MAX 512
#define CAT_ID 65              // a mod's id: 64 bytes + NUL
#define CAT_NAME 97
#define CAT_AUTHOR 65
#define CAT_VERSION 32
#define CAT_WHY 400            // why a mod can't run, whole: the longest say what to do about it
#define CAT_LINE 161           // a tagline, a point, a caption
#define CAT_POINTS 6           // "What it does" bullets
#define CAT_TAGS 8
#define CAT_TAG 33
#define CAT_SHOTS 8            // gallery pictures (card "gallery", also read as "shots")
#define CAT_PATH 129           // a picture: a path inside the mod's folder ("card/cover.png"), "" = drawn pattern
#define CAT_LINK 257
#define CAT_LABEL 193          // a setting's label or shown value: a translated label is 192 bytes (mod_page.h)
#define CAT_DESC 801           // a setting's description: 800 bytes translated
#define CAT_ALIASES 264        // a field's 8 aliases of 32 bytes, space separated
#define CAT_NEEDS 16           // depends / conflicts listed on a row; as many as a mod.ini's requires= may name

// Who made it: one of our own mods, or anybody else.
enum { CAT_MAKER_COMMUNITY = 0, CAT_MAKER_OURS = 1 };

// Where its state lives (mod.json "scope"): all saves (the default) or this save only.
enum { CAT_SCOPE_ALL = 0, CAT_SCOPE_SAVE = 1 };

// Co-op (mod.json "coop"): both players must match, or it never blocks a session. UNKNOWN (no "coop" key: the default
// for a mod.json) is to be treated exactly as BOTH; only what the player is told differs. NEVER: not for co-op at all; while
// such a mod runs, this game makes and joins no room (mod_catalog_running.h).
enum { CAT_COOP_BOTH = 0, CAT_COOP_LOCAL = 1, CAT_COOP_UNKNOWN = 2, CAT_COOP_NEVER = 3 };

// When a change takes effect (mod.json "applies"): at once, at the next area change, at the next load of a save, or
// at the next start of the game.
enum { CAT_APPLIES_LIVE = 0, CAT_APPLIES_AREA = 1, CAT_APPLIES_LOAD = 2, CAT_APPLIES_RESTART = 3 };

// Fine, a note (health_why says what), or blocked (it can't run as it stands).
enum { CAT_HEALTH_OK = 0, CAT_HEALTH_NOTE = 1, CAT_HEALTH_BLOCKED = 2 };
enum { CAT_UNSURE_NO, CAT_UNSURE_CHECKING, CAT_UNSURE_NEXT_START };   // against the other mods: being checked, or at the next start

// Where a mod came from: built in, a library entry from Nexus Mods or GameBanana, any other library entry, or put in the
// mods folder by hand (Imported: also any source the library does not name).
enum { CAT_SRC_IMPORTED = 0, CAT_SRC_BUILTIN = 1, CAT_SRC_NEXUS = 2, CAT_SRC_GAMEBANANA = 3, CAT_SRC_LIBRARY = 4, CAT_SRC_COUNT };

// The fixed categories (mod.json card "category", lower case ids; mod_catalog_category.c).
typedef enum {
    CAT_CATEGORY_OTHER = 0,    // missing or unknown id
    CAT_CATEGORY_BATTLE, CAT_CATEGORY_EXPLORATION,
    CAT_CATEGORY_STORY,        // missions and story (id "story")
    CAT_CATEGORY_CHARACTERS,   // models, outfits
    CAT_CATEGORY_GEAR,         // gear and Skells
    CAT_CATEGORY_VISUALS, CAT_CATEGORY_AUDIO, CAT_CATEGORY_INTERFACE, CAT_CATEGORY_QOL,
    CAT_CATEGORY_CHEATS,
    CAT_CATEGORY_ONLINE, CAT_CATEGORY_CLASSIC,
    CAT_CATEGORY_COUNT
} CatCategory;
// "battle", ... "quality-of-life", "other"; and back (CAT_CATEGORY_OTHER for an unknown id). "progress" is also read as
// story and "content" as exploration.
const char *cat_category_id(CatCategory c);
CatCategory cat_category_of(const char *id);

// The drawn pattern of a card with no cover picture.
enum {
    CAT_MOTIF_GRID = 0, CAT_MOTIF_MEDAL, CAT_MOTIF_CHAIN, CAT_MOTIF_RINGS, CAT_MOTIF_NET, CAT_MOTIF_BARS,
    CAT_MOTIF_GRASS, CAT_MOTIF_PEAKS, CAT_MOTIF_EYE, CAT_MOTIF_RAIN, CAT_MOTIF_COUNT
};

#define CAT_SAVES_TEXT 400   // the sentence of mod.json "saves_need" (mod_ids.h MOD_SAVES_TEXT)

// Row flags.
enum {
    CAT_F_BUILTIN = 1u << 0,      // ships with the game build (builtin_mods.c); can't be removed
    CAT_F_LIBRARY = 1u << 1,      // shared code other mods build on (card "library": true)
    CAT_F_NEW = 1u << 2,          // it came after the player's first visit to the catalog, and they have not looked at it (cat_row_seen)
    CAT_F_SETTINGS = 1u << 3,     // has a settings page (mod.json "settings", or its script's)
    CAT_F_LUA = 1u << 4,          // runs a script
    CAT_F_DATA = 1u << 5,         // a mod of game files (romfs)
    CAT_F_PENDING = 1u << 7,      // its on/off or a setting changed and waits for "applies"
    CAT_F_TUTORIAL = 1u << 8,     // has a tutorial, which "Show me how" opens (ui/catalog_tutorial.h); our own mods only
    CAT_F_REMOVABLE = 1u << 9,    // installed from the library or a folder; not built in
    CAT_F_AVAILABLE = 1u << 10,   // in the library but not installed
    CAT_F_PARTS = 1u << 11,       // a library entry in parts (library.ini group) folded into one row; its settings are the
                                  // parts, one toggle each
    CAT_F_UPDATE = 1u << 12,      // the library has a newer version than the one installed
    CAT_F_MANUAL = 1u << 13,      // Available, but downloaded from its homepage (the library can't fetch it)
    CAT_F_CORE = 1u << 16,        // ours: in the catalog's collection "TechnoOerba's Core Experience"
    CAT_F_NO_FILES = 1u << 17,    // CAT_F_DATA by the list it is switched in, but it changes no game files
    CAT_F_UPDATE_PAGE = 1u << 18, // installed, with a newer version on its homepage only (the library can't fetch it)
    CAT_F_OWN_PAGE = 1u << 19,    // installed, and the library only lists it: its files are on its homepage
    CAT_F_LISTS_PARTS = 1u << 20, // Available, and an entry in parts: its settings in a setup are the parts (CAT_F_PARTS once one is here)
    CAT_F_LISTED = 1u << 22,      // installed, and the library lists it (or its entry): once removed, its card stays as Available
    CAT_F_UPDATED = 1u << 23,     // installed, at a newer version than the player saw last (cat_row_seen); never with CAT_F_NEW
};

// One mod.json "depends" or "conflicts" entry (mod.ini requires= reads as depends with any version). Not mod.json
// "requires": that one lists capabilities (mod_state.c).
enum { CAT_DEP_MET = 0, CAT_DEP_OFF = 1, CAT_DEP_MISSING = 2, CAT_DEP_WRONG_VERSION = 3, CAT_DEP_CONFLICT_ON = 4 };
typedef struct {
    char id[CAT_ID];
    char range[CAT_VERSION];      // as written: ">=1.2", "1.x", "" = any
    int range_bad;                // it has a "version" that couldn't be kept (range is ""): counts as an unreadable range
    char name[CAT_NAME];          // the other mod's name when it is installed or in the library, else its id
    int state;                    // CAT_DEP_*, from cat_deps_apply
    // Only for a part of a library entry in parts, which has no row of its own (cat_dep_find_part): the id of the entry's
    // row, the part's key there, what is known of the part itself. entry "" = id is a row's.
    char entry[CAT_ID], part[CAT_ID], part_version[CAT_VERSION];
    int part_state;               // CAT_PART_*
} CatDep;
enum { CAT_PART_GONE = 0, CAT_PART_OFF = 1, CAT_PART_ON = 2 };   // not here; on: also when another part that is on holds it

typedef struct {
    char id[CAT_ID], name[CAT_NAME], author[CAT_AUTHOR], version[CAT_VERSION];
    char tagline[CAT_LINE];
    char points[CAT_POINTS][CAT_LINE];
    int point_count;
    CatCategory category;         // the primary one: the first the card lists
    unsigned cats;                // a bit per CatCategory the card lists (the primary included); 0 only for a row never given one
    char tags[CAT_TAGS][CAT_TAG];
    int tag_count;
    char cover[CAT_PATH], icon[CAT_PATH];   // inside the mod's folder; "" = the drawn pattern (hue, motif)
    char shots[CAT_SHOTS][CAT_PATH];
    int shot_count;
    char link_docs[CAT_LINK], link_source[CAT_LINK], link_support[CAT_LINK];
    int hue;                      // 0-359: the drawn pattern's color, from the id when the card gives none
    int motif;                    // the drawn pattern's shape, from the id
    int maker;                    // CAT_MAKER_*
    unsigned flags;               // CAT_F_*
    int scope, coop, applies;     // CAT_SCOPE_*, CAT_COOP_*, CAT_APPLIES_*
    int on;                       // turned on, as the player set it (CAT_F_PENDING when not in effect yet)
    int parts;                    // parts the mod groups (library.ini group), 0 = none
    int health;                   // CAT_HEALTH_*
    char health_why[CAT_WHY];     // the reason for a note or a block, "" when fine
    int making;                   // on, and left out only until the game has made its library (1) or its files (2, fyi has how far); fyi says so
    int builds;                   // the game makes files for it (mod.json "build")
    int again;                    // on, and its library or files could not be made; health_why says why, cat_again tries once more
    char fyi[CAT_LINE];           // what is so and no fault: it is being made, ready from the next start, or makes the same
                                  // changes as another mod (mod_catalog_attention.h); "" when none
    char cheat_parts[CAT_LINE];   // an entry in parts: the names of those in Cheats, ", " between (while none is installed, of all the list offers)
    int unsure;                   // CAT_UNSURE_*: health is fine as far as it can be told (mod_catalog_attention.h)
    CatDep needs[CAT_NEEDS];      // depends
    int need_count;
    CatDep conflicts[CAT_NEEDS];
    int conflict_count;
    char unmet[64];               // an Available row: what it needs that this game lacks (ModLibRow.unmet); "" = installs
    uint32_t added;               // install order, larger = newer
    int load_rank;                // its place in the load order (1 = highest), 0 when not ranked (no game files, or off)
    int setting_count;            // its settings in cat_setting
    // Kept by cat_deps_apply (mod_catalog_deps.h): the health the row came with, before its dependencies. A new row
    // leaves dep_applied 0.
    int dep_applied, own_health;
    char own_why[CAT_WHY];
    // The name before the card's translated one, "" when there is none: search finds the mod by either.
    char name_en[CAT_NAME];
    // The English tagline when the menu shows another language, "" when there is no other: search finds the mod by either.
    char tagline_en[CAT_LINE];
    int source;                   // CAT_SRC_*
    // The page a library mod comes from (Nexus Mods, GameBanana...), "" when none, and the size of its download in bytes (0
    // unknown).
    char homepage[CAT_LINK];
    uint64_t size;
    char update_version[CAT_VERSION];   // the library's version while CAT_F_UPDATE is set, "" otherwise
    // Each gallery picture's caption in the menu language (English when it has no translation, "" when none), and a
    // video link (card "video", https).
    char shot_caption[CAT_SHOTS][CAT_LINE];
    char link_video[CAT_LINK];
    unsigned waits;               // what of this row waits for the next start, CAT_WAITS_*; 0 = nothing
    // The version that takes this one's place at the next start (while waits has CAT_WAITS_QUEUED, else ""), and the version
    // before (kept: it is here; its version may be ""). cat_back_label and cat_back_press are the button for both.
    char wait_version[CAT_VERSION], kept_version[CAT_VERSION];
    int kept;
    int saves_safe;               // mod.json "saves_need" with "which": "none": saves keep working without the mod (the page's Save safe)
    // The same key's other words (docs/mod-state.md, "Saves that need a mod"): MOD_SAVES_* (mod_ids.h; 0 none), and the author's
    // sentence about it in the menu language, "" when the mod gives none (mod_catalog_saves.h writes one then).
    int saves_which;
    char saves_text[CAT_SAVES_TEXT];
    // What the mod costs in frame time, as we measured it: on a PC, and on a Steam Deck. "" = not measured; our own mods only.
    char perf[CAT_LINE], perf_deck[CAT_LINE];
} CatRow;

// CatRow.waits: a change that only the next start of the game brings, whatever the row's own "applies" says.
enum {
    CAT_WAITS_SWITCH = 1u << 0,    // turned on or off
    CAT_WAITS_SETTING = 1u << 1,   // a setting that is read at start
    CAT_WAITS_UPDATE = 1u << 2,    // another version comes, or its files were replaced while it runs: the one from before runs until then
    CAT_WAITS_QUEUED = 1u << 3,    // ... it comes at the start (ModLibRow.waits), so it can still be called off
    CAT_WAITS_BACK = 1u << 4,      // ... and is the version before
};
// The version a row has at the next start: what a mod turned on now will find.
static inline const char *cat_version_next(const CatRow *r) { return r->wait_version[0] ? r->wait_version : r->version; }

// 1 when the row lists category k (a CatCategory) among its categories; a row with no bits counts under its primary one.
int cat_row_in(const CatRow *r, int k);
// Row r's categories, primary first, then the others in enum order. Returns the count.
int cat_row_categories(const CatRow *r, CatCategory out[CAT_CATEGORY_COUNT]);

// One setting of one mod, for settings search. Values are shown as text here; what changes them is
// mod_settings, not this copy.
typedef struct {
    int row;                      // its mod's row
    char key[CAT_ID];             // the field's id in mod.json "settings", or a part's key
    char label[CAT_LABEL];
    char desc[CAT_DESC];          // "" when none
    char aliases[CAT_ALIASES];    // extra search words, space separated (settings field "aliases"), "" when none
    char value[CAT_LABEL];        // the current value as the menu words it
    // The same as the mod's ini stores it (mod-settings/<folder>.ini), and its default written the
    // same way. "" = not known.
    char stored[CAT_NAME];
    char def[CAT_NAME];
    // The English label, description and aliases when the menu shows another language ("" when it is English or the page has
    // no translation), so settings search finds a row in either.
    char label_en[CAT_LABEL];
    char desc_en[CAT_DESC];
    char aliases_en[CAT_ALIASES];
    // On a folded row's part (CAT_F_PARTS), the key of another part that is on and already holds this one (an "All" part's
    // includes). "" otherwise.
    char held_by[CAT_ID];
    int whole;                    // on a folded row's part: it holds all the others, so the row's switch turns on this one alone
    char version[CAT_VERSION];    // on a folded row's part: its own version (the row has the first part's)
    int waits;                    // ... 1 while another version takes its place at the next start
    char wait_version[CAT_VERSION];   // ... that one; may be ""
} CatSetting;
// The version a part has at the next start (cat_version_next for a row).
static inline const char *cat_part_version_next(const CatSetting *s) { return s->wait_version[0] ? s->wait_version : s->version; }

// ---- the rows
// Picks up a newer set of rows if the source has one; cheap when nothing changed. While this is called, the source keeps the
// rows current; a few seconds after the last call it stops looking.
void cat_refresh(void);
// Changes whenever the rows or settings change, so a reader can keep its sorted list until then.
uint64_t cat_generation(void);
int cat_count(void);
const CatRow *cat_row(int i);              // NULL out of range
int cat_find(const char *id);              // the row of a mod id, or -1
int cat_find_installed(const char *id);    // the same, and -1 for a mod that is only in the library (CAT_F_AVAILABLE)
// The player has looked at the row's mod at the version it has: it stops being CAT_F_NEW or CAT_F_UPDATED, now and at later
// starts. Cheap when that is known already.
void cat_row_seen(int row);
int cat_setting_count(void);
const CatSetting *cat_setting(int i);      // all mods' settings, grouped by row in row order

// The absolute path of one of a row's pictures (rel: its cover, icon or a shot, as the row gives it), for the UI to load: 1 when
// out holds a path inside the mod's own folder that passed the path rules (mod_catalog_paths.c) and the file is there, or the
// library's picture (mod_catalog_remote.h); 0 when there is none (no folder, a bad path, a missing file, too long for cap).
int cat_picture_path(int row, const char *rel, char *out, size_t cap);

// Turns a mod on or off as the player asked (after any confirm, cat_plan_toggle). Returns 0 when done or queued (the row then
// says CAT_F_PENDING if it waits), -1 when refused (health blocked, the lists could not be written).
// Turning an Available row on (CAT_F_AVAILABLE) starts its install from the library: the row stays Available until the
// install lands, then comes back installed and off.
int cat_set_on(int row, int on);
// Asks once more for what could not be made (CatRow.again): 0, or -1 when there is nothing to ask for or the source refused.
int cat_again(int row);
// The same for one part of a folded row (CAT_F_PARTS): part is its setting (cat_setting). The other parts stay as they are.
int cat_set_on_part(int part, int on);

// The initials the page's byline shows for an author: the first letters of the first two words ("Vela Ferrante" VF),
// or the first and the next capital inside one word ("TechnoOerba" TO). UTF-8; "" for no name.
void cat_author_initials(const char *name, char *out, size_t cap);

// The row of the folded card (CAT_F_PARTS) a mods-folder id is a part of, or -1 when it is not a part (or there is no
// source). The parts' ids are "<group>.<part>" as the installers name them, but use this, not the prefix.
int cat_folded_row(const char *mod_id);
// The name the list shows for a mods-folder id, in the menu's language: its row's, or "<row>: <part>" for a part of a
// folded row. 0 and an empty out when there is no such mod.
int cat_mod_name(const char *mod_id, char *out, size_t cap);
// The mods-folder id of a folded row's part (part = its setting's key) into out; 0 when the row has no such part.
int cat_part_id(int row, const char *part, char *out, size_t cap);
// The name of a CAT_SRC_* in the menu language ("Included", "Nexus Mods", "GameBanana", "Mod library", "Imported").
const char *cat_source_name(int source);
// Where a mod came from, from library.ini's "source" (or the library's homepage for it) and whether it ships with the
// build: CAT_SRC_*. Nexus Mods and GameBanana by their sites; "library" or any other https address is the library's own;
// anything else (a folder, a zip, a merge) is Imported.
int cat_source_of(const char *source, int builtin);

// ---- the library's jobs (mod_catalog_job.c). Read every frame: the rows are rebuilt less often than a download moves.
enum {
    CAT_JOB_NONE = 0,     // nothing to say about this row
    CAT_JOB_INSTALLING,   // the running job installs it
    CAT_JOB_UPDATING,     // the running job updates it
    CAT_JOB_REMOVING,     // the running job removes it
    CAT_JOB_FAILED,       // the last job was this row's and failed: why says it
    CAT_JOB_LEFT,         // the player was asked and kept what was there (MODLIB_WHY_KEPT_YOURS, SAME_ID): why says it, not an error
};
typedef struct {
    int state;            // CAT_JOB_*
    float progress;       // 0 to 1 while the size is known, -1 when it isn't (waiting for the first bytes, removing)
    char why[400];        // CAT_JOB_FAILED and CAT_JOB_LEFT: the reason, in the menu language; "" otherwise
} CatJob;
// The job of a row (a folded row's too: its group's). Returns out->state.
int cat_row_job(int row, CatJob *out);
// 1 while the library works on any mod or reads its list: an install asked for now is dropped, so offer none. name: the
// name of the mod it works on ("" while it only reads the list); may be NULL.
int cat_library_busy(char *name, size_t cap);
// Whether the library's list could be read.
enum {
    CAT_LIBRARY_READING = 0, CAT_LIBRARY_OK,
    CAT_LIBRARY_OFFLINE,   // not reached, or not read for another reason: Retry may help
    CAT_LIBRARY_TOO_NEW,   // the list has a later format than this build reads: only a newer XCX Recomp helps, so no Retry
};
int cat_library_state(void);
void cat_library_retry(void);   // reads the list again; nothing while busy

// ---- filter, sort, search (mod_catalog_query.c)
// Filters. They stack: a row passes when it passes every one that is set. On, Off, Needs attention and Update never pass an
// Available row: it is not installed.
enum {
    CAT_CHIP_ON = 1u << 0, CAT_CHIP_OURS = 1u << 1, CAT_CHIP_COMMUNITY = 1u << 2, CAT_CHIP_BUILTIN = 1u << 3,
    CAT_CHIP_SETTINGS = 1u << 6,
    CAT_CHIP_ATTENTION = 1u << 7,   // health note or blocked
    CAT_CHIP_NEW = 1u << 8,         // CAT_F_NEW
    CAT_CHIP_AVAILABLE = 1u << 9,   // in the library, not installed (CAT_F_AVAILABLE)
    CAT_CHIP_UPDATE = 1u << 10,     // installed, and there is an update (CAT_F_UPDATE, CAT_F_UPDATE_PAGE)
    CAT_CHIP_OFF = 1u << 11,        // installed and not on
};
#define CAT_CHIP_COUNT 12

typedef enum {
    // every order puts Available rows (not installed) after the installed ones
    CAT_SORT_DEFAULT = 0,       // blocked first, then new, then on, then name; Library rows after the mods that use them
    CAT_SORT_NAME, CAT_SORT_RECENT, CAT_SORT_AUTHOR, CAT_SORT_CATEGORY, CAT_SORT_ATTENTION,
    CAT_SORT_COUNT
} CatSort;
typedef struct {
    unsigned chips;             // CAT_CHIP_*
    int category;               // a CatCategory, or -1 for any
    char author[CAT_AUTHOR];    // "" = any
    char query[CAT_NAME];       // search text, "" = none; matches name, tagline, author, category, tags and settings
    unsigned sources;           // 1u << CAT_SRC_* that pass (cat_row_source), 0 = any
} CatFilter;
// Where a row came from as the sources filter reads it: CatRow.source, except that a built-in mod is CAT_SRC_BUILTIN whatever the source says.
int cat_row_source(const CatRow *r);
// Whether two "author" values name the same author: ASCII case and spaces don't count ("Vela Ferrante" and
// "vela ferrante " are one author).
int cat_same_author(const char *a, const char *b);

// The rows that pass f, in sort order, into out (at most cap); returns how many passed.
int cat_query(const CatFilter *f, CatSort sort, int *out, int cap);
// How many rows pass the one filter alone.
int cat_chip_count(unsigned chip);
// Settings whose label, description, key or aliases contain q (any case: ASCII and Cyrillic), in the menu language or in
// English, at most cap, as indexes for cat_setting; returns how many matched. "" matches none.
int cat_search_settings(const char *q, int *out, int cap);

// ---- dependencies: what else changes when a row turns on or off, for the one confirm.
// Both lists are transitive and hold each row once. turn_on is in the order to turn them on (what is needed first),
// turn_off in the order to turn them off (what needs the others first).
typedef struct {
    int turn_on[CAT_MODS_MAX], turn_on_count;     // rows it needs that are off (turning on)
    int turn_on_part[CAT_MODS_MAX];               // 0: the row itself; else 1 + the setting (cat_setting) of the one part of it
    int turn_off[CAT_MODS_MAX], turn_off_count;   // rows on that need it (turning off), or clash with what turns on
    char blocked[CAT_WHY];                     // why it can't change at all ("Needs Weather Core 1.2: not installed"), "" if it can
} CatPlan;
// Fills plan for turning row on (on = 1) or off; returns 1 when the change needs the confirm (anything listed or blocked).
int cat_plan_toggle(int row, int on, CatPlan *plan);
// The same for turning several rows on together (some may be on already, and stay on); two of them that conflict block it.
int cat_plan_on(const int *rows, int n, CatPlan *plan);
// Turns the plan's turn_on[i] on, the row or its one part; as cat_set_on answers. on = 0 takes it back.
int cat_plan_switch(const CatPlan *plan, int i, int on);
// What to call what a plan turns on: the row's name, with the part's behind it (part: as turn_on_part has it, 0 none).
void cat_plan_name(int row, int part, char *out, size_t cap);
// The row a depends entry is about: its entry's for a part. -1 when there is none.
int cat_dep_row(const CatDep *d);

#ifdef __cplusplus
}
#endif
