// Host input for nn::hid (runtime/ov_input.c): an SDL3 gamepad (no SDL window needed), the keyboard and the mouse,
// merged into Switch npad button bits and stick axes. Button order follows libnx HidNpadButton (ISC). The key and pad
// bindings are the tables in input_map.c (xcx.ini overrides them). The keyboard and the mouse come from the window
// system's back end (input_wsys.h: input_win.c with Win32, input_sdl.c with SDL), which also owns the cursor capture.
// Keys and their map: docs/controls.md.
// The gamepad also rumbles (input_rumble) and, when it has a gyro and an accelerometer, feeds the six-axis sensor from a
// thread of its own (input_motion_start). Every SDL call on the gamepad is made under `lock`.
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "cfg.h"
#include "cheats.h"
#include "gfx.h"
#include "host.h"
#include "input.h"
#include "input_glyphs.h"
#include "input_map.h"
#include "input_wsys.h"
#include "test_hooks.h"
#include "nvn_api.h"
#include "pad_choice.h"
#include "ui/menu.h"
#include "vk.h"
#include "platform/platform.h"

enum { STICK_MAX = 32767, STICK_DIR = 16384, TRIGGER_ON = 16384, RESCAN_MS = 1000 };

static PlatMutex lock = PLAT_MUTEX_INIT;
static int state;                    // 0 not started, 1 running, -1 disabled or SDL failed
static GlyphIntent glyph_intent;
static int glyph_family;
static GlyphIntentSample glyph_sample;
static volatile int32_t g_block, g_menu, g_screen;   // g_screen: input_screen, the same states as g_menu
static SDL_Gamepad *pad;
static uint64_t next_scan;
static int pad_rumble;               // the open gamepad has rumble motors
static volatile int32_t pad_labels[4];  // ... and the labels of its south, east, west, north buttons (PAD_LABEL_*), any thread
static int pad_east_a;               // ... and labels its east face button A (Nintendo layout under XCX_PAD_LAYOUT=auto)
static int pad_layout = -1;          // PAD_LAYOUT_* in effect for the open gamepad, -1 to pick again; live (cfg_version)
static unsigned pad_layout_seen;
static volatile int32_t pad_layout_shown = -1;   // pad_layout for the menu (any thread), -1 without a gamepad
static SDL_JoystickID sensor_pad;    // the gamepad whose sensors the motion thread set up, 0 none
static int sensor_ok;                // ... and it has both sensors, enabled
static int motion_thread;            // 0 not started, 1 running, -1 off (XCX_MOTION=0, no SDL)

// SDL buttons of the gamepad inputs (input_map.h PAD_*), by position; PAD_ZL and PAD_ZR are the triggers (axes) and have none.
static const SDL_GamepadButton pad_sdl[PAD_COUNT] = {
    [PAD_SOUTH] = SDL_GAMEPAD_BUTTON_SOUTH, [PAD_EAST] = SDL_GAMEPAD_BUTTON_EAST, [PAD_WEST] = SDL_GAMEPAD_BUTTON_WEST,
    [PAD_NORTH] = SDL_GAMEPAD_BUTTON_NORTH, [PAD_LSTICK] = SDL_GAMEPAD_BUTTON_LEFT_STICK,
    [PAD_RSTICK] = SDL_GAMEPAD_BUTTON_RIGHT_STICK, [PAD_L] = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    [PAD_R] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, [PAD_START] = SDL_GAMEPAD_BUTTON_START, [PAD_BACK] = SDL_GAMEPAD_BUTTON_BACK,
    [PAD_DPAD_LEFT] = SDL_GAMEPAD_BUTTON_DPAD_LEFT, [PAD_DPAD_UP] = SDL_GAMEPAD_BUTTON_DPAD_UP,
    [PAD_DPAD_RIGHT] = SDL_GAMEPAD_BUTTON_DPAD_RIGHT, [PAD_DPAD_DOWN] = SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    [PAD_SHARE] = SDL_GAMEPAD_BUTTON_MISC1, [PAD_PADDLE_R1] = SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1,
    [PAD_PADDLE_L1] = SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, [PAD_PADDLE_R2] = SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2,
    [PAD_PADDLE_L2] = SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, [PAD_TOUCHPAD] = SDL_GAMEPAD_BUTTON_TOUCHPAD,
};

// XCX_INPUT_SCRIPT=<file>: lines "<frame> <button> [hold]" or "<frame> LSTICK|RSTICK <x> <y> [hold]", ORed into the real input.
// <frame> and its hold are 60 Hz ticks of game time since the first present (frame_step_ticks: presents at 60 fps), so
// the title menus get the presses at the same game time at any frame limit. A line "@<ms> ..." is timed instead: <ms>
// and its hold are milliseconds of the world clock (frame_step_world_us, display-interval game time since the first
// present), so it lands at the same game time at any frame rate. A timed event shorter than a frame is applied once.
// In a script with timed lines (a recording) the untimed ones stop once the world clock starts (w >= 0).
// A button line may end in "every <ticks> until world" (test boots: tools/input/load_save_fast.txt): the press
// repeats every <ticks> from <frame> until the game starts reading the world's files (test_world_loaded, which turns
// on when the save load begins), like a player pressing A through the title until it loads; presses the title isn't
// ready for are ignored as a controller's would be. Saves most of the fixed script's waits.
// at, hold: ticks, or microseconds of the world clock when timed. every: repeat period in ticks (0 = once).
typedef struct { uint64_t at, hold, every; int bit, stick, timed, until_world, stopped; int32_t x, y; int logged; char text[48]; } ScriptEv;
static const struct { const char *name; int bit; } script_buttons[] = {
    {"A", B_A}, {"B", B_B}, {"X", B_X}, {"Y", B_Y}, {"LCLICK", B_STICK_L}, {"RCLICK", B_STICK_R}, {"L", B_L}, {"R", B_R},
    {"ZL", B_ZL}, {"ZR", B_ZR}, {"PLUS", B_PLUS}, {"MINUS", B_MINUS}, {"LEFT", B_LEFT}, {"UP", B_UP}, {"RIGHT", B_RIGHT}, {"DOWN", B_DOWN},
};
static ScriptEv *script_ev;
static int script_n, script_state;   // 0 not loaded, 1 loaded
static int script_mixed;             // the script has timed lines: its untimed ones end where the world clock starts

static void script_load(void) {
    script_state = 1;
    const char *path = cfg_get("XCX_INPUT_SCRIPT");
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) { rt_log("input: cannot open XCX_INPUT_SCRIPT %s", path); return; }
    char line[256];
    int cap = 0, ln = 0;
    while (fgets(line, sizeof line, f)) {
        ln++;
        char *h = strchr(line, '#');
        if (h) *h = 0;
        char name[32];
        double at;
        int off = 0, timed = line[0] == '@';
        if (sscanf(line + timed, "%lf %31s%n", &at, name, &off) < 2 || at < 0) continue;
        off += timed;
        double unit = timed ? 1000.0 : 1.0;   // ms to us, or presents
        ScriptEv e = {.at = (uint64_t)(at * unit + 0.5), .hold = timed ? 66667 : 4, .bit = -1, .timed = timed};
        long a, b;
        double c;
        if (!strcmp(name, "LSTICK") || !strcmp(name, "RSTICK")) {
            int n = sscanf(line + off, "%ld %ld %lf", &a, &b, &c);
            if (n < 2) { rt_log("input: script line %d: %s needs x y [hold]", ln, name); continue; }
            e.stick = name[0] == 'L' ? 1 : 2; e.x = (int32_t)a; e.y = (int32_t)b;
            if (n >= 3 && c > 0) e.hold = (uint64_t)(c * unit + 0.5);
            snprintf(e.text, sizeof e.text, "%s %d %d", name, e.x, e.y);
        } else {
            for (size_t i = 0; i < sizeof script_buttons / sizeof *script_buttons; i++)
                if (!strcmp(name, script_buttons[i].name)) e.bit = script_buttons[i].bit;
            if (e.bit < 0) { rt_log("input: script line %d: unknown button %s", ln, name); continue; }
            if (sscanf(line + off, "%lf", &c) == 1 && c > 0) e.hold = (uint64_t)(c * unit + 0.5);
            const char *ev = strstr(line + off, "every");
            long per = 0;
            if (!timed && ev && sscanf(ev, "every %ld", &per) == 1 && per > (long)e.hold) {
                e.every = (uint64_t)per;
                e.until_world = strstr(ev, "until world") != NULL;
            }
            snprintf(e.text, sizeof e.text, "%s%s", name, e.every ? " (repeated)" : "");
        }
        if (script_n == cap) {
            cap = cap ? cap * 2 : 32;
            script_ev = realloc(script_ev, (size_t)cap * sizeof *script_ev);
            if (!script_ev) { script_n = 0; fclose(f); return; }
        }
        script_ev[script_n++] = e;
        script_mixed |= timed;
    }
    fclose(f);
    rt_log("input: script %s, %d events", path, script_n);
}

