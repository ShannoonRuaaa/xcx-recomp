// Binding tables (keyboard/mouse and gamepad), their xcx.ini overrides, the pure mapping functions and the Buttons
// tab's edits (input_map.h). No Win32 or SDL here.
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "input.h"
#include "input_map.h"

#define STICK_MAX 32767
#define DIAGONAL 23170   // STICK_MAX / sqrt(2)
#define MOUSE_FULL_CPS 3000.0

// The keys that are the same in every key layout, and the ones each layout has its own way. The first key of an action is
// the one the button prompts show.
#define SHARED_KEYS \
    {KEY_W, B_SL_UP}, {KEY_A, B_SL_LEFT}, {KEY_S, B_SL_DOWN}, {KEY_D, B_SL_RIGHT},                  /* move */ \
    {KEY_UP, B_SR_UP}, {KEY_LEFT, B_SR_LEFT}, {KEY_DOWN, B_SR_DOWN}, {KEY_RIGHT, B_SR_RIGHT},       /* camera, second source */ \
    {KEY_E, B_A}, {KEY_Q, B_L}, {KEY_R, B_R}, {KEY_TAB, B_PLUS}, \
    {KEY_1, B_LEFT}, {KEY_2, B_UP}, {KEY_3, B_RIGHT}, {KEY_4, B_DOWN}, \
    {KEY_F12, B_SCREENSHOT}
#define XCX_KEYS SHARED_KEYS, \
    {KEY_MOUSE_L, B_A}, {KEY_C, B_B}, {KEY_MOUSE_R, B_B}, {KEY_F, B_X}, {KEY_MOUSE_M, B_X}, {KEY_V, B_Y}, {KEY_M, B_Y}, \
    {KEY_LCTRL, B_ZL}, {KEY_Z, B_ZL}, {KEY_SPACE, B_ZR}, {KEY_X, B_ZR}, \
    {KEY_LSHIFT, B_STICK_L}, {KEY_G, B_STICK_R}, {KEY_T, B_MINUS}
#define CLASSIC_KEYS SHARED_KEYS, \
    {KEY_MOUSE_L, B_Y}, {KEY_MOUSE_R, B_ZL}, {KEY_Z, B_ZL}, {KEY_F, B_ZR}, {KEY_X, B_ZR}, \
    {KEY_SPACE, B_X}, {KEY_LSHIFT, B_B}, {KEY_LCTRL, B_STICK_L}, {KEY_C, B_STICK_R}, {KEY_M, B_MINUS}

// By position: south is Switch B, east A, west Y, north X (Nintendo layout); the Xbox layout swaps A with B and X with Y
// (south A, as the Xbox labels; cross A on a PlayStation pad). The triggers are ZL and ZR.
#define DEFAULT_PADS(south, east, west, north) \
    {PAD_SOUTH, south}, {PAD_EAST, east}, {PAD_WEST, west}, {PAD_NORTH, north}, {PAD_LSTICK, B_STICK_L}, \
    {PAD_RSTICK, B_STICK_R}, {PAD_L, B_L}, {PAD_R, B_R}, {PAD_START, B_PLUS}, {PAD_BACK, B_MINUS}, \
    {PAD_DPAD_LEFT, B_LEFT}, {PAD_DPAD_UP, B_UP}, {PAD_DPAD_RIGHT, B_RIGHT}, {PAD_DPAD_DOWN, B_DOWN}, {PAD_ZL, B_ZL}, \
    {PAD_ZR, B_ZR}
#define NINTENDO_PADS DEFAULT_PADS(B_B, B_A, B_Y, B_X)
#define XBOX_PADS DEFAULT_PADS(B_A, B_B, B_X, B_Y)
enum { XCX_KEY_COUNT = 31, CLASSIC_KEY_COUNT = 27, DEFAULT_PAD_COUNT = 16 };
_Static_assert(sizeof (Binding[]){XCX_KEYS} / sizeof (Binding) == XCX_KEY_COUNT, "XCX_KEY_COUNT");
_Static_assert(sizeof (Binding[]){CLASSIC_KEYS} / sizeof (Binding) == CLASSIC_KEY_COUNT, "CLASSIC_KEY_COUNT");

