// SDL3 adapter of the in-game menu: the window's events to menu events (menu.h), as ui/menu_win.cpp does for Win32.
// Window thread (gfx_window_sdl.c's event loop, after input_sdl_event).
//
// F1 opens and closes the menu, Esc opens it (with the menu open, Esc goes to the menu, which closes). Esc also releases
// the cursor (input_sdl.c sees the event first; closing the menu gives the capture back). While the menu is open, its
// keys, the mouse and focus changes go to it; the game reads the keyboard through input_sdl.c and gets nothing while
// the menu is open (input_menu). Mouse positions come in window units and go to the menu in pixels.
#include <SDL3/SDL.h>

#include "imgui.h"

extern "C" {
#include "deck_keys.h"
#include "input.h"
#include "input_map.h"
#include "input_sdl.h"
#include "ui/menu.h"
}

// Every letter by what the key says on the player's layout, as in ui/menu_win.cpp; by its place on a layout without Latin
// letters.
static ImGuiKey key_of(const SDL_KeyboardEvent &e) {
    if (e.key >= 'a' && e.key <= 'z') return (ImGuiKey)(ImGuiKey_A + (e.key - 'a'));
    if (e.key > 0x7f && e.scancode >= SDL_SCANCODE_A && e.scancode <= SDL_SCANCODE_Z)
        return (ImGuiKey)(ImGuiKey_A + (e.scancode - SDL_SCANCODE_A));
    switch (e.scancode) {
    case SDL_SCANCODE_UP: return ImGuiKey_UpArrow;
    case SDL_SCANCODE_DOWN: return ImGuiKey_DownArrow;
    case SDL_SCANCODE_LEFT: return ImGuiKey_LeftArrow;
    case SDL_SCANCODE_RIGHT: return ImGuiKey_RightArrow;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return ImGuiKey_Enter;
    case SDL_SCANCODE_SPACE: return ImGuiKey_Space;
    case SDL_SCANCODE_ESCAPE: return ImGuiKey_Escape;
    case SDL_SCANCODE_TAB: return ImGuiKey_Tab;
    case SDL_SCANCODE_BACKSPACE: return ImGuiKey_Backspace;
    case SDL_SCANCODE_DELETE: return ImGuiKey_Delete;   // clears a cell of the remapping rows
    case SDL_SCANCODE_HOME: return ImGuiKey_Home;
    case SDL_SCANCODE_END: return ImGuiKey_End;
    case SDL_SCANCODE_PAGEUP: return ImGuiKey_PageUp;
    case SDL_SCANCODE_PAGEDOWN: return ImGuiKey_PageDown;
    case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT: return ImGuiKey_LeftShift;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_RCTRL: return ImGuiKey_LeftCtrl;
    default: return ImGuiKey_None;
    }
}

// A key event for the menu. Dear ImGui takes Ctrl and Shift from ImGuiMod_* key events only (the ImGuiKey_LeftCtrl event
// does not set them), so the modifiers go with every key from SDL's own state: Ctrl+V pastes and Shift+arrow selects,
// and Ctrl stays held when one of the two Ctrl keys is let go while the other is down.
static void send_key(const SDL_Event *e) {
    menu_event_key(ImGuiMod_Ctrl, (e->key.mod & SDL_KMOD_CTRL) != 0);
    menu_event_key(ImGuiMod_Shift, (e->key.mod & SDL_KMOD_SHIFT) != 0);
    if (e->type == SDL_EVENT_KEY_DOWN && e->key.repeat) return;   // as menu_window_msg: held since before the menu opened
    if (ImGuiKey k = key_of(e->key)) menu_event_key(k, e->type == SDL_EVENT_KEY_DOWN);
    // "/" by its character: it is on another key, or with Shift, on most layouts
    if (e->type == SDL_EVENT_KEY_DOWN && SDL_GetKeyFromScancode(e->key.scancode, e->key.mod, false) == '/')
        menu_event_key(ImGuiKey_Slash, 1), menu_event_key(ImGuiKey_Slash, 0);
}

