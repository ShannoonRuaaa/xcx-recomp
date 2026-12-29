// The keyboard's way into the F1 menu: runtime/ui/menu_win.cpp (built with -DWINDOW_MESSAGES, on Windows) or ui/menu_sdl.cpp (with
// the few SDL names of the header tests/menu_keys_test.py writes) and Dear ImGui, fed window messages or SDL events. The arguments
// are the keys the menu's pages read, by Dear ImGui's names without "ImGuiKey_". tests/menu_keys_test.py builds and runs it.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "imgui.h"
#include "../runtime/ui/menu_nav.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static bool ctrl, shift, alt;   // what the player holds
#ifdef WINDOW_MESSAGES
#include <windows.h>
static SHORT held(int vk) { return (vk == VK_CONTROL && ctrl) || (vk == VK_SHIFT && shift) || (vk == VK_MENU && alt) ? (SHORT)0x8000 : 0; }
#define GetKeyState held
#include "../runtime/ui/menu_win.cpp"
#else
#include "../runtime/ui/menu_sdl.cpp"
#endif

static bool is_open = true, entry_up = false;   // entry_up: the menu's text entry (the search, asked for by a pad)
extern "C" {
int menu_is_open(void) { return is_open; }
int menu_text_active(void) { return entry_up; }
int menu_keys_off(void) { return 0; }
void menu_toggle(void) {}
void menu_escape(void) {}
void menu_perf_cycle(void) {}
void menu_hotkey(int) {}
int input_key_free(int) { return 1; }
int input_shot_key(int) { return 0; }   // no key is bound to the screenshot here
int input_key_of_msg(uintptr_t, intptr_t) { return 0; }
int input_key_of_scancode(int) { return 0; }
void menu_event_key(int key, int down) { ImGui::GetIO().AddKeyEvent((ImGuiKey)key, down != 0); }
void menu_event_mouse_pos(float, float) {}
void menu_event_mouse_button(int, int) {}
void menu_event_wheel(float, float) {}
void menu_event_focus(int on) { ImGui::GetIO().AddFocusEvent(on != 0); }
void menu_event_char16(unsigned c) { ImGui::GetIO().AddInputCharacterUTF16((ImWchar16)c); }
void menu_event_text(const char *t) { ImGui::GetIO().AddInputCharactersUTF8(t); }
}

// A key: Dear ImGui's name for it, and what the window system calls it. Letters are found by themselves.
struct Key { const char *name; int code; };
#ifdef WINDOW_MESSAGES
static const Key kKeys[] = {{"UpArrow", VK_UP}, {"DownArrow", VK_DOWN}, {"LeftArrow", VK_LEFT}, {"RightArrow", VK_RIGHT}, {"Enter", VK_RETURN},
    {"Space", VK_SPACE}, {"Escape", VK_ESCAPE}, {"Tab", VK_TAB}, {"Backspace", VK_BACK}, {"Delete", VK_DELETE}, {"Home", VK_HOME},
    {"End", VK_END}, {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"Slash", VK_OEM_2}};
static void key(int code, bool down, bool repeat = false) {
    LRESULT res;
    menu_window_msg(NULL, down ? WM_KEYDOWN : WM_KEYUP, (WPARAM)code, down ? 1 | (repeat ? 1 << 30 : 0) : (LPARAM)0xC0000001, &res);
}
static void text(const char *t) {
    LRESULT res;
    for (; *t; t++) menu_window_msg(NULL, WM_CHAR, (WPARAM)(unsigned char)*t, 1, &res);
}
static void focus(bool on) { LRESULT res; menu_window_msg(NULL, on ? WM_SETFOCUS : WM_KILLFOCUS, 0, 0, &res); }
static int letter(char c) { return c; }
enum { SEVEN = '7', CONTROL = VK_CONTROL };
#else
extern "C" {
double gfx_window_sdl_density(void) { return 1; }
int deck_keys_tip_take(void) { return 0; }
void menu_deck_keys_tip(void) {}
}
static SDL_Keycode said[SDL_SCANCODE_COUNT];   // what each key says on the layout
static SDL_Keycode said_shift[SDL_SCANCODE_COUNT];
SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode sc, SDL_Keymod mod, bool) { return mod & SDL_KMOD_SHIFT ? said_shift[sc] : said[sc]; }
static const Key kKeys[] = {{"UpArrow", SDL_SCANCODE_UP}, {"DownArrow", SDL_SCANCODE_DOWN}, {"LeftArrow", SDL_SCANCODE_LEFT},
    {"RightArrow", SDL_SCANCODE_RIGHT}, {"Enter", SDL_SCANCODE_RETURN}, {"Space", SDL_SCANCODE_SPACE}, {"Escape", SDL_SCANCODE_ESCAPE},
    {"Tab", SDL_SCANCODE_TAB}, {"Backspace", SDL_SCANCODE_BACKSPACE}, {"Delete", SDL_SCANCODE_DELETE}, {"Home", SDL_SCANCODE_HOME},
    {"End", SDL_SCANCODE_END}, {"PageUp", SDL_SCANCODE_PAGEUP}, {"PageDown", SDL_SCANCODE_PAGEDOWN}, {"Slash", SDL_SCANCODE_SLASH}};