#define DEFAULT_MAP(layout, keys, count) \
    {{keys}, count, {{NINTENDO_PADS}, {XBOX_PADS}}, {DEFAULT_PAD_COUNT, DEFAULT_PAD_COUNT}, layout}
// One map per key layout; the gamepad tables are the same in both.
static const InputMap defaults[KEY_LAYOUT_COUNT] = {
    [KEY_LAYOUT_XCX] = DEFAULT_MAP(KEY_LAYOUT_XCX, XCX_KEYS, XCX_KEY_COUNT),
    [KEY_LAYOUT_CLASSIC] = DEFAULT_MAP(KEY_LAYOUT_CLASSIC, CLASSIC_KEYS, CLASSIC_KEY_COUNT)};
InputMap input_map = DEFAULT_MAP(KEY_LAYOUT_XCX, XCX_KEYS, XCX_KEY_COUNT);

static const char *const action_names[ACTION_COUNT] = {
    "A", "B", "X", "Y", "LCLICK", "RCLICK", "L", "R", "ZL", "ZR", "PLUS", "MINUS", "LEFT", "UP", "RIGHT", "DOWN",
    "LSTICK_LEFT", "LSTICK_UP", "LSTICK_RIGHT", "LSTICK_DOWN", "RSTICK_LEFT", "RSTICK_UP", "RSTICK_RIGHT", "RSTICK_DOWN",
    "SCREENSHOT"};
static const char *const pad_names[PAD_COUNT] = {
    NULL, "south", "east", "west", "north", "lstick", "rstick", "l", "r", "start", "back",
    "dpad_left", "dpad_up", "dpad_right", "dpad_down", "zl", "zr",
    "share", "paddle_r1", "paddle_l1", "paddle_r2", "paddle_l2", "touchpad"};
static const char *const key_names[KEY_COUNT] = {   // each group starts at its id; the ids of a group are consecutive
    [KEY_A] = "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t", "u",
    "v", "w", "x", "y", "z",
    [KEY_0] = "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    [KEY_SPACE] = "space", "tab", "lshift", "lctrl", "up", "down", "left", "right",
    [KEY_MOUSE_L] = "mouse_l", "mouse_r", "mouse_m", "mouse_x1", "mouse_x2",
    [KEY_ENTER] = "enter", "backspace", "rshift", "rctrl", "lalt", "capslock", "insert", "delete", "home", "end",
    "pageup", "pagedown",
    [KEY_F2] = "f2", "f3", "f4", "f5", "f6", "f7", "f9", "f12",
    [KEY_NUM0] = "num0", "num1", "num2", "num3", "num4", "num5", "num6", "num7", "num8", "num9",
    [KEY_NUM_ADD] = "num_add", "num_sub", "num_mul", "num_div", "num_decimal",
    [KEY_MINUS] = "minus", "equals", "lbracket", "rbracket", "semicolon", "apostrophe", "comma", "period", "slash",
    "backslash", "grave"};

const char *input_action_name(int action) { return action >= 0 && action < ACTION_COUNT ? action_names[action] : NULL; }
const char *input_key_name(int key) { return key > KEY_NONE && key < KEY_COUNT ? key_names[key] : NULL; }
const char *input_pad_name(int pad) { return pad > PAD_NONE && pad < PAD_COUNT ? pad_names[pad] : NULL; }
int input_action_takes_pad(int action) { return action >= 0 && (action < B_SL_LEFT || action == B_SCREENSHOT); }

void input_map_reset(void) { input_map = defaults[KEY_LAYOUT_XCX]; }

static int key_id(const char *name) {
    for (int k = KEY_A; k < KEY_COUNT; k++)
        if (key_names[k] && !strcasecmp(key_names[k], name)) return k;
    return KEY_NONE;
}