// Test hook (ui/menu.cpp, the plan's "scriptdone" line): 1 once every untimed XCX_INPUT_SCRIPT event has ended,
// or there is no script. Timed (@ms) events belong to the world clock and don't count.
int input_script_done(void) {
    plat_mutex_lock(&lock);
    if (!script_state) script_load();
    uint64_t tick = frame_step_ticks();
    int done = 1;
    for (int i = 0; i < script_n; i++) {
        const ScriptEv *e = &script_ev[i];
        // an "every" line counts as done once the save loads (until world) or after its first press (it repeats for
        // the whole run otherwise, and a plan's scriptdone would never end)
        int pending = e->every && e->until_world ? !test_world_loaded() : !e->timed && tick < e->at + e->hold;
        if (pending) done = 0;
    }
    plat_mutex_unlock(&lock);
    return done;
}

// With XCX_FAKE_PAD on, the script drives the virtual gamepad instead of being merged into the result, from the next
// poll on: its LSTICK/RSTICK lines move the raw sticks (fake_apply), so they go through SDL, the deadzone, the center
// and the shaping like a controller's sticks, and its button lines press the physical buttons (fake_buttons), so they
// go through SDL, the layout and the binds like a controller's presses.
static int fake_state;                      // XCX_FAKE_PAD: 0 not set up, 1 on, -1 off (fake_start)
static int32_t fake_script[2][2];           // the script's sticks this poll, raw SDL axes (y down)
static int fake_script_on[2];               // ... and whether a stick line holds each stick
static SDL_Joystick *fake_joy;
static uint8_t fake_held[sizeof script_buttons / sizeof *script_buttons];   // PAD_* each script button holds down, 0 none
static int fake_press(int bit, int down);
static void fake_write(int p, int down);

// Under lock: the script buttons held this poll (Switch bits), pressed and released on the virtual gamepad as they
// change. A release lets go of the physical button that was pressed, even if a bind changed in between. Presses on one
// physical button share it: the script, a plan's button line, or two script buttons bound to it. Either one's release
// lets go of both, so a hold can end early, but no press is ever left down.
static void fake_buttons(uint64_t want) {
    static uint32_t unbound_logged;
    for (size_t i = 0; i < sizeof script_buttons / sizeof *script_buttons; i++) {
        int bit = script_buttons[i].bit, down = (want >> bit & 1) != 0;
        if (down && !fake_held[i]) {
            fake_held[i] = (uint8_t)fake_press(bit, 1);
            // without fake_joy the pad is unplugged, not unbound: no log, and the press follows once it is back
            if (!fake_held[i] && fake_joy && !(unbound_logged & 1u << i)) {
                unbound_logged |= 1u << i;
                rt_log("input: script: no gamepad button is bound to %s; the press does nothing", script_buttons[i].name);
            }
        } else if (!down && fake_held[i]) {
            fake_write(fake_held[i], 0);
            fake_held[i] = 0;
        }
    }
}

static void script_apply(uint64_t *b, int32_t sl[2], int32_t sr[2]) {
    if (!script_state) script_load();
    if (!script_n) return;
    fake_script_on[0] = fake_script_on[1] = 0;
    uint64_t buttons = 0;
    uint64_t fr = __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED), tick = frame_step_ticks();
    int64_t w = frame_step_world_us();
    for (int i = 0; i < script_n; i++) {
        ScriptEv *e = &script_ev[i];
        if (e->timed ? w < 0 : script_mixed && w >= 0) continue;
        uint64_t now = e->timed ? (uint64_t)w : tick;
        if (e->every) {
            if (e->stopped || now < e->at) continue;
            if (e->until_world && test_world_loaded()) {
                e->stopped = 1;
                rt_log("input: script frame %llu tick %llu: %s stops: the world is loading", (unsigned long long)fr,
                       (unsigned long long)tick, e->text);
                continue;
            }
            if ((now - e->at) % e->every >= e->hold) continue;
        } else if (now < e->at || (now >= e->at + e->hold && (e->logged || !e->timed))) continue;
        if (!e->logged) {
            e->logged = 1;
            if (e->timed) rt_log("input: script frame %llu at %.1f ms: %s", (unsigned long long)fr, w / 1000.0, e->text);
            else rt_log("input: script frame %llu tick %llu: %s", (unsigned long long)fr, (unsigned long long)tick, e->text);
        }
        if (e->stick && fake_state == 1) {   // through the virtual gamepad (the script's y is up, SDL's down)
            fake_script_on[e->stick - 1] = 1;
            fake_script[e->stick - 1][0] = e->x;
            fake_script[e->stick - 1][1] = -e->y;
        } else if (e->stick) { int32_t *s = e->stick == 1 ? sl : sr; s[0] = e->x; s[1] = e->y; }
        else buttons |= 1ull << e->bit;
    }
    if (TEST_HOOKS_ON() && fake_state == 1) fake_buttons(buttons);
    else *b |= buttons;
}

// XCX_INPUT_RECORD=<file>: writes the merged input as XCX_INPUT_SCRIPT lines, one per button press and per stick
// segment, so a played session replays as a script. A stick segment ends when an axis moves by more than REC_STICK_STEP.
// An event that begins on the world clock is written timed ("@<ms>", hold in ms), one before it in ticks
// (frame_step_ticks). When the world clock starts, held buttons and sticks are cut there and go on as timed events.
enum { REC_STICK_STEP = 2048 };
static FILE *rec;
static int rec_state;                // 0 not opened, 1 recording, -1 off
static uint64_t rec_down[16];        // tick + 1 at which each button went down, 0 while up
static int64_t rec_down_w[16];       // the world clock then, -1 before it started
static uint64_t rec_stick_from[2];   // tick + 1 at which the current non-zero stick segment began
static int64_t rec_stick_w[2];
static int32_t rec_stick[2][2];
static int64_t rec_last_w = -1;      // the world clock at the previous apply

// "<tick> <what> <hold>" or "@<ms> <what> <hold ms>": from tick from and world clock from_w to now.
static void rec_line(uint64_t from, int64_t from_w, uint64_t fr, int64_t w, const char *what) {
    if (from_w >= 0 && w >= from_w)
        fprintf(rec, "@%.1f %s %.1f\n", from_w / 1000.0, what, (w > from_w ? w - from_w : 1000) / 1000.0);
    else
        fprintf(rec, "%llu %s %llu\n", (unsigned long long)from, what, (unsigned long long)(fr > from ? fr - from : 1));
}

static void rec_close_stick(int s, uint64_t fr, int64_t w) {
    if (!rec_stick_from[s]) return;
    char what[48];
    snprintf(what, sizeof what, "%s %d %d", s ? "RSTICK" : "LSTICK", rec_stick[s][0], rec_stick[s][1]);
    rec_line(rec_stick_from[s] - 1, rec_stick_w[s], fr, w, what);
    rec_stick_from[s] = 0;
}

static void rec_flush_all(void) {
    if (rec_state != 1) return;
    uint64_t fr = frame_step_ticks() + 1;
    int64_t w = frame_step_world_us();
    for (int i = 0; i < 16; i++)
        if (rec_down[i]) { rec_line(rec_down[i] - 1, rec_down_w[i], fr, w, script_buttons[i].name); rec_down[i] = 0; }
    rec_close_stick(0, fr, w);
    rec_close_stick(1, fr, w);
    fflush(rec);
}

