// Host input sampling (runtime/input.c, with input_win.c or input_sdl.c): SDL3 gamepad and the keyboard as one Switch npad.
#pragma once
#include <stdint.h>

// Bits of libnx HidNpadButton (A=0 B=1 X=2 Y=3 StickL=4 StickR=5 L=6 R=7 ZL=8 ZR=9 Plus=10 Minus=11 Left=12 Up=13 Right=14
// Down=15) and the stick directions (StickLLeft..Down 16-19, StickRLeft..Down 20-23, derived from the sticks).
// Sticks are -32767..32767, up is +y. XCX_INPUT=none reports no input. Callable from any thread.
void input_poll(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry);
// The same for host UI (the text entry): never blocked. input_block(1) while a text entry is open: input_poll then
// reports nothing; input_block(0) when it closes: nothing until all buttons and stick directions are released.
void input_poll_ui(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry);
void input_block(int on);
// The in-game menu (ui/menu.h): input_menu(1) when it opens (input_poll reports nothing, the cursor is released), (0) when
// it closes (nothing until every button and stick direction is released). Independent of input_block.
void input_menu(int open);
// A full screen of ours over the game (the Feats screen, feats.c): input_screen(1) while it is up (input_poll reports
// nothing; the cursor stays captured), (0) when it goes (nothing until every button and stick direction is released).
// Independent of input_block and input_menu.
void input_screen(int open);
// Two games on one computer (coop_couch.h): the controller this game uses from now on, and the other game's, as
// pad_choice.h writes them; "" for mine goes back to the first one. Any thread, also before the first poll.
void input_pad_choose(const char *mine, const char *other);
int input_keys_off(void);   // 1 while this game was given a controller: the keyboard and mouse are the other game's
int input_pad_here(void);   // 1 while this game has a controller open
// Every connected controller at once, for the prompt that asks who plays with which (ui/menu.cpp). input_pads_done
// lets go of them.
typedef struct {
    uint32_t dev;            // SDL's id: the same while it stays connected
    int held, back;          // any button held; its Back, View or Minus button held
    char name[64], choice[512];   // PAD_CHOICE_MAX (pad_choice.h)
} InputPad;
int input_pads_see(InputPad *out, int max);
void input_pads_done(void);
// The gamepad alone, for the menu: Switch button bits and the left stick (up +y). 0 without a connected gamepad.
// Minus+Plus combo and the neutral pad while the menu is open (input_map.c, window-system free): *held is the caller's memory
// of the combo, sticks are lx, ly, rx, ry. Returns 1 in the poll where the combo goes down (toggle the menu once).
int input_menu_gate(int *held, int menu_open, uint64_t *buttons, int32_t sticks[4]);
int input_overlay_gate(int *held, uint64_t *buttons);   // L3+R3: 1 in the poll both go down
int input_key_free(int key);   // 1 while no button is bound to that KEY_ id (input_map.h): the menu keys F2, F3, F5, F6 act
// L+R+ZL+ZR held for INPUT_QUIT_HOLD_NS: 1 once in the poll the hold is complete (the Quit Game prompt). The caller
// keeps *q, zeroed at first.
#define INPUT_QUIT_HOLD_NS 1000000000ull
typedef struct { int held, fired; uint64_t since; } InputQuitHold;
int input_quit_gate(InputQuitHold *q, uint64_t now_ns, uint64_t *buttons);
// The open gamepad for the F1 menu: its Switch buttons, the left stick, and how far the right stick is up (ry, up +; may
// be NULL). 0 without one.
int input_pad_read(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *ry);
// The Controls tab's stick view and calibration: the open gamepad's raw stick axes (lx, ly, rx, ry as SDL reports them,
// y down) and the sticks the game sees after XCX_STICK_DEADZONE_* and XCX_STICK_CENTER_* (lx, ly, rx, ry, up +y).
// 0 and zeros without a connected gamepad. Any thread.
int input_pad_sticks(int16_t raw[4], int32_t shaped[4]);
// Test hooks (test_hooks.h): XCX_FAKE_PAD's raw sticks from now on (lx, ly, rx, ry, y down; ends a wobble), and one axis (0..3, -1 none)
// alternating by +-amp every 3 frames on top of them. For ui/menu.cpp's test plan (XCX_MENU_TEST_CAL). Any thread.
void input_fake_pad_set(const int16_t ax[4]);
void input_fake_pad_wobble(int axis, int amp);
void input_fake_pad_plug(int on);   // 0 unplugs the fake pad, 1 plugs it back in
int input_fake_pad_on(void);        // 1 while XCX_FAKE_PAD's virtual gamepad stands in for the controllers
// Switch button `bit` (B_*) down (1) or up on the fake pad, through the physical button the layout and binds map
// to it; the PAD_* used, 0 if none (no fake pad, or nothing gives that button). Any thread.
int input_fake_pad_button(int bit, int down);
int input_script_done(void);   // 1 once XCX_INPUT_SCRIPT has no untimed press left (or no script)
// The gamepad layout in effect (PAD_LAYOUT_*, input_map.h; XCX_PAD_LAYOUT, live); -1 without a gamepad. Any thread.
int input_pad_layout(void);
// The label on a face button of the open gamepad (input_map.h PAD_SOUTH..PAD_NORTH, as SDL reports it); PAD_LABEL_NONE for another
// button, an unknown label or no gamepad. Any thread.
enum { PAD_LABEL_NONE, PAD_LABEL_A, PAD_LABEL_B, PAD_LABEL_X, PAD_LABEL_Y, PAD_LABEL_CROSS, PAD_LABEL_CIRCLE,
       PAD_LABEL_SQUARE, PAD_LABEL_TRIANGLE };