static int pad_id(const char *name) {
    for (int p = PAD_SOUTH; p < PAD_COUNT; p++)
        if (!strcasecmp(pad_names[p], name)) return p;
    return PAD_NONE;
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

int input_map_keys_of(const InputMap *m, int action, uint8_t *out, int max) {
    int n = 0;
    for (int i = 0; i < m->nkeys; i++)
        if (m->keys[i].action == action && n < max) out[n++] = m->keys[i].key;
    return n;
}

// F2, F3, F5 and F6 are menu keys (issue #153) while no action has them; a player who bound one to a button keeps it for
// the game.
int input_key_free(int key) {
    for (int i = 0; i < input_map.nkeys; i++)
        if (input_map.keys[i].key == key) return 0;
    return 1;
}

int input_map_pads_of(const InputMap *m, int action, int layout, uint8_t *out, int max) {
    int n = 0;
    for (int i = 0; i < m->npads[layout]; i++)
        if (m->pads[layout][i].action == action && n < max) out[n++] = m->pads[layout][i].pad;
    return n;
}

// action's keys become list[0..n): its old ones go, the new ones are appended (the table keeps its order otherwise).
static void keys_put(InputMap *m, int action, const uint8_t *list, int n) {
    int w = 0;
    for (int i = 0; i < m->nkeys; i++)
        if (m->keys[i].action != action) m->keys[w++] = m->keys[i];
    m->nkeys = w;
    for (int i = 0; i < n && m->nkeys < INPUT_BINDING_MAX; i++) m->keys[m->nkeys++] = (Binding){list[i], (uint8_t)action};
}

static void pads_put(InputMap *m, int layout, int action, const uint8_t *list, int n) {
    PadBinding *t = m->pads[layout];
    int w = 0;
    for (int i = 0; i < m->npads[layout]; i++)
        if (t[i].action != action) t[w++] = t[i];
    m->npads[layout] = w;
    for (int i = 0; i < n && m->npads[layout] < INPUT_PAD_BINDING_MAX; i++)
        t[m->npads[layout]++] = (PadBinding){list[i], (uint8_t)action};
}

int input_map_bind(const char *button, const char *list) {
    int action = -1;
    for (int a = 0; a < ACTION_COUNT; a++)
        if (!strcasecmp(action_names[a], button)) action = a;
    if (action < 0) { rt_log("input: bind: unknown button '%s'", button); return 0; }
    uint8_t keys[INPUT_BINDING_MAX], pads[INPUT_PAD_BINDING_MAX];
    int nk = 0, np = 0, none = 0, key_def = 0, pad_def = 0, bad = 0;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        tok = trim(tok);
        if (!strcasecmp(tok, "none")) { none = 1; continue; }
        int ok = 0;
        if (!strncasecmp(tok, "pad:", 4) && input_action_takes_pad(action)) {
            const char *name = trim(tok + 4);
            int p = pad_id(name);
            if (!strcasecmp(name, "default")) pad_def = ok = 1;
            else if (p && np < INPUT_PAD_BINDING_MAX) pads[np++] = (uint8_t)p, ok = 1;
        } else if (!strncasecmp(tok, "key:", 4)) {
            const char *name = trim(tok + 4);
            int k = key_id(name);
            if (!strcasecmp(name, "default")) key_def = ok = 1;
            else if (k && nk < INPUT_BINDING_MAX) keys[nk++] = (uint8_t)k, ok = 1;
        }
        if (!ok) {
            bad++;
            rt_log("input: bind %s: ignoring '%s' (expected pad:<name> or key:<name>; stick directions take keys only)",
                   button, tok);
        }
    }
    if (!nk && !np && !none && !key_def && !pad_def) {
        if (bad) rt_log("input: bind %s: no valid entry, keeping the defaults", button);
        return 0;
    }
    uint8_t list_k[INPUT_BINDING_MAX];
    int n = key_def ? input_map_keys_of(&defaults[input_map.key_layout], action, list_k, INPUT_BINDING_MAX) : 0;
    for (int i = 0; i < nk && n < INPUT_BINDING_MAX; i++) list_k[n++] = keys[i];
    keys_put(&input_map, action, list_k, n);
    for (int l = 0; l < PAD_LAYOUT_COUNT; l++) {   // a bind line names physical buttons: the same in every layout
        uint8_t list_p[INPUT_PAD_BINDING_MAX];
        int c = pad_def ? input_map_pads_of(&defaults[0], action, l, list_p, INPUT_PAD_BINDING_MAX) : 0;
        for (int i = 0; i < np && c < INPUT_PAD_BINDING_MAX; i++) list_p[c++] = pads[i];
        pads_put(&input_map, l, action, list_p, c);
    }
    return 1;
}

