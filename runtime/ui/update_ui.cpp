// In-game updates, the screens: ui/update_ui.h says what each piece is. The data comes from runtime/update_check.c as
// snapshots (upd_status); the notes are drawn by ui/notes_md.cpp.
#include "ui/update_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include "imgui_internal.h"   // NavCursorVisible
#include "ui/menu.h"
#include "ui/menu_look.h"
#include "ui/notes_md.h"
#include "ui/option_rows.h"

extern "C" {
#include "cfg.h"
#include "coop_couch.h"
#include "platform/platform.h"
#include "qr_code.h"
#include "romfs_mods.h"
#include "ui_text.h"
#include "update_check.h"
#include "update_get.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace {

constexpr ImU32 kMint = IM_COL32(96, 214, 150, 255);    // a newer release (the mock-ups' "0.2.1 · 143 MB")
constexpr ImU32 kAmber = IM_COL32(240, 178, 70, 255);   // a release marked critical
constexpr ImU32 kDim = IM_COL32(159, 176, 191, 255);    // today's version text in the title strip
constexpr const char *kReleases = "https://github.com/" UPD_REPO "/releases/tag/";
// The title card's time on screen, from its first drawn frame: 12 s and 720 drawn frames, whichever ends later. A title
// screen that stutters while it loads (shaders compiling) draws few frames in those seconds, and the card stays
// until it has really been seen.
constexpr float kCardSecs = 12.0f;
constexpr int kCardFrames = 720;
// After the title screen's files are read, the card waits this long: the scene behind it is still loading, and the
// check (a local list in tests) can be done before anything shows.
constexpr uint64_t kCardDelayMs = 4000;
constexpr uint64_t kCardLookMs = 90000;                 // after the title shows, how long the card waits for the check

bool g_window;               // the update window is up
bool g_status;               // the status window is up (nothing newer: up to date, the last failure, or off)
bool g_status_new;           // it opens this frame: Check now takes the cursor
bool g_window_new;           // it opens this frame: its first button takes the cursor
bool g_window_back;          // it offers going back (nothing newer), as last drawn
bool g_notes_top;            // the notes start at the top again (each opening)
bool g_menu_was_open;
int g_title_seen = -1;       // at the title screen (not a menu Load) as last seen
uint64_t g_title_at_ms;      // when the title screen showed (0: not at the title)
uint64_t g_next_look_ms;     // the card's next look at the snapshot while it waits for the check
bool g_card_done;            // this title visit's card was decided (shown, or nothing to show)
uint64_t g_card_at_ms;       // when the card was decided (0: not up)
uint64_t g_card_drawn_ms;    // its first drawn frame (0: not drawn yet); its time on screen counts from here
int g_card_frames;           // frames it was drawn in
char g_card_version[32], g_card_name[96];
bool g_card_critical;
bool g_card_ready;           // the card says the background build is done (not that a release is out)
bool g_card_name_checked;    // the release title's glyphs were looked for in the font (it is dropped when any is missing)
// The last in-game update that did not finish (update/result.json), read once per opening of the window
bool g_last_read, g_last_failed;
char g_last_v[32], g_last_err[64];
int g_last_exit;
// The cursor after the download's state changes: Cancel while it runs, else Release page again (never Restart: a
// stray A must not restart the game). -1: nothing to move.
int g_upg_busy_seen = -1;
// Restart and update was pressed once in the world: the next press restarts (anything since the last save is lost, as
// F1's Restart says); any other choice, or the window closing, takes it back. At the title screen one press restarts.
bool g_restart_armed;
bool g_rollback_armed;       // Go back, the same way: a second press in the world
enum { FOCUS_NONE, FOCUS_CANCEL, FOCUS_PAGE } g_focus;
// Release page where no browser can show (release_page): the address and its QR code stand in the notes' place
bool g_page;
char g_page_url[160];
QrCode g_page_qr;
// What's new: the installed version's notes, once at the title screen after an update, or from F1 (a button
// in the update and status windows, the plate under RecompLauncher)
bool g_wn;                   // the What's new window is up
bool g_wn_new;               // it opens this frame: g_wn_cursor's item takes the cursor, the notes start at the top
bool g_wn_ours;              // the title screen opened the window by itself: F1 is open for the input's sake but not drawn
                             // (menu.cpp upd_ui_alone), and closing the window closes F1 too
bool g_wn_want_menu;         // the title screen wants F1 open for the window (menu.cpp upd_ui_take_open)
bool g_wn_want_close;        // the window closed and F1 was opened for it (menu.cpp upd_ui_take_close)
char g_wn_try[64];           // Try it: the setting whose row F1 goes to (menu.cpp upd_ui_take_try)
bool g_wn_try_ok[UPD_WN_HIGHLIGHTS];   // the highlight's setting is one of this build's: it gets Try it (the release only
                                       // checks a key's shape; a key renamed or removed since gets a card without it)
char g_wn_text[UPD_WN_HIGHLIGHTS][640];   // each highlight's line as plain text (notes_md_plain), made when it opens
bool g_wn_armed;             // A, Enter and Space were all up for 0.4 s since it opened: a player tapping A through the
                             // title screen after an update never fires Try it or the Credits link by accident
double g_wn_up_since = -1;   // ImGui time those keys have been up since (-1: one is down)
bool g_wn_credits;           // the Credits link was chosen: F1 shows its Credits tab (menu.cpp upd_ui_take_credits)
constexpr int kFirstTry = -1, kCreditsLink = -2;   // where the cursor starts, besides a highlight's number
int g_wn_cursor = kFirstTry;
// The way back after Try it or the Credits link: F1's next B opens What's new again, once, where it was left. Another
// tab, or F1 closing, drops it.
struct {
    bool on, ours;           // ours: it was the title screen's own window, and is again
    int cursor;              // the highlight, or kCreditsLink
    int tab;                 // the tab F1 came to rest on (-1: still on its way to the row)
    int still;               // frames F1 has stood still on its way, or has shown another tab since
} g_wn_back;

// The snapshot when a newer release is out and not skipped, else NULL. st keeps the snapshot's storage.
// The snapshot of this frame: upd_status once per overlay frame (upd_ui_tick starts a new one), whoever asks first.
UpdStatus g_st;
bool g_st_fresh;
const UpdStatus &frame_status(void) {
    if (!g_st_fresh) g_st = upd_status(), g_st_fresh = true;
    return g_st;
}

const UpdRelease *newest(UpdStatus &st) {
    st = frame_status();
    return st.state == UPD_AVAILABLE && st.count > 0 && st.newer ? &st.newer[0] : nullptr;
}

void open_window(const char *why) {
    if (g_window || g_wn) return;
    g_status = false;
    g_window = g_window_new = g_notes_top = true;
    g_page = false;
    g_last_read = false;
    g_upg_busy_seen = -1;
    g_restart_armed = g_rollback_armed = false;
    rt_log("update: window opened (%s)", why);
}

void open_status(const char *why) {
    if (g_window || g_status || g_wn) return;
    g_status = g_status_new = true;
    rt_log("update: status window opened (%s)", why);
}

void open_whats_new(const char *why, bool ours, int cursor = kFirstTry) {
    if (g_wn || !upd_whats_new()) return;
    g_wn_back.on = false;
    g_wn_cursor = cursor;
    g_window = g_status = false;
    g_wn = g_wn_new = true;
    const UpdWhatsNew *wn = upd_whats_new();
    for (int i = 0; i < wn->highlight_count; i++) {
        g_wn_try_ok[i] = wn->highlight[i].setting[0] && cfg_known(wn->highlight[i].setting);
        notes_md_plain(wn->highlight[i].text, g_wn_text[i], sizeof g_wn_text[i]);
        if (wn->highlight[i].setting[0] && !g_wn_try_ok[i])
            rt_log("update: what's new: %s names no setting of this build (%s): no Try it", wn->highlight[i].title,
                   wn->highlight[i].setting);
    }
    g_wn_armed = false;
    g_wn_up_since = -1;
    g_wn_ours = ours;
    upd_whats_new_seen();   // shown once: the record is written now, whatever the player does next
    rt_log("update: what's new %s opened (%s)", upd_whats_new()->version, why);
}

void close_whats_new(const char *why) {
    if (!g_wn) return;
    g_wn = false;
    if (g_wn_ours) g_wn_want_close = true;
    g_wn_ours = false;
    rt_log("update: what's new closed (%s)", why);
}

// The release's download for this system: its size for the window's New row (0 when the release has none).
uint64_t asset_size(const UpdRelease *r) {
    for (int i = 0; i < r->asset_count; i++) {
        const char *n = r->assets[i].name;
#ifdef _WIN32
        if (strstr(n, "windows") && strstr(n, ".zip")) return r->assets[i].size;
#else
        if (strstr(n, ".AppImage")) return r->assets[i].size;
#endif
    }
    return 0;
}

// The notes of every release since the installed one, as one Markdown text: the newest's, then under "Also
// since your version" each older one's under its version.
std::string notes_of(const UpdStatus &st) {
    std::string md;
    for (int i = 0; i < st.count; i++) {
        const UpdRelease &r = st.newer[i];
        if (i == 1) md += "\n\n## " + std::string(menu_text(UI_UPD_ALSO_SINCE)) + "\n\n";
        if (i >= 1) md += "#### " + std::string(r.version) + (r.name[0] && strcmp(r.name, r.tag) && strcmp(r.name, r.version) ? std::string(" · ") + r.name : "") + "\n";
        md += r.notes && *r.notes ? r.notes : menu_text(UI_UPD_NO_NOTES);
        md += "\n\n";
    }
    return md;
}

void hint(ImDrawList *dl, float &x, float cy, const char *cap, bool round, UiTextId word, float scale) {
    x += look::cap(dl, x, cy, cap, scale, round) + roundf(6 * scale);
    const char *t = menu_text(word);
    dl->AddText(ImVec2(x, roundf(cy - ImGui::GetFontSize() * 0.5f)), look::kText, t);
    x += ImGui::CalcTextSize(t).x + roundf(22 * scale);
}

// The hint for scrolling a window's notes (notes_scroll): the right stick, or Page Up and Page Down.
float scroll_hint_width(bool pad, float scale) {
    const float g6 = roundf(6 * scale), word = ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SCROLL)).x + roundf(22 * scale);
    if (pad) return look::stick_cap_width("R", scale) + g6 + word;
    return look::cap_width("PgUp", scale, false) + g6 + look::cap_width("PgDn", scale, false) + g6 + word;
}
void scroll_hint(ImDrawList *dl, float &x, float cy, bool pad, float scale) {
    if (!pad) {
        x += look::cap(dl, x, cy, "PgUp", scale, false) + roundf(6 * scale);
        hint(dl, x, cy, "PgDn", false, UI_UPD_HINT_SCROLL, scale);
        return;
    }
    const float end = x + scroll_hint_width(pad, scale);
    x += look::stick_cap(dl, x, cy, "R", scale) + roundf(6 * scale);
    dl->AddText(ImVec2(x, roundf(cy - ImGui::GetFontSize() * 0.5f)), look::kText, menu_text(UI_UPD_HINT_SCROLL));
    x = end;
}

