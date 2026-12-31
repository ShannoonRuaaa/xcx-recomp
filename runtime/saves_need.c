// Saves that need a mod which isn't running: their label, and the question before one is loaded (saves_need.h).
//
// The game's own screens stay as they are. Two hooks see the press that picks a save: Continue in the title's row of
// choices and a slot of the Load screen (recomp/saves_ask.py). A pick that needs a missing mod is held back, the menu
// asks (ui/saves_ask.cpp), and "Load anyway" gives the same press to the game again, so the game does all the loading.
#include "saves_need.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "platform/platform.h"
#include "save_pages.h"
#include "ui_text.h"

enum { SLOTS = SAVE_PAGE_COUNT * SAVE_PAGE_SLOTS + 1, NEEDS_MAX = 64, LABEL_CHARS = 24 };

typedef struct { int64_t size, time; } Stamp;   // a file's size and last write; -1, 0 when there is none
// serial: mod_state_needs_serial when the slot was last looked at (0: never). time: the save's, from its state file.
// in_play: the game was writing the slot, so the answer was the save in play's and says nothing of the files
typedef struct { uint32_t serial, time; Stamp data, state; int in_play, n; ModNeed *needs; } Slot;

static PlatMutex lock = PLAT_MUTEX_INIT;   // taken before mod_state.c's own, never inside it
static Slot slots[SLOTS];                  // 0: the autosave, then the manual slots by number
static uint64_t unread_at[SLOTS];          // when a slot's state file could not be read (0: it could)
enum { UNREAD_MS = 250 };                  // until it is tried again: the menu asks each frame

static void slot_name(int i, char out[MOD_STATE_SLOT_MAX]) {
    if (i) snprintf(out, MOD_STATE_SLOT_MAX, "gamedata%02d", i);
    else snprintf(out, MOD_STATE_SLOT_MAX, "gamedataa");
}

// The slot of a data file's name, n bytes: 0 the autosave, 1 to 30, -1 any other name.
static int slot_index(const char *name, size_t n) {
    if (n < 9 || memcmp(name, "gamedata", 8)) return -1;
    if (n == 9) return name[8] == 'a' ? 0 : -1;
    if (n != 10 || name[8] < '0' || name[8] > '9' || name[9] < '0' || name[9] > '9') return -1;
    int i = (name[8] - '0') * 10 + name[9] - '0';
    return i >= 1 && i < SLOTS ? i : -1;
}

static Stamp stamp_of(const char *path) {
    Stamp s = {-1, 0};
    if (!plat_file_stat(path, &s.size, &s.time)) s = (Stamp){-1, 0};
    return s;
}
static int same_stamp(Stamp a, Stamp b) { return a.size == b.size && a.time == b.time; }

// What slot i's save needs as its files are now, the lock held. Files are looked at only after a save or a change of the
// save's folder (the serial), and read only when they changed.
static Slot *look(int i) {
    Slot *s = &slots[i];
    uint32_t serial = mod_state_needs_serial();   // before the files: one written meanwhile is looked at again
    if (s->serial == serial || (unread_at[i] && plat_now_ms() - unread_at[i] < UNREAD_MS)) return s;
    char dir[1100], name[MOD_STATE_SLOT_MAX], path[1300];
    if (!mod_state_save_dir(dir, sizeof dir)) return s;   // the save isn't mounted yet: nothing is known
    slot_name(i, name);
    int writing = mod_state_slot_writing(name);
    snprintf(path, sizeof path, "%s/sts/game/%s", dir, name);
    Stamp data = stamp_of(path);
    snprintf(path, sizeof path, "%s/mods/state-%s.json", dir, name);
    Stamp state = stamp_of(path);
    if (!s->serial || writing || s->in_play || !same_stamp(data, s->data) || !same_stamp(state, s->state)) {
        ModNeed list[NEEDS_MAX];
        int n = state.size > 0 || writing ? mod_state_slot_needs(name, list, NEEDS_MAX) : 0;
        uint32_t time = 0;
        if (n > 0 && !writing && !mod_state_slot_time(name, &time)) n = -1;   // (while it is written nobody else opens it)
        if (n < 0) {   // the file can't be read just now: what was known stays, and it is looked at again
            s->serial = 0;
            unread_at[i] = plat_now_ms();
            return s;
        }
        if (n > NEEDS_MAX) n = NEEDS_MAX;
        free(s->needs);
        s->needs = n ? malloc((size_t)n * sizeof *list) : NULL;
        if (n && !s->needs) rt_fatal("saves that need a mod: out of memory");
        if (n) memcpy(s->needs, list, (size_t)n * sizeof *list);
        s->n = n;
        s->time = time;
    }
    unread_at[i] = 0;
    s->data = data;
    s->state = state;
    s->in_play = writing;
    s->serial = serial;
    return s;
}