// A valid bind line that gives action other keys than the layout's own (key:default alone is the layout's own).
static int line_changes_keys(int action, const char *list) {
    char buf[256];
    int valid = 0, own = 0, other = 0;
    snprintf(buf, sizeof buf, "%s", list);
    for (char *save = NULL, *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        tok = trim(tok);
        if (!strncasecmp(tok, "key:", 4)) {
            const char *name = trim(tok + 4);
            if (!strcasecmp(name, "default")) valid = own = 1;
            else if (key_id(name)) valid = other = 1;
        } else if (!strncasecmp(tok, "pad:", 4) && input_action_takes_pad(action)) {
            const char *name = trim(tok + 4);
            valid |= !strcasecmp(name, "default") || pad_id(name);
        } else {
            valid |= !strcasecmp(tok, "none");
        }
    }
    return valid && (other || !own);
}

static const char *bind_line(int action) {
    char var[32];
    snprintf(var, sizeof var, "XCX_BIND_%s", action_names[action]);
    const char *v = cfg_get(var);
    return v && *v ? v : NULL;
}

int input_key_layout_named(const char *setting) {
    if (setting && !strcasecmp(setting, "xcx")) return KEY_LAYOUT_XCX;
    if (setting && !strcasecmp(setting, "classic")) return KEY_LAYOUT_CLASSIC;
    return -1;
}

const char *input_key_layout_name(int layout) { return layout == KEY_LAYOUT_CLASSIC ? "classic" : "xcx"; }

// The screenshot doesn't count: its key is the same in every layout.
int input_bind_lines_change_keys(void) {
    for (int a = 0; a < ACTION_COUNT; a++) {
        const char *v = a == B_SCREENSHOT ? NULL : bind_line(a);
        if (v && line_changes_keys(a, v)) return 1;
    }
    return 0;
}

// Bind lines are written against the defaults, so a player whose lines are older than the setting keeps the classic
// keys: under the new ones a key of theirs could press a second button.
static int key_layout_pick(void) {
    const int named = input_key_layout_named(cfg_get("XCX_KEY_LAYOUT"));
    if (named >= 0) return named;
    return input_bind_lines_change_keys() ? KEY_LAYOUT_CLASSIC : KEY_LAYOUT_XCX;
}

const char *input_key_layout_to_write(const InputMap *m) {
    return input_key_layout_named(cfg_get("XCX_KEY_LAYOUT")) < 0 ? input_key_layout_name(m->key_layout) : NULL;
}

void input_map_configure(void) {
    input_map = defaults[key_layout_pick()];
    for (int a = 0; a < ACTION_COUNT; a++) {
        const char *v = bind_line(a);
        if (v && input_map_bind(action_names[a], v)) rt_log("input: BIND_%s = %s", action_names[a], v);
    }
    // An action without a line gives up the default keys that a line binds to another one. The classic layout keeps to
    // what it always did: only the screenshot does.
    for (int a = 0; a < ACTION_COUNT; a++) {
        if (bind_line(a) || (input_map.key_layout == KEY_LAYOUT_CLASSIC && a != B_SCREENSHOT)) continue;
        uint8_t keys[INPUT_BINDING_MAX];
        const int n = input_map_keys_of(&input_map, a, keys, INPUT_BINDING_MAX);
        int keep = 0;
        for (int i = 0; i < n; i++) {
            int taken = 0;
            for (int j = 0; j < input_map.nkeys; j++)
                taken |= input_map.keys[j].key == keys[i] && input_map.keys[j].action != a;
            if (!taken) keys[keep++] = keys[i];
        }
        if (keep != n) keys_put(&input_map, a, keys, keep);
    }
}