static void rec_apply(uint64_t b, const int32_t sl[2], const int32_t sr[2]) {
    if (!rec_state) {
        const char *path = cfg_get("XCX_INPUT_RECORD");   // no default: not recording when unset
        rec = path && *path ? fopen(path, "w") : NULL;
        rec_state = rec ? 1 : -1;
        if (path && *path && !rec) rt_log("input: cannot open XCX_INPUT_RECORD %s", path);
        if (rec) { fprintf(rec, "# Recorded input (XCX_INPUT_RECORD); frame = 60 Hz ticks of game time, @ms = world clock.\n"); atexit(rec_flush_all);
                   rt_log("input: recording to %s", path); }
    }
    if (rec_state != 1) return;
    uint64_t fr = frame_step_ticks();
    int64_t w = frame_step_world_us();
    int wrote = 0;
    if (w >= 0 && rec_last_w < 0) {   // the world clock starts: what is held goes on as timed events from @0
        for (int i = 0; i < 16; i++)
            if (rec_down[i]) {
                rec_line(rec_down[i] - 1, -1, fr, -1, script_buttons[i].name);
                rec_down[i] = fr + 1, rec_down_w[i] = w;
                wrote = 1;
            }
        for (int s = 0; s < 2; s++)
            if (rec_stick_from[s]) {
                rec_close_stick(s, fr, -1);
                rec_stick_from[s] = fr + 1, rec_stick_w[s] = w;
                wrote = 1;
            }
    }
    rec_last_w = w;
    for (int i = 0; i < 16; i++) {
        int bit = script_buttons[i].bit, down = (b >> bit & 1) != 0;
        if (down && !rec_down[i]) rec_down[i] = fr + 1, rec_down_w[i] = w;
        else if (!down && rec_down[i]) {
            rec_line(rec_down[i] - 1, rec_down_w[i], fr, w, script_buttons[i].name);
            rec_down[i] = 0;
            wrote = 1;
        }
    }
    const int32_t *st[2] = {sl, sr};
    for (int s = 0; s < 2; s++) {
        int moved = abs(st[s][0] - rec_stick[s][0]) > REC_STICK_STEP || abs(st[s][1] - rec_stick[s][1]) > REC_STICK_STEP ||
                    ((st[s][0] || st[s][1]) != (rec_stick[s][0] || rec_stick[s][1]));
        if (!moved) continue;
        if (rec_stick_from[s]) { rec_close_stick(s, fr, w); wrote = 1; }
        rec_stick[s][0] = st[s][0]; rec_stick[s][1] = st[s][1];
        if (st[s][0] || st[s][1]) rec_stick_from[s] = fr + 1, rec_stick_w[s] = w;
    }
    if (wrote) fflush(rec);
}

// Test hook (test_hooks.h). XCX_FAKE_PAD=<file> or 1: an SDL virtual gamepad stands in for a controller, so the stick deadzone
// and calibration code (pad_sticks, input_pad_sticks, the menu's cal_tick) runs on scripted raw axes with no hardware.
// File lines "<frame> <lx> <ly> <rx> <ry>": raw SDL stick axes (-32768..32767, y down) from that presented frame on,
// until the next line (the frame clock XCX_MENU_TEST uses). With 1 there is no file: the sticks rest at 0 until
// input_fake_pad_set (the menu's XCX_MENU_TEST_CAL plan) moves them. While it is on, scan_pads opens only the fake pad
// (a real controller is ignored) and the keyboard and mouse reach neither the game nor the sticks, so nothing touches
// a run.
typedef struct { uint64_t at; int16_t ax[4]; } FakeEv;
static FakeEv *fake_ev;
static int fake_n, fake_next;
static SDL_JoystickID fake_id;
static int16_t fake_cur[4];                 // the sticks now, before the wobble
static int fake_wob_axis = -1, fake_wob_amp; // input_fake_pad_wobble
static int16_t fake_sent[4];                // the axes last given to SDL (fake_apply writes only changes)
static int fake_sent_ok;                    // bit i: fake_sent[i] is what this gamepad has

static int16_t fake_axis(long v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

// Under lock: plug the virtual gamepad in (again); 1 if it is there.
static int fake_attach(void) {
    fake_sent_ok = 0;   // a new gamepad starts at rest: write every axis once
    memset(fake_held, 0, sizeof fake_held);   // ... and press again what the script holds
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "XCX fake pad (XCX_FAKE_PAD)";
    fake_id = SDL_AttachVirtualJoystick(&d);
    fake_joy = fake_id ? SDL_OpenJoystick(fake_id) : NULL;
    if (!fake_joy) {
        rt_log("input: XCX_FAKE_PAD: no virtual gamepad (%s)", SDL_GetError());
        if (fake_id) SDL_DetachVirtualJoystick(fake_id);
        fake_id = 0;
        return 0;
    }
    SDL_SetJoystickVirtualAxis(fake_joy, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);   // triggers released
    SDL_SetJoystickVirtualAxis(fake_joy, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    return 1;
}

// Under lock, after SDL_Init.
static void fake_start(void) {
    fake_state = -1;
    if (!test_key_set("XCX_FAKE_PAD")) return;
    const char *path = test_key("XCX_FAKE_PAD");
    FILE *f = strcmp(path, "1") ? fopen(path, "r") : NULL;
    if (strcmp(path, "1") && !f) { rt_log("input: cannot open XCX_FAKE_PAD %s", path); return; }
    char line[257];   // 254 characters and a line end (CR LF) and the end of the string
    int cap = 0;
    for (int ln = 1; f && fgets(line, sizeof line, f); ln++) {
        if (!strchr(line, '\n') && !feof(f)) {   // longer than the buffer: left out whole, never split
            for (int ch; (ch = fgetc(f)) != EOF && ch != '\n';) {}
            rt_log("input: XCX_FAKE_PAD line %d is longer than %d characters; left out", ln, (int)sizeof line - 3);
            continue;
        }
        if (ln == 1 && !memcmp(line, "\xEF\xBB\xBF", 3)) memmove(line, line + 3, strlen(line + 3) + 1);   // UTF-8 BOM
        char *h = strchr(line, '#');
        if (h) *h = 0;
        double at;
        long v[4];
        if (sscanf(line, "%lf %ld %ld %ld %ld", &at, &v[0], &v[1], &v[2], &v[3]) != 5) continue;
        if (!(at >= 0 && at < 1e15)) continue;   // NaN fails every compare, so test the range this way round
        if (fake_n == cap) {
            cap = cap ? cap * 2 : 64;
            FakeEv *grown = realloc(fake_ev, (size_t)cap * sizeof *fake_ev);
            if (!grown) break;
            fake_ev = grown;
        }
        FakeEv *e = &fake_ev[fake_n++];
        e->at = (uint64_t)at;
        for (int i = 0; i < 4; i++) e->ax[i] = fake_axis(v[i]);
    }
    if (f) fclose(f);
    for (int i = 1; i < fake_n; i++)   // in frame order (fake_apply walks them forward): a file's lines may not be
        for (int j = i; j > 0 && fake_ev[j - 1].at > fake_ev[j].at; j--) {
            FakeEv t = fake_ev[j];
            fake_ev[j] = fake_ev[j - 1], fake_ev[j - 1] = t;
        }
    // without it SDL drops presses and stick moves (not releases) while none of its windows has the focus
    SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1", SDL_HINT_OVERRIDE);
    if (!fake_attach()) return;
    fake_state = 1;
    rt_log("input: XCX_FAKE_PAD %s: virtual gamepad, %d stick lines; XCX_INPUT_SCRIPT moves its sticks and presses its "
           "buttons; real controllers, keyboard and mouse ignored", path,
           fake_n);
}

static void fake_log(const char *why) {
    static int logged;
    if (logged++ < 64)
        rt_log("input: fake pad frame %llu (%s): left %d,%d right %d,%d", (unsigned long long)__atomic_load_n(
               &gfx_counters.frames, __ATOMIC_RELAXED), why, fake_cur[0], fake_cur[1], fake_cur[2], fake_cur[3]);
}

// Under lock, before SDL_UpdateGamepads: the script's axes for this frame, and the wobble (its sign flips every
// 3 presented frames, so the calibration, which samples once per laid-out frame, sees both ends).
static void fake_apply(void) {
    if (fake_state != 1 || !fake_joy) return;
    uint64_t fr = __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED);
    if (fake_next < fake_n && fake_ev[fake_next].at <= fr) {
        while (fake_next + 1 < fake_n && fake_ev[fake_next + 1].at <= fr) fake_next++;
        memcpy(fake_cur, fake_ev[fake_next++].ax, sizeof fake_cur);
        fake_log("script");
    }
    for (int i = 0; i < 4; i++) {
        int st = i / 2;   // a script stick line (XCX_INPUT_SCRIPT) holds its stick over the plan's position
        long v = fake_script_on[st] ? fake_script[st][i % 2] : fake_cur[i];
        if (!fake_script_on[st] && i == fake_wob_axis) v += fr / 3 % 2 ? fake_wob_amp : -fake_wob_amp;
        int16_t a = fake_axis(v);
        if (fake_sent_ok & 1 << i && fake_sent[i] == a) continue;   // unchanged: SDL keeps the last value
        SDL_SetJoystickVirtualAxis(fake_joy, SDL_GAMEPAD_AXIS_LEFTX + i, a);
        fake_sent[i] = a, fake_sent_ok |= 1 << i;
    }
}

void input_fake_pad_set(const int16_t ax[4]) {
    plat_mutex_lock(&lock);
    memcpy(fake_cur, ax, sizeof fake_cur);
    fake_wob_axis = -1;
    if (fake_state == 1) fake_log("set");
    plat_mutex_unlock(&lock);
}

// Unplugging closes and detaches the virtual gamepad (scan_pads then sees it gone); plugging attaches a new one, which
// the next rescan opens (RESCAN_MS), as with a real controller.
void input_fake_pad_plug(int on) {
    plat_mutex_lock(&lock);
    if (fake_state == 1 && !on && fake_joy) {
        SDL_CloseJoystick(fake_joy);
        SDL_DetachVirtualJoystick(fake_id);
        fake_joy = NULL;
        fake_id = 0;
        rt_log("input: fake pad unplugged");
    } else if (fake_state == 1 && on && !fake_joy && fake_attach()) {
        next_scan = 0;   // looked for at the next read, not a whole rescan period later
        rt_log("input: fake pad plugged in");
    }
    plat_mutex_unlock(&lock);
}

int input_fake_pad_on(void) { return __atomic_load_n(&fake_state, __ATOMIC_RELAXED) == 1; }

void input_fake_pad_wobble(int axis, int amp) {
    plat_mutex_lock(&lock);
    fake_wob_axis = axis >= 0 && axis < 4 ? axis : -1;
    fake_wob_amp = amp;
    if (fake_state == 1) rt_log("input: fake pad: axis %d wobbles by +-%d every 3 frames", axis, amp);
    plat_mutex_unlock(&lock);
}

static float mouse_sens = -1;              // XCX_MOUSE_SENS, 0 = mouse camera off; live (cfg_version)
static unsigned mouse_sens_seen;

static float mouse_sens_get(void) {
    unsigned ver = cfg_version();
    if (mouse_sens >= 0 && ver == mouse_sens_seen) return mouse_sens;
    mouse_sens_seen = ver;
    double v = cfg_double("XCX_MOUSE_SENS");
    mouse_sens = (float)(v < 0 ? 0 : v > 10 ? 10 : v);
    return mouse_sens;
}


// The mouse camera as a right-stick sample, held for the whole presented frame. Under `lock`.
static void mouse_camera(int32_t out[2]) {
    static uint64_t frame = ~0ull, t0;
    static int32_t held[2];
    uint64_t now = plat_now_ns();
    int32_t dx, dy;
    if (!ikb_captured()) {
        ikb_mouse_take(&dx, &dy);
        held[0] = held[1] = 0;
        frame = ~0ull;
    } else {
        uint64_t fr = __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED);
        double age = frame == ~0ull ? 0 : (double)(now - t0) / 1e9;
        if (fr != frame) {
            double dt = age < 0.001 ? 0.001 : age > 0.1 ? 0.1 : age;
            ikb_mouse_take(&dx, &dy);
            input_mouse_stick(dx, dy, dt, mouse_sens_get(), held);
            frame = fr;
            t0 = now;
        } else if (age > 0.1) {
            held[0] = held[1] = 0;   // frames stopped: do not hold a deflection
        }
    }
    out[0] = held[0];
    out[1] = held[1];
}