extern "C" void menu_sdl_event(const SDL_Event *e) {
    float d = (float)gfx_window_sdl_density();
    bool text = menu_text_active(), ui = text || menu_is_open();   // ui: the mouse goes to the menu or the entry
    if (text) {   // a text entry (swkbd_sdl.c): every key and the typed text go to it, nothing toggles
        if (e->type == SDL_EVENT_TEXT_INPUT) {
            menu_event_text(e->text.text);
            return;
        }
        if (e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP) {
            send_key(e);
            return;
        }
    }
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        // Esc with the menu open (opened by F1 too) is not a toggle here: it goes to the menu, which closes itself
        if (!e->key.repeat && !menu_keys_off() && (e->key.scancode == SDL_SCANCODE_F1 ||
                               (e->key.scancode == SDL_SCANCODE_ESCAPE && !menu_is_open()))) {
            // A Deck's B arrives as Esc under Steam's Desktop Layout: the menu still opens, with a tip once (#571)
            if (e->key.scancode == SDL_SCANCODE_ESCAPE && deck_keys_tip_take()) menu_deck_keys_tip();
            if (e->key.scancode == SDL_SCANCODE_ESCAPE) menu_escape();   // Esc closes the Feats screen when it is up
            else menu_toggle();
            return;
        }
        // the Screenshot binding; Ctrl+F12 is the frame dump's (vk_dump.c)
        if (!e->key.repeat && !menu_keys_off() && !(e->key.scancode == SDL_SCANCODE_F12 && (e->key.mod & SDL_KMOD_CTRL)) &&
            input_shot_key(input_key_of_scancode(e->key.scancode)))
            menu_hotkey(MENU_KEY_SHOT);
        if (!menu_keys_off() &&
            (e->key.scancode == SDL_SCANCODE_F10 || (e->key.scancode == SDL_SCANCODE_F2 && input_key_free(KEY_F2)))) {
            if (!e->key.repeat) menu_perf_cycle();
            return;
        }
        // F3, F5, F6 while no button is bound to them; not with Alt
        if (!menu_keys_off() && !(e->key.mod & SDL_KMOD_ALT)) {
            const SDL_Scancode k = e->key.scancode;
            int hot = k == SDL_SCANCODE_F3 && input_key_free(KEY_F3) ? MENU_KEY_CHEATS
                    : k == SDL_SCANCODE_F5 && input_key_free(KEY_F5) ? MENU_KEY_WINDOW
                    : k == SDL_SCANCODE_F6 && input_key_free(KEY_F6) ? MENU_KEY_PRESENT : 0;
            if (hot) {
                if (!e->key.repeat) menu_hotkey(hot);
                return;
            }
        }
        [[fallthrough]];
    case SDL_EVENT_KEY_UP:
        if (!menu_is_open()) return;
        send_key(e);
        return;
    case SDL_EVENT_TEXT_INPUT:   // typing into the menu's own text fields (menu.cpp turns text input on for them)
        if (menu_is_open()) menu_event_text(e->text.text);
        return;
    case SDL_EVENT_MOUSE_MOTION:
        if (ui) menu_event_mouse_pos(e->motion.x * d, e->motion.y * d);
        return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (!ui) return;
        int b = e->button.button == SDL_BUTTON_LEFT ? 0 : e->button.button == SDL_BUTTON_RIGHT ? 1
              : e->button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
        if (b < 0) return;
        menu_event_mouse_pos(e->button.x * d, e->button.y * d);
        menu_event_mouse_button(b, e->type == SDL_EVENT_MOUSE_BUTTON_DOWN);
        return;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (ui) menu_event_wheel(e->wheel.x, e->wheel.y);
        return;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        menu_event_focus(e->type == SDL_EVENT_WINDOW_FOCUS_GAINED);
        return;
    }
}