int input_pad_label(int pad);
// The menu's remapping rows (Controls tab). input_map_snapshot copies the tables in effect (after any changed XCX_BIND_* line).
// input_capture polls the keys, the mouse buttons and the gamepad for a press: reset 1 takes what is held now as the
// start (a held key counts once released and pressed again) and returns NONE; then it returns KEY or PAD with *id the
// key or pad id (input_map.h) pressed since the last call, or CANCEL for Esc. Keys count only while the game window is in front.
enum { INPUT_CAPTURE_NONE, INPUT_CAPTURE_KEY, INPUT_CAPTURE_PAD, INPUT_CAPTURE_CANCEL };
struct InputMap;   // input_map.h (not included here: swkbd_win.c has button names of its own)
void input_map_snapshot(struct InputMap *m);
int input_capture(int reset, int *id);
// The Screenshot binding (B_SCREENSHOT). input_shot_key: 1 for a key bound to it, asked by the window layers at each key
// press, so a tap shorter than a frame counts; takes no lock. input_shot_pressed: 1 in the first call that finds its
// gamepad or mouse button down, and passes changed bindings on to input_shot_key. One caller, once a present (ui/menu.cpp),
// so it works while the game reads no input.
int input_shot_key(int key);
int input_shot_pressed(void);
// The key id (input_map.h) of a WM_KEYDOWN's or WM_SYSKEYDOWN's wParam and lParam (input_win.c) or of an SDL scancode
// (input_sdl.c); 0 for none.
int input_key_of_msg(uintptr_t wparam, intptr_t lparam);
int input_key_of_scancode(int scancode);
// The character on a punctuation key (KEY_MINUS..KEY_GRAVE) in the keyboard layout in use, 0 for another key.
uint32_t input_key_char(int key);
// F8, the flight recorder's key (no KEY_ id), held while the game window is in front.
int input_flight_key(void);
// Ctrl+F12, the frame dump's capture key (vk_dump.c, XCX_DUMP_HOTKEY), held while the game window is in front.
int input_dump_key(void);