// The gamepad sticks' deadzones, their shape and the resting offsets (XCX_STICK_DEADZONE_L/R in percent,
// XCX_STICK_DEADZONE_SHAPE, XCX_STICK_CENTER_L/R "x,y" in raw units; input_stick_shape). Live: read again when
// cfg_version changes. Under `lock`.
static struct { float dead; int32_t cx, cy; } tune[2];
static int tune_round;
static unsigned tune_seen, tune_ok;

static void tune_refresh(void) {
    unsigned ver = cfg_version();
    if (tune_ok && ver == tune_seen) return;
    tune_ok = 1, tune_seen = ver;
    tune_round = !strcmp(cfg_value("XCX_STICK_DEADZONE_SHAPE"), "round");
    static const char *const dead_key[2] = {"XCX_STICK_DEADZONE_L", "XCX_STICK_DEADZONE_R"};
    static const char *const center_key[2] = {"XCX_STICK_CENTER_L", "XCX_STICK_CENTER_R"};
    for (int s = 0; s < 2; s++) {
        double d = cfg_double(dead_key[s]);
        tune[s].dead = (float)(d < 0 ? 0 : d > 50 ? 0.5 : d / 100);   // the setting's range, 0..50 (cfg.c)
        input_stick_center_parse(cfg_get(center_key[s]), &tune[s].cx, &tune[s].cy);
    }
}

// Under `lock`, with the open gamepad: its raw stick axes (lx, ly, rx, ry as SDL reports them) and the sticks the game
// sees (shaped, up +y).
static void pad_sticks(int16_t raw[4], int32_t sl[2], int32_t sr[2]) {
    static const SDL_GamepadAxis ax[4] = {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY, SDL_GAMEPAD_AXIS_RIGHTX,
                                          SDL_GAMEPAD_AXIS_RIGHTY};
    for (int i = 0; i < 4; i++) raw[i] = SDL_GetGamepadAxis(pad, ax[i]);
    tune_refresh();
    input_stick_shape(raw[0], raw[1], tune[0].cx, tune[0].cy, tune[0].dead, tune_round, sl);
    input_stick_shape(raw[2], raw[3], tune[1].cx, tune[1].cy, tune[1].dead, tune_round, sr);
}

// Under lock. A controller's choice text (pad_choice.h).
static void pad_choice_of(SDL_JoystickID id, char *out, size_t cap) {
    pad_choice_text(out, cap, (uint32_t)SDL_GetGamepadVendorForID(id) << 16 | SDL_GetGamepadProductForID(id),
                    SDL_GetGamepadPathForID(id));
}

static char chosen[2][PAD_CHOICE_MAX];   // input_pad_choose: this game's controller and the other game's; "" none made

static int32_t keys_off;   // atomic: read at every poll
int input_keys_off(void) { return __atomic_load_n(&keys_off, __ATOMIC_RELAXED); }

static int32_t pad_here;   // atomic: a gamepad is open

int input_pad_here(void) { return __atomic_load_n(&pad_here, __ATOMIC_RELAXED); }

// Under lock: lets go of the open gamepad.
static void pad_drop(const char *why) {
    SDL_CloseGamepad(pad); pad = NULL; sensor_pad = 0; sensor_ok = 0;
    __atomic_store_n(&pad_here, 0, __ATOMIC_RELAXED);
    plat_xchg32(&pad_layout_shown, -1);
    for (int i = 0; i < 4; i++) plat_xchg32(&pad_labels[i], PAD_LABEL_NONE);
    glyph_family = GLYPH_PAD_UNKNOWN;
    rt_log("input: gamepad %s", why);
}

// Under lock: which of the n gamepads is the chosen one (input_pad_choose), -1 for none.
static int pad_find(const SDL_JoystickID *ids, int n) {
    enum { MOST = 16 };
    static char text[MOST][PAD_CHOICE_MAX];
    const char *seen[MOST];
    if (n > MOST) n = MOST;
    for (int i = 0; i < n; i++) pad_choice_of(ids[i], text[i], sizeof text[i]), seen[i] = text[i];
    return pad_choice_pick(chosen[0], chosen[1], seen, n);
}

// Opens this game's gamepad (the chosen one, else the first that opens) when none is open or the open one went away;
// logs once per change.
static void scan_pads(void) {
    if (pad && SDL_GamepadConnected(pad)) return;
    if (pad) pad_drop("disconnected");
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    int at = -1;
    for (int i = 0; ids && fake_state == 1 && i < n; i++) if (ids[i] == fake_id) at = i;   // XCX_FAKE_PAD alone
    if (ids && fake_state != 1 && chosen[0][0]) at = pad_find(ids, n);
    if (at >= 0) pad = SDL_OpenGamepad(ids[at]);
    for (int i = 0; ids && fake_state != 1 && !chosen[0][0] && i < n && !pad; i++) pad = SDL_OpenGamepad(ids[i]);
    SDL_free(ids);
    if (!pad) return;
    __atomic_store_n(&pad_here, 1, __ATOMIC_RELAXED);
    if (input_keys_off()) gfx_window_give_focus();   // the keyboard stayed here while this one was gone; asks only
    pad_rumble = SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    pad_east_a = SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_EAST) == SDL_GAMEPAD_BUTTON_LABEL_A;
    for (int i = 0; i < 4; i++) {
        SDL_GamepadButtonLabel lb = SDL_GetGamepadButtonLabel(pad, pad_sdl[PAD_SOUTH + i]);
        plat_xchg32(&pad_labels[i], lb == SDL_GAMEPAD_BUTTON_LABEL_A          ? PAD_LABEL_A
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_B        ? PAD_LABEL_B
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_X        ? PAD_LABEL_X
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_Y        ? PAD_LABEL_Y
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_CROSS    ? PAD_LABEL_CROSS
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_CIRCLE   ? PAD_LABEL_CIRCLE
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_SQUARE   ? PAD_LABEL_SQUARE
                                            : lb == SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE ? PAD_LABEL_TRIANGLE
                                                                                      : PAD_LABEL_NONE);
    }
    SDL_GamepadType family = SDL_GetGamepadType(pad);
    glyph_family = family == SDL_GAMEPAD_TYPE_PS3 || family == SDL_GAMEPAD_TYPE_PS4 || family == SDL_GAMEPAD_TYPE_PS5 ? GLYPH_PAD_PS :
                   family == SDL_GAMEPAD_TYPE_XBOX360 || family == SDL_GAMEPAD_TYPE_XBOXONE ? GLYPH_PAD_XBOX :
                   family == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || family == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR ||
                   family == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT || family == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ? GLYPH_PAD_SWITCH : GLYPH_PAD_UNKNOWN;
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if (family == SDL_GAMEPAD_TYPE_STEAM) glyph_family = GLYPH_PAD_STEAM;
#endif
    pad_layout = -1;
    int motion = SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO) && SDL_GamepadHasSensor(pad, SDL_SENSOR_ACCEL);
    rt_log("input: gamepad \"%s\" (%s, %s, east button %s)", SDL_GetGamepadName(pad), pad_rumble ? "rumble" : "no rumble",
           motion ? "gyro and accelerometer" : "no motion sensors", pad_east_a ? "labelled A" : "not labelled A");
}