// Scrolls the current child, a window's notes of height h: the right stick smoothly, faster the further it is pushed
// (up to 28 lines a second), Page Up and Page Down by most of a page. The wheel is ImGui's own.
void notes_scroll(float h) {
    const float up = ImGui::GetKeyData(ImGuiKey_GamepadRStickUp)->AnalogValue;
    const float down = ImGui::GetKeyData(ImGuiKey_GamepadRStickDown)->AnalogValue;
    static float part;   // the part of a pixel left over: ImGui scrolls by whole ones, and a slow push would not move
    if (up > 0 || down > 0) {
        part += (down * down - up * up) * 28 * ImGui::GetFontSize() * fminf(ImGui::GetIO().DeltaTime, 0.1f);
        const float px = truncf(part);
        part -= px;
        if (px != 0) ImGui::SetScrollY(fmaxf(ImGui::GetScrollY() + px, 0));
    } else {
        part = 0;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) ImGui::SetScrollY(ImGui::GetScrollY() + h * 0.8f);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) ImGui::SetScrollY(ImGui::GetScrollY() - h * 0.8f);
}

void skip(const UpdRelease *r) {
    rt_log("update: %s skipped", r->tag);
    upd_skip(r->tag);
    upg_skipped();   // its download or ready package goes too: nothing installs at quit
    g_window = false;
}

void page_url(const UpdRelease *r, char *out, size_t n) { snprintf(out, n, "%s%s", kReleases, r->tag); }

// Steam's game mode: the session is gamescope, which draws one program at a time. xdg-open reports success there and
// usually shows nothing. Not SteamDeck=1: Steam sets that for a game started in desktop mode too, where the browser
// does show. gamescope sets the variable itself, so a game run in a gamescope window on a desktop gets the address too.
// Asked on every system, so the Windows build under Proton is covered when Proton passes the variable on.
bool game_mode(void) {
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    return desktop && strstr(desktop, "gamescope");
}

// The browser, or in game mode the address in the window itself. The address shows as well when the opener itself cannot
// start (Linux without xdg-open); a browser that fails later is not noticed, since plat_open_url does not wait for it.
void release_page(const UpdRelease *r) {
    char url[sizeof g_page_url];
    page_url(r, url, sizeof url);
    const bool shown_here = game_mode();
    if (!shown_here && plat_open_url(url)) {
        rt_log("update: release page %s", url);
        return;
    }
    snprintf(g_page_url, sizeof g_page_url, "%s", url);
    qr_encode(&g_page_qr, url);
    g_page = true;
    rt_log("update: release page %s: %s; its address shows in the window", url,
           shown_here ? "game mode shows no browser" : "could not start the browser");
}

void close_page(void) {
    g_page = false;   // the notes come back where they were scrolled to
    rt_log("update: release page address closed");
}

}   // namespace

// ---- the title screen: the day's check and the card

void upd_ui_tick(bool menu_open) {
    g_st_fresh = false;   // a new frame: the next question reads a new snapshot
    // At the title screen, but not during the F1 menu's Load, which sets the title bit too until the world is read again
    // (romfs_mods_load_started): a Load is no visit to the title screen. Not romfs_game_in_world: the title screen's
    // own scene reads world files and counts as in the world.
    int title = romfs_mods_at_title() && !romfs_mods_menu_loading();
    uint64_t now = plat_now_ms();
    if (title != g_title_seen) {
        g_title_seen = title;
        if (title) {   // the title shows (at boot, after Return to Title): the check runs here if it is due
            g_title_at_ms = now, g_next_look_ms = now + kCardDelayMs, g_card_done = false;
            upd_title_screen();
            // the update folder is looked at once per run (a package ready from an earlier run, and the one an
            // update just installed, which goes on a thread of its own; update_get.c)
            upg_scan();
        } else {       // into the world: no update card there (only the build's own ready card, below, when the player
                       // kept the build going in the world)
            g_title_at_ms = 0, g_card_at_ms = 0, g_card_done = true;
            g_wn_want_menu = false;   // What's new waits for the next title screen
        }
    }
    // the background build: by itself at the title screen, in the world only when the player asked (update_get.c)
    upg_stage_tick(title == 1);
    char built[32];
    // done: a card says so (F1 open: the window does). It waits while What's new is up or about to open at the title
    // screen, so neither takes the other's place
    const bool wn_first = g_wn || (title && !g_card_done && upd_whats_new_due());
    if (!wn_first && upg_stage_take_done(built, sizeof built) && !menu_open) {
        snprintf(g_card_version, sizeof g_card_version, "%s", built);
        g_card_name[0] = 0;
        g_card_critical = false;
        g_card_ready = g_card_name_checked = true;
        g_card_at_ms = now;
        g_card_drawn_ms = 0, g_card_frames = 0;
        rt_log("update: card: %s is built", built);
    }
    // F1 while the card is up: it opens the update window (not when What's new asked for F1: that window opens below)
    if (menu_open && !g_menu_was_open && g_card_at_ms && !g_wn_want_menu) {
        g_card_at_ms = 0;
        open_window("from the title card");
    }
    if (!menu_open && g_menu_was_open) {
        g_window = g_status = false;
        if (g_wn) rt_log("update: what's new closed (menu closed)");
        g_wn = g_wn_ours = g_wn_back.on = false;
        g_wn_try[0] = 0;          // a Try it chosen the frame F1 closed: dropped, never carried to the next open
    }
    if (menu_open && !g_menu_was_open && g_wn_want_menu) {   // F1 opened for What's new
        g_wn_want_menu = false;
        open_whats_new("title screen", true);
    }
    g_menu_was_open = menu_open;
    bool card_over = g_card_drawn_ms && now - g_card_drawn_ms > (uint64_t)(kCardSecs * 1000) && g_card_frames >= kCardFrames;
    if (g_card_at_ms && card_over) g_card_at_ms = 0;
    if (!title || g_card_done || menu_open || now < g_next_look_ms) return;
    g_next_look_ms = now + 500;
    // What's new comes first: the first start on a new version opens F1 with it (menu.cpp upd_ui_take_open); the card
    // waits until it has been seen
    if (upd_whats_new_due()) {
        if (!g_wn_want_menu) rt_log("update: what's new due at the title screen");
        g_wn_want_menu = true;
        return;
    }
    UpdStatus st;
    const UpdRelease *r = newest(st);
    if (r) {
        g_card_done = true;
        if (g_card_at_ms && g_card_ready) {   // the ready card is up (it waited for What's new): it stays, and says more
            if (!strcmp(g_card_version, r->version)) upd_card_shown(r->tag);
            return;
        }
        if (!upd_card_due(r->tag)) return;   // once per release
        upd_card_shown(r->tag);
        snprintf(g_card_version, sizeof g_card_version, "%s", r->version);
        // the release's title as the card's second line when it says more than the version ("Faster area loads")
        bool says_more = r->name[0] && !strstr(r->name, r->version);
        snprintf(g_card_name, sizeof g_card_name, "%s", says_more ? r->name : "");
        g_card_critical = st.critical != nullptr;   // any release since the installed one
        g_card_ready = g_card_name_checked = false;
        g_card_at_ms = now;
        g_card_drawn_ms = 0, g_card_frames = 0;
        rt_log("update: title card for %s", r->tag);
    } else if (st.state == UPD_OFF || st.state == UPD_LAUNCHER || now - g_title_at_ms > kCardLookMs) {
        g_card_done = true;   // nothing to say this visit (a check still running past the wait shows in F1 only)
    }
}

bool upd_ui_live(void) { return g_card_at_ms != 0; }

// The card in the notice look of the mod toasts: panel (6, 12,
// 26) at 232, flush left, slanted right end, top 33 px per 720 lines; sliding in, fading out. A framed up arrow, the
// version line, the release's title (or "Important fix"), and "Press F1 to see what's new" (on a pad, Minus and Plus,
// the pad's way into the menu: docs/controls.md); the kind label at the top right in mint (amber when a release since
// the installed one is marked critical). In the game's language: it is drawn over the game (ui_text).
void upd_ui_card(ImDrawList *dl, float X, float Y, float H, bool pad) {
    if (!g_card_at_ms) return;
    if (!g_card_drawn_ms) g_card_drawn_ms = plat_now_ms();
    g_card_frames++;
    // its age on screen: the time, or the frames drawn when fewer (kCardFrames), so it slides and fades in view
    const float secs = (float)(plat_now_ms() - g_card_drawn_ms) / 1000.0f;
    const float s = fminf(secs, kCardSecs * (float)g_card_frames / (float)kCardFrames);
    if (s < 0 || s > kCardSecs) return;
    const float u = H / 720.0f, scale = H / 1080.0f;
    ImFont *f = ImGui::GetFont();
    if (!g_card_name_checked) {   // the release's title is GitHub's text, in any script: shown only when the font has
        g_card_name_checked = true;   // every glyph (the atlas holds our own card text in the game's language only)
        for (const char *c = g_card_name; *c;) {
            unsigned int cp = 0;
            c += ImTextCharFromUtf8(&cp, c, NULL);
            if (cp > 0xFFFF || !f->FindGlyphNoFallback((ImWchar)cp)) {
                rt_log("update: the release title has characters the font lacks; the card leaves it out");
                g_card_name[0] = 0;
                break;
            }
        }
    }
    auto width = [&](float sz, const char *t, const char *e = nullptr) { return f->CalcTextSizeA(sz * u, FLT_MAX, 0, t, e).x; };
    const ImU32 accent = g_card_critical ? kAmber : kMint;
    char title[128];
    snprintf(title, sizeof title, ui_text(g_card_ready ? UI_UPD_CARD_READY : UI_UPD_CARD_TITLE), g_card_version);
    const char *line2 = g_card_ready ? ui_text(UI_UPD_CARD_READY_LINE) : g_card_critical ? ui_text(UI_UPD_CARD_IMPORTANT) : g_card_name;
    const char *press = ui_text(g_card_ready ? UI_UPD_CARD_READY_PRESS : UI_UPD_CARD_PRESS), *mark = strstr(press, "%s");
    const char *kind = ui_text(UI_UPD_CARD_KIND);
    const float capgap = roundf(3 * scale);
    const float capw = pad ? look::cap_width("-", scale, true) + capgap + look::cap_width("+", scale, true)
                           : look::cap_width("F1", scale, false);
    const float pressw = mark ? width(12, press, mark) + 5 * u + capw + 5 * u + width(12, mark + 2) : width(12, press);
    const float icon = 44 * u, tx = 16 * u + icon + 16 * u;
    const float body = fmaxf(fmaxf(width(16, title) + 18 * u + width(11, kind), width(13, line2)), pressw);
    const float w = fmaxf(320 * u, tx + body + 20 * u);
    const float h = (*line2 ? 76 : 58) * u, sl = 20 * u;
    const float slide = s < 0.25f ? 1 - s / 0.25f : 0, al = s > kCardSecs - 0.5f ? (kCardSecs - s) / 0.5f : 1.0f;
    const float x0 = X - slide * (w + sl), y0 = Y + 33 * u;
    auto fade = [&](ImU32 c) { return (c & ~IM_COL32_A_MASK) | ((ImU32)(((c >> IM_COL32_A_SHIFT) & 0xFF) * al) << IM_COL32_A_SHIFT); };
    const ImVec2 q[4] = {{x0, y0}, {x0 + w + sl, y0}, {x0 + w, y0 + h}, {x0, y0 + h}};
    dl->AddConvexPolyFilled(q, 4, IM_COL32(6, 12, 26, (int)(232 * al)));
    // the icon: a square frame with an up arrow
    const ImVec2 ia(x0 + 16 * u, y0 + (h - icon) * 0.5f), ib(ia.x + icon, ia.y + icon);
    dl->AddRect(ia, ib, fade(IM_COL32(126, 219, 229, 140)), 0, 0, fmaxf(u, 1.0f));
    const float cx = (ia.x + ib.x) * 0.5f, t = fmaxf(2 * u, 1.5f);
    dl->AddLine(ImVec2(cx, ia.y + icon * 0.24f), ImVec2(cx, ia.y + icon * 0.78f), fade(accent), t);
    dl->AddLine(ImVec2(cx - icon * 0.18f, ia.y + icon * 0.42f), ImVec2(cx, ia.y + icon * 0.24f), fade(accent), t);
    dl->AddLine(ImVec2(cx + icon * 0.18f, ia.y + icon * 0.42f), ImVec2(cx, ia.y + icon * 0.24f), fade(accent), t);
    float y = y0 + 9 * u;
    dl->AddText(f, 16 * u, ImVec2(x0 + tx, y), fade(IM_COL32(232, 246, 255, 255)), title);
    dl->AddText(f, 11 * u, ImVec2(x0 + w - 4 * u - width(11, kind), y0 + 9 * u), fade(accent), kind);
    y += 22 * u;
    if (*line2) {
        dl->AddText(f, 13 * u, ImVec2(x0 + tx, y), fade(g_card_critical ? kAmber : IM_COL32(200, 212, 224, 255)), line2);
        y += 20 * u;
    }
    const ImU32 dim = fade(IM_COL32(170, 182, 200, 255));
    float x = x0 + tx;
    if (mark) {
        dl->AddText(f, 12 * u, ImVec2(x, y), dim, press, mark);
        x += width(12, press, mark) + 5 * u;
        if (al > 0.5f && pad) {
            float cx = x + look::cap(dl, x, y + 8 * u, "-", scale, true) + capgap;
            look::cap(dl, cx, y + 8 * u, "+", scale, true);
        } else if (al > 0.5f) {
            look::cap(dl, x, y + 8 * u, "F1", scale, false);
        }
        x += capw + 5 * u;
        dl->AddText(f, 12 * u, ImVec2(x, y), dim, mark + 2);
    } else {
        dl->AddText(f, 12 * u, ImVec2(x, y), dim, press);
    }
}