// Mouse camera and cursor (input_win.c, Win32 window thread). The window procedure calls input_window_msg first for raw
// mouse input, cursor hiding and confinement; it returns 1 with *res set when the message is handled. input_cursor_suspend(1)
// releases the cursor around an F11 window change, (0) captures it again once the client area has its new size.
void input_cursor_suspend(int on);
int input_cursor_released(void);   // Esc or a non-client activation released the cursor (probe)

// Rumble: SDL_RumbleGamepad on the open gamepad, low (heavy, left) and high (light, right) motor 0..65535 for ms
// milliseconds. 1 if a gamepad with rumble took it. Callable from any thread.
int input_rumble(uint16_t low, uint16_t high, uint32_t ms);
// Motor value for a normalised amplitude: pow(a, curve) * strength, saturated to 0..65535. Pure.
uint16_t rumble_motor(float a, float curve, float strength);
// XCX_RUMBLE_TRIGGERS=1: input_rumble also drives the impulse triggers (Xbox) with the high motor's value.
int input_rumble_triggers_enabled(void);

// Motion (XCX_MOTION=0 turns it off, live). input_motion_start starts the sensor thread once: every 4 ms it reads the
// gamepad's gyro and accelerometer (when it has them) and feeds motion_global(). Callable from any thread.
void input_motion_start(void);
// XCX_MOTION is not "0" (a live setting: read again when cfg_version changes). Off: the sensor reads at rest.
int input_motion_enabled(void);
// SDL sensor values (accelerometer m/s^2, gyro rad/s, SDL gamepad axes) to the Switch controller frame motion_feed
// takes (acceleration in G as gravity reads, rotation rad/s). The mapping is documented in input_win.c.
void input_motion_axes(const float sdl_acc[3], const float sdl_gyro[3], double acc_g[3], double gyro[3]);

// motion_fusion.c: nn::hid::SixAxisSensorState and the sensor fusion that produces it.
typedef struct {
    int64_t delta_ns, sampling;
    float acc[3], gyro[3], angle[3], dir[9];   // G, revolutions/s, revolutions, controller axes in the reference frame
    uint32_t attributes, reserved;             // bit 0 connected
} MotionState;
_Static_assert(sizeof(MotionState) == 0x60, "SixAxisSensorState ABI");
typedef struct MotionFusion MotionFusion;
MotionFusion *motion_new(void);
MotionFusion *motion_global(void);   // the gamepad's, fed by input_win.c
void motion_feed(MotionFusion *m, const double acc_g[3], const double gyro_rad_s[3], uint64_t now_ns);
int motion_read(MotionFusion *m, MotionState *out, int max, uint64_t now_ns);   // newest first; 0 = none in 200 ms
void motion_restart(MotionFusion *m);   // angle and direction start over at the next sample
enum { MOTION_CALIB_NONE, MOTION_CALIB_COLLECTING, MOTION_CALIB_DONE, MOTION_CALIB_FAILED, MOTION_CALIB_MOVED };
int motion_calibration_enabled(void);   // XCX_GYRO_CALIBRATION (live, default 1)
void motion_calibrate_start(MotionFusion *m, const char *pad, uint64_t now_ns);
int motion_calib_poll(MotionFusion *m, uint64_t now_ns);   // MOTION_CALIB_*; ends an attempt whose samples stopped
void motion_bias_load(MotionFusion *m);    // take the bias from xcx.ini (XCX_GYRO_BIAS_*)
void motion_bias_reset(MotionFusion *m);   // no bias and no attempt (another controller)
// The Controls tab's Calibrate gyro row: start a bias measurement on the open gamepad (starts the sensor thread when
// needed). 1 when an attempt started.
int input_motion_calibrate(void);
// What the Calibrate gyro row shows (MOTION_CALIB_*), and the name of the controller it measured; any thread.
int input_motion_calib_state(char *pad, size_t cap);
int input_gyro_calibration_enabled(void);   // motion_calibration_enabled()