// Under lock: the layout of the open gamepad, picked again when a setting or the gamepad changed; logs each change.
static int pad_layout_get(void) {
    unsigned ver = cfg_version();
    if (pad_layout >= 0 && ver == pad_layout_seen) return pad_layout;
    pad_layout_seen = ver;
    int was = pad_layout;
    const char *set = cfg_value("XCX_PAD_LAYOUT");
    pad_layout = input_pad_layout_pick(set, pad_east_a);
    if (pad_layout != was)
        rt_log("input: gamepad layout %s (pad_layout = %s)", pad_layout == PAD_LAYOUT_XBOX ? "xbox" : "nintendo", set);
    plat_xchg32(&pad_layout_shown, pad_layout);
    return pad_layout;
}

// The XCX_BIND_* values last applied, one per line; the tables are built again when one changes (the menu's remapping rows write
// them while the game runs). Under lock.
static unsigned binds_seen = ~0u;
static char binds_applied[4096];

static void binds_refresh(void) {
    unsigned v = cfg_version();
    if (v == binds_seen) return;
    binds_seen = v;
    input_walk_configure(cfg_value("XCX_WALK_KEY"), cfg_double("XCX_WALK_SCALE"));
    char now[sizeof binds_applied];
    const char *layout = cfg_get("XCX_KEY_LAYOUT");
    size_t len = (size_t)snprintf(now, sizeof now, "%s\n", layout ? layout : "");
    for (int a = 0; a < ACTION_COUNT; a++) {
        char var[32];
        snprintf(var, sizeof var, "XCX_BIND_%s", input_action_name(a));
        const char *s = cfg_get(var);
        len += (size_t)snprintf(now + len, len < sizeof now ? sizeof now - len : 0, "%s\n", s ? s : "");
    }
    if (!strcmp(now, binds_applied)) return;
    memcpy(binds_applied, now, sizeof now);
    const int was = input_map.key_layout;
    input_map_configure();
    if (input_map.key_layout != was) rt_log("input: key layout %s", input_key_layout_name(input_map.key_layout));
}

// Split-screen and scripted controllers must keep working when another window takes focus.
// Restore the player's policy when the shared controller assignment ends.
static int background_pad;
static void apply_pad_background(void) {
    int allow = background_pad || fake_state == 1 || chosen[0][0] || chosen[1][0];
    SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, allow ? "1" : "0", SDL_HINT_OVERRIDE);
}

static void start(void) {
    binds_refresh();
    const char *e = cfg_get("XCX_INPUT");
    if (e && !strcmp(e, "none")) { state = -1; rt_log("input: disabled (XCX_INPUT=none)"); return; }
    // SDL drops gamepad button presses and stick movements (and leaves the polled state unchanged) while its own
    // window lacks keyboard focus. That applies where the window is SDL's (Linux); the Win32 window on Windows is not
    // an SDL window. On Linux, auto leaves the pad to Steam when it started the game.
    const char *bg = cfg_value("XCX_PAD_BACKGROUND");
#ifdef _WIN32
    background_pad = 1;
    if (!strcmp(bg, "0"))
        rt_log("input: pad_background = 0 applies only on Linux. Windows keeps gamepad input in the background.");
#else
    const char *gid = getenv("SteamGameId"), *ogid = getenv("SteamOverlayGameId");
    int under_steam = (gid && *gid) || (ogid && *ogid);
    background_pad = input_pad_background_pick(bg, under_steam);
#endif
    apply_pad_background();
    if (!background_pad)
        rt_log("input: the gamepad pauses while the window has no focus (%s)",
               strcmp(bg, "0") ? "Steam started the game; pad_background = 1 keeps it" : "pad_background = 0");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) { state = -1; rt_log("input: SDL gamepad init failed (%s), keyboard only", SDL_GetError()); }
    else state = 1;
    if (state == 1) {
        if (TEST_HOOKS_ON()) fake_start();   // XCX_FAKE_PAD
        scan_pads();
        if (!pad) rt_log("input: no gamepad (keyboard only until one is connected)");
    }
    if (state == -1) state = 2;   // keyboard only
}

static void stick_bits(uint64_t *b, int32_t x, int32_t y, int first) {
    if (x < -STICK_DIR) *b |= 1ull << (first + 0);
    if (y > STICK_DIR) *b |= 1ull << (first + 1);
    if (x > STICK_DIR) *b |= 1ull << (first + 2);
    if (y < -STICK_DIR) *b |= 1ull << (first + 3);
}

static void pick(int32_t *x, int32_t *y, int32_t kx, int32_t ky) {
    int64_t a = (int64_t)*x * *x + (int64_t)*y * *y, b = (int64_t)kx * kx + (int64_t)ky * ky;
    if (b > a) { *x = kx; *y = ky; }
}

// Under lock, state 1: the open gamepad's inputs by position (pd[PAD_*] != 0 held); 0 without a connected gamepad.
static int pad_physical(uint8_t pd[PAD_COUNT]) {
    if ((!pad || !SDL_GamepadConnected(pad)) && plat_now_ns() / 1000000u >= next_scan) { next_scan = plat_now_ns() / 1000000u + RESCAN_MS; scan_pads(); }
    if (TEST_HOOKS_ON()) fake_apply();   // XCX_FAKE_PAD
    SDL_UpdateGamepads();
    if (!pad || !SDL_GamepadConnected(pad)) return 0;
    for (int p = PAD_SOUTH; p < PAD_COUNT; p++)
        if (p != PAD_ZL && p != PAD_ZR) pd[p] = SDL_GetGamepadButton(pad, pad_sdl[p]);
    pd[PAD_ZL] = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_ON;
    pd[PAD_ZR] = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_ON;
    return 1;
}

// Under lock, state 1: the open gamepad's buttons (Switch bits after XCX_PAD_LAYOUT and the XCX_BIND_* lines) and
// sticks; 0 without a connected gamepad.
static int pad_read(uint64_t *b, int32_t sl[2], int32_t sr[2]) {
    uint8_t pd[PAD_COUNT] = {0};
    glyph_sample.device = 0; glyph_sample.buttons = 0;
    memset(glyph_sample.axes, 0, sizeof glyph_sample.axes);
    if (!pad_physical(pd)) return 0;
    glyph_sample.device = SDL_GetJoystickID(SDL_GetGamepadJoystick(pad));
    for (int i = 1; i < PAD_COUNT; i++)
        if (pd[i] && i != PAD_ZL && i != PAD_ZR) glyph_sample.buttons |= 1u << i;   // the triggers are axes below
    static const SDL_GamepadAxis ax[6] = {SDL_GAMEPAD_AXIS_LEFTX,SDL_GAMEPAD_AXIS_LEFTY,
        SDL_GAMEPAD_AXIS_RIGHTX,SDL_GAMEPAD_AXIS_RIGHTY,SDL_GAMEPAD_AXIS_LEFT_TRIGGER,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER};
    for (int i = 0; i < 6; i++) glyph_sample.axes[i] = SDL_GetGamepadAxis(pad,ax[i]);
    *b |= input_map_pad_buttons(pd, pad_layout_get());
    int16_t raw[4];
    pad_sticks(raw, sl, sr);
    return 1;
}