// ---- the F1 menu: the plate, its hint and keys

bool upd_ui_see(char *out, size_t n) {
    UpdStatus st;
    const UpdRelease *r = newest(st);
    if (!r) return false;
    snprintf(out, n, menu_text(UI_UPD_HINT_SEE), r->version);
    return true;
}

// The last update kept the version it replaced, and nothing newer is out: the plate and the window offer going back.
static bool kept_only(char *kept, size_t n) {
    UpdStatus st;
    // nor with the check off: whether something newer is out is not known then (the status window says it is off)
    if (newest(st) || st.state == UPD_LAUNCHER || st.state == UPD_OFF) return false;
    return upg_rollback_offered(kept, n);
}

// The plate's action: the update window while a release is out; else under RecompLauncher the installed notes (What's
// new); else the update window again while an older version is kept (Go back); else the status window (how the check
// stands).
static void plate_open(const char *why) {
    UpdStatus st;
    char kept[32];
    if (newest(st)) open_window(why);
    else if (st.state == UPD_LAUNCHER) open_whats_new(why, false);
    else if (kept_only(kept, sizeof kept)) open_window(why);
    else open_status(why);
}

void upd_ui_keys(bool typing) {
    if (g_window || g_status || g_wn || coop_couch_guest()) return;   // the split screen's first game has the windows
    const bool u = !typing && !ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_U, false);
    if (!u && !ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) return;
    plate_open(u ? "U" : "Y");
}

// The plate's texts: the installed version, then what is new. Under RecompLauncher the full version text (menu.cpp
// menu_version: the build hash and the game version support asks for), then RecompLauncher. With nothing newer the kept
// version when there is one, else the full version text alone (what is ""), quiet: it opens the status window. opens:
// the plate is a button with a key cap (plate_open); live: a newer release or a kept version (bright text, the dot), which
// always opens. Under RecompLauncher the plate opens the installed version's notes (What's new) when the install has
// them: opens without live.
static void plate_texts(const char *version, char *have, size_t hn, char *what, size_t wn, bool *live, bool *critical,
                        bool *opens) {
    UpdStatus st;
    const UpdRelease *r = newest(st);
    *live = *critical = *opens = false;
    if (st.state == UPD_LAUNCHER) {
        snprintf(have, hn, "%s", version);
        snprintf(what, wn, "%s", coop_couch_guest() ? "" : menu_text(UI_UPD_LAUNCHER));
        *opens = upd_whats_new() != nullptr;
        return;
    }
    char kept[32];
    if (!r && kept_only(kept, sizeof kept)) {   // "0.2.1 · 0.2.0 kept": the window offers going back
        upd_installed(have, hn);
        snprintf(what, wn, menu_text(UI_UPD_PLATE_KEPT), kept);
        *live = *opens = true;
        return;
    }
    if (!r) {
        snprintf(have, hn, "%s", version);
        what[0] = 0;
        return;
    }
    upd_installed(have, hn);
    *critical = st.critical != nullptr;
    snprintf(what, wn, menu_text(*critical ? UI_UPD_PLATE_IMPORTANT : UI_UPD_PLATE_AVAILABLE), r->version);
    *live = *opens = true;
}

void upd_ui_plate_game(const char *version, float right, float cy, float fs, float scale, bool pad) {
    char have[128], what[128];
    bool live, critical, opens;
    plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical, &opens);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    const char *cap = pad ? "Y" : "U";
    if (!what[0]) {   // nothing newer: the version text and the key, a plate under the mouse; the key or a click: the status
        const bool shut = coop_couch_guest();   // the split screen's second game: its first one has the windows, so no key here
        const float vw = font->CalcTextSizeA(fs, FLT_MAX, 0, have).x, padx = roundf(10 * scale);
        const float capw = shut ? 0 : roundf(8 * scale) + look::cap_width(cap, scale, pad);
        const float ph = fmaxf(roundf(fs * 1.55f), roundf(ImGui::GetFontSize() * 1.05f) + roundf(4 * scale));   // room for the cap
        const ImVec2 a(right - vw - capw - padx, roundf(cy - ph * 0.5f)), b(right + padx, a.y + ph);
        ImVec2 keep = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##update_plate", ImVec2(b.x - a.x, b.y - a.y)) && !shut) open_status("click");
        bool hov = !shut && ImGui::IsItemHovered();
        ImGui::SetCursorScreenPos(keep);
        if (hov) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            look::plate(dl, a, b, roundf(6 * scale), look::kPlateHover);
        }
        dl->AddText(font, fs, ImVec2(right - capw - vw, roundf(cy - fs * 0.5f)), hov ? look::kText : kDim, have);
        if (!shut) look::cap(dl, right - capw + roundf(8 * scale), cy, cap, scale, pad);
        return;
    }
    const char *sep = "  \xC2\xB7  ";
    const float hw = font->CalcTextSizeA(fs, FLT_MAX, 0, have).x, sw = font->CalcTextSizeA(fs, FLT_MAX, 0, sep).x;
    const float ww = font->CalcTextSizeA(fs, FLT_MAX, 0, what).x;
    const float dot = roundf(fs * 0.2f), gap = roundf(8 * scale), padx = roundf(10 * scale);
    const float capw = opens ? look::cap_width(cap, scale, pad) : 0;
    const float inner = hw + sw + ww + (live ? gap + dot * 2 : 0) + (opens ? gap + capw : 0);
    const float ph = fmaxf(roundf(fs * 1.55f), roundf(ImGui::GetFontSize() * 1.05f) + roundf(4 * scale));   // room for the cap
    const ImVec2 a(right - inner - padx * 2, roundf(cy - ph * 0.5f)), b(right, a.y + ph);
    bool hov = false;
    if (opens) {   // the whole plate is a click target (no nav item: Y is the pad's way)
        ImVec2 keep = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##update_plate", ImVec2(b.x - a.x, b.y - a.y))) plate_open("click");
        hov = ImGui::IsItemHovered();
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetCursorScreenPos(keep);
    }
    look::plate(dl, a, b, roundf(6 * scale), hov ? look::kPlateHover : look::kPlate);
    float x = a.x + padx, ty = roundf(cy - fs * 0.5f);
    dl->AddText(font, fs, ImVec2(x, ty), kDim, have);
    x += hw;
    dl->AddText(font, fs, ImVec2(x, ty), kDim, sep);
    x += sw;
    ImU32 col = live ? (critical ? kAmber : look::kText) : kDim;
    dl->AddText(font, fs, ImVec2(x, ty), col, what);
    if (live) dl->AddText(font, fs, ImVec2(x + fmaxf(roundf(0.5f * scale), 1.0f), ty), col, what);   // semibold
    x += ww;
    if (live) {
        x += gap + dot;
        dl->AddCircleFilled(ImVec2(x, cy), dot, critical ? kAmber : kMint, 16);
        x += dot;
    }
    if (opens) look::cap(dl, x + gap, cy, cap, scale, pad);
}

void upd_ui_plate_classic(const char *version, bool pad) {
    char have[128], what[128];
    bool live, critical, opens;
    plate_texts(version, have, sizeof have, what, sizeof what, &live, &critical, &opens);
    if (!what[0]) {   // nothing newer: the version text and the key; the key or a click opens the status window
        char text[160];
        if (coop_couch_guest()) snprintf(text, sizeof text, "%s", have);   // the split screen's first game has the window
        else snprintf(text, sizeof text, "%s  (%s)", have, pad ? "Y" : "U");
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize(text).x);
        ImGui::TextDisabled("%s", text);
        if (!coop_couch_guest() && ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) open_status("click");
        }
        return;
    }
    char left[160], right[160];
    snprintf(left, sizeof left, "%s \xC2\xB7 ", have);
    snprintf(right, sizeof right, opens ? "%s  (%s)" : "%s", what, pad ? "Y" : "U");
    const float w = ImGui::CalcTextSize(left).x + ImGui::CalcTextSize(right).x;
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - w);
    ImGui::TextDisabled("%s", left);
    ImGui::SameLine(0, 0);
    if (!opens) {
        ImGui::TextDisabled("%s", right);
        return;
    }
    if (live) ImGui::TextColored(critical ? ImVec4(0.94f, 0.70f, 0.27f, 1) : ImVec4(0.38f, 0.84f, 0.59f, 1), "%s", right);
    else ImGui::TextDisabled("%s", right);
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) plate_open("click");
    }
}

// ---- the update window

bool upd_ui_window_up(void) { return g_window || g_status || g_wn; }
// from the frame F1 opens for the window, one before the window itself is up, so F1 never shows
bool upd_ui_alone(void) { return g_wn_want_menu || (g_wn && g_wn_ours); }
bool upd_ui_launcher(void) { return frame_status().state == UPD_LAUNCHER; }

