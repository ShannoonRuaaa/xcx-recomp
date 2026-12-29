// Guest side of the native Online-screen hooks for the pinned XCX DE 2.0.0 build. The generator (recomp/native_ui.py)
// puts `rt_native_ui_hook(id, c)` at the entry of each checked function; every hook answers only when its caller is the
// exact call site named below and the Online mode asks for it (the connect entry: Co-op or Hybrid; the squad screen: an
// add-on owns a card). Otherwise the original function runs. Guest access is synchronous on the calling guest thread and
// no guest pointer is kept.
#include "host.h"
#include "input.h"
#include "platform/platform.h"
#include "swkbd.h"
#include "ui_text.h"
#define MESSAGE_TEXT_STORAGE // test builds keep the one copy of the message row table here (runtime/message_text.h)
#include "message_text.h"
#include "mod_native_ui.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
extern const char rt_game_name[];
#define MAIN 0x7000000000ull
enum { HOOK_STORY, HOOK_ONLINE, HOOK_FLAG, HOOK_SQUAD_IDLE, HOOK_SQUAD_INPUT, HOOK_SQUAD_STATE, HOOK_SQUAD_MESSAGE,
       HOOK_DETAILS_ONLINE, HOOK_DETAILS_TIMER, HOOK_DETAILS_CLOSE, HOOK_ONLINE_READY };