// Before a save is picked: every slot as its files are now. A state file another program holds for a moment is waited for, as the
// save would load unasked.
static void look_well(void) {
    int unread = 1;
    for (int again = 0; unread && again < 30; again++) {
        if (again) plat_sleep_ms(10);
        plat_mutex_lock(&lock);
        unread = 0;
        for (int i = 0; i < SLOTS; i++) {
            unread_at[i] = 0;
            look(i);
            unread |= unread_at[i] != 0;
        }
        plat_mutex_unlock(&lock);
    }
    if (unread) rt_log("saves: a slot's mod state can't be read, so the mods its save needs aren't known");
}

int saves_need_of(int slot, int missing, ModNeed *out, int cap) {
    int n = 0;
    if (slot < 0 || slot >= SLOTS) return 0;
    plat_mutex_lock(&lock);
    Slot *s = look(slot);
    for (int k = 0; k < s->n; k++)
        if (!(missing && mod_state_mod_running(s->needs[k].id)) && n++ < cap) out[n - 1] = s->needs[k];
    plat_mutex_unlock(&lock);
    return n;
}

int saves_need_continue_slot(uint32_t time) {
    char dir[1100], name[MOD_STATE_SLOT_MAX], path[1300];
    if (!mod_state_save_dir(dir, sizeof dir)) return -1;
    int64_t newest = INT64_MIN;   // file times are below 0 on Windows (plat_file_stat)
    int at = -1;
    plat_mutex_lock(&lock);
    // The title holds the save it will continue, on whatever page its slot is: the Load screen may have shown another one since.
    // Only slots that need a mod have a time here.
    for (int i = 0; time && i < SLOTS; i++) {
        const Slot *s = look(i);
        if (s->n && s->time == time) at = i;
    }
    for (int k = 0; !time && k <= SAVE_PAGE_SLOTS; k++) {
        const int i = k ? save_pages_current() * SAVE_PAGE_SLOTS + k : 0;
        slot_name(i, name);
        snprintf(path, sizeof path, "%s/sts/game/%s", dir, name);
        const Stamp t = stamp_of(path);
        if (t.size >= 0 && t.time > newest) newest = t.time, at = i;
    }
    plat_mutex_unlock(&lock);
    return at;
}

// ---- the question. The game's thread holds a press back and gives it again; the menu's thread asks and answers.
enum { ASK_NONE, ASK_WAITS, ASK_LOAD };   // nothing; the menu asks; the held press goes to the game
enum { AT_TITLE, AT_LOAD_SCREEN };
enum { CONFIRM = 4 }; // the confirm button in the game's masks of buttons pressed this frame
static int ask_state, ask_slot, ask_place;
static int passed;   // game thread: the press given again is on its way through the title's choice
static uint64_t held_at;   // when the press was held back
enum { UNSEEN, SEEN, GIVEN_UP };   // the question: the menu hasn't seen it yet; it asks; it came too late
enum { MENU_MS = 5000 };
static int menu_sees;