// The notes panel: a scrolled child of the window; notes_scroll and the mouse wheel scroll it. Not a nav window: the
// D-pad stays on the buttons.
static void notes_panel(const UpdStatus &st, ImVec2 size, float scale, bool game) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(16 * scale)));
    if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
    ImGui::BeginChild("##notes", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoNav);
    if (g_notes_top) ImGui::SetScrollY(0), g_notes_top = false;   // a stick held as it opens scrolls from there, a frame later
    else notes_scroll(size.y);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    const float clip0 = dl->GetClipRectMin().y, clip1 = dl->GetClipRectMax().y;
    ImFont *font = ImGui::GetFont();
    char head[96];
    snprintf(head, sizeof head, menu_text(UI_UPD_NOTES_FOR), st.newer[0].version);
    float hs = ImGui::GetFontSize() * 1.08f;
    ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    dl->AddText(font, hs, p, text, head);
    dl->AddText(font, hs, ImVec2(p.x + fmaxf(roundf(0.6f * scale), 1.0f), p.y), text, head);
    float y = roundf(hs * 1.5f);
    if (st.critical) {   // which release is the fix: the newest of those marked critical
        char note[256];
        snprintf(note, sizeof note, menu_text(UI_UPD_IMPORTANT_NOTE), st.critical->version);
        dl->AddText(font, ImGui::GetFontSize() * 0.9f, ImVec2(p.x, p.y + y), kAmber, note);
        y += roundf(ImGui::GetFontSize() * 1.5f);
    }
    // laid out once per release list (its generation: a body edited on GitHub comes with a new list), count, width,
    // look and language; each frame only paints what is in view
    struct Key {
        uint32_t list_gen;
        int count, game;
        float width, font;
        const char *lang;
        bool operator!=(const Key &o) const {
            return list_gen != o.list_gen || count != o.count || game != o.game || width != o.width || font != o.font ||
                   lang != o.lang;
        }
    };
    static NotesMd notes;
    static Key notes_key{};
    const Key key{st.list_gen, st.count, (int)game, roundf(width), ImGui::GetFontSize(), menu_lang()};
    if (key != notes_key) {
        NotesMdLook nl{font, ImGui::GetFontSize() * 0.86f, scale, text, game ? IM_COL32(255, 255, 255, 255) : text,
                       game ? look::kLabel : IM_COL32(89, 219, 245, 255), game};
        std::string md = notes_of(st);
        notes_md_layout(notes, md.c_str(), width, nl);
        notes_key = key;
    }
    notes_md_paint(dl, notes, ImVec2(p.x, p.y + y), clip0, clip1);
    y += notes.height;
    ImGui::Dummy(ImVec2(width, y));
    ImGui::EndChild();
    if (game) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// The release page's address in the notes' place: what to do with it, its QR code (black on white with the white border
// readers need, in both looks), and the address as text, on one line or broken before its /releases/ part.
static void page_panel(ImVec2 size, float scale, bool game) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(16 * scale)));
    if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
    ImGui::BeginChild("##page", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *font = ImGui::GetFont();
    const ImVec2 p = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
    const float fs = ImGui::GetFontSize(), gap = roundf(12 * scale), mid = p.x + room.x * 0.5f;
    const ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    const char *say = menu_text(UI_UPD_PAGE_SCAN);
    dl->AddText(font, fs, p, text, say, nullptr, room.x);
    const float top = p.y + font->CalcTextSizeA(fs, FLT_MAX, room.x, say).y + gap;

    // the address, at the bottom
    const char *rest = strstr(g_page_url, "/releases/"), *end = g_page_url + strlen(g_page_url);
    const bool one = !rest || ImGui::CalcTextSize(g_page_url).x <= room.x;
    const char *from[2] = {g_page_url, rest}, *to[2] = {one ? end : rest, end};
    const int lines = one ? 1 : 2;
    float y = roundf(p.y + room.y - lines * fs * 1.25f);
    const float bottom = y - gap;
    for (int i = 0; i < lines; i++, y += roundf(fs * 1.25f)) {
        float w = ImGui::CalcTextSize(from[i], to[i]).x, s = fs;
        if (w > room.x) s = fs * room.x / w, w = room.x;   // a very long tag: smaller, never cut
        dl->AddText(font, s, ImVec2(roundf(mid - w * 0.5f), y), game ? look::kLabel : text, from[i], to[i]);
    }

    // the code between them, in whole pixels per module so every edge is sharp
    const int side = g_page_qr.side + 2 * QR_QUIET;
    const float m = floorf(fminf(room.x, bottom - top) / side), full = m * side;
    if (g_page_qr.side && m >= 1) {
        const ImVec2 a(roundf(mid - full * 0.5f), roundf(top + (bottom - top - full) * 0.5f));
        dl->AddRectFilled(a, ImVec2(a.x + full, a.y + full), IM_COL32(255, 255, 255, 255));
        for (int r = 0; r < g_page_qr.side; r++)
            for (int c = 0; c < g_page_qr.side; c++) {
                const int start = c;
                while (c < g_page_qr.side && g_page_qr.dark[r][c]) c++;
                if (c == start) continue;
                const ImVec2 q(a.x + (start + QR_QUIET) * m, a.y + (r + QR_QUIET) * m);
                dl->AddRectFilled(q, ImVec2(q.x + (c - start) * m, q.y + m), IM_COL32(0, 0, 0, 255));
            }
    }
    ImGui::EndChild();
    if (game) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// A full-screen catcher under a window (the update window, the status, What's new): it dims F1 and takes every click
// and wheel turn outside the window, so nothing behind it (tabs, rows, Continue) reacts while the window is up. It is
// brought to the front without taking the focus: the window above takes it every frame, and two windows taking turns
// would cancel each D-pad move.
static void catch_outside(uint32_t w, uint32_t h) {
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)w, (float)h), ImGuiCond_Always);
    ImGui::Begin("##update_catch", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground |
                                                ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 110));
    ImGui::SetCursorScreenPos(ImVec2(0, 0));
    if (ImGui::InvisibleButton("##catch", ImVec2((float)w, (float)h))) rt_log("update: a click outside the window was caught");
    ImGui::End();
}

// "just now", "5 min ago", "3 h ago", "yesterday", "4 days ago" for a unix time (the check's clock).
static void ago(char *out, size_t n, int64_t t) {
    int64_t d = upd_now() - t;
    if (d < 60) snprintf(out, n, "%s", menu_text(UI_UPD_AGO_NOW));
    else if (d < 3600) snprintf(out, n, menu_text(UI_UPD_AGO_MIN), (int)(d / 60));
    else if (d < 86400) snprintf(out, n, menu_text(UI_UPD_AGO_HOURS), (int)(d / 3600));
    else if (d < 2 * 86400) snprintf(out, n, "%s", menu_text(UI_UPD_AGO_DAY));
    else snprintf(out, n, menu_text(UI_UPD_AGO_DAYS), (int)(d / 86400));
}

// The window's lines: a headline in its color, the reason under it, and a dim third line (the last good check).
struct StatusText {
    char head[192], why[256], last[160];
    ImU32 col;
};

static StatusText status_text(const UpdStatus &st) {
    StatusText t{};
    t.col = look::kText;
    char when[64];
    if (st.state == UPD_OFF) {
        snprintf(t.head, sizeof t.head, "%s", menu_text(UI_UPD_ST_OFF));
        snprintf(t.why, sizeof t.why, menu_text(UI_UPD_ST_OFF_HINT), menu_text(UI_MENU_TAB_GAME), menu_text(UI_UPD_CHECK));
        t.col = kDim;
    } else if (st.checking) {
        snprintf(t.head, sizeof t.head, "%s", menu_text(UI_UPD_ST_CHECKING));
    } else if (st.failed) {
        ago(when, sizeof when, st.attempt_at);
        snprintf(t.head, sizeof t.head, menu_text(UI_UPD_ST_FAILED), when);
        UiTextId why = st.fail == UPD_FAIL_RATE_LIMIT ? UI_UPD_WHY_RATE
                     : st.fail == UPD_FAIL_GITHUB     ? UI_UPD_WHY_GITHUB
                     : st.fail == UPD_FAIL_BAD_LIST   ? UI_UPD_WHY_LIST
                     : st.fail == UPD_FAIL_LOCAL      ? UI_UPD_WHY_LOCAL
                                                      : UI_UPD_WHY_OFFLINE;
        snprintf(t.why, sizeof t.why, "%s", menu_text(why));
        t.col = kAmber;
        if (st.checked_at > 0) {
            ago(when, sizeof when, st.checked_at);
            snprintf(t.last, sizeof t.last, menu_text(UI_UPD_ST_LAST_GOOD), when);
        }
    } else if (st.state == UPD_CURRENT) {
        ago(when, sizeof when, st.checked_at);
        snprintf(t.head, sizeof t.head, menu_text(UI_UPD_ST_CURRENT), when);
        t.col = kMint;
        // a newer release the player skipped, named here (the menu has no undo for a skip; after a failed check the
        // last good check takes this line)
        if (st.skipped[0]) snprintf(t.last, sizeof t.last, menu_text(UI_UPD_ST_SKIPPED), st.skipped);
    } else {   // UPD_IDLE: no check yet (it runs at the title screen)
        snprintf(t.head, sizeof t.head, "%s", menu_text(UI_UPD_ST_NEVER));
    }
    return t;
}

// Check now, bw wide at the cursor: one a minute (update_check.c upd_check_now), never while off or while a check runs.
// True when pressed; can: whether it can be.
static bool check_now_button(const UpdStatus &st, float bw, float row_h, float scale, bool *can) {
    // the snapshot's time, no lock: the button counts the minute down; the hour after GitHub's limit shows no count
    // (the reason line says it)
    const int64_t left = st.check_now_at - upd_now();
    const int wait = left > 0 ? (int)left : 0;
    const bool idle = st.state != UPD_OFF && !st.checking;
    *can = idle && wait == 0;
    char shown[96], label[112];
    if (idle && wait > 0 && wait <= UPD_CHECK_NOW_GAP) snprintf(shown, sizeof shown, menu_text(UI_UPD_CHECK_NOW_WAIT), wait);
    else snprintf(shown, sizeof shown, "%s", menu_text(UI_UPD_CHECK_NOW));
    snprintf(label, sizeof label, "%s###check_now", shown);
    if (!look::on()) {
        ImGui::BeginDisabled(!*can);
        bool hit = ImGui::Button(label, ImVec2(bw, row_h));
        ImGui::EndDisabled();
        return hit;
    }
    if (*can) return look::button(label, ImVec2(bw, row_h), scale);
    // greyed: a dim plate and dim text, out of the D-pad's way
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + bw, p.y + row_h);
    look::plate(dl, p, q, roundf(10 * scale), (look::kPlate & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 80));
    const char *end = ImGui::FindRenderedTextEnd(label);
    ImVec2 ts = ImGui::CalcTextSize(label, end);
    dl->AddText(ImVec2(roundf(p.x + (bw - ts.x) * 0.5f), roundf(p.y + (row_h - ts.y) * 0.5f)), kDim, label, end);
    ImGui::Dummy(ImVec2(bw, row_h));
    return false;
}

static void status_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad);

// The item just drawn takes the cursor (a window's first frame): pad shows the nav cursor.
static void take_cursor(bool pad) {
    ImGui::SetItemDefaultFocus();
    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
    ImGui::GetCurrentContext()->NavCursorVisible = pad;
}