static void key(int code, bool down, bool repeat = false) {
    SDL_Event e = {};
    e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.scancode = (SDL_Scancode)code, e.key.key = said[code], e.key.repeat = repeat;
    e.key.mod = (SDL_Keymod)((ctrl ? SDL_KMOD_CTRL : 0) | (shift ? SDL_KMOD_SHIFT : 0));
    menu_sdl_event(&e);
}
static void text(const char *t) {
    SDL_Event e = {};
    e.type = SDL_EVENT_TEXT_INPUT, e.text.text = t;
    menu_sdl_event(&e);
}
static void focus(bool on) { SDL_Event e = {}; e.type = on ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST; menu_sdl_event(&e); }
static int letter(char c) { return SDL_SCANCODE_A + (c - 'A'); }
enum { SEVEN = SDL_SCANCODE_7, CONTROL = SDL_SCANCODE_LCTRL };
#endif

static ImGuiKey named(const std::string &name) {
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; k++)
        if (name == ImGui::GetKeyName((ImGuiKey)k)) return (ImGuiKey)k;
    return ImGuiKey_None;
}
static int code_of(const std::string &name) {
    if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z') return letter(name[0]);
    for (const Key &k : kKeys)
        if (name == k.name) return k.code;
    return -1;
}

static bool field;         // a text field is on the page and has the keyboard
static char typed[64];
static std::string clip;
// Some frames, as many as a press needs. Returns how often k was pressed in them; with_ctrl: how often while Ctrl was held.
static int frames(ImGuiKey k = ImGuiKey_None, int *with_ctrl = NULL) {
    int n = 0;
    for (int i = 0; i < 8; i++) {
        ImGui::NewFrame();
        ImGui::Begin("menu");
        if (k != ImGuiKey_None && ImGui::IsKeyPressed(k, false)) n++, with_ctrl ? *with_ctrl += ImGui::GetIO().KeyCtrl : 0;
        if (field) {
            if (!ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
            ImGui::InputText("##field", typed, sizeof typed);
        }
        ImGui::End();
        ImGui::Render();
    }
    return n;
}
static int press(int code, ImGuiKey k, const char *says = NULL, int *with_ctrl = NULL) {
    key(code, true);
    if (says) text(says);
    const int n = frames(k, with_ctrl);
    key(code, false);
    return n + frames(k, with_ctrl);
}
static void with_ctrl(char c) {
    ctrl = true, key(CONTROL, true);
    press(letter(c), ImGuiKey_None);
    ctrl = false, key(CONTROL, false);
    frames();
}

int main(int argc, char **argv) {
    ImGui::CreateContext();
    menu_nav_setup();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 800), io.DeltaTime = 1 / 60.0f, io.IniFilename = NULL;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = [](ImGuiContext *, const char *t) { clip = t; };
    ImGui::GetPlatformIO().Platform_GetClipboardTextFn = [](ImGuiContext *) { return clip.c_str(); };
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
#ifndef WINDOW_MESSAGES
    for (int i = 0; i < 26; i++) said[SDL_SCANCODE_A + i] = 'a' + i;
    said[SDL_SCANCODE_SLASH] = '/', said[SDL_SCANCODE_7] = '7', said_shift[SDL_SCANCODE_7] = '/';   // Shift+7 as on a German keyboard
#endif
    frames();

    // every key a page reads gets through, once
    for (int i = 1; i < argc; i++) {
        const int code = code_of(argv[i]), n = code < 0 ? -1 : press(code, named(argv[i]), strcmp(argv[i], "Slash") ? NULL : "/");
        if (n != 1) printf("FAIL %s, read by the menu: %s\n", argv[i], n < 0 ? "this check knows no such key" : "it doesn't get there"), failures++;
    }

    // "/" by its character, each time; a held one counts once
    shift = true;
    CHECK(press(SEVEN, ImGuiKey_Slash, "/") == 1 && press(SEVEN, ImGuiKey_Slash, "/") == 1);
    shift = false;
    // a key held since before the menu opened only repeats: no press
    is_open = false, key(letter('M'), true), is_open = true;
    key(letter('M'), true, true);
    CHECK(frames(ImGuiKey_M) == 0);
    key(letter('M'), false), frames();
    // closed: nothing gets in
    is_open = false;
    CHECK(press(letter('M'), ImGuiKey_M) == 0);
    is_open = true;

    // Ctrl is there with the key, and gone when it was let go in another window
    int held_too = 0;
    ctrl = true, key(CONTROL, true);
    CHECK(press(letter('F'), ImGuiKey_F, NULL, &held_too) == 1 && held_too == 1);
    focus(false), frames();
    CHECK(!io.KeyCtrl);
    ctrl = false, focus(true), frames();
    held_too = 0;
    CHECK(press(letter('M'), ImGuiKey_M, NULL, &held_too) == 1 && !held_too);

    // a text field: what is typed is text, and the usual keys work
    field = true, frames();
    for (const char *c = "zimfuch"; *c; c++) press(letter((char)(*c - 32)), ImGuiKey_None, std::string(1, *c).c_str());
    CHECK(!strcmp(typed, "zimfuch"));
    with_ctrl('A'), with_ctrl('C');
    CHECK(clip == "zimfuch" && !strcmp(typed, "zimfuch"));
    clip.clear(), with_ctrl('X');
    CHECK(clip == "zimfuch" && !typed[0]);
    with_ctrl('V'), with_ctrl('V');
    CHECK(!strcmp(typed, "zimfuchzimfuch"));
    with_ctrl('Z');
    CHECK(!strcmp(typed, "zimfuch"));
    with_ctrl('Y');
    CHECK(!strcmp(typed, "zimfuchzimfuch"));
    // the menu's text entry, opened by a pad, over the open menu: a real keyboard types and moves in it as in a field
    entry_up = true, with_ctrl('A'), with_ctrl('X');
    for (const char *c = "boss"; *c; c++) press(letter((char)(*c - 32)), ImGuiKey_None, std::string(1, *c).c_str());
    press(code_of("Space"), ImGuiKey_None, " "), press(letter('Q'), ImGuiKey_None, "q"), press(letter('E'), ImGuiKey_None, "e");
    CHECK(!strcmp(typed, "boss qe"));
    press(code_of("Backspace"), ImGuiKey_None), press(code_of("Home"), ImGuiKey_None), press(code_of("Delete"), ImGuiKey_None);
    press(code_of("RightArrow"), ImGuiKey_None), press(letter('A'), ImGuiKey_None, "a"), press(code_of("End"), ImGuiKey_None);
    press(code_of("LeftArrow"), ImGuiKey_None), press(letter('X'), ImGuiKey_None, "x");
    CHECK(!strcmp(typed, "oass xq"));
    CHECK(press(code_of("Enter"), ImGuiKey_Enter) == 1);
    frames();
    CHECK(press(code_of("Escape"), ImGuiKey_Escape) == 1);
    // opened by a pad's button (the catalog's search), then the keyboard: the first key ended the game (menu_nav.h)
    for (const ImGuiKey pad : {ImGuiKey_GamepadFaceLeft, ImGuiKey_GamepadFaceUp}) {
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.AddKeyEvent(pad, true), frames(), io.AddKeyEvent(pad, false), frames();
        for (const char *k : {"DownArrow", "Enter", "Space", "LeftArrow"}) press(code_of(k), ImGuiKey_None);
        with_ctrl('A'), press(letter('K'), ImGuiKey_None, "k");
        CHECK(!strcmp(typed, "k"));
    }
    io.BackendFlags &= ~ImGuiBackendFlags_HasGamepad;
    entry_up = false;
#ifdef WINDOW_MESSAGES
    // AltGr+Q types @ on a German keyboard: Windows says Ctrl and Alt
    with_ctrl('A'), with_ctrl('X');
    ctrl = alt = true, press('Q', ImGuiKey_None, "@"), ctrl = alt = false;
    CHECK(!strcmp(typed, "@"));
#else
    field = false, frames();
    // French: the key where Q is says A; Russian: no Latin letter on it, so its place counts
    said[SDL_SCANCODE_Q] = 'a';
    CHECK(press(SDL_SCANCODE_Q, ImGuiKey_A) == 1 && press(SDL_SCANCODE_Q, ImGuiKey_Q) == 0);
    said[SDL_SCANCODE_E] = 0x443;
    CHECK(press(SDL_SCANCODE_E, ImGuiKey_E) == 1);
    said[SDL_SCANCODE_M] = ',';
    CHECK(press(SDL_SCANCODE_M, ImGuiKey_M) == 0);
#endif
    puts(failures ? "failed" : "ok");
    return failures != 0;
}
