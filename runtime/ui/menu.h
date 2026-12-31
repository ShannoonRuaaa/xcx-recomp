// The in-game menu (ui/menu.cpp, Dear ImGui) and its seams to the platform side: the window and its input (ui/menu_win.cpp
// on Windows, ui/menu_sdl.cpp with SDL), the gamepad (input_pad_read, input.h) and the present path
// (gfx_present.c). The menu core calls no window system: events come in through menu_event_*, the drawing happens in the
// present path's command buffer.
//
// F1 or Esc on the keyboard and Minus and Plus held together (consumed in poll_merged, input_menu_gate in input.h) open it;
// F1, Esc, B or "Continue" close it. While it is open the game gets no input (input_menu, input.h) and keeps running; the
// cursor is released from the mouse camera. Tabs Display, Graphics, Game, Sound, Controls and the rest (L / R or
// Q / E switch them) hold option rows (ui/option_rows.h) over the cfg settings; the bottom row has "Continue" and
// "Quit game".
// Test hooks (ui/menu.cpp): XCX_MENU_TEST=<frame>[:<frames per page>] opens the menu at that presented frame and saves
// one swapchain shot per tab into XCX_MENU_TEST_DIR; XCX_MENU_TEST_SET=<frame>:<key>=<value>[,...][;...] sets settings
// at given frames without input (SAVE=1 writes xcx.ini).
//
// Threads: the event functions are called by the window thread, menu_toggle by whichever thread polls the pad, the
// overlay functions by the present path under its lock. ImGui itself runs on the present path only.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- state, any thread
int menu_left_stick(float *x, float *y);  // the left stick (up +y); 1 while it holds a D-pad direction, as it does for the whole menu
int menu_is_open(void);
void menu_toggle(void);                   // F1 / Esc on the keyboard, Minus+Plus on the pad
void menu_escape(void);                   // Esc: closes the Feats screen when it is up, else menu_toggle
int menu_keys_off(void);                  // 1 while the menu's keys (F1, Esc, F10, F2, F3, F5, F6, the screenshot's) do nothing: XCX_FAKE_PAD runs
int menu_pad_last(void);                  // 1 when the caps show a pad's buttons, 0 the keyboard's keys (the present path)
int menu_mouse_last(void);                // 1 when a mouse button was the last thing pressed, not a key or a pad (the present path)
void menu_perf_cycle(void);               // F10: the performance overlay off, fps, full
// F3, F5 and F6: the Cheats tab (again closes the menu; with cheats off, their switch on the Game tab), the next display
// mode, the next presentation. They act at the next present, and not over a text entry, a prompt or a key being bound.
// MENU_KEY_SHOT, the Screenshot binding (input_shot_key, input_shot_pressed): a screenshot (screenshot.h), over a prompt too.
enum { MENU_KEY_CHEATS = 1, MENU_KEY_WINDOW, MENU_KEY_PRESENT, MENU_KEY_SHOT };
void menu_hotkey(int which);
void menu_pads_prompt(void);              // asks which controller plays on which half of the screen (coop_couch.h)
void menu_quit_prompt(void);              // L+R+ZL+ZR held on the pad: "Quit the game?" with No first
void menu_deck_keys_tip(void);            // the Steam Deck Desktop Layout tip (deck_keys.h), shown for a while

// ---- events from the window adapter, used only while the menu is open. key: an ImGuiKey; coordinates in pixels of the
// window's client area, which is the swapchain image.
void menu_event_key(int key, int down);
void menu_event_mouse_pos(float x, float y);
void menu_event_mouse_button(int button, int down);   // 0 left, 1 right, 2 middle
void menu_event_wheel(float dx, float dy);
void menu_event_focus(int focused);
void menu_event_text(const char *utf8);   // typed text (SDL_EVENT_TEXT_INPUT)
void menu_event_char16(unsigned c);       // one typed UTF-16 unit (Windows WM_CHAR)

// ---- the text entry (swkbd_sdl.c), any thread: while one is up the overlay shows a text field over the game instead of
// the menu, the events above go to it and menu_toggle does nothing. Someone must keep presenting meanwhile: for the
// applet's keyboard the game waits for the answer and presents nothing, so the entry's thread repeats the last frame
// (vk_present_repeat, vk.h); for the native screens' join entry (SwkbdRequest.game_presents) the game keeps presenting
// and the overlay draws the field in each of its presents, so nothing repeats. max_len and min_len count UTF-16 units
// (0: no limit); disabled and digits_only as swkbd_allowed (swkbd.h).
void menu_text_begin(const char *prompt, const char *initial, int max_len, int min_len, uint32_t disabled,
                     int digits_only);
// 0 while the entry is up; 1 OK with the text in out (UTF-8), -1 Cancel. A nonzero answer ends the entry.
int menu_text_poll(char *out, size_t cap);
int menu_text_active(void);

// ---- the overlay, drawn into the swapchain image after the game image (gfx_present.c, present lock held)
typedef struct {
    VkInstance instance;
    VkPhysicalDevice phys;
    VkDevice device;
    uint32_t queue_family;
    VkQueue queue;                        // submissions take vk_queue_lock
    VkFormat format;                      // of the swapchain image, a colour attachment
    uint32_t width, height;
    int image_w, image_h;                 // the game image this present shows (its crop)
    int scaler;                           // how the last present scaled it to the window: 0 not, 1 bilinear blit,
                                          // 2 FSR 1, 3 bilinear blit + RCAS
} MenuTarget;
// Lays out this frame's overlay; 1 when there is something to draw. frame: the presented frame (0 unknown). *shot: a
// path when the test hook wants this frame's swapchain image saved, else NULL. The first open starts ImGui's Vulkan
// back end and uploads the font. With the menu closed and nothing else on screen it costs two loads and a compare.
int menu_overlay_frame(uint64_t frame, const MenuTarget *t, const char **shot);
// Records the frame menu_overlay_frame laid out into cb, which is inside dynamic rendering on the image.
void menu_overlay_draw(VkCommandBuffer cb);
void menu_fonts_again(void);               // any thread, while nothing presents: the fonts are built anew at the next frame
void menu_vk_release(void);               // before the device goes away (gfx_window_release_vk)

// ---- what the menu asks of the platform side (gfx_window_win.c, gfx_window_sdl.c)
void gfx_window_apply_settings(void);     // XCX_FULLSCREEN or XCX_WINDOW_SIZE changed: the window follows
void gfx_window_request_close(void);      // as the window's close button: the process ends
int gfx_window_monitor_size(int *w, int *h);   // pixels of the monitor the window is on; 0 when unknown
double gfx_window_refresh_hz(void);            // its refresh rate (XCX_FPS_LIMIT=display); 0 when unknown
// The present mode the swapchain got, as a XCX_VK_PRESENT value ("fifo" when mailbox is missing); "" before the first
// swapchain. Any thread.
const char *gfx_window_present_mode(void);

#ifdef __cplusplus
}
#endif