int input_map_set_key(InputMap *m, int action, int slot, int key) {
    uint8_t list[INPUT_BINDING_MAX];
    int n = input_map_keys_of(m, action, list, INPUT_BINDING_MAX), lost = -1;
    if (key != KEY_NONE) {
        for (int i = 0; i < m->nkeys; i++)
            if (m->keys[i].key == key && m->keys[i].action != action) lost = m->keys[i].action;
        if (lost >= 0) {
            uint8_t other[INPUT_BINDING_MAX];
            int c = 0;
            for (int i = 0; i < m->nkeys; i++)
                if (m->keys[i].action == lost && m->keys[i].key != key) other[c++] = m->keys[i].key;
            keys_put(m, lost, other, c);
        }
        int w = 0;   // the key once in this action's list too
        for (int i = 0; i < n; i++)
            if (list[i] != key) list[w++] = list[i];
        n = w;
        if (slot < n) list[slot] = (uint8_t)key;
        else if (n < INPUT_BINDING_MAX) list[n++] = (uint8_t)key;
    } else if (slot < n) {
        memmove(list + slot, list + slot + 1, (size_t)(n - slot - 1));
        n--;
    }
    keys_put(m, action, list, n);
    return lost;
}

static int same_set(const uint8_t *a, int na, const uint8_t *b, int nb);

void input_map_reset_keys(InputMap *m) {
    memcpy(m->keys, defaults[m->key_layout].keys, sizeof m->keys);
    m->nkeys = defaults[m->key_layout].nkeys;
}

void input_map_reset_pads(InputMap *m) {
    memcpy(m->pads, defaults[0].pads, sizeof m->pads);
    memcpy(m->npads, defaults[0].npads, sizeof m->npads);
}

// Every action has its default gamepad buttons in layout.
static int pads_at_defaults(const InputMap *m, int layout) {
    for (int a = 0; a < ACTION_COUNT; a++) {
        if (!input_action_takes_pad(a)) continue;
        uint8_t p[INPUT_PAD_BINDING_MAX], dp[INPUT_PAD_BINDING_MAX];
        int np = input_map_pads_of(m, a, layout, p, INPUT_PAD_BINDING_MAX);
        if (!same_set(p, np, dp, input_map_pads_of(&defaults[0], a, layout, dp, INPUT_PAD_BINDING_MAX))) return 0;
    }
    return 1;
}

int input_map_set_pad(InputMap *m, int action, int layout, int pad) {
    uint8_t mine[INPUT_PAD_BINDING_MAX];
    int n = input_map_pads_of(m, action, layout, mine, INPUT_PAD_BINDING_MAX), other = -1;
    if (pad != PAD_NONE)
        for (int i = 0; i < m->npads[layout]; i++)
            if (m->pads[layout][i].pad == pad && m->pads[layout][i].action != action) other = m->pads[layout][i].action;
    if ((!n || mine[0] == pad) && action == B_SCREENSHOT && (other == B_A || other == B_B || other == B_PLUS || other == B_MINUS)) {
        uint8_t list[INPUT_PAD_BINDING_MAX];
        const int c = input_map_pads_of(m, other, layout, list, INPUT_PAD_BINDING_MAX);
        int left = 0;   // the buttons other keeps; a line can name one twice
        for (int i = 0; i < c; i++) left += list[i] != pad;
        if (!left) return INPUT_PAD_NEEDED;
    }
    if (other >= 0) {   // the other action gives up pad and takes this action's old button
        uint8_t list[INPUT_PAD_BINDING_MAX];
        int c = 0;
        for (int i = 0; i < m->npads[layout]; i++)
            if (m->pads[layout][i].action == other && m->pads[layout][i].pad != pad) list[c++] = m->pads[layout][i].pad;
        if (n && mine[0] != pad && c < INPUT_PAD_BINDING_MAX) list[c++] = mine[0];
        pads_put(m, layout, other, list, c);
    }
    uint8_t p = (uint8_t)pad;
    pads_put(m, layout, action, &p, pad != PAD_NONE);
    if (pads_at_defaults(m, layout)) {   // put back as it was: the layout setting moves the face buttons again
        input_map_reset_pads(m);
        return other;
    }
    const int pin[6] = {B_A, B_B, B_X, B_Y, action, other}, npin = other >= 0 ? 6 : 5;
    const int faces = action != B_SCREENSHOT || (other >= 0 && other <= B_Y);
    for (int i = faces ? 0 : 4; i < npin; i++) {
        uint8_t list[INPUT_PAD_BINDING_MAX];
        int c = input_map_pads_of(m, pin[i], layout, list, INPUT_PAD_BINDING_MAX);
        for (int l = 0; l < PAD_LAYOUT_COUNT; l++)
            if (l != layout) pads_put(m, l, pin[i], list, c);
    }
    return other;
}

