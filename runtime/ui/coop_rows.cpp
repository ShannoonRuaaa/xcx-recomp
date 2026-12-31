// The co-op add-on's network rows (ui/coop_rows.h). Port and Address are typed in the host's text entry (swkbd.h), the
// one the game's names use. It blocks its caller until the player answers, so it runs on a thread of its own while the
// game keeps presenting, and the next layout takes the answer. The add-on reads the three settings when it makes or
// joins a room (coop_addon.c), so a change needs no restart. The address is shown as "Set" or "None" only: it is
// usually the player's own, and the menu gets streamed and screenshot.
#include <atomic>
#include <stdio.h>
#include <string.h>

#include "imgui.h"

#include "ui/coop_rows.h"
#include "ui/option_rows.h"

extern "C" {
#include "cfg.h"
#include "coop_addon.h"
#include "platform/platform.h"
#include "swkbd.h"
// host.h pulls in cpu.h, which is C only: the one function needed from it, as declared there.
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

enum { ROW_NONE, ROW_PORT, ROW_ADDRESS };
enum { ENTRY_IDLE, ENTRY_OPEN, ENTRY_DONE };
enum { PORT_CHARS = 5, ADDRESS_CHARS = 80, ENTRY_UNITS = ADDRESS_CHARS + 1 };
static const uint64_t BAD_NOTE_NS = 8000000000ull;

// One entry at a time. The thread writes `text`, `units` and `confirmed`, then publishes ENTRY_DONE.
static struct {
    std::atomic<int> phase;
    int row, confirmed;
    size_t units;
    uint16_t text[ENTRY_UNITS];
    SwkbdRequest request;
} entry;

static int bad_row;          // the row whose last typed text was not taken, and until when the line says so
static uint64_t bad_until;
static int bad_scroll;       // frames left in which the line is scrolled into view: its row can be the lowest one seen

static const char *row_key(int row) { return row == ROW_PORT ? "XCX_COOP_PORT" : "XCX_COOP_ADDRESS"; }

static void entry_main(void *) {
    entry.confirmed = text_entry_run(&entry.request, entry.text, ENTRY_UNITS, &entry.units);
    entry.phase.store(ENTRY_DONE, std::memory_order_release);
}

static void entry_open(int row) {
    if (entry.phase.load(std::memory_order_acquire) == ENTRY_OPEN) return;
    memset(&entry.request, 0, sizeof entry.request);
    entry.row = row;
    const UiTextId prompt = row == ROW_PORT ? UI_MENU_COOP_PORT_PROMPT : UI_MENU_COOP_ADDRESS_PROMPT;
    swkbd_utf8_to_utf16(menu_text(prompt), entry.request.prompt,
                        sizeof entry.request.prompt / sizeof *entry.request.prompt - 1);
    const char *now = cfg_get(row_key(row));   // only what the player set: OK on an unset port leaves it unset
    swkbd_utf8_to_utf16(now ? now : "", entry.request.initial, ADDRESS_CHARS);
    entry.request.max_len = row == ROW_PORT ? PORT_CHARS : ADDRESS_CHARS;
    entry.request.numeric = row == ROW_PORT ? 1 : SWKBD_ADDRESS;
    entry.request.game_presents = 1;
    bad_row = ROW_NONE;
    entry.phase.store(ENTRY_OPEN, std::memory_order_release);
    if (!plat_thread_spawn(entry_main, NULL, "coop-entry", 1 << 20)) {
        entry.phase.store(ENTRY_IDLE, std::memory_order_release);
        rt_log("menu: co-op: the text entry could not be opened: no thread");
    }
}

// The answer of an entry that ended: saved when it is a port or an address, or the unset value.
static void entry_take(void) {
    if (entry.phase.load(std::memory_order_acquire) != ENTRY_DONE) return;
    entry.phase.store(ENTRY_IDLE, std::memory_order_relaxed);
    const char *key = row_key(entry.row), *what = entry.row == ROW_PORT ? "port" : "address";
    opt_focus_key(key);   // the cursor back on the row the entry came from
    if (!entry.confirmed) return;
    char typed[ENTRY_UNITS * 3], value[ADDRESS_CHARS * 2];
    swkbd_utf16_to_utf8(entry.text, entry.units, typed, sizeof typed);
    const int ok = entry.row == ROW_PORT ? coop_addon_port_typed(typed, value)
                                         : coop_addon_address_typed(typed, value, sizeof value);
    if (!ok) {
        bad_row = entry.row;
        bad_until = plat_now_ns() + BAD_NOTE_NS;
        bad_scroll = 3;
        rt_log("menu: co-op: %s not saved: not one", what);   // never the text: a mistyped address is often the player's
        return;
    }
    if (*value) cfg_set(key, value);
    else cfg_reset(&key, 1);
    opt_save_soon();
    rt_log("menu: co-op: %s %s", what, *value ? "saved" : "cleared");
}

bool coop_rows_waiting(void) { return entry.phase.load(std::memory_order_acquire) == ENTRY_OPEN; }

// The port as the row shows it: the one the next room would take, "Any" for any free one.
static const char *port_value(void) {
    static char port[8];
    const unsigned next = coop_addon_next_port();
    if (!next) return menu_text(UI_MENU_COOP_PORT_ANY);
    snprintf(port, sizeof port, "%u", next);
    return port;
}

// Under the row whose last typed text was not taken, for a few seconds.
static void bad_note(int row) {
    if (bad_row != row || plat_now_ns() >= bad_until) return;
    opt_text(row == ROW_PORT ? UI_MENU_COOP_PORT_BAD : UI_MENU_COOP_ADDRESS_BAD, true);
    if (bad_scroll) bad_scroll--, ImGui::SetScrollHereY(1.0f);
}

void coop_rows_draw(UiTextId off) {
    entry_take();
    const bool grayed = off != UI_TEXT_COUNT;
    if (grayed) opt_disable_next(off);
    opt_toggle("XCX_COOP_NETWORK", UI_MENU_COOP_NETWORK, UI_MENU_COOP_NETWORK_DESC);
    if (grayed) opt_disable_next(off);
    if (opt_button("XCX_COOP_PORT", UI_MENU_COOP_PORT, UI_MENU_COOP_PORT_DESC, port_value())) entry_open(ROW_PORT);
    bad_note(ROW_PORT);
    if (grayed) opt_disable_next(off);
    const char *address = cfg_get("XCX_COOP_ADDRESS");
    opt_hint_next(UI_MENU_COOP_ADDRESS_WHEN);
    if (opt_button("XCX_COOP_ADDRESS", UI_MENU_COOP_ADDRESS, UI_MENU_COOP_ADDRESS_DESC,
                   menu_text(address && *address ? UI_MENU_COOP_ADDRESS_SET : UI_MENU_COOP_ADDRESS_NONE)))
        entry_open(ROW_ADDRESS);
    bad_note(ROW_ADDRESS);
}
