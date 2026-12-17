// Status lines under the mods' rows in the F1 Mods tab (mod_status.h, docs/mod-status.md). A small table, one entry
// per mod, kept under a lock: features set lines from the game's thread, the menu reads them on the render thread.
#include "mod_status.h"
#include "host.h"
#include "mod_state.h"
#include "platform/platform.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    char mod[65];
    UiTextId text;
    int32_t args[MOD_STATUS_ARGS];
    int nargs;
    uint32_t loads;   // mod_state_loads() when it was set: shown while that state is the one held
} Line;

static PlatMutex lock = PLAT_MUTEX_INIT;
static Line lines[MOD_STATUS_MAX];
static int count;   // written under the lock; read without it only to skip the lock when 0 (mod_status_line): a
                    // stale 0 hides a line set that moment until the next frame, a stale nonzero costs one lookup

// Cuts s to at most cap - 1 bytes, never inside a UTF-8 character (the menu's Russian and Chinese text).
static void cut_whole(char *s, size_t cap) {
    size_t n = strlen(s);
    if (n < cap) return;
    n = cap - 1;
    while (n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;
    s[n] = 0;
}

const char *mod_status_format(const char *text, const int32_t *args, int nargs, char *out, size_t cap) {
    if (!cap) return out;
    char buf[MOD_STATUS_TEXT * 2];
    size_t n = 0;
    int next = 0;
    for (const char *p = text ? text : ""; *p && n < sizeof buf - 16; ++p) {
        if (*p != '%') { buf[n++] = *p; continue; }
        if (p[1] == '%') { buf[n++] = '%'; ++p; continue; }
        int at = -1;
        const char *q = p + 1;
        if (*q >= '1' && *q <= '0' + MOD_STATUS_ARGS && q[1] == '$' && q[2] == 'd') { at = *q - '1'; q += 2; }
        else if (*q == 'd') at = next++;
        else { buf[n++] = '%'; continue; }   // anything else is text: a line never reads past its own numbers
        n += (size_t)snprintf(buf + n, sizeof buf - n, "%ld", (long)(at < nargs && args ? args[at] : 0));
        p = q;
    }
    buf[n] = 0;
    cut_whole(buf, cap);
    memcpy(out, buf, strlen(buf) + 1);
    return out;
}

static int find(const char *mod) {
    for (int i = 0; i < count; ++i)
        if (!strcmp(lines[i].mod, mod)) return i;
    return -1;
}

void mod_status_set(const char *mod_id, UiTextId text, const int32_t *args, int nargs) {
    if (!mod_id || !mod_id[0] || strlen(mod_id) > 64 || (unsigned)text >= UI_TEXT_COUNT || nargs < 0 ||
        nargs > MOD_STATUS_ARGS || (nargs && !args)) {
        rt_log("mods: status line for \"%.64s\" ignored: bad mod id, text id %d or %d numbers", mod_id ? mod_id : "",
               (int)text, nargs);
        return;
    }
    uint32_t loads = mod_state_loads();
    plat_mutex_lock(&lock);
    int i = find(mod_id);
    if (i < 0 && count < MOD_STATUS_MAX) i = __atomic_add_fetch(&count, 1, __ATOMIC_RELAXED) - 1;
    if (i < 0)   // full: a line from an earlier state shows nowhere any more, so it makes room
        for (int k = 0; k < count && i < 0; ++k)
            if (lines[k].loads != loads) i = k;
    if (i >= 0) {
        Line *l = &lines[i];
        snprintf(l->mod, sizeof l->mod, "%s", mod_id);
        l->text = text;
        l->nargs = nargs;
        memset(l->args, 0, sizeof l->args);
        if (nargs) memcpy(l->args, args, (size_t)nargs * sizeof *args);
        l->loads = loads;
    }
    plat_mutex_unlock(&lock);
    if (i < 0) rt_log("mods: status line for %s ignored: %d mods have one already", mod_id, MOD_STATUS_MAX);
}

void mod_status_clear(const char *mod_id) {
    if (!mod_id) return;
    plat_mutex_lock(&lock);
    int i = find(mod_id);
    if (i >= 0) lines[i] = lines[__atomic_sub_fetch(&count, 1, __ATOMIC_RELAXED)];
    plat_mutex_unlock(&lock);
}

int mod_status_line(const char *mod_id, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (!mod_id || !cap || !__atomic_load_n(&count, __ATOMIC_RELAXED)) return 0;   // none set: no lock taken
    uint32_t loads = mod_state_loads();
    Line l;
    plat_mutex_lock(&lock);
    int i = find(mod_id);
    if (i >= 0) l = lines[i];
    plat_mutex_unlock(&lock);
    if (i < 0 || l.loads != loads) return 0;
    mod_status_format(menu_text(l.text), l.args, l.nargs, out, cap);
    return out[0] != 0;
}