// The same bindings in any order (the menu appends; a line lists them its own way).
static int same_set(const uint8_t *a, int na, const uint8_t *b, int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; i++) {
        int ca = 0, cb = 0;
        for (int j = 0; j < na; j++) ca += a[j] == a[i], cb += b[j] == a[i];
        if (ca != cb) return 0;
    }
    return 1;
}

// The gamepad buttons action has beside its default ones, when it has all its defaults and the same others in every
// layout ("pad:default, pad:l"): how many went to out, -1 otherwise.
static int pads_beside_defaults(const InputMap *m, int action, uint8_t out[INPUT_PAD_BINDING_MAX]) {
    int n = 0;
    for (int l = 0; l < PAD_LAYOUT_COUNT; l++) {
        uint8_t p[INPUT_PAD_BINDING_MAX], dp[INPUT_PAD_BINDING_MAX];
        int np = input_map_pads_of(m, action, l, p, INPUT_PAD_BINDING_MAX);
        int nd = input_map_pads_of(&defaults[0], action, l, dp, INPUT_PAD_BINDING_MAX);
        for (int d = 0; d < nd; d++) {   // each default once: "pad:default, pad:east" holds east twice in one layout
            uint8_t *at = memchr(p, dp[d], (size_t)np);
            if (!at) return -1;
            memmove(at, at + 1, (size_t)(p + np - at - 1));
            np--;
        }
        if (l && !same_set(p, np, out, n)) return -1;
        if (!l) memcpy(out, p, (size_t)(n = np));
    }
    return n;
}

void input_map_line(const InputMap *m, int action, char *out, size_t n) {
    uint8_t k[INPUT_BINDING_MAX], dk[INPUT_BINDING_MAX];
    int nk = input_map_keys_of(m, action, k, INPUT_BINDING_MAX);
    // In order too: the button prompts show the first key.
    int key_def = nk == input_map_keys_of(&defaults[m->key_layout], action, dk, INPUT_BINDING_MAX) && !memcmp(k, dk, (size_t)nk);
    int pad_def = 1;
    for (int l = 0; l < PAD_LAYOUT_COUNT; l++) {
        uint8_t p[INPUT_PAD_BINDING_MAX], dp[INPUT_PAD_BINDING_MAX];
        int np = input_map_pads_of(m, action, l, p, INPUT_PAD_BINDING_MAX);
        pad_def &= same_set(p, np, dp, input_map_pads_of(&defaults[0], action, l, dp, INPUT_PAD_BINDING_MAX));
    }
    out[0] = 0;
    if (key_def && pad_def) return;
    size_t len = 0;
#define PUT(...) (len += (size_t)snprintf(out + len, len < n ? n - len : 0, __VA_ARGS__))
    if (key_def) PUT("key:default");
    else
        for (int i = 0; i < nk; i++) PUT("%skey:%s", len ? ", " : "", key_names[k[i]]);
    if (pad_def && input_action_takes_pad(action)) PUT("%spad:default", len ? ", " : "");
    else if (!pad_def) {
        uint8_t p[INPUT_PAD_BINDING_MAX];
        int np = pads_beside_defaults(m, action, p);
        if (np >= 0) PUT("%spad:default", len ? ", " : "");
        else np = input_map_pads_of(m, action, PAD_LAYOUT_NINTENDO, p, INPUT_PAD_BINDING_MAX);
        for (int i = 0; i < np; i++) PUT("%spad:%s", len ? ", " : "", pad_names[p[i]]);
    }
    if (!len) PUT("none");
#undef PUT
}