static void poll_merged(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) {
    uint64_t b = 0;
    int32_t sl[2] = {0, 0}, sr[2] = {0, 0};
    plat_mutex_lock(&lock);
    if (!state) start();
    memset(glyph_sample.keys, 0, sizeof glyph_sample.keys);
    glyph_sample.device = glyph_sample.buttons = 0;
    memset(glyph_sample.axes, 0, sizeof glyph_sample.axes);
    if (state > 0) {
        binds_refresh();
        if (state == 1) pad_read(&b, sl, sr);
        if (ikb_foreground() && !input_keys_off() && !(TEST_HOOKS_ON() && fake_state == 1)) {   // not under XCX_FAKE_PAD
            uint8_t down[KEY_COUNT] = {0};
            // Mouse buttons count only while the cursor is captured, and a button already held when the capture began
            // (the click that refocused the window) is ignored until it is released.
            static int was_captured;
            static uint8_t mouse_ignore[KEY_COUNT];
            int cap = ikb_captured();
            for (int k = 1; k < KEY_COUNT; k++) {
                down[k] = ikb_down(k);
                if (k < KEY_MOUSE_L || k > KEY_MOUSE_X2) continue;
                if (cap && !was_captured) mouse_ignore[k] = down[k];
                if (!down[k]) mouse_ignore[k] = 0;
                if (!cap || mouse_ignore[k]) down[k] = 0;
            }
            was_captured = cap;
            for (int k = 1; k < KEY_COUNT; k++) glyph_sample.keys[k] = down[k] && ikb_intent_down(k);
            b |= input_map_buttons(down);
            int32_t k[2];
            input_map_stick(down, 0, k);
            pick(&sl[0], &sl[1], k[0], k[1]);
            input_map_stick(down, 1, k);
            pick(&sr[0], &sr[1], k[0], k[1]);
            mouse_camera(k);
            pick(&sr[0], &sr[1], k[0], k[1]);
        }
    }
    // a game given a controller is played without the focus
    glyph_sample.active = state > 0 && (ikb_foreground() || input_keys_off()) && !menu_is_open() && !g_block && !g_menu;
    glyph_sample.captured = ikb_captured(); glyph_sample.now = plat_now_ns();
    ikb_intent_mouse_take(&glyph_sample.mouse_x, &glyph_sample.mouse_y);
    // Classify the copied pre-merge physical states; merged script lines cannot select the display source (under
    // XCX_FAKE_PAD the script presses the virtual gamepad, which counts as a controller).
    int previous_source = glyph_intent.source;
    glyph_intent_sample(&glyph_intent, &glyph_sample);
    static unsigned source_messages;
    if (previous_source != glyph_intent.source && source_messages++ < 32)
        rt_log("glyph input: intentional source %s, exposed controller family %d",
               glyph_intent.source == GLYPH_SOURCE_PAD ? "controller" : glyph_intent.source == GLYPH_SOURCE_KEYBOARD ? "keyboard/mouse" : "none",
               glyph_family);
    script_apply(&b, sl, sr);
    rec_apply(b, sl, sr);
    // L+R+ZL+ZR held for a second ask whether to quit, over the game or the open menu (before the menu's gate, which
    // empties the pad while the menu is open). A switched-on cheat that acts on the four buttons (Custom Augments)
    // gets them instead: the gate would hide them from the game and the cheats.
    static InputQuitHold quit_hold;
    const uint64_t quit_chord = 1ull << B_L | 1ull << B_R | 1ull << B_ZL | 1ull << B_ZR;
    int quit = (b & quit_chord) == quit_chord && cheats_wait_for(quit_chord) ? 0
             : input_quit_gate(&quit_hold, plat_now_ns(), &b);
    // Minus and Plus held together (gamepad or keys) open or close the menu and never reach the game
    static int combo_held;
    int32_t st[4] = {sl[0], sl[1], sr[0], sr[1]};
    int toggle = input_menu_gate(&combo_held, menu_is_open(), &b, st);
    static int overlay_held;   // L3+R3 step the performance overlay (F10)
    int overlay = input_overlay_gate(&overlay_held, &b);
    sl[0] = st[0], sl[1] = st[1], sr[0] = st[2], sr[1] = st[3];
    plat_mutex_unlock(&lock);
    if (toggle) menu_toggle();
    if (overlay) menu_perf_cycle();
    if (quit) menu_quit_prompt();
    stick_bits(&b, sl[0], sl[1], B_SL_LEFT);
    stick_bits(&b, sr[0], sr[1], B_SR_LEFT);
    *buttons = b; *lx = sl[0]; *ly = sl[1]; *rx = sr[0]; *ry = sr[1];
}

// Text entry (swkbd_*.c): while it is open the game reads no input, as behind the keyboard applet; after it closes
// the game reads none until every button and stick direction is released, so the press that closed it stays there.
// g_block: 0 off, 1 text entry open, 2 closed, waiting for the release. The cursor is released while it is open.

int input_cursor_allowed(void) {
    const char *in = cfg_get("XCX_INPUT");
    // XCX_FAKE_PAD: a test window never captures the person's mouse (it ignores the mouse anyway)
    return g_block != 1 && g_menu != 1 && !input_keys_off() && mouse_sens_get() > 0 && !(in && !strcmp(in, "none")) &&
           !(TEST_HOOKS_ON() && input_fake_pad_on());
}

void input_block(int on) {
    plat_xchg32(&g_block, on ? 1 : 2);
    ikb_cursor_update();
}

// The in-game menu (ui/menu.cpp) blocks the game's input the same way: g_menu 0 closed, 1 open, 2 closed, waiting for
// the release. The cursor is released while it is open, for the menu's mouse.
void input_menu(int open) {
    plat_xchg32(&g_menu, open ? 1 : 2);
    if (!open) ikb_menu_closed();   // the capture before Esc comes back
    ikb_cursor_update();
}

void input_screen(int open) { plat_xchg32(&g_screen, open ? 1 : 2); }

// 1 while flag (g_block, g_menu, g_screen) blocks the game's input; state 2 ends at the first poll with nothing held.
static int blocked(volatile int32_t *flag, uint64_t buttons) {
    int32_t k = *flag;
    return k && !(k == 2 && !buttons && plat_cas32(flag, 0, 2) == 2);
}

void input_poll(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) {
    poll_merged(buttons, lx, ly, rx, ry);
    int text = blocked(&g_block, *buttons), menu = blocked(&g_menu, *buttons), screen = blocked(&g_screen, *buttons);
    if (!text && !menu && !screen) return;
    *buttons = 0; *lx = *ly = *rx = *ry = 0;
}

void input_poll_ui(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *rx, int32_t *ry) {
    poll_merged(buttons, lx, ly, rx, ry);
}

void input_pad_choose(const char *mine, const char *other) {
    plat_mutex_lock(&lock);
    const int changed = strcmp(chosen[0], mine) || strcmp(chosen[1], other);
    if (changed) {
        __atomic_store_n(&keys_off, !pad_choice_keys(mine), __ATOMIC_RELAXED);
        snprintf(chosen[0], sizeof chosen[0], "%s", mine);
        snprintf(chosen[1], sizeof chosen[1], "%s", other);
        rt_log("input: this game's controller: %s", mine[0] ? mine : "the first one");
        apply_pad_background();
        if (pad && fake_state != 1) pad_drop("let go: the controllers were chosen again");
        next_scan = 0;
        plat_cas32(&g_menu, 2, 0);   // the press that made the choice is not the game's: wait for its release
    }
    plat_mutex_unlock(&lock);
    if (!changed) return;
    if (!strcmp(mine, PAD_CHOICE_KEYBOARD)) ikb_cursor_claim();
    ikb_cursor_update();   // the cursor and the focus follow the choice
}

static struct { SDL_JoystickID id; SDL_Gamepad *g; } watched[8];   // input_pads_see's own handles

int input_pads_see(InputPad *out, int max) {
    int got = 0, n = 0;
    enum { W = sizeof watched / sizeof *watched };
    plat_mutex_lock(&lock);
    if (!state) start();
    if (state == 1) {
        SDL_UpdateGamepads();
        SDL_JoystickID *ids = SDL_GetGamepads(&n);
        for (int w = 0; w < W; w++)
            if (watched[w].g && !SDL_GamepadConnected(watched[w].g)) SDL_CloseGamepad(watched[w].g), watched[w].g = NULL;
        for (int i = 0; ids && i < n && got < max; i++) {
            if (fake_state == 1 && ids[i] != fake_id) continue;
            int at = -1;
            for (int w = 0; w < W; w++) if (watched[w].g && watched[w].id == ids[i]) at = w;
            for (int w = 0; w < W && at < 0; w++)
                if (!watched[w].g) {
                    watched[w].g = SDL_OpenGamepad(ids[i]), watched[w].id = ids[i];
                    if (!watched[w].g) break;
                    at = w;
                }
            if (at < 0) continue;
            InputPad *p = &out[got++];
            SDL_Gamepad *g = watched[at].g;
            memset(p, 0, sizeof *p);
            p->dev = ids[i];
            for (int b = PAD_SOUTH; b < PAD_COUNT; b++)
                if (b != PAD_ZL && b != PAD_ZR) p->held |= SDL_GetGamepadButton(g, pad_sdl[b]);
            p->held |= SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_ON ||
                       SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_ON;
            p->back = SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK);
            const char *name = SDL_GetGamepadName(g);
            snprintf(p->name, sizeof p->name, "%s", name ? name : "?");
            pad_choice_of(ids[i], p->choice, sizeof p->choice);
        }
        SDL_free(ids);
    }
    plat_mutex_unlock(&lock);
    return got;
}