void upd_ui_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad) {
    if (g_status) status_window(version, w, h, scale, pad);
    if (!g_window) return;
    UpdStatus st;
    const UpdRelease *r = newest(st);
    // nothing newer, but the last update kept the version it replaced: the window offers going back to it, and says how
    // the check stands, as the status window does (the plate opens this window instead of that one)
    char kept[32] = "";
    const bool back_only = !r && kept_only(kept, sizeof kept);
    if (!r && !back_only) {   // skipped elsewhere, the setting turned off, or the launcher: nothing to show
        g_window = false;
        return;
    }
    if (back_only != g_window_back) {   // Check now found a release (or the release went): the other buttons, from the start
        if (!g_window_new) rt_log("update: the window now %s", back_only ? "offers going back" : "shows a newer release");
        g_window_back = back_only;
        g_window_new = g_notes_top = true;
        g_rollback_armed = g_restart_armed = false;
        g_focus = FOCUS_NONE;
    }
    if (g_page) {   // the address is another release's now (a check found a newer one, or the release went)
        char url[sizeof g_page_url] = "";
        if (r) page_url(r, url, sizeof url);
        if (strcmp(url, g_page_url)) close_page(), g_notes_top = true;
    }
    char have[32];
    upd_installed(have, sizeof have);
    const bool game = look::on();
    catch_outside(w, h);
    const float ww = fminf(w * 0.80f, 1240 * scale), wh = fminf(h * 0.74f, 700 * scale);
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();   // the window has the input while it is up (as the Quit prompt has)
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);   // Classic: the style's body, made opaque
    ImGui::PushStyleColor(ImGuiCol_WindowBg, game ? ImVec4(0, 0, 0, 0) : ImVec4(bg.x, bg.y, bg.z, 1));
    ImGui::Begin("##update", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    const ImGuiStyle &gs = ImGui::GetStyle();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ww, a.y + wh);
    char title[96], next[96];
    if (r) {
        snprintf(title, sizeof title, menu_text(UI_UPD_TITLE), r->version);
        uint64_t size = asset_size(r);
        if (size) snprintf(next, sizeof next, menu_text(UI_UPD_SIZE_MB), r->version, size / 1048576.0);
        else snprintf(next, sizeof next, "%s", r->version);
    } else {
        snprintf(title, sizeof title, menu_text(UI_UPD_TITLE_KEPT), have);
        snprintf(next, sizeof next, "%s", kept);
    }
    const ImU32 accent = st.critical ? kAmber : kMint;

    float top;
    if (game) {   // the body with cut corners, the slanted title tab, the cyan rule (as the F1 window, menu_frame)
        // opaque, as the style guide's confirm modals: the F1 rows behind never show through
        look::plate(dl, a, b, roundf(18 * scale), (look::kBody & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 255));
        float th = roundf(40 * scale), slant = roundf(26 * scale);
        ImVec2 ts = ImGui::CalcTextSize(title);
        look::title_tab(dl, a, ImVec2(a.x + roundf(26 * scale) + ts.x + roundf(46 * scale), a.y + th), slant, look::kTitleTab);
        dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
        dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
        top = th + roundf(24 * scale);
    } else {
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        ImGui::Separator();
        top = ImGui::GetCursorPosY() + gs.ItemSpacing.y;
    }
    const float pad_x = roundf(28 * scale), foot = ImGui::GetFrameHeight() + roundf(24 * scale);
    const float left_w = roundf((ww - pad_x * 3) * 0.38f), right_x = pad_x * 2 + left_w;
    const float row_h = ImGui::GetFrameHeight() + roundf(6 * scale), row_gap = roundf(8 * scale);

    // left: the two version rows, then the choices
    ImGui::SetCursorPos(ImVec2(pad_x, top));
    auto info_row = [&](UiTextId label, const char *value, ImU32 col) {
        ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + left_w, p.y + row_h);
        if (game) look::plate(dl, p, q, roundf(10 * scale), look::kPlate);
        else dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_FrameBg), gs.FrameRounding);
        float ty = roundf(p.y + (row_h - ImGui::GetFontSize()) * 0.5f), m = roundf(16 * scale);
        const char *name = menu_text(label);
        dl->AddText(ImVec2(p.x + m, ty), game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text), name);
        // a value wider than the room beside the label (the full version text) is drawn smaller, down to 75 %
        float fs = ImGui::GetFontSize(), vw = ImGui::CalcTextSize(value).x;
        float room = left_w - m * 3 - ImGui::CalcTextSize(name).x;
        if (vw > room && room > 0) fs = fmaxf(fs * room / vw, fs * 0.75f), vw = vw * fs / ImGui::GetFontSize();
        dl->AddText(ImGui::GetFont(), fs, ImVec2(q.x - m - vw, roundf(p.y + (row_h - fs) * 0.5f)), col, value);
        ImGui::Dummy(ImVec2(left_w, row_h));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
    };
    // the full version text (menu.cpp menu_version), with the build hash and the game version support asks for: the
    // title strip's plate shows only the short version while a release is out
    info_row(UI_UPD_YOU_HAVE, version, game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text));
    if (r) info_row(UI_UPD_NEW, next, accent);
    else info_row(UI_UPD_KEPT, next, game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + roundf(8 * scale));
    ImGui::SetCursorPosX(pad_x);
    // the download and the switch (update_get.c): offered when the release has this system's Setup package with a digest
    auto take_focus = [&]() {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::GetCurrentContext()->NavCursorVisible = pad;
        g_focus = FOCUS_NONE;
    };
    auto button = [&](UiTextId label) {
        bool hit = game ? look::button(menu_text(label), ImVec2(left_w, row_h), scale)
                        : ImGui::Button(menu_text(label), ImVec2(left_w, row_h));
        if (label == UI_UPD_CANCEL && g_focus == FOCUS_CANCEL) take_focus();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        return hit;
    };
    auto line = [&](const char *t, ImU32 col) {   // a wrapped line in the left column, a little smaller than the rows
        ImGui::SetCursorPosX(pad_x);
        ImGui::PushTextWrapPos(pad_x + left_w);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::SetWindowFontScale(0.86f);
        ImGui::TextUnformatted(t);
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap);
        ImGui::SetCursorPosX(pad_x);
    };
    const ImU32 plain = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text), dim = kDim;
    bool get = false, cancel = false, restart = false, drop = false, keep = false, pause = false, back = false;
    // a row's plate filled to frac, with msg on it: the download's and the background build's bar
    auto bar = [&](const char *msg, float frac) {
        ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + left_w, p.y + row_h);
        if (game) look::plate(dl, p, q, roundf(10 * scale), look::kPlate);
        else dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_FrameBg), gs.FrameRounding);
        if (frac > 0) dl->AddRectFilled(p, ImVec2(p.x + (q.x - p.x) * fminf(frac, 1.0f), q.y), (accent & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 90));
        ImVec2 ts = ImGui::CalcTextSize(msg);
        dl->AddText(ImVec2(roundf(p.x + (left_w - ts.x) * 0.5f), roundf(p.y + (row_h - ts.y) * 0.5f)), plain, msg);
        ImGui::Dummy(ImVec2(left_w, row_h));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
    };
    if (r && upg_offered(r)) {
        const UpgStatus u = upg_status();
        const bool busy = u.state == UPG_DOWNLOADING || u.state == UPG_VERIFYING || u.state == UPG_UNPACKING;
        if (g_upg_busy_seen >= 0 && (int)busy != g_upg_busy_seen) g_focus = busy ? FOCUS_CANCEL : FOCUS_PAGE;
        g_upg_busy_seen = busy;
        // ready for this release's own file only: a package ready for an older release, or for a file this release
        // no longer lists (published again), is offered as Update, which replaces it
        const UpdAsset *want = upg_asset(r);
        const bool ready = u.state == UPG_READY && !strcmp(u.version, r->version) &&
                           (!u.sha256[0] || !want || !strcmp(u.sha256, want->sha256));
        char msg[320];
        if (busy) {
            float frac = u.total ? (float)((double)u.done / (double)u.total) : 0.0f;
            if (u.state == UPG_DOWNLOADING) snprintf(msg, sizeof msg, menu_text(UI_UPD_DOWNLOADING), u.done / 1048576.0, u.total / 1048576.0);
            else snprintf(msg, sizeof msg, "%s", menu_text(u.state == UPG_VERIFYING ? UI_UPD_VERIFYING : UI_UPD_UNPACKING));
            bar(msg, frac);
            cancel = button(UI_UPD_CANCEL);
        } else if (ready) {
            // the background build (update_get.c upg_stage_tick): at the title by itself, in the world on a press
            const bool world = g_title_seen != 1;
            switch (u.stage) {
            case UPG_STAGE_BUILDING:
                snprintf(msg, sizeof msg, menu_text(UI_UPD_BUILDING), r->version, u.stage_frac * 100.0);
                bar(msg, u.stage_frac);
                if (world && u.stage_kept) {
                    pause = button(UI_UPD_BUILD_PAUSE);
                    line(menu_text(UI_UPD_BUILD_KEEP_NOTE), dim);
                } else {
                    line(menu_text(UI_UPD_BUILD_PAUSES), dim);
                }
                break;
            case UPG_STAGE_WAITING:
                snprintf(msg, sizeof msg, menu_text(UI_UPD_BUILD_WAITING), r->version, u.stage_frac * 100.0);
                line(msg, dim);
                if (world) {
                    keep = button(UI_UPD_BUILD_KEEP);
                    line(menu_text(UI_UPD_BUILD_KEEP_NOTE), dim);
                }
                break;
            case UPG_STAGE_STAGED:
                snprintf(msg, sizeof msg, menu_text(UI_UPD_STAGED), r->version);
                line(msg, kMint);
                break;
            case UPG_STAGE_FAILED:   // Setup's exit 3: the long way needs the game files too, so it says that
                snprintf(msg, sizeof msg, menu_text(u.stage_exit == 3 ? UI_UPD_LAST_NEEDS_FILES : UI_UPD_BUILD_FAILED),
                         r->version);
                line(msg, kAmber);
                break;
            default:   // no background build (the check is off): it installs at quit by a rebuild in place
                snprintf(msg, sizeof msg, menu_text(UI_UPD_READY), r->version);
                line(msg, kMint);
            }
            restart = button(UI_UPD_RESTART);
            if (g_restart_armed) line(menu_text(UI_MODS_RESTART_CONFIRM), kAmber);
            drop = button(UI_UPD_DROP);
            line(menu_text(u.stage == UPG_STAGE_STAGED ? UI_UPD_SWAP_NOTE : UI_UPD_SAVES_NOTE), dim);
        } else {
            if (!g_last_read) {
                g_last_read = true;
                g_last_failed = upg_last_failure(g_last_v, sizeof g_last_v, g_last_err, sizeof g_last_err, &g_last_exit);
            }
            const bool mine = !strcmp(u.version, r->version);   // the last download was of this release
            if (mine && u.state == UPG_FAILED) {
                static const UiTextId ids[] = {UI_UPD_STOPPED, UI_UPD_STOPPED, UI_UPD_ERR_OFFLINE, UI_UPD_ERR_DOWNLOAD,
                                               UI_UPD_ERR_CHECKSUM, UI_UPD_ERR_DISK, UI_UPD_ERR_WRITE, UI_UPD_ERR_DAMAGED};
                UiTextId id = (unsigned)u.error < sizeof ids / sizeof *ids ? ids[u.error] : UI_UPD_ERR_DOWNLOAD;
                snprintf(msg, sizeof msg, menu_text(id), u.need / 1e9);
                line(msg, kAmber);
            } else if (mine && u.error == UPG_ERR_CANCELLED) {
                line(menu_text(UI_UPD_STOPPED), dim);
            } else if (g_last_failed) {
                snprintf(msg, sizeof msg, menu_text(g_last_exit == 3 ? UI_UPD_LAST_NEEDS_FILES : UI_UPD_LAST_FAILED), g_last_v);
                line(msg, kAmber);
            }
            if (u.state == UPG_READY) {   // another version or file: it installs at quit unless Update replaces it
                snprintf(msg, sizeof msg, menu_text(UI_UPD_READY), u.version);
                line(msg, dim);
            }
            get = button(mine && u.state == UPG_FAILED ? UI_UPD_GET_AGAIN : UI_UPD_GET);
        }
    }
    bool skip_it = false, page = false, check = false;
    if (back_only) {   // going back to the kept version: always a second press, as Restart in the world
        char label[96];
        snprintf(label, sizeof label, menu_text(UI_UPD_ROLLBACK), kept);
        back = game ? look::button(label, ImVec2(left_w, row_h), scale) : ImGui::Button(label, ImVec2(left_w, row_h));
        if (g_window_new) {   // the window's first choice takes the cursor (a single A only asks first)
            take_cursor(pad);
            g_window_new = false;
        }
        if (g_focus == FOCUS_PAGE) take_focus();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        if (g_rollback_armed) line(menu_text(UI_MODS_RESTART_CONFIRM), kAmber);
        char note[256];
        snprintf(note, sizeof note, menu_text(UI_UPD_ROLLBACK_NOTE), kept);
        line(note, dim);
        const StatusText t = status_text(st);
        line(t.head, t.col == look::kText ? plain : t.col);
        if (t.why[0]) line(t.why, plain);
        // this line (the last good check, or a skipped release) gives way on a short window (5:4 with long texts), so
        // Classic's Close button still fits
        const float rest = ((game ? 1 : 2) + (upd_whats_new() ? 1 : 0)) * (row_h + row_gap) + 2 * ImGui::GetTextLineHeightWithSpacing();
        if (t.last[0] && ImGui::GetCursorPosY() + rest < wh - (game ? foot : gs.WindowPadding.y)) line(t.last, dim);
        bool can;
        check = check_now_button(st, left_w, row_h, scale, &can);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
    } else {
        skip_it = game ? look::button(menu_text(UI_UPD_SKIP), ImVec2(left_w, row_h), scale)
                       : ImGui::Button(menu_text(UI_UPD_SKIP), ImVec2(left_w, row_h));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
        // while the address shows, the same button goes back to the notes (one ID, so it keeps the cursor)
        char label[96];
        snprintf(label, sizeof label, "%s###release_page", menu_text(g_page ? UI_MENU_HINT_BACK : UI_UPD_RELEASE_PAGE));
        page = game ? look::button(label, ImVec2(left_w, row_h), scale) : ImGui::Button(label, ImVec2(left_w, row_h));
        if (g_focus == FOCUS_PAGE) take_focus();
    }
    if (g_window_new) {   // Release page takes the cursor: a quick Y then A must not skip (Skip can't be undone here)
        take_cursor(pad);
        g_window_new = false;
    }
    if (!back_only) {   // the last choice's gap (Check now has made its own)
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + row_gap - gs.ItemSpacing.y);
        ImGui::SetCursorPosX(pad_x);
    }
    bool close = false, notes = false;
    // the installed version's notes again; a column full of the background build's lines on a short window has no room
    const float full = wh - (game ? foot : gs.WindowPadding.y + row_h + row_gap);
    if (upd_whats_new() && ImGui::GetCursorPosY() + row_h <= full) notes = button(UI_WN_NAME);
    if (!game) {   // Classic has no hint line: a Close button under the choices
        close = ImGui::Button(menu_text(UI_UPD_HINT_CLOSE), ImVec2(left_w, row_h));
    }

    // right: the notes
    ImGui::SetCursorPos(ImVec2(right_x, top));
    const ImVec2 notes_size(ww - right_x - pad_x, wh - top - foot - roundf(8 * scale));
    // NoNav on the window alone is not enough: ImGui's EndChild still adds a scrolling child to its parent as a nav
    // target, and UP from Skip then landed on the notes when a wrapped note made the gap to the button above larger
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    if (g_page) {
        page_panel(notes_size, scale, game);
    } else if (r) {
        notes_panel(st, notes_size, scale, game);
    } else {   // going back: what it does, in the notes' place
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(16 * scale)));
        if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
        ImGui::BeginChild("##kept", notes_size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoNav);
        char about[512];
        snprintf(about, sizeof about, menu_text(UI_UPD_KEPT_ABOUT), have, kept);
        ImGui::PushStyleColor(ImGuiCol_Text, plain);
        ImGui::TextWrapped("%s", about);
        ImGui::PopStyleColor();
        ImGui::EndChild();
        if (game) ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    ImGui::PopItemFlag();

    if (game) {   // the footer's hints, right-aligned as in the mock-ups: A Select, the right stick Scroll, B Close (or Back)
        const char *k_a = pad ? "A" : "Enter", *k_b = pad ? "B" : "Esc";
        float hw = 0, g6 = roundf(6 * scale), g22 = roundf(22 * scale);
        hw += look::cap_width(k_a, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SELECT)).x + g22;
        const UiTextId b_word = g_page ? UI_MENU_HINT_BACK : UI_UPD_HINT_CLOSE;
        if (!g_page) hw += scroll_hint_width(pad, scale);   // the address does not scroll
        hw += look::cap_width(k_b, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(b_word)).x;
        float x = b.x - pad_x - hw, cy = b.y - foot * 0.5f - roundf(4 * scale);
        hint(dl, x, cy, k_a, pad, UI_UPD_HINT_SELECT, scale);
        if (!g_page) scroll_hint(dl, x, cy, pad, scale);
        hint(dl, x, cy, k_b, pad, b_word, scale);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        if (g_page) {   // back to the notes first; the next press closes the window
            page = true;
            g_focus = FOCUS_PAGE;   // ImGui drops the cursor on B and Esc: back on Release page
        } else {
            close = true;
        }
    }
    ImGui::End();
    if (!restart && (skip_it || page || get || cancel || drop || keep || pause || back || close)) g_restart_armed = false;
    if (!back && (skip_it || page || get || cancel || drop || keep || pause || restart || check || close)) g_rollback_armed = false;
    if (notes) open_whats_new("from the update window", false);   // closes this window; the next opening asks afresh
    if (skip_it) skip(r);
    else if (page && g_page) close_page();
    else if (page) release_page(r);
    else if (get) rt_log("update: Update pressed for %s%s", r->tag, upg_start(r) ? "" : ": not started");
    else if (cancel || drop) {
        upg_cancel();
        g_focus = FOCUS_PAGE;   // the button is gone: the cursor back on Release page
    }
    else if (keep || pause) {
        upg_stage_keep(keep);
        g_focus = FOCUS_PAGE;   // the button changes: the cursor back on Release page
    }
    else if (check) {
        upd_check_now();
        g_focus = FOCUS_PAGE;   // the button greys out: the cursor back on Go back
    }
    else if (back && !g_rollback_armed) {
        g_rollback_armed = true;
        rt_log("update: Go back to %s asks first", kept);
    } else if (back) {
        g_rollback_armed = false;
        if (upg_rollback_now()) gfx_window_request_close();   // the helper starts as the game quits
    }
    else if (restart && g_title_seen != 1 && !g_restart_armed) {
        g_restart_armed = true;
        rt_log("update: Restart and update asks first (in the world)");
    } else if (restart) {
        g_restart_armed = false;
        if (upg_restart_now()) gfx_window_request_close();   // as F1's Restart: the helper starts as the game quits
    }
    if (close) {
        rt_log("update: window closed");
        g_window = false;
    }
}