int input_pad_layout_pick(const char *setting, int east_labelled_a) {
    if (setting && !strcasecmp(setting, "nintendo")) return PAD_LAYOUT_NINTENDO;
    if (setting && !strcasecmp(setting, "xbox")) return PAD_LAYOUT_XBOX;
    return east_labelled_a ? PAD_LAYOUT_NINTENDO : PAD_LAYOUT_XBOX;
}

// Ported from TotK Recomp's runtime/input_map.c @ a08476d1.
int input_pad_background_pick(const char *setting, int under_steam) {
    if (setting && !strcmp(setting, "1")) return 1;
    if (setting && !strcmp(setting, "0")) return 0;
    return !under_steam;
}

uint64_t input_map_pad_buttons(const uint8_t down[PAD_COUNT], int layout) {
    const PadBinding *t = input_map.pads[layout];
    uint64_t b = 0;
    for (int i = 0; i < input_map.npads[layout]; i++)
        if (t[i].action < B_SL_LEFT && down[t[i].pad]) b |= 1ull << t[i].action;
    return b;
}

uint64_t input_map_buttons(const uint8_t down[KEY_COUNT]) {
    uint64_t b = 0;
    for (int i = 0; i < input_map.nkeys; i++)
        if (input_map.keys[i].action < B_SL_LEFT && down[input_map.keys[i].key]) b |= 1ull << input_map.keys[i].action;
    return b;
}

static int walk_key;
static double walk_scale;

void input_walk_configure(const char *key, double scale) {
    walk_key = key ? key_id(key) : KEY_NONE;
    walk_scale = scale >= 0.2 && scale <= 0.9 ? scale : 0.51;
}

void input_map_stick(const uint8_t down[KEY_COUNT], int stick, int32_t out[2]) {
    int first = stick ? B_SR_LEFT : B_SL_LEFT, dir[4] = {0, 0, 0, 0};   // left, up, right, down
    for (int i = 0; i < input_map.nkeys; i++) {
        int a = input_map.keys[i].action - first;
        if (a >= 0 && a < 4 && down[input_map.keys[i].key]) dir[a] = 1;
    }
    int dx = dir[2] - dir[0], dy = dir[1] - dir[3];
    int32_t m = dx && dy ? DIAGONAL : STICK_MAX;
    // Scale the normalized keyboard vector before input.c compares it with the physical stick.
    if (!stick && walk_key != KEY_NONE && down[walk_key]) m = (int32_t)lrint(m * walk_scale);
    out[0] = dx * m;
    out[1] = dy * m;
}

void input_mouse_stick(int32_t dx, int32_t dy, double dt_s, float sens, int32_t out[2]) {
    out[0] = out[1] = 0;
    if (!(dt_s > 0) || !(sens > 0)) return;
    double k = STICK_MAX * (double)sens / (MOUSE_FULL_CPS * dt_s);
    double x = dx * k, y = -dy * k, len = sqrt(x * x + y * y);
    if (len > STICK_MAX) { x *= STICK_MAX / len; y *= STICK_MAX / len; }
    out[0] = (int32_t)lrint(x);
    out[1] = (int32_t)lrint(y);
}

// One axis per axis: the offset taken off and stretched back to full (the edge on the side the offset leans to is that
// much closer), clamped, then zeroed under d.
static int32_t stick_axis(int32_t v, int32_t c, int32_t d) {
    double a = (double)v - c;
    if (c) a = a * STICK_MAX / (STICK_MAX - abs(c));
    int32_t r = (int32_t)lrint(a < -STICK_MAX ? -STICK_MAX : a > STICK_MAX ? STICK_MAX : a);
    return r > -d && r < d ? 0 : r;
}