void input_pads_done(void) {
    plat_mutex_lock(&lock);
    for (size_t w = 0; w < sizeof watched / sizeof *watched; w++)
        if (watched[w].g) SDL_CloseGamepad(watched[w].g), watched[w].g = NULL;
    plat_mutex_unlock(&lock);
}

// Called from the menu thread (Controls: the stick view and calibration). pad_physical runs SDL_UpdateGamepads and,
// while no gamepad is open, scan_pads here too, not only on the game's input thread; `lock` serialises both callers,
// so the two never touch SDL's gamepad state or `pad` at the same time.
int input_pad_sticks(int16_t raw[4], int32_t shaped[4]) {
    memset(raw, 0, 4 * sizeof *raw);
    memset(shaped, 0, 4 * sizeof *shaped);
    uint8_t pd[PAD_COUNT];
    plat_mutex_lock(&lock);
    if (!state) start();
    int ok = state == 1 && pad_physical(pd);
    if (ok) pad_sticks(raw, shaped, shaped + 2);
    plat_mutex_unlock(&lock);
    return ok;
}

int input_pad_read(uint64_t *buttons, int32_t *lx, int32_t *ly, int32_t *ry) {
    uint64_t b = 0;
    int32_t sl[2] = {0, 0}, sr[2] = {0, 0};
    plat_mutex_lock(&lock);
    if (!state) start();
    if (state > 0) binds_refresh();
    int ok = state == 1 && pad_read(&b, sl, sr);
    plat_mutex_unlock(&lock);
    *buttons = b;
    *lx = sl[0];
    *ly = sl[1];
    if (ry) *ry = sr[1];
    return ok;
}

// Under lock: physical button p (PAD_*) of the virtual gamepad down or up.
static void fake_write(int p, int down) {
    if (!fake_joy) return;
    if (p == PAD_ZL || p == PAD_ZR)
        SDL_SetJoystickVirtualAxis(fake_joy, p == PAD_ZL ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                                   down ? 32767 : -32768);
    else
        SDL_SetJoystickVirtualButton(fake_joy, pad_sdl[p], down != 0);
}

// Under lock: a Switch button (B_*) down or up on the virtual gamepad, through the physical button the layout and binds
// in effect turn into it (Switch A is south under the Xbox layout, east under Nintendo's). Returns the PAD_* used; 0
// when no fake pad is plugged in or no physical button gives that one.
static int fake_press(int bit, int down) {
    if (fake_state != 1 || !fake_joy || state <= 0) return 0;
    binds_refresh();
    int layout = pad_layout_get();
    uint8_t have[INPUT_PAD_BINDING_MAX];
    int n = input_map_pads_of(&input_map, bit, layout, have, INPUT_PAD_BINDING_MAX), p = 0;
    for (int i = 0; i < n; i++)
        if (!p || have[i] < p) p = have[i];
    if (p) fake_write(p, down);
    return p;
}

// Test hook: fake_press for the plan's button line and the other hooks, so a press takes the whole path a player's
// controller press takes.
int input_fake_pad_button(int bit, int down) {
    plat_mutex_lock(&lock);
    int used = fake_press(bit, down);
    plat_mutex_unlock(&lock);
    return used;
}

uint16_t rumble_motor(float a, float curve, float strength) {
    if (!(a > 0) || !(strength > 0)) return 0;
    float v = powf(a > 1 ? 1 : a, curve) * strength * 65535.0f + 0.5f;
    return v >= 65535.0f ? 65535 : (uint16_t)v;
}

int input_pad_layout(void) {
    return (int)plat_cas32(&pad_layout_shown, 0, 0);
}

int input_pad_label(int pad_id) {
    if (pad_id < PAD_SOUTH || pad_id > PAD_NORTH) return PAD_LABEL_NONE;
    return (int)plat_cas32(&pad_labels[pad_id - PAD_SOUTH], 0, 0);
}

void input_glyph_snapshot(int *source, int *family, int *layout, InputMap *map) {
    plat_mutex_lock(&lock);
    if (!state) start();
    if (state > 0) binds_refresh();
    *source = glyph_intent.source;
    int connected = pad && SDL_GamepadConnected(pad);
    *family = connected ? glyph_family : GLYPH_PAD_UNKNOWN;
    // A forced controller style still needs the bindings of a layout when no controller is connected. Take it from the pad_layout setting; auto gives the Xbox layout.
    *layout = connected ? pad_layout_get() : input_pad_layout_pick(cfg_value("XCX_PAD_LAYOUT"), pad_east_a);
    *map = input_map;
    // Translate only this display copy; emitted inputs and the rebinding editor retain their canonical key IDs.
    for (int i = 0; i < map->nkeys; i++) map->keys[i].key = (uint8_t)ikb_glyph_key(map->keys[i].key);
    if (!connected && *source == GLYPH_SOURCE_PAD) *source = GLYPH_SOURCE_NONE;
    plat_mutex_unlock(&lock);
}

void input_map_snapshot(InputMap *m) {
    plat_mutex_lock(&lock);
    if (!state) start();
    if (state > 0) binds_refresh();
    *m = input_map;
    plat_mutex_unlock(&lock);
}

// The keys bound to the screenshot, for the window thread, which must not wait for the lock.
static volatile uint8_t shot_keys[KEY_COUNT];

int input_shot_key(int key) {
    return key > KEY_NONE && key < KEY_COUNT && shot_keys[key];
}

int input_shot_pressed(void) {
    static unsigned seen = ~0u;
    static int was, was_captured;
    static uint8_t mouse[INPUT_BINDING_MAX];   // the mouse buttons bound to it
    static uint8_t pads[INPUT_PAD_BINDING_MAX];   // and its gamepad buttons, the same in every layout: it has no defaults
    static int nmouse, npads;
    uint8_t pd[PAD_COUNT] = {0};
    int np = 0, down = 0;
    plat_mutex_lock(&lock);
    if (!state) start();
    if (state > 0) {
        binds_refresh();
        if (seen != binds_seen) {
            seen = binds_seen;
            uint8_t keys[INPUT_BINDING_MAX], on[KEY_COUNT] = {0};
            const int n = input_map_keys_of(&input_map, B_SCREENSHOT, keys, INPUT_BINDING_MAX);
            nmouse = 0;
            for (int i = 0; i < n; i++) {
                if (keys[i] >= KEY_MOUSE_L && keys[i] <= KEY_MOUSE_X2) mouse[nmouse++] = keys[i];
                else on[keys[i]] = 1;
            }
            for (int k = 0; k < KEY_COUNT; k++) shot_keys[k] = on[k];
            // not pad_layout_get(): that tells the menu a gamepad is connected
            npads = input_map_pads_of(&input_map, B_SCREENSHOT, PAD_LAYOUT_XBOX, pads, INPUT_PAD_BINDING_MAX);
        }
        if (state == 1 && npads && pad_physical(pd)) np = npads;   // the gamepad is read only when a button of it is bound
    }
    const int fake = TEST_HOOKS_ON() && fake_state == 1;
    plat_mutex_unlock(&lock);
    for (int i = 0; i < np; i++) down |= pd[pads[i]];
    // A mouse button counts as the game's own do: while the cursor is captured, and not the click that captured it.
    const int captured = ikb_captured(), pad_down = down;
    if (nmouse && !fake && ikb_foreground())
        for (int i = 0; i < nmouse; i++) down |= ikb_down(mouse[i]);
    const int pressed = down && !was && (pad_down || (captured && was_captured));
    was = down;
    was_captured = captured;
    return pressed;
}