// ---- the status window: what the check knows when nothing newer is out

// The window in the update window's look, smaller: the title tab "Updates", the "You have" row, the status lines, and
// Check now (greyed while a check runs, while the check is off, for a minute after the last one, the button counting the
// seconds down, and for the hour after GitHub's rate limit). When a check finds a newer release, the update window takes its place.
static void status_window(const char *version, uint32_t w, uint32_t h, float scale, bool pad) {
    const UpdStatus &st = frame_status();
    if (st.state == UPD_LAUNCHER) { g_status = false; return; }
    UpdStatus now_st;
    if (newest(now_st)) {   // a check found one: show it (open_window closes this window)
        open_window("a check found a newer release");
        return;
    }
    const bool game = look::on();
    catch_outside(w, h);
    const StatusText t = status_text(st);
    const ImGuiStyle &gs = ImGui::GetStyle();
    const float pad_x = roundf(28 * scale), row_h = ImGui::GetFrameHeight() + roundf(6 * scale), row_gap = roundf(8 * scale);
    const float line = ImGui::GetFontSize() * 1.45f;
    const float th = game ? roundf(40 * scale) : ImGui::GetFrameHeightWithSpacing() + gs.ItemSpacing.y;
    const float ww = fminf(w * 0.80f, 720 * scale), inner = ww - pad_x * 2;
    // the reason wraps inside the window
    const ImVec2 why_sz = t.why[0] ? ImGui::CalcTextSize(t.why, nullptr, false, inner) : ImVec2(0, 0);
    const float foot = game ? ImGui::GetFrameHeight() + roundf(24 * scale) : roundf(24 * scale) + gs.WindowPadding.y;
    float body = row_h + roundf(20 * scale) + line + (t.why[0] ? why_sz.y + roundf(6 * scale) : 0) +
                 (t.last[0] ? line : 0) + roundf(20 * scale) + row_h + (upd_whats_new() ? row_gap + row_h : 0) +
                 (game ? 0 : row_gap + row_h);
    const float wh = th + roundf(24 * scale) + body + foot;
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, game ? ImVec4(0, 0, 0, 0) : ImVec4(bg.x, bg.y, bg.z, 1));
    ImGui::Begin("##update_status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleColor();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ww, a.y + wh);
    const char *title = menu_text(UI_UPD_ST_TITLE);
    float top;
    if (game) {   // as the update window: opaque body with cut corners, the slanted title tab, the cyan rule
        look::plate(dl, a, b, roundf(18 * scale), (look::kBody & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 255));
        float slant = roundf(26 * scale);
        ImVec2 ts = ImGui::CalcTextSize(title);
        look::title_tab(dl, a, ImVec2(a.x + roundf(26 * scale) + ts.x + roundf(46 * scale), a.y + th), slant, look::kTitleTab);
        dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
        dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
        top = th + roundf(24 * scale);
    } else {
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        ImGui::Separator();
        top = ImGui::GetCursorPosY() + gs.ItemSpacing.y;
    }
    const ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    // the "You have" row: the full version text, as in the update window
    ImGui::SetCursorPos(ImVec2(pad_x, top));
    {
        ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + inner, p.y + row_h);
        if (game) look::plate(dl, p, q, roundf(10 * scale), look::kPlate);
        else dl->AddRectFilled(p, q, ImGui::GetColorU32(ImGuiCol_FrameBg), gs.FrameRounding);
        float ty = roundf(p.y + (row_h - ImGui::GetFontSize()) * 0.5f), m = roundf(16 * scale);
        const char *name = menu_text(UI_UPD_YOU_HAVE);
        dl->AddText(ImVec2(p.x + m, ty), text, name);
        float fs = ImGui::GetFontSize(), vw = ImGui::CalcTextSize(version).x;
        float room = inner - m * 3 - ImGui::CalcTextSize(name).x;
        if (vw > room && room > 0) fs = fmaxf(fs * room / vw, fs * 0.75f), vw = vw * fs / ImGui::GetFontSize();
        dl->AddText(ImGui::GetFont(), fs, ImVec2(q.x - m - vw, roundf(p.y + (row_h - fs) * 0.5f)), text, version);
        ImGui::Dummy(ImVec2(inner, row_h));
    }
    // the status: a headline with a dot in its color, the reason, the last good check
    float y = ImGui::GetCursorScreenPos().y + roundf(20 * scale) - gs.ItemSpacing.y;
    const float x = a.x + pad_x, dot = roundf(ImGui::GetFontSize() * 0.2f);
    const ImU32 head_col = game ? t.col : (t.col == look::kText ? text : t.col);
    dl->AddCircleFilled(ImVec2(x + dot, y + ImGui::GetFontSize() * 0.5f), dot, head_col, 16);
    const float hx = x + dot * 2 + roundf(10 * scale);
    dl->AddText(ImVec2(hx, y), head_col, t.head);
    dl->AddText(ImVec2(hx + fmaxf(roundf(0.5f * scale), 1.0f), y), head_col, t.head);   // semibold
    y += line;
    if (t.why[0]) {
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(x, y), text, t.why, nullptr, inner);
        y += why_sz.y + roundf(6 * scale);
    }
    if (t.last[0]) {
        dl->AddText(ImVec2(x, y), kDim, t.last);
        y += line;
    }
    y += roundf(20 * scale);
    bool can;
    const float bw = fminf(inner, fmaxf(roundf(300 * scale), ImGui::CalcTextSize(menu_text(UI_UPD_CHECK_NOW_WAIT)).x + roundf(60 * scale)));
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    const bool check = check_now_button(st, bw, row_h, scale, &can);
    if (g_status_new && can) take_cursor(pad);   // Check now takes the cursor when it can be pressed
    bool close = false, notes = false;
    if (upd_whats_new()) {   // the installed version's notes again
        y += row_h + row_gap;
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        notes = game ? look::button(menu_text(UI_WN_NAME), ImVec2(bw, row_h), scale) : ImGui::Button(menu_text(UI_WN_NAME), ImVec2(bw, row_h));
        if (g_status_new && !can) take_cursor(pad);
    }
    if (!game) {   // Classic has no hint line: a Close button under the others
        ImGui::SetCursorScreenPos(ImVec2(x, y + row_h + row_gap));
        close = ImGui::Button(menu_text(UI_UPD_HINT_CLOSE), ImVec2(bw, row_h));
        if (g_status_new && !can && !upd_whats_new()) take_cursor(pad);
    }
    g_status_new = false;
    if (game) {   // the footer's hints: A Select (while a button can be pressed), B Close
        const bool a_hint = can || upd_whats_new();
        const char *k_a = pad ? "A" : "Enter", *k_b = pad ? "B" : "Esc";
        float g6 = roundf(6 * scale), g22 = roundf(22 * scale), hw = 0;
        if (a_hint) hw += look::cap_width(k_a, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_SELECT)).x + g22;
        hw += look::cap_width(k_b, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_CLOSE)).x;
        float hx2 = b.x - pad_x - hw, cy = b.y - foot * 0.5f - roundf(4 * scale);
        if (a_hint) hint(dl, hx2, cy, k_a, pad, UI_UPD_HINT_SELECT, scale);
        hint(dl, hx2, cy, k_b, pad, UI_UPD_HINT_CLOSE, scale);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    ImGui::End();
    if (check) upd_check_now();
    if (notes) open_whats_new("from the status window", false);
    else if (close) {
        rt_log("update: status window closed");
        g_status = false;
    }
}

