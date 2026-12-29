// Win32 adapter of the in-game menu: window messages to menu events (menu.h). The only Win32 code of the menu; the SDL3
// window has its own (ui/menu_sdl.cpp). Window thread.
//
// F1 opens and closes the menu, Esc opens it (with the menu open, Esc goes to the menu, which closes). Esc also releases
// the cursor (input_window_msg runs first; closing the menu gives the capture back). While the menu is open, its keys,
// the mouse and focus changes go to it; the game polls the keyboard on its own (input_win.c) and gets nothing while the
// menu is open (input_menu).
#include <windows.h>
#include <windowsx.h>

#include "imgui.h"

extern "C" {
#include "input.h"
#include "input_map.h"
#include "input_win.h"
#include "ui/menu.h"
}

// Every letter, by what the key says on the player's layout: a text field takes Ctrl+A, C, V, X, Y and Z
// (tests/menu_keys_test.py compares with what the pages read).
static ImGuiKey key_of(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') return (ImGuiKey)(ImGuiKey_A + (vk - 'A'));
    switch (vk) {
    case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow;
    case VK_LEFT: return ImGuiKey_LeftArrow;
    case VK_RIGHT: return ImGuiKey_RightArrow;
    case VK_RETURN: return ImGuiKey_Enter;
    case VK_SPACE: return ImGuiKey_Space;
    case VK_ESCAPE: return ImGuiKey_Escape;
    case VK_TAB: return ImGuiKey_Tab;
    case VK_BACK: return ImGuiKey_Backspace;
    case VK_DELETE: return ImGuiKey_Delete;   // clears a cell of the remapping rows
    case VK_HOME: return ImGuiKey_Home;
    case VK_END: return ImGuiKey_End;
    case VK_PRIOR: return ImGuiKey_PageUp;
    case VK_NEXT: return ImGuiKey_PageDown;
    case VK_SHIFT: return ImGuiKey_LeftShift;
    case VK_CONTROL: return ImGuiKey_LeftCtrl;
    default: return ImGuiKey_None;
    }
}

// Dear ImGui takes Ctrl and Shift from ImGuiMod_* key events only, so they go with every key, as in ui/menu_sdl.cpp. From
// GetKeyState, the state as of this message: a key let go in another window doesn't stay held. AltGr arrives as Ctrl+Alt
// and types letters (@ on a German keyboard), which a text field drops while Ctrl is held: no Ctrl then.
static void send_modifiers(void) {
    menu_event_key(ImGuiMod_Ctrl, GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0);
    menu_event_key(ImGuiMod_Shift, GetKeyState(VK_SHIFT) < 0);
}

extern "C" int menu_window_msg(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT *res) {
    (void)h;
    switch (m) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        // bit 30: auto-repeat
        // Esc with the menu open (opened by F1 too) is not a toggle here: it goes to the menu, which closes itself
        if (!(l & (1 << 30)) && !menu_keys_off() && (w == VK_F1 || (w == VK_ESCAPE && !menu_is_open()))) {
            if (w == VK_ESCAPE) menu_escape();   // Esc closes the Feats screen when it is up
            else menu_toggle();
            *res = 0;
            return 1;
        }
        // the Screenshot binding; Ctrl+F12 is the frame dump's (vk_dump.c)
        if (!(l & (1 << 30)) && !menu_keys_off()) {
            const int key = input_key_of_msg(w, l);
            if (input_shot_key(key) && !(key == KEY_F12 && GetKeyState(VK_CONTROL) < 0)) menu_hotkey(MENU_KEY_SHOT);
        }
        // F10, and F2 while no button is bound to it; F10 also kept from opening the window menu
        if (!menu_keys_off() && (w == VK_F10 || (w == VK_F2 && input_key_free(KEY_F2)))) {
            if (!(l & (1 << 30))) menu_perf_cycle();
            *res = 0;
            return 1;
        }
        // F3, F5, F6 while no button is bound to them; not with Alt
        if (m == WM_KEYDOWN && !menu_keys_off()) {
            int hot = w == VK_F3 && input_key_free(KEY_F3) ? MENU_KEY_CHEATS
                    : w == VK_F5 && input_key_free(KEY_F5) ? MENU_KEY_WINDOW
                    : w == VK_F6 && input_key_free(KEY_F6) ? MENU_KEY_PRESENT : 0;
            if (hot) {
                if (!(l & (1 << 30))) menu_hotkey(hot);
                *res = 0;
                return 1;
            }
        }
        [[fallthrough]];
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (!menu_is_open()) return 0;
        // A repeat of a key held since before the menu opened is no press in it; for the others ImGui makes its own repeats.
        if ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && (l & (1 << 30))) { *res = 0; return 1; }
        send_modifiers();
        if (ImGuiKey k = key_of(w)) menu_event_key(k, m == WM_KEYDOWN || m == WM_SYSKEYDOWN);
        return 0;   // F11 and the system keys keep working
    case WM_CHAR:   // typing into the menu's own text fields. The game's name entry is another window (swkbd_win.c)
        if (menu_is_open() && w >= 0x20) {
            // "/" by its character: it is on another key, or with Shift, on most layouts
            if (w == '/' && !(l & (1 << 30))) menu_event_key(ImGuiKey_Slash, 1), menu_event_key(ImGuiKey_Slash, 0);
            menu_event_char16((unsigned)w);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (menu_is_open()) menu_event_mouse_pos((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: {
        if (!menu_is_open()) return 0;
        int b = m == WM_LBUTTONDOWN || m == WM_LBUTTONUP ? 0 : m == WM_RBUTTONDOWN || m == WM_RBUTTONUP ? 1 : 2;
        int down = m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN;
        menu_event_mouse_pos((float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l));
        menu_event_mouse_button(b, down);
        return 0;
    }
    case WM_MOUSEWHEEL:
        if (menu_is_open()) menu_event_wheel(0, (float)GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA);
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        menu_event_focus(m == WM_SETFOCUS);
        return 0;
    }
    return 0;
}
