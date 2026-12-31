// The in-game menu core: Dear ImGui state, the event queue the window adapter fills, gamepad navigation, the Vulkan back
// end on our device and the menu's pages. Free of any window system (menu.h). ImGui runs on the present path only,
// under gfx_present.c's present lock; the event functions only queue.
//
// The Vulkan set-up follows LAS Recomp's runtime/nvn/vulkan/imgui_glue.cpp (https://github.com/peiikai/LASRecomp @
// da35b83a9611d046a9a681aae668d7085954d37f, MIT, Copyright (c) 2026 Peiikai): dynamic rendering into the swapchain
// image, an internal descriptor pool, vertex buffers rotated over more frames than are in flight.
//
// The look (colours, rounding, the tab bar with L / R and Q / E, the window over a dimmed game) follows
// SavageWindRecomp's runtime/ui/menu.mm (https://github.com/Revivedx/SavageWindRecomp @
// 575ad88e02f9a89a9a885d90039d48af33c982f4, MIT, Copyright (c) 2026 Revivedx and the Savage Wind Recomp contributors,
// Copyright (c) 2026 Peiikai); the pages are rows of option_rows.cpp.
#include <algorithm>
#include <atomic>
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"   // SetFocusID, NavCursorVisible
#include "ui/menu_nav.h"
#include "backends/imgui_impl_vulkan.h"
#include "ui/binds_page.h"
#include "ui/coop_rows.h"
extern "C" {
#include "input_glyphs.h"
}
#include "ui/menu_look.h"
#include "ui/option_rows.h"
#include "ui/catalog_ask.h"
#include "ui/catalog_file.h"
#include "ui/catalog_queue.h"
#include "ui/catalog_replace.h"
#include "ui/mods_page.h"
#include "ui/catalog_covers.h"
#include "ui/catalog_window.h"
#include "ui/saves_ask.h"
#include "ui/spoils_panel.h"
#include "ui/button_caps.h"
#include "ui/game_font.h"
#include "ui/ui_pieces.h"
#include "ui/update_ui.h"
#include "ui/mod_box.h"
#include "ui/screen_page.h"

#include "ui/catalog_hung.h"
#include "ui/catalog_mods_off.h"
#include "ui/catalog_safestart.h"

extern "C" {
#include "builtin_mods.h"
#include "cfg.h"
#include "clipboard_text.h"
#include "coop_couch.h"
#include "plan_challenge.h"   // the test plan's challenges line
#include "plan_cond.h"   // the test plan's until / press / skipif / again conditions
#include "plan_log.h"    // ... and the log: condition
#include "cheats.h"
#include "credits.h"
#include "mod_catalog_queue.h"
#include "mod_file_list.h"
#include "mod_found.h"
#include "mod_boot.h"
#include "mod_library.h"
#include "ov.h"
#include "mods.h"
#include "mod_settings.h"
#include "mod_menu.h"
#include "mod_data_pages.h"
#include "gfx.h"
#include "input.h"
#include "input_map.h"
#include "input_wsys.h"
#include "pad_choice.h"
#include "perfmon.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include "mod_state.h"
#include "mod_whole.h"
#include "swkbd.h"
#include "sysinfo.h"
#include "target_lines.h"
#include "feats.h"
#include "test_hooks.h"
#include "bug_report.h"
#include "screenshot.h"
#include "ui/menu.h"
#include "ui_text.h"
#include "update_check.h"
#include "shader_prepare.h"
#include "mod_events.h"
#include "game_field.h"
#include "mod_draw.h"
#include "mod_screen.h"
#include "mod_texts.h"
// host.h and vk.h pull in cpu.h, which is C only: the functions the menu needs from them, as declared there.
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int vk_hdr_active(void);
void vk_queue_lock(void);
void vk_queue_unlock(void);
void res_sizes(unsigned out[2], unsigned scene[2]);
int res_output_fits(unsigned w, unsigned h);
double frame_step_limit_hz(void);
float res_ui_fit(void);
void gfx_fit_rect(int cw, int ch, int dw, int dh, int out[4]);
const char *vk_upscale_mode(void);   // vk_upscale.c: the mode the upscaler last ran in ("DLAA", "Native AA", "Quality", ...); NULL while off
const char *vk_upscale_started(void);   // vk_upscale.c: the temporal upscaler chosen at start ("dlss", "fsr4", "fsr3"), NULL none
UiTextId vk_upscale_why(const char *chosen);   // vk_upscale.c: why chosen is not running, UI_TEXT_COUNT when nothing to say
int rt_day_length_state(void);
int rt_battle_results_available(void);
int rt_battle_music_available(void);
extern int vk_mirror_on;   // vk_memory.c: pools used as buffers get a device-local mirror (discrete GPU, or XCX_MEMORY=mirror|verify)
extern const char rt_game_name[];   // the game version shown, "2.0.0" (tools/build_game.py)
extern const char rt_port_version[];
// audren.h pulls in cpu.h through host.h: the one call the Sound tab needs from it, as declared there.
enum { AUDIO_DEVICE_NAME_MAX = 256 };
int audio_output_devices(char (*names)[AUDIO_DEVICE_NAME_MAX], int max);
int rt_grass_available(void);
int rt_objlod_available(void);
int rt_objlod_status(float *now_m, float *max_m, float *busy_ms, float *budget_ms);
int rt_crowd_available(void);
int rt_effects_available(void);   // vk_exec_draw.c: the Effects rows apply on this build
int sim_online_available(void);   // sim_online.c
int online_coop_available(void);  // online_route.c: a co-op add-on registered (Co-op and Hybrid)
int online_kept_out(int mode);    // online_route.c: a mod that runs is not for that Online mode
int sim_online_pending(void);     // sim_online.c: a change of the Online mode row waits: 1 for the title, 2 the next start
int online_addon_serves_squad(void);  // online_route.c: the add-on serves Quick Assignment and squad tasks
int online_mode_setting(void);  // online_route.c: the Online mode as set (ONLINE_* = the row's order)
int coop_addon_registered(void);  // coop_addon.c: the built-in co-op add-on is on
int playtime_get(uint64_t *total_s, uint64_t *session_s);   // playtime.c: the Game tab's Stats window
}

// Roboto Medium (Apache-2.0, ui/fonts/LICENSE-Roboto.txt) with Latin and Cyrillic glyphs.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"   // #embed in C++
static const unsigned char roboto_ttf[] = {
#embed "fonts/Roboto-Medium.ttf"
};
#pragma clang diagnostic pop

// ---- open state, any thread
static std::atomic<int> g_open;     // the menu is open
static std::atomic<int> g_reset;    // opened or closed since the last laid-out frame: drop stale input
// The Quit Game prompt (menu_quit_prompt) is up in place of the menu: 1 it opened the menu state and closes it with No,
// 2 it came up over the open menu and No returns there. Closing the menu ends it.
static std::atomic<int> g_quit;
// The menu closed (any thread): the mod catalog's window (ui/catalog_window.h), which lives on the menu's thread, goes
// too at the next frame, so F1 opens on the F1 menu again.
static std::atomic<int> g_catalog_close;
// The prompt that asks for the two controllers (menu_pads_prompt), as g_quit: 1 it opened the menu state, 2 it came up
// over the open menu.
static std::atomic<int> g_pads;
static std::atomic<int> g_pads_row;   // frames until the cursor is back on the row the prompt came from: the menu coming back
                                      // puts it on the first tab in its first frame
static std::atomic<int> g_pads_new;   // it has just come up: start at its first question

// g_open, the input block and the log line change together under open_lock, so they cannot disagree when the window thread
// (F1, Esc), the polling thread (combo) and the present path (Continue, B) race.
static PlatMutex open_lock = PLAT_MUTEX_INIT;

// want 0 or 1 sets the state; -1 flips it. Returns the new state.
static int change_open(int want) {
    plat_mutex_lock(&open_lock);
    int open = want < 0 ? !g_open.load() : want;
    if (g_open.load() != open) {
        g_open.store(open);
        if(!open)mod_ui_interaction(0);
        if (!open) g_quit.store(0), g_catalog_close.store(1);
        if (!open && g_pads.exchange(0)) input_pads_done();   // closed over its prompt (F1)
        g_reset.store(1);
        input_menu(open);
        rt_log("menu: %s", open ? "open" : "closed");
    }
    plat_mutex_unlock(&open_lock);
    return open;
}

static void set_open(int open) { change_open(open); }

static int g_failed_flag();
static std::atomic<int> g_text;   // a text entry is up (menu_text_begin): it takes the input and the overlay
extern "C" int menu_is_open(void) { return g_open.load(std::memory_order_relaxed); }
#ifndef _WIN32
extern "C" void gfx_window_sdl_text_input(int on);   // gfx_window_sdl.c: SDL text input on or off
static void sdl_typing(int want) {   // on or off as the menu needs it; the present path only
    static int typing;
    if (want != typing) gfx_window_sdl_text_input(want), typing = want;
}
#endif
extern "C" int menu_text_active(void) { return g_text.load(std::memory_order_relaxed) || coop_rows_waiting(); }
// XCX_FAKE_PAD: a test run takes no keyboard (the window layers leave the menu's keys alone, the events are dropped)
extern "C" int menu_keys_off(void) { return TEST_HOOKS_ON() && input_fake_pad_on(); }
extern "C" void menu_toggle(void) {   // not over a text entry: the game is waiting for its answer
    if (!g_failed_flag() && !menu_text_active()) change_open(-1);
}

// L+R+ZL+ZR held (input_quit_gate): the prompt blocks the game's input like the menu. Not over a text entry.
extern "C" void menu_quit_prompt(void) {
    if (g_failed_flag() || menu_text_active() || g_quit.load()) return;
    g_quit.store(g_open.load() ? 2 : 1);
    g_reset.store(1);   // the held combination does not press anything in the prompt
    change_open(1);
    rt_log("menu: quit prompt");
}

static std::atomic<int> g_hotkey;   // a MENU_KEY_ for the present path (hotkey_tick), which alone knows the menu's tab
extern "C" void menu_hotkey(int which) {
    if (!g_failed_flag() && !menu_text_active()) g_hotkey.store(which);
}

extern "C" void menu_pads_prompt(void) {
    if (g_failed_flag() || menu_text_active() || g_quit.load() || g_pads.load()) return;
    g_pads_new.store(1);
    g_pads.store(g_open.load() ? 2 : 1);
    g_reset.store(1);
    change_open(1);
    rt_log("menu: controllers prompt");
    if (coop_couch_split()) gfx_window_ask_focus();   // Enter answers for the keyboard: it has to come here
}

// ---- events from the window adapter, queued while the menu is open; the present path hands them to ImGui
enum { EV_KEY, EV_POS, EV_BUTTON, EV_WHEEL, EV_FOCUS, EV_CHAR, EV_MAX = 256 };
struct Ev { int type, a, b; float x, y; };
static PlatMutex ev_lock = PLAT_MUTEX_INIT;
static Ev ev_q[EV_MAX];
static int ev_n;

static void push(Ev e) {
    if (!menu_is_open() && !menu_text_active()) return;
    plat_mutex_lock(&ev_lock);
    if (e.type == EV_POS && ev_n && ev_q[ev_n - 1].type == EV_POS) ev_q[ev_n - 1] = e;   // only the newest position
    else if (ev_n < EV_MAX) ev_q[ev_n++] = e;
    plat_mutex_unlock(&ev_lock);
}

extern "C" void menu_event_key(int key, int down) { push({EV_KEY, key, down, 0, 0}); }
extern "C" void menu_event_mouse_pos(float x, float y) { push({EV_POS, 0, 0, x, y}); }
extern "C" void menu_event_mouse_button(int button, int down) { push({EV_BUTTON, button, down, 0, 0}); }
extern "C" void menu_event_wheel(float dx, float dy) { push({EV_WHEEL, 0, 0, dx, dy}); }
extern "C" void menu_event_focus(int focused) { push({EV_FOCUS, focused, 0, 0, 0}); }
extern "C" void menu_event_char16(unsigned c) { push({EV_CHAR, (int)c, 0, 0, 0}); }   // Windows WM_CHAR
extern "C" void menu_event_text(const char *utf8) {
    uint16_t u[64];
    size_t n = swkbd_utf8_to_utf16(utf8, u, sizeof u / sizeof *u);
    for (size_t i = 0; i < n; i++) push({EV_CHAR, u[i], 0, 0, 0});
}

// The device the player last pressed something on: the button caps of the tab band and the footer show its buttons (a
// pad's) or keys. ImGui's own NavInputSource changes only on cursor moves, not on L / R.
static bool g_pad_last;
static bool g_mouse_last;   // the last press outside a pad was a mouse button, not a key
extern "C" int menu_pad_last(void) { return g_pad_last; }
extern "C" int menu_mouse_last(void) { return g_mouse_last && !g_pad_last; }

static void drain_events(ImGuiIO &io) {
    Ev q[EV_MAX];
    plat_mutex_lock(&ev_lock);
    int n = ev_n;
    for (int i = 0; i < n; i++) q[i] = ev_q[i];
    ev_n = 0;
    plat_mutex_unlock(&ev_lock);
    for (int i = 0; i < n; i++) {
        const Ev &e = q[i];
        switch (e.type) {
        case EV_KEY: io.AddKeyEvent((ImGuiKey)e.a, e.b != 0); if (e.b) g_pad_last = g_mouse_last = false; break;
        case EV_POS: io.AddMousePosEvent(e.x, e.y); break;
        case EV_BUTTON: io.AddMouseButtonEvent(e.a, e.b != 0); if (e.b) g_pad_last = false, g_mouse_last = true; break;
        case EV_WHEEL: io.AddMouseWheelEvent(e.x, e.y); break;
        case EV_FOCUS:
            io.AddFocusEvent(e.a != 0);
            if (e.a) mod_found_again(), mod_file_list_again();   // back from the browser: a mod may have been downloaded
            break;
        case EV_CHAR: io.AddInputCharacterUTF16((ImWchar16)e.a); break;
        }
    }
}

// ---- gamepad navigation: the Switch buttons of our SDL3 gamepad to ImGui's gamepad keys. Nintendo layout: A (east)
// activates, B (south) cancels.
static const struct { int bit; ImGuiKey key; } pad_keys[] = {
    {B_A, ImGuiKey_GamepadFaceDown}, {B_B, ImGuiKey_GamepadFaceRight}, {B_X, ImGuiKey_GamepadFaceUp},
    {B_Y, ImGuiKey_GamepadFaceLeft}, {B_L, ImGuiKey_GamepadL1}, {B_R, ImGuiKey_GamepadR1},
    {B_ZL, ImGuiKey_GamepadL2}, {B_ZR, ImGuiKey_GamepadR2}, {B_LEFT, ImGuiKey_GamepadDpadLeft},
    {B_UP, ImGuiKey_GamepadDpadUp}, {B_RIGHT, ImGuiKey_GamepadDpadRight}, {B_DOWN, ImGuiKey_GamepadDpadDown},
    {B_MINUS, ImGuiKey_GamepadBack},   // View / -: the mod page's More by (ImGui's own navigation leaves it alone)
    {B_STICK_L, ImGuiKey_GamepadL3}, {B_STICK_R, ImGuiKey_GamepadR3},   // the mod page's large picture; ImGui leaves both alone
};
static uint64_t pad_prev;   // buttons at the last frame; a button held when the menu opened counts once released
static int stick_dir = -1;  // the D-pad button the left stick holds, -1 none
static float stick_x, stick_y;   // the left stick after its dead zone, y up (menu_left_stick)
extern "C" int menu_left_stick(float *x, float *y) { return *x = stick_x, *y = stick_y, stick_dir >= 0; }

// The left stick moves the cursor as the D-pad does (ImGui's own stick handling only scrolls the page): past half way
// it holds the D-pad direction of its larger axis, kept until that axis falls under 0.35; ImGui repeats a held one.
static int stick_to_dpad(int32_t lx, int32_t ly) {
    float x = lx / 32767.0f, y = ly / 32767.0f;   // y up
    float along = stick_dir == B_LEFT ? -x : stick_dir == B_RIGHT ? x : stick_dir == B_UP ? y : stick_dir == B_DOWN ? -y : 0;
    if (stick_dir >= 0 && along > 0.35f) return stick_dir;
    if (fmaxf(fabsf(x), fabsf(y)) < 0.5f) return -1;
    return fabsf(x) > fabsf(y) ? (x < 0 ? B_LEFT : B_RIGHT) : (y > 0 ? B_UP : B_DOWN);
}

static void pad_events(ImGuiIO &io, int reset) {
    uint64_t b;
    int32_t lx, ly, ry;
    int have = input_pad_read(&b, &lx, &ly, &ry);
    if (have) io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    else io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    stick_dir = stick_to_dpad(lx, ly);
    if (stick_dir >= 0) b |= 1ull << stick_dir;
    // The right stick, as ImGui's analog keys: ImGui does nothing with them itself, the windows with notes scroll by them
    // (update_ui.cpp notes_scroll) and the mod page steps by them. Past a dead zone of our own, since the player's setting
    // may be 0. Each key is sent once a frame: ImGui takes one change of a key a frame and keeps the others for later ones.
    int16_t raw[4];
    int32_t sh[4];
    const int sticks = input_pad_sticks(raw, sh);
    const auto axis = [&io](float v, ImGuiKey minus, ImGuiKey plus) {
        const float push = fmaxf(fminf(fabsf(v), 1.0f) - 0.2f, 0.0f) / 0.8f, m = v < 0 ? push : 0, p = v > 0 ? push : 0;
        io.AddKeyAnalogEvent(minus, m > 0, m);
        io.AddKeyAnalogEvent(plus, p > 0, p);
    };
    const float side = sticks ? sh[2] / 32767.0f : 0, tilt = ry / 32767.0f;   // right +, up +
    axis(tilt, ImGuiKey_GamepadRStickDown, ImGuiKey_GamepadRStickUp);
    axis(side, ImGuiKey_GamepadRStickLeft, ImGuiKey_GamepadRStickRight);
    // the hints go to the controller as the stick is pushed, like a button's press: one held or drifting doesn't keep them
    static bool pushed;
    const bool was = pushed;
    pushed = fmaxf(fabsf(tilt), fabsf(side)) > (was ? 0.4f : 0.5f);
    if (pushed && !was && !reset) g_pad_last = true;
    if (reset) {
        stick_x = stick_y = 0;
        pad_prev = b;
        int source, family, layout;   // the hints start with the device the player last used (Minus + Plus opens it)
        static InputMap map;
        input_glyph_snapshot(&source, &family, &layout, &map);
        g_pad_last = source == GLYPH_SOURCE_PAD;
        g_mouse_last = false;   // a key or a pad opens the menu, never the mouse; that press does not come through here
        return;
    }
    for (const auto &k : pad_keys) {
        uint64_t m = 1ull << k.bit;
        if ((b ^ pad_prev) & m) io.AddKeyEvent(k.key, (b & m) != 0);
        if (b & ~pad_prev & m) g_pad_last = true;
    }
    pad_prev = b;
    stick_x = sticks ? sh[0] / 32767.0f : 0, stick_y = sticks ? sh[1] / 32767.0f : 0;
}

// ---- ImGui and its Vulkan back end (present path)
static int g_ctx_ok;              // context made
static std::atomic<int> g_failed; // set-up failed for good (the menu stays closed)
static int g_failed_flag() { return g_failed.load(std::memory_order_relaxed); }
static int g_vk_ok;               // back end initialised for g_vk_fmt
static VkFormat g_vk_fmt;
static float g_font_scale;        // the scale of the uploaded font atlas; 0 when none is uploaded
static const char *g_font_lang;   // the menu language the font atlas was built for
static const char *g_font_game_lang;   // keyboard labels follow game text independently
static uint32_t g_font_mod_texts;       // and the pages of mods: which state of their texts it has
static float g_style_scale;       // the scale the two styles below were last sized for
static ImGuiStyle g_base_style;   // the menu's style at 1080 lines: Menu style Classic, and every other window
static ImGuiStyle g_game_style;   // the same for Menu style Game: the menu and its quit prompt only
static ImGuiStyle g_base_scaled, g_game_scaled;   // the two at the current scale
static int g_style_game = -1;     // the Menu style of the last frame
static uint64_t g_last_ns;
static uint64_t g_cost_ns, g_cost_frames;   // CPU time of layout and recording while open, logged per 600 frames

// Sizes are tuned for 1080 lines and follow the window's height; under 720 lines they stay at the 720 size.
static float menu_scale(uint32_t h) { return (h >= 720 ? h : 720) / 1080.0f; }

// The menu's earlier look (Menu style Classic): dark navy panels, rounded corners, cyan accents.
static void style_init_classic(ImGuiStyle &s) {
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 14; s.FrameRounding = 8; s.GrabRounding = 8; s.TabRounding = 8; s.ChildRounding = 10;
    s.WindowPadding = ImVec2(28, 22); s.FramePadding = ImVec2(14, 8); s.ItemSpacing = ImVec2(14, 12);
    s.WindowBorderSize = 0; s.ScrollbarSize = 18;
    ImVec4 *c = s.Colors;
    ImVec4 cyan(0.35f, 0.86f, 0.96f, 1), teal(0.11f, 0.33f, 0.45f, 1);
    c[ImGuiCol_WindowBg] = ImVec4(0.03f, 0.06f, 0.10f, 0.94f);
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_Text] = ImVec4(0.92f, 0.96f, 1.00f, 1);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.62f, 0.68f, 1);
    c[ImGuiCol_Button] = ImVec4(0.07f, 0.15f, 0.22f, 1);
    c[ImGuiCol_ButtonHovered] = teal;
    c[ImGuiCol_ButtonActive] = ImVec4(0.10f, 0.50f, 0.64f, 1);
    c[ImGuiCol_Tab] = ImVec4(0.06f, 0.12f, 0.18f, 1);
    c[ImGuiCol_TabHovered] = teal;
    c[ImGuiCol_TabSelected] = ImVec4(0.10f, 0.29f, 0.41f, 1);
    c[ImGuiCol_TabSelectedOverline] = cyan;
    c[ImGuiCol_NavCursor] = cyan;
    c[ImGuiCol_Separator] = ImVec4(0.20f, 0.32f, 0.40f, 1);
}

// Menu style Game, the game's own menu look (ui/menu_look.h): square corners, the game's slate body, cyan only for labels and the cursor.
// The main window and its rows draw their shapes themselves; these colors are for every other ImGui widget (the Mods
// page, prompts, popups).
static void style_init_game(ImGuiStyle &s) {
    ImGui::StyleColorsDark(&s);
    s.WindowRounding = 0; s.FrameRounding = 0; s.GrabRounding = 0; s.TabRounding = 0; s.ChildRounding = 0;
    s.PopupRounding = 0; s.ScrollbarRounding = 0;
    s.WindowPadding = ImVec2(28, 22); s.FramePadding = ImVec2(14, 8); s.ItemSpacing = ImVec2(14, 12);
    s.WindowBorderSize = 0; s.PopupBorderSize = 1; s.ScrollbarSize = 18;
    ImVec4 *c = s.Colors;
    auto col = [](ImU32 u) { return ImGui::ColorConvertU32ToFloat4(u); };
    ImVec4 label = col(look::kLabel), plate = col(look::kPlate), hover = col(look::kPlateHover);
    c[ImGuiCol_WindowBg] = col(IM_COL32(15, 18, 26, 240));
    c[ImGuiCol_PopupBg] = col(IM_COL32(20, 25, 34, 250));
    c[ImGuiCol_Border] = col(IM_COL32(126, 219, 229, 70));
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_Text] = col(look::kText);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.62f, 0.68f, 1);
    c[ImGuiCol_Button] = plate;
    c[ImGuiCol_ButtonHovered] = hover;
    c[ImGuiCol_ButtonActive] = col(look::kCursor);
    c[ImGuiCol_FrameBg] = plate;
    c[ImGuiCol_FrameBgHovered] = hover;
    c[ImGuiCol_FrameBgActive] = col(look::kCursor);
    c[ImGuiCol_Header] = col(look::kCursor);
    c[ImGuiCol_HeaderHovered] = hover;
    c[ImGuiCol_HeaderActive] = col(look::kTabOn);
    c[ImGuiCol_CheckMark] = col(look::kRim);
    c[ImGuiCol_SliderGrab] = label;
    c[ImGuiCol_SliderGrabActive] = col(look::kRim);
    c[ImGuiCol_Tab] = col(look::kBand);
    c[ImGuiCol_TabHovered] = hover;
    c[ImGuiCol_TabSelected] = col(look::kTabOn);
    c[ImGuiCol_TabSelectedOverline] = col(look::kRim);
    c[ImGuiCol_NavCursor] = col(look::kRim);
    c[ImGuiCol_Separator] = col(IM_COL32(126, 219, 229, 70));
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = plate;
    c[ImGuiCol_ScrollbarGrabHovered] = hover;
    c[ImGuiCol_ScrollbarGrabActive] = col(look::kTabOn);
}

static void make_context(void) {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    menu_nav_setup();
    io.BackendPlatformName = "xcx_menu";
#ifndef _WIN32   // Windows: Dear ImGui's own handlers use the system clipboard; elsewhere it keeps text of its own
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    pio.Platform_GetClipboardTextFn = [](ImGuiContext *) { return clipboard_text_get(); };
    pio.Platform_SetClipboardTextFn = [](ImGuiContext *, const char *text) { clipboard_text_set(text); };
#endif
    style_init_classic(g_base_style);
    style_init_game(g_game_style);
    ImGui::GetStyle() = g_base_style;
    g_ctx_ok = 1;
}

static VkDevice g_vk_dev;

static void vk_down(void) {
    if (!g_vk_ok) return;
    spoils_panel_down(g_vk_dev);
    catalog_covers_down(g_vk_dev);
    ImGui_ImplVulkan_Shutdown();
    g_vk_ok = 0;
    g_font_scale = 0;
}

static int vk_up(const MenuTarget *t) {
    if (g_vk_ok && g_vk_fmt == t->format) return 1;
    if (g_vk_ok) {   // the swapchain changed format: pipelines for the new one
        vk_queue_lock();
        vkQueueWaitIdle(t->queue);
        vk_queue_unlock();
        vk_down();
    }
    ImGui_ImplVulkan_InitInfo ii = {};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = t->instance;
    ii.PhysicalDevice = t->phys;
    ii.Device = t->device;
    ii.QueueFamily = t->queue_family;
    ii.Queue = t->queue;
    // the panel's frame pieces take a set each, and so does a cover of the mod catalog when its card first shows; 32: the font,
    // the icon sheets and others, with room; and game_font.cpp's button tiles
    ii.DescriptorPoolSize = 16 + GAME_GLYPH_TILES + spoils_panel_pool_need() + catalog_covers_pool_need();
    ii.MinImageCount = 2;
    ii.ImageCount = 4;   // vertex buffers rotate per recorded frame: more than gfx_present.c's 2 frames in flight
    ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ii.UseDynamicRendering = true;
    g_vk_fmt = t->format;
    ii.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ii.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineRenderingCreateInfo.pColorAttachmentFormats = &g_vk_fmt;
    if (!ImGui_ImplVulkan_Init(&ii)) return 0;
    g_vk_ok = 1;
    g_vk_dev = t->device;
    spoils_panel_up(t->phys, t->device, t->queue, t->queue_family, g_vk_fmt);   // the Battle spoils panel's icons, frame
    catalog_covers_up(t->phys, t->device, t->queue, t->queue_family);
    return 1;
}

// Roboto Medium at 26 px per 1080 lines. Merge system glyphs for the active menu, keyboard and native language names.
// Made again when the window height changes; the old texture goes after the queue is idle (CreateFontsTexture).
static const ImWchar kRanges[] = {0x0020, 0x017F, 0x0400, 0x052F, 0x2010, 0x2027, 0};
static const struct { const char *lang; UiTextId name; } kCjk[] = {
    {"ja", UI_MENU_LANGNAME_JA}, {"ko", UI_MENU_LANGNAME_KO}, {"zh-Hans", UI_MENU_LANGNAME_ZH_HANS},
    {"zh-Hant", UI_MENU_LANGNAME_ZH_HANT},
};

// A page is up and its folder's texts were read after the font was made: only the languages whose characters are picked need them.
static bool mod_screen_font_old(const char *game_lang) {
    if (!mod_screen_live() || g_font_mod_texts == mod_texts_version()) return false;
    for (const auto &c : kCjk)
        if (!strcmp(c.lang, game_lang)) return true;
    return false;
}

static int fonts_up(float scale) {
    enum { N = sizeof kCjk / sizeof *kCjk };
    const char *lang = menu_lang();
    const char *game_lang = ui_text_lang(ov_language());
    const uint32_t mod_texts = mod_texts_version();
    ImFontAtlas *fa = ImGui::GetIO().Fonts;
    fa->Clear();
    ImFontConfig fc;
    fc.FontDataOwnedByAtlas = false;
    fa->AddFontFromMemoryTTF((void *)roboto_ttf, (int)sizeof roboto_ttf, 26.0f * scale, &fc, kRanges);
    uint8_t *data[N] = {};
    ImVector<ImWchar> ranges[N];
    int merged = 0;
    // Merge the menu font first so shared Han characters use the selected script. A keyboard
    // in a different language still gets its labels, without loading another full catalog.
    int first = 0;
    for (int i = 0; i < N; i++)
        if (!strcmp(lang, kCjk[i].lang)) first = i;
    for (int step = 0; step < N; step++) {
        int i = (first + step) % N;
        const char *code = kCjk[i].lang;
        char path[512];
        uint64_t size = 0;
        if (!plat_font_path(code, path, sizeof path) || !(data[i] = plat_file_read(path, &size))) continue;
        if (size <= 100) { free(data[i]); data[i] = NULL; continue; }
        merged++;
        ImFontGlyphRangesBuilder b;
        b.AddText(ui_text_in("en", kCjk[i].name));
        if (!strcmp(code, lang)) {
            for (int id = 0; id < UI_TEXT_COUNT; id++) b.AddText(ui_text_in(code, (UiTextId)id));
            // our mods whose words are in their folder: the description, the settings page, what they show in the game, their page
            const char *mods = romfs_mods_dir();
            char files[5][48] = {"library.ini", "mod.json"};
            snprintf(files[2], sizeof files[2], "text/%s.json", code);
            snprintf(files[3], sizeof files[3], "README.%s.md", code);
            snprintf(files[4], sizeof files[4], "CHANGELOG.%s.md", code);
            const char *mod;
            for (int k = 0; mods && (mod = builtin_mods_moved_at(k)); k++)
                for (const char *file : files) {
                    char at[4300];
                    uint64_t n = 0;
                    snprintf(at, sizeof at, "%s/%s/%s", mods, mod, file);
                    char *words = (char *)plat_file_read(at, &n);
                    if (words) b.AddText(words, words + n);
                    free(words);
                }
        }
        if (!strcmp(code, game_lang)) {
            static const UiTextId entry[] = {UI_SWKBD_TITLE, UI_SWKBD_PROMPT, UI_SWKBD_OK, UI_SWKBD_CANCEL,
                                             UI_SWKBD_SPACE, UI_SWKBD_BACKSPACE, UI_SWKBD_SHIFT,
                                             UI_SWKBD_MOMENTARY_SHIFT, UI_UPD_CARD_KIND, UI_UPD_CARD_TITLE,
                                             UI_UPD_CARD_PRESS, UI_UPD_CARD_IMPORTANT, UI_UPD_CARD_READY,
                                             UI_UPD_CARD_READY_LINE, UI_UPD_CARD_READY_PRESS,     // the update cards
                                             UI_COOP_ENDED, UI_COOP_RESTARTING, UI_COOP_YOURS,
                                             UI_COOP_PORT_BUSY};   // the co-op toasts
            for (UiTextId id : entry) b.AddText(ui_text_in(code, id));
            const char *of_mod;   // the texts of the mods with a page
            for (int k = 0; (of_mod = mod_texts_each(k)); k++) b.AddText(of_mod);
        }
        if (!strcmp(code, "zh-Hans"))
            for (int j = 0, n = cheats_count(); j < n; j++) b.AddText(cheats_row(j).name);
        b.BuildRanges(&ranges[i]);
        ImFontConfig mc;
        mc.MergeMode = true;
#ifndef _WIN32
        // platform/linux.c uses NotoSansCJK-Regular.ttc. Its faces match kCjk (JP, KR, SC, TC).
        mc.FontNo = i;
#endif
        mc.FontDataOwnedByAtlas = false;
        fa->AddFontFromMemoryTTF(data[i], (int)size, 26.0f * scale, &mc, ranges[i].Data);
    }
    spoils_panel_font(fa, 26.0f * scale, roboto_ttf, (int)sizeof roboto_ttf, kRanges);   // the item names' and the game's numerals
    vk_queue_lock();   // the upload submits on the queue and waits for it
    int ok = ImGui_ImplVulkan_CreateFontsTexture();
    vk_queue_unlock();
    fa->ClearInputData();   // the glyphs are in the texture: the font files and the pixels are not needed again
    fa->ClearTexData();
    for (uint8_t *d : data) free(d);
    rt_log("menu: font atlas at %.1f px, language names from %d of %d system fonts", 26.0f * scale, merged, (int)N);
    g_font_lang = lang;
    g_font_game_lang = game_lang;
    g_font_mod_texts = mod_texts;
    g_font_scale = ok ? scale : 0;
    return ok;
}

extern "C" void menu_vk_release(void) {
    mod_menu_invalidate();
    mod_ui_interaction(0);
    if (g_ctx_ok) vk_down();
}

// ---- test hooks
// XCX_MENU_TEST=<frame>[:<frames per page>]: at that presented frame the menu opens on its first tab; each tab stays
// <frames per page> frames (default 30) and its last frame's swapchain image goes to XCX_MENU_TEST_DIR (default: the
// working directory) as menu-test-<frame>-<page>.png; after the last tab the menu closes.
// XCX_MENU_TEST_SET=<frame>:<key>=<value>[,<key>=<value>...][;<frame>:...]: cfg_set of each key (XCX_ prefix
// optional) at that presented frame; changes live settings with no input, menu open or not. xcx.ini is written only by
// the pseudo-key SAVE=1 (cfg_save, as a row change does; a failed write shows the menu's save note).
// XCX_BUG_REPORT_TEST=<frame>[:save]: at that presented frame, what "Make a bug report" does (with the save for :save,
// whatever the opt-in row says), without opening the folder; the Advanced tab then scrolls to the button, so an
// XCX_MENU_TEST page shot after it shows the zip's path.
// XCX_MENU_TEST_CAL=<plan file> (a test hook, test_hooks.h; docs/testing.md has every line): a test plan, one action
// per line, all in one boot. It starts at presented frame 600 (XCX_MENU_TEST_CAL_AT changes it); after its last line
// the test's XCX_INI is written (without one, no settings file is: cfg_hold_saves) and the game quits, unless the plan
// says "stay". The user's input does not reach the menu while a
// plan runs, unless it presses buttons itself (button, padpress, enter, click, challenges: then the fake pad drives the menu). Lines:
//   step <name> <what it checks>   a new step: logged ("menu: test step <i>/<n> <name>: <what>"), the menu opens on
//                                  Controls (not after "nomenu"), and the step shows at the top left (plan_draw)
//   count <first> <total>          number the steps from <first> out of <total> (one suite over several boots)
//   title <text>, show <KEY>...    the box's title, and settings whose live values it lists
//   boxscale <percent>, runpct <n> the box's size; "<n>% of the run done" in it
//   nomenu, stay                   steps leave the menu as it is; the game keeps running after the last line
//   set <key>=<value>              cfg_set (XCX_ optional); the value "-" resets the key (cfg_reset)
//   pad <lx> <ly> <rx> <ry>        the fake pad's raw sticks from now on (XCX_FAKE_PAD, input_fake_pad_set)
//   wobble <axis 0..3> <amp>       that axis alternates by +-amp every 3 frames (input_fake_pad_wobble)
//   unplug, plug                   the fake pad goes away / comes back (input_fake_pad_plug)
//   cal [nowait], calwait          the Calibrate button's action; the plan waits for it and the settings write,
//                                  or with nowait goes on at once (calwait waits later)
//   clear                          what the Clear stick calibration button does
//   world <seconds>                wait until that long after a save started loading (the title seen first)
//   scriptdone <seconds>           wait until XCX_INPUT_SCRIPT has no untimed press left, then that long
//   wait <frames>, close           wait that many presented frames; close the menu
//   probe <label>                  log the pad's raw and shaped sticks ("menu: test probe <label>: ...")
//   shot <label>                   this frame to XCX_MENU_TEST_DIR as menu-shot-<step>-<name>-<label>.png
//   hideui on|off                  skip the game's UI draws and the step box, for clean pictures
//   challenges perfect|good|miss|off  from here on, B by itself at the time that gives a fight's button challenges that
//                                  result; button and press lines wait while one is up; logs each (plan_challenge.h)
//   until <cond> [<frames>]        wait until the condition holds, at most <frames> (default 600); logs
//                                  "menu: test until <cond>: met after N frames" or "... timed out after N frames"
//   press <BUTTON> <every> <cond> [<frames>]  press the button every <every> frames (8 at least) until the
//                                  condition holds (checked every frame), at most <frames> (default 600); no press
//                                  while it holds but waits out its /n frames; logs as until with the press count
//   skipif <cond> <label>          when the condition holds now, go on after "label <label>" (forward only)
//   again <cond> <label> [<times>]  when the condition holds now, go back to after the nearest "label <label>" above in
//                                  this step, at most <times> times (default 200); a shot done again gets "-2", "-3"...
//   label <name>                   a place skipif and again can go to; does nothing itself
//                                  Conditions: flag:<bits>:<index><op><value> (op = == != >= <= > <; '=' is ==),
//                                  event<op><value> (the game's event state: 0 normal play, 1 field talk, 2+ cutscene),
//                                  log:<regex> (until and press: a line written to the log after the wait began
//                                  matches it; \s for a space, \x7c for '|', \x26 for '&', \x2f for '/'),
//                                  battle, target, part, dist, hp, foehp, foehpleft, tp, cursor, art:<id>, buff:<row>,
//                                  decoy, hits, clock, challenge, ring (a fight as the leader is in it) or
//                                  near:<x>,<z> with <op><value>
//                                  (docs/testing.md has each),
//                                  or several joined by '&' (all hold) and '|' (any holds; '&' binds tighter); a
//                                  trailing /<n> means it must hold n frames
//                                  in a row (event==0/90: no talk for 1.5 s at 60 fps). A line that is not one of
//                                  these shapes is refused at the start, as any line not understood
//   tab <name>|off                 open the menu on that tab (kTabIds), or close it
//   focus <XCX_KEY>                the cursor on that row; a row the open tab lacks is looked for on the next tabs
//   button <NAME>[+<NAME2>] [n]    Switch button(s) held n frames on the fake pad (default 6)
//   padpress <label>[ @n]          the cursor steered to the item shown as <label> with the fake pad's D-pad, then A
//   enter                          a pretend press of the Enter key on the selected item (no controller needed)
//   click <XCX_KEY> left|right     a pretend mouse click on that row's arrow, where it was drawn (needs XCX_MENU_GEOM=1)
// Any other line goes to a hook another file added (test_plan_op).
enum { TAB_DISPLAY, TAB_GRAPHICS, TAB_GAME, TAB_SOUND, TAB_CONTROLS, TAB_ADVANCED, TAB_MODS, TAB_CREDITS, TAB_CHEATS,
       TAB_COUNT };
static int g_tab_request = -1;  // select this tab at the next layout; -1 none
enum { TEST_PAGE_FRAMES = 30, TEST_SETS = 16 };
struct TestSet { uint64_t frame; char key[64], value[64]; };
static struct {
    int parsed;
    uint64_t at;          // XCX_MENU_TEST frame; 0 none
    uint64_t per_page;
    uint64_t opened;      // the frame the hook opened the menu; 0 not yet
    int page;             // the tab being shot; -1 none
    TestSet sets[TEST_SETS];
    int n_sets, next_set; // XCX_MENU_TEST_SET, in frame order
    uint64_t report_at;   // XCX_BUG_REPORT_TEST frame; 0 none or done
    bool report_save;
    int cal_running;      // a calibration the test plan started has not ended
    int cal_shot;         // 1: this frame goes to menu-cal-<step>-<name>-<n>.png
} g_test = {0, 0, 0, 0, -1, {}, 0, 0, 0, false, 0, 0};
// the test plan (below, with the menu's state it drives)
static void plan_parse(void);
static bool plan_running(void);
static bool plan_in_step(void);

static void test_parse(void) {
    g_test.parsed = 1;
    if (const char *e = cfg_get("XCX_MENU_TEST")) {
        long long at = atoll(e), per = 0;
        if (const char *c = strchr(e, ':')) per = atoll(c + 1);
        g_test.at = at > 0 ? (uint64_t)at : 0;
        g_test.per_page = per > 0 ? (uint64_t)per : TEST_PAGE_FRAMES;
    }
    if (const char *e = cfg_get("XCX_BUG_REPORT_TEST")) {
        long long at = atoll(e);
        g_test.report_at = at > 0 ? (uint64_t)at : 0;
        g_test.report_save = strstr(e, ":save") != nullptr;
    }
    if (TEST_HOOKS_ON()) plan_parse();
    const char *s = cfg_get("XCX_MENU_TEST_SET");
    while (s && *s) {   // groups "<frame>:<key>=<value>,..." separated by ';'
        char *end;
        unsigned long long f = strtoull(s, &end, 10);
        if (*end != ':') break;
        s = end + 1;
        while (*s && *s != ';' && g_test.n_sets < TEST_SETS) {
            size_t n = strcspn(s, ",;");
            const char *eq = (const char *)memchr(s, '=', n);
            if (eq) {
                TestSet &t = g_test.sets[g_test.n_sets++];
                t.frame = f;
                int kn = (int)(eq - s), vn = (int)(s + n - eq - 1);
                snprintf(t.key, sizeof t.key, "%s%.*s", strncmp(s, "XCX_", 4) ? "XCX_" : "", kn, s);
                snprintf(t.value, sizeof t.value, "%.*s", vn, eq + 1);
            }
            s += n;
            if (*s == ',') s++;
        }
        while (*s && *s != ';') s++;
        if (*s == ';') s++;
    }
    if (g_test.at || g_test.n_sets)
        rt_log("menu: test hook: open at frame %llu, %llu frames per page, %d settings changes",
               (unsigned long long)g_test.at, (unsigned long long)g_test.per_page, g_test.n_sets);
}

static void test_apply_sets(uint64_t frame) {
    for (; g_test.next_set < g_test.n_sets && g_test.sets[g_test.next_set].frame <= frame; g_test.next_set++) {
        const TestSet &t = g_test.sets[g_test.next_set];
        rt_log("menu: test hook: frame %llu: %s=%s", (unsigned long long)frame, t.key, t.value);
        if (!strcmp(t.key, "XCX_SAVE")) rt_log("menu: test hook: cfg_save %s", cfg_save() ? "wrote" : "failed");
        else cfg_set(t.key, t.value);
    }
}

// ---- the lists the Display, Graphics and Game tabs build
enum { MAX_GPUS = 8 };
static char g_gpu_names[MAX_GPUS][VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
static int g_gpu_n = -1;   // -1: not listed yet

// The Vulkan devices in vkEnumeratePhysicalDevices order, which XCX_GPU_INDEX counts in (vk_device.c pick_device).
static void list_gpus(VkInstance inst) {
    if (g_gpu_n >= 0) return;
    VkPhysicalDevice pd[MAX_GPUS];
    uint32_t n = MAX_GPUS;
    if (vkEnumeratePhysicalDevices(inst, &n, pd) < 0) n = 0;   // VK_INCOMPLETE keeps the first MAX_GPUS
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd[i], &p);
        snprintf(g_gpu_names[i], sizeof g_gpu_names[i], "%s", p.deviceName);
    }
    g_gpu_n = (int)n;
}

// The sizes of the two resolution rows. Window sizes fit the monitor, but for the 1920x1080 default; the game resolution
// has no such limit. 1280x720 is the Steam Deck's (letterboxed in its 1280x800 screen, XCX_PICTURE_FIT). Sizes of another
// shape are listed only for a monitor of that shape, the monitor's own size and the current value always.
static const int kWindowSizes[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800},
                                      {3840, 2160}};
static const int kOutputSizes[][2] = {{1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}};
static const int kWideSizes[][2] = {{2560, 1080}, {3440, 1440}, {3840, 1080}, {3840, 1600},
                                    {5120, 1440}, {5120, 2160}, {5160, 2160}, {7680, 2160}};
enum { MAX_SIZES = sizeof kWindowSizes / sizeof *kWindowSizes + sizeof kWideSizes / sizeof *kWideSizes + 2 };

// Within 2%: 2560x1080 and 3440x1440 are both sold as 21:9.
static bool same_shape(int w, int h, int mw, int mh) {
    long long a = (long long)w * mh, b = (long long)h * mw;
    return llabs(a - b) * 50 <= b;
}

// Adds a size where its area puts it, once.
static int size_add(int (*sz)[2], int n, int w, int h) {
    for (int i = 0; i < n; i++)
        if (sz[i][0] == w && sz[i][1] == h) return n;
    int at = n;
    while (at > 0 && (long long)sz[at - 1][0] * sz[at - 1][1] > (long long)w * h) at--;
    memmove(sz[at + 1], sz[at], sizeof sz[0] * (n - at));
    sz[at][0] = w, sz[at][1] = h;
    return n + 1;
}

static void row_sizes(const char *key, UiTextId label, UiTextId desc, const int (*sizes)[2], int count, bool fit,
                      bool check_rt) {
    int sz[MAX_SIZES][2], n = 0, mw = 0, mh = 0, cw = 0, ch = 0;
    int have = gfx_window_monitor_size(&mw, &mh);
    for (int i = 0; i < count; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        if (fit && have && (w > mw || h > mh) && !(w == 1920 && h == 1080)) continue;
        if (check_rt && !res_output_fits((unsigned)w, (unsigned)h)) continue;
        n = size_add(sz, n, w, h);
    }
    for (size_t i = 0; have && i < sizeof kWideSizes / sizeof *kWideSizes; i++) {
        int w = kWideSizes[i][0], h = kWideSizes[i][1];
        if (!same_shape(w, h, mw, mh) || (fit && (w > mw || h > mh))) continue;
        if (check_rt && !res_output_fits((unsigned)w, (unsigned)h)) continue;
        n = size_add(sz, n, w, h);
    }
    if (have && mw <= 7680 && mh <= 4320 && (!check_rt || res_output_fits((unsigned)mw, (unsigned)mh)))
        n = size_add(sz, n, mw, mh);   // resolution.c's limit
    if (sscanf(cfg_value(key), "%dx%d", &cw, &ch) == 2) n = size_add(sz, n, cw, ch);
    char vals[MAX_SIZES][24], shown[MAX_SIZES][32];
    const char *pv[MAX_SIZES], *pn[MAX_SIZES];
    for (int i = 0; i < n; i++) {
        snprintf(vals[i], sizeof vals[i], "%dx%d", sz[i][0], sz[i][1]);
        snprintf(shown[i], sizeof shown[i], "%d × %d", sz[i][0], sz[i][1]);   // U+00D7, the multiplication sign
        pv[i] = vals[i];
        pn[i] = shown[i];
    }
    opt_choice_list(key, label, pv, pn, n, desc);
}

static void row_window_size(void) {
    row_sizes("XCX_WINDOW_SIZE", UI_MENU_WINDOW_SIZE, UI_MENU_WINDOW_SIZE_DESC, kWindowSizes,
              sizeof kWindowSizes / sizeof *kWindowSizes, true, false);
}

// The game resolution (resolution.c).
static void row_output_res(void) {
    row_sizes("XCX_OUTPUT_RES", UI_MENU_OUTPUT_RES, UI_MENU_OUTPUT_RES_DESC, kOutputSizes,
              sizeof kOutputSizes / sizeof *kOutputSizes, false, true);
}

static void row_render_scale(void) {
    static const char *const vals[] = {"game", "50", "67", "75", "100"};
    enum { N = sizeof vals / sizeof *vals };
    char shown[N][32];
    const char *names[N];
    names[0] = menu_text(UI_MENU_RENDER_SCALE_GAME);
    for (int i = 1; i < N; i++) {
        snprintf(shown[i], sizeof shown[i], "%s %%", vals[i]);
        names[i] = shown[i];
    }
    opt_choice_list("XCX_RENDER_SCALE", UI_MENU_RENDER_SCALE, vals, names, N, UI_MENU_RENDER_SCALE_DESC);
}

static void row_gpu(void) {
    const char *vals[MAX_GPUS + 1], *names[MAX_GPUS + 1];
    char idx[MAX_GPUS][4];
    vals[0] = "";
    names[0] = menu_text(UI_MENU_GPU_AUTO);
    for (int i = 0; i < g_gpu_n; i++) {
        snprintf(idx[i], sizeof idx[i], "%d", i);
        vals[i + 1] = idx[i];
        names[i + 1] = g_gpu_names[i];
    }
    if (TEST_HOOKS_ON()) {   // XCX_TEST_GPU_NAME shows as the first card's name (a long value in the column)
        // Read through the settings, not the environment, so a plan's set lines can change it; only once the hooks
        // are on, which only the environment can do (test_key_set), so an xcx.ini line alone does nothing.
        const char *gpu = cfg_get("XCX_TEST_GPU_NAME");
        if (gpu && *gpu && strcmp(gpu, "0") && g_gpu_n > 0) names[1] = gpu;
    }
    opt_choice_list("XCX_GPU_INDEX", UI_MENU_GPU, vals, names, g_gpu_n + 1, UI_MENU_GPU_DESC);
}

// The game language: one entry per language XCX ships (a Switch code that names it), each under its own name. The
// Switch's Portuguese is not among them, nor Russian: the game stops before the title in it (ov_system.c playable).
// Chinese takes the codes zh-Hans and zh-Hant, which the game knows; it stops the same way with zh-CN and zh-TW.
static void row_game_lang(void) {
    static const struct { const char *code; UiTextId name; } langs[] = {
        {"en-US", UI_MENU_LANGNAME_EN}, {"ja", UI_MENU_LANGNAME_JA}, {"fr", UI_MENU_LANGNAME_FR},
        {"de", UI_MENU_LANGNAME_DE}, {"it", UI_MENU_LANGNAME_IT}, {"es", UI_MENU_LANGNAME_ES},
        {"nl", UI_MENU_LANGNAME_NL},
        {"zh-Hans", UI_MENU_LANGNAME_ZH_HANS}, {"zh-Hant", UI_MENU_LANGNAME_ZH_HANT}, {"ko", UI_MENU_LANGNAME_KO},
    };
    enum { N = sizeof langs / sizeof *langs + 1 };
    const char *vals[N], *names[N];
    vals[0] = "";
    names[0] = menu_text(UI_MENU_GAME_LANG_AUTO);
    const char *now = cfg_value("XCX_LANG");
    int cur = *now ? -1 : 0;
    for (int i = 1; i < N; i++) {
        vals[i] = langs[i - 1].code;
        names[i] = menu_text(langs[i - 1].name);
        if (*now && !strcmp(ui_text_lang(now), ui_text_lang(vals[i]))) cur = i;   // en-GB is English too
    }
    opt_choice_list("XCX_LANG", UI_MENU_GAME_LANG, vals, names, N, UI_MENU_GAME_LANG_DESC, cur);
}

// The frame limit (frame_rate.c): on XCX 2.0.0 with xcx60 disabled at boot, the cap stays at 30 fps until restart;
// without a patch table, unset with fps60 = 0 still means 30. The monitor choice shows the rate it gives.
static void row_fps_limit() {
    // 40 and 45: the Steam Deck's screen runs at 40 to 60 Hz (the OLED to 90); 40 divides 40 and 120 Hz evenly
    // A 144 Hz screen can show each frame twice at 72 FPS, a 240 Hz screen three times at 80 FPS.
    static const char *const vals[] = {"30", "40", "45", "60", "72", "80", "90", "120", "144", "display"};
    static const UiTextId ids[] = {UI_MENU_FPS_30, UI_MENU_FPS_40, UI_MENU_FPS_45,  UI_MENU_FPS_60,  UI_MENU_FPS_72,
                                   UI_MENU_FPS_80, UI_MENU_FPS_90, UI_MENU_FPS_120, UI_MENU_FPS_144, UI_MENU_FPS_DISPLAY};
    static_assert(sizeof ids / sizeof *ids == sizeof vals / sizeof *vals);
    enum { N = sizeof vals / sizeof *vals };
    const char *names[N];
    for (int i = 0; i < N; i++) names[i] = menu_text(ids[i]);
    static char display[64];
    double hz = gfx_window_refresh_hz();
    if (hz > 0) {
        snprintf(display, sizeof display, menu_text(UI_MENU_FPS_DISPLAY_HZ), hz);
        names[N - 1] = display;
    }
    if (frame_rate_unlock_disabled()) {
        opt_disable_next(UI_MENU_FPS_UNLOCK_OFF);
        opt_choice_list("XCX_FPS_LIMIT", UI_MENU_FPS_LIMIT, vals, names, N, UI_MENU_FPS_LIMIT_DESC, 0);
        return;
    }
    const char *set = cfg_get("XCX_FPS_LIMIT");
    const char *old = cfg_get("XCX_FPS60");
    int cur = !frame_rate_paced() && (!set || !*set) && old && !strcmp(old, "0") ? 0 : -1;
    opt_choice_list("XCX_FPS_LIMIT", UI_MENU_FPS_LIMIT, vals, names, N, UI_MENU_FPS_LIMIT_DESC, cur);
}

// The menu's name of a XCX_VK_PRESENT mode (gfx_window_present_mode); NULL for another.
static const char *present_name(const char *mode) {
    static const struct { const char *mode; UiTextId name; } names[] = {
        {"mailbox", UI_MENU_PRESENT_MAILBOX}, {"fifo", UI_MENU_PRESENT_VSYNC}, {"immediate", UI_MENU_PRESENT_IMMEDIATE},
    };
    for (const auto &n : names)
        if (!strcmp(n.mode, mode)) return menu_text(n.name);
    return nullptr;
}

// "in use: VSync" under the Presentation value when the swapchain got another mode than the setting (a driver without
// mailbox gets fifo); NULL when they agree or before the first swapchain.
static const char *present_note(void) {
    const char *got = gfx_window_present_mode(), *name = present_name(got);
    if (!*got || !strcmp(got, cfg_value("XCX_VK_PRESENT")) || !name) return nullptr;
    static char note[96];
    snprintf(note, sizeof note, menu_text(UI_MENU_PRESENT_IN_USE), name);
    return note;
}

// ---- the tabs. Each holds one kind of setting, so a new one has an obvious place: Display how the picture reaches the
// monitor, Graphics what the game draws, Game how it plays, Sound what it sounds like.

// Display: how the picture reaches the monitor (window, game resolution, presentation, frame rate, the card that draws
// it), then its fit, brightness and color, HDR, and the performance overlay. What the game draws is on the Graphics tab.
static void tab_display(float scale) {
    opt_begin("##display", scale);
    static const UiTextId mode[] = {UI_MENU_MODE_WINDOW, UI_MENU_MODE_BORDERLESS, UI_MENU_MODE_FULLSCREEN};
    if (coop_couch_half()) opt_disable_next(UI_COUCH_FIXED);
    opt_choice("XCX_FULLSCREEN", UI_MENU_FULLSCREEN, mode, 3, UI_MENU_FULLSCREEN_DESC);
    if (coop_couch_half()) opt_disable_next(UI_COUCH_FIXED);
    row_window_size();
    row_output_res();
    // Show legacy 0/1 settings as their current labels and step from the width the renderer actually uses.
    static const char *const widths[] = {"full", "21:9", "16:9"};
    const char *labels[] = {menu_text(UI_MENU_UI_FIT_FULL), menu_text(UI_MENU_UI_FIT_21_9), menu_text(UI_MENU_UI_FIT_16_9)};
    const char *ui_fit = cfg_value("XCX_UI_FIT");
    int width = !strcmp(ui_fit, "full") || !strcmp(ui_fit, "0") ? 0 : !strcmp(ui_fit, "21:9") ? 1 : 2;
    opt_choice_list("XCX_UI_FIT", UI_MENU_UI_FIT, widths, labels, 3, UI_MENU_UI_FIT_DESC, width);
    static const UiTextId present[] = {UI_MENU_PRESENT_MAILBOX, UI_MENU_PRESENT_VSYNC, UI_MENU_PRESENT_IMMEDIATE};
    opt_choice("XCX_VK_PRESENT", UI_MENU_PRESENT, present, 3, UI_MENU_PRESENT_DESC, present_note());
    row_fps_limit();   // under Presentation: VSync and the limit decide the frame rate together
    opt_toggle("XCX_FRAME_QUEUE", UI_MENU_FRAME_QUEUE, UI_MENU_FRAME_QUEUE_DESC);
    static const UiTextId cut[] = {UI_MENU_CUTSCENE_30, UI_MENU_CUTSCENE_MIXED, UI_MENU_CUTSCENE_LIMIT};
    opt_choice("XCX_CUTSCENE_30", UI_MENU_CUTSCENE_FPS, cut, 3, UI_MENU_CUTSCENE_FPS_DESC);
    row_gpu();
    opt_group(UI_MENU_PICTURE_GROUP);
    static const UiTextId fit[] = {UI_MENU_PICTURE_FIT_KEEP, UI_MENU_PICTURE_FIT_STRETCH};
    opt_choice("XCX_PICTURE_FIT", UI_MENU_PICTURE_FIT, fit, 2, UI_MENU_PICTURE_FIT_DESC);
    opt_slider("XCX_BRIGHTNESS", UI_MENU_BRIGHTNESS, 40, 120, UI_MENU_BRIGHTNESS_DESC, 5, "%.0f %%");
    // HDR is a restart setting. Follow the current swapchain even if the display declined HDR.
    bool hdr = vk_hdr_active();
    if (hdr) opt_disable_next(UI_MENU_COLOR_HDR);
    opt_slider("XCX_COLOR_CONTRAST", UI_MENU_COLOR_CONTRAST, 70, 150, UI_MENU_COLOR_CONTRAST_DESC, 5, "%.0f %%");
    if (hdr) opt_disable_next(UI_MENU_COLOR_HDR);
    opt_slider("XCX_COLOR_SATURATION", UI_MENU_COLOR_SATURATION, 50, 200, UI_MENU_COLOR_SATURATION_DESC, 5, "%.0f %%");
    opt_group(UI_MENU_HDR_GROUP);
    opt_toggle("XCX_HDR", UI_MENU_HDR, UI_MENU_HDR_DESC);
    opt_slider("XCX_HDR_PEAK_NITS", UI_MENU_HDR_PEAK, 400, 10000, UI_MENU_HDR_PEAK_DESC, 50, "%.0f");
    opt_slider("XCX_HDR_GAME_NITS", UI_MENU_HDR_GAME, 80, 500, UI_MENU_HDR_GAME_DESC, 5, "%.0f");
    opt_slider("XCX_HDR_UI_NITS", UI_MENU_HDR_UI, 80, 500, UI_MENU_HDR_UI_DESC, 5, "%.0f");
    opt_slider("XCX_HDR_HUE", UI_MENU_HDR_HUE, 0, 100, UI_MENU_HDR_HUE_DESC, 5, "%.0f %%");
    static const UiTextId gamma[] = {UI_MENU_HDR_GAMMA_22, UI_MENU_HDR_GAMMA_SRGB};
    opt_choice("XCX_HDR_GAMMA", UI_MENU_HDR_GAMMA, gamma, 2, UI_MENU_HDR_GAMMA_DESC);
    opt_group(UI_MENU_OVERLAY_GROUP);
    static const UiTextId perf[] = {UI_MENU_PERF_OFF, UI_MENU_PERF_FPS, UI_MENU_PERF_FULL};
    opt_choice("XCX_PERF_OVERLAY", UI_MENU_PERF_OVERLAY, perf, 3, UI_MENU_PERF_OVERLAY_DESC);
    opt_slider("XCX_PERF_OVERLAY_SCALE", UI_MENU_PERF_SCALE, 50, 125, UI_MENU_PERF_SCALE_DESC, 5, "%.0f %%");
    opt_end();
}

// Object detail range (objlod.c): metres added to every map object's LOD distance. The game's own distances run from
// under 5 m to about 50 m, so the steps are fine at the low end and coarse above.
static void row_object_lod() {
    static const char *const steps[] = {"0", "10", "20", "30", "50", "75", "100", "150", "200", "300", "500", "750", "1000"};
    enum { N = sizeof steps / sizeof *steps };
    // a value set by hand in xcx.ini between two steps (objlod.c applies any 0..1000) joins the list in its place while
    // it is set, so the row shows it and left / right step to the steps on either side of it
    static char own[16], text[N + 1][24];
    static const char *values[N + 1], *names[N + 1];
    const char *now = cfg_value("XCX_OBJECT_LOD_RANGE");
    char *end = NULL;
    double v = now && *now ? strtod(now, &end) : 0;
    bool between = end && !*end && v > 0 && v < 1000;
    for (int i = 0; between && i < N; i++)
        if (!strcmp(steps[i], now)) between = false;
    int n = 0;
    for (int i = 0; i < N; i++) {
        if (between && atof(steps[i]) > v) {
            snprintf(own, sizeof own, "%s", now);
            values[n++] = own;
            between = false;
        }
        values[n++] = steps[i];
    }
    for (int i = 0; i < n; i++) {
        if (!strcmp(values[i], "0")) names[i] = menu_text(UI_MENU_OBJECT_LOD_ORIGINAL);
        else {
            snprintf(text[i], sizeof text[i], menu_text(UI_MENU_OBJECT_LOD_STEP), values[i]);
            names[i] = text[i];
        }
    }
    opt_choice_list("XCX_OBJECT_LOD_RANGE", UI_MENU_OBJECT_LOD, values, names, n, UI_MENU_OBJECT_LOD_DESC);
    // Adjust range to frame rate (objlod.c): Auto or Fixed, a sub-row of the range shown only above Original; under
    // Auto the value shows the range in effect. Not on a build where the range itself is greyed out (rt_objlod_available):
    // a sub-row only means something under its parent.
    if (rt_objlod_available() && cfg_double("XCX_OBJECT_LOD_RANGE") > 0) {
        static const UiTextId mode[] = {UI_MENU_OBJECT_LOD_AUTO, UI_MENU_OBJECT_LOD_FIXED};
        float now = 0, max = 0, busy = 0, budget = 0;
        static char note[32];
        const char *shown = NULL;
        if (rt_objlod_status(&now, &max, &busy, &budget) && now >= 0) {
            snprintf(note, sizeof note, menu_text(UI_MENU_OBJECT_LOD_NOW), now);
            shown = note;
        }
        opt_indent_next();
        opt_choice("XCX_OBJECT_LOD_MODE", UI_MENU_OBJECT_LOD_MODE, mode, 2, UI_MENU_OBJECT_LOD_MODE_DESC, shown);
    }
}

// Crowd distance (crowd.c): a multiplier on the crowd people's spawn and fade-out distances.
static void row_crowd() {
    static const char *const values[] = {"1", "1.5", "2", "3", "4"};
    enum { N = sizeof values / sizeof *values };
    static char text[N][24];
    static const char *names[N];
    names[0] = menu_text(UI_MENU_CROWD_ORIGINAL);
    for (int i = 1; i < N; i++) {
        snprintf(text[i], sizeof text[i], menu_text(UI_MENU_CROWD_STEP), values[i]);
        names[i] = text[i];
    }
    opt_choice_list("XCX_CROWD_DISTANCE", UI_MENU_CROWD, values, names, N, UI_MENU_CROWD_DESC);
}

// Day length (day_length.c): real minutes a game day lasts, from the shortest day to the longest, Original (the game's
// 24) in the middle so the player steps from it either way, and Stopped at the end. Each shows the clock's speed. A
// value set by hand in xcx.ini between two steps (day_length.c takes any 1..1440) joins the list in its place while it
// is set, so the row shows it with its speed and left / right step to the steps on either side of it.
static void day_length_name(char *out, size_t n, double len) {
    double x = 24.0 / len;
    char sp[16], mins[16];
    if (fabs(x * 100 - floor(x * 100 + 0.5)) < 1e-9) snprintf(sp, sizeof sp, "%g", x);   // 24, 0.5, 0.25
    else snprintf(sp, sizeof sp, "%.2f", x);
    snprintf(mins, sizeof mins, "%g", len);
    snprintf(out, n, menu_text(UI_MENU_DAY_STEP), mins, sp);
}

// The Day and night rows (Day length, Dawn and dusk, Night darkness) are greyed out with a note off the game build the
// clock's addresses are from, or when the clock didn't read as one this session (day_length.c rt_day_length_state).
static void day_night_disable_if_off(void) {
    int state = rt_day_length_state();
    if (state != 1) opt_disable_next(state ? UI_MENU_DAY_NO_CLOCK : UI_MENU_NEEDS_GAME_200);
}

static void row_day_length(void) {
    static const double steps[] = {1, 2, 3, 6, 12, 24, 48, 96, 144, 0};   // 0 = Stopped, last
    enum { N = sizeof steps / sizeof *steps };
    static char vals[N + 1][16], text[N + 1][48];
    const char *values[N + 1], *names[N + 1];
    const char *now = cfg_value("XCX_DAY_LENGTH");
    char *end = NULL;
    double v = now && *now ? strtod(now, &end) : 24;
    bool own = end && !*end && v >= 1 && v <= 1440;   // a number the steps don't have (checked below)
    for (int i = 0; own && i < N; i++)
        if (steps[i] == v) own = false;
    int n = 0, cur = -1;
    for (int i = 0; i < N; i++) {
        if (own && (steps[i] == 0 || steps[i] > v)) {   // the own value, in its place
            snprintf(vals[n], sizeof vals[n], "%s", now);
            day_length_name(text[n], sizeof text[n], v);
            values[n] = vals[n], names[n] = text[n], cur = n++;
            own = false;
        }
        snprintf(vals[n], sizeof vals[n], "%g", steps[i]);
        if (steps[i] == 24) snprintf(text[n], sizeof text[n], "%s", menu_text(UI_MENU_DAY_ORIGINAL));
        else if (steps[i] == 0) snprintf(text[n], sizeof text[n], "%s", menu_text(UI_MENU_DAY_STOPPED));
        else day_length_name(text[n], sizeof text[n], steps[i]);
        if (end && !*end && steps[i] == v) cur = n;   // "24.0" is Original
        values[n] = vals[n], names[n] = text[n], n++;
    }
    day_night_disable_if_off();
    opt_choice_list("XCX_DAY_LENGTH", UI_MENU_DAY_LENGTH, values, names, n, UI_MENU_DAY_LENGTH_DESC, cur);
}

// Dawn and dusk and Night darkness (dawn_dusk.c), under Day length; like it, greyed out with its note off the game
// build the addresses are from or when the clock didn't read as one (dawn_dusk.c then gives everything back).
static void row_dawn_dusk(void) {
    static const char *const dd_values[] = {"original", "smoothed", "extended"};
    const char *dd_names[] = {menu_text(UI_MENU_DAY_ORIGINAL), menu_text(UI_MENU_DAWN_DUSK_SMOOTHED),
                              menu_text(UI_MENU_DAWN_DUSK_EXTENDED)};
    day_night_disable_if_off();
    opt_choice_list("XCX_DAWN_DUSK", UI_MENU_DAWN_DUSK, dd_values, dd_names, 3, UI_MENU_DAWN_DUSK_DESC);
    static const char *const dn_values[] = {"original", "darker", "darkest"};
    const char *dn_names[] = {menu_text(UI_MENU_DAY_ORIGINAL), menu_text(UI_MENU_DARK_NIGHTS_DARKER),
                              menu_text(UI_MENU_DARK_NIGHTS_DARKEST)};
    day_night_disable_if_off();
    opt_choice_list("XCX_DARK_NIGHTS", UI_MENU_DARK_NIGHTS, dn_values, dn_names, 3, UI_MENU_DARK_NIGHTS_DESC);
}

// Depth of field during play (vk_bokeh.c): off, then from the faintest step to the strongest.
static void row_bokeh() {
    static const char *values[] = {"off", "horizon", "vista", "portrait"};
    const char *names[] = {menu_text(UI_MENU_OFF), menu_text(UI_MENU_BOKEH_HORIZON), menu_text(UI_MENU_BOKEH_VISTA),
                           menu_text(UI_MENU_BOKEH_PORTRAIT)};
    opt_choice_list("XCX_BOKEH", UI_MENU_BOKEH, values, names, 4, UI_MENU_BOKEH_DESC);
    const char *bv = cfg_value("XCX_BOKEH");   // Sky and Clouds: Sharp or Soft, sub-rows shown while it is on
    if (!strcmp(bv, "horizon") || !strcmp(bv, "vista") || !strcmp(bv, "portrait")) {   // as vk_bokeh.c reads it
        static const UiTextId sky[] = {UI_MENU_BOKEH_SKY_SHARP, UI_MENU_BOKEH_SKY_SOFT};
        opt_indent_next();
        opt_choice("XCX_BOKEH_SKY", UI_MENU_BOKEH_SKY, sky, 2, UI_MENU_BOKEH_SKY_DESC);
        static const UiTextId clouds[] = {UI_MENU_BOKEH_CLOUDS_SHARP, UI_MENU_BOKEH_CLOUDS_SOFT};
        opt_indent_next();
        opt_choice("XCX_BOKEH_CLOUDS", UI_MENU_BOKEH_CLOUDS, clouds, 2, UI_MENU_BOKEH_CLOUDS_DESC);
    }
}

// Under the Upscaler value while the chosen DLSS, FSR 4 or FSR 3 is not the one running: the reason (vk_upscale.c).
static const char *upscaler_note(void) {
    UiTextId why = vk_upscale_why(cfg_value("XCX_UPSCALER"));
    return why == UI_TEXT_COUNT ? nullptr : menu_text(why);
}

// Graphics: what the game draws and how sharp it is: the console mode the game draws for (docked or handheld), the 3D
// scene's size and upscaling, texture filtering, and how far the world's detail reaches.
static void tab_graphics(float scale) {
    opt_begin("##graphics", scale);
    opt_group(UI_MENU_QUALITY_GROUP);
    static const UiTextId mode[] = {UI_MENU_MODE_DOCKED, UI_MENU_MODE_HANDHELD};
    opt_choice("XCX_OPERATION_MODE", UI_MENU_OPERATION_MODE, mode, 2, UI_MENU_OPERATION_MODE_DESC);
    row_render_scale();
    // in the order of cfg_rows/graphics.inc's values
    static const UiTextId up[] = {UI_MENU_UPSCALER_FSR, UI_MENU_UPSCALER_BILINEAR, UI_MENU_UPSCALER_RCAS,
                                  UI_MENU_UPSCALER_DLSS, UI_MENU_UPSCALER_FSR4, UI_MENU_UPSCALER_FSR3};
    opt_choice("XCX_UPSCALER", UI_MENU_UPSCALER, up, 6, UI_MENU_UPSCALER_DESC, upscaler_note());
    // Sharpness is RCAS (vk_fsr.c): after FSR 1, after Bilinear + sharpen, and after FSR 1 when DLSS, FSR 4 or FSR 3
    // leaves the window larger than the game resolution; only Bilinear never runs it
    if (!strcmp(cfg_value("XCX_UPSCALER"), "bilinear")) opt_disable_next(UI_MENU_SHARPNESS_BILINEAR);
    opt_slider("XCX_SHARPNESS", UI_MENU_SHARPNESS, 0, 100, UI_MENU_SHARPNESS_DESC, 5, "%.0f %%");
    static const UiTextId aniso[] = {UI_MENU_ANISO_GAME, UI_MENU_ANISO_2X, UI_MENU_ANISO_4X, UI_MENU_ANISO_8X,
                                     UI_MENU_ANISO_16X};
    opt_choice("XCX_ANISO", UI_MENU_ANISO, aniso, 5, UI_MENU_ANISO_DESC);
    int grass_ok = rt_grass_available(), crowd_ok = rt_crowd_available(), objlod_ok = rt_objlod_available();   // the 2.0.0 update's (grass.c, crowd.c, objlod.c)
    // A setting that can't apply on this game build stays in the menu, greyed out with its note, like the Game tab's
    // Day and night rows: the player sees it exists and why it is off; Object detail range's Auto/Fixed sub-row only
    // shows under it (row_object_lod). Each row's own file decides: grass.c and crowd.c by their patch set, objlod.c by the
    // game version and the code at its sites (one that differs on 2.0.0 shows the same note).
    opt_group(UI_MENU_WORLD_GROUP);
    static const UiTextId grass[] = {UI_MENU_GRASS_ORIGINAL, UI_MENU_GRASS_15, UI_MENU_GRASS_2, UI_MENU_GRASS_3};
    if (!grass_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    opt_choice("XCX_GRASS_DISTANCE", UI_MENU_GRASS, grass, 4, UI_MENU_GRASS_DESC);
    // Far grass (grass.c): the fine window at the game's 30 m instead of 30 m x Grass distance; greyed at Original,
    // where both values are the same.
    static const UiTextId grass_far[] = {UI_MENU_GRASS_FAR_FULL, UI_MENU_GRASS_FAR_LIGHTER};
    if (!grass_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    else if (!(rt_grass_scale() > 1.0f)) opt_disable_next(UI_MENU_GRASS_FAR_ORIGINAL);
    opt_choice("XCX_GRASS_FAR", UI_MENU_GRASS_FAR, grass_far, 2, UI_MENU_GRASS_FAR_DESC);
    static const UiTextId bend[] = {UI_MENU_OFF, UI_MENU_ON};
    if (!rt_grass_bend_available()) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    opt_choice("XCX_GRASS_BEND", UI_MENU_GRASS_BEND, bend, 2, UI_MENU_GRASS_BEND_DESC);
    if (!objlod_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    row_object_lod();
    if (!crowd_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    row_crowd();
    opt_group(UI_MENU_EFFECTS_GROUP);   // the 2.0.0 update's effects (vk_exec_draw.c), in alphabetical order (English)
    int fx_ok = rt_effects_available();   // the depth of field and the water check the same in code
    static const UiTextId ao[] = {UI_MENU_AO_ORIGINAL, UI_MENU_AO_LIGHT, UI_MENU_AO_MEDIUM, UI_MENU_AO_STRONG, UI_MENU_AO_RAY};
    if (!fx_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    opt_choice("XCX_AO", UI_MENU_AO, ao, 5, UI_MENU_AO_DESC);
    static const UiTextId bloom[] = {UI_MENU_OFF, UI_MENU_BLOOM_SOFT, UI_MENU_BLOOM_ORIGINAL, UI_MENU_BLOOM_STRONG,
                                     UI_MENU_BLOOM_INTENSE};   // by amount, as cfg.c lists them
    if (!fx_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    opt_choice("XCX_BLOOM", UI_MENU_BLOOM, bloom, 5, UI_MENU_BLOOM_DESC);
    static const UiTextId rain[] = {UI_MENU_OFF, UI_MENU_ON};   // a list like its neighbors (arrows), cfg.c's 0|1
    if (!fx_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    opt_choice("XCX_RAIN_DROPLETS", UI_MENU_RAIN_DROPLETS, rain, 2, UI_MENU_RAIN_DROPLETS_DESC);
    if (!fx_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);   // like its neighbours: only 2.0.0 was checked
    row_bokeh();
    static const UiTextId water[] = {UI_MENU_OFF, UI_MENU_WATER_REFL_INLAND, UI_MENU_WATER_REFL_ALL};
    if (!fx_ok) opt_disable_next(UI_MENU_NEEDS_GAME_200);   // checked in code too (vk_water_hist.c vk_water_on)
    opt_choice("XCX_WATER_REFLECTIONS", UI_MENU_WATER_REFL, water, 3, UI_MENU_WATER_REFL_DESC);
    opt_end();
}

static bool g_modal;   // Keep Back and tab switching in the popup, including its opening frame.

// Open outside the options table so OpenPopup and BeginPopupModal use the same ID stack.
// Time formatting adapted from TotK Recomp's runtime/ui/menu.cpp row_play_time (https://github.com/valentderah/totk-pc-recomp @
// b0bafd03e489b5e09f150e7b684aa77ed0342a3e, MIT, Copyright (c) 2026 Valiantsin Dzerakh).
static void stats_window(bool open, uint64_t total, uint64_t session) {
    if (open) ImGui::OpenPopup("##stats_window");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("##stats_window", nullptr,
                                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize))
        return;
    g_modal = true;
    ImGui::SeparatorText(menu_text(UI_MENU_PLAY_TIME));
    float value_x = ImGui::GetCursorPosX() + ImGui::GetFontSize() +
                    fmaxf(ImGui::CalcTextSize(menu_text(UI_MENU_PLAY_TIME_SESSION)).x,
                          ImGui::CalcTextSize(menu_text(UI_MENU_PLAY_TIME_TOTAL)).x);
    const auto time_row = [value_x](UiTextId label, uint64_t seconds) {
        char value[64];
        snprintf(value, sizeof value, menu_text(UI_MENU_PLAY_TIME_HM), (unsigned long long)(seconds / 3600),
                 (unsigned)(seconds / 60 % 60));
        ImGui::TextUnformatted(menu_text(label));
        ImGui::SameLine(value_x);
        ImGui::TextUnformatted(value);
    };
    time_row(UI_MENU_PLAY_TIME_SESSION, session);
    time_row(UI_MENU_PLAY_TIME_TOTAL, total);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 19.0f * ImGui::GetFontSize());
    ImGui::TextUnformatted(menu_text(UI_MENU_PLAY_TIME_SINCE));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    bool close = ImGui::Button(menu_text(UI_MENU_HINT_BACK), ImVec2(-1, 0));
    if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
    if (close || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
        ImGui::CloseCurrentPopup();
        opt_focus_key("##stats");
    }
    ImGui::EndPopup();
}

// Game: Stats, Menu style (this menu's look), Cheats, the text languages (the game's and this menu's;
// the voices are on the Sound tab), the in-game clock's Day and night rows, Battle (Battle results, Battle spoils),
// and the Online group (simulated online).
// Game: Menu style (this menu's look), Cheats, Stats, the text languages (the game's and this menu's; the voices are on the
// Sound tab), the in-game clock's Day and night rows, Battle (Battle results), and the Online group
// (simulated online). Our mods have no settings here: each has its page in the mod catalog, and one whose row was in a
// release has a notice in that place, which opens the page (catalog_moved_rows).
static void tab_game(float scale) {
    opt_begin("##game", scale);
    uint64_t total = 0, session = 0;
    bool stats = playtime_get(&total, &session) && opt_button("##stats", UI_MENU_STATS, UI_MENU_PLAY_TIME_DESC);
    static const char *const style_values[] = {"game", "classic"};   // this menu's look (ui/menu_look.h)
    const char *style_names[] = {menu_text(UI_MENU_STYLE_GAME), menu_text(UI_MENU_STYLE_CLASSIC)};
    opt_choice_list("XCX_MENU_STYLE", UI_MENU_STYLE, style_values, style_names, sizeof style_values / sizeof *style_values,
                    UI_MENU_STYLE_DESC);
    opt_toggle("XCX_CHEATS", UI_MENU_CHEATS, UI_MENU_CHEATS_DESC);
    opt_group(UI_MENU_LANG_GROUP);
    row_game_lang();
    static const UiTextId langs[] = {UI_MENU_MENU_LANG_AUTO, UI_MENU_LANGNAME_EN,
                                     UI_MENU_LANGNAME_ZH_HANS, UI_MENU_LANGNAME_ZH_HANT, UI_MENU_LANGNAME_JA, UI_MENU_LANGNAME_KO, UI_MENU_LANGNAME_FR, UI_MENU_LANGNAME_IT, UI_MENU_LANGNAME_ES,
                                     UI_MENU_LANGNAME_DE, UI_MENU_LANGNAME_NL, UI_MENU_LANGNAME_PT};
    opt_choice("XCX_MENU_LANG", UI_MENU_MENU_LANG, langs, sizeof langs / sizeof *langs, UI_MENU_MENU_LANG_DESC);
    opt_group(UI_MENU_DAY_NIGHT_GROUP);   // the in-game clock and its light: Day length, Dawn and dusk, Night darkness
    row_day_length();
    row_dawn_dusk();
    opt_group(UI_MENU_BATTLE_GROUP);
    if (!rt_battle_results_available()) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    static const char *const br_values[] = {"original", "streamlined"};
    const char *br_names[] = {menu_text(UI_MENU_DAY_ORIGINAL), menu_text(UI_MENU_BATTLE_RESULTS_STREAMLINED)};
    opt_choice_list("XCX_BATTLE_RESULTS", UI_MENU_BATTLE_RESULTS, br_values, br_names, 2, UI_MENU_BATTLE_RESULTS_DESC);
    static const char *const moved[] = {"target-lines"};   // released with a row here (0.2.0); a mod whose row never was has no notice
    catalog_moved_rows(moved, sizeof moved / sizeof *moved);
    {   // sim_online.c: the 2.0.0 update's online play with no server; greyed with its note on other game builds
        opt_group(UI_MENU_SIM_ONLINE_GROUP);
        // Online mode: Off / Simulated / Co-op / Hybrid, all four always listed. Without a
        // co-op add-on, Co-op and Hybrid say "Coming soon" under the value and run as Simulated (online_route.c
        // online_route_apply).
        static const char *const mode_values[] = {"off", "simulated", "coop", "hybrid"};
        const char *mode_names[] = {menu_text(UI_MENU_ONLINE_OFF), menu_text(UI_MENU_ONLINE_SIMULATED),
                                    menu_text(UI_MENU_ONLINE_COOP_ALPHA), menu_text(UI_MENU_ONLINE_HYBRID)};
        // the credit line names co-op without the alpha
        const char *credit_names[] = {mode_names[0], mode_names[1], menu_text(UI_MENU_ONLINE_COOP), mode_names[3]};
        int mode_cur = online_mode_setting();   // as the row says (sim_online_apply takes it in the run)
        // the line under the value: co-op is an alpha, or not there at all
        const char *soon = mode_cur < ONLINE_COOP ? nullptr
                                                  : menu_text(online_coop_available() ? UI_MENU_ONLINE_ALPHA : UI_MENU_ONLINE_SOON);
        unsigned kept_out = 0;   // the modes a mod that runs is not for, while there is an add-on to run them
        for (int m = ONLINE_OFF; online_coop_available() && m <= ONLINE_HYBRID; m++) kept_out |= (unsigned)online_kept_out(m) << m;
        if (kept_out >> mode_cur & 1) soon = menu_text(UI_CAT_KEPT_OUT);
        // A change that waits (in the world in any mode but Off: the title; a stand-in session handed out: the next start;
        // sim_online.c apply_blocked): say so under the row
        if (int p = sim_online_pending()) soon = menu_text(p == 2 ? UI_MENU_ONLINE_RESTART : UI_MENU_ONLINE_PENDING);
        if (!sim_online_available()) opt_disable_next(UI_MENU_NEEDS_GAME_200);
        else if (kept_out) opt_choice_disabled_next(kept_out, menu_text(UI_CAT_KEPT_OUT));
        opt_choice_credit_names_next(credit_names);
        opt_choice_list("XCX_ONLINE_MODE", UI_MENU_SIM_ONLINE, mode_values, mode_names, 4, UI_MENU_SIM_ONLINE_DESC,
                        mode_cur, soon);
        // The simulated online rows below follow the mode chosen in the row above (grayed, not hidden): Off has no
        // online play, and Co-op with an add-on that serves Quick Assignment and squad tasks itself has real players
        // only, so neither uses them. Otherwise Co-op routes those to simulated online (online_route_apply). Read
        // again after the row's change this frame.
        mode_cur = online_mode_setting();
        if (coop_addon_registered()) {   // coop_addon.c reads them when a room is created or joined
            static const char *const players[] = {"2", "3", "4"};
            const char *player_names[] = {"2", "3", "4"};
            const UiTextId off = !sim_online_available() ? UI_MENU_NEEDS_GAME_200
                                 : mode_cur != ONLINE_COOP && mode_cur != ONLINE_HYBRID ? UI_MENU_COOP_PLAYERS_NOTE
                                                                                         : UI_TEXT_COUNT;
            if (off != UI_TEXT_COUNT) opt_disable_next(off);
            opt_choice_list("XCX_COOP_PLAYERS", UI_MENU_COOP_PLAYERS, players, player_names, 3, UI_MENU_COOP_PLAYERS_DESC);
            coop_rows_draw(off);
        }
        bool coop_real = mode_cur == ONLINE_COOP && online_addon_serves_squad();
        UiTextId sim_unused = !sim_online_available()  ? UI_MENU_NEEDS_GAME_200
                              : mode_cur == ONLINE_OFF ? UI_MENU_SIM_ACTIVITY_OFF
                                                       : UI_MENU_SIM_COOP_NOTE;
        bool sim_rows_off = !sim_online_available() || mode_cur == ONLINE_OFF || coop_real;
        static const char *const act_values[] = {"quiet", "steady", "lively"};
        const char *act_names[] = {menu_text(UI_MENU_SIM_ACTIVITY_QUIET), menu_text(UI_MENU_SIM_ACTIVITY_STEADY),
                                   menu_text(UI_MENU_SIM_ACTIVITY_LIVELY)};
        if (sim_rows_off) opt_disable_next(sim_unused);
        opt_choice_list("XCX_SIM_ACTIVITY", UI_MENU_SIM_ACTIVITY, act_values, act_names, 3, UI_MENU_SIM_ACTIVITY_DESC);
    }
    {   // a second player on this computer (coop_couch.h), whatever the Online mode above says
        opt_group(UI_COUCH_GROUP);
        static const UiTextId couch_why[] = {UI_COUCH_ADD, UI_COUCH_NO_SPLIT, UI_MENU_NEEDS_GAME_200, UI_COUCH_IN_ROOM,
                                             UI_COUCH_THERE, UI_CAT_KEPT_OUT};   // by COUCH_
        static const UiTextId couch_wrong[] = {UI_COUCH_ADD, UI_COUCH_FAILED, UI_COUCH_NO_START, UI_COUCH_OWN};   // likewise
        if (g_pads_row.load() && !--g_pads_row) opt_focus_key(coop_couch_split() ? "##couch_pads" : "##couch_add");
        const int couch_no = coop_couch_blocked(), couch_bad = coop_couch_failed();
        const bool couch_again = coop_couch_split() && !couch_no;   // the second game has ended: only that one starts
        if (couch_no) opt_disable_next(couch_why[couch_no]);
        if (opt_button("##couch_add", couch_again ? UI_COUCH_REOPEN : UI_COUCH_ADD,
                       couch_again ? UI_COUCH_REOPEN_DESC : UI_COUCH_ADD_DESC,
                       couch_bad ? menu_text(couch_wrong[couch_bad]) : "") && !couch_no) {
            if (couch_again) coop_couch_reopen();
            else menu_pads_prompt();
        }
        bool pads = coop_couch_split() != 0;   // the first game chooses for both
        if (!pads) opt_disable_next(coop_couch_guest() ? UI_PADS_TOP_ONLY : UI_PADS_ADD_FIRST);
        if (opt_button("##couch_pads", UI_PADS_CHOOSE, UI_PADS_CHOOSE_DESC) && pads) menu_pads_prompt();
    }
    opt_group(UI_UPD_GROUP);   // in-game updates (update_check.c): the daily check at the title screen
    if (upd_ui_launcher()) opt_disable_next(coop_couch_guest() ? UI_COUCH_UPDATES : UI_UPD_LAUNCHER_NOTE);   // who updates
    static const char *const upd_values[] = {"daily", "off"};
    const char *upd_names[] = {menu_text(UI_UPD_DAILY), menu_text(UI_MENU_OFF)};
    opt_choice_list("XCX_UPDATE_CHECK", UI_UPD_CHECK, upd_values, upd_names, 2, UI_UPD_CHECK_DESC);
    if (upd_ui_launcher()) opt_disable_next(coop_couch_guest() ? UI_COUCH_UPDATES : UI_UPD_LAUNCHER_NOTE);
    else if (upd_check_off()) opt_disable_next(UI_UPD_ST_OFF);
    opt_toggle("XCX_UPDATE_TEST_BUILDS", UI_UPD_TESTS, UI_UPD_TESTS_DESC);
    opt_toggle("XCX_WHATS_NEW", UI_WN_ROW, UI_WN_ROW_DESC);   // What's new after an update: also under the launcher
    opt_end();
    stats_window(stats, total, session);
}

// The output device row: System default (XCX_AUDIO_DEVICE unset) and the playback devices SDL lists, by name. The list
// is read again when the tab comes into view and once a second while it shows, so a device plugged in or out appears
// without reopening the menu. A chosen device that is unplugged keeps its name as the value; the mixer plays on the
// system default meanwhile (audio_mixer.c output_worker) and returns to it when it comes back.
enum { MAX_AUDIO_DEVICES = 16 };
static char g_audio_names[MAX_AUDIO_DEVICES][AUDIO_DEVICE_NAME_MAX];
static int g_audio_n;

static void row_audio_device(void) {
    static int last_frame = -2;
    static double next_list;
    int frame = ImGui::GetFrameCount();
    double now = ImGui::GetTime();
    if (frame != last_frame + 1 || now >= next_list) {
        g_audio_n = audio_output_devices(g_audio_names, MAX_AUDIO_DEVICES);
        next_list = now + 1.0;
    }
    last_frame = frame;
    const char *vals[MAX_AUDIO_DEVICES + 1], *names[MAX_AUDIO_DEVICES + 1];
    vals[0] = "";
    names[0] = menu_text(UI_MENU_AUDIO_DEVICE_DEFAULT);
    for (int i = 0; i < g_audio_n; i++) vals[i + 1] = names[i + 1] = g_audio_names[i];
    int cur = strcmp(cfg_value("XCX_AUDIO_DEVICE"), "default") ? -1 : 0;   // "default" in xcx.ini is the first row
    opt_choice_list("XCX_AUDIO_DEVICE", UI_MENU_AUDIO_DEVICE, vals, names, g_audio_n + 1, UI_MENU_AUDIO_DEVICE_DESC,
                    cur);
}

// Sound: the volume, the speaker setup (stereo or 5.1), the output device, the voices' language, when a fight changes
// the music and whether Overdrive brings in its own theme.
static void tab_sound(float scale) {
    opt_begin("##sound", scale);
    opt_slider("XCX_VOLUME", UI_MENU_VOLUME, 0, 100, UI_MENU_VOLUME_DESC, 5, "%.0f %%");
    static const UiTextId speakers[] = {UI_MENU_SPEAKER_STEREO, UI_MENU_SPEAKER_51, UI_MENU_AUTO};
    opt_choice("XCX_SPEAKER_SETUP", UI_MENU_SPEAKER_SETUP, speakers, 3, UI_MENU_SPEAKER_SETUP_DESC);
    row_audio_device();
    static const UiTextId voice[] = {UI_MENU_GAME_LANG_AUTO, UI_MENU_VOICE_JA, UI_MENU_VOICE_EN};
    opt_choice("XCX_VOICE_LANG", UI_MENU_VOICE_LANG, voice, 3, UI_MENU_VOICE_LANG_DESC);
    if (!rt_battle_music_available()) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    static const char *const bm_values[] = {"original", "big_fights"};
    const char *bm_names[] = {menu_text(UI_MENU_DAY_ORIGINAL), menu_text(UI_MENU_BATTLE_MUSIC_BIG)};
    opt_choice_list("XCX_BATTLE_MUSIC", UI_MENU_BATTLE_MUSIC, bm_values, bm_names, 2, UI_MENU_BATTLE_MUSIC_DESC);
    if (!rt_battle_music_available()) opt_disable_next(UI_MENU_NEEDS_GAME_200);
    static const char *const od_values[] = {"original", "battle_track"};
    const char *od_names[] = {menu_text(UI_MENU_DAY_ORIGINAL), menu_text(UI_MENU_OVERDRIVE_MUSIC_KEEP)};
    opt_choice_list("XCX_OVERDRIVE_MUSIC", UI_MENU_OVERDRIVE_MUSIC, od_values, od_names, 2, UI_MENU_OVERDRIVE_MUSIC_DESC);
    opt_end();
}

// ---- Controls: the stick rows. Calibration waits CAL_WAIT_NS (the press that started it lets go), then samples both
// sticks' raw axes for CAL_RUN_NS; the mean of each stick becomes its XCX_STICK_CENTER_*. A spread over CAL_SPREAD on
// any axis means a stick was touched, and nothing is saved.
enum { CAL_IDLE, CAL_WAIT, CAL_RUN };
static const uint64_t CAL_WAIT_NS = 400000000ull, CAL_RUN_NS = 1000000000ull, CAL_NOTE_NS = 3000000000ull;
static const int CAL_SPREAD = 4000;
static struct {
    int state;
    uint64_t start, note_until;
    int64_t sum[4];
    int lo[4], hi[4], n;
    UiTextId note;
} g_cal;

static void cal_finish(UiTextId note) {
    g_cal.state = CAL_IDLE;
    g_cal.note = note;
    g_cal.note_until = plat_now_ns() + CAL_NOTE_NS;
    if (TEST_HOOKS_ON() && g_test.cal_running) {   // the test plan's calibration ended
        g_test.cal_running = 0;
        g_test.cal_shot = 1;
        rt_log("menu: test hook: calibration ended: %s", note == UI_MENU_STICK_CALIBRATED ? "calibrated"
                                                         : note == UI_MENU_STICK_MOVED    ? "moved"
                                                         : note == UI_MENU_STICK_NO_PAD   ? "no pad"
                                                                                          : "other");
    }
}

// One step per laid-out frame while calibrating; returns the value the button shows.
static const char *cal_tick(void) {
    uint64_t now = plat_now_ns();
    if (g_cal.state == CAL_IDLE)
        return g_cal.note_until && now < g_cal.note_until ? menu_text(g_cal.note) : "";
    int16_t raw[4];
    int32_t shaped[4];
    if (!input_pad_sticks(raw, shaped)) {
        cal_finish(UI_MENU_STICK_NO_PAD);
        return menu_text(g_cal.note);
    }
    if (g_cal.state == CAL_WAIT) {
        if (now - g_cal.start < CAL_WAIT_NS) return menu_text(UI_MENU_STICK_CALIBRATING);
        g_cal.state = CAL_RUN;
        g_cal.start = now;
        g_cal.n = 0;
        for (int i = 0; i < 4; i++) g_cal.sum[i] = 0, g_cal.lo[i] = 32767, g_cal.hi[i] = -32768;
    }
    for (int i = 0; i < 4; i++) {
        g_cal.sum[i] += raw[i];
        if (raw[i] < g_cal.lo[i]) g_cal.lo[i] = raw[i];
        if (raw[i] > g_cal.hi[i]) g_cal.hi[i] = raw[i];
    }
    g_cal.n++;
    if (now - g_cal.start < CAL_RUN_NS) return menu_text(UI_MENU_STICK_CALIBRATING);
    for (int i = 0; i < 4; i++)
        if (g_cal.hi[i] - g_cal.lo[i] > CAL_SPREAD) {
            cal_finish(UI_MENU_STICK_MOVED);
            return menu_text(g_cal.note);
        }
    // A center inside the default deadzone (2500 of 32767) changes nothing a player can feel, so it is not saved, and an
    // earlier center of that stick is cleared; a stick whose deadzone is set lower keeps any offset larger than its own
    // deadzone. Inside means what the shape tests: each axis for Per axis, the distance from the center for Round (a
    // stick resting at 2400,2400 is past a round 2500 deadzone and needs its center). A center is saved at most
    // INPUT_STICK_CENTER_MAX off on each axis, the most input_stick_center_parse (input_map.c) applies, so xcx.ini holds
    // what is applied.
    bool round = !strcmp(cfg_value("XCX_STICK_DEADZONE_SHAPE"), "round");
    static const char *const keys[2] = {"XCX_STICK_CENTER_L", "XCX_STICK_CENTER_R"};
    static const char *const reset_keys[2] = {"STICK_CENTER_L", "STICK_CENTER_R"};   // cfg_reset takes them without XCX_
    static const char *const dead_keys[2] = {"XCX_STICK_DEADZONE_L", "XCX_STICK_DEADZONE_R"};
    for (int st = 0; st < 2; st++) {
        int cx = (int)lrint((double)g_cal.sum[st * 2] / g_cal.n), cy = (int)lrint((double)g_cal.sum[st * 2 + 1] / g_cal.n);
        double dead = cfg_double(dead_keys[st]) / 100 * 32767;
        double keep = dead < 2500 ? (dead < 0 ? 0 : dead) : 2500;
        bool outside = round ? hypot((double)cx, (double)cy) > keep : abs(cx) > keep || abs(cy) > keep;
        if (outside) {
            const int m = INPUT_STICK_CENTER_MAX;
            cx = cx < -m ? -m : cx > m ? m : cx;
            cy = cy < -m ? -m : cy > m ? m : cy;
            char v[32];
            snprintf(v, sizeof v, "%d,%d", cx, cy);
            cfg_set(keys[st], v);
        } else if (cfg_is_set(keys[st])) {
            cfg_reset(&reset_keys[st], 1);
        }
    }
    opt_save_soon();
    rt_log("menu: stick centers calibrated over %d samples: left %s, right %s", g_cal.n,
           cfg_is_set(keys[0]) ? cfg_value(keys[0]) : "none (inside the deadzone)",
           cfg_is_set(keys[1]) ? cfg_value(keys[1]) : "none (inside the deadzone)");
    cal_finish(UI_MENU_STICK_CALIBRATED);
    return menu_text(g_cal.note);
}

// Both sticks as the controller reports them and as the game sees them, side by side; nothing without a gamepad.
static void stick_view(float scale) {
    int16_t raw[4];
    int32_t shaped[4];
    if (!input_pad_sticks(raw, shaped)) return;
    float r = roundf(52 * scale), gap = 40 * scale, pad = roundf(8 * scale);   // whole pixels, as every row
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    static const char *const dead_keys[2] = {"XCX_STICK_DEADZONE_L", "XCX_STICK_DEADZONE_R"};
    static const char *const center_keys[2] = {"XCX_STICK_CENTER_L", "XCX_STICK_CENTER_R"};
    bool round = !strcmp(cfg_value("XCX_STICK_DEADZONE_SHAPE"), "round");
    const ImU32 ring = IM_COL32(90, 220, 245, 110), grey = IM_COL32(170, 175, 185, 255), cyan = IM_COL32(90, 220, 245, 255),
                warn = IM_COL32(242, 168, 102, 255);
    for (int st = 0; st < 2; st++) {
        ImVec2 c(p.x + pad + r + st * (2 * r + gap), p.y + pad + r);
        float k = r / 32767.0f;
        int32_t cx, cy;
        input_stick_center_parse(cfg_get(center_keys[st]), &cx, &cy);
        double dead = cfg_double(dead_keys[st]) / 100;
        float full = 32767.0f - (float)(abs(cx) > abs(cy) ? abs(cx) : abs(cy));
        ImVec2 cc(c.x + cx * k, c.y + cy * k);
        dl->AddCircle(c, r, ring, 48, 1.5f * scale);
        if (round) {
            dl->AddCircleFilled(cc, (float)(dead * full * k), IM_COL32(90, 220, 245, 28), 48);
            dl->AddCircle(cc, (float)(dead * full * k), ring, 48, 1.0f * scale);
        } else {   // per axis: center while both axes are under it (input_map.c stick_axis)
            float hx = (float)(dead * (32767 - abs(cx)) * k), hy = (float)(dead * (32767 - abs(cy)) * k);
            dl->AddRectFilled(ImVec2(cc.x - hx, cc.y - hy), ImVec2(cc.x + hx, cc.y + hy), IM_COL32(90, 220, 245, 28));
            dl->AddRect(ImVec2(cc.x - hx, cc.y - hy), ImVec2(cc.x + hx, cc.y + hy), ring, 0, 0, 1.0f * scale);
        }
        float t = 5 * scale;
        dl->AddLine(ImVec2(cc.x - t, cc.y), ImVec2(cc.x + t, cc.y), grey, 1.0f * scale);
        dl->AddLine(ImVec2(cc.x, cc.y - t), ImVec2(cc.x, cc.y + t), grey, 1.0f * scale);
        bool live = shaped[st * 2] || shaped[st * 2 + 1];
        dl->AddCircleFilled(ImVec2(c.x + raw[st * 2] * k, c.y + raw[st * 2 + 1] * k), 4.5f * scale, live ? warn : grey);
        if (live)
            dl->AddCircleFilled(ImVec2(c.x + shaped[st * 2] * k, c.y - shaped[st * 2 + 1] * k), 4.5f * scale, cyan);
        dl->AddText(ImVec2(c.x - r, c.y - r), grey, st ? "R" : "L");
    }
    ImGui::Dummy(ImVec2(2 * (2 * r + pad) + gap, 2 * (r + pad)));
    opt_text(UI_MENU_STICK_LEGEND);
}

// The deadzone steps: whole percents 0..50 and 7.63, the default (2500 of 32767, the runtime's original deadzone).
enum { DEAD_STEPS = 52 };
static const char *const *dead_list(bool names) {
    static char text[2][DEAD_STEPS][12];
    static const char *ptr[2][DEAD_STEPS];
    if (!ptr[0][0])
        for (int i = 0, pct = 0; i < DEAD_STEPS; i++) {
            const char *v = i == 8 ? "7.63" : nullptr;
            if (v) snprintf(text[0][i], sizeof text[0][i], "%s", v);
            else snprintf(text[0][i], sizeof text[0][i], "%d", pct++);
            snprintf(text[1][i], sizeof text[1][i], "%s %%", text[0][i]);
            ptr[0][i] = text[0][i], ptr[1][i] = text[1][i];
        }
    return ptr[names];
}

// A deadzone row: "8" and "8.0" read as the same step; a value off the list (an edited xcx.ini) shows as it is.
static void dead_row(const char *key, UiTextId label, UiTextId desc) {
    const char *const *values = dead_list(false);
    double v = cfg_double(key);
    int cur = -1;
    for (int i = 0; i < DEAD_STEPS; i++)
        if (fabs(strtod(values[i], nullptr) - v) < 0.001) cur = i;
    if (TEST_HOOKS_ON() && plan_running()) {   // the test plan logs what the row shows when it changes
        static char shown[2][32];
        char now[32];
        snprintf(now, sizeof now, "%s", cur >= 0 ? dead_list(true)[cur] : cfg_value(key));
        char *last = shown[strcmp(key, "XCX_STICK_DEADZONE_L") != 0];
        if (strcmp(now, last)) {
            snprintf(last, sizeof shown[0], "%s", now);
            rt_log("menu: test hook: row %s shows %s (%s)", key, now, cur >= 0 ? "a step" : "off the list");
        }
    }
    opt_choice_list(key, label, values, dead_list(true), DEAD_STEPS, desc, cur);
}

static void stick_rows(float scale) {
    opt_group(UI_MENU_STICK_GROUP);
    dead_row("XCX_STICK_DEADZONE_L", UI_MENU_STICK_DEAD_L, UI_MENU_STICK_DEAD_L_DESC);
    dead_row("XCX_STICK_DEADZONE_R", UI_MENU_STICK_DEAD_R, UI_MENU_STICK_DEAD_R_DESC);
    static const UiTextId shapes[] = {UI_MENU_STICK_SHAPE_AXIS, UI_MENU_STICK_SHAPE_ROUND};
    opt_choice("XCX_STICK_DEADZONE_SHAPE", UI_MENU_STICK_SHAPE, shapes, 2, UI_MENU_STICK_SHAPE_DESC);
    // the test plan's pictures show the stick rows: held every frame of a step, as opening the menu scrolls to the top
    if (TEST_HOOKS_ON() && plan_in_step()) ImGui::SetScrollHereY(0.0f);
    if (opt_button("##stick_calibrate", UI_MENU_STICK_CALIBRATE, UI_MENU_STICK_CALIBRATE_DESC, cal_tick()) &&
        g_cal.state == CAL_IDLE) {
        g_cal.state = CAL_WAIT;
        g_cal.start = plat_now_ns();
        g_cal.note_until = 0;
    }
    bool can_clear = cfg_is_set("XCX_STICK_CENTER_L") || cfg_is_set("XCX_STICK_CENTER_R");
    if (TEST_HOOKS_ON() && plan_running()) {   // the test plan logs whether the Clear row can be used
        static int clear_logged = -1;
        if (clear_logged != (int)can_clear) {
            clear_logged = can_clear;
            rt_log("menu: test hook: Clear stick calibration %s", can_clear ? "usable" : "grayed");
        }
    }
    if (!can_clear) opt_disable_next(UI_MENU_STICK_CLEAR_NONE);
    if (opt_button("##stick_clear", UI_MENU_STICK_CLEAR, UI_MENU_STICK_CLEAR_DESC)) {
        static const char *const keys[] = {"STICK_CENTER_L", "STICK_CENTER_R"};   // cfg_reset takes them without XCX_
        cfg_reset(keys, 2);
        opt_save_soon();
    }
    stick_view(scale);
}

// "in use: Right" under Automatic: the confirm button Automatic picked for the connected pad (input.c pad_layout_get),
// so the row says which physical button confirms without opening the description (#225). NULL without a pad or when a
// button is chosen outright.
static const char *pad_layout_note(void) {
    int l = input_pad_layout();
    const char *set = cfg_value("XCX_PAD_LAYOUT");
    if (l < 0 || (strcasecmp(set, "nintendo") == 0 || strcasecmp(set, "xbox") == 0)) return nullptr;
    static char note[96];
    snprintf(note, sizeof note, menu_text(UI_MENU_PAD_LAYOUT_IN_USE),
             menu_text(l == PAD_LAYOUT_XBOX ? UI_MENU_PAD_LAYOUT_XBOX : UI_MENU_PAD_LAYOUT_NINTENDO));
    return note;
}

// The Controls tab opens on two panes, Controller and Keyboard and mouse; each leads to a page with that device's
// settings and bindings only. What both share (the button icons) is on the first page, under the panes.
enum { CTL_HOME, CTL_PAD, CTL_KEYS };
static int g_ctl_page;           // the page shown; the first one again whenever the player comes from another tab
static int g_ctl_want = -1;      // a test plan's page for the next layout, -1 none
static int g_ctl_focus = -1;     // the first page's pane that takes the cursor (back from its page), -1 none

static void ctl_open(int page) {
    if (page == g_ctl_page) return;
    if (TEST_HOOKS_ON())
        rt_log("menu: test hook: Controls page: %s", page == CTL_PAD ? "controller" : page == CTL_KEYS ? "keyboard" : "panes");
    g_ctl_page = page;
}

// B or Esc on a device's page: back to the panes, the cursor on the one it came from. False on the first page.
static bool ctl_back(void) {
    if (g_ctl_page == CTL_HOME) return false;
    g_ctl_focus = g_ctl_page;
    ctl_open(CTL_HOME);
    return true;
}

// The page that has the row opt_focus_key asks for (What's new's Try it, a test plan, a cell after its capture), or -1.
// tests/controls_pages_test.py checks that the pages' rows are in here.
static int ctl_page_of(const char *key) {
    if (!strncmp(key, "BIND_", 5)) return strstr(key, "#2") ? CTL_PAD : CTL_KEYS;
    static const struct { const char *prefix; int page; } rows[] = {
        {"XCX_GLYPH_", CTL_HOME}, {"XCX_PAD_LAYOUT", CTL_PAD}, {"XCX_MOTION", CTL_PAD}, {"XCX_RUMBLE_", CTL_PAD},
        {"XCX_STICK_", CTL_PAD}, {"##stick_", CTL_PAD}, {"##binds_reset_pad", CTL_PAD}, {"XCX_MOUSE_SENS", CTL_KEYS},
        {"XCX_WALK_", CTL_KEYS}, {"XCX_KEY_LAYOUT", CTL_KEYS}, {"##binds_reset_keys", CTL_KEYS},
    };
    for (const auto &r : rows)
        if (!strncmp(key, r.prefix, strlen(r.prefix))) return r.page;
    return -1;
}

// The panes' pictures, lines and dots, 150 x 100 units at p, k pixels a unit.
static void ctl_art(ImDrawList *dl, ImVec2 p, float k, bool pad, ImU32 col) {
    auto at = [&](float x, float y) { return ImVec2(p.x + x * k, p.y + y * k); };
    float th = 2.4f * k;
    if (pad) {
        // the outline, clockwise from the top edge's right end; the left half mirrors the right one. It must not end on
        // the point it starts from: ImGui draws a closed line twice as thick there.
        dl->PathLineTo(at(92, 17));
        dl->PathBezierCubicCurveTo(at(97, 17), at(99, 14), at(106, 14));
        dl->PathBezierCubicCurveTo(at(120, 14), at(129, 21), at(132, 35));
        dl->PathBezierCubicCurveTo(at(135, 50), at(142, 68), at(142, 80));
        dl->PathBezierCubicCurveTo(at(142, 94), at(129, 96), at(121, 86));
        dl->PathBezierCubicCurveTo(at(114, 77), at(109, 72), at(99, 72));
        dl->PathLineTo(at(51, 72));
        dl->PathBezierCubicCurveTo(at(41, 72), at(36, 77), at(29, 86));
        dl->PathBezierCubicCurveTo(at(21, 96), at(8, 94), at(8, 80));
        dl->PathBezierCubicCurveTo(at(8, 68), at(15, 50), at(18, 35));
        dl->PathBezierCubicCurveTo(at(21, 21), at(30, 14), at(44, 14));
        dl->PathBezierCubicCurveTo(at(51, 14), at(53, 17), at(58, 17));
        dl->PathStroke(col, ImDrawFlags_Closed, th);
        for (ImVec2 stick : {at(44, 36), at(91, 56)}) {
            dl->AddCircle(stick, 8.5f * k, col, 32, th);
            dl->AddCircleFilled(stick, 3.8f * k, col);
        }
        // the D-pad: a cross, 7 from the middle to each end, 4.8 wide
        static const ImVec2 cross[] = {{-2.4f, -7}, {2.4f, -7}, {2.4f, -2.4f}, {7, -2.4f}, {7, 2.4f}, {2.4f, 2.4f},
                                       {2.4f, 7}, {-2.4f, 7}, {-2.4f, 2.4f}, {-7, 2.4f}, {-7, -2.4f}, {-2.4f, -2.4f}};
        for (const ImVec2 &c : cross) dl->PathLineTo(at(59 + c.x, 56 + c.y));
        dl->PathStroke(col, ImDrawFlags_Closed, 2.0f * k);
        static const ImVec2 face[] = {{0, -7.2f}, {7.2f, 0}, {0, 7.2f}, {-7.2f, 0}};
        for (const ImVec2 &c : face) dl->AddCircleFilled(at(106 + c.x, 36 + c.y), 2.8f * k, col);
        dl->AddCircleFilled(at(68, 33), 1.6f * k, col);   // Minus and Plus
        dl->AddCircleFilled(at(82, 33), 1.6f * k, col);
        return;
    }
    dl->AddRect(at(6, 30), at(102, 76), col, 5 * k, 0, th);
    for (int r = 0; r < 2; r++)
        for (int c = 0; c < 5; c++) dl->AddLine(at(18 + c * 16.0f, 43 + r * 11.0f), at(26 + c * 16.0f, 43 + r * 11.0f), col, th);
    dl->AddLine(at(34, 65), at(74, 65), col, th);
    dl->AddRect(at(114, 28), at(144, 76), col, 15 * k, 0, th);
    dl->AddLine(at(129, 28), at(129, 46), col, th);
}

// One line of text centred on x, at most room wide (drawn smaller when it is longer).
static void ctl_line(ImDrawList *dl, float x, float y, float room, float size, ImU32 col, const char *t) {
    float w = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, t).x;
    if (w > room) size *= room / w, w = room;
    dl->AddText(ImGui::GetFont(), size, ImVec2(roundf(x - w * 0.5f), roundf(y)), col, t);
}

// One pane of the first page: a nav item, true on A, Enter or a click.
static bool ctl_pane(int page, ImVec2 size, float scale, bool focus) {
    const bool pad = page == CTL_PAD, in_use = g_pad_last == pad;
    char label[160];
    snprintf(label, sizeof label, "%s###ctl%d", menu_text(pad ? UI_MENU_PAD_GROUP : UI_MENU_KEYBOARD_GROUP), page);
    ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   // the pane itself shows the selection
    bool clicked = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
    ImGui::PopStyleColor();
    if (focus) {
        ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
        ImGui::SetNavCursorVisible(true);
    }
    bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
    if (hov || foc) opt_desc(pad ? UI_MENU_PAD_DESC : UI_MENU_KEYBOARD_DESC, hov);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (look::on()) {
        look::row_plate(dl, a, b, roundf(14 * scale), scale, foc, hov);
    } else {
        dl->AddRectFilled(a, b, hov || foc ? IM_COL32(255, 255, 255, 22) : IM_COL32(0, 0, 0, 40), 8 * scale);
        dl->AddRect(a, b, hov || foc ? IM_COL32(90, 220, 245, 255) : IM_COL32(255, 255, 255, 38), 8 * scale, 0,
                    hov || foc ? 2.0f : 1.0f);
    }
    // the picture, the name, what is on the page and one line of state, as a block in the middle of the pane
    float fs = ImGui::GetFontSize(), art = fminf(size.y * 0.42f, 150 * scale), k = art / 100, room = size.x - 32 * scale;
    float x = (a.x + b.x) * 0.5f, y = a.y + (size.y - art - fs * 4.1f) * 0.5f;
    ctl_art(dl, ImVec2(x - 75 * k, y), k, pad, look::kLabel);
    y += art + fs * 0.3f;
    ctl_line(dl, x, y, room, fs * 1.3f, look::kText, menu_text(pad ? UI_MENU_PAD_GROUP : UI_MENU_KEYBOARD_GROUP));
    y += fs * 1.65f;
    ctl_line(dl, x, y, room, fs * 0.9f, look::kTabText, menu_text(pad ? UI_MENU_PAD_ABOUT : UI_MENU_KEYBOARD_ABOUT));
    y += fs * 1.25f;
    if (pad && input_pad_layout() < 0)
        ctl_line(dl, x, y, room, fs * 0.8f, look::kDisabled, menu_text(UI_MENU_STICK_NO_PAD));
    else if (in_use)
        ctl_line(dl, x, y, room, fs * 0.8f, IM_COL32(242, 168, 102, 255), menu_text(UI_MENU_DEVICE_IN_USE));
    return clicked;
}

static void ctl_home(float scale) {
    int focus = g_ctl_focus;
    g_ctl_focus = -1;
    if (opt_take_focus_first() && focus < 0) focus = g_pad_last ? CTL_PAD : CTL_KEYS;   // the device in use
    const float gap = roundf(14 * scale), w = floorf((ImGui::GetContentRegionAvail().x - gap) * 0.5f);
    const ImVec2 size(w, floorf(ImGui::GetContentRegionAvail().y * 0.56f));
    int open = -1;
    if (ctl_pane(CTL_PAD, size, scale, focus == CTL_PAD)) open = CTL_PAD;
    ImGui::SameLine(0, gap);
    if (ctl_pane(CTL_KEYS, size, scale, focus == CTL_KEYS)) open = CTL_KEYS;

    opt_begin("##controls", scale);
    opt_group(UI_MENU_GLYPH_GROUP);
    static const char *const glyph_values[] = {"auto","original","playstation","xbox","steam","keyboard"};
    const char *glyph_names[] = {menu_text(UI_MENU_GLYPH_AUTOMATIC), "Nintendo Switch", "PlayStation", "Xbox",
                                 menu_text(UI_MENU_GLYPH_STEAM), menu_text(UI_MENU_GLYPH_KEYBOARD)};
    if (!glyph_build_supported()) opt_disable_next(UI_MENU_GLYPH_UNSUPPORTED);
    opt_choice_list("XCX_GLYPH_STYLE", UI_MENU_GLYPH_STYLE, glyph_values, glyph_names, GLYPH_STYLE_COUNT,
                    UI_MENU_GLYPH_STYLE_DESC);
    static const char *const appearance_values[] = {"colored","standard"};
    const char *appearance_names[] = {menu_text(UI_MENU_GLYPH_COLORED), menu_text(UI_MENU_GLYPH_STANDARD)};
    if (!glyph_build_supported()) opt_disable_next(UI_MENU_GLYPH_UNSUPPORTED);
    opt_choice_list("XCX_GLYPH_APPEARANCE", UI_MENU_GLYPH_APPEARANCE, appearance_values, appearance_names, 2,
                    UI_MENU_GLYPH_APPEARANCE_DESC);
    opt_end();
    if (open >= 0) {
        ctl_open(open);
        opt_focus_first();   // the page's first row, at the next frame
    }
}

// "Controls > Controller" over a device's page. Its first word goes back for the mouse; the cursor skips it, as B and Esc
// go back from anywhere on the page.
static void ctl_crumb(const char *page, float scale) {
    const char *home = menu_text(UI_MENU_TAB_CONTROLS);
    ImVec2 p = ImGui::GetCursorScreenPos(), ts = ImGui::CalcTextSize(home);
    bool back = ImGui::InvisibleButton("##ctl_home", ts), hov = ImGui::IsItemHovered();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddText(p, hov ? look::kRim : look::kLabel, home);
    if (hov) dl->AddLine(ImVec2(p.x, p.y + ts.y), ImVec2(p.x + ts.x, p.y + ts.y), look::kRim, 1.0f * scale);
    char rest[128];
    snprintf(rest, sizeof rest, "  >  %s", page);
    dl->AddText(ImVec2(p.x + ts.x, p.y), look::kTabText, rest);
    if (back) ctl_back();
}

static void ctl_pad_page(float scale) {
    ctl_crumb(menu_text(UI_MENU_PAD_GROUP), scale);
    opt_begin("##controls_pad", scale);
    opt_group(UI_MENU_PAD_GROUP);
    static const UiTextId layout[] = {UI_MENU_PAD_LAYOUT_AUTO, UI_MENU_PAD_LAYOUT_NINTENDO, UI_MENU_PAD_LAYOUT_XBOX};
    opt_choice("XCX_PAD_LAYOUT", UI_MENU_PAD_LAYOUT, layout, 3, UI_MENU_PAD_LAYOUT_DESC, pad_layout_note());
    opt_toggle("XCX_MOTION", UI_MENU_MOTION, UI_MENU_MOTION_DESC);
    opt_slider("XCX_RUMBLE_STRENGTH", UI_MENU_RUMBLE_STRENGTH, 0, 300, UI_MENU_RUMBLE_STRENGTH_DESC, 10, "%.0f %%");
    opt_slider("XCX_RUMBLE_CURVE", UI_MENU_RUMBLE_CURVE, 0.2f, 1.5f, UI_MENU_RUMBLE_CURVE_DESC, 0.05f, "%.2f");
    opt_toggle("XCX_RUMBLE_TRIGGERS", UI_MENU_RUMBLE_TRIGGERS, UI_MENU_RUMBLE_TRIGGERS_DESC);
    stick_rows(scale);
    binds_rows(scale, true);
    opt_end();
}

static void ctl_keys_page(float scale) {
    ctl_crumb(menu_text(UI_MENU_KEYBOARD_GROUP), scale);
    opt_begin("##controls_keys", scale);
    opt_group(UI_MENU_WALK_GROUP);
    opt_slider("XCX_MOUSE_SENS", UI_MENU_MOUSE_SENS, 0, 10, UI_MENU_MOUSE_SENS_DESC, 0.1f, "%.1f");
    static const char *const walk_values[] = {"none", "lalt", "rshift", "rctrl", "capslock"};
    const char *walk_names[] = {menu_text(UI_MENU_OFF), "L Alt", "R Shift", "R Ctrl", "Caps Lock"};
    opt_choice_list("XCX_WALK_KEY", UI_MENU_WALK_KEY, walk_values, walk_names, 5, UI_MENU_WALK_KEY_DESC);
    opt_slider("XCX_WALK_SCALE", UI_MENU_WALK_SCALE, 0.2f, 0.9f, UI_MENU_WALK_SCALE_DESC, 0.01f, "%.2f");
    binds_rows(scale, false);
    opt_end();
}

// entered: another tab was shown before this one.
static void tab_controls(float scale, bool entered) {
    if (entered) ctl_open(CTL_HOME), g_ctl_focus = -1;
    if (g_ctl_want >= 0) ctl_open(g_ctl_want);
    g_ctl_want = -1;
    if (int page = ctl_page_of(opt_focus_wanted()); page >= 0) ctl_open(page);
    switch (g_ctl_page) {
    case CTL_PAD: ctl_pad_page(scale); break;
    case CTL_KEYS: ctl_keys_page(scale); break;
    default: ctl_home(scale); break;
    }
    binds_after_page();
}

// Built-in cheats whose description carries a note of its own.
static UiTextId cheat_note(const CheatRow &c) {
    if (strcmp(c.source, CHEATS_BUILTIN)) return UI_TEXT_COUNT;
    // The chest cheats leave a chest alone when its drop row holds a key item (tools/data/cheats, docs/cheats.md).
    if (!strcmp(c.name, "Silver Chests Always") || !strcmp(c.name, "Gold Chests Always")) return UI_CHEATS_CHEST_NOTE;
    return UI_TEXT_COUNT;
}

// Built-in cheats that set one thing to different values (tools/data/cheats/EC4ED46BBC4A9EBB.txt): each group is one
// row, Off or one of its cheats, in place of a row per cheat. In most groups only one can act at a time, as they
// change the same game code (tools/cheats.py clashes; the Movement Speed cheats are combined, and the fastest acts).
// The Hovers keep the height they hold in one place, so with two of them on each press moves by both steps. The row
// switches the cheats themselves, so cheats-enabled.txt keeps its lines. tests/cheats_groups_test.py checks the names
// against the cheat list.
struct CheatChoice { const char *cheat, *shown; };
struct CheatGroup {
    const char *label;
    UiTextId desc;
    CheatChoice choices[12];   // ends at the first empty one
};
static const CheatGroup kCheatGroups[] = {
    {"Movement Speed", UI_CHEATS_GROUP_SPEED,
     {{"Movement Speed x2", "x2"}, {"Movement Speed x3", "x3"}, {"Movement Speed x4", "x4"}}},
    {"Hover on ZL, B Up, X Down", UI_CHEATS_GROUP_HOVER,
     {{"Hover on ZL, B Up, X Down (on foot and Skell)", "20 m (and Skell)"},
      {"Hover on ZL, B Up, X Down (on foot)", "20 m Steps"},
      {"Hover in 0.5 m Steps on ZL, B Up, X Down (on foot)", "0.5 m Steps"}}},
    {"Soul Voice Prompts", UI_CHEATS_GROUP_SOUL_VOICE,
     {{"Slow Soul Voice Prompts", "Slow"}, {"Slower Soul Voice Prompts", "Slower"}}},
    {"Affinity", UI_CHEATS_GROUP_AFFINITY,
     {{"Affinity +250", "+250"}, {"Affinity +500", "+500"}, {"Affinity +1000", "+1000"}}},
    {"Class Rank EXP", UI_CHEATS_GROUP_CLASS_EXP, {{"Class Rank EXP x4", "x4"}, {"Class Rank EXP x16", "x16"}}},
    {"EXP", UI_CHEATS_GROUP_EXP,
     {{"EXP x0 (no EXP)", "x0"}, {"EXP x0.5", "x0.5"}, {"EXP x2", "x2"}, {"EXP x3", "x3"}, {"EXP x5", "x5"},
      {"EXP x10", "x10"}, {"EXP x40", "x40"}}},
    {"Damage Dealt", UI_CHEATS_GROUP_DAMAGE,
     {{"Damage Dealt x4", "x4"}, {"Damage Dealt x16", "x16"}, {"One-Hit Kill", "One-Hit Kill"}}},
    {"Enemy Stats", UI_CHEATS_GROUP_ENEMY_STATS,
     {{"Enemy Stats x0.5", "x0.5"}, {"Enemy Stats x2", "x2"}, {"Enemy Stats x3", "x3"}}},
    {"Chests Always", UI_CHEATS_GROUP_CHESTS, {{"Silver Chests Always", "Silver"}, {"Gold Chests Always", "Gold"}}},
    {"Drops Only", UI_CHEATS_GROUP_DROPS,
     {{"Ground Weapons Only", "Ground Weapons"}, {"Ground Armor Only", "Ground Armor"},
      {"Skell Weapons Only", "Skell Weapons"}, {"Skell Armor Only", "Skell Armor"}}},
    {"Ground Weapon Type", UI_CHEATS_GROUP_WEAPON_TYPE,
     {{"Weapon Type: Assault Rifles", "Assault Rifles"}, {"Weapon Type: Sniper Rifles", "Sniper Rifles"},
      {"Weapon Type: Dual Guns", "Dual Guns"}, {"Weapon Type: Gatling Guns", "Gatling Guns"},
      {"Weapon Type: Rayguns", "Rayguns"}, {"Weapon Type: Psycho Launchers", "Psycho Launchers"},
      {"Weapon Type: Longswords", "Longswords"}, {"Weapon Type: Javelins", "Javelins"},
      {"Weapon Type: Dual Swords", "Dual Swords"}, {"Weapon Type: Shields", "Shields"},
      {"Weapon Type: Knives", "Knives"}, {"Weapon Type: Photon Sabers", "Photon Sabers"}}},
};
enum { CHEAT_GROUPS = sizeof kCheatGroups / sizeof *kCheatGroups, CHEAT_GROUP_MAX = 12 };

static bool cheat_label(const char *name) {   // "--- Combat ---": a group label of the cheat list
    size_t len = strlen(name);
    return len > 8 && !strncmp(name, "--- ", 4) && !strcmp(name + len - 4, " ---");
}

// Where the groups' cheats are among the n rows: rows[g][k] the row of choice k (-1 not found), size[g] the choices,
// and group[i] the group row i is drawn in (-1 its own row). A group with a cheat that is missing, can't run, is a
// master code, had a write refused or waits for buttons keeps a row per cheat, so each shows its own state and note.
struct CheatGroupRows {
    int rows[CHEAT_GROUPS][CHEAT_GROUP_MAX], size[CHEAT_GROUPS];
    std::vector<int> group;
};

static void cheat_group_rows(int n, CheatGroupRows &out) {
    out.group.assign((size_t)n, -1);
    bool ok[CHEAT_GROUPS];
    for (int g = 0; g < CHEAT_GROUPS; g++) {
        int k = 0;
        while (k < CHEAT_GROUP_MAX && kCheatGroups[g].choices[k].cheat) out.rows[g][k++] = -1;
        out.size[g] = k;
        ok[g] = k > 1;
    }
    for (int i = 0; i < n; i++) {
        CheatRow c = cheats_row(i);
        if (strcmp(c.source, CHEATS_BUILTIN)) continue;
        for (int g = 0; g < CHEAT_GROUPS; g++)
            for (int k = 0; k < out.size[g]; k++)
                if (out.rows[g][k] < 0 && !strcmp(c.name, kCheatGroups[g].choices[k].cheat)) {
                    out.rows[g][k] = i;
                    if (c.master || c.refused || c.buttons || (c.state != CHEAT_OK && c.state != CHEAT_PATCHED))
                        ok[g] = false;
                }
    }
    for (int g = 0; g < CHEAT_GROUPS; g++) {
        for (int k = 0; k < out.size[g]; k++)
            if (out.rows[g][k] < 0) ok[g] = false;
        for (int k = 0; ok[g] && k < out.size[g]; k++) out.group[(size_t)out.rows[g][k]] = g;
    }
}

// The cheats that change the same code as the given rows (cheats_clash_names), ending in "and N more" where they do
// not all fit in out. Returns how many there are.
static int cheat_clash_list(const int *rows, int nrows, char *out, size_t cap) {
    char more[96];
    snprintf(more, sizeof more, menu_text(UI_CHEATS_CLASH_MORE), 999);   // room for the ending, kept free below
    size_t keep = cap > strlen(more) + 1 ? cap - strlen(more) : 0;
    if (cap) out[0] = 0;
    int shown = 0, n = cheats_clash_names(rows, nrows, out, keep, &shown);
    if (n && !shown) return 0;   // not even one name fits (a name of about 1000 bytes): no note rather than an empty one
    if (n > shown) {
        size_t len = strlen(out);
        snprintf(out + len, cap - len, menu_text(UI_CHEATS_CLASH_MORE), n - shown);
    }
    return n;
}

// How a cheat takes the until-restart mark: the button of the connected gamepad that the menu reads as X, by its own
// label (X on top of a Switch-style pad, X or Square on the left of an Xbox or PlayStation pad in the Xbox layout, or a
// rebound button), and a right-click; a right-click alone without a gamepad. Worked out once a frame for all rows.
static const char *mark_how(void) {
    static char buf[96];
    static int frame = -1;
    if (frame != ImGui::GetFrameCount()) {
        frame = ImGui::GetFrameCount();
        const char *b = binds_pad_button(B_X);
        if (b) snprintf(buf, sizeof buf, menu_text(UI_CHEATS_MARK_PAD), b);
        else snprintf(buf, sizeof buf, "%s", menu_text(UI_CHEATS_MARK_MOUSE));
    }
    return buf;
}

// The row of group g: Off, or the choice that is on. More than one can be on only where the cheats don't clash:
// Movement Speed (combined: the fastest acts, the last of the list) and Hover (their steps add up). The last one on
// is shown, and a pick switches the others off. Clashing cheats are down to one at load already (cheats.c
// settle_clashes).
static void cheat_group_row(int g, const CheatGroupRows &gr) {
    const CheatGroup &grp = kCheatGroups[g];
    const char *names[CHEAT_GROUP_MAX + 1];
    names[0] = menu_text(UI_MENU_OFF);
    int cur = 0, size = gr.size[g];
    for (int k = 0; k < size; k++) {
        names[k + 1] = grp.choices[k].shown;
        if (cheats_row(gr.rows[g][k]).enabled) cur = k + 1;
    }
    char desc[2048];
    int len = snprintf(desc, sizeof desc, "%s%s", menu_text(grp.desc), menu_text(UI_CHEATS_GROUP_NOTE));
    if (len > 0 && len < (int)sizeof desc)
        len += snprintf(desc + len, sizeof desc - len, menu_text(UI_CHEATS_GROUP_SESSION_HINT), mark_how());
    CheatRow c = cheats_row(gr.rows[g][cur ? cur - 1 : 0]);   // the cheat behind the choice (Off: the first)
    if (cur && len > 0 && len < (int)sizeof desc)   // by its name in the cheat list, which can say more
        len += snprintf(desc + len, sizeof desc - len, menu_text(UI_CHEATS_GROUP_NOW), c.name);
    UiTextId note = cheat_note(c);   // the chest note, also while Off: both chest cheats have it
    if (note != UI_TEXT_COUNT && len > 0 && len < (int)sizeof desc)
        len += snprintf(desc + len, sizeof desc - len, "%s", menu_text(note));
    // Cheats outside the group on the same code (a mod's copy of one of them): a pick here switches them off, and
    // switching one of them on leaves this row at Off (cheats_set), so the row says why.
    char clash[1024];
    if (cheat_clash_list(gr.rows[g], size, clash, sizeof clash) && len > 0 && len < (int)sizeof desc)
        snprintf(desc + len, sizeof desc - len, menu_text(UI_CHEATS_GROUP_CLASH), clash);
    char id[32];
    snprintf(id, sizeof id, "##cheatgroup%d", g);
    // the mark is the cheat's that is on; X on the row while Off switches its first value on, marked, as on a cheat's
    // own row
    bool session = cur && c.session;
    opt_mark_next(session ? menu_text(UI_CHEATS_SESSION_MARK) : NULL);
    int nv = opt_choice_text(id, grp.label, desc, names, size + 1, cur);
    if (opt_mark_flipped()) {
        session = !session;
        if (cur && nv < 0) cheats_set_session(gr.rows[g][cur - 1], session);   // a new value takes it below
        else if (nv < 0) nv = 1;   // switched on below, with the mark
    }
    if (nv < 0) return;
    for (int k = 0; k < size; k++)   // off first, so the one switched on is never undone by a clash of the others
        if (k + 1 != nv && cheats_row(gr.rows[g][k]).enabled) cheats_set(gr.rows[g][k], 0);
    if (nv) {
        cheats_set(gr.rows[g][nv - 1], 1);
        if (session) cheats_set_session(gr.rows[g][nv - 1], 1);   // another value of a marked row stays marked
    }
}

// ---- Cheats: the built-in cheats or each mod folder's (cheats.c), one list at a time when there are both, so a
// player's own cheats are not at the end of the long built-in list. Nothing here is a setting: the rows are built from
// the cheat files and cheats-enabled.txt keeps them.
static void tab_cheats(float scale) {
    opt_begin("##cheats", scale);
    char line[4400];
    int n = cheats_count();
    if (n) opt_text(UI_CHEATS_WARN, true);
    else opt_text(UI_CHEATS_NONE);
    int counts[2] = {0, 0};   // rows a player can see: built-in, from cheat files
    for (int i = 0; i < n; i++) {
        CheatRow c = cheats_row(i);
        if (!cheat_label(c.name) && c.state != CHEAT_HIDDEN) counts[strcmp(c.source, CHEATS_BUILTIN) != 0]++;
    }
    CheatGroupRows gr;
    cheat_group_rows(n, gr);
    static int shown = -1;   // 0 built-in, 1 cheat files; first the player's own when there are any
    if (shown < 0 || !counts[shown]) shown = counts[1] ? 1 : 0;
    if (counts[0] && counts[1]) {
        char value[96];
        snprintf(value, sizeof value, menu_text(shown ? UI_CHEATS_LIST_FILES : UI_CHEATS_LIST_BUILTIN), counts[shown]);
        if (opt_button("##cheats_list", UI_CHEATS_LIST, UI_CHEATS_LIST_DESC, value)) shown ^= 1;
    }
    if (n) {   // every cheat that is on, in both lists, off at once
        // a second press within 3 s: with one list this is the tab's first row, which takes the cursor when the tab
        // opens, so a single stray A must not undo every pick. Armed only while the row is drawn frame after frame:
        // another tab or a closed menu disarms it.
        static uint64_t armed;   // plat_now_ns deadline of the second press, 0 none
        static int drawn;        // the frame the row was last drawn
        uint64_t now = plat_now_ns();
        int frame = ImGui::GetFrameCount();
        if (armed && (now > armed || drawn != frame - 1)) armed = 0;
        drawn = frame;
        int on = cheats_on_count();
        if (!on) armed = 0;
        char value[64];
        value[0] = 0;
        if (armed) snprintf(value, sizeof value, "%s", menu_text(UI_CHEATS_ALL_OFF_AGAIN));
        else if (on) snprintf(value, sizeof value, menu_text(UI_CHEATS_ALL_OFF_COUNT), on);
        if (!on) opt_disable_next(UI_CHEATS_ALL_OFF_NONE);
        if (opt_button("##cheats_all_off", UI_CHEATS_ALL_OFF, UI_CHEATS_ALL_OFF_DESC, value)) {
            if (armed) cheats_all_off(), armed = 0;
            else armed = now + 3000000000ull;
        }
    }
    const char *group = NULL;
    for (int i = 0; i < n; i++) {
        CheatRow c = cheats_row(i);
        if ((strcmp(c.source, CHEATS_BUILTIN) != 0) != (shown == 1)) continue;
        if (!group || strcmp(group, c.source)) {   // a heading per source, as the rows come in source order
            group = c.source;
            ImGui::Dummy(ImVec2(0, 6 * scale));
            opt_text_raw(c.source);
            if (!strcmp(c.source, CHEATS_BUILTIN)) opt_text(UI_CHEATS_CREDITS);
        }
        if (cheat_label(c.name)) {   // "--- Combat ---": a group label of the cheat list
            // A label over one group row alone (Force Ground Weapon Type) is left out: the row names it.
            int only = -2;
            for (int j = i + 1; j < n; j++) {
                CheatRow r = cheats_row(j);
                if (strcmp(r.source, c.source) || cheat_label(r.name)) break;
                if (r.state == CHEAT_HIDDEN) continue;
                int g = gr.group[(size_t)j];
                only = g >= 0 && (only == -2 || only == g) ? g : -1;
                if (only < 0) break;
            }
            if (only >= 0) continue;
            snprintf(line, sizeof line, "%.*s", (int)(strlen(c.name) - 8), c.name + 4);
            opt_group_raw(line);
            continue;
        }
        if (c.state == CHEAT_HIDDEN) continue;   // a code cave, a restore or a note: nothing of its own to switch
        int g = gr.group[(size_t)i];
        if (g >= 0) {   // one row for the group, where its first cheat is
            if (gr.rows[g][0] == i) cheat_group_row(g, gr);
            continue;
        }
        char id[32], desc[2048];
        snprintf(id, sizeof id, "##cheat%d", i);
        int builtin = !strcmp(c.source, CHEATS_BUILTIN);
        bool runs = c.state == CHEAT_OK || c.state == CHEAT_PATCHED;
        int len = snprintf(desc, sizeof desc, "%s",
                           menu_text(c.state == CHEAT_WRITES_CODE ? UI_CHEATS_CODE
                                     : c.state == CHEAT_NOT_BUILT ? UI_CHEATS_NOT_BUILT
                                     : c.state == CHEAT_UNSUPPORTED ? UI_CHEATS_UNSUPPORTED
                                     : c.state == CHEAT_MALFORMED ? UI_CHEATS_BAD
                                     : c.master                   ? UI_CHEATS_MASTER
                                     : c.refused                  ? UI_CHEATS_REFUSED
                                     : c.state == CHEAT_PATCHED   ? UI_CHEATS_PATCHED
                                     : builtin                    ? UI_CHEATS_BUILTIN
                                                                  : UI_CHEATS_DESC));
        bool markable = runs && !c.master;
        if (markable && len > 0 && len < (int)sizeof desc)   // early: a long clash list below must not cut it off
            len += snprintf(desc + len, sizeof desc - len, menu_text(UI_CHEATS_SESSION_HINT), mark_how());
        if (len > 0 && len < (int)sizeof desc && c.state == CHEAT_UNSUPPORTED && *c.note)
            len += snprintf(desc + len, sizeof desc - len, "\n\n%s", c.note);
        if (len > 0 && len < (int)sizeof desc && c.buttons)
            len += snprintf(desc + len, sizeof desc - len, menu_text(UI_CHEATS_BUTTONS), (unsigned)c.buttons);
        UiTextId note = cheat_note(c);
        if (note != UI_TEXT_COUNT && len > 0 && len < (int)sizeof desc)
            len += snprintf(desc + len, sizeof desc - len, "%s", menu_text(note));
        char clash[1024];   // the cheats it is one choice with: switching it on switches them off (cheats_set)
        if (runs && cheat_clash_list(&i, 1, clash, sizeof clash) && len > 0 && len < (int)sizeof desc)
            snprintf(desc + len, sizeof desc - len, menu_text(UI_CHEATS_CLASH_NOTE), clash);
        if (c.state == CHEAT_WRITES_CODE || c.state == CHEAT_UNSUPPORTED) opt_disable_next(UI_CHEATS_NOTE_CODE);
        else if (c.state == CHEAT_NOT_BUILT) opt_disable_next(UI_CHEATS_NOTE_SETUP);
        else if (c.state == CHEAT_MALFORMED) opt_disable_next(UI_CHEATS_NOTE_BAD);
        else if (c.master) opt_disable_next(UI_CHEATS_NOTE_MASTER);
        if (markable) opt_mark_next(c.session ? menu_text(UI_CHEATS_SESSION_MARK) : NULL);
        if (opt_row_text(id, c.name, desc, (c.enabled || c.master) && runs) && runs && !c.master)
            cheats_set(i, !c.enabled);
        else if (markable && opt_mark_flipped()) {   // X on an Off cheat: on, until the next start
            if (!c.enabled) cheats_set(i, 1);
            cheats_set_session(i, !c.session);
        }
    }
    opt_group(UI_CHEATS_WHERE);
    if (opt_button("##cheats_reload", UI_CHEATS_RELOAD, UI_CHEATS_RELOAD_DESC)) {
        cheats_reload();
        g_font_scale = 0;   // the atlas may need the glyphs of the reloaded names
    }
    if (cheats_other_builds()) {
        snprintf(line, sizeof line, menu_text(UI_CHEATS_OTHER_BUILDS), cheats_other_builds());
        opt_text_raw(line);
    }
    snprintf(line, sizeof line, menu_text(UI_CHEATS_BUILD), *cheats_build_id() ? cheats_build_id() : "?");
    opt_text_raw(line);
    const char *dir = romfs_mods_dir();
    if (dir) {
        snprintf(line, sizeof line, "%s", dir);
        opt_text_raw(line);
    }
    opt_end();
}

// ---- Advanced: the testing and troubleshooting keys, the bug report helpers and the reset of every setting

// A worker count with no fixed default: Automatic (unset), then the common counts up to max_count.
static void row_threads(const char *key, UiTextId label, UiTextId desc, int max_count) {
    static const char *const vals[] = {"", "1", "2", "4", "6", "8", "12", "16", "24", "32", "48", "64"};
    static const int nums[] = {0, 1, 2, 4, 6, 8, 12, 16, 24, 32, 48, 64};
    enum { MAX = sizeof vals / sizeof *vals };
    const char *names[MAX];
    int n = 0;
    for (int i = 0; i < MAX && nums[i] <= max_count; i++) names[n++] = i ? vals[i] : menu_text(UI_MENU_AUTO);
    opt_choice_list(key, label, vals, names, n, desc);
}

// A free-text key shown as Off (unset) / On (value set): On writes on_value, any set value reads as On.
static void row_set_or_not(const char *key, UiTextId label, UiTextId desc, const char *on_value) {
    const char *vals[] = {"", on_value}, *names[] = {menu_text(UI_MENU_OFF), menu_text(UI_MENU_ON)};
    opt_choice_list(key, label, vals, names, 2, desc, *cfg_value(key) ? 1 : 0);
}

static bool validation_layer_present(void) {
    static int have = -1;
    if (have < 0) {
        uint32_t n = 0;
        vkEnumerateInstanceLayerProperties(&n, nullptr);
        VkLayerProperties *l = (VkLayerProperties *)calloc(n ? n : 1, sizeof *l);
        if (l && vkEnumerateInstanceLayerProperties(&n, l) >= 0)
            for (uint32_t i = 0; i < n && have <= 0; i++) have = !strcmp(l[i].layerName, "VK_LAYER_KHRONOS_validation");
        free(l);
        if (have < 0) have = 0;
    }
    return have != 0;
}

// Every setting the menu shows back to its default (the environment's keys stay), written to xcx.ini.
static void reset_all(void) {
    int n = 0;
    while (cfg_meta_at(n)) n++;
    const char **keys = (const char **)malloc((size_t)(n + 1) * sizeof *keys);
    if (!keys) {
        rt_log("menu: out of memory, no setting was reset");
        return;
    }
    // The bindings stay, and with them the key layout their lines were written against.
    const bool keep_layout = input_bind_lines_change_keys();
    int m = 0;
    for (int i = 0; i < n; i++) {
        const char *key = cfg_meta_at(i)->key;
        if (!keep_layout || strcmp(key, "KEY_LAYOUT")) keys[m++] = key;
    }
    n = m;
    keys[n++] = "FPS60";   // alias (CFG_KEY): not in cfg_meta_at(), but still read while fps_unlock is unset
    int done = cfg_reset(keys, n);
    free(keys);
    opt_save_soon();
    rt_log("menu: reset %d settings to their defaults", done);
}

// A button's result shown in its value for a few seconds: 1 done (done_text), -1 failed.
struct ActionNote { uint64_t until; int result; };

static const char *action_value(const ActionNote &a, UiTextId done_text) {
    if (!a.result || plat_now_ns() > a.until) return "";
    return menu_text(a.result > 0 ? done_text : UI_MENU_ACTION_FAILED);
}

static void action_done(ActionNote &a, bool ok) { a = {plat_now_ns() + 3000000000ull, ok ? 1 : -1}; }

// "Make a bug report": bug_report_write on a thread of its own (a long log takes a while to pack), then the folder opens
// and the zip's path shows under the button until the game ends. The save goes in only when the opt-in row is on,
// which starts off in every run.
enum { REPORT_IDLE, REPORT_BUSY, REPORT_DONE, REPORT_FAILED };
static struct {
    std::atomic<int> state{REPORT_IDLE};
    bool with_save, open_folder;
    char *info;                       // sysinfo_text, made on the menu's thread
    char path[PLAT_PATH_MAX * 2];
} g_report;
static bool g_report_save;
static int g_report_focus;            // the test hook: the Advanced tab scrolls to the button, this many frames

static void report_thread(void *arg) {
    (void)arg;
    bool ok = !bug_report_write(g_report.with_save, g_report.info, g_report.path, sizeof g_report.path);
    free(g_report.info);
    g_report.info = nullptr;
    if (ok && g_report.open_folder) {
        char dir[sizeof g_report.path];
        snprintf(dir, sizeof dir, "%s", g_report.path);
        if (char *s = plat_last_sep(dir)) *s = 0;
        plat_open_folder(dir);
    }
    g_report.state.store(ok ? REPORT_DONE : REPORT_FAILED);
}

static void report_start(bool with_save, bool open_folder) {
    if (g_report.state.load() == REPORT_BUSY) return;
    g_report.with_save = with_save;
    g_report.open_folder = open_folder;
    g_report.info = (char *)malloc(16384);
    if (g_report.info && sysinfo_text(g_report.info, 16384) <= 0) g_report.info[0] = 0;
    g_report.state.store(REPORT_BUSY);
    if (!plat_thread_spawn(report_thread, nullptr, "bug_report", 0)) {
        free(g_report.info);
        g_report.info = nullptr;
        g_report.state.store(REPORT_FAILED);
    }
}

static void report_rows(void) {
    int st = g_report.state.load();
    if (g_report_focus) {   // a few frames: on the page's first frame ImGui does not know its height yet
        opt_focus_key("##reset");   // the page's last row: the button and the path above it show too
        g_report_focus--;
    }
    if (opt_button("##bug_report_save", UI_MENU_BUG_REPORT_SAVE, UI_MENU_BUG_REPORT_SAVE_DESC,
                   menu_text(g_report_save ? UI_MENU_ON : UI_MENU_OFF)))
        g_report_save = !g_report_save;
    const char *value = st == REPORT_BUSY ? menu_text(UI_MENU_BUG_REPORT_BUSY)
                      : st == REPORT_FAILED ? menu_text(UI_MENU_ACTION_FAILED) : "";
    if (opt_button("##bug_report", UI_MENU_BUG_REPORT, UI_MENU_BUG_REPORT_DESC, value)) report_start(g_report_save, true);
    if (st == REPORT_DONE) {
        char line[sizeof g_report.path + 64];
        snprintf(line, sizeof line, menu_text(UI_MENU_BUG_REPORT_DONE), g_report.path);
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("%s", line);
        ImGui::PopTextWrapPos();
    }
}

// The shader group's buttons (gfx_shader.c): "Prepare shaders now" shows the pass's progress, or for a few seconds what
// a press found; "Clear shader cache" asks first (shader_clear_confirm), and while its mark is set a press takes it back.
static int g_prep_note = -1;            // the last press's GFX_PREPARE_*; -1 none
static uint64_t g_prep_note_until;
static int g_clear_pending = -1;        // the clear mark (a file check once, then kept with the presses); -1 not read yet
static int g_clear_failed;              // the last press could not write or delete the mark
static uint64_t g_clear_failed_until;

static bool shader_buttons(void) {      // true: the clear button wants its confirmation
    char state[96] = "";
    int64_t done = 0, total = 0;
    if (gfx_shader_prepare_progress(&done, &total)) {
        int pct = total > 0 ? (int)(done * 100 / total) : 0;   // 100 only once the list is written (as the corner)
        snprintf(state, sizeof state, menu_text(UI_MENU_SHADER_PREPARE_STATE_RUNNING), pct > 99 ? 99 : pct);
    } else if (g_prep_note >= 0 && plat_now_ns() < g_prep_note_until) {
        if (g_prep_note == GFX_PREPARE_DONE) snprintf(state, sizeof state, "%s", menu_text(UI_MENU_SHADER_PREPARE_STATE_DONE));
        if (g_prep_note == GFX_PREPARE_NO_SEED)
            snprintf(state, sizeof state, "%s", menu_text(UI_MENU_SHADER_PREPARE_STATE_NO_SEED));
        if (g_prep_note == GFX_PREPARE_UNAVAILABLE)
            snprintf(state, sizeof state, "%s", menu_text(UI_MENU_SHADER_PREPARE_STATE_UNAVAILABLE));
    }
    if (opt_button("##shader_prepare_now", UI_MENU_SHADER_PREPARE_NOW, UI_MENU_SHADER_PREPARE_NOW_DESC, state)) {
        g_prep_note = gfx_shader_prepare_now();
        g_prep_note_until = plat_now_ns() + 4000000000ull;
        rt_log("menu: Prepare shaders now: %s", g_prep_note == GFX_PREPARE_STARTED ? "started"
                                                : g_prep_note == GFX_PREPARE_RUNNING ? "already running"
                                                : g_prep_note == GFX_PREPARE_DONE    ? "already prepared"
                                                : g_prep_note == GFX_PREPARE_NO_SEED ? "no shader list"
                                                                                     : "not available");
    }
    if (g_clear_pending < 0) g_clear_pending = gfx_shader_cache_clear_pending();
    if (opt_button("##shader_clear", UI_MENU_SHADER_CLEAR, UI_MENU_SHADER_CLEAR_DESC,
                   g_clear_failed && plat_now_ns() < g_clear_failed_until ? menu_text(UI_MENU_SHADER_CLEAR_FAILED)
                   : g_clear_pending                                     ? menu_text(UI_MENU_SHADER_CLEAR_PENDING)
                                                                         : "")) {
        if (!g_clear_pending) return true;
        int ok = gfx_shader_cache_clear_request(0);
        if (ok) g_clear_pending = 0;
        g_clear_failed = !ok, g_clear_failed_until = plat_now_ns() + 4000000000ull;
        rt_log("menu: Clear shader cache: %s", ok ? "taken back" : "the mark cannot be deleted");
    }
    return false;
}

// The clear button's confirmation, over the menu, like the reset's; Cancel has the cursor first.
static void shader_clear_confirm(bool ask) {
    if (ask) ImGui::OpenPopup("##shader_clear_confirm");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("##shader_clear_confirm", nullptr,
                                ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize))
        return;
    g_modal = true;
    ImGui::TextUnformatted(menu_text(UI_MENU_SHADER_CLEAR_CONFIRM));
    ImGui::Spacing();
    const char *yes = menu_text(UI_MENU_SHADER_CLEAR_YES), *no = menu_text(UI_MENU_RESET_NO);
    const ImGuiStyle &st = ImGui::GetStyle();
    float bw = fmaxf(ImGui::CalcTextSize(yes).x, ImGui::CalcTextSize(no).x) + st.FramePadding.x * 4;
    bool close = false;
    if (ImGui::Button(no, ImVec2(bw, 0))) close = true;
    if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (ImGui::Button(yes, ImVec2(bw, 0))) {
        int ok = gfx_shader_cache_clear_request(1);
        if (ok) g_clear_pending = 1;
        g_clear_failed = !ok, g_clear_failed_until = plat_now_ns() + 4000000000ull;
        rt_log("menu: Clear shader cache: %s", ok ? "marked for the next start" : "the mark cannot be written beside xcx.exe");
        close = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) close = true;
    if (close) {
        ImGui::CloseCurrentPopup();
        opt_focus_key("##shader_clear");
    }
    ImGui::EndPopup();
}

// A heading of the Credits tab: the game's list heading (Menu style Game), else the accent title over a separator.
static void credit_heading(const char *title, float scale, const ImVec4 &accent) {
    if (look::on()) {
        opt_group_raw(title);
        return;
    }
    ImGui::Dummy(ImVec2(0, 10 * scale));
    ImGui::TextColored(accent, "%s", title);
    ImGui::Separator();
}

// The Credits tab's mod authors: the mod library's (runtime/mod_library.c, modlib_authors), one line per author with
// their mods' names ("A, B and C"), regrouped only when the list changes; a line while it is read, or when it can't be.
// An empty library draws no group. The names of all lines share one buffer sized for every name the list can hold.
static void mod_authors(float scale, const ImVec4 &accent, const ImVec4 &dim) {
    static ModLibAuthors list;
    static uint64_t grouped = 0;
    static struct { const char *author; size_t at; } lines[MODLIB_AUTHORS];
    static char names[MODLIB_AUTHORS * (sizeof list.rows[0].name + 16)];
    static int nlines;
    modlib_authors(&list);
    if (grouped != list.generation) {
        grouped = list.generation;
        nlines = 0;
        size_t used = 0;
        for (int i = 0; i < list.count; i++) {
            const char *author = list.rows[i].author;
            int seen = 0;
            for (int k = 0; k < nlines && !seen; k++) seen = !strcmp(lines[k].author, author);
            if (seen) continue;
            int total = 0, done = 0;
            for (int k = i; k < list.count; k++) total += !strcmp(list.rows[k].author, author);
            lines[nlines].author = author;
            lines[nlines++].at = used;
            for (int k = i; k < list.count; k++) {
                if (strcmp(list.rows[k].author, author)) continue;
                const char *sep = !done ? "" : done == total - 1 ? menu_text(UI_CREDIT_AND) : menu_text(UI_CREDIT_SEP);
                used += (size_t)snprintf(names + used, sizeof names - used, "%s%s", sep, list.rows[k].name);
                done++;
            }
            used++;   // past the line's terminator
        }
    }
    if (list.state == 1 && !list.count) return;
    credit_heading(menu_text(UI_CREDITS_MOD_AUTHORS), scale, accent);
    if (!list.count) {
        ImGui::TextColored(dim, "%s", menu_text(list.state ? UI_CREDITS_MODS_UNREACHABLE : UI_MODS_LOADING));
        return;
    }
    ImGui::TextColored(dim, "%s", menu_text(UI_CREDITS_MODS_NOTE));
    for (int i = 0; i < nlines; i++) {
        ImGui::TextUnformatted(lines[i].author);
        ImGui::SameLine(0, 0);
        ImGui::TextColored(dim, "   %s", names + lines[i].at);
    }
}

// The Credits tab (credits.h, runtime/credits.inc): who builds XCX Recomp, the projects it builds on and the work that
// came in without a pull request (the cheat list's authors, UI_CHEATS_CREDITS, as the Cheats tab names them). Text only,
// one scrolling pane: up and down scroll it, and only at its ends go on to the tabs and the bottom buttons, as there are
// no rows to move between.
static void tab_credits(float scale, float bottom) {
    ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("##credits", ImVec2(avail.x, avail.y - bottom), ImGuiChildFlags_AlwaysUseWindowPadding);
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::IsWindowHovered()) {
        float step = ImGui::GetTextLineHeightWithSpacing() * 12 * ImGui::GetIO().DeltaTime;
        bool down = ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown) || ImGui::IsKeyDown(ImGuiKey_DownArrow);
        bool up = ImGui::IsKeyDown(ImGuiKey_GamepadDpadUp) || ImGui::IsKeyDown(ImGuiKey_UpArrow);
        // while the page can still scroll that way, the press is the page's, not a cursor move to Continue / the tabs
        if (down && ImGui::GetScrollY() < ImGui::GetScrollMaxY()) {
            ImGui::SetScrollY(ImGui::GetScrollY() + step);
            ImGui::NavMoveRequestCancel();
        } else if (up && ImGui::GetScrollY() > 0) {
            ImGui::SetScrollY(ImGui::GetScrollY() - step);
            ImGui::NavMoveRequestCancel();
        }
    }
    const ImVec4 accent = ImVec4(90 / 255.f, 220 / 255.f, 245 / 255.f, 1), dim = ImVec4(0.55f, 0.62f, 0.67f, 1);
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted(menu_text(UI_CREDITS_INTRO));
    struct { UiTextId title; int (*at)(int, const char **, const char **); } groups[] = {
        {UI_CREDITS_COLLABORATORS, credit_collaborator}, {UI_CREDITS_CONTRIBUTORS, credit_contributor},
        {UI_CREDITS_MOD_AUTHORS, nullptr}, {UI_CREDITS_BUILT_ON, credit_project}};
    for (auto &g : groups) {
        if (!g.at) {   // the mod library's authors, drawn with their own heading (none for an empty library)
            mod_authors(scale, accent, dim);
            continue;
        }
        credit_heading(menu_text(g.title), scale, accent);
        const char *a, *b;
        for (int i = 0; g.at(i, &a, &b); i++) {
            ImGui::TextUnformatted(a);
            ImGui::SameLine(0, 0);
            ImGui::TextColored(dim, "   %s", b);
        }
    }
    credit_heading(menu_text(UI_CREDITS_THANKS), scale, accent);
    ImGui::TextUnformatted(menu_text(UI_CHEATS_CREDITS));
    ImGui::PopTextWrapPos();
    ImGui::EndChild();
}

static void tab_advanced(float scale) {
    static ActionNote copy_note, log_note;
    opt_begin("##advanced", scale);
    opt_text(UI_MENU_ADV_WARNING, true);

    opt_group(UI_MENU_GROUP_SCHED);
    static const UiTextId preempt[] = {UI_MENU_PREEMPT_OFF, UI_MENU_PREEMPT_ON, UI_MENU_PREEMPT_INHERIT};   // 0|1|2
    opt_choice("XCX_ASYNC_PREEMPT", UI_MENU_ASYNC_PREEMPT, preempt, 3, UI_MENU_ASYNC_PREEMPT_DESC);
    if (!strcmp(cfg_value("XCX_ASYNC_PREEMPT"), "1")) {
        opt_indent_next();
        opt_slider("XCX_AP_FIRST_US", UI_MENU_AP_FIRST, 10, 1000, UI_MENU_AP_FIRST_DESC, 10, "%.0f");
    }
    opt_toggle("XCX_REPLAY_ASYNC", UI_MENU_REPLAY_ASYNC, UI_MENU_REPLAY_ASYNC_DESC);
    if (cfg_bool("XCX_REPLAY_ASYNC")) {   // a sub-row: the snapshot exists only with the replay on its own thread
        opt_indent_next();
        // It copies mirrored pools (vk_memory.c mirror_mode). Whether pools are mirrored is this start's answer, as GPU
        // memory mode applies after a restart too.
        if (!vk_mirror_on) opt_disable_next(UI_MENU_MIRROR_COW_NO_MIRROR);
        opt_toggle("XCX_MIRROR_COW", UI_MENU_MIRROR_COW, UI_MENU_MIRROR_COW_DESC);
    }
    static const UiTextId rec[] = {UI_MENU_AUTO, UI_MENU_OFF, UI_MENU_ON};   // unset (on except AMD GPUs), 0, 1
    opt_choice("XCX_VK_RECORDER", UI_MENU_VK_RECORDER, rec, 3, UI_MENU_VK_RECORDER_DESC);
    opt_toggle("XCX_FREE_CORES", UI_MENU_FREE_CORES, UI_MENU_FREE_CORES_DESC);
    opt_toggle("XCX_TIMER_1MS", UI_MENU_TIMER_1MS, UI_MENU_TIMER_1MS_DESC);
    opt_toggle("XCX_FAST_CORES", UI_MENU_FAST_CORES, UI_MENU_FAST_CORES_DESC);

    opt_group(UI_MENU_GROUP_SHADERS);
    static const UiTextId wait[] = {UI_MENU_PIPE_WAIT_DEFAULT, UI_MENU_PIPE_WAIT_DRAW};
    opt_choice("XCX_PIPE_WAIT", UI_MENU_PIPE_WAIT, wait, 2, UI_MENU_PIPE_WAIT_DESC);
    static const UiTextId skip[] = {UI_MENU_PIPE_SKIP_STRICT, UI_MENU_PIPE_SKIP_ANY, UI_MENU_PIPE_SKIP_FULLSCREEN};
    opt_choice("XCX_PIPE_SKIP", UI_MENU_PIPE_SKIP, skip, 3, UI_MENU_PIPE_SKIP_DESC);
    opt_toggle("XCX_LIB_PREBUILD", UI_MENU_LIB_PREBUILD, UI_MENU_LIB_PREBUILD_DESC);
    row_threads("XCX_LIB_PREBUILD_THREADS", UI_MENU_LIB_PREBUILD_THREADS, UI_MENU_LIB_PREBUILD_THREADS_DESC, 16);
    opt_toggle("XCX_PIPE_PREBUILD", UI_MENU_PIPE_PREBUILD, UI_MENU_PIPE_PREBUILD_DESC);
    row_threads("XCX_PREWARM_XLATE", UI_MENU_PREWARM_XLATE, UI_MENU_PREWARM_XLATE_DESC, 32);
    static const UiTextId dyn[] = {UI_MENU_AUTO, UI_MENU_OFF, UI_MENU_ON};   // unset (the driver decides), 0, 1
    opt_choice("XCX_GPL", UI_MENU_GPL, dyn, 3, UI_MENU_GPL_DESC);
    opt_toggle("XCX_SHADER_PREPARE", UI_MENU_SHADER_PREPARE, UI_MENU_SHADER_PREPARE_DESC);
    {
        static const char *const vals[] = {"", "1", "2", "4", "8", "16"};   // cfg.c: 1..16
        enum { N = sizeof vals / sizeof *vals };
        const char *names[N] = {menu_text(UI_MENU_AUTO)};
        for (int i = 1; i < N; i++) names[i] = vals[i];
        opt_choice_list("XCX_SHADER_PREPARE_THREADS", UI_MENU_SHADER_PREPARE_THREADS, vals, names, N,
                        UI_MENU_SHADER_PREPARE_THREADS_DESC);
    }
    bool ask_clear = shader_buttons();

    opt_group(UI_MENU_GROUP_TEXMEM);
    opt_toggle("XCX_LOW_MEMORY", UI_MENU_LOW_MEMORY, UI_MENU_LOW_MEMORY_DESC);
    static const UiTextId mem[] = {UI_MENU_MEMORY_AUTO, UI_MENU_MEMORY_IMPORT, UI_MENU_MEMORY_MIRROR,
                                   UI_MENU_MEMORY_VERIFY};
    opt_choice("XCX_MEMORY", UI_MENU_MEMORY, mem, 4, UI_MENU_MEMORY_DESC);
    opt_slider("XCX_TEX_VRAM_PRESSURE", UI_MENU_TEX_VRAM_PRESSURE, 0, 100, UI_MENU_TEX_VRAM_PRESSURE_DESC, 1, "%.0f %%");
    opt_toggle("XCX_TEX_ALIAS", UI_MENU_TEX_ALIAS, UI_MENU_TEX_ALIAS_DESC);

    opt_group(UI_MENU_GROUP_FIXES);
    opt_toggle("XCX_FIX_C0", UI_MENU_FIX_C0, UI_MENU_FIX_C0_DESC);
    opt_toggle("XCX_FIX_ZERO", UI_MENU_FIX_ZERO, UI_MENU_FIX_ZERO_DESC);
    opt_toggle("XCX_BIND_SKIP", UI_MENU_BIND_SKIP, UI_MENU_BIND_SKIP_DESC);
    opt_toggle("XCX_SHADER_MEMO", UI_MENU_SHADER_MEMO, UI_MENU_SHADER_MEMO_DESC);
    opt_toggle("XCX_PIPE_MEMO", UI_MENU_PIPE_MEMO, UI_MENU_PIPE_MEMO_DESC);
    opt_toggle("XCX_DYN_DELTA", UI_MENU_DYN_DELTA, UI_MENU_DYN_DELTA_DESC);
    opt_toggle("XCX_TEX_MEMO", UI_MENU_TEX_MEMO, UI_MENU_TEX_MEMO_DESC);
    opt_toggle("XCX_DESC_TEMPLATE", UI_MENU_DESC_TEMPLATE, UI_MENU_DESC_TEMPLATE_DESC);
    opt_toggle("XCX_PUSH_SKIP", UI_MENU_PUSH_SKIP, UI_MENU_PUSH_SKIP_DESC);
    opt_slider("XCX_SPLIT_DRAWS", UI_MENU_SPLIT_DRAWS, 0, 1000, UI_MENU_SPLIT_DRAWS_DESC, 8, "%.0f");

    opt_group(UI_MENU_GROUP_VULKAN);
    if (!validation_layer_present() && !cfg_bool("XCX_VK_VALIDATION")) opt_disable_next(UI_MENU_VK_VALIDATION_MISSING);
    opt_toggle("XCX_VK_VALIDATION", UI_MENU_VK_VALIDATION, UI_MENU_VK_VALIDATION_DESC);
    opt_choice("XCX_VK_DYN_VERTEX", UI_MENU_VK_DYN_VERTEX, dyn, 3, UI_MENU_VK_DYN_VERTEX_DESC);
    opt_choice("XCX_VK_DYN_A2C", UI_MENU_VK_DYN_A2C, dyn, 3, UI_MENU_VK_DYN_A2C_DESC);
    opt_choice("XCX_VK_DRAW_BARRIER", UI_MENU_VK_DRAW_BARRIER, dyn, 3, UI_MENU_VK_DRAW_BARRIER_DESC);
    opt_toggle("XCX_VK_SUBGROUP_PIN", UI_MENU_VK_SUBGROUP_PIN, UI_MENU_VK_SUBGROUP_PIN_DESC);

    opt_group(UI_MENU_GROUP_DIAG);
    row_set_or_not("XCX_TRACE", UI_MENU_TRACE, UI_MENU_TRACE_DESC, "perf");
    opt_toggle("XCX_FLIGHT", UI_MENU_FLIGHT, UI_MENU_FLIGHT_DESC);
    opt_slider("XCX_FLIGHT_SPIKE_MS", UI_MENU_FLIGHT_SPIKE_MS, 0, 1000, UI_MENU_FLIGHT_SPIKE_MS_DESC, 10, "%.0f");
    opt_slider("XCX_FREEZE_REPORT", UI_MENU_FREEZE_REPORT, 0, 120, UI_MENU_FREEZE_REPORT_DESC, 5, "%.0f");
    opt_toggle("XCX_MOD_AUTHOR_MODE", UI_MENU_MOD_AUTHOR, UI_MENU_MOD_AUTHOR_DESC);   // docs/lua-mods.md, "Author mode"
    static char rec_path[600];   // the recording goes beside the log
    if (!rec_path[0]) {
        char dir[512];
        snprintf(rec_path, sizeof rec_path, "%s/input-record.txt", sysinfo_log_folder(dir, sizeof dir) ? dir : ".");
    }
    row_set_or_not("XCX_INPUT_RECORD", UI_MENU_INPUT_RECORD, UI_MENU_INPUT_RECORD_DESC, rec_path);
    if (opt_button("##open_log", UI_MENU_OPEN_LOG, UI_MENU_OPEN_LOG_DESC, action_value(log_note, UI_MENU_OPEN_LOG))) {
        char dir[512];
        bool ok = sysinfo_log_folder(dir, sizeof dir) && plat_open_folder(dir);
        if (!ok) action_done(log_note, false);   // success shows as the opened folder
    }
    if (opt_button("##copy_info", UI_MENU_COPY_INFO, UI_MENU_COPY_INFO_DESC,
                   action_value(copy_note, UI_MENU_COPY_INFO_DONE))) {
        static char text[16384];
        action_done(copy_note, sysinfo_text(text, sizeof text) > 0 && plat_clipboard_set(text));
    }
    report_rows();
    bool ask = opt_button("##reset", UI_MENU_RESET, UI_MENU_RESET_DESC);
    opt_end();
    if (ask) ImGui::OpenPopup("##reset_confirm");   // at the level BeginPopupModal looks it up

    // the confirmation, over the menu; Cancel has the cursor first
    g_modal = false;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("##reset_confirm", nullptr,
                               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize)) {
        g_modal = true;
        ImGui::TextUnformatted(menu_text(UI_MENU_RESET_CONFIRM));
        ImGui::Spacing();
        const char *yes = menu_text(UI_MENU_RESET_YES), *no = menu_text(UI_MENU_RESET_NO);
        const ImGuiStyle &st = ImGui::GetStyle();
        float bw = fmaxf(ImGui::CalcTextSize(yes).x, ImGui::CalcTextSize(no).x) + st.FramePadding.x * 4;
        bool close = false;
        if (ImGui::Button(no, ImVec2(bw, 0))) close = true;
        if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
        ImGui::SameLine();
        if (ImGui::Button(yes, ImVec2(bw, 0))) {
            reset_all();
            close = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
            close = true;
        if (close) {
            ImGui::CloseCurrentPopup();
            opt_focus_key("##reset");   // back on the row it came from
        }
        ImGui::EndPopup();
    }
    shader_clear_confirm(ask_clear);
}

static const UiTextId kTabNames[TAB_COUNT] = {UI_MENU_TAB_DISPLAY, UI_MENU_TAB_GRAPHICS, UI_MENU_TAB_GAME,
                                              UI_MENU_TAB_SOUND, UI_MENU_TAB_CONTROLS, UI_MENU_TAB_ADVANCED,
                                              UI_MENU_TAB_MODS, UI_MENU_TAB_CREDITS, UI_MENU_TAB_CHEATS};

// The tabs in the order the bar shows them: the enum's order, except that Credits is always last, after the Cheats tab,
// which shows only while cheats are on. Fills order and returns how many tabs show.
static int tab_order(int order[TAB_COUNT]) {
    int n = 0;
    for (int k = 0; k < TAB_COUNT; k++)
        if (k != TAB_CREDITS && k != TAB_CHEATS) order[n++] = k;
    if (cfg_bool("XCX_CHEATS")) order[n++] = TAB_CHEATS;
    order[n++] = TAB_CREDITS;
    return n;
}

// The position of tab in the list tab_order filled; -1 when that tab doesn't show.
static int tab_position(const int *order, int tabs, int tab) {
    for (int i = 0; i < tabs; i++)
        if (order[i] == tab) return i;
    return -1;
}

static int g_tab;               // the tab shown
static uint64_t g_registered_epoch;
static char g_registered_owner[65];
static int g_focus_page = -1;   // this tab's first row takes the cursor once it is shown; -1 none

// One step of looking for a setting's or button's row on every tab, the open one first (the plan's focus step, What's new's Try it).
// *tries 0 starts a search (and remembers the tab in *start); call again once the tab it asked for has drawn. Returns 1
// when the row was drawn (it has the cursor), -1 when no tab has it (back on the tab it started on), 0 while looking.
static int focus_row_step(const char *key, int *tries, int *start) {
    int order[TAB_COUNT];
    int tabs = tab_order(order);
    if (!*tries) {
        *tries = 1;
        *start = g_tab_request >= 0 ? g_tab_request : g_tab;   // a tab asked for but not drawn yet counts as the open one
    } else if (!opt_focus_pending()) {
        *tries = 0;
        return 1;
    } else if (*tries < tabs) {
        g_tab_request = order[(tab_position(order, tabs, g_tab) + 1) % tabs];
        (*tries)++;
    } else {
        opt_focus_key("");
        *tries = 0;
        g_tab_request = *start;
        return -1;
    }
    opt_focus_key(key);
    return 0;
}

// ---- the text entry (swkbd_sdl.c): a field and controller keyboard over the last game image. A activates a grid key;
// Plus or the OK cell and Enter confirm, B or the Cancel cell and Esc cancel; the gamepad's buttons count once seen released, so the press that
// opened the entry does not answer it. The fields below belong to the present path while g_text is set; text_lock
// orders menu_text_poll's read of the answer after the frame that wrote it.
static PlatMutex text_lock = PLAT_MUTEX_INIT;
static char g_text_buf[(KB_LIMIT + 1) * 3], g_text_prompt[0x101 * 3];
static int g_text_max, g_text_min, g_text_digits, g_text_focus, g_text_answer, g_text_frames;
static uint64_t g_text_test_at;   // XCX_SWKBD_TEST_WAIT: text_test answers no sooner than this plat_now_ms
static uint32_t g_text_disabled;
static int g_text_row, g_text_col, g_text_upper, g_text_shift, g_text_once, g_text_edit, g_text_select_initial;
static int g_text_pad_ready, g_text_repeat_dir = -1;
static uint64_t g_text_repeat_at;
static const int text_columns[] = {11, 10, 10, 9, 1, 2};
static const char *const text_letters[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm-"};
static const char address_letters[] = "zxcvb.:,";   // the bottom row of an address entry: its punctuation
enum { TEXT_CASE = -1, TEXT_BACKSPACE = -2, TEXT_OK = -3, TEXT_CANCEL = -4, TEXT_DELETE = -5, TEXT_LEFT = -6, TEXT_RIGHT = -7, TEXT_SHIFT = -8 };

static void registered_route(bool &open,bool text){
    if(g_registered_epoch){ModMenuEntry current;if(!open){g_registered_epoch=0;}else if(text||g_failed_flag()||mod_menu_epoch()!=g_registered_epoch||!mod_menu_snapshot(&current)||strcmp(current.owner,g_registered_owner)){set_open(0);open=false;g_registered_epoch=0;}}
    ModMenuEntry requested;if(mod_menu_take(&requested)&&!open&&!text&&!g_failed_flag()){
        mods_page_select(requested.owner,requested.page);g_tab_request=TAB_MODS;g_registered_epoch=requested.epoch;snprintf(g_registered_owner,sizeof g_registered_owner,"%s",requested.owner);set_open(1);open=true;
    }

}

extern "C" void menu_text_begin(const char *prompt, const char *initial, int max_len, int min_len, uint32_t disabled,
                                int digits_only) {
    mod_ui_interaction(0);
    plat_mutex_lock(&text_lock);
    snprintf(g_text_prompt, sizeof g_text_prompt, "%s", prompt);
    snprintf(g_text_buf, sizeof g_text_buf, "%s", initial);
    g_text_max = max_len, g_text_min = min_len, g_text_disabled = disabled, g_text_digits = digits_only;
    g_text_focus = 1, g_text_answer = g_text_frames = 0;
    const char *wait = cfg_get("XCX_SWKBD_TEST_WAIT");
    long wait_s = wait ? strtol(wait, NULL, 10) : 0;   // 0 to 600, as swkbd_win.c reads it
    g_text_test_at = plat_now_ms() + (uint64_t)(wait_s > 0 ? (wait_s < 600 ? wait_s : 600) : 0) * 1000;
    g_text_row = 1, g_text_col = g_text_upper = g_text_shift = g_text_once = g_text_edit = 0;
    g_text_pad_ready = 0;
    g_text_select_initial = 1;
    g_text_repeat_dir = -1;
    g_reset.store(1);
    g_text.store(1);
    plat_mutex_unlock(&text_lock);
}

extern "C" int menu_text_poll(char *out, size_t cap) {
    plat_mutex_lock(&text_lock);
    int a = g_text_answer;
    if (a) {
        snprintf(out, cap, "%s", g_text_buf);
        g_text.store(0);
        g_reset.store(1);
    }
    plat_mutex_unlock(&text_lock);
    return a;
}

// UTF-16 units of UTF-8 text, as the applet counts the length. With cut: *cut is the byte offset of the character that
// takes the count past max, -1 when none does.
static int text_units(const char *s, int max, int *cut) {
    int units = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p;) {
        int len = *p < 0x80 ? 1 : *p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4;
        units += len == 4 ? 2 : 1;
        if (cut && units > max) {
            *cut = (int)((const char *)p - s);
            return units;
        }
        while (len-- && *p) p++;
    }
    if (cut) *cut = -1;
    return units;
}

static int text_callback(ImGuiInputTextCallbackData *d) {
    if (d->EventFlag == ImGuiInputTextFlags_CallbackCharFilter)
        return d->EventChar > 0xffff || !swkbd_allowed((uint16_t)d->EventChar, g_text_disabled, g_text_digits);
    g_text_select_initial = 0;
    if (int edit = g_text_edit) {
        g_text_edit = 0;
        bool movement = edit == TEXT_LEFT || edit == TEXT_RIGHT;
        bool deletion = edit == TEXT_BACKSPACE || edit == TEXT_DELETE;
        bool allowed = movement || deletion || swkbd_allowed((uint16_t)edit, g_text_disabled, g_text_digits);
        if (allowed) {
            int start = ImMin(d->SelectionStart, d->SelectionEnd);
            int end = ImMax(d->SelectionStart, d->SelectionEnd);
            if (movement) {
                int pos = start != end ? (edit == TEXT_LEFT ? start : end) : d->CursorPos;
                if (start == end && edit == TEXT_LEFT && pos) {
                    --pos;
                    while (pos && ((unsigned char)d->Buf[pos] & 0xc0) == 0x80) --pos;
                } else if (start == end && edit == TEXT_RIGHT && pos < d->BufTextLen) {
                    ++pos;
                    while (pos < d->BufTextLen && ((unsigned char)d->Buf[pos] & 0xc0) == 0x80) ++pos;
                }
                d->CursorPos = d->SelectionStart = d->SelectionEnd = pos;
            } else {
                if (edit == TEXT_BACKSPACE && start == end) {
                    end = d->CursorPos;
                    start = end;
                    if (start) {
                        --start;
                        while (start && ((unsigned char)d->Buf[start] & 0xc0) == 0x80) --start;
                    }
                }
                if (edit == TEXT_DELETE && start == end) {
                    start = end = d->CursorPos;
                    if (end < d->BufTextLen) {
                        ++end;
                        while (end < d->BufTextLen && ((unsigned char)d->Buf[end] & 0xc0) == 0x80) ++end;
                    }
                }
                if (end > start) d->DeleteChars(start, end - start);
                if (!deletion) {
                    char c = (char)edit;
                    d->InsertChars(d->CursorPos, &c, &c + 1);
                    g_text_once = 0;
                }
            }
        }
    }
    int cut;
    if (g_text_max > 0) {
        text_units(d->Buf, g_text_max, &cut);
        if (cut >= 0) d->DeleteChars(cut, d->BufTextLen - cut);
    }
    return 0;
}

static float text_key_units(int row, int col) {
    if (row == 0 && col == 10) return 2;
    if (row == 2 && col == 0) return 1.5f;
    if (row == 3 && col == 0) return 2;
    if (row == 4) return 6;
    if (row == 5) return 2;
    return 1;
}

static const float text_indent[] = {0, 0.5f, 0, 0, 3, 8};
static float text_key_center(int row, int col) {
    float x = text_indent[row];
    for (int i = 0; i < col; i++) x += text_key_units(row, i);
    return x + text_key_units(row, col) * 0.5f;
}

static int text_key(int row, int col) {
    if (row == 0 && col == 10) return TEXT_BACKSPACE;
    if (row == 2 && col == 0) return TEXT_CASE;
    if (row == 3 && col == 0) return TEXT_SHIFT;
    if (row == 4) return ' ';
    if (row == 5) return col == 0 ? TEXT_OK : TEXT_CANCEL;
    const char *letters = row == 3 && g_text_digits == SWKBD_ADDRESS ? address_letters : text_letters[row];
    int c = letters[col - (row == 2 || row == 3)];
    return (g_text_upper != (g_text_shift || g_text_once)) && c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int text_activate(int key) {
    if (key == TEXT_OK) return 1;
    if (key == TEXT_CANCEL) return -1;
    if (key == TEXT_CASE) g_text_upper = !g_text_upper;
    else if (key == TEXT_SHIFT) g_text_once = !g_text_once;
    else g_text_edit = key;
    g_text_focus = 2;   // return from a mouse-operated grid cell without selecting the whole name again
    return 0;
}

// Grid navigation is separate from the field's cursor. Only directions repeat; an activation needs a new press.
static int text_pad(int reset) {
    uint64_t b;
    int32_t lx, ly;
    int have = input_pad_read(&b, &lx, &ly, nullptr);
    if (reset || !have || !ikb_foreground()) {
        g_text_pad_ready = g_text_shift = 0;
        g_text_repeat_dir = stick_dir = -1;
        pad_prev = b;
        return 0;
    }
    int dir = stick_to_dpad(lx, ly);
    if (dir >= 0) b |= 1ull << dir;
    if (!g_text_pad_ready) {
        pad_prev = b;
        if (!b) g_text_pad_ready = 1;
        return 0;
    }
    g_text_shift = !!(b & 1ull << B_ZR);
    uint64_t down = b & ~pad_prev;
    pad_prev = b;
    if (down & 1ull << B_B) return -1;
    if (down & 1ull << B_PLUS) return 1;
    if (down & 1ull << B_X) return text_activate(TEXT_BACKSPACE);
    if (down & 1ull << B_Y) return text_activate(TEXT_DELETE);
    if (down & 1ull << B_ZL) return text_activate(TEXT_CASE);
    if (down & 1ull << B_L) return text_activate(TEXT_LEFT);
    if (down & 1ull << B_R) return text_activate(TEXT_RIGHT);
    int held = b & 1ull << B_LEFT ? B_LEFT : b & 1ull << B_RIGHT ? B_RIGHT
             : b & 1ull << B_UP ? B_UP : b & 1ull << B_DOWN ? B_DOWN : -1;
    uint64_t now = plat_now_ns();
    bool step = held >= 0 && (held != g_text_repeat_dir || now >= g_text_repeat_at);
    if (step) {
        g_text_repeat_at = now + (held != g_text_repeat_dir ? 350000000ull : 90000000ull);
        if (held == B_LEFT) g_text_col = (g_text_col + text_columns[g_text_row] - 1) % text_columns[g_text_row];
        if (held == B_RIGHT) g_text_col = (g_text_col + 1) % text_columns[g_text_row];
        if (held == B_UP || held == B_DOWN) {
            float x = text_key_center(g_text_row, g_text_col);
            g_text_row = (g_text_row + (held == B_UP ? 5 : 1)) % 6;
            g_text_col = 0;
            for (int col = 1; col < text_columns[g_text_row]; col++)
                if (fabsf(text_key_center(g_text_row, col) - x) < fabsf(text_key_center(g_text_row, g_text_col) - x))
                    g_text_col = col;
        }
    }
    g_text_repeat_dir = held;
    return down & 1ull << B_A ? text_activate(text_key(g_text_row, g_text_col)) : 0;
}

static int text_grid(float scale, bool short_text) {
    ImGui::Spacing();
    float width = ImGui::GetContentRegionAvail().x;
    const float gap = ImGui::GetStyle().ItemSpacing.x * 0.4f;
    int answer = 0;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2 * scale, 8 * scale));
    for (int row = 0; row < 6; row++) {
        float cell = (width - gap * 11) / 12;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + text_indent[row] * (cell + gap));
        for (int col = 0; col < text_columns[row]; col++) {
            if (col) ImGui::SameLine();
            int key = text_key(row, col);
            char letter[] = {(char)key, 0};
            const char *label = key == TEXT_CASE ? "##caps"
                              : key == TEXT_SHIFT ? "##shift"
                              : key == ' ' ? ui_text(UI_SWKBD_SPACE)
                              : key == TEXT_BACKSPACE ? ui_text(UI_SWKBD_BACKSPACE)
                              : key == TEXT_OK ? ui_text(UI_SWKBD_OK)
                              : key == TEXT_CANCEL ? ui_text(UI_SWKBD_CANCEL) : letter;
            bool selected = row == g_text_row && col == g_text_col;
            bool disabled = key == TEXT_OK ? short_text : key > 0 && !swkbd_allowed((uint16_t)key, g_text_disabled, g_text_digits);
            float units = text_key_units(row, col);
            float key_width = units * cell + (units - 1) * gap;
            bool lit = key == TEXT_CASE ? g_text_upper : key == TEXT_SHIFT && (g_text_shift || g_text_once);
            ImGui::PushID(row * 16 + col);
            if (selected || lit) ImGui::PushStyleColor(ImGuiCol_Button, lit ? ImVec4(0.08f, 0.58f, 0.42f, 1) : ImVec4(0.08f, 0.48f, 0.59f, 1));
            ImGui::BeginDisabled(disabled);
            if (ImGui::ButtonEx(label, ImVec2(key_width, 46 * scale), ImGuiButtonFlags_NoNavFocus)) {
                g_text_row = row; g_text_col = col;
                answer = text_activate(key);
            }
            ImGui::EndDisabled();
            if (key == TEXT_CASE || key == TEXT_SHIFT) {
                ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
                float x = (min.x + max.x) * 0.5f, y = (min.y + max.y) * 0.5f - 2 * scale;
                float u = 9 * scale;
                ImVec2 arrow[] = {{x, y-u}, {x+u, y}, {x+u*0.4f, y}, {x+u*0.4f, y+u*0.7f},
                                  {x-u*0.4f, y+u*0.7f}, {x-u*0.4f, y}, {x-u, y}};
                ImDrawList *draw = ImGui::GetWindowDrawList();
                ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
                draw->AddPolyline(arrow, IM_ARRAYSIZE(arrow), color, ImDrawFlags_Closed, 2 * scale);
                if (key == TEXT_CASE) draw->AddLine(ImVec2(x-u*0.4f, y+u), ImVec2(x+u*0.4f, y+u), color, 2 * scale);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ui_text(key == TEXT_CASE ? UI_SWKBD_SHIFT : UI_SWKBD_MOMENTARY_SHIFT));
            }
            if (selected) ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                IM_COL32(97, 222, 245, 255), ImGui::GetStyle().FrameRounding, 0, 2 * scale);
            if (selected || lit) ImGui::PopStyleColor();
            ImGui::PopID();
        }
    }
    ImGui::PopStyleVar(2);
    return answer;
}

// Test hook XCX_SWKBD_TEST=ok|cancel|type:<text>: OK or Cancel 30 frames into the entry; type: types <text> at frame
// 20 (over the selected starting text) and presses OK at frame 40. With XCX_SWKBD_TEST_WAIT=<seconds> the answer also
// waits until that long after the entry opened. The frame that answers goes to XCX_MENU_TEST_DIR as
// swkbd-test-<frame>.png. Returns the answer as text_pad does.
static int text_test(ImGuiIO &io) {
    const char *t = cfg_get("XCX_SWKBD_TEST");
    if (!t) return 0;
    int f = ++g_text_frames;
    int due = plat_now_ms() >= g_text_test_at;
    if (!strncmp(t, "type:", 5)) {
        if (f == 20) io.AddInputCharactersUTF8(t + 5);
        return f >= 40 && due;
    }
    return f < 30 || !due ? 0 : !strcmp(t, "cancel") ? -1 : 1;
}

// The text entry's window; returns this frame's answer (1 OK, -1 Cancel, 0 none). pad: text_pad's answer.
static int layout_text(uint32_t w, uint32_t h, float scale, int pad) {
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 120));
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(fminf(w * 0.9f, 1040 * scale), 0), ImGuiCond_Always);
    ImGui::Begin("##text", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", ui_text(UI_SWKBD_TITLE));
    ImGui::Spacing();
    ImGui::TextWrapped("%s", g_text_prompt[0] ? g_text_prompt : ui_text(UI_SWKBD_PROMPT));
    int answer = ImGui::IsKeyPressed(ImGuiKey_Escape, false) ? -1 : pad;
    ImGui::SetNextItemWidth(-FLT_MIN);
    // the field keeps the keyboard: at the start, its text selected so typing replaces it, and after a click beside it
    if (g_text_focus == 1) {
        // The widget id is reused across requests; never apply the previous request's deactivated buffer.
        GImGui->InputTextDeactivatedState.ID = 0;
        if (ImGuiInputTextState *state = ImGui::GetInputTextState(ImGui::GetID("##text_field")))
            state->ReloadUserBufAndSelectAll();
    }
    bool select_initial = g_text_select_initial != 0;
    if (g_text_focus == 1 || (ImGui::GetActiveID() != ImGui::GetID("##text_field") &&
                           (g_text_focus || (!ImGui::GetActiveID() && !ImGui::IsMouseDown(0)))))
        ImGui::SetKeyboardFocusHere();
    g_text_focus = 0;
    if (ImGui::InputText("##text_field", g_text_buf, sizeof g_text_buf,
                         ImGuiInputTextFlags_EnterReturnsTrue | (select_initial ? ImGuiInputTextFlags_AutoSelectAll : 0) |
                             ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_CallbackEdit | ImGuiInputTextFlags_CallbackAlways,
                         text_callback) && !answer)
        answer = 1;
    int short_text = text_units(g_text_buf, 0, nullptr) < g_text_min;
    if (int a = text_grid(scale, short_text)) answer = a;
    ImGui::End();
    return answer == 1 && short_text ? 0 : answer;
}

// One tab's page, under the tab bar or band.
static void draw_page(int k, float scale, float bottom, bool focus_page) {
    static int last = -1;   // kept while the menu is closed, so it opens again on the page it was closed on
    const bool entered = last != k;
    last = k;
    switch (k) {
    case TAB_DISPLAY: tab_display(scale); break;
    case TAB_GRAPHICS: tab_graphics(scale); break;
    case TAB_GAME: tab_game(scale); break;
    case TAB_SOUND: tab_sound(scale); break;
    case TAB_CONTROLS: tab_controls(scale, entered); break;
    case TAB_ADVANCED: tab_advanced(scale); break;
    case TAB_MODS: mods_page(scale,bottom,focus_page); break;
    case TAB_CREDITS: tab_credits(scale, bottom); break;
    case TAB_CHEATS: tab_cheats(scale); break;
    }
}

// ---- the window: title, tabs (L / R or Q / E switch), the page, and the bottom row with "Continue" and "Quit game".
// B on the gamepad and Esc close it.
// Both Menu styles (layout_menu_classic, layout_menu) share the pieces below.

// The dimmed game, and the window's size and place: centred, 88 % x 86 % of the screen, at most 1400 x 820 at 1080 lines.
static void menu_window_place(uint32_t w, uint32_t h, float scale) {
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 120));
    float ww = fminf(w * 0.88f, 1400 * scale), wh = fminf(h * 0.86f, 820 * scale);
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww, wh), ImGuiCond_Always);
    opt_scale(scale);
}

// The port version and the game update for the title line: what a bug report needs first.
static void menu_version(char *out, size_t n) {
    const char *game = *rt_game_name ? rt_game_name : "unknown";
    snprintf(out, n, menu_text(UI_MENU_VERSION), rt_port_version, game);
}

// The tabs shown, in tab_order's order (Credits last, after the Cheats tab while cheats are on), and L / R (Q / E on
// the keyboard, not while a text field has it) stepping through them; cheats turned off on their own tab go back to the switch. Nothing steps while a
// prompt or popup has the input. Fills order, sets g_tab_request and the page that takes the cursor; returns how many
// tabs show.
static int menu_tabs(bool popup_was_open, int order[TAB_COUNT]) {
    const bool typing = ImGui::GetIO().WantTextInput;   // Q and E are letters then
    int step = g_modal || binds_modal() || popup_was_open || upd_ui_window_up()                              ? 0
             : ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || (!typing && ImGui::IsKeyPressed(ImGuiKey_E, false)) ? 1
             : ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || (!typing && ImGui::IsKeyPressed(ImGuiKey_Q, false)) ? -1
                                                                                                         : 0;
    int tabs = tab_order(order);
    int pos = tab_position(order, tabs, g_tab);
    if (pos < 0) g_tab_request = TAB_GAME;   // the open tab went away (cheats turned off on their own tab): back to the switch
    else if (step) g_tab_request = order[(pos + step + tabs) % tabs];
    if (g_tab_request >= 0) g_focus_page = g_tab_request;   // the new page's first row takes the cursor
    return tabs;
}

// Continue and Quit game: as wide as the wider of the two.
static float menu_button_width(void) {
    const ImGuiStyle &st = ImGui::GetStyle();
    return fmaxf(ImGui::CalcTextSize(menu_text(UI_MENU_CONTINUE)).x, ImGui::CalcTextSize(menu_text(UI_MENU_QUIT)).x) +
           st.FramePadding.x * 4;
}

// The save status under the page, while a save has failed: stays until one succeeds; the settings hold for the session.
static bool menu_save_failed(float y) {
    if (cfg_last_save_ok()) return false;
    ImGui::SetCursorPosY(y + ImGui::GetStyle().FramePadding.y);
    ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.35f, 1), "%s", menu_text(UI_MENU_SAVE_FAILED));
    return true;
}

// Esc or B closes the menu (after What's new's Try it, Open or Credits it goes back there first, and a device's page of the
// Controls tab to the panes), unless a prompt or popup had the input when the frame began.
static bool popup_open_last;
static void try_setting_stop(void);
static void menu_close_keys(bool popup_was_open) {
    // A list that B shuts (a settings page's choice, ui/mods_page.cpp) is closed by ImGui's NewFrame before the menu
    // looks, so a popup open at the end of the last frame counts too: the press shuts the list and leaves the menu open.
    bool was_modal = g_modal || binds_modal() || popup_was_open || popup_open_last || upd_ui_window_up();
    popup_open_last = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    if (g_tab != TAB_ADVANCED) g_modal = false;
    if (!was_modal) upd_ui_keys(ImGui::GetIO().WantTextInput);   // Y or U: the update window, the status, or What's new
    if (!was_modal && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
        if (upd_ui_back()) try_setting_stop();   // What's new again, once after its Try it, Open or Credits
        else if (g_tab != TAB_CONTROLS || !ctl_back()) set_open(0);
    }
}

// Menu style Classic: the menu's earlier window, ImGui's tab bar and buttons.
static void layout_menu_classic(uint32_t w, uint32_t h, float scale) {
    menu_window_place(w, h, scale);
    ImGui::Begin("##menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings);
    opt_keep_cursor();
    ImGui::TextColored(ImVec4(0.35f, 0.86f, 0.96f, 1), "%s", menu_text(UI_MENU_TITLE));
    char version[96];   // right-aligned on the title line
    menu_version(version, sizeof version);
    upd_ui_plate_classic(version, g_pad_last);   // the version text, or the update plate (ui/update_ui.cpp)

    bool popup_was_open=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId);
    int order[TAB_COUNT];
    int tabs = menu_tabs(popup_was_open, order);

    const ImGuiStyle &st = ImGui::GetStyle();
    float bottom = ImGui::GetFrameHeight() + st.ItemSpacing.y * 2;
    if (ImGui::BeginTabBar("##tabs", ImGuiTabBarFlags_NoTabListScrollingButtons)) {
        for (int i = 0; i < tabs; i++) {
            int k = order[i];
            char label[128];
            snprintf(label, sizeof label, "  %s  ###tab%d", menu_text(kTabNames[k]), k);   // the id stays per language
            if (!ImGui::BeginTabItem(label, nullptr, g_tab_request == k ? ImGuiTabItemFlags_SetSelected : 0)) continue;
            g_tab = k;
            bool focus_page = g_focus_page == k;
            if (focus_page) {
                opt_focus_first();
                g_focus_page = -1;
            }
            ImGui::Spacing();
            // the page's rows are a NavFlattened child of this window itself: ImGui clips the items of a direct child
            // only, so behind a second child level the rows scrolled out above the tabs won D-pad moves from the
            // buttons and the tabs (up from "Continue" went to the tabs, down from the tabs to "Continue")
            opt_reserve_bottom(bottom);
            draw_page(k, scale, bottom, focus_page);
            ImGui::EndTabItem();
        }
        g_tab_request = -1;
        ImGui::EndTabBar();
    }

    if(g_tab!=TAB_MODS){mod_ui_interaction(0);mod_data_pages_flush();}
    // bottom row: the save status on the left, the two buttons on the right
    ImGui::Spacing();
    float y = ImGui::GetCursorPosY();
    if (!menu_save_failed(y) && upd_ui_back_set()) {   // where B goes, while it isn't out of the menu
        ImGui::SetCursorPosY(y + st.FramePadding.y);
        ImGui::TextDisabled("%s  (%s)", menu_text(UI_WN_NAME), g_pad_last ? "B" : "Esc");
    }
    float bw = menu_button_width();
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - st.WindowPadding.x - bw * 2 - st.ItemSpacing.x, y));
    if (ImGui::Button(menu_text(UI_MENU_CONTINUE), ImVec2(bw, 0))) set_open(0);
    ImGui::SameLine();
    if (ImGui::Button(menu_text(UI_MENU_QUIT), ImVec2(bw, 0))) gfx_window_request_close();
    menu_close_keys(popup_was_open);
    ImGui::End();
}

// The window's frame in the game's look (ui/menu_look.h): the body with its top-left and bottom-right corners cut, the
// slanted title tab with "Settings" and a cyan rule across under it, and the version at the right of that line.
// Returns the height of the title line.
static float menu_frame(float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize(), b(a.x + sz.x, a.y + sz.y);
    look::plate(dl, a, b, roundf(18 * scale), look::kBody);
    float th = roundf(40 * scale), slant = roundf(26 * scale);
    const char *title = menu_text(UI_MENU_TITLE);
    ImVec2 ts = ImGui::CalcTextSize(title);
    float tw = roundf(26 * scale) + ts.x + roundf(46 * scale);
    look::title_tab(dl, a, ImVec2(a.x + tw, a.y + th), slant, look::kTitleTab);
    dl->AddText(ImVec2(a.x + roundf(26 * scale), roundf(a.y + (th - ts.y) * 0.5f)), look::kText, title);
    dl->AddLine(ImVec2(a.x, a.y + th - 0.5f), ImVec2(b.x, a.y + th - 0.5f), look::kRule, 1.0f);
    for (int i = 0; i < 3; i++)   // the small ring marks the game's window headers carry after the title
        dl->AddCircle(ImVec2(a.x + tw + roundf((14 + 13 * i) * scale), a.y + th * 0.5f), 3.5f * scale,
                      IM_COL32(126, 219, 229, 115), 12, 1.0f);
    float fs = ImGui::GetFontSize() * 0.78f;
    char version[96];   // right-aligned on the title line
    menu_version(version, sizeof version);
    // the version text, or the update plate, at the version text's size (ui/update_ui.cpp)
    upd_ui_plate_game(version, b.x - roundf(22 * scale), a.y + th * 0.5f, fs, scale, g_pad_last);
    return th;
}

// The tab band, after the game's map screen: the L / R buttons (Q / E on the keyboard) at its ends, the tabs spread
// evenly between them, the selected one a slanted teal plate with a cyan underline. Each tab is a nav item: A or a click
// opens it. A name too wide for its tab shrinks down to 75 % and is then cut.
static void tab_band(const int *order, int tabs, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float bw = ImGui::GetContentRegionAvail().x, bh = roundf(42 * scale), cy = p.y + bh * 0.5f;
    dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), look::kBand);
    bool pad = g_pad_last;
    float m = roundf(12 * scale);
    float lw = look::cap(dl, p.x + m, cy, pad ? "L" : "Q", scale, false);
    float rw = look::cap_width(pad ? "R" : "E", scale, false);
    look::cap(dl, p.x + bw - m - rw, cy, pad ? "R" : "E", scale, false);
    float s = roundf(18 * scale), x0 = p.x + m * 2 + lw, x1 = p.x + bw - m * 2 - rw;
    float tw = fmaxf((x1 - x0) / tabs, 4 * s);   // a tab is never narrower than its slants (a very narrow window)
    ImFont *font = ImGui::GetFont();
    float fs0 = ImGui::GetFontSize() * 0.92f;
    for (int i = 0; i < tabs; i++) {
        int k = order[i];
        ImVec2 a(roundf(x0 + tw * i), p.y), b(roundf(x0 + tw * (i + 1)), p.y + bh);
        const char *name = menu_text(kTabNames[k]);
        char label[128];   // the name as the item's label (test plans find a tab by it); the id stays per language
        snprintf(label, sizeof label, "%s###tab%d", name, k);
        ImGui::SetCursorScreenPos(a);
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        if (ImGui::InvisibleButton(label, ImVec2(b.x - a.x, bh), ImGuiButtonFlags_EnableNav) && k != g_tab)
            g_tab_request = k;   // the open tab stays as it is (its cursor and scroll), as in Classic
        ImGui::PopStyleColor();
        bool hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && ImGui::GetCurrentContext()->NavCursorVisible;
        bool sel = g_tab == k;
        if (sel) {
            look::slant(dl, a, b, s, look::kTabOn);
            float u = fmaxf(roundf(3 * scale), 2), us = s * u / bh;   // the underline: the plate's bottom edge, in cyan
            look::slant(dl, ImVec2(a.x, b.y - u), ImVec2(b.x - s + us, b.y), us, look::kRim);
        }
        if (foc) {   // the cursor on a tab: the tab's own slanted shape, rimmed in cyan as the row cursor is
            if (!sel) look::slant(dl, a, b, s, IM_COL32(16, 74, 82, 200));
            look::slant_rim(dl, a, b, s, look::kRim, fmaxf(roundf(2 * scale), 1.5f));
        }
        float room = b.x - a.x - s * 1.2f, fs = fs0, w = font->CalcTextSizeA(fs, FLT_MAX, 0, name).x;
        if (w > room) {
            fs = fmaxf(fs0 * room / w, fs0 * 0.75f);
            w = font->CalcTextSizeA(fs, FLT_MAX, 0, name).x;
        }
        ImVec4 clip(a.x + s * 0.6f, a.y, b.x - s * 0.6f, b.y);
        float tx = w < room ? roundf(a.x + (b.x - a.x - w) * 0.5f) : clip.x;
        dl->AddText(font, fs, ImVec2(tx, roundf(cy - fs * 0.5f)), sel || hov || foc ? look::kText : look::kTabText, name,
                    NULL, 0, &clip);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + bh));
    ImGui::Dummy(ImVec2(bw, 0));
}

// The footer's button hints, after the game's: a cap and a word for each, A Change, B Back (B What's new while B returns
// there), L / R Switch tabs (the keys on a keyboard: Enter, Esc, Q / E). Drawn at x, centered on cy.
static void hint_line(float x, float cy, float scale) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    bool pad = g_pad_last;
    const struct { const char *pad1, *pad2, *key1, *key2; bool face; UiTextId word; } hints[] = {
        {"A", NULL, "Enter", NULL, true, opt_on_moved() ? UI_CAT_HINT_OPEN : UI_MENU_HINT_CHANGE},
        {"B", NULL, "Esc", NULL, true, UI_MENU_HINT_BACK},
        {"L", "R", "Q", "E", false, UI_MENU_HINT_TABS},
    };
    float gap = roundf(6 * scale);
    for (const auto &h : hints) {
        x += look::cap(dl, x, cy, pad ? h.pad1 : h.key1, scale, pad && h.face) + gap;
        if (h.pad2) x += look::cap(dl, x, cy, pad ? h.pad2 : h.key2, scale, false) + gap;
        const char *t = menu_text(h.word == UI_MENU_HINT_BACK && upd_ui_back_set() ? UI_WN_NAME : h.word);
        dl->AddText(ImVec2(x, roundf(cy - ImGui::GetFontSize() * 0.5f)), look::kText, t);
        x += ImGui::CalcTextSize(t).x + roundf(22 * scale);
    }
    char see[64];   // while a newer release is out: Y (U) See 0.2.1, the update window
    if (upd_ui_see(see, sizeof see)) {
        x += look::cap(dl, x, cy, pad ? "Y" : "U", scale, pad) + gap;
        dl->AddText(ImVec2(x, roundf(cy - ImGui::GetFontSize() * 0.5f)), look::kText, see);
    }
}

// Menu style Game: the window in the game's look.
static void layout_menu(uint32_t w, uint32_t h, float scale) {
    if (!look::on()) {
        layout_menu_classic(w, h, scale);
        return;
    }
    menu_window_place(w, h, scale);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));   // menu_frame draws the body with its cut corners
    ImGui::Begin("##menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings);
    opt_keep_cursor();
    ImGui::PopStyleColor();
    float title_h = menu_frame(scale);
    const ImGuiStyle &st = ImGui::GetStyle();
    ImGui::SetCursorPosY(title_h + roundf(16 * scale));

    bool popup_was_open=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId);
    int order[TAB_COUNT];
    int tabs = menu_tabs(popup_was_open, order);
    if (g_tab_request >= 0) {   // a tab chosen (L / R, or in the band last frame) opens now, if it shows (as in Classic)
        if (tab_position(order, tabs, g_tab_request) >= 0) g_tab = g_tab_request;
        g_tab_request = -1;
    }

    float bottom = ImGui::GetFrameHeight() + st.ItemSpacing.y * 2 + roundf(4 * scale);   // with room above the footer line
    tab_band(order, tabs, scale);   // a tab chosen there opens at the next frame (g_tab_request)
    {
        int k = g_tab;
        bool focus_page = g_focus_page == k;
        if (focus_page) {
            opt_focus_first();
            g_focus_page = -1;
        }
        ImGui::Spacing();
        // the page's rows are a NavFlattened child of this window itself: ImGui clips the items of a direct child
        // only, so behind a second child level the rows scrolled out above the tabs won D-pad moves from the
        // buttons and the tabs (up from "Continue" went to the tabs, down from the tabs to "Continue")
        opt_reserve_bottom(bottom);
        draw_page(k, scale, bottom, focus_page);
    }

    if(g_tab!=TAB_MODS)mod_ui_interaction(0);
    // bottom row: a cyan line, then the button hints (or the save status) on the left and the two buttons on the right
    ImGui::Spacing();
    float y = ImGui::GetCursorPosY();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos();
    float line_y = roundf(wp.y + y - st.ItemSpacing.y * 0.5f);
    dl->AddLine(ImVec2(wp.x + st.WindowPadding.x * 0.7f, line_y), ImVec2(wp.x + ImGui::GetWindowWidth() - st.WindowPadding.x * 0.7f, line_y),
                IM_COL32(126, 219, 229, 64), 1.0f);
    if (!menu_save_failed(y)) hint_line(wp.x + st.WindowPadding.x, wp.y + y + ImGui::GetFrameHeight() * 0.5f, scale);
    const char *cont = menu_text(UI_MENU_CONTINUE), *quit = menu_text(UI_MENU_QUIT);
    float bw = menu_button_width();
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - st.WindowPadding.x - bw * 2 - st.ItemSpacing.x, y));
    if (look::button(cont, ImVec2(bw, ImGui::GetFrameHeight()), scale)) set_open(0);
    ImGui::SameLine();
    if (look::button(quit, ImVec2(bw, ImGui::GetFrameHeight()), scale)) gfx_window_request_close();
    menu_close_keys(popup_was_open);
    ImGui::End();
}

// The Quit Game prompt over the dimmed game: No has the cursor first, and B or Esc answer No as well. Yes ends the
// process as the window's close button does (gfx_window_closed): nothing is saved, a save already being written
// finishes first.
static void layout_quit(uint32_t w, uint32_t h) {
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 120));
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##quit", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::TextUnformatted(menu_text(UI_QUIT_CONFIRM));
    ImGui::Spacing();
    const char *yes = menu_text(UI_QUIT_YES), *no = menu_text(UI_QUIT_NO);
    const ImGuiStyle &st = ImGui::GetStyle();
    float bw = fmaxf(ImGui::CalcTextSize(yes).x, ImGui::CalcTextSize(no).x) + st.FramePadding.x * 8;
    float scale = menu_scale((uint32_t)h);
    bool game = look::on();
    ImVec2 bs(bw, game ? ImGui::GetFrameHeight() : 0);
    bool back = game ? look::button(no, bs, scale) : ImGui::Button(no, bs);
    if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (game ? look::button(yes, bs, scale) : ImGui::Button(yes, bs)) {
        rt_log("menu: quit prompt: yes");
        gfx_window_request_close();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) back = true;
    if (back && g_quit.exchange(0) == 1) set_open(0);
    ImGui::End();
}

// The controllers prompt: each player presses a button on the one they want, the top half first, and a last press
// takes both. Any controller answers, so it reads them all (input_pads_see) and not the menu's.
static void layout_pads(uint32_t w, uint32_t h) {
    static struct { int step; char name[2][80], choice[2][PAD_CHOICE_MAX]; uint32_t dev[8]; int held[8], n; } p;
    const bool fresh = g_pads_new.exchange(0) != 0;
    if (fresh) memset(&p, 0, sizeof p);
    InputPad now[8];
    int n = input_pads_see(now, 8), pressed = -1;
    if (!g_pads.load()) {   // F1 closed it meanwhile
        input_pads_done();
        return;
    }
    bool back = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    // Enter answers from both halves, as the controllers do: the keyboard may still be with the other one
    static int enter_held;
    const int enter_other = !menu_keys_off() && ikb_down(KEY_ENTER) && gfx_window_other_half() == 2;
    const bool enter = !fresh && ((enter_other && !enter_held) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                  ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    enter_held = enter_other;
    for (int i = 0; i < n; i++) {
        int was = 1;   // one that has just come up counts as held: its press answers nothing
        for (int k = 0; k < p.n; k++) if (p.dev[k] == now[i].dev) was = p.held[k];
        if (!now[i].held || was) continue;
        if (now[i].back) back = true;
        else pressed = i;
    }
    p.n = n;
    for (int i = 0; i < n; i++) p.dev[i] = now[i].dev, p.held[i] = now[i].held;
    if (back) {
        if (p.step) p.step--, p.choice[p.step][0] = 0;
        else {
            input_pads_done();
            if (g_pads.exchange(0) == 1) set_open(0);
            else g_pads_row.store(3);
            return;
        }
    } else if (pressed >= 0 || enter) {
        if (p.step < 2) {
            const char *choice = pressed >= 0 ? now[pressed].choice : PAD_CHOICE_KEYBOARD;
            const char *name = pressed >= 0 ? now[pressed].name : menu_text(UI_PADS_KEYBOARD);
            if (!p.step || strcmp(p.choice[0], choice)) {   // not the same one for both
                snprintf(p.choice[p.step], sizeof p.choice[0], "%s", choice);
                snprintf(p.name[p.step], sizeof p.name[0], "%s%s", name, p.step && !strcmp(p.name[0], name) ? " (2)" : "");
                p.step++;
            }
        } else {
            input_pads_done();
            g_pads.store(0);
            if (coop_couch_split()) coop_couch_pads(p.choice[0], p.choice[1]), set_open(0);
            else if (coop_couch_pads(p.choice[0], p.choice[1]) && coop_couch_add()) set_open(0);
            else {   // the menu stays, on the row that says so
                g_pads_row.store(3);
                rt_log("couch: the player could not be added");
            }
            return;
        }
    }
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)w, (float)h), IM_COL32(0, 0, 0, 120));
    ImGui::SetNextWindowPos(ImVec2(w * 0.5f, h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##pads", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::TextUnformatted(menu_text(UI_PADS_TITLE));
    ImGui::Separator();
    const char *half[2] = {menu_text(UI_PADS_TOP), menu_text(UI_PADS_BOTTOM)};
    float col = fmaxf(ImGui::CalcTextSize(half[0]).x, ImGui::CalcTextSize(half[1]).x) + ImGui::GetFontSize() * 1.5f;
    for (int i = 0; i < 2; i++) {
        ImGui::TextUnformatted(half[i]);
        ImGui::SameLine(ImGui::GetStyle().WindowPadding.x + col);
        if (i < p.step) ImGui::TextColored(ImVec4(0.49f, 0.86f, 0.90f, 1), "%s", p.name[i]);
        else ImGui::TextDisabled("...");
    }
    ImGui::Spacing();
    ImGui::TextUnformatted(menu_text(p.step == 0 ? UI_PADS_ASK_TOP : p.step == 1 ? UI_PADS_ASK_BOTTOM
                                     : coop_couch_split() ? UI_PADS_USE : UI_PADS_ADD));
    ImGui::TextDisabled("%s", menu_text(UI_PADS_KEYS));
    ImGui::End();
}

static int g_save_pending;   // a changed setting still waits for its write to xcx.ini (opt_save_tick)

// ---- the performance overlay (XCX_PERF_OVERLAY), in the top right corner. "fps": the frame rate over the presents of
// the last half second. "full": a panel of perfmon.c's numbers, in the style of SavageWindRecomp's perf_overlay_draw
// (menu.mm): the machine's load and temperatures, the frame rate and frame times with a graph, the render thread's waits.
// Off, it costs a cfg_version load per present.
static unsigned g_perf_ver = ~0u;
static int g_perf_mode;                  // 0 off, 1 fps, 2 full
static float g_perf_scale = 1;           // XCX_PERF_OVERLAY_SCALE as a multiplier, 0.5 through 1.25
static std::atomic<int> g_perf_save;     // F10 changed the mode: xcx.ini is written on the present thread
static uint64_t g_perf_last_ns, g_perf_win_ns, g_perf_max_ns;
static int g_perf_frames;
static char g_perf_text[96];

static int perf_mode_of(const char *s) { return !strcmp(s, "full") ? 2 : !strcmp(s, "fps") ? 1 : 0; }

extern "C" void menu_perf_cycle(void) {
    static const char *const modes[] = {"off", "fps", "full"};
    cfg_set("XCX_PERF_OVERLAY", modes[(perf_mode_of(cfg_value("XCX_PERF_OVERLAY")) + 1) % 3]);
    g_perf_save.store(1);
}

// The device the game renders on, for perfmon's GPU counters (by LUID), NVML (by name) and ADL (by PCI bus, else
// name); once, before full mode.
static void perf_gpu_once(const MenuTarget *t) {
    static bool done;
    if (done) return;
    done = true;
    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(t->phys, NULL, &ne, NULL);
    VkExtensionProperties *ep = (VkExtensionProperties *)calloc(ne ? ne : 1, sizeof *ep);
    bool has_bus = false;
    if (ep && vkEnumerateDeviceExtensionProperties(t->phys, NULL, &ne, ep) >= 0)
        for (uint32_t i = 0; i < ne && !has_bus; i++) has_bus = !strcmp(ep[i].extensionName, VK_EXT_PCI_BUS_INFO_EXTENSION_NAME);
    free(ep);
    VkPhysicalDevicePCIBusInfoPropertiesEXT bus = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT};
    VkPhysicalDeviceIDProperties id = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES, has_bus ? &bus : nullptr};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
    vkGetPhysicalDeviceProperties2(t->phys, &p2);
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(t->phys, &mp);
    uint64_t vram = 0;
    for (uint32_t h = 0; h < mp.memoryHeapCount; h++)
        if (mp.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) vram += mp.memoryHeaps[h].size;
    perfmon_set_gpu(p2.properties.deviceName, id.deviceLUIDValid ? id.deviceLUID : NULL, has_bus ? (int)bus.pciBus : -1,
                    (float)(vram >> 20));
}

// The perf log (a test hook, test_hooks.h): XCX_PERF_LOG=1, or a perf stepper run (perf_step.c), writes one line a
// second to the log, the full overlay's numbers (perfmon.c; perf_tick runs that sampling while the log is on, whatever
// the overlay shows) plus the 99th
// percentile frame time of the last frames. Each line ends with "| set ..." naming the settings that change what is
// measured (object detail range and mode, crowd and grass distance, and the setting the perf stepper steps when it is
// another); when that tag changes the log gets a "perflog: mark set ..." line at once, so a reader can start a new
// stretch there. The perf stepper (perf_step.c) keeps its own copy of the lines for its report.
static uint64_t g_perflog_last_ns;
static int g_perf_mon;                   // the sampling perfmon_mode runs: the overlay's mode, or 2 while the log is on
static char g_perflog_tag[192];
static unsigned g_perflog_tag_ver = ~0u;
static bool g_perflog_on;                // the log is on: perf_tick runs the full sampling while it is

// XCX_PERF_LOG (read once: test keys come from the environment, which does not change) or a perf stepper run on.
static bool perf_log_wanted(void) {
    static int key = -1;
    if (key < 0) key = test_key_set("XCX_PERF_LOG");
    return key || rt_perf_step_status(NULL, 0);
}

static void perf_log_tag(char *out, size_t n) {
    const char *lod = cfg_value("XCX_OBJECT_LOD_RANGE"), *mode = cfg_value("XCX_OBJECT_LOD_MODE");
    const char *crowd = cfg_value("XCX_CROWD_DISTANCE"), *grass = cfg_value("XCX_GRASS_DISTANCE");
    const char *far = cfg_value("XCX_GRASS_FAR");
    int at = snprintf(out, n, "lod=%s mode=%s crowd=%s grass=%s grass_far=%s", lod && *lod ? lod : "0",
                      mode && *mode ? mode : "auto", crowd && *crowd ? crowd : "1", grass && *grass ? grass : "1",
                      far && *far ? far : "full");
    const char *step = rt_perf_step_setting();   // e.g. "XCX_REPLAY_ASYNC"
    if (step && at > 0 && (size_t)at < n && strcasecmp(step, "XCX_OBJECT_LOD_RANGE") && strcasecmp(step, "XCX_OBJECT_LOD_MODE") &&
        strcasecmp(step, "XCX_CROWD_DISTANCE") && strcasecmp(step, "XCX_GRASS_DISTANCE") &&
        strcasecmp(step, "XCX_GRASS_FAR")) {
        const char *v = cfg_value(step);
        char key[64];
        snprintf(key, sizeof key, "%s", step + 4);
        for (char *k = key; *k; k++) *k = (char)tolower((unsigned char)*k);
        snprintf(out + at, n - (size_t)at, " %s=%s", key, v && *v ? v : "-");
    }
}

static void perf_log_tick(uint64_t now) {
    if (g_perf_mon != 2) return;
    static const char *step_seen;   // the stepped setting the tag was made with (a measure-only run sets nothing)
    const char *step = rt_perf_step_setting();
    if (cfg_version() != g_perflog_tag_ver || step != step_seen) {   // a setting changed: mark it when the tag moved
        g_perflog_tag_ver = cfg_version();
        step_seen = step;
        char tag[sizeof g_perflog_tag];
        perf_log_tag(tag, sizeof tag);
        if (strcmp(tag, g_perflog_tag)) {
            if (g_perflog_tag[0]) rt_log("perflog: mark set %s", tag);
            snprintf(g_perflog_tag, sizeof g_perflog_tag, "%s", tag);
        }
    }
    if (g_perflog_last_ns && now - g_perflog_last_ns < 1000000000ull) return;
    g_perflog_last_ns = now;
    PerfStats s;
    perfmon_snapshot(&s);
    float p99 = 0;   // over about the last second's frames, as the average and the worst are (perfmon.c frames_summary)
    if (s.fps > 0) rt_perf_step_frames(&s, (int)(s.fps + 0.5f), NULL, &p99, NULL);
    const char *lod = cfg_value("XCX_OBJECT_LOD_RANGE");
    float an = 0, am = 0, ab = 0, ag = 0;   // Auto's range in effect, logged as "now" (-1 when Fixed)
    if (!rt_objlod_status(&an, &am, &ab, &ag)) an = -1;
    char line[640];
    snprintf(line, sizeof line,
             "perflog: lod %s now %.0f busy %.2f | fps %.1f avg %.2f p99 %.2f max %.2f ms | gpu %.2f present %.2f replay %.2f pipe %.2f ms | "
             "cpu %.0f%% game %.0f%% | gpuload %.0f%% game %.0f%% %.0f W %.0f MHz %.0f C | vram %.0f MB | ram %.0f MB | set %s",
             lod && *lod ? lod : "0", an, ab, s.fps, s.frame_ms_avg, p99, s.frame_ms_max, s.gpu_ms, s.present_ms, s.replay_ms,
             s.pipe_wait_ms, s.cpu_total_pct, s.cpu_game_pct, s.gpu_pct, s.gpu_game_pct, s.gpu_power_w, s.gpu_clock_mhz,
             s.gpu_temp_c, s.vram_used_mb, s.ram_game_mb, g_perflog_tag);
    rt_log("%s", line);
    rt_perf_step_sample(line, &s, p99);
}

// Every frame with the hooks on (perf_tick): turns the log on or off (the next perf_tick picks the sampling again)
// and writes its line once a second.
static void perf_log_frame(uint64_t now) {
    bool log = perf_log_wanted();
    if (log != g_perflog_on) g_perflog_on = log, g_perf_ver = ~0u;
    if (log) perf_log_tick(now);
}

// While a perf stepper run is on, a box at the top left says which value is in effect and what comes next (not
// while the hooks hide the UI: XCX_HIDE_UI, the plan's hideui).
static void perf_step_draw(float scale) {
    char b[192];
    if (test_hooks_hide_ui_on() || !rt_perf_step_status(b, sizeof b)) return;   // hidden with the UI, as the plan's box
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    float fs = ImGui::GetFontSize() * 0.72f, pad = 6 * scale;
    ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, b);
    ImVec2 p(12 * scale, 12 * scale);
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + pad * 2, p.y + sz.y + pad * 2), IM_COL32(0, 0, 0, 150), 4 * scale);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + pad, p.y + pad), IM_COL32(140, 220, 255, 240), b);
}

static void perf_tick(uint64_t now, const MenuTarget *t) {
    if (TEST_HOOKS_ON()) perf_log_frame(now);
    if (cfg_version() != g_perf_ver) {
        g_perf_ver = cfg_version();
        int m = perf_mode_of(cfg_value("XCX_PERF_OVERLAY"));
        g_perf_scale = (float)(std::clamp(cfg_double("XCX_PERF_OVERLAY_SCALE"), 50.0, 125.0) / 100.0);
        int mon = g_perflog_on ? 2 : m;   // the perf log needs the full sampling
        if (m != g_perf_mode) g_perf_last_ns = 0, g_perf_text[0] = 0;
        if (mon != g_perf_mon) {
            if (mon == 2) perf_gpu_once(t);
            perfmon_mode(mon);
        }
        g_perf_mode = m, g_perf_mon = mon;
    }
    if (g_perf_mode != 1) return;
    uint64_t d = now - g_perf_last_ns;
    if (!g_perf_last_ns || d > 2000000000ull) {   // first frame, or a stall the window should not average in
        g_perf_win_ns = g_perf_max_ns = 0;
        g_perf_frames = 0;
    } else {
        g_perf_win_ns += d;
        g_perf_frames++;
        if (d > g_perf_max_ns) g_perf_max_ns = d;
        if (g_perf_win_ns >= 500000000ull) {
            snprintf(g_perf_text, sizeof g_perf_text, menu_text(UI_PERF_LINE_FPS), g_perf_frames * 1e9 / g_perf_win_ns);
            g_perf_win_ns = g_perf_max_ns = 0;
            g_perf_frames = 0;
        }
    }
    g_perf_last_ns = now;
}

// The panel keeps its width while the numbers change: every column is as wide as the widest text it can show, measured
// on samples of 8s (Roboto's digits share one width), and the numbers are right-aligned in it.
struct PerfCol { UiTextId fmt; float sample; };

static float perf_text_w(UiTextId fmt, float v) {
    char b[64];
    snprintf(b, sizeof b, menu_text(fmt), v);
    return ImGui::CalcTextSize(b).x;
}

// A fixed column as wide as the widest of the formats (with their samples) and labels given.
static void perf_column(const char *id, const PerfCol *cols, int n, const UiTextId *labels = nullptr, int nl = 0) {
    float w = ImGui::CalcTextSize(menu_text(UI_MENU_OV_NONE)).x;
    for (int i = 0; i < n; i++) w = fmaxf(w, perf_text_w(cols[i].fmt, cols[i].sample));
    for (int i = 0; i < nl; i++) w = fmaxf(w, ImGui::CalcTextSize(menu_text(labels[i])).x);
    ImGui::TableSetupColumn(id, ImGuiTableColumnFlags_WidthFixed, w);
}

static void perf_right(const char *s, bool dim) {
    float pad = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(s).x;
    if (pad > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    if (dim) ImGui::TextDisabled("%s", s);
    else ImGui::TextUnformatted(s);
}

// One cell of the full panel's table: fmt (a catalog format, one number) with v, or "-" when the machine gives none.
static void perf_cell(UiTextId fmt, float v) {
    ImGui::TableNextColumn();
    if (v < 0) return perf_right(menu_text(UI_MENU_OV_NONE), true);
    char b[64];
    snprintf(b, sizeof b, menu_text(fmt), v);
    perf_right(b, false);
}

static void perf_label(UiTextId label, const ImVec4 &c) {
    ImGui::TableNextColumn();
    ImGui::TextColored(c, "%s", menu_text(label));
}

static float perf_gb(float mb) { return mb < 0 ? -1 : mb / 1024; }

// The menu's name of a temporal upscaler setting value ("dlss", "fsr4", "fsr3"), NULL for the others (FSR 1, bilinear,
// Bilinear + sharpen).
static const char *temporal_name(const char *v) {
    return !v ? NULL : !strcmp(v, "dlss") ? menu_text(UI_MENU_UPSCALER_DLSS)
                     : !strcmp(v, "fsr4") ? menu_text(UI_MENU_UPSCALER_FSR4)
                     : !strcmp(v, "fsr3") ? menu_text(UI_MENU_UPSCALER_FSR3) : NULL;
}

// The temporal upscaler that ran last (vk_upscale.c vk_upscale_mode): DLAA when DLSS draws at the game resolution
// (render scale 100), DLSS, FSR 4 or FSR 3 with its quality mode ("AMD FSR 4 Native AA" at the game resolution), or off.
// The Scaling line is only how the present fits the picture to the window, so with DLAA running it said "none (1:1)" and
// nothing said DLAA ran (#222). A temporal upscaler chosen while the game runs starts after a restart
// (vk_upscale_started); the line says so, as XC3's overlay does.
static void perf_upscaler(char *b, size_t n) {
    char run[48];
    const char *mode = vk_upscale_mode(), *started = vk_upscale_started(), *name = temporal_name(started);
    if (mode && !strcmp(mode, "DLAA")) snprintf(run, sizeof run, "%s", menu_text(UI_MENU_OV_TUP_DLAA));
    else if (mode && *mode && name) snprintf(run, sizeof run, "%s %s", name, mode);
    else if (mode && name) snprintf(run, sizeof run, "%s", name);
    else snprintf(run, sizeof run, "%s", menu_text(UI_MENU_OV_TUP_OFF));
    const char *want = cfg_value("XCX_UPSCALER");
    if (temporal_name(want) && !(started && !strcmp(started, want)))
        snprintf(b, n, menu_text(UI_MENU_OV_FMT_TUP_PENDING), run, temporal_name(want));
    else snprintf(b, n, "%s", run);
}

// The picture lines: the window, the game image the present shows and the 3D scene it holds (resolution.c), the
// temporal upscaler (perf_upscaler), how the present scales the image to the window (gfx_present.c, the last present),
// the frame limit and the presentation mode in use.
static void perf_picture(const MenuTarget *t, const ImVec4 &c) {
    unsigned out[2], scene[2];
    res_sizes(out, scene);
    char v[7][64];
    snprintf(v[0], sizeof v[0], menu_text(UI_MENU_OV_FMT_SIZE), t->width, t->height);
    snprintf(v[1], sizeof v[1], menu_text(UI_MENU_OV_FMT_SIZE), (unsigned)t->image_w, (unsigned)t->image_h);
    snprintf(v[2], sizeof v[2], menu_text(UI_MENU_OV_FMT_SCENE), scene[0], scene[1], scene[0] * 100.0 / out[0]);
    if (t->scaler >= 2) {   // FSR 1 or bilinear + RCAS: both sharpen with RCAS
        int s = cfg_int("XCX_SHARPNESS");
        snprintf(v[3], sizeof v[3], menu_text(t->scaler == 3 ? UI_MENU_OV_FMT_RCAS : UI_MENU_OV_FMT_FSR),
                 s < 0 ? 0 : s > 100 ? 100 : s);
    } else {
        snprintf(v[3], sizeof v[3], "%s", menu_text(t->scaler ? UI_MENU_OV_SCALE_BILINEAR : UI_MENU_OV_SCALE_NONE));
    }
    double hz = frame_step_limit_hz();
    snprintf(v[4], sizeof v[4], "%s", menu_text(UI_MENU_OV_NONE));
    if (hz > 0) snprintf(v[4], sizeof v[4], menu_text(UI_MENU_OV_FPS), hz);
    const char *pm = present_name(gfx_window_present_mode());
    snprintf(v[5], sizeof v[5], "%s", pm ? pm : menu_text(UI_MENU_OV_NONE));
    perf_upscaler(v[6], sizeof v[6]);
    static const UiTextId labels[7] = {UI_MENU_OV_WINDOW, UI_MENU_OV_OUTPUT, UI_MENU_OV_SCENE,   UI_MENU_OV_SCALING,
                                       UI_MENU_OV_LIMIT,  UI_MENU_OV_PRESENT, UI_MENU_OV_UPSCALER};
    static const int order[7] = {0, 1, 2, 6, 3, 4, 5};   // the upscaler after the 3D scene it works on
    if (!ImGui::BeginTable("##perfp", 2, ImGuiTableFlags_SizingFixedFit)) return;
    float vw = 0;
    for (auto &s : v) vw = fmaxf(vw, ImGui::CalcTextSize(s).x);
    ImGui::TableSetupColumn("##p0", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("##p1", ImGuiTableColumnFlags_WidthFixed, vw);
    for (int k = 0; k < 7; k++) {
        int i = order[k];
        perf_label(labels[i], c);
        ImGui::TableNextColumn();
        perf_right(v[i], false);
    }
    ImGui::EndTable();
}

static void perf_full_draw(const MenuTarget *t, float scale) {
    float w = (float)t->width;
    float perf_scale = g_perf_scale;
    PerfStats s;
    perfmon_snapshot(&s);
    ImGui::SetNextWindowPos(ImVec2(w - 12 * scale, 12 * scale), ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowBgAlpha(0.6f);
    ImGuiStyle &style = ImGui::GetStyle();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(style.WindowPadding.x * perf_scale, style.WindowPadding.y * perf_scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                        ImVec2(style.ItemSpacing.x * perf_scale, style.ItemSpacing.y * perf_scale));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,
                        ImVec2(style.CellPadding.x * perf_scale, style.CellPadding.y * perf_scale));
    ImGui::Begin("##perf", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings);
    // under the menu while it is open (the settings stay readable), else over everything
    if (g_open.load(std::memory_order_relaxed)) ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
    else ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::SetWindowFontScale(0.72f * perf_scale);
    const ImVec4 gpu_c(0.55f, 0.83f, 0.31f, 1), cpu_c(0.18f, 0.59f, 0.80f, 1), ram_c(0.80f, 0.45f, 0.70f, 1),
        fps_c(0.95f, 0.95f, 0.95f, 1), wait_c(0.93f, 0.76f, 0.33f, 1), pic_c(0.62f, 0.70f, 0.95f, 1);
    if (ImGui::BeginTable("##perft", 4, ImGuiTableFlags_SizingFixedFit)) {
        static const UiTextId labels[] = {UI_MENU_OV_GPU, UI_MENU_OV_VRAM, UI_MENU_OV_CPU, UI_MENU_OV_RAM};
        static const PerfCol c0[] = {{UI_MENU_OV_FPS, 888}};
        static const PerfCol c1[] = {{UI_MENU_OV_FMT_PCT, 100}, {UI_MENU_OV_FMT_GB, 888.8f}, {UI_MENU_OV_FRAME_MS, 888.8f}};
        static const PerfCol c2[] = {{UI_MENU_OV_FMT_TEMP, 188}, {UI_MENU_OV_FMT_GB_OF, 888.8f}, {UI_MENU_OV_MAX_MS, 8888.8f}};
        static const PerfCol c3[] = {{UI_MENU_OV_FMT_POWER, 888}, {UI_MENU_OV_FMT_MHZ, 8888}, {UI_MENU_OV_GAME_PCT, 100},
                                     {UI_MENU_OV_GAME_GB, 888.8f}};
        perf_column("##c0", c0, 1, labels, 4);
        perf_column("##c1", c1, 3);
        perf_column("##c2", c2, 3);
        perf_column("##c3", c3, 4);
        perf_label(UI_MENU_OV_GPU, gpu_c);
        perf_cell(UI_MENU_OV_FMT_PCT, s.gpu_pct);
        perf_cell(UI_MENU_OV_FMT_TEMP, s.gpu_temp_c);
        perf_cell(UI_MENU_OV_FMT_POWER, s.gpu_power_w);
        perf_label(UI_MENU_OV_VRAM, gpu_c);
        perf_cell(UI_MENU_OV_FMT_GB, perf_gb(s.vram_used_mb));
        perf_cell(UI_MENU_OV_FMT_GB_OF, perf_gb(s.vram_total_mb));
        perf_cell(UI_MENU_OV_FMT_MHZ, s.gpu_clock_mhz);
        perf_label(UI_MENU_OV_CPU, cpu_c);
        perf_cell(UI_MENU_OV_FMT_PCT, s.cpu_total_pct);
        perf_cell(UI_MENU_OV_FMT_TEMP, s.cpu_temp_c);
        perf_cell(UI_MENU_OV_GAME_PCT, s.cpu_game_pct);
        perf_label(UI_MENU_OV_RAM, ram_c);
        perf_cell(UI_MENU_OV_FMT_GB, perf_gb(s.ram_used_mb));
        perf_cell(UI_MENU_OV_FMT_GB_OF, perf_gb(s.ram_total_mb));
        perf_cell(UI_MENU_OV_GAME_GB, perf_gb(s.ram_game_mb));
        ImGui::TableNextColumn();   // the frame row: no label, the rate in its place
        char b[64];
        snprintf(b, sizeof b, menu_text(UI_MENU_OV_FPS), s.fps);
        ImGui::TextColored(fps_c, "%s", b);
        perf_cell(UI_MENU_OV_FRAME_MS, s.frame_ms_avg);
        perf_cell(UI_MENU_OV_MAX_MS, s.frame_ms_max);
        ImGui::EndTable();
    }
    float top = s.frame_ms_max > 50 ? s.frame_ms_max : 50;
    // as wide as the panel the tables size; the plot does not count toward that width, so the panel can still shrink
    ImGuiWindow *win = ImGui::GetCurrentWindow();
    float max_x = win->DC.CursorMaxPos.x;
    ImGui::PlotLines("##ft", s.frame_ms, PERF_HISTORY, 0, nullptr, 0, top, ImVec2(-FLT_MIN, 48 * scale * perf_scale));
    win->DC.CursorMaxPos.x = max_x;
    // per frame, averaged over the last half second; the labels' column stretches, so the numbers end at the panel's
    // right edge, and the table still asks for no more than its widest label and number
    if (ImGui::BeginTable("##perfw", 2, ImGuiTableFlags_SizingFixedFit)) {
        static const PerfCol c1[] = {{UI_MENU_OV_FMT_MS, 888.88f}, {UI_MENU_OV_PER_FRAME, 888.8f},
                                     {UI_MENU_OV_FMT_PCT, 100}};
        ImGui::TableSetupColumn("##w0", ImGuiTableColumnFlags_WidthStretch);
        perf_column("##w1", c1, 3);
        perf_label(UI_MENU_OV_REPLAY, wait_c);
        perf_cell(UI_MENU_OV_FMT_MS, s.replay_ms);
        perf_label(UI_MENU_OV_GPU_TIME, wait_c);
        perf_cell(UI_MENU_OV_FMT_MS, s.gpu_ms);
        perf_label(UI_MENU_OV_PRESENT_TIME, wait_c);   // not in the row above: the present's own command buffer
        perf_cell(UI_MENU_OV_FMT_MS, s.present_ms);
        // the GPU row at the top counts every process; this is the game's own part, so work outside it shows apart
        if (s.gpu_game_pct >= 0) {
            perf_label(UI_MENU_OV_GPU_GAME, wait_c);
            perf_cell(UI_MENU_OV_FMT_PCT, s.gpu_game_pct);
        }
        perf_label(UI_MENU_OV_PIPE_WAIT, wait_c);
        perf_cell(UI_MENU_OV_FMT_MS, s.pipe_wait_ms);
        perf_label(UI_MENU_OV_SHADER_WAIT, wait_c);
        perf_cell(UI_MENU_OV_FMT_MS, s.xlate_ms);
        perf_label(UI_MENU_OV_TEX_UPLOADS, wait_c);
        perf_cell(UI_MENU_OV_PER_FRAME, s.tex_uploads);
        ImGui::EndTable();
    }
    perf_picture(t, pic_c);
    if (s.gpu_name[0]) ImGui::TextDisabled("%s", s.gpu_name);
    if (s.cpu_name[0]) ImGui::TextDisabled("%s", s.cpu_name);
    ImGui::End();
    ImGui::PopStyleVar(3);
}

// ---- the test plan (XCX_MENU_TEST_CAL; test hooks, test_hooks.h; the lines are in the test hooks' comment above)
// op: s step, k set, p pad, w wobble (ax[0] axis, ax[1] amplitude), c cal (ax[0] 1: nowait), C calwait, l clear,
// u unplug, g plug, W world, S scriptdone, x close, z wait, r probe, h shot, T tab, F focus, B button, P padpress,
// n enter, q click, Z hideui, 1 until, 2 press, 3 skipif, 4 label, 5 again, A challenges (ax[0]
// plan_challenge_word's), e a line another file handles (run).
enum { PLAN_MAX = 1024 };
// How long a plan line waits before it logs that it is stuck and goes on: a calibration, a settings write, a pad
// plugged back in; and the title and the save's load (a cold shader cache makes that slow).
static const uint64_t PLAN_WAIT_NS = 120ull * 1000000000ull, PLAN_LOAD_NS = 900ull * 1000000000ull;
struct PlanCmd { char op; char text[160]; int16_t ax[4]; TestPlanOp run; int went; };   // went: an again line's jumps, a shot's pictures so far

// The items ImGui laid out, by label and box (its test engine hooks: IMGUI_ENABLE_TEST_ENGINE, which
// tools/build_game.py sets unless --no-test-hooks), so the plan's padpress can find a button by its label and steer
// the cursor there. Two buffers: the frame being laid out, and the last whole one, which lookups read. ImGui calls
// the hooks only while TestEngineHookItems is set, which only a running plan with padpress lines does.
struct SeenItem { ImGuiID id; ImRect bb; char label[96]; };
enum { SEEN_MAX = 4096 };
static SeenItem (*g_seen)[SEEN_MAX];   // two buffers, allocated with the plan (plan_parse): about 950 KB
static int g_nseen[2], g_seen_cur;

#ifdef IMGUI_ENABLE_TEST_ENGINE
static int g_seen_frame = -1;

static void seen_frame(ImGuiContext *ctx) {
    if (ctx->FrameCount == g_seen_frame) return;
    g_seen_frame = ctx->FrameCount;
    g_seen_cur ^= 1;
    g_nseen[g_seen_cur] = 0;
}

void ImGuiTestEngineHook_ItemAdd(ImGuiContext *ctx, ImGuiID id, const ImRect &bb, const ImGuiLastItemData *) {
    seen_frame(ctx);
    int &n = g_nseen[g_seen_cur];
    if (!id || !g_seen || n >= SEEN_MAX) return;
    SeenItem &s = g_seen[g_seen_cur][n++];
    s.id = id, s.bb = bb, s.label[0] = 0;
}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext *ctx, ImGuiID id, const char *label, ImGuiItemStatusFlags) {
    seen_frame(ctx);
    if (!label) return;
    for (int i = g_nseen[g_seen_cur] - 1, k = 0; i >= 0 && k < 8; i--, k++) {   // its ItemAdd came just before
        if (g_seen[g_seen_cur][i].id != id) continue;
        snprintf(g_seen[g_seen_cur][i].label, sizeof g_seen[g_seen_cur][i].label, "%s", label);
        return;
    }
}
void ImGuiTestEngineHook_Log(ImGuiContext *, const char *, ...) {}
const char *ImGuiTestEngine_FindItemDebugLabel(ImGuiContext *, ImGuiID id) {
    const int last = g_seen_cur ^ 1;
    for (int i = 0; i < g_nseen[last]; i++) if (g_seen[last][i].id == id) return g_seen[last][i].label;
    return NULL;
}
#endif

// The label as shown: up to "##" (ImGui's id suffix), trimmed.
static void seen_shown(const char *label, char *out, size_t n) {
    const char *h = strstr(label, "##");
    size_t len = h ? (size_t)(h - label) : strlen(label);
    while (len && label[len - 1] == ' ') len--;
    snprintf(out, n, "%.*s", (int)len, label);
}

// The last whole frame's item shown as `want` (the n-th such from the top, 1 first), or NULL.
static const SeenItem *seen_find(const char *want, int nth) {
    const int last = g_seen_cur ^ 1;
    static const SeenItem *hit[SEEN_MAX];   // every match, so "@n" counts from the top of all of them
    int nh = 0;
    for (int pass = 0; pass < 2 && !nh; pass++) {   // the exact text first, then ignoring case
        for (int i = 0; i < g_nseen[last]; i++) {
            char shown[96];
            seen_shown(g_seen[last][i].label, shown, sizeof shown);
            if (!shown[0]) continue;
            if (pass ? !strcasecmp(shown, want) : !strcmp(shown, want)) hit[nh++] = &g_seen[last][i];
        }
    }
    std::sort(hit, hit + nh, [](const SeenItem *a, const SeenItem *b) {
        return a->bb.Min.y != b->bb.Min.y ? a->bb.Min.y < b->bb.Min.y : a->bb.Min.x < b->bb.Min.x; });
    return nth >= 1 && nth <= nh ? hit[nth - 1] : NULL;
}

static const SeenItem *seen_by_id(ImGuiID id) {
    const int last = g_seen_cur ^ 1;
    for (int i = 0; i < g_nseen[last]; i++) if (g_seen[last][i].id == id) return &g_seen[last][i];
    return NULL;
}

static struct {
    PlanCmd *cmd;   // PLAN_MAX lines, allocated by plan_parse
    int n, pc, steps, step, cals;   // cals: calibrations so far in this step
    int pass;                       // how often an again line went back, all of them together
    int first, total;               // the box and the log number the steps first.. of total (count line)
    uint64_t start, resume;         // the frame the plan starts; the frame it may go on
    int done, block;                // block: the plan waits for a calibration or a Clear and its write
    uint64_t world_ns;              // world: when the world was first seen; 0 not yet
    uint64_t script_ns;             // scriptdone: when the input script was first seen done; 0 not yet
    uint64_t wait_ns;               // when the line the plan waits on began (world, scriptdone, plug, a block); 0 none
    char shot_label[48];            // shot: the label of the picture this frame takes
    char name[48], what[160];
    char title[64];                 // title: the box's title; empty = "Test"
    char show[8][40];               // show: settings whose live values the box lists ("config: key=value ...")
    int nshow;
    int boxscale;                   // boxscale N: the step box at N % (0 = 100): a 1440p window on a 4K screen reads small
    int runpct;                     // runpct N: stored N + 1 (0 = none): % of a longer run done when this boot started
    int nomenu;                     // nomenu: steps leave the menu as it is
    int ftries;                     // focus: tabs tried for the row so far; 0 idle
    int fstart;                     // focus: the tab it started on
    int pad_input;                  // the plan has button / padpress / enter / click / challenges lines: the (fake) pad drives the menu
    int padpress;                   // the plan has padpress lines: ImGui's item hooks run (seen_frame) until it ends
    int stay;                       // stay: the game keeps running after the last line (a person plays on)
    int btn_bit;                    // button / padpress: the fake pad button held now
    int btn_bit2;                   // button A+B: the second button held with it (0 none, else bit + 1)
    uint64_t btn_up;                // ... released at this frame
    int pp_phase, pp_taps, pp_dir, pp_same; // padpress: 0 idle, 1 steering, 2 pressed; D-pad taps; last tap; taps the
    ImGuiID pp_last_nav;                    // cursor didn't move; the item under the cursor before the last tap
    uint64_t pp_start;
    int ck_phase;                   // click: 0 idle, 1 move there, 2 button down, 3 button up, 4 done (the input step
    float ck_x, ck_y;               // of menu_overlay_frame advances 1..3, one a frame); where
    uint64_t cl_start, cl_held, cl_next;   // until / press: the frame it began, the first frame the condition held in
    int cl_presses, cl_end, cl_nopad;      // the current run, the next press; presses so far; 1 met, 2 timed out
    uint64_t cl_took;                      // (kept while a press's button is let go), and after how many frames
    int cl_waits;                          // the frames a press line kept its button back for a challenge (plan_keeps)
} g_plan;

// the tabs' names in the plan's "tab <name>" line and its log lines
static const char *const kTabIds[TAB_COUNT] = {"display", "graphics", "game", "sound", "controls", "advanced", "mods",
                                               "credits", "cheats"};

// A plan's wait in seconds: a plain number from 0 to a day, or -1.
static double plan_secs(const char *s) {
    char *end;
    double v = strtod(s, &end);
    return end != s && !*end && v >= 0 && v <= 86400 ? v : -1;
}

// The condition has held for its /n frames (1 without one); tracks the run in g_plan.cl_held.
static int plan_cond(const char *cond, uint64_t frame) {
    const char *slash = strrchr(cond, '/');
    uint64_t need = slash ? (uint64_t)strtoul(slash + 1, NULL, 10) : 1;
    if (!plan_cond_now(cond)) { g_plan.cl_held = 0; return 0; }
    if (!g_plan.cl_held) g_plan.cl_held = frame;
    return frame - g_plan.cl_held + 1 >= (need ? need : 1);
}

static int plan_button_bit(const char *name);

// until / press / skipif / again / label lines whose words make sense, so a typo is refused at the start (logged with its
// line) instead of a wait that only times out. The same shapes plan_frame reads: until <cond> [<frames>], press <BUTTON>
// <every> <cond> [<frames>], skipif <cond> <label> and again <cond> <label> [<times>] (a condition held now, so no /<n>),
// label <name>.
static int plan_closed_ok(char op, const char *rest) {
    char buf[200], *w[6];
    int n = 0;
    if (snprintf(buf, sizeof buf, "%s", rest) >= (int)sizeof buf) return 0;
    for (char *t = buf; *t;) {   // the words, split by spaces and tabs
        if (*t == ' ' || *t == '\t') { *t++ = 0; continue; }
        if (n == 6) return 0;
        w[n++] = t;
        t += strcspn(t, " \t");
    }
    if (op == '1') return (n == 1 || (n == 2 && plan_count_ok(w[1]))) && plan_cond_ok(w[0]);
    if (op == '2')
        return (n == 3 || (n == 4 && plan_count_ok(w[3]))) && plan_button_bit(w[0]) >= 0 && plan_count_ok(w[1]) &&
               plan_cond_ok(w[2]);
    // skipif and again look once, at a moment, so a log line "since the wait began" has nothing to be: no log terms there
    if (op == '3' || op == '5')
        return (n == 2 || (op == '5' && n == 3 && plan_count_ok(w[2]))) && !strchr(w[0], '/') &&
               strlen(w[1]) < 64 && !plan_log_terms(w[0]) && plan_cond_ok(w[0]);
    return n == 1 && strlen(w[0]) < 64;   // label <name>
}

static void plan_parse(void) {
    if (!test_key_set("XCX_MENU_TEST_CAL")) return;
    const char *path = test_key("XCX_MENU_TEST_CAL");
    g_plan.cmd = (PlanCmd *)calloc(PLAN_MAX, sizeof *g_plan.cmd);
    g_seen = (SeenItem (*)[SEEN_MAX])calloc(2, sizeof *g_seen);
    if (!g_plan.cmd || !g_seen) {
        rt_log("menu: test hook: no memory for the plan; the game quits");
        test_hooks_request_quit();
        return;
    }
    FILE *f = fopen(path, "r");
    if (!f) {   // a run that waits for the plan's end would only time out
        rt_log("menu: test hook: cannot open XCX_MENU_TEST_CAL %s; the game quits", path);
        test_hooks_request_quit();
        return;
    }
    char line[513];   // 510 characters and a line end (CR LF) and the end of the string
    for (int ln = 1; fgets(line, sizeof line, f); ln++) {
        if (!strchr(line, '\n') && !feof(f)) {   // longer than the buffer: the line is left out whole, never split
            for (int ch; (ch = fgetc(f)) != EOF && ch != '\n';) {}
            rt_log("menu: test hook: plan line %d is longer than %d characters; left out", ln, (int)sizeof line - 3);
            continue;
        }
        if (ln == 1 && !memcmp(line, "\xEF\xBB\xBF", 3)) memmove(line, line + 3, strlen(line + 3) + 1);   // UTF-8 BOM
        // a comment: '#' first on the line, or a " # " (a '#' with blanks on both sides), so ids such as ##reset and
        // KEY#cell stay whole
        char *first = line + strspn(line, " \t");
        for (char *h = first; *h; h++) {
            if (*h != '#') continue;
            if (h == first || ((h[-1] == ' ' || h[-1] == '\t') && (!h[1] || strchr(" \t\r\n", h[1])))) {
                *h = 0;
                break;
            }
        }
        size_t len = strcspn(line, "\r\n");
        while (len && (line[len - 1] == ' ' || line[len - 1] == '\t')) len--;
        line[len] = 0;
        char op[24], dir[16];
        int off = 0;
        if (sscanf(line, "%23s %n", op, &off) < 1) continue;
        const char *rest = line + off;
        PlanCmd c = {};
        int v[4];
        if (strlen(rest) >= sizeof c.text) {
            rt_log("menu: test hook: plan line %d: %s takes at most %d characters; left out", ln, op,
                   (int)sizeof c.text - 1);
            continue;
        }
        snprintf(c.text, sizeof c.text, "%s", rest);
        if (!strcmp(op, "step") && *rest) c.op = 's', g_plan.steps++;
        else if (!strcmp(op, "set") && strchr(rest, '=')) {   // KEY=value, spaces around either taken off
            c.op = 'k';
            char key[96], *eq = strchr(c.text, '=');
            size_t kl = (size_t)(eq - c.text);
            while (kl && c.text[kl - 1] == ' ') kl--;
            if (!kl || (kl == 4 && !strncasecmp(c.text, "XCX_", 4))) {
                rt_log("menu: test hook: plan line %d: set has no key; left out", ln);
                continue;
            }
            const char *val = eq + 1;
            while (*val == ' ') val++;
            snprintf(key, sizeof key, "%.*s", (int)kl, c.text);
            char tmp[sizeof c.text];
            snprintf(tmp, sizeof tmp, "%s=%s", key, val);
            snprintf(c.text, sizeof c.text, "%s", tmp);
        } else if (!strcmp(op, "pad") && sscanf(rest, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]) == 4) {
            c.op = 'p';
            for (int i = 0; i < 4; i++) c.ax[i] = (int16_t)(v[i] < -32768 ? -32768 : v[i] > 32767 ? 32767 : v[i]);
        } else if (!strcmp(op, "wobble") && sscanf(rest, "%d %d", &v[0], &v[1]) == 2 && v[0] >= 0 && v[0] <= 3 &&
                   v[1] >= 0 && v[1] <= 32767) {
            c.op = 'w', c.ax[0] = (int16_t)v[0], c.ax[1] = (int16_t)v[1];
        } else if (!strcmp(op, "cal")) c.op = 'c', c.ax[0] = !strcmp(rest, "nowait");
        else if (!strcmp(op, "calwait")) c.op = 'C';
        else if (!strcmp(op, "clear")) c.op = 'l';
        else if (!strcmp(op, "unplug")) c.op = 'u';
        else if (!strcmp(op, "plug")) c.op = 'g';
        else if (!strcmp(op, "world") && plan_secs(rest) >= 0) c.op = 'W';
        else if (!strcmp(op, "scriptdone") && plan_secs(rest) >= 0) c.op = 'S';
        else if (!strcmp(op, "close")) c.op = 'x';
        else if (!strcmp(op, "wait") && atoi(rest) > 0) c.op = 'z';
        else if (!strcmp(op, "probe") && *rest) c.op = 'r';
        else if (!strcmp(op, "shot") && *rest) c.op = 'h';
        else if (!strcmp(op, "hideui") && *rest) c.op = 'Z';
        else if (!strcmp(op, "tab") && *rest) c.op = 'T';
        else if (!strcmp(op, "focus") && *rest) c.op = 'F';
        else if (!strcmp(op, "key") && (!strcmp(rest, "F3") || !strcmp(rest, "F5") || !strcmp(rest, "F6") || !strcmp(rest, "F12")))
            c.op = 'K';
        else if (!strcmp(op, "button") && *rest) c.op = 'B', g_plan.pad_input = 1;
        else if (!strcmp(op, "until") && plan_closed_ok('1', rest)) c.op = '1';
        else if (!strcmp(op, "press") && plan_closed_ok('2', rest)) c.op = '2', g_plan.pad_input = 1;
        else if (!strcmp(op, "skipif") && plan_closed_ok('3', rest)) c.op = '3';
        else if (!strcmp(op, "label") && plan_closed_ok('4', rest)) c.op = '4';
        else if (!strcmp(op, "again") && plan_closed_ok('5', rest)) c.op = '5';
        else if (!strcmp(op, "challenges") && plan_challenge_word(rest) >= 0)
            c.op = 'A', c.ax[0] = (int16_t)plan_challenge_word(rest), g_plan.pad_input = 1;
        else if (!strcmp(op, "padpress") && *rest) c.op = 'P', g_plan.pad_input = 1, g_plan.padpress = 1;
        else if (!strcmp(op, "enter") && !*rest) c.op = 'n', g_plan.pad_input = 1;
        else if (!strcmp(op, "click") && sscanf(rest, "%*s %15s", dir) == 1 && (!strcmp(dir, "left") || !strcmp(dir, "right")))
            c.op = 'q', g_plan.pad_input = 1;
        else if (!strcmp(op, "stay")) { g_plan.stay = 1; continue; }   // no command: a flag for the whole plan
        else if (!strcmp(op, "title") && *rest) { snprintf(g_plan.title, sizeof g_plan.title, "%s", rest); continue; }
        else if (!strcmp(op, "nomenu")) { g_plan.nomenu = 1; continue; }
        else if (!strcmp(op, "runpct") && atoi(rest) >= 0 && atoi(rest) <= 100) { g_plan.runpct = atoi(rest) + 1; continue; }
        else if (!strcmp(op, "boxscale") && atoi(rest) >= 50 && atoi(rest) <= 300) { g_plan.boxscale = atoi(rest); continue; }
        else if (!strcmp(op, "show") && *rest) {
            // show KEY [KEY...]: the box's config line, read live each frame, so a "set" shows at once
            char tmp[256];
            snprintf(tmp, sizeof tmp, "%s", rest);
            for (char *k = strtok(tmp, " "); k; k = strtok(NULL, " ")) {
                if (g_plan.nshow == 8 || strlen(k) >= sizeof g_plan.show[0]) {
                    rt_log("menu: test hook: show %s left out (8 keys of under %d characters)", k,
                           (int)sizeof g_plan.show[0]);
                    continue;
                }
                snprintf(g_plan.show[g_plan.nshow++], sizeof g_plan.show[0], "%s", k);
            }
            continue;
        } else if (!strcmp(op, "count") && sscanf(rest, "%d %d", &v[0], &v[1]) == 2) {
            g_plan.first = v[0], g_plan.total = v[1];
            continue;
        } else if ((c.run = test_plan_find(op))) c.op = 'e';   // a line another file added (test_plan_op)
        else { rt_log("menu: test hook: plan line not understood (line %d): %s", ln, line); continue; }
        if (g_plan.n == PLAN_MAX) {   // only lines that add a command count (stay, title, show... still apply)
            rt_log("menu: test hook: the plan has more than %d command lines; line %d left out", PLAN_MAX, ln);
            continue;
        }
        g_plan.cmd[g_plan.n++] = c;
    }
    fclose(f);
    const char *at = test_key("XCX_MENU_TEST_CAL_AT");
    long long a = at ? atoll(at) : 0;
    g_plan.start = a > 0 ? (uint64_t)a : 600;
    if (g_plan.first < 1 || g_plan.total < g_plan.first + g_plan.steps - 1) g_plan.first = 1, g_plan.total = g_plan.steps;
    rt_log("menu: test hook: plan %s: %d steps, %d lines, from frame %llu", path, g_plan.steps, g_plan.n,
           (unsigned long long)g_plan.start);
}

static bool plan_running(void) { return g_plan.n && !g_plan.done; }
static bool plan_in_step(void) { return g_plan.n && g_plan.step; }
// The menu takes the (fake) pad's input: no plan, a plan that presses buttons itself, or a finished one (which hands
// the menu back, e.g. to a person who plays on after "stay").
static bool plan_takes_pad(void) { return !g_plan.n || g_plan.pad_input || g_plan.done; }

static int plan_num(void) { return g_plan.first + g_plan.step - 1; }

static void plan_step_done(void) {
    if (!g_plan.step) return;
    rt_log("menu: test step %d/%d %s: done: stick_center_l=%s stick_center_r=%s", plan_num(), g_plan.total,
           g_plan.name, cfg_is_set("XCX_STICK_CENTER_L") ? cfg_value("XCX_STICK_CENTER_L") : "none",
           cfg_is_set("XCX_STICK_CENTER_R") ? cfg_value("XCX_STICK_CENTER_R") : "none");
}

static void plan_calibrate(uint64_t frame) {
    g_plan.cals++;
    rt_log("menu: test hook: frame %llu: Calibrate on the Controls tab", (unsigned long long)frame);
    g_tab_request = TAB_CONTROLS;
    g_ctl_want = CTL_PAD;
    if (!g_open.load()) set_open(1);
    // what the Calibrate button does (stick_rows)
    g_cal.state = CAL_WAIT;
    g_cal.start = plat_now_ns();
    g_cal.note_until = 0;
    g_test.cal_running = 1;
}

// The plan's "button" names (Switch names, as XCX_INPUT_SCRIPT has them); -1 unknown.
static int plan_button_bit(const char *name) {
    static const struct { const char *name; int bit; } names[] = {
        {"A", B_A}, {"B", B_B}, {"X", B_X}, {"Y", B_Y}, {"LCLICK", B_STICK_L}, {"RCLICK", B_STICK_R}, {"L", B_L},
        {"R", B_R}, {"ZL", B_ZL}, {"ZR", B_ZR}, {"PLUS", B_PLUS}, {"MINUS", B_MINUS}, {"LEFT", B_LEFT}, {"UP", B_UP},
        {"RIGHT", B_RIGHT}, {"DOWN", B_DOWN}, {"SCREENSHOT", B_SCREENSHOT},
    };
    for (const auto &n : names) if (!strcasecmp(n.name, name)) return n.bit;
    return -1;
}

// A Switch button down on the fake pad until frame `up`.
static int plan_hold(int bit, uint64_t up) {
    if (!input_fake_pad_button(bit, 1)) return 0;
    g_plan.btn_bit = bit;
    g_plan.btn_up = up;
    return 1;
}

// A line's press of this button waits for a fight's button challenge. With our menu open it goes there, and does not wait.
static int plan_keeps(int bit) { return plan_challenge_keeps(bit) && !g_open.load(); }

// padpress <label>[ @n]: the way a player with a controller presses a button of our menu. The item shown as <label>
// (the n-th from the top when several are, e.g. a Turn off per mod row) is found among the last frame's items; the
// D-pad on the fake pad moves the cursor towards it, one tap at a time (along the axis it is further off, the other
// one when the cursor stops moving), and once the cursor is on it, A. 1 when done (pressed, not found in 40 s, or 200
// taps without reaching it, each logged); 0 to come back.
static int plan_padpress(uint64_t frame, const char *text) {
    char want[160];
    int nth = 1;
    snprintf(want, sizeof want, "%s", text);
    char *at = strrchr(want, '@');   // " @<digits>" at the end only: a label may hold an @
    if (at && at > want && at[-1] == ' ' && at[1] && strspn(at + 1, "0123456789") == strlen(at + 1))
        nth = atoi(at + 1), at[-1] = 0;
    ImGuiContext *g = ImGui::GetCurrentContext();
    // pressed already: the button may have closed the menu itself (Continue does)
    if (g_plan.pp_phase != 2 && !g_open.load()) {   // the items of the last open frame are stale, and an A would
        rt_log("menu: test padpress %s: not pressed: the menu is closed", text);   // reach the game
        g_plan.pp_phase = 0;
        return 1;
    }
    if (g_plan.pp_phase == 0) {
        g_plan.pp_phase = 1, g_plan.pp_taps = 0, g_plan.pp_same = 0, g_plan.pp_dir = -1, g_plan.pp_last_nav = 0;
        g_plan.pp_start = frame;
    }
    if (g_plan.pp_phase == 2) {
        rt_log("menu: test padpress %s: pressed (A on the fake pad) after %d D-pad taps", text, g_plan.pp_taps);
        g_plan.pp_phase = 0;
        g_plan.resume = frame + 10;
        return 1;
    }
    const SeenItem *t = g ? seen_find(want, nth) : NULL;
    if (!t && g && g_plan.pp_taps < 200 && frame - g_plan.pp_start > 20) {
        // not drawn yet (scrolled out of view: ImGui labels only what it draws): the cursor goes on down the page as a
        // player's would, which scrolls it; at the bottom (the cursor stops moving), back up
        ImGuiID nav = g->NavId;
        g_plan.pp_same = nav && nav == g_plan.pp_last_nav ? g_plan.pp_same + 1 : 0;
        if (g_plan.pp_same >= 3) g_plan.pp_dir = g_plan.pp_dir == B_UP ? B_DOWN : B_UP, g_plan.pp_same = 0;
        int dir = g_plan.pp_dir == B_UP ? B_UP : B_DOWN;
        g_plan.pp_last_nav = nav;
        if (plan_hold(dir, frame + 3)) {
            g_plan.pp_taps++, g_plan.pp_dir = dir;
            g_plan.resume = frame + 9;
            return 0;
        }
    }
    if (!t) {
        if (g_plan.pp_taps >= 200 || frame - g_plan.pp_start > 2400) {
            rt_log("menu: test padpress %s: not found (no item shown with that label); shown:", text);
            const int last = g_seen_cur ^ 1;
            char line[512] = "";
            for (int i = 0, k = 0; i < g_nseen[last] && k < 120; i++) {
                char shown[96];
                seen_shown(g_seen[last][i].label, shown, sizeof shown);
                if (!shown[0]) continue;
                k++;
                if (strlen(line) + strlen(shown) + 4 > sizeof line) { rt_log("menu: test padpress   %s", line); line[0] = 0; }
                snprintf(line + strlen(line), sizeof line - strlen(line), "%s'%s'", line[0] ? ", " : "", shown);
            }
            if (line[0]) rt_log("menu: test padpress   %s", line);
            g_plan.pp_phase = 0;
            return 1;
        }
        g_plan.resume = frame + 5;
        return 0;
    }
    ImGuiID nav = g->NavId;
    if (nav == t->id) {
        if (!plan_hold(B_A, frame + 4)) {
            rt_log("menu: test padpress %s: no fake pad (XCX_FAKE_PAD=1)", text);
            g_plan.pp_phase = 0;
            return 1;
        }
        if (g->NavCursorVisible) g_plan.pp_phase = 2;   // with the cursor hidden, the first A only shows it
        g_plan.resume = frame + 12;
        return 0;
    }
    if (g_plan.pp_taps >= 200) {
        const SeenItem *n = seen_by_id(nav);
        rt_log("menu: test padpress %s: not reached in 200 D-pad taps (the cursor is on '%s')", text, n ? n->label : "?");
        g_plan.pp_phase = 0;
        return 1;
    }
    const SeenItem *n = nav ? seen_by_id(nav) : NULL;
    int dir = B_DOWN;   // no cursor yet: the first tap shows it
    if (n && g->NavCursorVisible) {
        g_plan.pp_same = nav == g_plan.pp_last_nav ? g_plan.pp_same + 1 : 0;
        ImVec2 a = n->bb.GetCenter(), b = t->bb.GetCenter();
        float dy = b.y - a.y, dx = b.x - a.x;
        int vertical = fabsf(dy) > (n->bb.GetHeight() + t->bb.GetHeight()) * 0.25f;
        if (g_plan.pp_same >= 2 && g_plan.pp_same % 4 >= 2) vertical = !vertical;   // stuck that way: try the other axis
        dir = vertical ? (dy > 0 ? B_DOWN : B_UP) : (dx > 0 ? B_RIGHT : B_LEFT);
    }
    g_plan.pp_last_nav = nav;
    if (!plan_hold(dir, frame + 3)) {
        rt_log("menu: test padpress %s: no fake pad (XCX_FAKE_PAD=1)", text);
        g_plan.pp_phase = 0;
        return 1;
    }
    g_plan.pp_taps++, g_plan.pp_dir = dir;
    g_plan.resume = frame + 9;
    return 0;
}

// Once per presented frame, behind TEST_HOOKS_ON(): runs the plan's lines until one has to wait (a new step's box,
// the pad settling, a calibration and its write to xcx.ini, the world, a wait, a picture).
// A step line: the step before it done (unless done is 0: already logged), the box and the log on the new one, and the
// menu open on it (unless nomenu); the plan goes on 15 frames later, so the box shows the new step before anything
// changes (it stays up all step)
static void plan_step_begin(const char *text, uint64_t frame, int done = 1) {
    if (done) plan_step_done();
    g_plan.step++;
    g_plan.cals = 0;
    int nl = (int)strcspn(text, " ");
    snprintf(g_plan.name, sizeof g_plan.name, "%.*s", nl, text);
    for (char *p = g_plan.name; *p; p++) if (strchr("/\\:*?\"<>|", *p)) *p = '_';   // the pictures' file names
    snprintf(g_plan.what, sizeof g_plan.what, "%s", text[nl] ? text + nl + 1 : "");
    rt_log("menu: test step %d/%d %s: %s", plan_num(), g_plan.total, g_plan.name, g_plan.what);
    if (!g_plan.nomenu) {
        g_tab_request = TAB_CONTROLS;   // the step box and the stick rows from its start
        g_ctl_want = CTL_PAD;
        if (!g_open.load()) set_open(1);
    }
    g_plan.resume = frame + 15;
}

static void plan_frame(uint64_t frame) {
    if (!plan_running()) return;
    // also in the frame that lets go of it: a B let go and pressed at once would be one long press to the game
    const int b_held = g_plan.btn_up && (g_plan.btn_bit == B_B || g_plan.btn_bit2 == B_B + 1);
    if (g_plan.btn_up && frame >= g_plan.btn_up) {   // button / padpress: let go of the fake pad button
        static int logged;
        if (logged < 12) {   // the first few: what the game read while it was held (the whole path, for a broken one)
            uint64_t b = 0;
            int32_t lx, ly;
            int have = input_pad_read(&b, &lx, &ly, nullptr);
            ImGuiContext *ctx = ImGui::GetCurrentContext();
            rt_log("menu: test hook: fake pad button %d held: pad %d reads buttons 0x%llx; cursor 0x%08x%s", g_plan.btn_bit,
                   have, (unsigned long long)b, ctx ? ctx->NavId : 0, ctx && ctx->NavCursorVisible ? " (shown)" : "");
            logged++;
        }
        input_fake_pad_button(g_plan.btn_bit, 0);
        if (g_plan.btn_bit2) input_fake_pad_button(g_plan.btn_bit2 - 1, 0), g_plan.btn_bit2 = 0;
        g_plan.btn_up = 0;
    }
    plan_challenge_frame(frame, g_open.load() ? "our menu is open" : b_held ? "a line holds B" : NULL);
    if (g_plan.padpress)   // the items padpress finds; set from the plan's first frame, so the look-up has a whole frame
        if (ImGuiContext *ctx = ImGui::GetCurrentContext()) ctx->TestEngineHookItems = true;
    if (frame < g_plan.start || frame < g_plan.resume || g_text.load() || g_plan.shot_label[0]) return;
    if (g_plan.block) {   // a calibration (or a Clear) the plan waits for, and its write to xcx.ini
        if (!g_plan.wait_ns) g_plan.wait_ns = plat_now_ns();
        bool stuck = plat_now_ns() - g_plan.wait_ns > PLAN_WAIT_NS;
        if ((g_test.cal_running || g_test.cal_shot || g_save_pending) && !stuck) return;
        if (stuck) rt_log("menu: test hook: plan stuck at line %d: no calibration or settings write ended in %d s; going on",
                          g_plan.pc, (int)(PLAN_WAIT_NS / 1000000000ull));
        g_plan.block = 0, g_plan.wait_ns = 0;
    }
    while (g_plan.pc < g_plan.n) {
        const PlanCmd &c = g_plan.cmd[g_plan.pc++];
        switch (c.op) {
        case 's': {
            plan_step_begin(c.text, frame);
            return;
        }
        case 'k': {
            const char *eq = strchr(c.text, '=');
            char key[104], bare[104];   // the parse keeps keys up to 95 characters (plan_parse), XCX_ added here
            snprintf(key, sizeof key, "%s%.*s", strncmp(c.text, "XCX_", 4) ? "XCX_" : "", (int)(eq - c.text), c.text);
            for (char *p = key; *p; p++) *p = (char)toupper((unsigned char)*p);
            snprintf(bare, sizeof bare, "%s", key + 4);   // cfg_reset takes keys without XCX_
            if (!strcmp(eq + 1, "-")) {
                const char *k = bare;
                if (cfg_is_set(key)) cfg_reset(&k, 1);
            } else {
                cfg_set(key, eq + 1);
            }
            rt_log("menu: test step %d/%d: %s=%s", plan_num(), g_plan.total, key, eq + 1);
            break;
        }
        case 'p': case 'w': case 'u': case 'g':
            if (!input_fake_pad_on()) {
                rt_log("menu: test hook: plan line %d: no fake pad (XCX_FAKE_PAD=1 failed or is not set): nothing moved",
                       g_plan.pc);
                break;
            }
            if (c.op == 'g') {   // plugged back in: the pad is opened at the next rescan; the plan goes on once it reads
                uint64_t now = plat_now_ns();
                if (!g_plan.wait_ns) g_plan.wait_ns = now, input_fake_pad_plug(1);
                uint64_t b = 0;
                int32_t lx, ly;
                if (!input_pad_read(&b, &lx, &ly, nullptr) && now - g_plan.wait_ns < PLAN_WAIT_NS) { g_plan.pc--; return; }
                if (now - g_plan.wait_ns >= PLAN_WAIT_NS) rt_log("menu: test hook: plug: no pad read in %d s; going on",
                                                                 (int)(PLAN_WAIT_NS / 1000000000ull));
                g_plan.wait_ns = 0;
                break;
            }
            if (c.op == 'p') input_fake_pad_set(c.ax);
            else if (c.op == 'w') input_fake_pad_wobble(c.ax[0], c.ax[1]);
            else input_fake_pad_plug(0);
            g_plan.resume = frame + 2;   // fake_apply sets it in the next read (pad_physical); 2 frames is plenty
            return;
        case 'c':
            plan_calibrate(frame);
            if (!c.ax[0]) g_plan.block = 1;
            return;
        case 'C':
            g_plan.block = 1;
            return;
        case 'l': {   // what the Clear stick calibration button does (stick_rows)
            static const char *const keys[] = {"STICK_CENTER_L", "STICK_CENTER_R"};
            rt_log("menu: test hook: frame %llu: Clear stick calibration", (unsigned long long)frame);
            cfg_reset(keys, 2);
            opt_save_soon();
            g_save_pending = 1;
            g_plan.block = 1;
            return;
        }
        case 'W': {   // world <s>: <s> seconds after the save started loading (test_world_loaded)
            uint64_t now = plat_now_ns();
            if (!g_plan.wait_ns) g_plan.wait_ns = now;
            if (!test_world_loaded()) {
                if (now - g_plan.wait_ns < PLAN_LOAD_NS) { g_plan.pc--; return; }
                rt_log("menu: test hook: plan line %d: no save started loading in %d s; going on", g_plan.pc,
                       (int)(PLAN_LOAD_NS / 1000000000ull));
                g_plan.wait_ns = 0;
                break;
            }
            if (!g_plan.world_ns) g_plan.world_ns = now;
            if (now - g_plan.world_ns < (uint64_t)(plan_secs(c.text) * 1e9)) { g_plan.pc--; return; }
            rt_log("menu: test hook: frame %llu: in the world %s s", (unsigned long long)frame, c.text);
            g_plan.wait_ns = 0;
            break;
        }
        case 'S': {
            uint64_t now = plat_now_ns();
            if (!g_plan.wait_ns) g_plan.wait_ns = now;
            if (!input_script_done()) {
                if (now - g_plan.wait_ns < PLAN_LOAD_NS) { g_plan.pc--; return; }
                rt_log("menu: test hook: plan line %d: the input script did not end in %d s; going on", g_plan.pc,
                       (int)(PLAN_LOAD_NS / 1000000000ull));
                g_plan.wait_ns = 0;
                break;
            }
            if (!g_plan.script_ns) g_plan.script_ns = now;
            if (now - g_plan.script_ns < (uint64_t)(plan_secs(c.text) * 1e9)) { g_plan.pc--; return; }
            rt_log("menu: test hook: frame %llu: input script done %s s ago", (unsigned long long)frame, c.text);
            g_plan.wait_ns = 0;
            break;
        }
        case 'x':
            if (g_open.load()) set_open(0);
            g_plan.resume = frame + 2;
            return;
        case 'z':
            g_plan.resume = frame + (uint64_t)atoi(c.text);
            return;
        case 'r': {
            int16_t raw[4];
            int32_t sh[4];
            int ok = input_pad_sticks(raw, sh);
            rt_log("menu: test probe %s: pad %d raw %d,%d,%d,%d shaped %d,%d,%d,%d", c.text, ok, raw[0], raw[1], raw[2],
                   raw[3], sh[0], sh[1], sh[2], sh[3]);
            break;
        }
        case 'h':   // the label is part of a file name: characters no file system takes become _
            snprintf(g_plan.shot_label, sizeof g_plan.shot_label, "%s", c.text);
            for (char *p = g_plan.shot_label; *p; p++) if (strchr("/\\:*?\"<>| ", *p)) *p = '_';
            if (int &went = g_plan.cmd[g_plan.pc - 1].went; ++went > 1) {   // again came back: not over its first picture
                char pass[16];
                const size_t n = (size_t)snprintf(pass, sizeof pass, "-%d", went), room = sizeof g_plan.shot_label - 1 - n;
                const size_t at = strlen(g_plan.shot_label);
                memcpy(g_plan.shot_label + (at < room ? at : room), pass, n + 1);
            }
            return;
        case 'Z':   // hideui on|off: from the frames recorded after this one, so the plan waits for them (a "shot"
                    // right after would show the frame already drawn)
            test_hooks_set_hide_ui(!strcmp(c.text, "on"));
            g_plan.resume = frame + 3;
            return;
        case 'e': {   // a line another file handles: 0 go on, n > 0 go on in n frames, < 0 this line again next frame
            int r = c.run(c.text, frame);
            if (r == 0) break;
            if (r < 0) g_plan.pc--;
            else g_plan.resume = frame + (uint64_t)r;
            return;
        }
        case '1':     // until <cond> <frames>
        case '2': {   // press <BUTTON> <every> <cond> <frames>
            char cond[160] = "", nm[32] = "";
            int every = 45, limit = 600;
            if (c.op == '1') sscanf(c.text, "%159s %d", cond, &limit);
            else sscanf(c.text, "%31s %d %159s %d", nm, &every, cond, &limit);
            if (!g_plan.cl_start) {
                g_plan.cl_start = frame, g_plan.cl_held = 0, g_plan.cl_next = frame, g_plan.cl_presses = 0,
                g_plan.cl_end = 0, g_plan.cl_nopad = 0, g_plan.cl_waits = 0;
                plan_log_arm(cond);   // log: terms see the lines written from here on
            }
            uint64_t took = g_plan.cl_end ? g_plan.cl_took : frame - g_plan.cl_start;
            int met = g_plan.cl_end ? g_plan.cl_end == 1 : plan_cond(cond, frame);
            const int keeps = c.op == '2' && plan_keeps(plan_button_bit(nm));
            g_plan.cl_waits += keeps;   // a press line gets those frames back
            if (g_plan.cl_end || met || took >= (uint64_t)limit + (uint64_t)g_plan.cl_waits) {
                if (!g_plan.cl_end) {
                    g_plan.cl_end = met ? 1 : 2, g_plan.cl_took = took;
                    plan_log_disarm();   // before this line's own result is logged, so that cannot match
                }
                if (g_plan.btn_up) {   // a press still held: let go of it first (the release at the top of this)
                    g_plan.pc--;
                    g_plan.resume = frame + 1;
                    return;
                }
                if (c.op == '1')
                    rt_log("menu: test until %s: %s after %llu frames", cond, met ? "met" : "timed out", (unsigned long long)took);
                else
                    rt_log("menu: test press %s every %d until %s: %s after %llu frames, %d presses", nm, every, cond,
                           met ? "met" : "timed out", (unsigned long long)took, g_plan.cl_presses);
                g_plan.cl_start = 0;
                g_plan.resume = frame + 1;
                return;
            }
            // no press while the condition holds and only waits out its /n frames: a press then would reopen the
            // talk that just closed (press A 45 event==0/30)
            if (c.op == '2' && !keeps && frame >= g_plan.cl_next && !g_plan.btn_up && !g_plan.cl_held) {   // as plan_cond has just seen it
                int bit = plan_button_bit(nm);
                if (bit >= 0 && plan_hold(bit, frame + 6)) g_plan.cl_presses++;
                else if (!g_plan.cl_nopad++) rt_log("menu: test press %s: no fake pad button gives it", nm);
                g_plan.cl_next = frame + (uint64_t)(every > 8 ? every : 8);
            }
            g_plan.pc--;   // this line again next frame
            g_plan.resume = frame + 1;
            return;
        }
        case '3': {   // skipif <cond> <label>: forward to the line after "label <label>"
            char cond[160] = "", lab[64] = "";
            sscanf(c.text, "%159s %63s", cond, lab);
            if (plan_cond_now(cond)) {
                int to = -1;
                for (int i = g_plan.pc; i < g_plan.n && to < 0; i++)
                    if (g_plan.cmd[i].op == '4' && !strcmp(g_plan.cmd[i].text, lab)) to = i + 1;
                rt_log("menu: test skipif %s: holds, %s", cond, to >= 0 ? "skipped to its label" : "no such label ahead");
                if (to >= 0) {
                    // steps passed over still count, so the box stays numbered; the last one is the step now
                    int last = -1;
                    for (int i = g_plan.pc; i < to && last < 0; i++)
                        if (g_plan.cmd[i].op == 's') last = i;
                    if (last >= 0) plan_step_done();   // the step the skipif is in, under its own number
                    last = -1;
                    for (int i = g_plan.pc; i < to; i++)
                        if (g_plan.cmd[i].op == 's') {
                            if (last >= 0) g_plan.step++;
                            last = i;
                        }
                    g_plan.pc = to;
                    if (last >= 0) {   // as the step line would: the box on it first
                        plan_step_begin(g_plan.cmd[last].text, frame, 0);
                        return;
                    }
                }
            }
            break;
        }
        case '4':
            break;
        case '5': {   // again <cond> <label> [<times>]: back to the line after the nearest "label <label>" above
            const char *why;
            const int to = plan_again([](int i) { PlanCmd &l = g_plan.cmd[i]; return PlanLine{l.op, l.text, &l.went}; },
                                      g_plan.pc - 1, &why);
            if (to < 0) {
                rt_log("menu: test again %s: %s, after %d times", c.text, why, c.went);
                break;
            }
            rt_log("menu: test again %s: pass %d", c.text, ++g_plan.pass);
            g_plan.pc = to;
            g_plan.resume = frame + 1;   // a pass takes a frame at least, so a loop of nothing can't hang the game
            return;
        }
        case 'A':   // challenges perfect|good|miss|off
            plan_challenge_set(c.ax[0]);
            break;
        case 'n': {   // enter: ImGui takes the press and the release in two frames
            bool ok = g_open.load() && ImGui::GetCurrentContext();   // else the press would wait for the next opening
            if (ok) {
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
                ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
            }
            rt_log("menu: test step %d/%d: enter: %s", plan_num(), g_plan.total, ok ? "pressed" : "the menu is not open");
            g_plan.resume = frame + 4;
            return;
        }
        case 'B': {   // button <NAME>[+<NAME2>] [frames]: Switch button(s) pressed on the fake pad (default 6 frames);
                      // with +, the second is held together with the first (R+UP: the camera zoom)
            char nm[32] = "", nm2[16] = "";
            int hold = 6;
            sscanf(c.text, "%31s %d", nm, &hold);
            if (hold < 1) hold = 1;
            if (char *plus = strchr(nm, '+')) { snprintf(nm2, sizeof nm2, "%s", plus + 1); *plus = 0; }
            int bit = plan_button_bit(nm), bit2 = nm2[0] ? plan_button_bit(nm2) : -1;
            if ((bit >= 0 && plan_keeps(bit)) || (bit2 >= 0 && plan_keeps(bit2))) {
                g_plan.pc--;
                g_plan.resume = frame + 1;
                return;
            }
            int ok = bit >= 0 && (!nm2[0] || bit2 >= 0) && plan_hold(bit, frame + (uint64_t)hold);
            if (ok && bit2 >= 0) ok = input_fake_pad_button(bit2, 1), g_plan.btn_bit2 = bit2 + 1;
            rt_log("menu: test step %d/%d: button %s: %s", plan_num(), g_plan.total, nm,
                   ok ? "pressed on the fake pad" : bit < 0 ? "not a button name" : "no fake pad button gives it");
            g_plan.resume = frame + (uint64_t)hold + 4;
            return;
        }
        case 'P':   // padpress <label>[ @n]
            if (!plan_padpress(frame, c.text)) g_plan.pc--;
            return;
        case 'q': {   // click <XCX_KEY> left|right
            char key[64], dir[16] = "";
            sscanf(c.text, "%63s %15s", key, dir);
            if (g_plan.ck_phase == 0) {
                if (!opt_row_arrow(key, strcmp(dir, "left") ? 1 : -1, &g_plan.ck_x, &g_plan.ck_y)) {
                    rt_log("menu: test click %s %s: the row's arrows are not drawn", key, dir);
                    g_plan.resume = frame + 2;
                    return;
                }
                g_plan.ck_phase = 1;   // menu_overlay_frame's input step takes it from here
            }
            if (g_plan.ck_phase < 4) {
                g_plan.pc--;
                return;
            }
            g_plan.ck_phase = 0;
            rt_log("menu: test click %s %s: at %.1f %.1f", key, dir, g_plan.ck_x, g_plan.ck_y);
            g_plan.resume = frame + 4;   // the row draws its new value before the next line
            return;
        }
        case 'K':   // key F3|F5|F6|F12: as the window layers hand the key over; F12 stands for the Screenshot binding
            menu_hotkey(c.text[1] == '1' ? MENU_KEY_SHOT : c.text[1] == '3' ? MENU_KEY_CHEATS : c.text[1] == '5' ? MENU_KEY_WINDOW : MENU_KEY_PRESENT);
            break;
        case 'F': {   // focus <XCX_KEY>: the cursor on that row, scrolled into view (its description shows). The open tab
                      // first; a row it doesn't have is looked for on the next tabs in turn, so a plan written before a
                      // row moved to another tab still finds it
            const int tried = g_plan.ftries;
            const int r = focus_row_step(c.text, &g_plan.ftries, &g_plan.fstart);
            if (r > 0) {   // drawn: the row has the cursor
                if (tried > 1)
                    rt_log("menu: test step %d/%d: focus %s: found on the %s tab", plan_num(), g_plan.total, c.text,
                           kTabIds[g_tab]);
                return;
            }
            if (r < 0) {
                rt_log("menu: test step %d/%d: focus %s: no tab has that row", plan_num(), g_plan.total, c.text);
                return;
            }
            g_plan.resume = frame + 10;
            g_plan.pc--;   // back here to see whether the row was drawn
            return;
        }
        case 'T':
            if (!strcmp(c.text, "off")) {
                if (g_open.load()) set_open(0);
            } else {
                int want = -1;
                for (int k = 0; k < TAB_COUNT; k++) if (!strcmp(c.text, kTabIds[k])) want = k;
                if (want < 0) rt_log("menu: test hook: tab %s: no such tab; Controls instead", c.text);
                g_tab_request = want < 0 ? TAB_CONTROLS : want;
                g_ctl_want = g_tab_request == TAB_CONTROLS ? CTL_HOME : -1;   // as a player coming to the tab sees it
                if (!g_open.load()) set_open(1);
            }
            g_plan.resume = frame + 10;
            return;
        }
    }
    plan_step_done();
    plan_challenge_end();
    g_plan.done = 1;
    if (ImGuiContext *ctx = ImGui::GetCurrentContext()) ctx->TestEngineHookItems = false;   // also with "stay"
    opt_save_soon();   // the plan's last settings go to XCX_INI before the game quits (held without it: cfg.h)
    g_save_pending = 1;
}

// The plan's step at the top left, over everything: "<title> <i>/<n>: <name>", what it checks, and the live values of
// the plan's "show" settings (the config under test). Hidden with the game's UI (hideui, XCX_HIDE_UI).
static void plan_draw(float scale) {
    if (!plan_in_step() || test_hooks_hide_ui_on()) return;
    char b[640];
    const char *phase = g_test.cal_running ? " - calibrating" : g_plan.done ? " - done" : "";
    char pct[48] = "";
    if (g_plan.runpct) snprintf(pct, sizeof pct, " (run %d%% done at its start)", g_plan.runpct - 1);
    int o = snprintf(b, sizeof b, "%s %d/%d%s: %s%s\n%s", g_plan.title[0] ? g_plan.title : "Test", plan_num(),
                     g_plan.total, pct, g_plan.name, phase, g_plan.what);
    for (int i = 0; i < g_plan.nshow && o > 0 && o < (int)sizeof b - 1; i++) {
        char key[48];
        snprintf(key, sizeof key, "XCX_%s", g_plan.show[i]);
        for (char *c = key; *c; c++) *c = (char)toupper((unsigned char)*c);
        // a key without a settings row (a test-only key) shows its raw value, or "-" when unset
        const char *v = cfg_meta(key) ? cfg_value(key) : cfg_get(key);
        o += snprintf(b + o, sizeof b - o, "%s%s=%s", i ? "  " : "\nconfig: ", g_plan.show[i], v && *v ? v : "-");
    }
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    float bs = g_plan.boxscale ? g_plan.boxscale / 100.0f : 1.0f;
    float fs = ImGui::GetFontSize() * 0.8f * bs, pad = 6 * scale * bs;
    ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, b);
    ImVec2 p(12 * scale, 12 * scale);
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + pad * 2, p.y + sz.y + pad * 2), IM_COL32(0, 0, 0, 170), 4 * scale);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + pad, p.y + pad), IM_COL32(140, 220, 255, 240), b);
}

// The plan's pictures, after the frame's layout: a calibration's result (menu-cal-<step>-<name>-<n>.png) and the
// "shot" line's (menu-shot-<step>-<name>-<label>.png), into XCX_MENU_TEST_DIR. Then the quit once it ended and
// xcx.ini is written.
static void plan_after_frame(bool open, const char **shot) {
    const char *dir = cfg_get("XCX_MENU_TEST_DIR");
    if (!dir || !*dir) dir = ".";
    if (g_test.cal_shot && !*shot && open && !g_cal.state) {
        g_test.cal_shot = 0;
        static char path[512];
        snprintf(path, sizeof path, "%s/menu-cal-%d-%s-%d.png", dir, plan_num(), g_plan.name, g_plan.cals);
        *shot = path;
    }
    if (g_plan.shot_label[0] && !*shot) {
        static char path[512];
        snprintf(path, sizeof path, "%s/menu-shot-%d-%s-%s.png", dir, plan_num(), g_plan.name, g_plan.shot_label);
        *shot = path;
        g_plan.shot_label[0] = 0;
    }
    static bool quit;
    if (g_plan.done && !g_plan.stay && !g_save_pending && !quit) {
        if (cfg_saves_held()) rt_log("menu: test hook: the plan ended; no XCX_INI, so no settings file was written; "
                                     "the game quits");
        else if (cfg_last_save_ok()) rt_log("menu: test hook: the plan ended and XCX_INI was written; the game quits");
        else rt_log("menu: test hook: the plan ended, but XCX_INI could not be written; the game quits");
        quit = true;
        test_hooks_request_quit();
    }
}

// ---- The Feats screen (feats.c feats_screen_up): opened from the game menu's Intel > Feats row, full screen over the
// game in the look of the game's own menu pages:
// a navy backdrop with faint rings, the breadcrumb "Intel / Feats" over a rule that kinks up at its right end, a wall of
// records, three to a row, with the game's cursor as a ring around one, the detail window of the card under the cursor on
// the right with the total of tiers earned under it, the foot rule and the Back hint. It is a record book: the number is the largest thing on a
// card and in the window, the tiers are small beside it. Each feature's feats are a section of the wall under its heading
// (none over a lone one), and a section of many like feats has cards of one line (feats_compact); a wall longer than the screen scrolls with the cursor, a thin bar at its right. Sizes are pixels of a 1280 x 720
// picture (1080p x 2/3). The game's input is blocked meanwhile (input_screen); the screen reads the pad and the keyboard
// itself: the D-pad, the left stick and the arrow keys move the cursor, B (and Esc, ui/menu_win.cpp) fades it out and closes it.
static const int kFeatTierCol[5][3] = {{42, 48, 60}, {70, 168, 233}, {172, 151, 42}, {218, 92, 227}, {225, 120, 72}};
static struct {
    int up, sel = -1;
    uint64_t prev, opened_ns, held_ns;   // buttons of the last frame; when it opened; when the held direction began
    uint64_t closing_ns;                 // when Back or Esc began the fade out, 0 while open (the input waits for its end)
    int held_dir;                        // the direction held (B_LEFT..B_DOWN bit), -1 none
    int repeats;
    int keep_new = -1;                   // the card just seen: it keeps its NEW mark until the cursor leaves it
    float scroll;                        // how far the wall is scrolled, and the last frame that moved it
    uint64_t scroll_ns;
} g_fs;

// The wall as it is laid out now: y from its top, in pixels of the 720-line picture. Rows of at most three, a section's
// heading over its first.
static struct {
    int n, rows, heads;
    struct { int feat, row, col; float y; } c[FEATS_MAX];
    struct { int first, n; float top, y, h; } row[FEATS_MAX];   // top: what scrolls into view with it (the heading too)
    struct { const FeatGroup *group; float y; int n, done; bool compact; } head[FEAT_GROUPS_MAX];   // done: with a record
    float h;
} g_wall;
static const float kWallTop = 42, kWallH = 632, kCardW = 270, kCardH = 190, kCardGap = 12, kHeadH = 28;
static const float kSlimH = 44, kSlimGap = 8;   // a compact section's cards

static void feats_wall_layout(void) {
    int ids[FEATS_MAX];
    const int n = feats_wall(ids, FEATS_MAX);
    const FeatGroup *g = NULL;
    float y = 0, h = kCardH, gap = kCardGap;
    g_wall.n = n, g_wall.rows = g_wall.heads = 0;
    for (int i = 0; i < n; i++) {
        const Feat *fe = feats_get(ids[i]);
        const bool section = fe->group != g;
        if (section || g_wall.row[g_wall.rows - 1].n == 3) {
            if (i) y += h + (section ? kCardGap + 2 : gap);
            const float top = y;
            if (section) {
                int all = 0, done = 0;
                for (int k = i; k < n && feats_get(ids[k])->group == fe->group; k++) all++, done += feats_get(ids[k])->value != 0;
                const bool slim = feats_compact(fe->group, all);
                h = slim ? kSlimH : kCardH, gap = slim ? kSlimGap : kCardGap;
                if (g_wall.heads < FEAT_GROUPS_MAX) {
                    auto &hd = g_wall.head[g_wall.heads++];
                    hd.group = fe->group, hd.y = y, hd.n = all, hd.done = done, hd.compact = slim;
                    y += kHeadH;
                }
            }
            g = fe->group;
            g_wall.row[g_wall.rows].first = i, g_wall.row[g_wall.rows].n = 0;
            g_wall.row[g_wall.rows].top = section ? top : y - 8, g_wall.row[g_wall.rows].h = h, g_wall.row[g_wall.rows++].y = y;
        }
        g_wall.c[i].feat = ids[i], g_wall.c[i].row = g_wall.rows - 1, g_wall.c[i].col = g_wall.row[g_wall.rows - 1].n++;
        g_wall.c[i].y = y;
    }
    g_wall.h = n ? y + h : 0;
}
// Where feat i is on the wall; -1 when it isn't (its feature is off).
static int feats_wall_at(int i) {
    for (int k = 0; k < g_wall.n; k++)
        if (g_wall.c[k].feat == i) return k;
    return -1;
}

// The screen's texts in the language it draws in: the menu's (menu_lang, as the feat notice).
static const char *g_fs_lang = "en";
static const char *ftext(int id) { return feats_text_in(&feats_texts, id, g_fs_lang); }

// A whole number with a comma between thousands: "1,000".
static void feats_group(uint32_t v, char *out, size_t n) {
    char d[16];
    snprintf(d, sizeof d, "%u", v);
    size_t len = strlen(d), o = 0;
    for (size_t i = 0; i < len && o + 2 < n; i++) {
        if (i && (len - i) % 3 == 0) out[o++] = ',';
        out[o++] = d[i];
    }
    out[o] = 0;
}

// A feat's amount on the screen and its notice: the number, and its unit apart (a distance in km: one decimal
// under 100, left out when it is 0, so a tier earned at 50,003 m reads 50 km as its goal does; the rest have none).
static void feats_amount(const FeatDef *def, uint32_t v, char *num, size_t n, const char **unit, const char *lang) {
    *unit = NULL;
    if (!def->distance) return feats_group(v, num, n);
    *unit = feats_text_in(&feats_texts, FEATS_T_KM, lang);
    const uint32_t tenths = v / 100;   // tenths of a km
    if (tenths < 1000 && tenths % 10) snprintf(num, n, "%u.%u", tenths / 10, tenths % 10);
    else feats_group(tenths / 10, num, n);
}

// A date as the language writes it: 12/09/2026, 2026/12/09.
static void feats_date(uint32_t at, char *out, size_t n, const char *lang) {
    time_t tt = (time_t)at;
    const struct tm *tp = localtime(&tt);   // the present thread alone asks
    if (!tp) return (void)snprintf(out, n, "-");
    const struct tm tmv = *tp;
    if (!strcmp(lang, "zh-Hans")) snprintf(out, n, "%04d/%02d/%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    else snprintf(out, n, "%02d/%02d/%04d", tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_year + 1900);
}

// A convex shape filled as a fan of triangles with a color per vertex (col(p) at the center c and along the edges):
// the starfield's glow inside a hexagon, with no clip rectangle to leak past the cut corners.
template <class F> static void feats_fan(ImDrawList *dl, const ImVec2 *poly, int n, ImVec2 c, F col) {
    const int sub = 6, rim = n * sub;
    dl->PrimReserve(rim * 3, rim + 1);
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    const unsigned base = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, col(c));
    for (int i = 0; i < n; i++) {
        const ImVec2 a = poly[i], b = poly[(i + 1) % n];
        for (int s = 0; s < sub; s++) {
            const float t = s / (float)sub;
            const ImVec2 p(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
            dl->PrimWriteVtx(p, uv, col(p));
        }
    }
    for (int i = 0; i < rim; i++) {
        dl->PrimWriteIdx((ImDrawIdx)base);
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i));
        dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % rim));
    }
}

// A feat's notice (feats.c), 5 s after a tier is earned: a card at the left in our notice look
// (flush left, slanted right end, the kind label at the top right in its color), sliding in. The
// record comes first, in the game's numerals; the feat's name and the tier stand beside it.
static void feats_notice_draw(const MenuTarget *t) {
    uint64_t at;
    uint32_t earned = 0, value = 0;
    int i = feats_notice(&at, &earned, &value);
    if (i < 0) return;
    const float s = (float)(plat_now_ns() / 1000000 - at) / 1000.0f;
    if (s < 0 || s > 5.0f) return;
    int r[4];
    gfx_fit_rect(16, 9, (int)t->width, (int)t->height, r);
    const float X = (float)r[0], Y = (float)r[1], H = (float)r[3], u = H / 720.0f;
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont *f = ImGui::GetFont(), *nf = spoils_panel_numerals() ? spoils_panel_numerals() : f;
    auto width = [&](ImFont *ff, float sz, const char *str) { return ff->CalcTextSizeA(sz * u, FLT_MAX, 0, str).x; };
    char num[24], tier[32];
    const char *unit, *kind = folder_text(&feats_texts, FEATS_T_KIND), *name = feats_name_in(feats_get(i)->def, menu_lang());
    feats_amount(feats_get(i)->def, value, num, sizeof num, &unit, menu_lang());
    char big[80];
    game_font_large(nf, num, big, sizeof big);
    snprintf(tier, sizeof tier, folder_text(&feats_texts, FEATS_T_TIER), earned);   // the tier this card is for (cards queue)
    const float lead = game_font_lead(nf, num) * 30 * u, nw = width(nf, 30, num) - lead, uw = unit ? 5 * u + width(f, 14, unit) : 0, kw = width(f, 12, kind);
    const float tx = 18 * u + nw + uw + 16 * u;   // where the words begin
    const float w = fmaxf(300 * u, tx + fmaxf(width(f, 16, name), width(f, 14, tier) + 16 * u + kw) + 12 * u);
    const float slide = s < 0.25f ? 1 - s / 0.25f : 0, al = s > 4.5f ? (5.0f - s) / 0.5f : 1.0f;
    const float h = 52 * u, sl = 20 * u, x0 = X - slide * (w + sl), y0 = Y + 52 * u;   // above the party cards, where the game shows its field notices
    const ImVec2 q[4] = {{x0, y0}, {x0 + w + sl, y0}, {x0 + w, y0 + h}, {x0, y0 + h}};
    dl->AddConvexPolyFilled(q, 4, IM_COL32(32, 39, 47, (int)(225 * al)));
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + 6 * u, y0 + h), IM_COL32(172, 151, 42, (int)(255 * al)));   // gold strip
    const ImU32 white = IM_COL32(232, 246, 255, (int)(255 * al));
    const ImVec2 ns = nf->CalcTextSizeA(30 * u, FLT_MAX, 0, num);
    dl->AddText(nf, 30 * u, ImVec2(x0 + 18 * u - lead, y0 + (h - ns.y) * 0.5f), white, big);
    if (unit) dl->AddText(f, 14 * u, ImVec2(x0 + 18 * u + nw + 5 * u, y0 + 27 * u), IM_COL32(170, 182, 200, (int)(255 * al)), unit);
    dl->AddText(f, 16 * u, ImVec2(x0 + tx, y0 + 7 * u), white, name);
    dl->AddText(f, 14 * u, ImVec2(x0 + tx, y0 + 29 * u), IM_COL32(126, 219, 229, (int)(255 * al)), tier);
    dl->AddText(f, 12 * u, ImVec2(x0 + w - 8 * u - kw, y0 + 31 * u), IM_COL32(224, 200, 90, (int)(255 * al)), kind);
}

// A mod's toast (mod_events.c, a mod's toast action): one line of the mod's own text on a notice card at the top left,
// flush with the 16:9 picture's left edge, slanted right end, a teal strip, sliding in and fading out over MOD_TOAST_MS.
// The panel and its place are the reference notice look (panel (6, 12, 26) at 232, top 33 px per 720 lines). A toast
// waits while a feat's card or the game's own notice is up, and a feat's card while a toast is, so cards never meet.
static void toast_card(const MenuTarget *t, const char *text, float s, float total, int row) {   // s: seconds it is up
    if (s < 0 || s > total) return;
    int r[4];
    gfx_fit_rect(16, 9, (int)t->width, (int)t->height, r);
    const float X = (float)r[0], Y = (float)r[1], H = (float)r[3], u = H / 720.0f;
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont *f = ImGui::GetFont();
    const ImVec2 ts = f->CalcTextSizeA(16 * u, FLT_MAX, 0, text);
    const float w = fmaxf(240 * u, 18 * u + ts.x + 16 * u);
    const float slide = s < 0.25f ? 1 - s / 0.25f : 0, al = s > total - 0.5f ? (total - s) / 0.5f : 1.0f;
    const float h = 36 * u, sl = 14 * u, x0 = X - slide * (w + sl), y0 = Y + (33 + 44 * row) * u;
    const ImVec2 q[4] = {{x0, y0}, {x0 + w + sl, y0}, {x0 + w, y0 + h}, {x0, y0 + h}};
    dl->AddConvexPolyFilled(q, 4, IM_COL32(6, 12, 26, (int)(232 * al)));
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + 6 * u, y0 + h), IM_COL32(126, 219, 229, (int)(255 * al)));   // teal strip
    dl->AddText(f, 16 * u, ImVec2(x0 + 18 * u, y0 + (h - ts.y) * 0.5f), IM_COL32(232, 246, 255, (int)(255 * al)), text);
}
static void mod_toast_draw(const MenuTarget *t) {
    char text[MOD_ACT_TEXT];
    uint64_t at;
    if (!mod_toast_now(text, sizeof text, &at)) return;
    toast_card(t, text, (float)(plat_now_ns() / 1000000 - at) / 1000.0f, MOD_TOAST_MS / 1000.0f, 0);
}
// The boxes of the mods that draw (runtime/mod_draw.c), one under the other below the mini-map and the button prompt under it, right aligned
// and below a Skell's fuel gauge. Not on the title screen, while a save loads, in the game's own menus, shops, scenes and talks or behind its Battle Spoils window: a mod's box belongs to the field's HUD and goes where that goes.
static bool mod_boxes_live(void) { return mod_draw_wants() && rt_world_loaded() && !field_hud_away() && !field_busy() && !field_spoils_up(); }
static void mod_boxes_draw(const MenuTarget *t) {
    if (!mod_boxes_live()) return;
    const uint64_t now_ms = plat_now_ns() / 1000000;
    // the picture in the window, which may have black bars, and the 16:9 part of it the game's HUD is made for
    int pic[4], r[4];
    gfx_fit_rect(t->image_w, t->image_h, (int)t->width, (int)t->height, pic);
    gfx_fit_rect(16, 9, pic[2], pic[3], r);
    // "Fit interface to widescreen" moves the mini-map to the edge of a wide picture (nvn_api_cmd.c, ui_fit): the boxes go with it
    const float u = (float)r[3] / 720.0f, half = fminf((float)r[2] / res_ui_fit(), (float)pic[2]) * 0.5f;
    const float right = (float)(pic[0] + r[0]) + (float)r[2] * 0.5f + half - 40 * u, y0 = (float)(pic[1] + r[1]);
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    float top = MOD_DRAW_TOP;
    for (int i = 0; i < mod_draw_count(); i++) {
        const WasmBox *b;
        const WasmShape *s;
        int n;
        if (!mod_draw_frame(i, now_ms, &b, &s, &n)) continue;
        const float at = top;
        if (wasm_draw_box(b) || mod_draw_place(&top, b->h))   // a box the game doesn't allow takes no room: mod_box_draw says why
            mod_box_draw(dl, b, s, n, right, y0 + at * u, u, ImGui::GetFont(), spoils_panel_numerals(), now_ms, mod_draw_text, mod_draw_left_out, i);
        else
            mod_draw_left_out(i, "all of it: no room left under the mini-map and the other boxes");
    }
}
// The page a mod opened from the game's menu (runtime/mod_screen.c): over everything of the game, under F1.
static void mod_screen_draw(const MenuTarget *t) {
    if (!mod_screen_live()) return;
    ModScreenFrame f;
    const float W = (float)t->width, H = (float)t->height;
    screen_page_begin(ImGui::GetFont(), W, H, mod_screen_text);
    if (mod_screen_frame(screen_page_measure, &f)) {
        const uint64_t began = plat_now_ns();
        screen_page_draw(g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList(), ImGui::GetFont(), f.page, W, H,
                         f.alpha, began / 1000000, mod_screen_text, mod_screen_left_out);
        mod_screen_painted(plat_now_ns() - began);
    }
}
static bool feats_notice_live(void) {
    uint64_t at;
    return feats_notice(&at, NULL, NULL) >= 0;
}
static bool mod_toast_live(void) {
    uint64_t at;
    const uint64_t now_ms = plat_now_ns() / 1000000;
    return mod_toast_now(NULL, 0, &at) && now_ms >= at && now_ms - at <= MOD_TOAST_MS;
}

// Lines of a text wrapped to width (at word ends; a run with no space, as Chinese has, is cut between characters).
static int feats_wrap(ImFont *f, float size, const char *s, float width, const char *starts[], const char *ends[], int max) {
    int n = 0;
    const char *end = s + strlen(s);
    while (s < end && n < max) {
        const char *e = f->CalcWordWrapPositionA(size / f->FontSize, s, end, width);
        if (e <= s) e = s + 1;
        while (e > s + 1 && f->CalcTextSizeA(size, FLT_MAX, 0, s, e).x > width * 1.01f) {
            do e--; while (e > s + 1 && (*e & 0xC0) == 0x80);   // back one UTF-8 character
        }
        const char *le = e;
        while (le > s && le[-1] == ' ') le--;
        starts[n] = s, ends[n++] = le;
        s = e;
        while (s < end && (*s == ' ' || *s == '\n')) s++;
    }
    return n;
}

// The fade of the screen: a linear alpha ramp in 5 steps of 16 ms, 80 ms in either way.
static float feats_ramp_in(uint64_t ns) {
    const int k = (int)(ns / 16000000ull) + 1;
    return k >= 5 ? 1.0f : k / 5.0f;
}
static float feats_ramp_out(uint64_t ns) {
    const int k = (int)(ns / 16000000ull);
    return k >= 5 ? 0.0f : 1.0f - k / 5.0f;
}
// Back or Esc: the screen fades out, takes no input, and closes (feats_screen_close) when the fade has ended.
static void feats_screen_begin_close(const char *why) {
    if (g_fs.closing_ns) return;
    g_fs.closing_ns = plat_now_ns();
    rt_log("feats: screen: %s", why);
}

// The buttons the keyboard holds for the Feats screen.
static uint64_t feats_keys() {
    uint64_t b = 0;
    if (!menu_keys_off() && ikb_foreground()) {   // the keyboard: its binds for B and the D-pad, the arrows, WASD's stick
        uint8_t down[KEY_COUNT] = {0};
        for (int k = 1; k < KEY_COUNT; k++) down[k] = (uint8_t)ikb_down(k);
        b |= input_map_buttons(down) & (1ull << B_B | 1ull << B_MINUS | 1ull << B_LEFT | 1ull << B_UP | 1ull << B_RIGHT | 1ull << B_DOWN);
        int32_t ks[2];
        input_map_stick(down, 0, ks);
        if (ks[0] || ks[1]) b |= 1ull << (abs(ks[0]) > abs(ks[1]) ? (ks[0] < 0 ? B_LEFT : B_RIGHT) : (ks[1] > 0 ? B_UP : B_DOWN));
        if (down[KEY_LEFT]) b |= 1ull << B_LEFT;
        if (down[KEY_RIGHT]) b |= 1ull << B_RIGHT;
        if (down[KEY_UP]) b |= 1ull << B_UP;
        if (down[KEY_DOWN]) b |= 1ull << B_DOWN;
    }
    return b;
}

static void feats_screen_input(void) {
    uint64_t b = 0;
    int32_t lx = 0, ly = 0;
    input_pad_read(&b, &lx, &ly, nullptr);
    stick_dir = stick_to_dpad(lx, ly);
    if (stick_dir >= 0) b |= 1ull << stick_dir;
    b |= feats_keys();
    const uint64_t press = b & ~g_fs.prev;
    g_fs.prev = b;
    if (press & 1ull << B_B) {
        feats_screen_begin_close("Back");
        return;
    }
    if (press & 1ull << B_MINUS) {
        feats_tips_request();
        feats_screen_begin_close("Related Tips");
        return;
    }
    // a direction: one step when pressed, then repeats after 0.35 s every 0.12 s while held
    static const int dirs[4] = {B_LEFT, B_RIGHT, B_UP, B_DOWN};
    int dir = -1;
    for (int d : dirs)
        if (press & 1ull << d) dir = d;
    const uint64_t now = plat_now_ns();
    if (dir >= 0) {
        g_fs.held_dir = dir, g_fs.held_ns = now, g_fs.repeats = 0;
    } else if (g_fs.held_dir >= 0 && (b & 1ull << g_fs.held_dir)) {
        if (now - g_fs.held_ns > 350000000ull + 120000000ull * (uint64_t)g_fs.repeats) dir = g_fs.held_dir, g_fs.repeats++;
    } else {
        g_fs.held_dir = -1;
    }
    if (dir < 0) return;
    const int at = feats_wall_at(g_fs.sel);
    if (at < 0) return;
    int col = g_wall.c[at].col, row = g_wall.c[at].row;
    if (dir == B_LEFT && col > 0) col--;
    else if (dir == B_RIGHT && col + 1 < g_wall.row[row].n) col++;
    else if (dir == B_UP && row > 0) row--;
    else if (dir == B_DOWN && row + 1 < g_wall.rows) row++;
    if (col >= g_wall.row[row].n) col = g_wall.row[row].n - 1;   // a shorter row: its last
    const int sel = g_wall.c[g_wall.row[row].first + col].feat;
    if (sel != g_fs.sel) {
        g_fs.sel = sel;   // its NEW mark goes after the frame that shows it (feats_screen_draw)
        rt_log("feats: screen: cursor on %d", sel);
    }
}

static bool feats_screen_live() { return feats_screen_up(); }

static void feats_screen_draw(const MenuTarget *t) {
    const bool up = feats_screen_up();
    if (!up) {
        g_fs.up = 0, g_fs.closing_ns = 0;
        return;
    }
    const uint64_t now = plat_now_ns();
    const bool opening = !g_fs.up;
    feats_wall_layout();
    if (!g_wall.n) return feats_screen_close();
    if (opening) {   // opening: the cursor on the first NEW card (else where it was), held buttons count once released
        g_fs.up = 1, g_fs.opened_ns = now, g_fs.closing_ns = 0, g_fs.held_dir = -1, g_fs.keep_new = -1;
        int first_new = -1;
        for (int k = g_wall.n - 1; k >= 0; k--)
            if (feats_get(g_wall.c[k].feat)->tier > feats_get(g_wall.c[k].feat)->seen) first_new = g_wall.c[k].feat;
        if (first_new >= 0) g_fs.sel = first_new;
        uint64_t b;
        int32_t lx, ly;
        input_pad_read(&b, &lx, &ly, nullptr);
        g_fs.prev = b | feats_keys();
    }
    if (feats_wall_at(g_fs.sel) < 0) g_fs.sel = g_wall.c[0].feat;   // the first time, or its feature was turned off
    if (g_fs.closing_ns && now - g_fs.closing_ns >= 80000000ull) {   // faded out: now the game's input waits for the release
        rt_log("feats: screen: faded out after %llu ms", (unsigned long long)((now - g_fs.closing_ns) / 1000000));
        feats_screen_close();
        return;
    }
    if (g_fs.closing_ns) {
        // fading out: no input
    } else if (g_open.load(std::memory_order_relaxed)) {   // the F1 menu over the screen takes the input
        uint64_t b;
        int32_t lx, ly;
        input_pad_read(&b, &lx, &ly, nullptr);
        g_fs.prev = b | feats_keys();   // the B that closes the F1 menu does not close the screen too
    } else {
        feats_screen_input();
        if (!feats_screen_up()) return;
    }
    const char *lang = g_fs_lang = menu_lang();   // as the rest of our UI
    const float W_ = (float)t->width, H_ = (float)t->height;
    int r[4];
    gfx_fit_rect(16, 9, (int)t->width, (int)t->height, r);
    const float X = (float)r[0], Y = (float)r[1], H = (float)r[3], u = H / 720.0f, px1 = u < 1 ? 1 : u;
    const float fade = g_fs.closing_ns ? feats_ramp_out(now - g_fs.closing_ns) : feats_ramp_in(now - g_fs.opened_ns);
    if (fade <= 0) {
        rt_log("feats: screen: faded out");
        feats_screen_close();
        return;
    }
    const float tsec = (float)(now / 1000000 % 600000) / 1000.0f;
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont *f = ImGui::GetFont(), *nf = spoils_panel_numerals() ? spoils_panel_numerals() : f;
    auto C = [&](int r_, int g_, int b_, float a_ = 1.0f) { return IM_COL32(r_, g_, b_, (int)(255 * a_ * fade)); };
    auto Ct = [&](const int *c, float a_ = 1.0f) { return C(c[0], c[1], c[2], a_); };
    auto S = [&](float x, float y) { return ImVec2(X + x * u, Y + y * u); };
    // text with the game's soft drop shadow
    auto text = [&](ImFont *ff, float sz, ImVec2 p, ImU32 c, const char *s, const char *e = NULL) {
        dl->AddText(ff, sz * u, ImVec2(p.x, p.y + px1), IM_COL32(0, 0, 0, (int)(170 * fade)), s, e);
        dl->AddText(ff, sz * u, p, c, s, e);
    };
    auto width = [&](ImFont *ff, float sz, const char *s) { return ff->CalcTextSizeA(sz * u, FLT_MAX, 0, s).x; };
    const ImU32 white = C(232, 246, 255), label = C(126, 219, 229), gray = C(138, 150, 170), dim = C(96, 103, 122);

    // the backdrop: opaque, the game's menu hidden under it; a radial navy glow (one mesh, a color per ring) and faint
    // rings, as the game's full menu pages
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W_, H_), C(13, 16, 25));
    {
        const ImVec2 c = S(0.62f * 1280, 0.46f * 720);
        const float rx = 0.62f * 1280 * 1.4142f * u, ry = 0.54f * 720 * 1.4142f * u;
        const int rings = 16, segs = 72;
        auto stop = [&](float k) {
            static const float at[3] = {0, 0.45f, 1};
            static const int cs[3][3] = {{27, 36, 68}, {20, 26, 48}, {13, 16, 25}};
            const int j = k < at[1] ? 0 : 1;
            const float q = (k - at[j]) / (at[j + 1] - at[j]);
            return C((int)(cs[j][0] + (cs[j + 1][0] - cs[j][0]) * q), (int)(cs[j][1] + (cs[j + 1][1] - cs[j][1]) * q),
                     (int)(cs[j][2] + (cs[j + 1][2] - cs[j][2]) * q));
        };
        dl->PrimReserve(rings * segs * 6, (rings + 1) * segs);
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        const unsigned base = dl->_VtxCurrentIdx;
        for (int k = 0; k <= rings; k++) {
            const float kk = k / (float)rings;
            const ImU32 cc = stop(kk);
            for (int s = 0; s < segs; s++) {
                const float a = s * 2 * IM_PI / segs;
                dl->PrimWriteVtx(ImVec2(c.x + cosf(a) * rx * kk, c.y + sinf(a) * ry * kk), uv, cc);
            }
        }
        for (int k = 0; k < rings; k++)
            for (int s = 0; s < segs; s++) {
                const unsigned a0 = base + k * segs + s, a1 = base + k * segs + (s + 1) % segs;
                const unsigned b0 = a0 + segs, b1 = a1 + segs;
                dl->PrimWriteIdx((ImDrawIdx)a0), dl->PrimWriteIdx((ImDrawIdx)b0), dl->PrimWriteIdx((ImDrawIdx)b1);
                dl->PrimWriteIdx((ImDrawIdx)a0), dl->PrimWriteIdx((ImDrawIdx)b1), dl->PrimWriteIdx((ImDrawIdx)a1);
            }
        for (int k = 0; k < 8; k++) dl->AddCircle(c, (119.5f + 180 * k) * u, C(70, 95, 150, 0.10f), 128, px1);
    }
    // the top rule, kinking up at its right end, and the breadcrumb on it
    {
        const ImVec2 q[4] = {ImVec2(0, Y + 33 * u), S(760, 33), S(790, 3), ImVec2(W_, Y + 3 * u)};
        dl->AddPolyline(q, 4, C(92, 98, 110, 0.7f), 0, 2 * u);
        const char *a = ftext(FEATS_T_PARENT), *b = ftext(FEATS_T_MENU);
        ImVec2 p = S(14, 8);
        text(f, 15, p, white, a);
        p.x += width(f, 15, a) + 6 * u;
        text(f, 15, p, gray, "/");
        p.x += width(f, 15, "/") + 6 * u;
        text(f, 15, p, white, b);
    }
    // the foot rule, the Back hint (a round B chip and the word, at the right) and Related Tips (Minus, at the left)
    {
        dl->AddRectFilled(ImVec2(0, Y + 684 * u), ImVec2(W_, Y + 686 * u), C(92, 98, 110, 0.8f));
        const char *back = ftext(FEATS_T_BACK);
        const float bw = width(f, 15, back), right = X + (1280 - 22) * u, cy = Y + 703.5f * u;
        // the controller's own B: the glyph style's tile (Xbox, PlayStation, Steam or the bound key), else the game's own
        // button picture; the red chip only when neither can be drawn
        const float gs = 26 * u;
        const ImVec2 cc(right - bw - 5 * u - gs * 0.5f, cy);
        int16_t art[GLYPH_SYMBOLS];
        glyph_current_symbol_set(art);
        const ImU32 wh = C(255, 255, 255);
        const ImVec2 mc(X + 22 * u + gs * 0.5f, cy), m0(mc.x - gs * 0.5f, cy - gs * 0.5f), m1(mc.x + gs * 0.5f, cy + gs * 0.5f);
        if (!game_glyph_draw(dl, art[SYM_MNS], m0, m1, wh) && !game_icon_draw(dl, GAME_SHEET_BUTTONS, SYM_MNS, m0, m1, wh)) {
            dl->AddCircle(mc, 10.5f * u, wh, 32, 1.6f * u);
            dl->AddLine(ImVec2(mc.x - 5 * u, cy), ImVec2(mc.x + 5 * u, cy), wh, 2 * u);
        }
        text(f, 15, ImVec2(m1.x + 5 * u, cy - 9 * u), white, ftext(FEATS_T_TIPS));
        if (!game_glyph_draw(dl, art[SYM_B], ImVec2(cc.x - gs * 0.5f, cy - gs * 0.5f), ImVec2(cc.x + gs * 0.5f, cy + gs * 0.5f), wh) &&
            !game_icon_draw(dl, GAME_SHEET_BUTTONS, SYM_B, ImVec2(cc.x - gs * 0.5f, cy - gs * 0.5f), ImVec2(cc.x + gs * 0.5f, cy + gs * 0.5f), wh)) {
            dl->AddCircleFilled(cc, 10.5f * u, C(212, 70, 62), 32);
            const ImVec2 bs = f->CalcTextSizeA(13 * u, FLT_MAX, 0, "B");
            dl->AddText(f, 13 * u, ImVec2(cc.x - bs.x * 0.5f, cy - bs.y * 0.5f), C(16, 19, 26), "B");
        }
        text(f, 15, ImVec2(right - bw, cy - 9 * u), white, back);
    }
    // tier marks: a hexagon (a card's medal and the ladder's marks), filled by tier; tier 4 is the
    // Intergalactic starfield (dark ember, an orange glow and a rose haze, a few twinkling stars, an orange edge)
    auto hexagon = [&](float x, float y, float w, float h, ImVec2 *q) {
        q[0] = ImVec2(x + w * 0.5f, y), q[1] = ImVec2(x + w, y + h * 0.25f), q[2] = ImVec2(x + w, y + h * 0.75f);
        q[3] = ImVec2(x + w * 0.5f, y + h), q[4] = ImVec2(x, y + h * 0.75f), q[5] = ImVec2(x, y + h * 0.25f);
    };
    auto mark = [&](const ImVec2 *q, int n, float x, float y, float w, float h, int tier, int stars) {
        if (tier < 4) {
            dl->AddConvexPolyFilled(q, n, Ct(kFeatTierCol[tier]));
            return;
        }
        auto glow = [&](ImVec2 p) {
            const float nx = (p.x - x) / w, ny = (p.y - y) / h;
            const float d1 = sqrtf((nx - 0.30f) * (nx - 0.30f) + (ny - 0.45f) * (ny - 0.45f));
            const float d2 = sqrtf((nx - 0.80f) * (nx - 0.80f) + (ny - 0.60f) * (ny - 0.60f));
            const float a1 = fmaxf(0, 1 - d1 / 0.65f) * 0.6f, a2 = fmaxf(0, 1 - d2 / 0.55f) * 0.45f;
            float cr = 40, cg = 18, cb = 12;
            cr += (240 - cr) * a1, cg += (130 - cg) * a1, cb += (70 - cb) * a1;
            cr += (210 - cr) * a2, cg += (80 - cg) * a2, cb += (130 - cb) * a2;
            return C((int)cr, (int)cg, (int)cb);
        };
        feats_fan(dl, q, n, ImVec2(x + 0.30f * w, y + 0.45f * h), glow);
        static const float sx[7] = {0.18f, 0.37f, 0.58f, 0.76f, 0.88f, 0.46f, 0.27f}, sy[7] = {0.32f, 0.72f, 0.24f, 0.64f, 0.40f, 0.48f, 0.56f};
        for (int j = 0; j < stars && j < 7; j++) {
            const float tw = 0.55f + 0.45f * sinf(tsec * (1.3f + 0.37f * j) + j * 1.7f);
            const float sxp = x + sx[j] * w, syp = y + sy[j] * h, d = u * (j & 1 ? 0.6f : 0.9f);
            dl->AddRectFilled(ImVec2(sxp - d, syp - d), ImVec2(sxp + d, syp + d), C(255, 244, 232, tw));
        }
        dl->AddPolyline(q, n, C(225, 120, 72), ImDrawFlags_Closed, px1);
    };
    auto bar = [&](float x, float y, float w, float bh, const Feat *fe) {
        const uint32_t *goals = fe->def->goals, lo = fe->tier ? goals[fe->tier - 1] : 0, hi = fe->tier < FEAT_TIERS ? goals[fe->tier] : 0;
        const float p = hi ? fminf(1.0f, fmaxf(0.0f, (float)(fe->value - (fe->value > lo ? lo : fe->value)) / (float)(hi - lo))) : 1.0f;
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + bh * u), C(42, 48, 60));
        const int tc = fe->tier + 1 > 4 ? 4 : fe->tier + 1;   // the tier it works toward
        if (p > 0) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w * p, y + bh * u), Ct(kFeatTierCol[tc]));
    };
    // a record in the game's numerals at most max wide with its unit, stepped down when longer
    auto record = [&](float x, float y, float size, float max, const FeatDef *def, uint32_t v) {
        char num[24];
        const char *unit;
        feats_amount(def, v, num, sizeof num, &unit, lang);
        const float uw = unit ? 8 * u + width(f, 18, unit) : 0;
        float sz = size;
        while (sz > 20 && width(nf, sz, num) + uw > max * u) sz -= 1;
        const float foot = y + size;   // every size stands on the same line
        char big[80];
        game_font_large(nf, num, big, sizeof big);
        const float lead = game_font_lead(nf, num) * sz * u;   // the first digit's ink starts at x, in line with the words
        text(nf, sz, ImVec2(X + x * u - lead, Y + (foot - sz) * u), white, big);
        if (unit) text(f, 18, ImVec2(X + (x + 8) * u - lead + width(nf, sz, num), Y + (foot - 0.20f * sz - 14.5f) * u), gray, unit);
    };
    auto next_goal = [&](const Feat *fe, char *out, size_t n) {
        if (fe->tier >= FEAT_TIERS) return (void)snprintf(out, n, "%s", ftext(FEATS_T_EVERY_TIER));
        char num[24];
        const char *unit;
        feats_amount(fe->def, fe->def->goals[fe->tier], num, sizeof num, &unit, lang);
        snprintf(out, n, "%s%s%s", num, unit ? " " : "", unit ? unit : "");
    };
    // the wall, scrolled so the cursor's row (with the heading over a section's first) is in view
    const int at = feats_wall_at(g_fs.sel);
    const float longest = fmaxf(0, g_wall.h + kCardGap - kWallH);
    {
        const float top = g_wall.row[g_wall.c[at].row].top, bottom = g_wall.c[at].y + g_wall.row[g_wall.c[at].row].h + kCardGap;
        float want = g_fs.scroll < bottom - kWallH ? bottom - kWallH : g_fs.scroll;
        if (want > top) want = top;
        want = fminf(fmaxf(want, 0), longest);
        const float dt = fminf((now - g_fs.scroll_ns) / 1e9f, 0.1f);
        g_fs.scroll = opening || fabsf(want - g_fs.scroll) < 0.5f ? want : g_fs.scroll + (want - g_fs.scroll) * (1 - expf(-dt / 0.05f));
        g_fs.scroll_ns = now;
    }
    const float wall_y = kWallTop - g_fs.scroll;
    dl->PushClipRect(ImVec2(0, Y + 36 * u), S(884, 681), true);
    for (int k = 0; k < g_wall.heads; k++)
        if (g_wall.heads > 1 || g_wall.head[k].compact) {
            const char *title = feats_section_in(g_wall.head[k].group, g_fs_lang);
            const float hy = wall_y + g_wall.head[k].y;
            text(f, 16, S(42, hy + 3), label, title);
            float lx = X + 54 * u + width(f, 16, title);
            if (g_wall.head[k].compact) {   // how many have a record, after the title
                char of[96];
                feats_total_in(g_wall.head[k].group, (unsigned)g_wall.head[k].done, (unsigned)g_wall.head[k].n, of, sizeof of, lang);
                text(f, 14, ImVec2(lx, Y + (hy + 5) * u), gray, of);
                lx += width(f, 14, of) + 12 * u;
            }
            dl->AddRectFilled(ImVec2(lx, Y + (hy + 14) * u), ImVec2(X + 874 * u, Y + (hy + 14) * u + px1), C(79, 94, 114, 0.7f));
        }
    for (int k = 0; k < g_wall.n; k++) {
        const int i = g_wall.c[k].feat;
        const Feat *fe = feats_get(i);
        const bool isnew = fe->tier > fe->seen || (i == g_fs.keep_new && i == g_fs.sel);
        const float cx = 40.0f + g_wall.c[k].col * (kCardW + kCardGap), cy = wall_y + g_wall.c[k].y, ch = g_wall.row[g_wall.c[k].row].h;
        if (cy > 681 || cy + ch < 36) continue;
        const bool slim = ch < kCardH;
        const ImVec2 p0 = S(cx, cy), p1 = S(cx + kCardW, cy + ch);
        const float cut = (slim ? 7 : 10) * u;
        const ImVec2 body[6] = {ImVec2(p0.x + cut, p0.y), ImVec2(p1.x, p0.y), ImVec2(p1.x, p1.y - cut),
                                ImVec2(p1.x - cut, p1.y), ImVec2(p0.x, p1.y), ImVec2(p0.x, p0.y + cut)};
        if (slim) {   // one line: the name, the record, the medal; NEW over the record; without a record all of it dim
            const bool done = fe->value != 0;
            dl->AddConvexPolyFilled(body, 6, C(14, 15, 23, done ? 0.86f : 0.5f));
            const float ms = 24, mx = cx + kCardW - 10 - ms, my = cy + (ch - ms) * 0.5f;
            ImVec2 hq[6];
            const ImVec2 m0 = S(mx, my);
            hexagon(m0.x, m0.y, ms * u, ms * u, hq);
            mark(hq, 6, m0.x, m0.y, ms * u, ms * u, (int)fe->tier, 4);
            if (fe->tier) {
                char tn[4];
                snprintf(tn, sizeof tn, "%u", fe->tier);
                const ImVec2 ts = nf->CalcTextSizeA(12 * u, FLT_MAX, 0, tn);
                const ImVec2 tp(m0.x + ms * 0.5f * u - ts.x * 0.5f, m0.y + ms * 0.5f * u - ts.y * 0.5f);
                if (fe->tier >= 4) text(nf, 12, tp, C(255, 244, 232), tn);
                else dl->AddText(nf, 12 * u, tp, C(16, 19, 26), tn);
            }
            char num[24], rec[48];
            const char *unit;
            feats_amount(fe->def, fe->value, num, sizeof num, &unit, lang);
            snprintf(rec, sizeof rec, "%s%s%s", num, unit ? " " : "", unit ? unit : "");
            const float rw = width(f, 16, rec), rx = X + (mx - 9) * u - rw;
            text(f, 16, ImVec2(rx, Y + (cy + (isnew ? 18 : 12)) * u), done ? white : dim, rec);
            float left = rx;
            if (isnew) {
                const char *nw = ftext(FEATS_T_NEW);
                const float nx = X + (mx - 9) * u - width(f, 11, nw);
                text(f, 11, ImVec2(nx, Y + (cy + 4) * u), C(255, 208, 74), nw);
                left = fminf(left, nx);
            }
            // the name on one line, a little smaller when that fits it, else on two
            const char *name = feats_name_in(fe->def, lang), *ls[2], *le[2];
            const float room = left - X - (cx + 12 + 8) * u;
            float sz = 15;
            while (sz > 13 && width(f, sz, name) > room) sz -= 0.5f;
            int nl = 1;
            ls[0] = name, le[0] = name + strlen(name);
            if (width(f, sz, name) > room) nl = feats_wrap(f, sz * u, name, room, ls, le, 2);
            char last[256];   // longer than two lines: its end is in the window's title
            if (nl == 2 && *le[1] && strspn(le[1], " ") < strlen(le[1])) {
                const char *s0 = ls[1], *e0;
                feats_wrap(f, sz * u, s0, room - width(f, sz, "..."), &s0, &e0, 1);
                snprintf(last, sizeof last, "%.*s...", (int)(e0 - s0), s0);
                ls[1] = last, le[1] = last + strlen(last);
            }
            for (int l = 0; l < nl; l++)
                text(f, sz, S(cx + 12, cy + ch * 0.5f - nl * 8.5f + l * 17.0f - (sz - 13) * 0.6f), done ? label : dim, ls[l], le[l]);
            continue;
        }
        dl->AddConvexPolyFilled(body, 6, C(14, 15, 23, 0.86f));
        // the medal, small at the top right, the tier number on it; NEW under it
        ImVec2 hq[6];
        const ImVec2 m0 = S(cx + 220, cy + 14);
        hexagon(m0.x, m0.y, 34 * u, 34 * u, hq);
        mark(hq, 6, m0.x, m0.y, 34 * u, 34 * u, (int)fe->tier, 5);
        if (fe->tier) {
            char tn[4];
            snprintf(tn, sizeof tn, "%u", fe->tier);
            const ImVec2 ts = nf->CalcTextSizeA(15 * u, FLT_MAX, 0, tn);
            const ImVec2 tp(m0.x + 17 * u - ts.x * 0.5f, m0.y + 17 * u - ts.y * 0.5f);
            if (fe->tier >= 4) text(nf, 15, tp, C(255, 244, 232), tn);
            else dl->AddText(nf, 15 * u, tp, C(16, 19, 26), tn);
        }
        if (isnew) {
            const char *nw = ftext(FEATS_T_NEW);
            text(f, 13, ImVec2(X + (cx + 254) * u - width(f, 13, nw), Y + (cy + 52) * u), C(255, 208, 74), nw);
        }
        // the record, the card's largest thing: the game's numerals, stepped down when long, the unit beside its foot
        record(cx + 16, cy + 14, 56, 196, fe->def, fe->value);
        // the name
        const char *ls[3], *le[3];
        const int nl = feats_wrap(f, 16 * u, feats_name_in(fe->def, g_fs_lang), 238 * u, ls, le, 2);
        for (int l = 0; l < nl; l++) text(f, 16, S(cx + 16, cy + 84 + l * 20.0f), label, ls[l], le[l]);
        // the foot: the next tier's goal and a thin bar toward it
        char goal[48];
        next_goal(fe, goal, sizeof goal);
        text(f, 13, S(cx + 16, cy + 145), gray, ftext(fe->tier < FEAT_TIERS ? FEATS_T_NEXT_TIER : FEATS_T_EVERY_TIER));
        if (fe->tier < FEAT_TIERS) text(f, 13, ImVec2(X + (cx + 254) * u - width(f, 13, goal), Y + (cy + 145) * u), gray, goal);
        bar(X + (cx + 16) * u, Y + (cy + 190 - 16 - 4) * u, 238 * u, 4, fe);
    }
    // the game's cursor: a cyan ring around the card with a soft glow, corner tabs at the top left and bottom right
    {
        const float sx = 40.0f + g_wall.c[at].col * (kCardW + kCardGap) - 3, sy = wall_y + g_wall.c[at].y - 3;
        const ImVec2 a = S(sx, sy), b = S(sx + kCardW + 6, sy + g_wall.row[g_wall.c[at].row].h + 6);
        for (int k = 3; k >= 1; k--)
            dl->AddRect(ImVec2(a.x - k * 2 * u, a.y - k * 2 * u), ImVec2(b.x + k * 2 * u, b.y + k * 2 * u), C(44, 255, 255, 0.035f), 0, 0, 2 * u);
        const float th = 2.5f * u;
        dl->AddRect(ImVec2(a.x + th * 0.5f, a.y + th * 0.5f), ImVec2(b.x - th * 0.5f, b.y - th * 0.5f), C(44, 255, 255), 0, 0, th);
        const float tab = 12 * u, tw = 3 * u, o = 6 * u;
        dl->AddRectFilled(ImVec2(a.x - o, a.y - o), ImVec2(a.x - o + tab, a.y - o + tw), C(44, 255, 255));
        dl->AddRectFilled(ImVec2(a.x - o, a.y - o), ImVec2(a.x - o + tw, a.y - o + tab), C(44, 255, 255));
        dl->AddRectFilled(ImVec2(b.x + o - tab, b.y + o - tw), ImVec2(b.x + o, b.y + o), C(44, 255, 255));
        dl->AddRectFilled(ImVec2(b.x + o - tw, b.y + o - tab), ImVec2(b.x + o, b.y + o), C(44, 255, 255));
    }
    dl->PopClipRect();
    if (longest > 0) {   // the scroll bar: where the view is in the wall
        const float h = kWallH - kHeadH, all = g_wall.h + kCardGap, y0 = 70 + h * g_fs.scroll / all;
        dl->AddRectFilled(S(884.5f, 70), S(887, 70 + h), C(42, 48, 60));
        dl->AddRectFilled(S(884.5f, y0), S(887, y0 + h * kWallH / all), C(126, 160, 190));
    }
    // under the window: the tiers earned of all on the wall
    {
        unsigned got = 0;
        for (int k = 0; k < g_wall.n; k++) got += feats_get(g_wall.c[k].feat)->tier;
        char of[24];
        snprintf(of, sizeof of, "%u / %d", got, g_wall.n * FEAT_TIERS);
        text(f, 14, S(896, 478), gray, ftext(FEATS_T_TOTAL));
        text(f, 14, ImVec2(X + (896 + 10) * u + width(f, 14, ftext(FEATS_T_TOTAL)), Y + 478 * u), white, of);
    }
    // the detail window (its title strip: a slate tab with a slanted end, an orange rule under the strip)
    {
        const Feat *fe = feats_get(g_fs.sel);
        const float wx = 892, wy = 70, ww = 348, wh = 398;
        const ImVec2 p0 = S(wx, wy), p1 = S(wx + ww, wy + wh);
        const float cut = 10 * u;
        const ImVec2 body[5] = {ImVec2(p0.x + cut, p0.y), ImVec2(p1.x, p0.y), p1, ImVec2(p0.x, p1.y), ImVec2(p0.x, p0.y + cut)};
        dl->AddConvexPolyFilled(body, 5, C(14, 15, 23, 0.86f));
        char right[48];
        snprintf(right, sizeof right, ftext(FEATS_T_TIER_OF), fe->tier, (unsigned)FEAT_TIERS);
        const float rw = width(f, 14, right);
        const char *title = feats_name_in(fe->def, g_fs_lang);
        float tsz = 16;   // a long title steps down (widths in screen pixels, the window's in 720-line ones)
        while (tsz > 12 && 16 + width(f, tsz, title) / u + 30 + 12 + rw / u + 8 > ww) tsz -= 0.5f;
        const float tabw = (16 + 30) * u + width(f, tsz, title);
        const ImVec2 tq[5] = {ImVec2(p0.x + cut, p0.y), ImVec2(p0.x + tabw, p0.y), ImVec2(p0.x + tabw - 20 * u, p0.y + 26 * u),
                              ImVec2(p0.x, p0.y + 26 * u), ImVec2(p0.x, p0.y + cut)};
        dl->AddConvexPolyFilled(tq, 5, C(44, 50, 62));
        dl->AddRectFilled(ImVec2(p0.x, p0.y + 25 * u), ImVec2(p1.x, p0.y + 26 * u), C(225, 120, 72));
        text(f, tsz, ImVec2(p0.x + 16 * u, p0.y + (13 - tsz * 0.6f) * u), white, title);
        text(f, 14, ImVec2(p1.x - 12 * u - rw, p0.y + 5 * u), label, right);
        dl->AddRectFilled(ImVec2(p0.x, p1.y - 5 * u), p1, C(79, 94, 114));
        // the record, large, what it counts under it, then the next tier and the bar
        const float x0 = wx + 16, x1 = wx + ww - 16;
        float y = wy + 38;
        text(f, 13, S(x0, y), label, ftext(FEATS_T_RECORD));
        record(x0, y + 14, 44, x1 - x0, fe->def, fe->value);
        y += 14 + 44 + 12;
        const char *ls[6], *le[6];
        const int nl = feats_wrap(f, 14.5f * u, feats_desc_in(fe->def, g_fs_lang), (x1 - x0) * u, ls, le, 5);
        for (int k = 0; k < nl; k++, y += 19.5f) text(f, 14.5f, S(x0, y), C(200, 212, 224), ls[k], le[k]);
        y += 8;
        dl->AddRectFilled(S(x0, y), S(x1, y + 1), C(79, 94, 114, 0.55f));
        y += 9;
        char rec[48], num[24];
        const char *unit;
        if (fe->def->part[0]) {   // its parts, as the distance per travel mode
            for (int p = 0; p < FEAT_PARTS && fe->def->part[p]; p++) {
                feats_amount(fe->def, fe->part[p], num, sizeof num, &unit, lang);
                snprintf(rec, sizeof rec, "%s%s%s", num, unit ? " " : "", unit ? unit : "");
                text(f, 15, S(x0, y), C(200, 212, 224), feats_part_in(fe->def, p, lang));
                text(f, 15, ImVec2(X + x1 * u - width(f, 15, rec), Y + y * u), white, rec);
                y += 21;
            }
            y += 6;
            dl->AddRectFilled(S(x0, y), S(x1, y + 1), C(79, 94, 114, 0.55f));
            y += 9;
        }
        next_goal(fe, rec, sizeof rec);
        text(f, 14, S(x0, y), label, ftext(FEATS_T_NEXT_TIER));
        text(f, 14, ImVec2(X + x1 * u - width(f, 14, rec), Y + y * u), C(200, 212, 224), rec);
        y += 24;
        bar(X + x0 * u, Y + y * u, (x1 - x0) * u, 4, fe);
        y += 14;
        // the ladder: a mark, Tier k, its goal and the date it was earned
        for (int k = 0; k < FEAT_TIERS; k++, y += 28) {
            const bool got = (uint32_t)k < fe->tier;
            ImVec2 hq[6];
            const ImVec2 m0 = S(x0, y + 4);
            hexagon(m0.x, m0.y, 20 * u, 20 * u, hq);
            mark(hq, 6, m0.x, m0.y, 20 * u, 20 * u, got ? k + 1 : 0, 3);
            char tl[32];
            snprintf(tl, sizeof tl, ftext(FEATS_T_TIER), (unsigned)(k + 1));
            text(f, 14, S(x0 + 30, y + 5), got ? C(200, 212, 224) : dim, tl);
            feats_amount(fe->def, fe->def->goals[k], num, sizeof num, &unit, lang);
            snprintf(rec, sizeof rec, "%s%s%s", num, unit ? " " : "", unit ? unit : "");
            text(f, 14, ImVec2(X + (x0 + 36 + 70 + 80) * u - width(f, 14, rec), Y + (y + 5) * u), got ? C(200, 212, 224) : dim, rec);
            if (got && fe->at[k]) {
                char d[24];
                feats_date(fe->at[k], d, sizeof d, lang);
                text(nf, 12, ImVec2(X + x1 * u - width(nf, 12, d), Y + (y + 7) * u), gray, d);
            }
        }
    }
    // The card under the cursor is seen once the fade in is done: kept with the save at once (feats.c rt_feats_update),
    // while its NEW mark stays on it until the cursor leaves the card.
    if (g_fs.keep_new >= 0 && g_fs.keep_new != g_fs.sel) g_fs.keep_new = -1;
    if (fade >= 1.0f && !g_fs.closing_ns && g_fs.sel >= 0) {
        const Feat *fe = feats_get(g_fs.sel);
        if (fe->tier > fe->seen) {
            rt_log("feats: screen: NEW seen on %d", g_fs.sel);
            feats_view(g_fs.sel);
            g_fs.keep_new = g_fs.sel;
        }
    }
}

// Esc from the window adapters (ui/menu_win.cpp, ui/menu_sdl.cpp): closes the Feats screen when it is up and the F1
// menu is not; otherwise it opens the menu, as before.
extern "C" void menu_escape(void) {
    if (!menu_is_open() && feats_screen_up()) {
        feats_screen_begin_close("Esc");
        return;
    }
    menu_toggle();
}

// ---- the menu's own keys F3, F5 and F6 and the Screenshot binding (menu_hotkey). F5 and F6 step a setting that nothing on the screen shows, so
// the new value comes up on the same card as a mod's toast, one row lower while such a toast is up.
#define KEY_NOTE_MS 2500
static uint64_t g_key_note_at;   // plat_now_ns()/1e6 when the note came up, 0 none
static char g_key_note[192];
static uint64_t g_shot_frame;    // the frame a screenshot is taken of: no note in it
static uint64_t g_cheats_focus;  // F3: the frame that puts the cursor on the Cheats tab's first row or, with cheats off, their switch; 0 none

static bool key_note_live(void) {
    if (g_key_note_at && plat_now_ns() / 1000000 - g_key_note_at > KEY_NOTE_MS) g_key_note_at = 0;
    return g_key_note_at != 0;
}

static void key_note_draw(const MenuTarget *t, uint64_t frame) {
    if (!key_note_live() || frame == g_shot_frame) return;
    toast_card(t, g_key_note, (float)(plat_now_ns() / 1000000 - g_key_note_at) / 1000.0f, KEY_NOTE_MS / 1000.0f,
               feats_notice_live() ? 2 : mod_toast_live());   // under the card that is up; a feat's is two rows high
}

// The next value of a setting with three; the note names the one in effect. A setting the environment fixes keeps its
// value (its row is greyed out too), and the note shows that.
static void hotkey_step(const char *key, UiTextId name, const char *const values[3], const UiTextId labels[3]) {
    int i = 2;
    while (i > 0 && strcmp(values[i], cfg_value(key))) i--;
    if (!cfg_from_env(key)) {
        i = (i + 1) % 3;
        cfg_set(key, values[i]);
        cfg_save();
    }
    rt_log("menu: key: %s = %s", key, values[i]);
    snprintf(g_key_note, sizeof g_key_note, "%s: %s", menu_text(name), menu_text(labels[i]));
    g_key_note_at = plat_now_ns() / 1000000;
}

static void hotkey_tick(uint64_t frame, bool &open, bool text) {
    if (g_cheats_focus && (!open || frame >= g_cheats_focus)) {
        if (open && g_tab == TAB_GAME) opt_focus_key("XCX_CHEATS");
        else if (open && g_tab == TAB_CHEATS) g_focus_page = TAB_CHEATS;
        g_cheats_focus = 0;
    }
    char shot[128];
    if (const int r = screenshot_result(shot, sizeof shot)) {
        if (r > 0) snprintf(g_key_note, sizeof g_key_note, menu_text(UI_MENU_SHOT_SAVED), shot);
        else snprintf(g_key_note, sizeof g_key_note, "%s", menu_text(UI_MENU_SHOT_FAILED));
        g_key_note_at = plat_now_ns() / 1000000;
    }
    if (input_shot_pressed()) menu_hotkey(MENU_KEY_SHOT);
    const int key = g_hotkey.exchange(0);
    if (!key || text || g_failed_flag()) return;
    if (key == MENU_KEY_SHOT) {   // this very present, whatever is on the screen; not while a key is being bound
        if (!(open && binds_modal()) && screenshot_ask()) g_shot_frame = frame;
        return;
    }
    // a prompt, a list or a key being bound has the input: the press may be the key to bind
    if (open && (g_quit.load() || g_pads.load() || g_modal || binds_modal() || popup_open_last || upd_ui_window_up())) return;
    if (key == MENU_KEY_WINDOW && coop_couch_half()) {   // a half of the split screen keeps its place, as for F11
        rt_log("menu: key: the display mode stays, the screen is split");
    } else if (key == MENU_KEY_WINDOW) {
        static const char *const v[] = {"0", "borderless", "1"};
        static const UiTextId n[] = {UI_MENU_MODE_WINDOW, UI_MENU_MODE_BORDERLESS, UI_MENU_MODE_FULLSCREEN};
        hotkey_step("XCX_FULLSCREEN", UI_MENU_FULLSCREEN, v, n);
    } else if (key == MENU_KEY_PRESENT) {
        static const char *const v[] = {"mailbox", "fifo", "immediate"};
        static const UiTextId n[] = {UI_MENU_PRESENT_MAILBOX, UI_MENU_PRESENT_VSYNC, UI_MENU_PRESENT_IMMEDIATE};
        hotkey_step("XCX_VK_PRESENT", UI_MENU_PRESENT, v, n);
    } else {
        const int tab = cfg_bool("XCX_CHEATS") ? TAB_CHEATS : TAB_GAME;
        if (open && g_tab == TAB_CHEATS) {
            set_open(0);
            open = false;
            return;
        }
        g_tab_request = tab;
        g_cheats_focus = frame + 3;   // once ImGui has put the cursor where a window that opens gets it
        set_open(1);
        open = true;
        rt_log("menu: key: %s", tab == TAB_CHEATS ? "Cheats tab" : "cheats are off, their switch on the Game tab");
    }
}

static void perf_draw(const MenuTarget *t, float scale) {
    if (upd_ui_live()) {   // the title screen's update card, flush with the 16:9 picture's left edge
        int r[4];
        gfx_fit_rect(16, 9, (int)t->width, (int)t->height, r);
        upd_ui_card(g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList(),
                    (float)r[0], (float)r[1], (float)r[3], g_pad_last);
    }
    if (TEST_HOOKS_ON()) plan_draw(scale), perf_step_draw(scale);
    if (g_perf_mode == 2) return perf_full_draw(t, scale);
    float w = (float)t->width;
    if (!g_perf_mode || !g_perf_text[0]) return;
    // with the menu open: under its window, over the dimming layout_menu drew before
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    ImFont *font = ImGui::GetFont();
    float font_size = ImGui::GetFontSize() * g_perf_scale;
    ImVec2 sz = font->CalcTextSizeA(font_size, FLT_MAX, 0, g_perf_text);
    float pad = 6 * scale * g_perf_scale;
    ImVec2 p(w - 12 * scale - sz.x - pad * 2, 12 * scale);   // the top right corner: the game's HUD leaves it empty
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + pad * 2, p.y + sz.y + pad * 2), IM_COL32(0, 0, 0, 150),
                      4 * scale * g_perf_scale);
    dl->AddText(font, font_size, ImVec2(p.x + pad, p.y + pad), IM_COL32(255, 255, 255, 235), g_perf_text);
}

// While the setup's shader seed is prepared in the background (gfx_shader_prepare_start): a small line in the top
// left corner, so a player who sees objects appear late knows why and that it ends. Nothing once it is done.
static bool prep_active(int *pct) {
    int64_t done = 0, total = 0;
    if (!gfx_shader_prepare_progress(&done, &total)) return false;
    *pct = total > 0 ? (int)(done * 100 / total) : 0;
    return true;
}

static void prep_draw(float scale, int pct) {   // pct < 0: not running
    if (pct < 0) return;
    char b[160];
    snprintf(b, sizeof b, menu_text(UI_MENU_OV_SHADER_PREPARE), pct > 99 ? 99 : pct);
    ImDrawList *dl = g_open.load(std::memory_order_relaxed) ? ImGui::GetBackgroundDrawList() : ImGui::GetForegroundDrawList();
    float fs = ImGui::GetFontSize() * 0.8f, pad = 5 * scale;
    ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0, b);
    ImVec2 p(12 * scale, 12 * scale);
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + pad * 2, p.y + sz.y + pad * 2), IM_COL32(0, 0, 0, 130), 4 * scale);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + pad, p.y + pad), IM_COL32(255, 255, 255, 210), b);
}

// The start notice of mods not applied (runtime/mod_whole.c, mod_whole_notice). A game update can make a mod the
// player turned on stop fitting, and the game then plays on without it, which looks like the mod broke. The game has
// no screen for a message of ours at start, so it is a line in the top left corner, as the shader line is, for
// NOTICE_SECONDS or until the F1 menu opens (whose Mods tab says more); shown once per build and set of such mods.
#define NOTICE_SECONDS 20
static char g_notice[400];
static uint64_t g_notice_until;
static bool g_notice_asked;

static bool notice_active(bool open) {
    if (!open && mod_boot_take_save_refused()) {   // a start without mods: over anything else the line says (mod_boot.h)
        snprintf(g_notice, sizeof g_notice, "%s", menu_text(UI_CAT_RESCUE_UNSAVED));
        g_notice_until = plat_now_ns() + NOTICE_SECONDS * 1000000000ull;
    // a load moved the party off land that isn't there now (runtime/mod_state.c): said once F1 is closed
    } else if (!open && mod_state_take_moved()) {
        snprintf(g_notice, sizeof g_notice, "%s", menu_text(UI_MODS_NOTICE_MOVED));
        g_notice_until = plat_now_ns() + NOTICE_SECONDS * 1000000000ull;
    } else if (!g_notice_asked) {
        if (open) return false;   // asked once F1 is closed: asking writes it down as shown
        char first[65];
        int n = mod_whole_notice(first, sizeof first);
        if (n < 0) return false;   // before the title screen: asked again next frame (two atomic reads)
        g_notice_asked = true;
        if (n == 0) return false;
        char name[96];
        snprintf(name, sizeof name, "%s", first);
        ModLibView *v = (ModLibView *)calloc(1, sizeof *v);   // its name as the Mods tab shows it
        if (v) {
            modlib_snapshot(v);
            for (int k = 0; k < v->count; k++)
                if (!strcmp(v->rows[k].id, first) && v->rows[k].name[0]) snprintf(name, sizeof name, "%s", v->rows[k].name);
            free(v);
        }
        if (n == 1) snprintf(g_notice, sizeof g_notice, menu_text(UI_MODS_NOTICE_ONE), name);
        else snprintf(g_notice, sizeof g_notice, menu_text(UI_MODS_NOTICE_MANY), n);
        g_notice_until = plat_now_ns() + NOTICE_SECONDS * 1000000000ull;
    }
    if (!g_notice[0]) return false;
    if (open || plat_now_ns() >= g_notice_until) {
        g_notice[0] = 0;
        return false;
    }
    return true;
}

static void notice_draw(float scale, float width, bool below) {   // below: under the shader line
    if (!g_notice[0]) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    float fs = ImGui::GetFontSize() * 0.85f, pad = 6 * scale, wrap = width * 0.45f;
    ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, wrap, g_notice);
    ImVec2 p(12 * scale, (below ? 12 + fs / scale + 22 : 12) * scale);
    dl->AddRectFilled(p, ImVec2(p.x + sz.x + pad * 2, p.y + sz.y + pad * 2), IM_COL32(60, 10, 10, 200), 4 * scale);
    dl->AddText(ImGui::GetFont(), fs, ImVec2(p.x + pad, p.y + pad), IM_COL32(255, 225, 220, 240), g_notice, nullptr,
                wrap);
}

// The Steam Deck Desktop Layout tip (runtime/deck_keys.h, #571). Steam sends Esc for B to a game it did not start, so
// B opens this menu instead of going back in the game's screens. The game has no screen for a message of ours, and the
// tip must be read while this menu is open (that same B opened it), so it is an overlay: a notice card (dark panel,
// amber strip, slanted right end), flush left at the bottom of the screen, in front of the game and the menu. It stays
// for DECK_TIP_SECONDS or until the menu it talks about closes.
#define DECK_TIP_SECONDS 20
static std::atomic<uint64_t> g_deck_tip_until{0};   // set by the SDL event thread, read and cleared by the render thread
static bool g_deck_tip_seen_open;

extern "C" void menu_deck_keys_tip(void) {
    rt_log("menu: Steam Deck without SteamGameId: B arrives as Esc (Steam's Desktop Layout); tip due");
    g_deck_tip_until.store(plat_now_ns() + DECK_TIP_SECONDS * 1000000000ull, std::memory_order_relaxed);
}

static bool deck_tip_active(bool open) {
    uint64_t until = g_deck_tip_until.load(std::memory_order_relaxed);
    if (!until) return false;
    if (plat_now_ns() >= until || (!open && g_deck_tip_seen_open)) {   // its time is up, or the menu closed again
        g_deck_tip_until.store(0, std::memory_order_relaxed);   // set once a run (deck_keys_tip_take): no race to lose
        return false;
    }
    if (open) g_deck_tip_seen_open = true;
    return true;
}

static void deck_tip_draw(float scale, float w, float h, bool open) {
    if (!deck_tip_active(open)) return;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const char *msg = menu_text(UI_DECK_DESKTOP_KEYS);
    float fs = ImGui::GetFontSize() * 0.85f, pad = 8 * scale, strip = 6 * scale, slant = 28 * h / 720;
    float left = w > h * 16 / 9 ? (w - h * 16 / 9) / 2 : 0;   // the 16:9 picture's left edge
    float wrap = fminf(w * 0.7f, 900 * scale);
    ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, wrap, msg);
    float x1 = left + strip + pad * 2 + sz.x, y1 = h - 10 * scale, y0 = y1 - sz.y - pad * 2;
    ImVec2 card[4] = {ImVec2(left, y0), ImVec2(x1 + slant, y0), ImVec2(x1, y1), ImVec2(left, y1)};
    dl->AddConvexPolyFilled(card, 4, IM_COL32(6, 12, 26, 232));
    dl->AddRectFilled(ImVec2(left, y0), ImVec2(left + strip, y1), IM_COL32(246, 178, 60, 255));
    dl->AddText(ImGui::GetFont(), fs, ImVec2(left + strip + pad, y0 + pad), IM_COL32(235, 240, 245, 255), msg, nullptr,
                wrap);
}

// What's new's Try it (ui/update_ui.cpp): F1 goes to that setting's or button's row, on whichever tab has it (focus_row_step, a few
// frames a tab). A row no tab draws (a setting another platform or Menu style hides) is given up on with a log line,
// and F1 goes back to the tab it was on.
static struct {
    char key[64];
    int tries;           // tabs tried, 0 idle
    int start;           // the tab it started on
    uint64_t next;       // the frame that looks whether the row was drawn
} g_try;
static void try_setting_stop(void) {   // mid-search: F1 is back on the tab it started on when it next shows
    if (!g_try.tries) return;
    opt_focus_key("");
    g_tab_request = g_try.start;
    g_try.tries = 0;
}
static void try_setting_tick(uint64_t frame, bool open) {
    if (!open) {
        try_setting_stop();   // F1 closed mid-search
        return;
    }
    if (const char *k = upd_ui_take_try()) {
        snprintf(g_try.key, sizeof g_try.key, "%s", k);
        g_try.tries = 0;
    } else if (!g_try.tries || frame < g_try.next) {
        return;
    }
    const int r = focus_row_step(g_try.key, &g_try.tries, &g_try.start);
    if (r > 0) rt_log("menu: what's new: %s found on the %s tab", g_try.key, kTabIds[g_tab]);
    else if (r < 0) rt_log("menu: what's new: no tab shows %s", g_try.key);
    else g_try.next = frame + 3;
}

extern "C" void menu_fonts_again(void) { g_font_scale = 0; }

extern "C" int menu_overlay_frame(uint64_t frame, const MenuTarget *t, const char **shot) {
    *shot = NULL;
    // the question before the mods start (mod_boot.h): no game yet, so nothing of it, of the mods or of the catalog may be
    // looked at
    const bool early = mod_boot_asks();
    static uint64_t early_frames;   // the game counts no frames yet, and a test plan goes by them
    if (early) early_frames++;
    frame += early_frames;
    if (!g_test.parsed) test_parse();
    if (g_test.next_set < g_test.n_sets && frame >= g_test.sets[g_test.next_set].frame) test_apply_sets(frame);
    if (g_test.report_at && frame >= g_test.report_at) {   // XCX_BUG_REPORT_TEST: the button's action, no folder opened
        rt_log("menu: test hook: frame %llu: bug report%s", (unsigned long long)frame,
               g_test.report_save ? " with the save" : "");
        g_test.report_at = 0;
        g_report_focus = 5;
        report_start(g_test.report_save, false);
    }
    if (g_perf_save.exchange(0)) cfg_save();
    perf_tick(plat_now_ns(), t);
    bool open = g_open.load(std::memory_order_relaxed);
    if (TEST_HOOKS_ON()) plan_frame(frame);
    if (!early) {
    catalog_window_text_poll();   // the catalog's search entry answered: it ends here, before the frame looks
    cat_queue_tick(plat_now_ms());   // the catalog's installs go on while it is closed
    if (!open) catalog_queue_menu_closed(), catalog_file_menu_closed();
    catalog_covers_frame();       // the catalog's covers: finished loads become textures, unused ones go
    if (g_catalog_close.exchange(0)) catalog_window_hide();
    }
    bool text = g_text.load(std::memory_order_acquire);
    int prep_pct = -1;
    if (early || !prep_active(&prep_pct)) prep_pct = -1;
    bool notice = !early && notice_active(open);
    if (!early) {
    registered_route(open,text);
    mod_screen_watch();
    upd_ui_tick(open);   // the title screen starts the day's update check; the title card's clock
    if (!open && !text && !g_failed_flag() && upd_ui_take_open()) {   // the first start on a new version: What's new
        set_open(1);                                                   // opens F1 for itself at the title screen
        open = true;
    }
    // a save that needs a mod which isn't running was picked: the menu opens for the question
    if (saves_ask_tick(open, text, g_failed_flag())) set_open(1), open = true;
    // --mod-catalog, once at the title screen: the catalog opens over F1 > Mods, where its B goes
    if (catalog_ask_open(open, text || g_failed_flag())) set_open(1), open = true, g_tab_request = TAB_MODS;
    try_setting_tick(frame, open);
    hotkey_tick(frame, open, text);
    }

    if(!open || text || g_failed_flag()){mod_ui_interaction(0);mod_data_pages_flush();}
#ifndef _WIN32
    if (!open) sdl_typing(0);   // closed from inside the search box: the frame below may end before it draws
#endif
    if (!open && !text) {
        if (g_save_pending) g_save_pending = opt_save_tick(1);   // closed: the last change goes to xcx.ini now
        if (g_test.at && !g_test.opened && frame >= g_test.at) {
            g_test.opened = frame;
            g_test.page = 0;
            g_tab_request = 0;
            set_open(1);
            open = true;
        } else if (!g_perf_mode && prep_pct < 0 && !notice && !deck_tip_active(open) && !spoils_panel_live() && !mod_toast_live() && !mod_boxes_live() && !mod_screen_live() && !feats_screen_live() && !feats_notice_live() && !key_note_live() && !upd_ui_live() &&
                   !spoils_panel_font_old() &&   // the names' font is made as the world loads, not at the first fight
                   !(TEST_HOOKS_ON() && (plan_in_step() || rt_perf_step_status(NULL, 0)))) {
            // nothing to show (no overlay, no preparation progress, no test plan or perf stepper box): the overlay
            // alone costs nothing
            if (TEST_HOOKS_ON()) plan_after_frame(false, shot);   // a plan's pictures and quit, also before any step
            return 0;
        }
    }
    if (g_failed_flag()) {
        feats_screen_close();   // nothing draws it: the game gets its input back
        set_open(0);
        if (TEST_HOOKS_ON()) plan_after_frame(false, shot);
        return 0;
    }
    uint64_t t0 = plat_now_ns();
    if (!g_ctx_ok) make_context();
    float scale = menu_scale(t->height);
    const char *game_lang = ui_text_lang(ov_language());
    if (!g_font_lang || strcmp(g_font_lang, menu_lang()) || strcmp(g_font_game_lang, game_lang) ||
        spoils_panel_font_old() || mod_screen_font_old(game_lang))
        g_font_scale = 0;   // the language or the battle spoils names changed, or a page has texts the font was not made for
    if (!vk_up(t) || (g_font_scale != scale && !fonts_up(scale))) {
        rt_log("menu: Dear ImGui Vulkan back end set-up failed; the menu stays closed");
        g_failed.store(1);
        feats_screen_close();
        mod_menu_support(-1);mod_menu_invalidate();mod_screen_no_overlay();
        mod_ui_interaction(0);
        set_open(0);
        return 0;
    }
    if (mod_screen_up()) spoils_panel_tiles();
    look::latch();   // the Menu style of this frame
    look::button_art(button_cap_draw);
    if (g_style_scale != scale) {
        g_base_scaled = g_base_style;
        g_base_scaled.ScaleAllSizes(scale);
        g_game_scaled = g_game_style;
        g_game_scaled.ScaleAllSizes(scale);
        g_style_scale = scale;
    }
    if (g_style_game != (int)look::on()) {   // the Menu style changes at once
        if (g_style_game >= 0) {   // changed while the menu runs (its own row, Reset all, xcx.ini): the two styles' tab
            if (g_tab_request < 0) g_tab_request = g_tab;   // bars keep the tab and the rows' ids apart, so the same tab
            g_focus_page = g_tab_request;                   // (or the one asked for) opens with its first row lit
        }
        g_style_game = look::on();
    }
    ImGui::GetStyle() = g_base_scaled;   // other windows (text entry, the F10 overlay, shader preparation) keep it
    list_gpus(t->instance);
    ImGuiIO &io = ImGui::GetIO();
    static bool row_entry_was;   // a button held as the entry closed counts once released, as when the menu opens
    if (row_entry_was && !coop_rows_waiting()) g_reset.store(1);
    row_entry_was = coop_rows_waiting();
    int reset = g_reset.exchange(0);
    if (reset) {
        io.ClearInputKeys();
        io.ClearInputMouse();
        if (text) ImGui::ClearActiveID();   // a new request must load its own initial text
        g_last_ns = 0;
        g_focus_page = g_tab_request >= 0 ? g_tab_request : g_tab;   // opening: the first row has the cursor
        if (GImGui->OpenPopupStack.Size) ImGui::ClosePopupToLevel(0, false);   // a confirmation left open on closing
        g_modal = false;
    }
    io.DisplaySize = ImVec2((float)t->width, (float)t->height);
    double dt = g_last_ns ? (t0 - g_last_ns) / 1e9 : 1 / 60.0;
    io.DeltaTime = (float)(dt < 1e-4 ? 1e-4 : dt > 0.1 ? 0.1 : dt);
    g_last_ns = t0;
    int pad = 0;
    const bool row_entry = coop_rows_waiting();   // its window on Windows leaves the menu up behind it
    if (!open && !text) {   // the overlay alone: no input reaches ImGui
    } else if (text) {
        drain_events(io);
        pad = text_pad(reset);
        if (int a = text_test(io)) pad = a;
    } else if (g_test.page < 0 && (!TEST_HOOKS_ON() || plan_takes_pad()) && !row_entry) {
        if (TEST_HOOKS_ON() && input_fake_pad_on()) {   // XCX_FAKE_PAD: only the fake pad and the plan's click,
            plat_mutex_lock(&ev_lock);                  // never the real keyboard and mouse of a background window
            ev_n = 0;
            plat_mutex_unlock(&ev_lock);
        } else {
            drain_events(io);
        }
        pad_events(io, reset);
        if (TEST_HOOKS_ON() && g_plan.ck_phase >= 1 && g_plan.ck_phase <= 3) {   // the plan's click, a step a frame
            if (g_plan.ck_phase == 1) io.AddMousePosEvent(g_plan.ck_x, g_plan.ck_y);
            else io.AddMouseButtonEvent(ImGuiMouseButton_Left, g_plan.ck_phase == 2);
            g_plan.ck_phase++;
        }
    } else {   // the test hook's pages and a running plan: the user's input in a background test window must not
               // change settings
        plat_mutex_lock(&ev_lock);
        ev_n = 0;
        plat_mutex_unlock(&ev_lock);
    }
    ImGui_ImplVulkan_NewFrame();
    ImGui::NewFrame();
    bool catalog = false;   // the mod catalog is up: a window over the whole game
    if (text) {
        plat_mutex_lock(&text_lock);
        int answer = layout_text(t->width, t->height, scale, pad);
        if (answer && !g_text_answer) {
            g_text_answer = answer;
            if (cfg_get("XCX_SWKBD_TEST")) {   // the test hook keeps the frame that answered
                static char path[512];
                const char *dir = cfg_get("XCX_MENU_TEST_DIR");
                snprintf(path, sizeof path, "%s/swkbd-test-%llu.png", dir ? dir : ".", (unsigned long long)frame);
                *shot = path;
            }
        }
        plat_mutex_unlock(&text_lock);
    } else if (open) {
        if (g_style_game) ImGui::GetStyle() = g_game_scaled;   // the Menu style is the menu's own
        bool kit_close = false;   // a box over F1 was answered, and the menu closes with it
        static bool boxed;   // the last frame drew the box about a mod folder in F1's place
        const bool was_boxed = boxed;
        boxed = false;
        if (g_quit.load()) layout_quit(t->width, t->height);
        else if (g_pads.load()) layout_pads(t->width, t->height);
        else if (early) catalog_hung_draw(scale);   // the question after a start that hung (ui/catalog_hung.h)
        // the box of a start without mods (ui/catalog_mods_off.h), and the safe start's (ui/catalog_safestart.h)
        else if (catalog_mods_off_draw(scale, &kit_close) || catalog_safestart_draw(scale, &kit_close)) {
            boxed = true;
            if (kit_close) set_open(0);
        } else if (saves_ask_box(scale, &kit_close)) {   // the question before a save loads (ui/saves_ask.h)
            boxed = true;
            if (kit_close) set_open(0);
        } else if (catalog_replace_draw(scale)) {   // an install would replace a mod folder (ui/catalog_replace.h)
            boxed = true;
        }
        // over the title screen What's new stands alone: F1 is open so that no press reaches the game, but isn't
        // drawn. The mod catalog draws in the place of both while it is shown: a mod's page opened from What's new too
        else if ((upd_ui_alone() && !catalog_window_shown()) || !(catalog = catalog_window_draw(scale))) {
            if (upd_ui_alone()) mod_ui_interaction(0);
            else {
                if (was_boxed && g_tab_request < 0) g_focus_page = g_tab;   // F1's window appears anew: its first row takes the cursor
                layout_menu(t->width, t->height, scale);
            }
            char version[96];
            menu_version(version, sizeof version);
            upd_ui_window(version, t->width, t->height, scale, g_pad_last);   // the update window over F1, while up
            upd_ui_whats_new(t->width, t->height, scale, g_pad_last);         // What's new, while up
            if (upd_ui_take_close()) set_open(0);   // What's new opened F1 for itself and was closed: F1 closes too
            // an item's Open: the Mod Catalog from the next frame, over F1 > Mods, where its B goes
            if (upd_ui_take_catalog() && g_open.load(std::memory_order_relaxed)) g_tab_request = TAB_MODS, catalog_window_show();
            // its contributors' link: F1 on Credits (not when F1 was closed the same frame: never carried to the next open)
            if (upd_ui_take_credits() && g_open.load(std::memory_order_relaxed)) g_tab_request = TAB_CREDITS;
            upd_ui_back_tick(g_tab, g_try.tries || g_tab_request >= 0);
        }
        ImGui::GetStyle() = g_base_scaled;
    }
    if (!early) {
    spoils_panel_draw((int)t->width, (int)t->height, open);
    mod_boxes_draw(t);
    feats_notice_draw(t);
    mod_screen_draw(t);
    mod_toast_draw(t);
    feats_screen_draw(t);   // over the HUD pieces above: the screen hides the game
    // the catalog's window lets a little through, and the pieces above are over the black it laid under itself: black once more
    if (catalog) ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2((float)t->width, (float)t->height), IM_COL32(0, 0, 0, 255));
    key_note_draw(t, frame);
    perf_draw(t, scale);
    prep_draw(scale, prep_pct);
    notice_draw(scale, (float)t->width, prep_pct >= 0);
    deck_tip_draw(scale, (float)t->width, (float)t->height, open);
    }
    ImGui::Render();
#ifndef _WIN32
    {   // typing into the menu's own text field (the mod catalog's search) and its text entry: SDL sends text only while
        // text input is on, which only the game's screen keyboard turned on (swkbd_sdl.c)
        sdl_typing(open && (text || io.WantTextInput));
    }
#endif
    if (open) g_save_pending = opt_save_tick(0);
    g_cost_ns += plat_now_ns() - t0;
    if (g_test.page >= 0 && frame >= g_test.opened + g_test.per_page * (uint64_t)(g_test.page + 1)) {
        static char path[512];   // this frame's image goes to a file; then the next tab, or the menu closes
        const char *dir = cfg_get("XCX_MENU_TEST_DIR");
        snprintf(path, sizeof path, "%s/menu-test-%llu-%d.png", dir ? dir : ".", (unsigned long long)frame, g_test.page);
        *shot = path;
        if (++g_test.page == TAB_COUNT) {
            g_test.page = -1;
            set_open(0);   // the next frame lays out nothing
        } else {
            g_tab_request = g_test.page;
        }
    }
    if (TEST_HOOKS_ON()) plan_after_frame(open, shot);
    return ImGui::GetDrawData()->TotalVtxCount > 0;
}

extern "C" void menu_overlay_draw(VkCommandBuffer cb) {
    uint64_t t0 = plat_now_ns();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cb);
    g_cost_ns += plat_now_ns() - t0;
    if (++g_cost_frames == 600) {
        rt_log("menu: %.3f ms CPU per open frame (layout and recording, mean of 600)", g_cost_ns / 600 / 1e6);
        g_cost_ns = g_cost_frames = 0;
    }
}