void input_stick_shape(int32_t x, int32_t y, int32_t cx, int32_t cy, float dead, int round, int32_t out[2]) {
    out[0] = out[1] = 0;
    double dz = !(dead > 0) ? 0 : dead > 0.9f ? 0.9 : dead;
    if (!round) {
        int32_t d = (int32_t)lrint(dz * STICK_MAX);
        out[0] = stick_axis(x, cx, d);
        out[1] = -stick_axis(y, cy, d);
        return;
    }
    double dx = (double)x - cx, dy = -((double)y - cy), len = sqrt(dx * dx + dy * dy);
    double full = STICK_MAX - (abs(cx) > abs(cy) ? abs(cx) : abs(cy));
    double d = dz * full;
    if (len <= d || full <= d) return;
    double m = (len - d) / (full - d);
    if (m > 1) m = 1;
    out[0] = (int32_t)lrint(dx / len * m * STICK_MAX);
    out[1] = (int32_t)lrint(dy / len * m * STICK_MAX);
}

int input_stick_center_parse(const char *s, int32_t *cx, int32_t *cy) {
    *cx = *cy = 0;
    int x, y;
    char tail;
    if (!s || sscanf(s, " %d , %d %c", &x, &y, &tail) != 2) return 0;
    *cx = x < -INPUT_STICK_CENTER_MAX ? -INPUT_STICK_CENTER_MAX : x > INPUT_STICK_CENTER_MAX ? INPUT_STICK_CENTER_MAX : x;
    *cy = y < -INPUT_STICK_CENTER_MAX ? -INPUT_STICK_CENTER_MAX : y > INPUT_STICK_CENTER_MAX ? INPUT_STICK_CENTER_MAX : y;
    return 1;
}

// Minus and Plus held together open or close the menu. *held: latched from the poll where both go down until neither is
// down (the caller keeps it). Every poll of the latch reports neither to the game, so releasing one button first does not
// leak the other; Minus alone before Plus reaches the game unchanged. With the menu open the game sees a neutral pad.
// Returns 1 in the poll where both go down: the caller toggles the menu once.
static int chord(int *held, uint64_t *buttons, uint64_t combo) {
    uint64_t raw = *buttons & combo;
    int edge = 0;
    if (*held) {
        *held = raw != 0;
    } else if (raw == combo) {
        *held = 1;
        edge = 1;
    }
    if (*held) *buttons &= ~combo;
    return edge;
}

int input_menu_gate(int *held, int menu_open, uint64_t *buttons, int32_t sticks[4]) {
    int edge = chord(held, buttons, 1ull << B_MINUS | 1ull << B_PLUS);
    if (menu_open) {
        *buttons = 0;
        sticks[0] = sticks[1] = sticks[2] = sticks[3] = 0;
    }
    return edge;
}

// Both stick clicks held together step the performance overlay as F10 does (a gamepad has no F10: the Steam Deck in
// Game Mode). The same latch as the menu's above; the game sees neither click while it holds.
int input_overlay_gate(int *held, uint64_t *buttons) {
    return chord(held, buttons, 1ull << B_STICK_L | 1ull << B_STICK_R);
}

// All four shoulder buttons held together for a second open the Quit Game prompt (issue #153), a chord play hardly
// makes by chance. The game sees none of the four from the poll where the last of them goes down until all four are up
// again, the same latch as the menu's above. A button let go before the second is up cancels; the four must go down
// again.
int input_quit_gate(InputQuitHold *q, uint64_t now_ns, uint64_t *buttons) {
    const uint64_t combo = 1ull << B_L | 1ull << B_R | 1ull << B_ZL | 1ull << B_ZR;
    int all = (*buttons & combo) == combo;
    if (chord(&q->held, buttons, combo)) {
        q->since = now_ns;
        q->fired = 0;
    }
    if (!q->held || q->fired) return 0;
    if (!all || now_ns - q->since < INPUT_QUIT_HOLD_NS) {
        if (!all) q->fired = 1;
        return 0;
    }
    q->fired = 1;
    return 1;
}