// ---- What's new: the installed version's notes, once after an update (over the title screen, with no F1 behind it), and
// from F1: the version plate's windows have a button for it, and under RecompLauncher the plate opens it. In the update
// window's frame: the highlights as cards (a card whose
// highlight adds a setting is a button: Try it opens F1 on that row), the release's contributors on a strip of their
// own under them, then every change by area in the notes pane. Menu text in the menu's language; the notes themselves
// are English (Setup writes them from the changelog).

bool upd_ui_take_open(void) {
    bool v = g_wn_want_menu && upd_whats_new_due();
    if (g_wn_want_menu && !v) g_wn_want_menu = false;   // turned off meanwhile
    return v;
}

bool upd_ui_take_close(void) {
    bool v = g_wn_want_close;
    g_wn_want_close = false;
    return v;
}

const char *upd_ui_take_try(void) {
    static char key[64];
    if (!g_wn_try[0]) return nullptr;
    snprintf(key, sizeof key, "%s", g_wn_try);
    g_wn_try[0] = 0;
    return key;
}

bool upd_ui_take_credits(void) {
    bool v = g_wn_credits;
    g_wn_credits = false;
    return v;
}

// The window closes for F1, which stays open: its next B comes back (upd_ui_back).
static void leave_for_f1(int from) {
    g_wn_back = {true, g_wn_ours, from, -1, 0};
    g_wn = g_wn_ours = false;
}

bool upd_ui_back_set(void) { return g_wn_back.on; }

void upd_ui_back_tick(int tab, bool moving) {
    if (!g_wn_back.on) return;
    if (g_wn_back.tab >= 0) {
        // the player went on to another tab; not at once, for a tab bar drawn for the first time (the Menu style just
        // changed) shows its first tab for a frame
        if (tab == g_wn_back.tab) g_wn_back.still = 0;
        else if (++g_wn_back.still >= 4) g_wn_back.on = false;
        return;
    }
    // F1 is on its way to the row or the Credits tab; Classic's tab bar shows a tab it was asked for a frame late
    if (moving || g_wn_try[0] || g_wn_credits) g_wn_back.still = 0;
    else if (++g_wn_back.still >= 4) g_wn_back.tab = tab, g_wn_back.still = 0;
}

bool upd_ui_back(void) {
    if (!g_wn_back.on) return false;
    open_whats_new("back from F1", g_wn_back.ours && g_title_seen == 1, g_wn_back.cursor);
    return g_wn;
}

// The contributors' link: the window closes and F1 stays open on its Credits tab, where everyone who built the game is.
static void to_credits(void) {
    rt_log("update: what's new: credits");
    g_wn_credits = true;
    leave_for_f1(kCreditsLink);
}

static void try_it(const UpdHighlight &h, int i) {
    rt_log("update: what's new: try it %s", h.setting);
    snprintf(g_wn_try, sizeof g_wn_try, "%s", h.setting);
    leave_for_f1(i);   // F1 stays open on the row
}

// "A · B · C": the contributors, joined, in at most three lines of width w at font size fs; names that don't fit end
// it as "+N" (everyone is on the Credits tab, which the strip links to), so a long list never pushes out the notes.
static std::string people_fit(const UpdWhatsNew &wn, ImFont *f, float fs, float w) {
    const char *sep = "  \xC2\xB7  ";
    auto width = [&](const std::string &t) { return f->CalcTextSizeA(fs, FLT_MAX, 0, t.c_str()).x; };
    std::string s, line;   // line: the one being filled
    int lines = 1;
    for (int i = 0; i < wn.people_count; i++) {
        char more[24];
        snprintf(more, sizeof more, "%s+%d", sep, wn.people_count - i);
        const std::string longer = i ? line + sep + wn.people[i] : wn.people[i];
        const bool last_line = lines == 3 && i + 1 < wn.people_count;   // it keeps room for "+N"
        if (!i || width(last_line ? longer + more : longer) < w) {
            s += (i ? sep : "") + std::string(wn.people[i]);
            line = longer;
        } else if (lines < 3) {   // the break takes the dot's place, so no line starts with one
            s += "\n" + std::string(wn.people[i]);
            line = wn.people[i];
            lines++;
        } else {
            return s + more;
        }
    }
    return s;
}

// people_fit, made again only when the width, the font or its size changes (the notes never change after start).
static const std::string &people_line(const UpdWhatsNew &wn, ImFont *f, float fs, float w) {
    static std::string line;
    static ImFont *k_font;
    static float k_fs = -1, k_w = -1;
    if (f != k_font || fs != k_fs || roundf(w) != k_w) line = people_fit(wn, f, fs, w), k_font = f, k_fs = fs, k_w = roundf(w);
    return line;
}

// The notes pane of What's new: the sections, scrolled by the wheel and notes_scroll.
static void wn_notes(const UpdWhatsNew &wn, ImVec2 size, float scale, bool game) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(roundf(20 * scale), roundf(14 * scale)));
    if (game) ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.04f, 0.06f, 0.10f, 0.55f));
    // never in the D-pad order (a scrollable child is, even with NoNav): A does nothing there, and a held Down would
    // carry the cursor off the Credits link onto it
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::BeginChild("##wn_notes", size, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoNav);
    if (g_wn_new) ImGui::SetScrollY(0);
    else notes_scroll(size.y);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    ImU32 text = game ? look::kText : ImGui::GetColorU32(ImGuiCol_Text);
    // laid out once per width, look, font size and menu language (the notes never change after start)
    static NotesMd notes;
    static float k_width = -1, k_font = -1;
    static int k_game = -1;
    static const char *k_lang;
    if (roundf(width) != k_width || ImGui::GetFontSize() != k_font || (int)game != k_game || menu_lang() != k_lang) {
        NotesMdLook nl{ImGui::GetFont(), ImGui::GetFontSize() * 0.86f, scale, text, game ? IM_COL32(255, 255, 255, 255) : text,
                       game ? look::kLabel : IM_COL32(89, 219, 245, 255), game};
        notes_md_layout(notes, wn.notes ? wn.notes : "", width, nl);
        k_width = roundf(width), k_font = ImGui::GetFontSize(), k_game = game, k_lang = menu_lang();
    }
    notes_md_paint(dl, notes, p, dl->GetClipRectMin().y, dl->GetClipRectMax().y);
    ImGui::Dummy(ImVec2(width, notes.height));
    ImGui::EndChild();
    ImGui::PopItemFlag();
    if (game) ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

// The bottom of a highlight card with a chip: the chip and the margin under it.
static float wn_chip_room(float bs, float scale) { return roundf(14 * scale) + look::chip_size("", bs).y; }

// One highlight card in the Game look: a slate plate (the cursor's rim and fill when it has the cursor), the title in
// white semibold, its line wrapped, and for a setting the "Try it" chip at the bottom. Returns true when chosen.
static bool wn_card(const UpdHighlight &h, int i, ImVec2 size, float scale, ImGuiID *id_out) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
    const bool button = g_wn_try_ok[i];
    bool chosen = false, foc = false, hov = false;
    if (button) {
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the plate shows the cursor
        ImGui::PushID(i);
        chosen = ImGui::InvisibleButton("##wn_card", size, ImGuiButtonFlags_EnableNav);
        ImGui::PopID();
        ImGui::PopStyleColor();
        *id_out = ImGui::GetItemID();
        hov = ImGui::IsItemHovered();
        foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    } else {
        ImGui::Dummy(size);
    }
    const float cut = roundf(10 * scale), m = roundf(16 * scale), fs = ImGui::GetFontSize();
    look::row_plate(dl, a, b, cut, scale, foc, hov);
    float y = a.y + roundf(14 * scale);
    const float tw = size.x - m * 2;
    dl->AddText(f, fs, ImVec2(a.x + m, y), look::kText, h.title, nullptr, tw);
    dl->AddText(f, fs, ImVec2(a.x + m + fmaxf(roundf(0.5f * scale), 1.0f), y), look::kText, h.title, nullptr, tw);   // semibold
    y += f->CalcTextSizeA(fs, FLT_MAX, tw, h.title).y + roundf(8 * scale);
    const float bs = roundf(fs * 0.86f);
    dl->PushClipRect(a, ImVec2(b.x, b.y - (button ? wn_chip_room(bs, scale) + roundf(4 * scale) : roundf(8 * scale))), true);
    dl->AddText(f, bs, ImVec2(a.x + m, y), IM_COL32(200, 212, 224, 255), g_wn_text[i], nullptr, tw);
    dl->PopClipRect();
    if (button) look::chip(dl, ImVec2(a.x + m, b.y - wn_chip_room(bs, scale)), menu_text(UI_WN_TRY), bs, foc || hov);
    return chosen;
}