enum { INPUT_CONFIRM = 4 };
// recomp/native_ui.py hooks only the 2.0.0 main it checked; any other game has no hook to answer.
int rt_native_ui_capable(void) { return !strcmp(rt_game_name, "2.0.0"); }
static int readable_writable(uint64_t p, uint64_t n) {
    RtMemoryInfo i;
    return p && n && p <= UINT64_MAX - n && !mem_query(p, &i) && p >= i.base && p - i.base <= i.size &&
           n <= i.size - (p - i.base) && (i.perm & 3) == 3;
}
// Nested guest calls use the caller's thread and stack, and restore the complete caller Cpu.
static uint64_t call(Cpu *c, uint64_t fn, int n, uint64_t a, uint64_t b, uint64_t d) {
    Cpu saved = *c;
    uint64_t r = rt_call(c, MAIN + fn, n, a, b, d);
    *c = saved;
    return r;
}
// Squad screen's idle input handler runs the original option code on Confirm; offline that code refuses or dereferences
// a missing online session. While a registration owns the screen, Confirm never reaches it: the pad is read without
// consuming input, a new press runs the option's mod action, and the handler is skipped for as long as Confirm is held.
// Navigation, Back and every other button still reach the original handler.
// Create card and join card (options 2 and 3) are not swallowed: the game's own handler raises its
// confirmation dialog (messages 0x12ef and 0x12f6) because the online query is answered for those two options, and the
// state handler hook below takes over once the player answers the dialog. Option 0 and 1 keep the unavailable message.
//
// Which card the Online mode hands to the add-on. Each card has an Online option;
// online_owner() says who answers it: the add-on (OWN_EXT, these hooks call its handler), simulated online (OWN_SIM, the game's own code
// runs and simulated online answers below it) or the game (OWN_GAME, the offline refusal toast). The screen is ours only while an
// add-on is registered (online_addon(), native or Lua) and at least one card is the add-on's; in Off, in Simulated and in Co-op or
// Hybrid without the add-on every squad screen hook steps aside. rt_native_ui_route_read() reads the route into `cards_owned` at start
// and on each change of the Online mode, and the hooks test that one flag first.
static const int card_option[MOD_NATIVE_OPTIONS] = {OPT_QUICK, OPT_FRIENDS, OPT_CREATE, OPT_PASSCODE};
static int card_route(unsigned card) { return card < MOD_NATIVE_OPTIONS ? online_owner(card_option[card]) : OWN_GAME; }
static int screen_ours(void) {
    if (!online_addon()) return 0;
    for (unsigned card = 0; card < MOD_NATIVE_OPTIONS; card++)
        if (card_route(card) == OWN_EXT) return 1;
    return 0;
}
// The Online modes in which an add-on's route is ours: Co-op, and Hybrid (the add-on beside simulated online). One place for the rule.
static int route_is_coop(void) {
    int mode = online_mode();
    return mode == ONLINE_COOP || mode == ONLINE_HYBRID;
}
// What the Online rows of the main menu see while an add-on's session is up (online_ext_on, set by the add-on's online_ext_session; this file
// keeps no session flag of its own). The game asks two questions of each row, "in an online squad?" (main+0xc8960, hook 7) and "online
// state ready?" (main+0xc8908, hook 10), and offline both answer no, so the rows stay greyed. Both are answered through the answer table
// (runtime/session_answers.c) by the caller that asks: a row per named caller, saying what it opens. A caller with no row gets the game's
// own answer. The rows exist only when the route is ours (Online mode Co-op or Hybrid, an add-on owning a card), and the hooks answer only
// then, so Off, Simulated and Hybrid without a session behave as the game does.
//
// Why a yes is safe at each row: each of these functions is the row's enabled check (68 to 84 lines, docs/research/online-screens/60). It
// asks the two questions, stores a reason code and returns; no function it calls reads the online object, the session manager or the
// session, so a yes reaches no object an offline game lacks. That is the difference to the callers left to the game: hook 7's yes replaces a
// tail call to main+0x4dd310 ("connected?"), after which most callers go on to use the session object (#390's patch notes record a crash
// that way), so a caller gets a yes only when it has a row here.
enum { CHECK_IN_SQUAD = 0xc8960, CHECK_READY = 0xc8908 };
static const struct { uint32_t check, site; const char *why; } session_rows[] = {
    {CHECK_IN_SQUAD, 0x838360, "the connect row: shows it as already connected; reads no online object"},
    {CHECK_IN_SQUAD, 0x838440, "the squad-change row's first question: enables it; reads no online object"},
    {CHECK_READY, 0x838448, "the squad-change row's second question: enables it; reads no online object"},
    {CHECK_IN_SQUAD, 0x838558, "the member-list row's first question: enables it; reads no online object"},
    {CHECK_READY, 0x838560, "the member-list row's second question: enables it; reads no online object"},
    {CHECK_IN_SQUAD, 0x838640, "the ranking row's first question: enables it; reads no online object"},
    {CHECK_READY, 0x838648, "the ranking row's second question: enables it; reads no online object"},
};
static void session_rows_register(int ours) {
    // Once, the first time the route is ours; the hooks check the mode on every call, so after a change of the Online mode
    // in the run the rows stay registered but idle (a second call adds nothing). A plain int: every caller holds
    // sim_online.c apply_mode's lock or runs at boot.
    static int done;
    if (done || !ours || !route_is_coop()) return;
    done = 1;
    int owner = session_answer_owner("native ui");
    if (owner < 0) return;
    for (unsigned i = 0; i < sizeof session_rows / sizeof *session_rows; i++)
        session_answer_row(owner, session_rows[i].check, session_rows[i].site, SESSION_UP, NULL, 0, session_rows[i].why);
}
// Hooks 7 and 10 outside the details screen: the table's answer for this caller, or the game's own. Only with the route ours; the table
// answers "keep" at once while no add-on's session is on.
static int session_hook(uint32_t check, Cpu *c) {
    if (!route_is_coop()) return 0;
    int answer = session_answer_call(c, check);
    if (answer == SESSION_KEEP) return 0;
    c->x[0] = (uint64_t)answer;
    return 1;
}
static atomic_int cards_owned; // "an add-on owns a card": set by rt_native_ui_route_read(); 0 until then
// Called by sim_online.c each time it fills the routing table: at start (sim_online_init, from rt_boot) and when the Online mode
// changes in the run (the load prompt, the F1 row). Mods have loaded by then (rt_mods_start waits for them before rt_boot) and a
// later add-on registration is refused, so only a change of mode changes it. A change into or out of an add-on's
// route waits as any change does (sim_online.c apply_blocked: in the world it is taken at once only from Off), and
// these hooks stay idle until a screen opens. Without the sim_online set (another game build) nothing
// calls it and every hook steps aside.
void rt_native_ui_route_read(void) {
    int ours = screen_ours();
    atomic_store_explicit(&cards_owned, ours, memory_order_relaxed);
    rt_log("native ui: the squad screen is %s", ours ? "served by the add-on" : "the game's own");
    session_rows_register(ours);
}
// The card the squad screen's cursor starts on (sim_online.c sim_squad_card, from the screen's constructor, once per screen):
// in Co-op the first card the add-on serves with a handler, so Confirm reaches the add-on (Play with Friends, else Create
// Private Squad, else Play in Private Squad); with none, and in every other mode, the first card, as the game does. In
// Hybrid that one is simulated online's.
static int card_handler(unsigned card);
unsigned rt_native_ui_first_card(void) {
    if (online_mode() != ONLINE_COOP || !atomic_load_explicit(&cards_owned, memory_order_relaxed)) return MOD_NATIVE_QUICK_ASSIGNMENT;
    for (unsigned card = MOD_NATIVE_PLAY_WITH_FRIENDS; card < MOD_NATIVE_OPTIONS; card++)
        if (card_route(card) == OWN_EXT && card_handler(card)) return card;
    return MOD_NATIVE_QUICK_ASSIGNMENT;
}
// The add-on has a handler for the card. The struct has one for the friends option and the two private-squad options; none for the first card (the quick match into a public squad).
static int card_handler(unsigned card) {
    const OnlineAddon *a = online_addon();
    if (!a) return 0;
    return card == MOD_NATIVE_CREATE_PRIVATE ? a->create != NULL : card == MOD_NATIVE_PLAY_PRIVATE ? a->join != NULL :
           card == MOD_NATIVE_PLAY_WITH_FRIENDS ? a->friends != NULL : 0;
}
static int dialog_option(unsigned option) {
    return (option == MOD_NATIVE_CREATE_PRIVATE || option == MOD_NATIVE_PLAY_PRIVATE) && card_route(option) == OWN_EXT && card_handler(option);
}
extern uint64_t (*rt_native_ui_read64)(uint64_t); // defined below; the tests replace it
#define DIALOG_HOLDER 0x7001dc1410ull // guest word: the game's dialog holder (answers of its confirmation windows, and its busy window)
// The details screen. After an add-on's create or join answered OK, the game's own details screen is opened with f_70008f09a8(parentUi, mode,
// passcode), as the original does after its own create or join request. While it is up, three checked hooks stand in for the online session it
// would otherwise read: the "still online?" query, the countdown refresh (replaced: the add-on's status text, or the screen's initial value)
// and the close (logged, never answered; the notice manager's status that the button press set is cleared so the squad screen is not left waiting
// on it). All three answer only while the adapter opened the screen, only for its squad screen view and only at their one guarded call site.
// The screen is opened only for an add-on with ONLINE_ADDON_DETAILS, so the hooks below are reached only when the Online mode routes a card to it.
static void details_label_apply(const char *label);   // defined with the message rows below
static void details_label_restore(void);
static void details_timer_apply(Cpu *c, uint64_t view);
static void details_start_label(Cpu *c, uint64_t view);
static atomic_int details_open;
static void details_screen(int open) { atomic_store(&details_open, open); mod_native_ui_details_screen(open); } // the adapter's flag and the mod side's: details_status is taken only while it is open
static atomic_int details_closing; // set by the close hook: the screen is still fading out, so the hooks keep answering until the squad screen runs again
static atomic_uint_fast64_t details_view;
static int details_mode;
static unsigned details_timer_calls, details_input_calls;
static unsigned details_session; // the add-on's session seen while this screen is open (online_ext_generation), 0: none
// The passcode the details screen showed last, and the add-on's session it belongs to (online_ext_generation): what a join for a session already up
// shows again. A session can end and begin again between two looks of the adapter, so the number says whether it is still the same one. A code
// shown while no session is up belongs to the next one (the add-on starts its session once players can see each other, often after the screen);
// it is dropped when that attempt ends: the details screen's Leave button, or the add-on told to leave when the wait is dropped or times out.
static char session_code[ONLINE_ADDON_PASSCODE_MAX + 1];
static unsigned session_code_gen;
// The add-on gave the session another passcode (a room made again): it takes the place of the one shown before.
static unsigned session_codes_taken;
static void session_code_take(void) {
    char code[ONLINE_ADDON_PASSCODE_MAX + 1];
    unsigned n = mod_native_ui_session_passcode(code, sizeof code);
    if (n == session_codes_taken) return;
    session_codes_taken = n;
    snprintf(session_code, sizeof session_code, "%s", code);
    session_code_gen = online_ext_generation();
}
static const char *session_code_now(void) {
    session_code_take();
    return online_ext_on() && session_code_gen == online_ext_generation() ? session_code : "";
}
static void session_code_forget(void) { session_code[0] = 0; }
static int details_enabled(void) {
    const OnlineAddon *a = online_addon();
    return a && (a->flags & ONLINE_ADDON_DETAILS);
}
// Calls the add-on's handler for a card on the game thread: create(buffer, its size), join(text) or friends(). The return
// is the handler's: 0 refused, 1 done now, anything else pending (the answer comes later through the mod's report calls, read with
// mod_native_ui_result). A 1 for Create or Join is answered here with mod_native_ui_addon_report (ok) for the wait `wait` the caller
// opened; when that report is refused the call counts as a 0, unless the handler already answered OK itself (it reported and then
// returned 1: the wait has its answer, so the 1 stands). No handler is a 0. A handler that goes through a mod's action
// (host.online.register_addon) hands the open wait's number to the action (mod_native_ui_confirm). in_squad is the squad screen's decision for a Join
// (session_card()): the add-on's session is already up, so the add-on gets no text and the details screen shows that session. Nothing else says so:
// an empty text outside it is only an empty text.
static int card_call(unsigned option, const char *text, unsigned wait, int in_squad) {
    const OnlineAddon *a = online_addon();
    char code[ONLINE_ADDON_PASSCODE_MAX + 1] = "";
    int r = 0;
    if (!a) return 0;
    if (!in_squad && online_kept_out(ONLINE_COOP)) { // a mod that runs is not for co-op: the add-on is not asked, whichever it is
        rt_log("native ui: option %u not asked of the add-on: a mod that is on is not for co-op", option);
        if (option == MOD_NATIVE_PLAY_WITH_FRIENDS) return online_addon_toast(ui_text(UI_COOP_KEPT_OUT_TOAST));
        return mod_native_ui_addon_report(wait, MOD_NATIVE_FAILED, ui_text(UI_COOP_KEPT_OUT)) ? 2 : 0; // answered: the wait ends with that text
    }
    if (option == MOD_NATIVE_CREATE_PRIVATE && a->create) r = a->create(code, (int)sizeof code);
    else if (option == MOD_NATIVE_PLAY_PRIVATE && a->join) r = a->join(text ? text : "");
    else if (option == MOD_NATIVE_PLAY_WITH_FRIENDS && a->friends) r = a->friends();
    code[sizeof code - 1] = 0;
    if (r != 1 || option == MOD_NATIVE_PLAY_WITH_FRIENDS) return r; // nothing waits for the friends option: no answer to give
    // What a handler that returned 1 shows on the details screen: create's passcode buffer or the typed join text, with the mode the card implies.
    // Create's buffer is the add-on's own: it may hold text that is not passcode-shaped (a space, an underscore). Such a code is not shown or
    // refused; the screen opens with an empty field, since refusing it would end a squad the add-on is hosting in the create-failed window.
    const char *pass = option == MOD_NATIVE_CREATE_PRIVATE ? code : text;
    int mode = option == MOD_NATIVE_CREATE_PRIVATE ? ONLINE_ADDON_MODE_CREATED : ONLINE_ADDON_MODE_JOINED;
    const char *source = option == MOD_NATIVE_CREATE_PRIVATE ? "add-on's create buffer" : "typed text";
    if (in_squad && option == MOD_NATIVE_PLAY_PRIVATE) { // the join for a session that is already up (the squad screen decided: session_card()): show that session
        pass = session_code_now();
        mode = ONLINE_ADDON_MODE_IN_SQUAD;
        source = "session code";
    }
    if (pass && *pass && !mod_native_ui_passcode_valid(pass)) {
        rt_log("native ui: the %s is not a passcode (letters, digits and hyphens, 1 to %d): the details screen shows no code", source, ONLINE_ADDON_PASSCODE_MAX);
        pass = NULL;
    }
    OnlineAddonDetails details = {.passcode = pass && *pass ? pass : NULL, .mode = mode};
    if (!(details_enabled() ? mod_native_ui_addon_report_details(wait, &details) : mod_native_ui_addon_report(wait, MOD_NATIVE_OK, NULL))) {
        if (mod_native_ui_result() == MOD_NATIVE_OK) return 1; // the handler reported OK itself before returning 1: the squad is up
        rt_log("native ui: the add-on's answer for option %u was refused by the registry", option);
        return 0;
    }
    return 1;
}
static uint64_t message_manager(void) {
    uint64_t holder = rt_native_ui_read64(0x7001d54000ull + 0xe40);
    return holder ? rt_native_ui_read64(holder) : 0;
}
// The passcode field was made for ONLINE_ADDON_FIELD_MAX characters. A passcode that fits is shown; a longer one is copied to the clipboard for the
// player and the field shows the add-on's short text for it, or stays empty. No passcode: the add-on's short text, or an empty field.
static char details_shown[ONLINE_ADDON_PASSCODE_MAX + 1]; // what the field holds; the game reads the string while the screen is open
static void details_field(const ModNativeDetails *d) {
    size_t n = strlen(d->passcode);
    if (n && n <= ONLINE_ADDON_FIELD_MAX) snprintf(details_shown, sizeof details_shown, "%s", d->passcode);
    else snprintf(details_shown, sizeof details_shown, "%s", d->field);
    if (n > ONLINE_ADDON_FIELD_MAX) rt_log("native ui: the passcode (%zu characters) does not fit the field: copied to the clipboard (call returned %d)", n, plat_clipboard_set(d->passcode));
}
static void details_show(Cpu *c, uint64_t view, int create) {
    uint64_t parent = LD64(view + 0x88);
    ST8(view + 0x94, 0); // idle again, as the original's state 0x11 does after the open
    if (!readable_writable(parent, 0x10)) { rt_log("native ui: Details not opened: the squad screen parent object is not readable"); return; }
    ModNativeDetails d;
    mod_native_ui_details(&d);
    details_field(&d);
    session_code_take(); // one given before this screen's own passcode does not take its place later
    if (d.passcode[0]) {
        snprintf(session_code, sizeof session_code, "%s", d.passcode);
        session_code_gen = online_ext_generation() + !online_ext_on(); // this session's number, or the next one's
    }
    details_mode = d.mode != ONLINE_ADDON_MODE_DEFAULT ? d.mode : create ? ONLINE_ADDON_MODE_CREATED : ONLINE_ADDON_MODE_JOINED;
    details_label_apply(d.label); // the add-on's own timer label, if it sent one
    // The original hides the squad screen with its "out" animation and clears view+0xb2 (the "shown" flag) before the open, and its state 0x11
    // brings it back with "in" afterwards; the close hook below does the second half.
    ST8(view + 0xb2, 0);
    call(c, 0x55f8d4, 2, view + 8, MAIN + 0x177b865, 0);
    call(c, 0x8f09a8, 3, parent, (uint64_t)details_mode, (uint64_t)(uintptr_t)details_shown);
    call(c, 0x8f0c84, 1, parent, 0, 0);
    atomic_store(&details_view, view);
    atomic_store(&details_closing, 0);
    details_screen(1);
    details_timer_calls = details_input_calls = 0;
    details_session = online_ext_on() ? online_ext_generation() : 0;
    rt_log("native ui: Details screen opened (mode %d, %zu characters in the field)", details_mode, strlen(details_shown));
}
static int details_hook(unsigned id, Cpu *c) {
    int open = atomic_load(&details_open);
    if (!open && !atomic_load(&details_closing)) return 0;
    uint64_t caller = c->x[30];
    switch (id) {
    case HOOK_DETAILS_ONLINE:
        if (caller != MAIN + 0x715c84) return 0;
        // No once that session has ended: the game's own code then shows its window and closes the screen. A screen that saw no
        // session (a Lua add-on) keeps the yes, and so does the fade-out after a close.
        if (!details_session && online_ext_on()) details_session = online_ext_generation();
        c->x[0] = !open || !details_session || (online_ext_on() && online_ext_generation() == details_session);
        return 1;
    case HOOK_DETAILS_TIMER:
        if (caller != MAIN + 0x715ca4) return 0;
        if (details_timer_calls++ == 0) {
            rt_log("native ui: Details countdown refresh replaced by the add-on's status text");
            details_start_label(c, c->x[0]); // once, after the game's text setup filled the buttons
        }
        details_timer_apply(c, c->x[0]); // c->x[0] is the Details view; no text from the add-on: the screen keeps its own
        return 1;
    case HOOK_DETAILS_CLOSE: {
        // +715d78: after a button. +715c78: the game closes the screen itself, after its window for a squad that ended.
        int by_game = caller == MAIN + 0x715c78;
        if (!open || (!by_game && caller != MAIN + 0x715d78)) return 0;
        uint64_t view = c->x[19]; // the Details view (the caller's callee-saved register is still intact here)
        unsigned button = !by_game && readable_writable(view, 0x98) ? LD32(view + 0x70) : ~0u;
        uint64_t manager = message_manager();
        unsigned before = manager ? (unsigned)call(c, 0x928744, 1, manager, 0, 0) : ~0u;
        // Button 0 is the start button (the return button in the in-squad mode); button 1 is the leave button. The original's Confirm has just
        // set the notice status to button + 1 (1 for the start or return button), and its squad screen state 0x11 reads that: a 1 sends the view
        // to its exit state, so the game leaves the menu; any other status returns the view to idle.
        int leaves = button == 0;
        uint64_t squad = atomic_load(&details_view);
        int exits = leaves && readable_writable(squad, 0xc8);
        if (!leaves && manager) call(c, 0x928734, 2, manager, 0, 0); // Leave: clear it, the squad screen comes back below
        details_screen(0);
        atomic_store(&details_closing, 1); // the fade-out frames keep the add-on's text instead of the game's own 00:00:00
        details_label_restore();
        if (exits) {
            // State 0x11 reads the status through the word at 0x7001dc1410; make sure that object carries the 1 as well.
            uint64_t holder = rt_native_ui_read64(0x7001dc1410ull);
            if (holder && holder != manager) call(c, 0x928734, 2, holder, 1, 0);
            ST8(squad + 0x94, 0x11); // the original code leaves the squad screen from here
        } else if (readable_writable(squad, 0xc8)) { // the squad screen comes back, as the original's state 0x11 does
            ST8(squad + 0xb2, 1);
            call(c, 0x55f8d4, 2, squad + 8, MAIN + 0x178fc1b, 0);
        }
        // The Leave button goes to the add-on's leave handler, the Start button (not the in-squad return button) to its start handler.
        const OnlineAddon *addon = online_addon();
        void (*handler)(void) = !addon ? NULL : button == 1 ? addon->leave : button == 0 && details_mode != ONLINE_ADDON_MODE_IN_SQUAD ? addon->start : NULL;
        if (button == 1) session_code_forget(); // Leave: the attempt is over, its code belongs to no later session
        if (handler) handler();
        if (by_game) rt_log("native ui: Details closed by the game (the session ended): squad screen returns");
        else rt_log("native ui: Details closed by button %u (notice manager status was %u, %s; %s; %s)", button, before,
                    leaves ? "kept for the exit" : "cleared", exits ? "squad screen leaves (state 0x11)" : "squad screen returns",
                    handler ? "the add-on was asked" : "no handler for it");
        return 0; // the original close runs
    }
    }
    return 0;
}
static atomic_int confirm_down;
static atomic_uint_fast64_t confirm_view;
static int squad_input(Cpu *c) {
    uint64_t view = c->x[0];
    if (!readable_writable(view, 0xc8)) return 0;
    if (!atomic_load(&details_open)) atomic_store(&details_closing, 0); // the squad screen runs again: the details screen is gone
    if (atomic_load(&details_open)) {
        if (atomic_load(&details_view) == view) { // the details screen is on top: the squad screen takes no input meanwhile
            if (details_input_calls < 3) rt_log("native ui: squad screen input hook still called while the details screen is open (call %u)", ++details_input_calls);
            return 1;
        }
        details_screen(0); // a different squad screen view: the details screen is gone
        details_label_restore();
    }
    uint32_t input = (uint32_t)call(c, 0x40b93c, 1, 0, 0, 0);
    if (!(input & INPUT_CONFIRM)) { atomic_store(&confirm_down, 0); return 0; }
    unsigned selected = LD32(view + 0x90);
    int route = card_route(selected);
    if (dialog_option(selected)) { atomic_store(&confirm_down, 0); return 0; }
    // A card simulated online owns: the game's own handler runs, and simulated online answers below it.
    if (route == OWN_SIM) { atomic_store(&confirm_down, 0); return 0; }
    if (atomic_exchange(&confirm_view, view) != view) atomic_store(&confirm_down, 0);
    if (atomic_exchange(&confirm_down, 1)) return 1; // held; still skipped
    if (route == OWN_EXT && card_handler(selected) && card_call(selected, NULL, 0, 0)) {
        // The original handler starts a Confirm with the button's "push" then "sel_loop" animation; replay only that so
        // the press is visible. The strings are the ones the original passes (+717560).
        call(c, 0x55faf4, 3, view + 0x48 + ((uint64_t)selected << 4), MAIN + 0x176ac54, MAIN + 0x178bee1);
        rt_log("native ui: squad screen option %u confirmed", selected);
    } else if (selected < MOD_NATIVE_OPTIONS && (route == OWN_GAME || selected < 2 || !card_handler(selected))) {
        // A card the game owns, one of the first two cards the add-on has no handler for or refused, or a create or join card the add-on
        // owns but has no handler for (its option bit is set, the handler is NULL): let the game's own handler answer as the friends
        // option, which ends in the offline-refusal toast. Confirm is never swallowed without an answer. First card's own original code
        // dereferences a missing online result and crashes offline. The nested call has a different caller than the
        // hook's guarded one, so it is not intercepted; the highlight index is restored afterwards.
        ST32(view + 0x90, 1);
        call(c, 0x717460, 1, view, 0, 0);
        ST32(view + 0x90, selected);
        // That handler also started card 1's press animation. When first card is the card the player is on, undo it
        // with the call the original makes on the card being left when the highlight moves (+717988: slot, string at
        // +1773a83), so only the card the player is on stays lit.
        if (selected != 1) call(c, 0x55f8d4, 2, view + 0x48 + (1u << 4), MAIN + 0x1773a83, 0);
        rt_log("native ui: squad screen option %u answered by the game's unavailable message", selected);
    } else {
        rt_log("native ui: squad screen option %u confirmed with no add-on handler", selected);
    }
    return 1;
}
// The squad screen view's state byte (view+0x94). 0 is idle. 0xb and 0xe wait for the answer to the Create and Play in
// Private squad dialogs; the game then sends its online request, which a mod cannot answer, so this takes over:
// Confirm runs the option's mod action and waits in 0xc (create) or 0xf (join) for the mod's report, then the view
// returns to idle on success or raises the game's own failure window on failure. Cancel returns to idle.
// Both failures use state 0x17: it posts one message window and, once the player answers it, the original state 0xf code
// returns the view to idle. State 0x16 (the offline-fallback join failure) is not used because after
// its window the game leaves squad screen altogether (it ends in the "exit" state 1 and sets view+0x95). A failed Join
// shows a different message than 0x12f5: the hook on the message post below swaps the id for that one window.
enum { STATE_IDLE = 0, STATE_CREATE_DIALOG = 0xb, STATE_CREATE_WAIT = 0xc, STATE_JOIN_DIALOG = 0xe, STATE_JOIN_WAIT = 0xf,
       STATE_PASSCODE_ENTRY = 0x12, STATE_FAILED = 0x17 };