int saves_need_asking(int *slot) {
    if (__atomic_load_n(&ask_state, __ATOMIC_ACQUIRE) != ASK_WAITS) return 0;
    if (slot) {   // the menu
        int was = UNSEEN;
        if (!__atomic_compare_exchange_n(&menu_sees, &was, SEEN, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) && was == GIVEN_UP) return 0;
        *slot = ask_slot;
    }
    return 1;
}

void saves_need_answer(int load) {
    int waits = ASK_WAITS;
    __atomic_compare_exchange_n(&ask_state, &waits, load ? ASK_LOAD : ASK_NONE, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

// Holds the pick of slot back when its save needs a mod that isn't running. slot -1: not known, which happens only to a save
// whose slot lists no mod.
static int hold(int slot, int place) {
    ModNeed why;
    const int n = saves_need_of(slot, 1, &why, 1);
    if (!n) return 0;
    ask_slot = slot, ask_place = place, held_at = plat_now_ms();
    __atomic_store_n(&menu_sees, UNSEEN, __ATOMIC_RELAXED);
    __atomic_store_n(&ask_state, ASK_WAITS, __ATOMIC_RELEASE);
    char name[MOD_STATE_SLOT_MAX];
    slot_name(slot, name);
    rt_log("saves: %s needs %s (%s)%s, which isn't running: asking before it loads", name, why.name, why.id, n > 1 ? " and more" : "");
    return 1;
}

// Whether the screens still get no presses. A menu that never sees the question (nothing of it is drawn) can't ask it: the save
// loads as picked then, as when the menu can't draw (ui/saves_ask.cpp), so the screen never stays dead.
static int asking_now(void) {
    if (!saves_need_asking(NULL)) return 0;
    int was = UNSEEN;   // one of the two gets it: the menu, or the way out
    if (plat_now_ms() - held_at < MENU_MS ||
        !__atomic_compare_exchange_n(&menu_sees, &was, GIVEN_UP, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return 1;
    rt_log("saves: the menu doesn't come up to ask: the save loads as picked");
    saves_need_answer(1);
    return 0;
}

// The held press, once, for the screen it was made on. Its answer comes with the F1 menu closing, which keeps the buttons
// from the game a little longer, so nothing else is pressed in that frame.
static int given_again(int place) {
    int load = ASK_LOAD;
    return ask_place == place && __atomic_compare_exchange_n(&ask_state, &load, ASK_NONE, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

static int pick_held(int place) { return __atomic_load_n(&ask_state, __ATOMIC_ACQUIRE) != ASK_NONE && ask_place == place; }
int saves_need_held(void) { return pick_held(AT_LOAD_SCREEN); }

void saves_need_screen_opens(void) {
    if (__atomic_exchange_n(&ask_state, ASK_NONE, __ATOMIC_ACQ_REL) != ASK_NONE) rt_log("saves: the screen the save was picked on is gone: the pick is dropped");
}

uint32_t rt_saves_ask_title_move(uint32_t pad) { return pick_held(AT_TITLE) ? 0 : pad; }

uint32_t rt_saves_ask_title_pad(uint32_t pad) {
    if (asking_now()) return 0;
    passed = given_again(AT_TITLE);
    return passed ? pad | CONFIRM : pad;
}

uint32_t rt_saves_ask_title_choice(uint64_t menu, uint32_t choice) {
    enum { CONTINUE = 1, NO_CHOICE = 4 };        // the row's choices are 0 to 3, and the game drops any other
    const int again = passed;
    passed = 0;
    // The game's next states read the row's cursor again, so only a cursor on Continue loads the save. rt_saves_ask_title_move keeps it
    // there; should it be elsewhere all the same, nothing is chosen.
    if (again) return choice == CONTINUE ? choice : NO_CHOICE;
    if (choice != CONTINUE || !*(volatile uint8_t *)(uintptr_t)(menu + 0x151)) return choice;   // greyed: the game's buzz
    look_well();
    const uint32_t time = mod_state_loaded_time();
    const int slot = saves_need_continue_slot(time);
    rt_log("saves: Continue loads the save of time %u%s", time, slot >= 0 ? "" : ", which needs no mod");
    return hold(slot, AT_TITLE) ? NO_CHOICE : choice;
}

uint32_t rt_saves_ask_load(uint64_t scene, uint32_t pad) {
    if (*(volatile uint8_t *)(uintptr_t)scene) return pad;   // the Save screen
    if (asking_now()) return 0;
    if (given_again(AT_LOAD_SCREEN)) return pad | CONFIRM;
    if (!(pad & CONFIRM)) return pad;
    const int32_t row = *(volatile int32_t *)(uintptr_t)(scene + 0x168);   // 0 the autosave, then the page's three slots
    if (row < 0 || row > SAVE_PAGE_SLOTS || !*(volatile uint8_t *)(uintptr_t)(scene + 0x438 + (uint64_t)row * 0xc5b0 + 9)) return pad;
    const int slot = row ? save_pages_current() * SAVE_PAGE_SLOTS + row : 0;
    look_well();
    return hold(slot, AT_LOAD_SCREEN) ? 0 : pad;   // no other press of this frame either: a cancel would close the screen under the question
}

int saves_need_count(int (*wanted)(const char *id, void *ctx), void *ctx) {
    static ModNeed play[NEEDS_MAX];   // under the lock
    static int unsaved[NEEDS_MAX];
    int n = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < SLOTS; i++) {
        Slot *s = look(i);
        for (int k = 0; k < s->n; k++)
            if (wanted(s->needs[k].id, ctx)) {
                n++;
                break;
            }
    }
    int np = mod_state_play_needs(play, NEEDS_MAX, unsaved), saved = 0, fresh = 0;
    if (np > NEEDS_MAX) np = NEEDS_MAX;
    for (int i = 0; i < np; i++)
        if (wanted(play[i].id, ctx)) *(unsaved[i] ? &fresh : &saved) = 1;
    // a save in play that a slot lists already was counted there, unless that slot is gone
    if ((fresh && !saved) || (saved && !n)) n++;
    plat_mutex_unlock(&lock);
    return n;
}

int saves_need_label(const char *slot, char *out, size_t cap) {
    ModNeed why;
    if (cap) out[0] = 0;
    int i = slot ? slot_index(slot, strlen(slot)) : -1, n = 0;
    if (i < 0 || !cap) return 0;
    plat_mutex_lock(&lock);
    Slot *s = look(i);
    for (int k = 0; k < s->n; k++)
        if (!mod_state_mod_running(s->needs[k].id) && !n++) why = s->needs[k];
    plat_mutex_unlock(&lock);
    if (!n) return 0;
    // A mod's name comes from its author: brackets would start a tag of the game's text, and a long one would run into the
    // date beside it. Cut at whole UTF-8 characters.
    // The row's typeface has no Chinese, Japanese or Korean characters, and the game leaves out what it can't draw: a name
    // with one (three bytes or more from U+2E80 on) gives way to the mod's id.
    const char *from = why.name;
    for (const unsigned char *p = (const unsigned char *)why.name; *p; p++)
        if (*p >= 0xe3 || (*p == 0xe2 && p[1] >= 0xba)) { from = why.id; break; }
    char name[(sizeof why.name > sizeof why.id ? sizeof why.name : sizeof why.id) + 16];
    size_t o = 0;
    int chars = 0, cut = 0;
    for (const unsigned char *p = (const unsigned char *)from; *p; p++) {
        if ((*p & 0xc0) != 0x80 && ++chars > LABEL_CHARS) { cut = 1; break; }
        if (*p == '[' || *p == ']' || *p < 0x20) chars--;
        else name[o++] = (char)*p;
    }
    while (o && name[o - 1] == ' ') o--;
    snprintf(name + o, sizeof name - o, "%s", cut ? "..." : "");
    if (n > 1) snprintf(name + strlen(name), sizeof name - strlen(name), " +%d", n - 1);
    snprintf(out, cap, ui_text(UI_SAVE_NEEDS_MOD), name);
    return 1;
}