int input_capture(int reset, int *id) {
    static uint8_t prev_k[KEY_COUNT], prev_p[PAD_COUNT];
    static int prev_esc;
    uint8_t k[KEY_COUNT] = {0}, p[PAD_COUNT] = {0};
    int fg = ikb_foreground();
    for (int i = 1; i < KEY_COUNT; i++) k[i] = fg && ikb_down(i);
    int esc = fg && ikb_escape();
    plat_mutex_lock(&lock);
    if (!state) start();
    if (state == 1) pad_physical(p);
    plat_mutex_unlock(&lock);
    int got = INPUT_CAPTURE_NONE;
    if (!reset) {
        if (esc && !prev_esc) got = INPUT_CAPTURE_CANCEL;
        for (int i = 1; i < KEY_COUNT && !got; i++)
            if (k[i] && !prev_k[i]) got = INPUT_CAPTURE_KEY, *id = i;
        for (int i = 1; i < PAD_COUNT && !got; i++)
            if (p[i] && !prev_p[i]) got = INPUT_CAPTURE_PAD, *id = i;
    }
    memcpy(prev_k, k, sizeof k);
    memcpy(prev_p, p, sizeof p);
    prev_esc = esc;
    return got;
}

int input_rumble_triggers_enabled(void) {
    return cfg_bool("XCX_RUMBLE_TRIGGERS");
}

int input_rumble(uint16_t low, uint16_t high, uint32_t ms) {
    int ok = 0;
    static int triggers = -1;
    static unsigned seen;
    if (triggers < 0 || seen != cfg_version()) seen = cfg_version(), triggers = input_rumble_triggers_enabled();
    plat_mutex_lock(&lock);
    if (state == 1 && pad && pad_rumble) {
        ok = SDL_RumbleGamepad(pad, low, high, ms);
        if (triggers) SDL_RumbleGamepadTriggers(pad, high, high, ms);   // unsupported pads return false: ignored
    }
    plat_mutex_unlock(&lock);
    return ok;
}

// SDL gamepad sensor axes (SDL_sensor.h, a gamepad held in front of you): x to the right, y up out of the face (lying
// flat face up, +y points at the ceiling), z toward the player (out of the bottom edge). The accelerometer reads the
// push against gravity in m/s^2 (lying flat: y = +9.81); the gyro reads rad/s, counter-clockwise positive (right hand).
// Switch six-axis axes (nn::hid, as MacNativeGames' GCMotion feed and its Pro Controller HID path use them): x to the
// right, y toward the top edge (away from the player), z out of the face; acceleration as gravity reads (lying flat:
// z = -1 G). So Switch x = SDL x, Switch y = -SDL z, Switch z = SDL y: a rotation (right-handed to right-handed), so the
// gyro keeps its sense, while the acceleration is also negated (push -> gravity) and scaled to G.
void input_motion_axes(const float a[3], const float g[3], double acc[3], double gyro[3]) {
    acc[0] = -a[0] / SDL_STANDARD_GRAVITY;
    acc[1] = a[2] / SDL_STANDARD_GRAVITY;
    acc[2] = -a[1] / SDL_STANDARD_GRAVITY;
    gyro[0] = g[0];
    gyro[1] = -g[2];
    gyro[2] = g[1];
}

// Under lock: (re)enable the sensors when the open gamepad changed; 1 if it has both and they are on.
static int sensors_ready(void) {
    SDL_JoystickID id = SDL_GetGamepadID(pad);
    if (id == sensor_pad) return sensor_ok;
    sensor_pad = id;
    // A new controller: the previous one's bias and any attempt still collecting from it are dropped, then the bias
    // saved in xcx.ini is taken when it names this controller. It is taken with the switch off too: the switch only
    // decides whether motion_feed subtracts it, so turning it on mid-run applies the saved bias.
    motion_bias_reset(motion_global());
    const char *saved = cfg_get("XCX_GYRO_BIAS_PAD");
    const char *name = SDL_GetGamepadName(pad);
    if (saved && *saved && name && !strcmp(saved, name)) {
        motion_bias_load(motion_global());
        rt_log("input: gyro bias loaded from xcx.ini for %s", name);
    }
    // Nothing drains the SDL event queue: no event per sample (the data still updates, SDL_SendJoystickSensor)
    SDL_SetEventEnabled(SDL_EVENT_GAMEPAD_SENSOR_UPDATE, false);
    sensor_ok =SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO) && SDL_GamepadHasSensor(pad, SDL_SENSOR_ACCEL) &&
                SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_GYRO, true) &&
                SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_ACCEL, true);
    if (sensor_ok) rt_log("input: motion sensors on (gyro %.0f Hz, accelerometer %.0f Hz)",
                          (double)SDL_GetGamepadSensorDataRate(pad, SDL_SENSOR_GYRO),
                          (double)SDL_GetGamepadSensorDataRate(pad, SDL_SENSOR_ACCEL));
    else rt_log("input: \"%s\" has no gyro and accelerometer: the six-axis sensor reads a controller at rest",
                SDL_GetGamepadName(pad));
    return sensor_ok;
}

int input_motion_enabled(void) {
    static _Thread_local int on = -1;
    static _Thread_local unsigned seen;
    unsigned v = cfg_version();
    if (on < 0 || v != seen) {
        seen = v;
        on = cfg_bool("XCX_MOTION");
    }
    return on;
}

// 250 Hz: the gamepads update (reports read, rumble expiry) and the newest gyro and accelerometer sample goes into the
// fusion. Without a gamepad with sensors, or with motion off (XCX_MOTION=0, live), nothing is fed and the six-axis
// sensor reads at rest.
static void motion_main(void *arg) {
    (void)arg;
    for (;;) {
        plat_wait_ns(4000000);
        float a[3], g[3];
        int have = 0;
        plat_mutex_lock(&lock);
        if (pad && SDL_GamepadConnected(pad)) {
            SDL_UpdateGamepads();
            have = sensors_ready() && SDL_GetGamepadSensorData(pad, SDL_SENSOR_ACCEL, a, 3) &&
                   SDL_GetGamepadSensorData(pad, SDL_SENSOR_GYRO, g, 3);
        }
        plat_mutex_unlock(&lock);
        if (!have || !input_motion_enabled()) continue;
        double acc[3], gyro[3];
        input_motion_axes(a, g, acc, gyro);
        motion_feed(motion_global(), acc, gyro, kern_now_ns());
    }
}

void input_motion_start(void) {
    plat_mutex_lock(&lock);
    if (!state) start();
    if (!motion_thread) {
        if (!input_motion_enabled()) rt_log("input: motion off (XCX_MOTION=0); it can be turned on while the game runs");
        if (state != 1) motion_thread = -1;
        else {
            if (!plat_thread_spawn(motion_main, NULL, "motion", 0)) rt_fatal("input: cannot start the motion thread");
            motion_thread = 1;
        }
    }
    plat_mutex_unlock(&lock);
}

int input_gyro_calibration_enabled(void) { return motion_calibration_enabled(); }

static char calib_pad_name[128];   // the controller the last attempt measured (under lock)

int input_motion_calibrate(void) {
    plat_mutex_lock(&lock);
    // The menu can run before the game starts the six-axis sensor (the title screen): the thread starts here then.
    if (!state) start();
    if (!motion_thread && state == 1 && input_motion_enabled()) {
        if (!plat_thread_spawn(motion_main, NULL, "motion", 0)) rt_fatal("input: cannot start the motion thread");
        motion_thread = 1;
    }
    const char *why = NULL;
    if (!input_gyro_calibration_enabled()) why = "gyro_calibration is off";
    else if (!input_motion_enabled()) why = "motion is off (XCX_MOTION=0)";
    else if (motion_thread != 1) why = "no SDL gamepad support";
    else if (!pad || !SDL_GamepadConnected(pad)) why = "no gamepad";
    else if (!sensors_ready()) why = "the gamepad has no gyro and accelerometer";
    if (why) {
        rt_log("input: calibrate gyro ignored: %s", why);
        plat_mutex_unlock(&lock);
        return 0;
    }
    const char *name = SDL_GetGamepadName(pad);
    if (!name || !*name || strlen(name) >= sizeof calib_pad_name) {
        rt_log("input: cannot identify the controller for a saved gyro calibration");
        plat_mutex_unlock(&lock);
        return 0;
    }
    snprintf(calib_pad_name, sizeof calib_pad_name, "%s", name);
    motion_calibrate_start(motion_global(), calib_pad_name, kern_now_ns());
    rt_log("input: gyro calibration started on %s", calib_pad_name);
    plat_mutex_unlock(&lock);
    return 1;
}

int input_motion_calib_state(char *pad, size_t cap) {
    plat_mutex_lock(&lock);
    int st = motion_thread == 1 ? motion_calib_poll(motion_global(), kern_now_ns()) : MOTION_CALIB_NONE;
    if (pad && cap) snprintf(pad, cap, "%s", calib_pad_name);
    plat_mutex_unlock(&lock);
    return st;
}
