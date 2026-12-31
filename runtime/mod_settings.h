// Copied host descriptions only. No Lua/engine/ImGui objects cross this interface.
#pragma once
#include <stddef.h>
#include <stdint.h>
// The Lua mods that run at once (docs/lua-mods.md). Every array sized by it is allocated once at start; the
// measurements behind 64 are in docs/mod-logic.md, "How many Lua mods". A test build may set a lower one; a higher one
// also needs installer/mods.py's LUA_ON_MAX, UI_MODS_STATE_LUA_LIMIT's text (runtime/ui_text.c) and MOD_GAME_OWNERS
// (runtime/mod_game.h).
#ifndef MOD_LIMIT
#define MOD_LIMIT 64
#endif
#define MOD_UI_MAX MOD_LIMIT   // a view per package in the plan (runtime/mod_package.c)
#define MOD_FIELD_MAX 8
#define MOD_SECTION_MAX 4
#define MOD_ENUM_MAX 8
#define MOD_ACTION_MAX 32
#define MOD_BUTTON_MAX 8
typedef struct {char id[65],label[97];int enabled,provider;} ModButton;
enum { MOD_LOADED=1, MOD_DISABLED, MOD_INCOMPATIBLE, MOD_FAULTED, MOD_STARTING };
enum { MOD_BOOL=1, MOD_INTEGER, MOD_ENUM };
typedef struct { char id[65],label[97]; } ModOption;
typedef struct {
    char id[65],label[97];
    int type,minimum,maximum,value,default_value,option_count;
    ModOption options[MOD_ENUM_MAX];
    // Page version 2 (runtime/mod_page.h); all 0 on a version 1 page.
    int section;                 // its section's index + 1 (0: the page has none)
    int next_start;              // "applies": "next-start": what the mod reads stays start_value until a restart
    int start_value;             // the value when the page was read at start
    int shown_field,shown_value; // "shown_when": the row shows while fields[shown_field-1].value==shown_value (0: always)
} ModField;
typedef struct {
    char id[65],name[97],version[32],diagnostic[257],page_id[65],title[97],save_note[257];
    int note_kind,note_count;   // what save_note says: MOD_NOTE_*, and how many values a MOD_NOTE_UNFIT is about
    int status,field_count,persistence_dirty;
    int stored_unread;   // the stored settings could not be read at the start (mod_settings_load): a save keeps a copy of them
    int at_start;   // turning it on or off waits for the next start (mod_runtime.c, mod_runtime_switch)
    int page_version,section_count;   // 1 or 2 (0: no page); sections of a version 2 page
    char section_id[MOD_SECTION_MAX][65],section_title[MOD_SECTION_MAX][97];
    ModButton buttons[MOD_BUTTON_MAX];int button_count,provider_available,provider_pending;
    char ui_status[257],provider_note[257];
    ModField fields[MOD_FIELD_MAX];
} ModView;
typedef struct {
    uint64_t generation,session;
    uint64_t changes;   // counts the views' publishes: mod_ui_snapshot copies the views again only when it moved
    int count,pending,intent_pending;
    char notice[129];
    ModView mods[MOD_UI_MAX];
} ModSnapshot;
typedef struct ModAction { uint64_t generation,session; char mod[65],field[65]; int type,value,native; } ModAction;   // native: mod_ui_native_submit sets it
void mod_ui_reset(const char *settings_root);
void mod_ui_publish(const ModView *view);
// The rows of mods that known says no to are off: one that waited, or could not run, and is on no more.
void mod_ui_only(int (*known)(void *of,const char *id),void *of);
void mod_ui_snapshot(ModSnapshot *out);
// The same for a caller that takes one every frame into a snapshot of its own (static, zeroed at first, only read):
// the views are copied again only when one was published since its last call (changes).
void mod_ui_snapshot_since(ModSnapshot *out);
// One view's state without a snapshot (one is too big for a stack): 1 when mod id is loaded and, page given, its page
// is that one.
int mod_ui_loaded(const char *id,const char *page);
// The status (MOD_LOADED, ...) of the Lua mod id as this start's Lua host has it, 0 when it knows no such mod; and the
// ids of those whose script this start runs (loaded, starting or stopped by a fault), up to cap: how many.
int mod_ui_status(const char *id);
int mod_ui_own_page(const char *id);   // 1 when mod id's script runs and gave its page itself (not its mod.json): the script saves it
int mod_ui_host_started(void);   // 1 once the script host was started and its mods are listed (a run without it never does)
int mod_ui_running(char (*ids)[65],int cap);
// 1 when the script of mod id was started this run and is still in: loaded, or stopped by a fault. 0 for one that waits to start.
int mod_ui_started(const char *id);
uint64_t mod_ui_changes(void);   // another number whenever a view may have changed: a script started, stopped or gave another page
void mod_ui_interaction(int active);
int mod_ui_submit(const ModAction *action);
// The same from the host itself (a setup that is applied): it needs no open settings page or its session, there is room for
// every field, and it stays when the menu closes. The snapshots have the value at once, with persistence_dirty until the mod saved it.
int mod_ui_native_submit(const ModAction *action);
int mod_ui_action_current(const ModAction *action);
int mod_ui_pop(ModAction *out);
void mod_ui_shutdown(void);
void mod_ui_start_failed(const char *reason);
// The stored values, mod-settings/<id>.ini. A value the page no longer allows leaves its field at the default and the other
// fields alone; save_note says how many. Reads only: the file stays as it is until the next save.
void mod_settings_load(ModView *view);
// What the load found, in English and without the page's language, for the log: "" when there is nothing to say.
void mod_settings_load_line(const ModView *view,char *out,size_t cap);
// Keeps the lines of keys the page doesn't have, and copies the file before each save that would lose something else of it:
// to <id>.ini.bak, or the next free name up to <id>.ini.bak9. 0 and persistence_dirty when it could not be written (or
// copied): the file is then as it was.
int mod_settings_save(ModView *view);
// The same file without the mod's page, for a script mod that has not run in this start (its page is known once it does):
// each value as the file has it ("i:5") goes to each; and the file made of these values alone, which the mod's next start
// checks against its page as it does any. stored: 1, 0 with no file, -1 for one this build can't read. replace: how many
// values were refused (no "b:", "i:" or "e:" value, or a character the file can't hold), -1 when nothing was written; a file
// that loses a value by it is kept as a copy first, as above. Not for a mod that is loaded: it saves its own.
typedef struct { const char *key,*value; } ModStoredValue;
int mod_settings_stored(const char *id,void (*each)(void *ctx,const char *key,const char *value),void *ctx);
int mod_settings_replace(const char *id,const ModStoredValue *values,int count);
// These values put into the file, beside what else it has, for a page that isn't there yet: a script mod that has not run,
// or a mod whose new version waits for the next start. That start's page checks them as it reads them. The mod may be
// running with its page as it was: until then no save of that page undoes such a value, unless the player changes that
// setting. Save the page's own changes first (mod_data_pages_flush); a value the running page has goes through the page.
// Returns as replace does; a line that finds no room in the file is dropped, after that copy.
int mod_settings_put(const char *id,const ModStoredValue *values,int count);
// The file as it is, byte for byte, for a way back (mod_catalog_profiles.h, cat_profile_before). read: 1 with its bytes, 0 there is
// none, -1 it can't be read (a link, or longer than a settings file gets), -2 the id has no settings file. restore: makes the file
// these bytes again, text NULL: no file; 1 when it is so. Not for a mod whose script runs: that saves its own page.
// values_in: the values such bytes hold, as mod_settings_stored gives them.
#define MOD_SETTINGS_BYTES 4096
int mod_settings_file_read(const char *id,char text[MOD_SETTINGS_BYTES+1],size_t *n);
int mod_settings_file_restore(const char *id,const char *text,size_t n);
int mod_settings_values_in(const char *text,void (*each)(void *ctx,const char *key,const char *value),void *ctx);
// The page's values as a start with these bytes as its file would have them (NULL: no file): the defaults, and over them each value
// that fits, under its name of today or an old one. Writes nothing.
void mod_settings_page_from(ModView *page,const char *text);
// Values of a profile, with the names of the version they come from, as the page has them now: each gets every value
// that has a place in it under today's name, by the rules a settings file is read with (runtime/mod_was.h), and one that has
// none as it came. No value comes twice, and a name of today wins over an old one. Writes nothing.
void mod_settings_today(const ModView *page,const ModStoredValue *values,int count,void (*each)(void *ctx,const char *key,const char *value),void *ctx);
// fn hears of each settings file that was written, on the thread that wrote it (the safe start keeps its record, mod_safestart.h).
// page: the page that was saved, NULL for a file written without one.
void mod_settings_on_save(void (*fn)(const char *id,const ModView *page));
// Old names of settings, read from the mod's own files (runtime/mod_was.h, mod_was_install gives them): open for a page,
// NULL when it has none (quiet: no log lines), value, named and close as mod_was_value, mod_was_named and mod_was_free.
typedef struct ModWas ModWas;
typedef struct {
    ModWas *(*open)(const ModView *page,int quiet);
    int (*value)(const ModWas *was,const ModView *page,int field,const char *key,const char *text,int *value,int *fits);
    int (*named)(const ModWas *was,const char *key);
    void (*close)(ModWas *was);
} ModSettingsNames;
void mod_settings_names(const ModSettingsNames *names);
// What save_note says. text gives a note's words (with the %d or %s of the English ones in mod_settings.c), NULL or "" for
// the English; main thread, before the mods start.
enum { MOD_NOTE_NONE, MOD_NOTE_SAVED, MOD_NOTE_SAVED_COPY, MOD_NOTE_FAILED, MOD_NOTE_NO_PLACE, MOD_NOTE_UNFIT, MOD_NOTE_UNREADABLE,
       MOD_NOTE_REJECTED, MOD_NOTE_COUNT };
void mod_settings_texts(const char *(*text)(int note));
// The settings folder (mod-settings beside the exe) when mod_ui_reset has not set one: data mods' pages
// (runtime/mod_data_pages.c) need it in a start without the Lua runtime too.
void mod_settings_directory(const char *dir);

// native is set only by mod_ui_native_intent_submit: the intent came from a registered native game screen, not from the
// Mods overlay, so it does not depend on the overlay session.
// wait is the number of the answer wait a card's action belongs to (mod_native_ui_begin), 0 when it belongs to none; the action's event carries it.
// text is what the player typed on the native screen (the join passcode, at most ONLINE_ADDON_PASSCODE_MAX characters), "" when the intent has none;
// the action's event carries it as `text`.
typedef struct ModIntent {uint64_t generation,session;char mod[65],action[65];int native;unsigned wait;char text[65];} ModIntent;
int mod_ui_native_intent_submit(const char *mod,const char *action,unsigned wait,const char *text);
int mod_ui_intent_submit(const ModIntent *intent);
int mod_ui_intent_pop(ModIntent *intent);
int mod_ui_intent_current(const ModIntent *intent);