static const uint64_t WAIT_NS = 20000000000ull; // how long a Create or Join waits for the add-on's answer (real time, as the toast)
// Messages of the game's own table: 0x12f5 is what state 0x17 posts. When a mod reports a failure with its own text, the text
// goes into one of a small pool of spare rows of the English table the game holds in guest memory (runtime/message_text.h)
// and the failure window shows that row's id instead. If the rows cannot be found (another language, a modified table) the
// game's own text is used: 0x12f5 (create-failed) for Host, 0x156c (squad-not-found) for Join.
enum { MESSAGE_CREATE_FAILED = 0x12f5, MESSAGE_SQUAD_NOT_FOUND = 0x156c };
static unsigned failure_message; // message id for the next failure window, 0 = the game's own text

// Where the guest memory to search is. The next scannable region (normal memory the game can read and write) at or after
// `after`; a hook so the synthetic fixture can supply a small fake heap instead of the whole address space.
enum { MEMORY_STATE_NORMAL = 5, ROW_COPIES = 8, ROW_SCANS = 4 };
static int next_region(uint64_t after, uint64_t *base, uint64_t *size) {
    while (after < (1ull << 39)) {
        RtMemoryInfo i;
        if (mem_query(after, &i) || i.base + i.size <= after) return 0;
        if (i.state == MEMORY_STATE_NORMAL && (i.perm & 3) == 3) {
            *base = after > i.base ? after : i.base;
            *size = i.base + i.size - *base;
            return 1;
        }
        after = i.base + i.size;
    }
    return 0;
}
int (*rt_native_ui_next_region)(uint64_t, uint64_t *, uint64_t *) = next_region;
static uint64_t row_at[MESSAGE_ROWS][ROW_COPIES];       // guest addresses of every copy of each row
static unsigned row_copies[MESSAGE_ROWS], row_scans, row_clock, row_used[MESSAGE_ROWS];
static char row_text[MESSAGE_ROWS][MESSAGE_ORIGINAL_MAX]; // what each row shows now; "" = the game's original text
// The bytes of each row's string as the game holds it: the recorded length of the language it runs in, known once the row was found.
// A text is written into a row only when it is no longer than that.
static uint32_t row_length[MESSAGE_ROWS];
// The original bytes of each row, copied from the game's table when the row was found (its length and hash matched), so the row can
// be put back. They live in memory only: the repository holds no game text, only each row's length and hash (runtime/message_text.h).
static char row_original[MESSAGE_ROWS][MESSAGE_ORIGINAL_MAX];
static int row_original_known[MESSAGE_ROWS];
// Locates the pool's rows: the game's tables are found by their shape and each row by its ID, then checked by length and hash.
// Copies found earlier are checked and dropped when they no longer hold what was written (the table was reloaded); a search of
// memory happens only while a row has no live copy, and at most ROW_SCANS times, so another language or a modified table costs a
// few searches and no more.
static unsigned rows_wanted(void) { return details_enabled() ? MESSAGE_ROWS : MESSAGE_LABEL_ROW; } // the timer label row is the last: only a details add-on borrows it
static void ensure_rows(void) {
    const unsigned wanted = rows_wanted();
    for (unsigned k = 0; k < wanted; k++) {
        unsigned live = 0, length = row_length[k];
        for (unsigned i = 0; i < row_copies[k]; i++)
            if (readable_writable(row_at[k][i], length + 1) && row_original_known[k] &&
                message_text_holds((const uint8_t *)(uintptr_t)row_at[k][i], row_original[k], length, row_text[k]))
                row_at[k][live++] = row_at[k][i];
        if (!live) row_text[k][0] = 0; // a copy found later is the game's original again
        row_copies[k] = live;
    }
    unsigned missing = 0;
    for (unsigned k = 0; k < wanted; k++) missing += !row_copies[k];
    if (!missing || row_scans >= ROW_SCANS) return;
    row_scans++;
    uint64_t found[MESSAGE_ROWS][ROW_COPIES];
    unsigned have[MESSAGE_ROWS] = {0};
    uint64_t base, size, after = 0;
    while (rt_native_ui_next_region(after, &base, &size)) {
        for (unsigned k = 0; k < wanted; k++) {
            if (row_copies[k]) continue;
            uint64_t at[ROW_COPIES];
            uint32_t lengths[ROW_COPIES];
            unsigned n = 0;
            message_text_find((const uint8_t *)(uintptr_t)base, size, message_text_row(k), at, ROW_COPIES - have[k], &n, lengths);
            for (unsigned i = 0; i < n; i++) // copies of one language only: the game holds the text of the one it runs in
                if (!row_length[k] || lengths[i] == row_length[k]) row_length[k] = lengths[i], found[k][have[k]++] = base + at[i];
        }
        if (base + size <= after) break;
        after = base + size;
    }
    for (unsigned k = 0; k < wanted; k++) {
        for (unsigned i = 0; i < have[k]; i++) row_at[k][row_copies[k]++] = found[k][i];
        if (have[k] && !row_original_known[k] && row_length[k] < sizeof row_original[k]) { // the bytes that matched the hash
            memcpy(row_original[k], (const void *)(uintptr_t)found[k][0], row_length[k]);
            row_original[k][row_length[k]] = 0;
            row_original_known[k] = 1;
        }
    }
    rt_log("native ui: message rows found: %u, %u and %u copies, toast row %u, label row %u%s", row_copies[0], row_copies[1], row_copies[2],
           row_copies[MESSAGE_TOAST_ROW], row_copies[MESSAGE_LABEL_ROW], wanted == MESSAGE_ROWS ? "" : " (not searched: no details screen)");
}
// The message id of a row that shows `text`: a row that already shows it, else the least recently used row that has room for it,
// rewritten in every copy. 0 when no row could be found or none has room (the rows' bytes differ by language).
static unsigned custom_message_id(const char *text) {
    ensure_rows();
    int pick = -1;
    size_t need = strlen(text);
    for (unsigned k = 0; k < MESSAGE_POOL_ROWS; k++) // a row that already shows the text
        if (row_copies[k] && !strcmp(row_text[k], text)) pick = (int)k;
    if (pick < 0) // else the least recently used row (a row never used counts as oldest)
        for (unsigned k = 0; k < MESSAGE_POOL_ROWS; k++)
            if (row_copies[k] && need <= row_length[k] && (pick < 0 || row_used[k] < row_used[(unsigned)pick])) pick = (int)k;
    if (pick < 0) return 0;
    unsigned k = (unsigned)pick;
    if (strcmp(row_text[k], text)) {
        for (unsigned i = 0; i < row_copies[k]; i++) message_text_write((uint8_t *)(uintptr_t)row_at[k][i], row_length[k], text);
        snprintf(row_text[k], sizeof row_text[k], "%s", text);
    }
    row_used[k] = ++row_clock;
    return message_text_row(k)->id;
}
// Reads one guest word. A hook so the synthetic fixture, which has no guest address space, can supply the dialog holder.
static uint64_t read_guest_word(uint64_t address) { return LD64(address); }
uint64_t (*rt_native_ui_read64)(uint64_t) = read_guest_word;
// A toast with the mod's own words. The game raises its red offline-refusal toast by id: the squad screen input
// handler calls f_7000928f20(manager, 0x241) at +7178b8 (manager = *(*(0x7001d54000 + 0xe40)), the same object that receives its
// dialogs) and the toast shows row 0x23e of table 98 of the message file. A mod's text goes into that row, in the table copy the
// game holds in guest memory (as for the failure window), the toast is requested the same way, and the row is put back after
// TOAST_HOLD_NS of real time. The request only queues the id on the manager; the text is read when the toast is shown, so the
// row must stay until then. Only one toast at a time; a text asked for meanwhile waits. If the row cannot be found the request
// is dropped. The clock is real time, not frames: the squad screen update calls the state hook only outside idle (state 0),
// so a frame count would stall after the first run; the idle hook ticks too.
enum { TOAST_ID = 0x241 };
static const uint64_t TOAST_HOLD_NS = 4000000000ull; // the toast stays up 2-3 s; 4 s keeps a margin
static uint64_t toast_until; // kern_now_ns() at which the row is put back; 0 = no toast showing
static void toast_restore(void) {
    unsigned length = row_length[MESSAGE_TOAST_ROW];
    for (unsigned i = 0; i < row_copies[MESSAGE_TOAST_ROW]; i++) // only a copy that still holds the add-on's text (the table may have moved)
        if (readable_writable(row_at[MESSAGE_TOAST_ROW][i], length + 1) && row_original_known[MESSAGE_TOAST_ROW] &&
            message_text_holds((const uint8_t *)(uintptr_t)row_at[MESSAGE_TOAST_ROW][i], row_original[MESSAGE_TOAST_ROW], length,
                               row_text[MESSAGE_TOAST_ROW]))
            message_text_restore((uint8_t *)(uintptr_t)row_at[MESSAGE_TOAST_ROW][i], row_original[MESSAGE_TOAST_ROW],
                                 row_length[MESSAGE_TOAST_ROW]);
    row_text[MESSAGE_TOAST_ROW][0] = 0;
}
// Puts the row back once the hold has passed. Needs no registration: a withdrawn owner still gets its row restored.
static int toast_expire(void) {
    if (!toast_until || (int64_t)(kern_now_ns() - toast_until) < 0) return 0;
    toast_until = 0;
    toast_restore();
    rt_log("native ui: toast row restored");
    return 1;
}
static void toast_tick(Cpu *c) {
    if (toast_until) { toast_expire(); return; }
    char text[MESSAGE_TOAST_BYTES + 1];
    if (!mod_native_ui_take_toast(text, sizeof text)) return;
    ensure_rows();
    unsigned k = MESSAGE_TOAST_ROW;
    if (!row_copies[k]) { rt_log("native ui: toast dropped: the toast row was not found"); return; }
    if (strlen(text) > row_length[k]) { rt_log("native ui: toast dropped: it is longer than the toast row"); return; }
    uint64_t holder = rt_native_ui_read64(0x7001d54000ull + 0xe40);
    uint64_t manager = holder ? rt_native_ui_read64(holder) : 0;
    if (!manager) { rt_log("native ui: toast dropped: no message manager"); return; }
    for (unsigned i = 0; i < row_copies[k]; i++) message_text_write((uint8_t *)(uintptr_t)row_at[k][i], row_length[k], text);
    snprintf(row_text[k], sizeof row_text[k], "%s", text);
    call(c, 0x928f20, 2, manager, TOAST_ID, 0);
    toast_until = kern_now_ns() + TOAST_HOLD_NS;
    rt_log("native ui: toast shown");
}
// The game's own busy window, the one it shows while it waits for the network's answer to its online request (f_700040f1dc on,
// f_700040f1ec off). Both are thin accessors: each loads the dialog holder (the guest word at 0x7001dc1410, the one the confirmation
// window's answer is read from) and tail-calls one of its methods, so the argument is not used; the holder is passed anyway. It is on
// while a Create or Join waits for the add-on's answer and off when the wait ends (the answer, the timeout, or the screen being left). An
// answer that is known at once (the handler refused, or finished) opens nothing: the wait lasts one frame, so the window would only flash.
// The slot behind the holder (+0x94b68) is one for the whole game: on does nothing when it is set, and off clears whatever is there, so a
// window the game opened would be closed by ours. On this screen it opens its own only in its own online states, which a card this route owns does not enter.
enum { BUSY_ON = 0x40f1dc, BUSY_OFF = 0x40f1ec };
static int busy_shown;
static void busy_set(Cpu *c, int on) {
    if (on == busy_shown) return;
    uint64_t holder = rt_native_ui_read64(DIALOG_HOLDER);
    if (holder) call(c, on ? BUSY_ON : BUSY_OFF, 1, holder, 0, 0);
    else rt_log("native ui: busy window not %s: no dialog holder", on ? "shown" : "hidden");
    busy_shown = holder ? on : 0;
    if (holder) rt_log("native ui: busy window %s", on ? "shown" : "hidden");
}
// The details screen's timer: the label is a row of the message table, borrowed the way the toast row is and put back when the screen closes; the
// countdown text is a pane the screen refreshes every frame from its own timer function, which the hook replaces: when the add-on sent a status text,
// the same calls the original makes to fill the pane (a variant holding the text, the pane found by name in the screen's layout, the pane's text setter)
// are made with that text. A label that cannot be written to the row (another language, a modified table, too long) leaves the label pane empty, so the
// add-on's countdown text does not sit beside the game's own label, which names a timer.
static int details_label_empty; // this open: the label pane is emptied every frame, after the screen filled it from the row
static void details_label_apply(const char *label) {
    details_label_empty = 0;
    // The in-squad screen has no countdown of its own to show: with no label from the add-on it gets the short "in squad" of the text
    // catalog, in the language of the game (it sits beside the game's own texts). It must fit the row, which keeps the byte length the
    // original has in that language (tests/coop_addon_text_test.py checks every language).
    if (!label[0] && details_mode == ONLINE_ADDON_MODE_IN_SQUAD) label = ui_text(UI_NATIVE_IN_SQUAD_LABEL);
    if (!label[0]) return;
    ensure_rows();
    unsigned k = MESSAGE_LABEL_ROW;
    const char *unset = !row_copies[k] ? "the timer label row was not found" : strlen(label) > row_length[k] ? "it is longer than the timer label row" : NULL;
    if (unset) {
        details_label_empty = 1;
        rt_log("native ui: Details label left empty: %s", unset);
        return;
    }
    for (unsigned i = 0; i < row_copies[k]; i++) message_text_write((uint8_t *)(uintptr_t)row_at[k][i], row_length[k], label);
    snprintf(row_text[k], sizeof row_text[k], "%s", label);
}
static void details_label_restore(void) {
    unsigned k = MESSAGE_LABEL_ROW;
    if (!row_text[k][0]) return;
    for (unsigned i = 0; i < row_copies[k]; i++)
        if (readable_writable(row_at[k][i], row_length[k] + 1))
            message_text_restore((uint8_t *)(uintptr_t)row_at[k][i], row_original[k], row_length[k]);
    row_text[k][0] = 0;
}
static _Alignas(16) uint8_t details_variant[0x80]; // the game's text variant (the original keeps it in a 0x48-byte stack frame)
// The Details view's two timer panes, as the game's own code names them: the countdown's name is the one the countdown refresh (main+0x715e84)
// passes to the pane lookup, the label's the one the text setup (main+0x715888) passes beside the timer label's message id.
enum { PANE_TIMER_LABEL = 0x17ca38f, PANE_COUNTDOWN = 0x1784196 };
static void details_pane_text(Cpu *c, uint64_t view, uint64_t name, const char *text) {
    uint64_t variant = (uint64_t)(uintptr_t)details_variant;
    call(c, 0x926058, 1, variant, 0, 0);                             // the variant, empty
    call(c, 0x9262cc, 2, variant, (uint64_t)(uintptr_t)text, 0);     // ... holding the text
    uint64_t pane = call(c, 0x55f16c, 2, view + 0x28, MAIN + name, 0); // the pane, found by name in the layout
    uint64_t setter = call(c, 0x915110, 1, pane, 0, 0);
    call(c, 0x9172a0, 2, setter, variant, 0);                        // the pane's text setter
    call(c, 0x926214, 1, variant, 0, 0);                             // the variant released
}
// The details screen's Start button. The game labels it "Start Game" (main table row 0x12f3) in the create and join modes,
// and "Return to Game" (row 0x1325) in the in-squad mode, as its text setup main+0x715888 picks by the screen's mode. Start
// starts the game only on the squad screen the load's online prompt opened (sim_online_load_squad): there it closes the
// squad screen and the load goes on into the field. Anywhere else, in the field, it only closes the screen, which is
// what the in-squad mode's Return to Game says, so that row goes on the button, in the language the game runs in, with
// the same calls the text setup makes: the message table, the button's pane by its name, the pane's message setter.
static _Alignas(16) uint8_t details_start_message[0x10]; // {table, row id}, as the text setup keeps it on its stack
enum { PANE_BUTTON_TEXT = 0x17b9feb, ROW_RETURN_TO_GAME = 0x1325 };
static void details_start_label(Cpu *c, uint64_t view) {
    if (details_mode == ONLINE_ADDON_MODE_IN_SQUAD || !readable_writable(view, 0x60)) return; // in squad: the game's own already
    uint64_t squad = atomic_load(&details_view);
    if (squad && squad == sim_online_load_squad()) {
        rt_log("native ui: Details Start keeps Start Game: the squad screen of the load's prompt");
        return;
    }
    uint64_t holder = rt_native_ui_read64(0x7001d55a10ull), manager = holder ? rt_native_ui_read64(holder) : 0;
    uint64_t table = manager ? call(c, 0x342d24, 2, manager, 0x100, 0) : 0;
    if (!table) { rt_log("native ui: Details Start keeps Start Game: no message table"); return; }
    memset(details_start_message, 0, sizeof details_start_message);
    memcpy(details_start_message, &table, 8);
    uint16_t row = ROW_RETURN_TO_GAME;
    memcpy(details_start_message + 8, &row, 2);
    uint64_t pane = call(c, 0x55f16c, 2, view + 0x48, MAIN + PANE_BUTTON_TEXT, 0); // the Start button, view+0x48
    uint64_t setter = call(c, 0x915110, 1, pane, 0, 0);
    call(c, 0x917160, 2, setter, (uint64_t)(uintptr_t)details_start_message, 0);
    rt_log("native ui: Details Start says Return to Game: the screen was opened in the field");
}
static void details_timer_apply(Cpu *c, uint64_t view) {
    ModNativeDetails d;
    mod_native_ui_details(&d);
    // The in-squad screen with no status from the add-on shows an empty countdown, not the screen's own 00:00:00.
    const char *status = d.status[0] ? d.status : details_mode == ONLINE_ADDON_MODE_IN_SQUAD ? "" : NULL;
    if ((!status && !details_label_empty) || !readable_writable(view, 0x30)) return;
    if (status) details_pane_text(c, view, PANE_COUNTDOWN, status);
    if (details_label_empty) details_pane_text(c, view, PANE_TIMER_LABEL, "");
}
// A session of the add-on is up (online_ext_on, the one writer: the add-on's online_ext_session) and the Online mode gives it the join card: the card
// asks for no passcode, it goes to the add-on at once and the details screen opens for the session the player is in.
static int session_card(void) {
    return online_ext_on() && route_is_coop() && card_route(MOD_NATIVE_PLAY_PRIVATE) == OWN_EXT && details_enabled();
}
#ifdef XCX_MOD_TESTING
int rt_native_ui_test_card_call(unsigned option, const char *text, unsigned wait, int in_squad) { return card_call(option, text, wait, in_squad); }
#endif
static int waiting_option = -1;
static uint64_t waiting_since; // kern_now_ns() when the wait began
static int local_failure; // the add-on refused: the wait ends as a failure at once, with no busy window
// Asks the add-on for a Create or Join (the card's handler, through card_call) and puts the view into the matching wait state. A 0 from the
// handler ends the wait as a failure through the same road as a bad passcode; a 1 was answered by card_call already; anything else is
// pending and the wait reads mod_native_ui_result(). Returns the handler's value.
static int start_card(Cpu *c, uint64_t view, unsigned option, const char *text, int in_squad) {
    unsigned wait = mod_native_ui_begin(); // a new wait, with a number: no answer or text is left over, and the earlier wait takes no more answers
    int r = card_call(option, text, wait, in_squad);
    local_failure = r == 0;
    waiting_option = (int)option;
    waiting_since = kern_now_ns();
    if (!local_failure && mod_native_ui_result() == MOD_NATIVE_PENDING) busy_set(c, 1);
    ST8(view + 0x94, option == MOD_NATIVE_CREATE_PRIVATE ? STATE_CREATE_WAIT : STATE_JOIN_WAIT);
    return r;
}
// The wait is over for this screen without the state hook having seen it end (the view was replaced or left, say when the game went back
// to the title): the wait is ended on the mod side, so no later report settles it, and the add-on is told to leave once when it had not
// answered, as at the timeout; the window the wait opened is closed if it is up. Keyed on the wait, not on the window: a wait with no
// dialog holder has no window and still ends. Called from the squad screen's own hooks only: the state hook when the view is in any
// other state than the wait's, and the idle hook, which runs only while the view is idle (state 0).
static void busy_abandon(Cpu *c) {
    if (waiting_option < 0 && !busy_shown) return;
    busy_set(c, 0); // does nothing when no window is up
    if (waiting_option < 0) return;
    int refused = local_failure; // the add-on refused it: it knows, so there is nothing to tell it
    waiting_option = -1;
    local_failure = 0;
    unsigned ended = mod_native_ui_end();
    rt_log("native ui: the wait is no longer on this screen; it is ended and its busy window is closed");
    const OnlineAddon *a = online_addon();
    if (!refused && ended == MOD_NATIVE_PENDING && a && a->leave) a->leave(), session_code_forget();
}
// The join passcode is asked with the recomp's own text entry (runtime/swkbd.h), not the game's keyboard, so no game memory is read or written for
// it. text_entry_run blocks its caller until the player answers, so it runs on a thread of its own and the game thread never waits: the view stays
// in state 0x12, which this hook owns, and each frame's state hook polls for the answer. While the entry is open the game reads no input
// (input_block) and the squad screen is still drawn behind it. The thread touches only `entry`; it publishes the answer with a release store of
// the phase, and only the game thread reads it, after an acquire load. One entry at a time: a new one is refused while the phase is OPEN, and an
// answer nobody polled (the screen went away meanwhile) is dropped when the next one opens.
enum { ENTRY_IDLE, ENTRY_OPEN, ENTRY_DONE };
enum { ENTRY_THREAD_STACK = 1 << 20 };
static struct { atomic_int phase; int confirmed; size_t units; uint16_t text[ONLINE_ADDON_PASSCODE_MAX + 1]; } entry; // one unit over the cap shows an answer over it
static void entry_main(void *arg) {
    (void)arg;
    static SwkbdRequest request; // one entry at a time: the phase stays OPEN until this returns
    memset(&request, 0, sizeof request);
    swkbd_utf8_to_utf16(menu_text(UI_NATIVE_JOIN_CODE_PROMPT), request.prompt, sizeof request.prompt / sizeof request.prompt[0] - 1); // the menu's language
    request.max_len = ONLINE_ADDON_PASSCODE_MAX;
    request.min_len = 1;
    request.game_presents = 1; // the squad screen keeps running behind the entry, and the overlay draws it in the game's own presents
    input_block(1);
    entry.confirmed = text_entry_run(&request, entry.text, sizeof entry.text / sizeof entry.text[0], &entry.units);
    input_block(0);
    atomic_store_explicit(&entry.phase, ENTRY_DONE, memory_order_release);
}
static uint64_t entry_view; // the squad screen view that asked
static void entry_start(uint64_t view) {
    if (atomic_load_explicit(&entry.phase, memory_order_acquire) == ENTRY_OPEN) { // an earlier entry is still on screen: its answer is not this one's
        ST8(view + 0x94, STATE_IDLE);
        rt_log("native ui: passcode entry not opened: one is already open");
        return;
    }
    atomic_store_explicit(&entry.phase, ENTRY_OPEN, memory_order_relaxed); // drops a finished answer nobody read
    if (!plat_thread_spawn(entry_main, NULL, "passcode-entry", ENTRY_THREAD_STACK)) {
        atomic_store_explicit(&entry.phase, ENTRY_IDLE, memory_order_relaxed);
        ST8(view + 0x94, STATE_IDLE);
        rt_log("native ui: passcode entry not opened: no thread");
        return;
    }
    entry_view = view;
    ST8(view + 0x94, STATE_PASSCODE_ENTRY);
    rt_log("native ui: passcode entry opened");
}
// The join ends as a failure without asking the add-on: the typed text cannot be a passcode, so the game's own "not found" window follows the same
// road as for any code that names no squad.
static void join_fails_locally(uint64_t view) {
    mod_native_ui_begin();
    local_failure = 1;
    waiting_option = MOD_NATIVE_PLAY_PRIVATE;
    waiting_since = kern_now_ns();
    ST8(view + 0x94, STATE_JOIN_WAIT);
}
static int entry_poll(Cpu *c, uint64_t view) {
    if (atomic_load_explicit(&entry.phase, memory_order_acquire) != ENTRY_DONE) return 1; // still open
    atomic_store_explicit(&entry.phase, ENTRY_IDLE, memory_order_relaxed);
    entry_view = 0;
    // A pasted code often carries a space or a line break at either end: those are not part of it.
    size_t first = 0, last = entry.confirmed ? entry.units : 0;
    while (first < last && (entry.text[first] == ' ' || entry.text[first] == '\t' || entry.text[first] == '\r' || entry.text[first] == '\n')) first++;
    while (last > first && (entry.text[last - 1] == ' ' || entry.text[last - 1] == '\t' || entry.text[last - 1] == '\r' || entry.text[last - 1] == '\n')) last--;
    if (first == last) { // cancelled or nothing typed: the squad screen is as it was, the add-on is not asked
        ST8(view + 0x94, STATE_IDLE);
        rt_log("native ui: passcode entry %s", entry.confirmed ? "gave nothing" : "cancelled");
        return 1;
    }
    char text[ONLINE_ADDON_PASSCODE_MAX + 2];
    int valid = last - first <= ONLINE_ADDON_PASSCODE_MAX;
    size_t n = valid ? last - first : 0;
    for (size_t i = 0; i < n; i++) {
        valid = valid && entry.text[first + i] < 0x80;
        text[i] = (char)entry.text[first + i];
    }
    text[n] = 0;
    if (!valid || !mod_native_ui_passcode_valid(text)) {
        join_fails_locally(view);
        rt_log("native ui: passcode entry gave %zu characters that cannot be a passcode; the join ends as not found", last - first);
        return 1;
    }
    ensure_rows();
    int r = start_card(c, view, MOD_NATIVE_PLAY_PRIVATE, text, 0);
    rt_log("native ui: passcode entered (%zu characters); the add-on was asked to join (%s)", n,
           r == 0 ? "refused, it will end as a failure" : r == 1 ? "answered at once" : "pending");
    return 1;
}
static int squad_state(Cpu *c) {
    uint64_t view = c->x[0];
    if (!readable_writable(view, 0xc8)) return 0;
    toast_tick(c);
    unsigned state = LD8(view + 0x94);
    // State 1 is the squad screen's exit flag: the start button sent the view there through state 0x11, so the details screen's fade-out is over.
    // The hooks of the details screen stand down now, not at the next squad screen build. (The update calls this hook for any state but 0.)
    if (state == 1 && view == atomic_load(&details_view)) atomic_store(&details_closing, 0);
    if (waiting_option < 0 || (state != STATE_CREATE_WAIT && state != STATE_JOIN_WAIT)) busy_abandon(c);
    if (state == STATE_CREATE_DIALOG || state == STATE_JOIN_DIALOG) {
        unsigned option = state == STATE_CREATE_DIALOG ? MOD_NATIVE_CREATE_PRIVATE : MOD_NATIVE_PLAY_PRIVATE;
        if (card_route(option) != OWN_EXT) return 0; // simulated online's dialog (or the game's): its own code answers it
        // The same two queries the original makes on the dialog (+716678, +716688): the global dialog holder is the
        // guest word at 0x7001dc1410. The first reports an answer (0 until answered), the second consumes it.
        uint64_t holder = rt_native_ui_read64(DIALOG_HOLDER);
        int32_t answer = (int32_t)call(c, 0x92a0d4, 1, holder, 0, 0);
        if (!answer) return 1; // still open
        call(c, 0x92a0a4, 1, holder, 0, 0);
        int in_squad = option == MOD_NATIVE_PLAY_PRIVATE && session_card(); // decided once, here: the join for a session already up, which asks no passcode
        if (answer == 1 && option == MOD_NATIVE_PLAY_PRIVATE && !in_squad && !online_kept_out(ONLINE_COOP)) { // Join: the passcode comes first (none is asked for a refusal)
            entry_start(view);
        } else if (answer == 1) { // Confirm (a join with a session already up: the add-on is asked with no text)
            ensure_rows(); // find the message rows now, before the mod answers (the first search can take a moment)
            int r = start_card(c, view, option, NULL, in_squad);
            rt_log("native ui: squad screen option %u confirmed in the game's dialog (%s)", option,
                   r == 0 ? "the add-on refused it, it will end as a failure" : r == 1 ? "answered at once" : "pending");
        } else if (answer == -1 || answer == 2) { // Cancel or Back
            ST8(view + 0x94, STATE_IDLE);
            rt_log("native ui: squad screen option %u dialog cancelled", option);
        }
        return 1;
    }
    if (state == STATE_PASSCODE_ENTRY && entry_view == view) return entry_poll(c, view);
    if ((state == STATE_CREATE_WAIT || state == STATE_JOIN_WAIT) && waiting_option >= 0) {
        unsigned result = local_failure ? MOD_NATIVE_FAILED : mod_native_ui_result();
        if (result == MOD_NATIVE_PENDING && kern_now_ns() - waiting_since < WAIT_NS) return 1;
        busy_set(c, 0); // the answer, a refusal or the timeout: the busy window goes first, as in the game's own flow
        // The wait ends here, whatever the answer: closing it first means no later report settles it or a retry. An answer that came in
        // between the read above and the close is the answer.
        unsigned ended = mod_native_ui_end();
        if (!local_failure) result = ended;
        int timed_out = result == MOD_NATIVE_PENDING;
        local_failure = 0;
        int create = waiting_option == MOD_NATIVE_CREATE_PRIVATE;
        waiting_option = -1;
        if (result == MOD_NATIVE_OK) {
            ST8(view + 0x94, STATE_IDLE);
            rt_log("native ui: %s reported ready", create ? "host" : "join");
            if (details_enabled()) details_show(c, view, create);
        } else { // reported failure, or no answer in time
            char text[MESSAGE_TEXT_BYTES + 1];
            mod_native_ui_message(text, sizeof text);
            unsigned id = text[0] ? custom_message_id(text) : 0;
            failure_message = id ? id : create ? 0 : MESSAGE_SQUAD_NOT_FOUND;
            ST8(view + 0x94, STATE_FAILED);
            rt_log("native ui: %s %s; showing the game's failure message", create ? "host" : "join",
                   result == MOD_NATIVE_FAILED ? "failed" : "did not answer");
            // The game now calls the attempt failed, so the add-on is told to drop it (leave), once; it must not go on to host a squad
            // that the game reported as failed. A refused or reported failure needs no such call: the add-on knows.
            const OnlineAddon *a = online_addon();
            if (timed_out && a && a->leave) a->leave(), session_code_forget();
        }
        return 1;
    }
    return 0;
}
// The message post inside state 0x17 (+716cb8) carries the id in the 16-bit field at +8 of its argument. When a failed
// Join is being shown, the id is replaced once; the call itself still runs.
// The argument is a local of the calling frame, so it is validated against the thread's own stack pointer (the memory
// query does not report guest thread stacks as writable).
static void squad_message(Cpu *c) {
    unsigned replacement = failure_message;
    failure_message = 0;
    uint64_t arg = c->x[1];
    if (!replacement) return;
    if (!arg || (arg & 1) || arg < c->sp || arg - c->sp > 0x1000) {
        rt_log("native ui: failure message post: argument %#llx is not in the caller's frame", (unsigned long long)arg);
        return;
    }
    unsigned id = LD16(arg + 8);
    rt_log("native ui: failure message post: id %#x replaced by %#x%s", id, replacement,
           id == MESSAGE_CREATE_FAILED ? "" : " (skipped: unexpected id)");
    if (id == MESSAGE_CREATE_FAILED) ST16(arg + 8, replacement);
}
// The connect entry's enabled check asks the story condition 0x2280 (+838324); only that question is answered, with yes, and only in
// Online mode Co-op or Hybrid (online_mode() is Simulated when no add-on registered). Every call to the game's flag reader comes
// through here, so the caller test goes first. It does not need a card: an add-on that serves only some cards still opens the entry.
static int story_hook(Cpu *c) {
    if (c->x[30] != MAIN + 0x8383e8 || c->x[0] != 0x2280 || c->x[1] != 0) return 0;
    if (!route_is_coop()) return 0;
    c->x[0] = 1;
    return 1;
}
int rt_native_ui_hook(unsigned id, Cpu *c) {
    if (id == HOOK_STORY) return story_hook(c);
    // A toast row the add-on rewrote is put back after its hold even once no card is its own (the Online mode changed since):
    // from the squad screen's own two calls, on its thread, which owns the toast state.
    if ((id == HOOK_SQUAD_IDLE && c->x[30] == MAIN + 0x71632c) || (id == HOOK_SQUAD_STATE && c->x[30] == MAIN + 0x71631c))
        toast_expire();
    // The route as last read (rt_native_ui_route_read): with no add-on card the game's own path costs this test (and the one above).
    if (!atomic_load_explicit(&cards_owned, memory_order_relaxed)) return 0;
    if (id == HOOK_ONLINE_READY) return session_hook(CHECK_READY, c);
    if (id == HOOK_DETAILS_ONLINE) return details_hook(id, c) || session_hook(CHECK_IN_SQUAD, c);
    if (id >= HOOK_DETAILS_ONLINE) return details_hook(id, c);
    uint64_t caller = c->x[30];
    switch (id) {
    case HOOK_ONLINE: // the connect state machine's state 14 online check
        if (caller == MAIN + 0x7174a4) { // Squad screen's input handler: yes for the two options with a mod action
            uint64_t view = c->x[19];
            if (!readable_writable(view, 0xc8) || !dialog_option(LD32(view + 0x90))) return 0;
            c->x[0] = 1;
            return 1;
        }
        if (caller != MAIN + 0x78b8e4) return 0;
        // In Hybrid the connect option stays simulated online's: its patch on this function (+4e3ae8, sim_logged_in) must run, so
        // this yes (which skips the function) is given only when simulated online does not own the connect option.
        if (online_owner(OPT_CONNECT) == OWN_SIM) return 0;
        c->x[0] = 1;
        return 1;
    case HOOK_FLAG: // the named flag the connect state machine's state 18 tests before building squad screen
        // Gated on an add-on owning a card (the flag above), not on online_owner(OPT_CONNECT): simulated online has no patch on this function or
        // its call site, so it does not depend on the check running, and when the flag already reads yes this answer changes nothing.
        if (caller != MAIN + 0x78bab4) return 0;
        atomic_store(&details_open, 0); // a new squad screen view is being built: no details screen belongs to it
        atomic_store(&details_closing, 0);
        if (details_enabled()) { // only the details screen leaves a status or a label behind: without it nothing else runs here
            mod_native_ui_details_screen(0);
            uint64_t manager = message_manager();
            if (manager) call(c, 0x928734, 2, manager, 0, 0); // an earlier start left status 1
            details_label_restore();
        }
        c->x[0] = 1;
        return 1;
    case HOOK_SQUAD_IDLE: // Squad screen's per-frame idle connection check
        if (caller != MAIN + 0x71632c) return 0; // the caller test first: 0xc8860 is the generic "online manager up?" query, any caller on any thread
        toast_tick(c); // the state hook is not called in idle (state 0), so the toast is driven from here too
        busy_abandon(c); // idle: no wait runs on this screen, so a busy window still up is left over
        c->x[0] = 1;
        return 1;
    case HOOK_SQUAD_INPUT:
        if (caller != MAIN + 0x716338) return 0;
        return squad_input(c);
    case HOOK_SQUAD_STATE:
        if (caller != MAIN + 0x71631c) return 0;
        return squad_state(c);
    case HOOK_SQUAD_MESSAGE:
        if (caller != MAIN + 0x716cb8) return 0;
        squad_message(c);
        return 0; // never answers: the original post runs with the (possibly replaced) id
    }
    return 0;
}