void upd_ui_whats_new(uint32_t w, uint32_t h, float scale, bool pad) {
    const UpdWhatsNew *wnp = upd_whats_new();
    if (!g_wn || !wnp) {
        g_wn = false;
        return;
    }
    const UpdWhatsNew &wn = *wnp;
    const bool game = look::on();
    // over the title screen: as dark behind it as over F1, whose own dim (menu.cpp menu_window_place) is not drawn
    if (g_wn_ours) ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 120));
    catch_outside(w, h);
    const float ww = fminf(w * 0.80f, 1240 * scale), wh = fminf(h * 0.80f, 760 * scale);
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, game ? ImVec4(0, 0, 0, 0) : ImVec4(bg.x, bg.y, bg.z, 1));
    ImGui::Begin("##whats_new", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar);
    opt_keep_cursor();
    ImGui::PopStyleColor();
    const ImGuiStyle &gs = ImGui::GetStyle();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImFont *f = ImGui::GetFont();
    const ImVec2 a = ImGui::GetWindowPos(), b(a.x + ww, a.y + wh);
    char title[96];
    snprintf(title, sizeof title, menu_text(UI_WN_TITLE), wn.version);
    const float fs = ImGui::GetFontSize(), pad_x = roundf(28 * scale);
    char thanks[160];
    snprintf(thanks, sizeof thanks, menu_text(UI_WN_THANKS), wn.version);
    int first_try = -1;
    for (int i = 0; i < wn.highlight_count && first_try < 0; i++)
        if (g_wn_try_ok[i]) first_try = i;
    const int start = g_wn_cursor >= 0 ? g_wn_cursor : first_try;   // the card the cursor starts on
    int chosen = -1;
    bool close = false, credits = false;
    ImGuiID first_id = 0;   // the first Try it, else the Credits link: it holds the cursor (see below)
    ImGuiID credits_id = 0;
    bool credits_focused = false;   // the cursor is on the Credits link: the footer's A names it

    if (game) {
        look::plate(dl, a, b, roundf(18 * scale), (look::kBody & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 255));
        const float th = roundf(40 * scale), slant = roundf(26 * scale);
        const ImVec2 ts = ImGui::CalcTextSize(title);
        look::title_tab(dl, a, ImVec2(a.x + roundf(26 * scale) + ts.x + roundf(46 * scale), a.y + th), slant, look::kTitleTab);
        dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
        dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
        float y = th + roundf(22 * scale);
        const float inner = ww - pad_x * 2, foot = ImGui::GetFrameHeight() + roundf(24 * scale);
        // the highlights, three to a row; a card is as tall as its row's longest text needs
        const int per_row = 3;
        const float gap = roundf(18 * scale), cw = (inner - gap * (per_row - 1)) / per_row;
        const float tw = cw - roundf(32 * scale), bs = roundf(fs * 0.86f);
        for (int r0 = 0; r0 < wn.highlight_count; r0 += per_row) {
            float chh = 0;
            bool any_try = false;
            for (int i = r0; i < wn.highlight_count && i < r0 + per_row; i++) {
                const UpdHighlight &hl = wn.highlight[i];
                float hh = f->CalcTextSizeA(fs, FLT_MAX, tw, hl.title).y + roundf(8 * scale) +
                           f->CalcTextSizeA(bs, FLT_MAX, tw, g_wn_text[i]).y;
                chh = fmaxf(chh, hh);
                any_try |= g_wn_try_ok[i];
            }
            chh = fminf(chh, roundf(fs * 7.5f)) + roundf(28 * scale) + (any_try ? roundf(10 * scale) + look::chip_size("", bs).y : 0);
            for (int i = r0; i < wn.highlight_count && i < r0 + per_row; i++) {
                ImGui::SetCursorPos(ImVec2(pad_x + (i - r0) * (cw + gap), y));
                ImGuiID id = 0;
                if (wn_card(wn.highlight[i], i, ImVec2(cw, chh), scale, &id)) chosen = i;
                if (i == start) first_id = id;
            }
            y += chh + gap;
        }
        // the contributors: their own strip, names in white on the release's thanks line
        if (wn.people_count) {
            const float m = roundf(16 * scale), lw = inner - m * 2;
            const std::string &people = people_line(wn, f, fs, lw);
            const float nh = f->CalcTextSizeA(fs, FLT_MAX, lw, people.c_str()).y;
            // the thanks line and the Credits chip on one line, the names under both; margins as a card's
            const ImVec2 cs = look::chip_size(menu_text(UI_MENU_TAB_CREDITS), bs);
            const float my = roundf(14 * scale), head = cs.y + roundf(8 * scale), sh = my + head + nh + my;
            const ImVec2 pa(a.x + pad_x, a.y + y), pb(pa.x + inner, pa.y + sh);
            // the whole strip is the link to the Credits tab (its chip at the top right, as a card's Try it)
            ImGui::SetCursorPos(ImVec2(pad_x, y));
            ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
            credits = ImGui::InvisibleButton("##wn_credits", ImVec2(inner, sh), ImGuiButtonFlags_EnableNav);
            ImGui::PopStyleColor();
            credits_id = ImGui::GetItemID();
            const bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
            credits_focused = foc;
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            look::row_plate(dl, pa, pb, roundf(10 * scale), scale, foc, hov);
            dl->AddRectFilled(ImVec2(pa.x, pa.y + roundf(10 * scale)), ImVec2(pa.x + roundf(4 * scale), pb.y - roundf(10 * scale)), look::kPill);
            look::chip(dl, ImVec2(pb.x - m - cs.x, pa.y + my), menu_text(UI_MENU_TAB_CREDITS), bs, foc || hov);
            float ty = pa.y + my;
            dl->AddText(f, bs, ImVec2(pa.x + m, roundf(ty + (cs.y - bs) * 0.5f)), look::kLabel, thanks);
            ty += head;
            dl->AddText(f, fs, ImVec2(pa.x + m, ty), look::kText, people.c_str(), nullptr, lw);
            y += sh + gap;
        }
        // every change, by area
        if (wn.notes) {
            const float nh = wh - y - foot - roundf(8 * scale);
            if (nh > fs * 3) {
                ImGui::SetCursorPos(ImVec2(pad_x, y));
                wn_notes(wn, ImVec2(inner, nh), scale, true);
            }
        }
        // the footer's hints, right-aligned: A and what it does where the cursor is (Try it on a card, Credits on the
        // contributors' strip), the right stick Scroll, B Close
        const UiTextId a_word = first_try >= 0 && !credits_focused ? UI_WN_TRY : UI_MENU_TAB_CREDITS;
        const bool a_hint = first_try >= 0 || wn.people_count;
        const char *k_a = pad ? "A" : "Enter", *k_b = pad ? "B" : "Esc";
        float hw = 0, g6 = roundf(6 * scale), g22 = roundf(22 * scale);
        if (a_hint) hw += look::cap_width(k_a, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(a_word)).x + g22;
        if (wn.notes) hw += scroll_hint_width(pad, scale);
        hw += look::cap_width(k_b, scale, pad) + g6 + ImGui::CalcTextSize(menu_text(UI_UPD_HINT_CLOSE)).x;
        float x = b.x - pad_x - hw, cy = b.y - foot * 0.5f - roundf(4 * scale);
        if (a_hint) hint(dl, x, cy, k_a, pad, a_word, scale);
        if (wn.notes) scroll_hint(dl, x, cy, pad, scale);
        hint(dl, x, cy, k_b, pad, UI_UPD_HINT_CLOSE, scale);
    } else {   // Classic: the same parts in plain ImGui, a Close button at the bottom
        ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", title);
        ImGui::Separator();
        const float bottom = ImGui::GetFrameHeight() + gs.ItemSpacing.y * 2 + gs.WindowPadding.y;
        for (int i = 0; i < wn.highlight_count; i++) {
            const UpdHighlight &hl = wn.highlight[i];
            ImGui::PushID(i);
            ImGui::Bullet();
            ImGui::SameLine();
            ImGui::TextUnformatted(hl.title);
            if (g_wn_try_ok[i]) {
                ImGui::SameLine();
                if (ImGui::SmallButton(menu_text(UI_WN_TRY))) chosen = i;
                if (i == start) first_id = ImGui::GetItemID();
            }
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", g_wn_text[i]);
            ImGui::PopStyleColor();
            ImGui::Unindent();
            ImGui::PopID();
        }
        if (wn.people_count) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", thanks);
            ImGui::SameLine();
            credits = ImGui::SmallButton(menu_text(UI_MENU_TAB_CREDITS));
            credits_id = ImGui::GetItemID();
            const std::string &people = people_line(wn, ImGui::GetFont(), ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x);
            ImGui::TextWrapped("%s", people.c_str());
        }
        ImGui::Spacing();
        if (wn.notes) {
            float nh = ImGui::GetContentRegionAvail().y - bottom;
            if (nh > fs * 3) wn_notes(wn, ImVec2(ImGui::GetContentRegionAvail().x, nh), scale, false);
        }
        ImGui::SetCursorPosY(wh - ImGui::GetFrameHeight() - gs.WindowPadding.y);
        // the mouse closes it at any time; A, Enter and Space only once armed, as Try it (below)
        close = ImGui::Button(menu_text(UI_UPD_HINT_CLOSE), ImVec2(roundf(200 * scale), 0)) &&
                (g_wn_armed || ImGui::IsMouseReleased(ImGuiMouseButton_Left));
        if (!first_id && !credits_id) first_id = ImGui::GetItemID();
    }
    // The cursor stays in this window: at the opening, and whenever it is not on one of its items (on F1 behind
    // it, an A would press one of F1's rows). With no Try it, the Credits link takes it; with neither (no contributors),
    // Classic's Close button, and in the Game look nothing here takes A.
    ImGuiContext *g = ImGui::GetCurrentContext();
    if (!first_id || (g_wn_cursor == kCreditsLink && credits_id)) first_id = credits_id;
    if (first_id && (g_wn_new || g->NavWindow != ImGui::GetCurrentWindow() || !g->NavId)) {
        ImGui::SetFocusID(first_id, ImGui::GetCurrentWindow());
        // shown at once, whatever was used last: at the title screen nothing has been pressed yet, and with the cursor
        // hidden ImGui spends the first A on showing it, so Try it would take two presses
        if (g_wn_new) g->NavCursorVisible = true;
    }
    // not in the frame it opened: F1's B that comes back to it is still down as a fresh press
    if (!g_wn_new && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) close = true;
    g_wn_new = false;
    if (!g_wn_armed) {
        const bool down = ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown) || ImGui::IsKeyDown(ImGuiKey_Enter) ||
                          ImGui::IsKeyDown(ImGuiKey_Space) || ImGui::IsKeyDown(ImGuiKey_KeypadEnter);
        if (down) g_wn_up_since = -1;
        else if (g_wn_up_since < 0) g_wn_up_since = ImGui::GetTime();
        else if (ImGui::GetTime() - g_wn_up_since >= 0.4) g_wn_armed = true;
        if (!g_wn_armed) chosen = -1, credits = false;   // a press of the burst that was going on when it opened
    }
    ImGui::End();
    if (chosen >= 0) try_it(wn.highlight[chosen], chosen);
    else if (credits) to_credits();
    else if (close) close_whats_new("closed");
}
