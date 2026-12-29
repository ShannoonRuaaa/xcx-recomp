// Mods that change places at the next start: see mod_journal.h.
#include "mod_journal.h"

#include "mod_id_rule.h"
#include "mod_mark.h"
#include "platform/platform.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define HEAD "xcx mod journal 1"
#define J_PATH 4400
#define READY ".queue/ready"
#define BACK ".queue/back"
#define VERSIONS ".versions"
#define OUT ".versions/.out"

typedef struct { ModJournalLine at[MOD_JOURNAL_MAX]; int n, bad; } Journal;   // bad: UNREADABLE or DAMAGED, never written over
enum { UNREADABLE = 1, DAMAGED };   // not now, as while another program holds it; it was read, and it is no journal of this build

static int id_ok(const char *id) { return mod_id_valid(id, strlen(id)); }

static PlatMutex j_lock = PLAT_MUTEX_INIT;   // this process's threads; PlatFile *held: other processes
static int (*good_is)(const char *parent, const char *id);

void mod_journal_good(int (*is)(const char *parent, const char *id)) { good_is = is; }
static int (*whole_is)(const char *path);
void mod_journal_whole(int (*is)(const char *path)) { whole_is = is; }

#define LEFT_MAX 32
static struct { char id[65]; int why; } left[LEFT_MAX];   // "": a free place
static PlatMutex left_lock = PLAT_MUTEX_INIT;   // the menu asks while the library's thread works
void mod_journal_damaged_over(const char *id) {
    plat_mutex_lock(&left_lock);
    for (int i = 0; i < LEFT_MAX; i++)
        if (!strcmp(left[i].id, id)) left[i].id[0] = 0;
    plat_mutex_unlock(&left_lock);
}
static void left_add(const char *id, int why) {
    int at = 0;
    mod_journal_damaged_over(id);
    plat_mutex_lock(&left_lock);
    while (at < LEFT_MAX && left[at].id[0]) at++;
    if (at < LEFT_MAX) snprintf(left[at].id, sizeof left[at].id, "%s", id), left[at].why = why;
    plat_mutex_unlock(&left_lock);
}
int mod_journal_damaged_at(int n, char id[65]) {
    int why = 0;
    id[0] = 0;
    plat_mutex_lock(&left_lock);
    for (int i = 0; i < LEFT_MAX && !why; i++)
        if (left[i].id[0] && !n--) memcpy(id, left[i].id, 65), why = left[i].why;
    plat_mutex_unlock(&left_lock);
    return why;
}
int mod_journal_damaged(const char *id) {
    char it[65];
    for (int i = 0, why; (why = mod_journal_damaged_at(i, it)); i++)
        if (!strcmp(it, id)) return why == MOD_JOURNAL_DAMAGED;
    return 0;
}

static void j_path(char out[J_PATH], const char *mods, const char *in, const char *id) {
    snprintf(out, J_PATH, "%s/%s%s%s", mods, in, in[0] ? "/" : "", id);
}
static int j_there(const char *path) { return plat_fs_kind(path) != PLAT_FS_MISSING; }
static int in_there(const char *mods, const char *in, const char *id) {
    char p[J_PATH];
    j_path(p, mods, in, id);
    return j_there(p);
}
// in/<id> to to/<id>, both below mods ("" for mods itself).
static int j_move(const char *mods, const char *in, const char *to, const char *id) {
    char a[J_PATH], b[J_PATH], dir[J_PATH];
    j_path(a, mods, in, id), j_path(b, mods, to, id);
    if (to[0]) {
        j_path(dir, mods, to, "");
        dir[strlen(dir) - 1] = 0;
        if (plat_fs_kind(dir) != PLAT_FS_DIR) plat_file_mkdir_p(dir);
    }
    return plat_fs_rename(a, b, 1) == PLAT_FS_OK;
}

// ---- deleting

static int j_rm_entry(const char *name, int kind, uint64_t size, void *ctx);
static void j_rm(const char *path) {
    const int kind = plat_fs_kind(path);
    if (kind == PLAT_FS_DIR) plat_fs_list(path, j_rm_entry, (void *)path), plat_fs_rmdir(path);
    else if (kind != PLAT_FS_MISSING) plat_fs_unlink(path);
}
static int j_rm_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)kind, (void)size;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return 1;
    char *path = malloc(J_PATH);
    if (!path) return 0;
    if (snprintf(path, J_PATH, "%s/%s", (const char *)ctx, name) < J_PATH) j_rm(path);
    free(path);
    return 1;
}
// Renamed to .del- first (mod_library.c, cleanup, deletes those): half of a folder must not pass for a version. What can't be renamed
// stays whole.
static void j_discard(const char *mods, const char *in, const char *id) {
    static int nth;
    char from[J_PATH], gone[J_PATH];
    j_path(from, mods, in, id);
    if (!j_there(from)) return;
    snprintf(gone, sizeof gone, "%s/.del-%s-%llu", mods, id, (unsigned long long)plat_now_ms() * 10 + (unsigned)(nth++ % 10));
    if (plat_fs_rename(from, gone, 0) == PLAT_FS_OK) j_rm(gone);
}

// Where a folder goes when it is kept for the player. 0 when it can't be made.
static int own_path(const char *mods, const char *id, int aside, char out[J_PATH]) {
    char dir[J_PATH], stamp[24] = "";
    snprintf(dir, sizeof dir, "%s/.previous", mods);
    plat_file_mkdir_p(dir);
    if (plat_fs_kind(dir) != PLAT_FS_DIR) return 0;
    snprintf(out, J_PATH, "%s/.previous/%s", mods, id);
    if (!aside && !j_there(out)) return 1;
    const time_t now = time(NULL);
    const struct tm *t = localtime(&now);
    if (t) strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", t);
    for (int k = 1; k < 1000; k++) {
        snprintf(out, J_PATH, k > 1 ? "%s/.previous/%s~%s-%d" : "%s/.previous/%s~%s", mods, id, stamp, k);
        if (!j_there(out)) return 1;
    }
    return 0;
}
void mod_journal_keep_own(const char *mods, const char *path, const char *id, int aside) {
    char to[J_PATH];
    if (own_path(mods, id, aside, to) && plat_fs_rename(path, to, 1) == PLAT_FS_OK)
        rt_log("mod library: the folder %s had is kept in mods/.previous/%s", id, strrchr(to, '/') + 1);
    else rt_log("mod library: the folder %s had is still in %s", id, path);
}

// ---- the journal

static PlatFile *hold(const char *mods, uint32_t wait_ms, int *ok) {
    char path[J_PATH];
    plat_mutex_lock(&j_lock);
    j_path(path, mods, "", ".queue");
    if (plat_fs_kind(path) != PLAT_FS_DIR) plat_file_mkdir_p(path);
    j_path(path, mods, ".queue", "lock");
    int err;
    PlatFile *f = plat_fs_open(path, 1, &err);
    if (!f && !(f = plat_fs_create(path, &err))) f = plat_fs_open(path, 1, &err);
    const int got = f ? plat_file_lock(f, wait_ms) : PLAT_LOCK_TIMEOUT;
    *ok = got != PLAT_LOCK_TIMEOUT;
    if (f && got != PLAT_LOCK_OK) plat_file_close(f), f = NULL;
    if (!*ok) rt_log("mods: another copy of the game is changing the mods folder"), plat_mutex_unlock(&j_lock);
    return f;
}
static void let_go_of(PlatFile *f) {
    if (f) plat_file_unlock(f), plat_file_close(f);
    plat_mutex_unlock(&j_lock);
}

// A missing journal is an empty one. One that can't be read, or not to its end, is bad: what waits stays, and nothing is written over it.
// The next start puts a damaged one aside (put_aside).
static Journal *j_read(const char *mods) {
    static int told;
    Journal *j = calloc(1, sizeof *j);
    char path[J_PATH];
    uint64_t size = 0;
    j_path(path, mods, ".queue", "journal.txt");
    char *text = j ? (char *)plat_file_read(path, &size) : NULL;
    if (!j) return NULL;
    if (!text) {
        int64_t bytes = 0, mtime;
        const int kind = plat_fs_kind(path);
        if (kind != PLAT_FS_MISSING) j->bad = kind != PLAT_FS_FILE || (plat_file_stat(path, &bytes, &mtime) && !bytes) ? DAMAGED : UNREADABLE;
        goto out;
    }
    char *p = text, *e;
    const int known = !strncmp(text, HEAD, sizeof HEAD - 1) && (text[sizeof HEAD - 1] == '\n' || text[sizeof HEAD - 1] == '\r');
    j->bad = !known || strlen(text) != size || text[size - 1] != '\n' ? DAMAGED : 0;   // it is written whole: one cut short is damaged
    for (int head = 1; !j->bad && (e = strchr(p, '\n')); p = e + 1, head = 0) {
        *e = 0;
        if (head || !p[strspn(p, " \r")]) continue;
        ModJournalLine l = {0};
        char what[8];
        unsigned long long mark;
        if (sscanf(p, "%d %7s %d %llx %64s", &l.group, what, &l.own, &mark, l.id) != 5 || (strcmp(what, "back") && strcmp(what, "update")) ||
            j->n == MOD_JOURNAL_MAX) {
            j->bad = DAMAGED;
        } else if (id_ok(l.id)) {   // it is a folder's name
            l.back = what[0] == 'b', l.mark = mark;
            j->at[j->n++] = l;
        }
    }
    free(text);
out:
    if (j->bad) {
        j->n = 0;
        if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED))
            rt_log(j->bad == DAMAGED ? "mods: %s is damaged or of a newer build: a start puts it aside, and until then nothing changes places"
                                     : "mods: %s can't be read now, so nothing changes places and what waits stays there", path);
    }
    return j;
}
static int j_write(const char *mods, const Journal *j) {
    char path[J_PATH];
    j_path(path, mods, ".queue", "journal.txt");
    if (j->bad) return 0;
    if (!j->n) {
        if (j_there(path)) plat_fs_unlink(path);
        return !j_there(path);
    }
    const size_t cap = 64 + (size_t)j->n * 130;
    char *t = malloc(cap);
    if (!t) return 0;
    size_t len = (size_t)snprintf(t, cap, HEAD "\n");
    for (int i = 0; i < j->n; i++)
        len += (size_t)snprintf(t + len, cap - len, "%d %s %d %llx %s\n", j->at[i].group, j->at[i].back ? "back" : "update", j->at[i].own,
                                (unsigned long long)j->at[i].mark, j->at[i].id);
    const int ok = plat_file_write_atomic(path, t, len);
    free(t);
    if (!ok) rt_log("mods: %s could not be written", path);
    return ok;
}
static int line_of(const Journal *j, const char *id) {
    for (int i = 0; i < j->n; i++)
        if (!strcmp(j->at[i].id, id)) return i;
    return -1;
}
static void line_cut(Journal *j, int i) { memmove(&j->at[i], &j->at[i + 1], (size_t)(--j->n - i) * sizeof j->at[0]); }

// ---- the versions before

static int j_good(const char *mods, const char *in, const char *id) {
    char parent[J_PATH];
    snprintf(parent, sizeof parent, "%s/%s", mods, in);
    return good_is && good_is(parent, id);
}
// A version that is not needed any more: gone for good only when it is as its install left it. One the player changed, or that can't be
// read to tell, is theirs and goes to mods/.previous.
static void version_discard(const char *mods, const char *in, const char *id) {
    char path[J_PATH];
    j_path(path, mods, in, id);
    if (!j_there(path)) return;
    if (!whole_is || whole_is(path) > 0) j_discard(mods, in, id);
    else mod_journal_keep_own(mods, path, id, 1);
}
// The one version before of the two a change leaves: the newer, but never at the cost of the one that ran in the last good start.
static void one_version(const char *mods, const char *id) {
    if (!in_there(mods, OUT, id)) return;
    if (in_there(mods, VERSIONS, id)) {
        if (!j_good(mods, OUT, id) || j_good(mods, VERSIONS, id)) return version_discard(mods, OUT, id);
        version_discard(mods, VERSIONS, id);
    }
    j_move(mods, OUT, VERSIONS, id);
}

static int size_entry(const char *name, int kind, uint64_t size, void *ctx);
typedef struct { char path[J_PATH]; uint64_t sum; } SizeWalk;
static int size_entry(const char *name, int kind, uint64_t size, void *ctx) {
    SizeWalk *w = ctx;
    const size_t len = strlen(w->path);
    if (kind != PLAT_FS_DIR) return w->sum += size, 1;
    if (!strcmp(name, ".") || !strcmp(name, "..") || snprintf(w->path + len, sizeof w->path - len, "/%s", name) >= (int)(sizeof w->path - len))
        return w->path[len] = 0, 1;
    plat_fs_list(w->path, size_entry, w);
    w->path[len] = 0;
    return 1;
}
static uint64_t bytes_in(const char *path) {
    SizeWalk *w = calloc(1, sizeof *w);
    if (!w) return 0;
    snprintf(w->path, sizeof w->path, "%s", path);
    plat_fs_list(w->path, size_entry, w);
    const uint64_t sum = w->sum;
    free(w);
    return sum;
}
typedef struct { char (*id)[65]; int n; } Names;
static int name_entry(const char *name, int kind, uint64_t size, void *ctx) {
    (void)size;
    Names *l = ctx;
    if (kind == PLAT_FS_DIR && id_ok(name) && l->n < MOD_JOURNAL_MAX) snprintf(l->id[l->n++], 65, "%s", name);
    return 1;
}
static Names names_in(const char *mods, const char *in) {
    Names l = {malloc(MOD_JOURNAL_MAX * sizeof *l.id), 0};
    char dir[J_PATH];
    snprintf(dir, sizeof dir, "%s/%s", mods, in);
    if (l.id && plat_fs_kind(dir) == PLAT_FS_DIR) plat_fs_list(dir, name_entry, &l);
    return l;
}

// The place of id among the lines of kept.txt, -1 when it isn't there.
static int kept_at(const char *text, const char *id) {
    const size_t n = strlen(id);
    int at = 0;
    for (const char *p = text; p && *p; at++) {
        if (!strncmp(p, id, n) && p[n] == '\n') return at;
        p = strchr(p, '\n');
        if (p) p++;
    }
    return -1;
}
// The mods of the journal's group, or id alone when it isn't NULL, have a new version before: they are the last in kept.txt, and the oldest
// go while there are too many bytes. Never one of a mod with a line in j: a change that isn't finished may have its only copy there. One
// that is not as an install left it is the player's own, and is kept for them instead.
static uint64_t g_versions_max = MOD_VERSIONS_MAX;
static int kept_rank(const Journal *j, int group, const char *id, const char *it, const char *old) {
    const int at = line_of(j, it);
    return (id ? !strcmp(it, id) : at >= 0 && j->at[at].group == group) ? INT_MAX : kept_at(old, it);
}
static void noted(const char *mods, const Journal *j, int group, const char *id) {
    Names have = names_in(mods, VERSIONS);
    char path[J_PATH];
    uint64_t size = 0, sum = 0, *bytes = calloc((size_t)have.n + 1, sizeof *bytes);
    j_path(path, mods, VERSIONS, "kept.txt");
    char *old = (char *)plat_file_read(path, &size), *text = malloc((size_t)have.n * 66 + 1);
    int *order = calloc((size_t)have.n + 1, sizeof *order), n = 0;
    if (!have.id || !bytes || !text || !order) goto out;
    for (int i = 0; i < have.n; i++) {
        char at_dir[J_PATH];
        j_path(at_dir, mods, VERSIONS, have.id[i]);
        sum += bytes[i] = bytes_in(at_dir);
        const int rank = kept_rank(j, group, id, have.id[i], old);
        int at = n++;   // sorted in by its place in kept.txt: one it doesn't know first, the new ones last
        for (; at && kept_rank(j, group, id, have.id[order[at - 1]], old) > rank; at--) order[at] = order[at - 1];
        order[at] = i;
    }
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        const char *it = have.id[order[i]];
        if (sum > g_versions_max && !j->bad && line_of(j, it) < 0 && !(id && !strcmp(it, id)) && !j_good(mods, VERSIONS, it)) {
            char at_dir[J_PATH];
            j_path(at_dir, mods, VERSIONS, it);
            const int is = whole_is ? whole_is(at_dir) : 1;   // -1: it can't be read now, so it stays
            if (is > 0) j_discard(mods, VERSIONS, it);
            else if (!is) mod_journal_keep_own(mods, at_dir, it, 1);
            if (!j_there(at_dir)) {
                rt_log("mods: the version before of %s goes: the kept ones take too much room", it);
                sum -= bytes[order[i]];
                continue;
            }
        }
        len += (size_t)snprintf(text + len, 67, "%s\n", it);
    }
    plat_file_write_atomic(path, text, len);
out:
    free(have.id), free(bytes), free(old), free(text), free(order);
}

static void keep_as_version(const char *mods, const char *path, const char *id) {
    char to[J_PATH];
    one_version(mods, id);
    if (in_there(mods, VERSIONS, id) && !j_move(mods, VERSIONS, OUT, id)) return;   // path stays for the next start
    snprintf(to, sizeof to, "%s/%s", mods, VERSIONS);
    if (plat_fs_kind(to) != PLAT_FS_DIR) plat_file_mkdir_p(to);
    j_path(to, mods, VERSIONS, id);
    if (plat_fs_rename(path, to, 1) != PLAT_FS_OK) rt_log("mods: the version before of %s is still in %s", id, path);
    one_version(mods, id);
    Journal *j = j_read(mods);
    if (j) noted(mods, j, 0, id);
    free(j);
}
void mod_journal_keep(const char *mods, const char *path, const char *id) {
    int ok;
    if (!id_ok(id)) return;
    PlatFile *f = hold(mods, 2000, &ok);
    if (!ok) return;
    keep_as_version(mods, path, id);
    let_go_of(f);
}

// ---- a change

static const char *source(const ModJournalLine *l) { return l->back ? BACK : READY; }

// mods/<id> and the version before are again what they were; the waiting folder is, or goes back, in its place.
static void undo(const char *mods, const ModJournalLine *l) {
    if (!in_there(mods, VERSIONS, l->id)) return;   // there was no copy: the new one stays
    if (in_there(mods, "", l->id) && !j_move(mods, "", source(l), l->id)) return;
    if (j_move(mods, VERSIONS, "", l->id) && in_there(mods, OUT, l->id)) j_move(mods, OUT, VERSIONS, l->id);
}
// 1 when mods/<id> is the version that waited; 0 when it was refused, and all is as before.
static int change(const char *mods, const ModJournalLine *l) {
    const char *id = l->id;
    if (!in_there(mods, source(l), id)) return 1;   // done, before the start was cut off
    if (in_there(mods, "", id)) {
        one_version(mods, id);
        if (in_there(mods, VERSIONS, id) && !j_move(mods, VERSIONS, OUT, id)) return 0;
        if (!j_move(mods, "", VERSIONS, id)) {
            if (in_there(mods, OUT, id)) j_move(mods, OUT, VERSIONS, id);
            return 0;
        }
    }
    if (j_move(mods, source(l), "", id)) return 1;
    undo(mods, l);
    return 0;
}
// Every version of the group has left the place where it waited, and only the lines are left: the journal could not be written then. A mod
// of it may be removed since.
static int group_done(const char *mods, const Journal *j, int group) {
    for (int i = 0; i < j->n; i++)
        if (j->at[i].group == group && in_there(mods, source(&j->at[i]), j->at[i].id)) return 0;
    return 1;
}
static int half_done(const char *mods, const ModJournalLine *l) {
    return !in_there(mods, source(l), l->id) || !in_there(mods, "", l->id);
}
// Whether the copy the line was written for is gone, or another one is in its place: by hand, or by XCX Setup, which knows nothing of
// the journal. A change of ours that was cut off looks alike from mods/<id> alone, but it left that copy in .versions/<id>.
static int stale(const char *mods, const ModJournalLine *l) {
    const int waits = in_there(mods, source(l), l->id);
    if (in_there(mods, "", l->id)) {
        const uint64_t mark = mod_mark(mods, l->id);
        if (!waits) return mark && mark == l->mark;   // the version that waited is gone instead
        return mark && l->mark && mark != l->mark;
    }
    if (!waits || !in_there(mods, VERSIONS, l->id)) return 1;
    char vers[J_PATH];
    snprintf(vers, sizeof vers, "%s/%s", mods, VERSIONS);
    const uint64_t mark = mod_mark(vers, l->id);
    return mark && l->mark && mark != l->mark;   // 0: it couldn't be told then, and the copy there may be the only one
}

static void source_clear(const char *mods, const char *id);

// Every mod of the group is as before the change. 0 when a mod is still without a folder: its line has to stay for another start.
static int undo_group(const char *mods, const Journal *j, int group) {
    int ok = 1;
    for (int i = j->n; i--;)
        if (j->at[i].group == group && half_done(mods, &j->at[i])) undo(mods, &j->at[i]), ok &= in_there(mods, "", j->at[i].id);
    return ok;
}
// The group's lines go, and then the versions that waited. 0 when the journal can't be written.
static int drop_group(const char *mods, Journal *j, int group) {
    static Journal was;   // under the lock of hold
    was = *j;
    for (int i = j->n; i--;)
        if (j->at[i].group == group) line_cut(j, i);
    const int ok = j_write(mods, j);
    for (int i = 0; ok && i < was.n; i++)
        if (was.at[i].group == group) source_clear(mods, was.at[i].id);
    return ok;
}

// The others of the group stay as they were too; what is said of one already goes first. Before drop_group.
static void left_with(const char *mods, const Journal *j, int group) {
    char it[65];
    for (int i = 0; i < j->n; i++) {
        int said = j->at[i].group != group || !in_there(mods, "", j->at[i].id);
        for (int k = 0; !said && mod_journal_damaged_at(k, it); k++) said = !strcmp(it, j->at[i].id);
        if (!said) left_add(j->at[i].id, MOD_JOURNAL_WITH);
    }
}

// Whether the versions of the group that still wait are what was put there. 0 when one can't be read now (another start tries again), or
// is damaged: then all of the group is off, and the mods stay as they were.
static int group_whole(const char *mods, Journal *j, int group) {
    int bad = 0;
    for (int i = 0; whole_is && i < j->n; i++) {
        const ModJournalLine *l = &j->at[i];
        char path[J_PATH];
        j_path(path, mods, source(l), l->id);
        if (l->group != group || !j_there(path)) continue;
        const uint64_t mb = bytes_in(path) >> 20;
        if (mb >= 50) rt_log("mods: looking at the %llu MB of %s that waited, before they take their place", (unsigned long long)mb, l->id);
        const int is = whole_is(path);
        if (is > 0) continue;
        if (is < 0) {
            rt_log("mods: the version of %s that waits can't be read now: tried again at the next start", l->id);
            undo_group(mods, j, group);
            return 0;
        }
        rt_log("mods: the version of %s that waited is damaged; the one from before stays", l->id);
        left_add(l->id, MOD_JOURNAL_DAMAGED);
        bad = 1;
    }
    if (!bad) return 1;
    if (!undo_group(mods, j, group)) return 0;
    left_with(mods, j, group);
    for (int i = 0; i < j->n; i++)   // a download that is damaged goes, and a kept version is no longer the one before
        if (j->at[i].group == group && mod_journal_damaged(j->at[i].id)) {
            if (j->at[i].back) version_discard(mods, BACK, j->at[i].id);
            else j_discard(mods, READY, j->at[i].id);
        }
    drop_group(mods, j, group);
    return 0;
}

// All of a group, or none of it; its lines go from the journal.
static int run_group(const char *mods, Journal *j, int group, ModJournalPlaced placed) {
    int i = 0;
    if (!group_whole(mods, j, group)) return 0;
    for (; i < j->n; i++)
        if (j->at[i].group == group && !change(mods, &j->at[i])) break;
    if (i < j->n) {
        rt_log("mods: %s could not change to the version that waits (a file of it may be open): tried again at the next start", j->at[i].id);
        while (i--)
            if (j->at[i].group == group) undo(mods, &j->at[i]);
        return 0;
    }
    char vers[J_PATH];
    snprintf(vers, sizeof vers, "%s/%s", mods, VERSIONS);
    int refused = 0;
    for (i = 0; i < j->n; i++) {   // the player's own copies leave .versions before anything there is counted or deleted
        const ModJournalLine *l = &j->at[i];
        if (l->group != group) continue;
        const int theirs = l->own && in_there(mods, VERSIONS, l->id);
        const uint64_t mark = theirs ? mod_mark(vers, l->id) : 0;
        if (theirs && (!mark || !l->mark || mark == l->mark)) {   // another one is the version before it: a start cut off here moved theirs
            char path[J_PATH];
            j_path(path, mods, VERSIONS, l->id);
            mod_journal_keep_own(mods, path, l->id, 0);
            refused |= j_there(path);
        }
    }
    for (i = 0; i < j->n; i++) {
        const ModJournalLine *l = &j->at[i];
        if (l->group != group) continue;
        one_version(mods, l->id);
        if (placed) placed(l->id, l->back);
        rt_log("mods: %s is %s now", l->id, l->back ? "the version from before" : "the new version");
    }
    noted(mods, j, group, NULL);
    if (refused) return 1;   // the lines stay: the next start finds the change done, and moves the player's copy then
    for (i = j->n; i--;)
        if (j->at[i].group == group) line_cut(j, i);
    j_write(mods, j);
    return 1;
}

// What waits for id without a line in the journal: a download goes, a kept version is the kept one again. Never to mods/<id>, where a
// mod somebody removed would be back.
static void source_clear(const char *mods, const char *id) {
    for (int back = 0; back < 2; back++) {
        const char *in = back ? BACK : READY;
        if (!in_there(mods, in, id)) continue;
        if (back && !in_there(mods, VERSIONS, id)) j_move(mods, BACK, VERSIONS, id);
        else if (back) version_discard(mods, BACK, id);
        else j_discard(mods, READY, id);
    }
}

static void tidy(const char *mods, const Journal *j) {
    static const char *const in[] = {READY, BACK, OUT};
    for (int k = 0; k < 3; k++) {
        Names l = names_in(mods, in[k]);
        for (int i = 0; i < l.n; i++) {
            const int at = line_of(j, l.id[i]);
            if (at >= 0 && (k < 2 || half_done(mods, &j->at[at]))) continue;   // a change cut off before its first folder moved isn't half done
            if (k < 2) source_clear(mods, l.id[i]);
            else one_version(mods, l.id[i]);
        }
        free(l.id);
    }
}

// A damaged journal goes under another name, and what waited is dropped: with its lines gone, nothing says which copy it was for. First
// each mod that a change cut off had taken out of its place is back, so a start cut off in here does the same again. 0 when the journal
// has to stay.
static int put_aside(const char *mods, Journal *j) {
    Names wait[2] = {names_in(mods, READY), names_in(mods, BACK)}, kept = {0};
    char from[J_PATH], to[J_PATH];
    int ok = 1;
    for (int back = 0; back < 2; back++)
        for (int i = 0; i < wait[back].n; i++) {
            ModJournalLine l = {.back = back};
            memcpy(l.id, wait[back].id[i], sizeof l.id);
            if (in_there(mods, "", l.id) || !in_there(mods, VERSIONS, l.id)) continue;
            undo(mods, &l);
            ok &= in_there(mods, "", l.id);
        }
    // A change that was done but for its line may have left the player's own copy as the version before, which can go one day.
    if (whole_is && ok) kept = names_in(mods, VERSIONS);
    for (int i = 0; i < kept.n; i++) {
        j_path(from, mods, VERSIONS, kept.id[i]);
        if (!in_there(mods, READY, kept.id[i]) && !in_there(mods, BACK, kept.id[i]) && !whole_is(from)) mod_journal_keep_own(mods, from, kept.id[i], 0);
    }
    j_path(from, mods, ".queue", "journal.txt"), j_path(to, mods, ".queue", "journal.damaged.txt");
    if (ok) j_rm(to);
    ok = ok && plat_fs_rename(from, to, 0) == PLAT_FS_OK;
    if (ok) {
        rt_log("mods: the damaged list of what waits is now %s, and what waited is dropped", to);
        for (int back = 0; back < 2; back++)
            for (int i = 0; i < wait[back].n; i++)
                if (in_there(mods, "", wait[back].id[i])) left_add(wait[back].id[i], MOD_JOURNAL_LOST);
        j->bad = 0;   // empty
    } else {
        rt_log("mods: %s could not be put aside: tried again at the next start", from);
    }
    free(wait[0].id), free(wait[1].id), free(kept.id);
    return ok;
}

// ---- the calls

static char *g_ran;   // the lists at this start, "\n<id>\n<id>\n"; written once, before other threads run

void mod_journal_runs(const char *mods) {
    static const char *const list[] = {"enabled.txt", "romfs-enabled.txt"};
    size_t len = 1;
    free(g_ran);
    if (!(g_ran = malloc(2))) return;
    memcpy(g_ran, "\n", 2);
    for (int i = 0; i < 2; i++) {
        char path[J_PATH];
        uint64_t n = 0;
        j_path(path, mods, "", list[i]);
        char *t = (char *)plat_file_read(path, &n), *more = t ? realloc(g_ran, len + strlen(t) + 2) : NULL;
        if (more) {
            g_ran = more;
            for (const char *p = t; *p; p++)
                if (*p != '\r' && *p != ' ') g_ran[len++] = *p;
            g_ran[len++] = '\n', g_ran[len] = 0;
        }
        free(t);
    }
}
int mod_journal_ran(const char *id) {
    char line[70];
    return g_ran && snprintf(line, sizeof line, "\n%s\n", id) < (int)sizeof line && strstr(g_ran, line) != NULL;
}

void mod_journal_start(const char *mods, int swap, ModJournalPlaced placed) {
    char queue[J_PATH], out[J_PATH];
    snprintf(queue, sizeof queue, "%s/.queue", mods), snprintf(out, sizeof out, "%s/%s", mods, OUT);
    if (j_there(queue) || j_there(out)) {
        int ok;
        PlatFile *f = hold(mods, 2000, &ok);
        Journal *j = ok ? j_read(mods) : NULL;
        if (j && j->bad == DAMAGED) put_aside(mods, j);
        for (int i = 0; j && i < j->n;) {   // what waits for a copy that is not there any more
            const ModJournalLine l = j->at[i++];
            if (!stale(mods, &l)) continue;
            rt_log("mods: the %s of %s that waited is dropped: the copy it was for is gone or was replaced outside the game",
                   l.back ? "way back" : "update", l.id);
            if (in_there(mods, "", l.id)) left_add(l.id, in_there(mods, source(&l), l.id) ? MOD_JOURNAL_TOUCHED : MOD_JOURNAL_DAMAGED);
            int begun = 0;   // others of its group that are half done are finished, else none of it changes
            for (int k = 0; k < j->n; k++)
                if (j->at[k].group == l.group && !stale(mods, &j->at[k])) begun |= half_done(mods, &j->at[k]);
            if (!begun) {
                left_with(mods, j, l.group);
                drop_group(mods, j, l.group);
            } else {
                line_cut(j, i - 1);
                if (j_write(mods, j)) source_clear(mods, l.id);
            }
            i = 0;
        }
        for (int i = 0; j && i < j->n;) {
            const int group = j->at[i].group;
            int begun = 0;
            for (int k = 0; k < j->n; k++)
                if (j->at[k].group == group) begun |= half_done(mods, &j->at[k]);
            if (swap || begun) run_group(mods, j, group, placed);
            while (i < j->n && j->at[i].group == group) i++;   // it stays: on to the next
        }
        if (j && !j->bad) {
            if (!j->n) j_write(mods, j);   // a file without a line it can use goes
            tidy(mods, j);
        }
        free(j);
        if (ok) let_go_of(f);
    }
}

int mod_journal_put(const char *mods, const ModJournalItem *item, int n) {
    int ok, group = 1, done = 0;
    for (int i = 0; i < n; i++)
        if (!id_ok(item[i].id)) return 0;   // it becomes a folder's name
    PlatFile *f = hold(mods, 5000, &ok);
    if (!ok) return 0;
    Journal *j = j_read(mods);
    ok = j && !j->bad && j->n + n <= MOD_JOURNAL_MAX;
    for (int i = 0; ok && i < n; i++) {   // a change that could not even be undone: the copy it moved is back first
        const int at = line_of(j, item[i].id);
        if (at >= 0 && half_done(mods, &j->at[at]) && !stale(mods, &j->at[at]) && !group_done(mods, j, j->at[at].group)) undo(mods, &j->at[at]), ok = in_there(mods, "", item[i].id);
    }
    if (ok) {
        const int before = j->n;
        for (int i = 0; i < n; i++) {
            const int at = line_of(j, item[i].id);
            if (at >= 0) line_cut(j, at);
        }
        if (j->n != before) ok = j_write(mods, j);   // before its folder goes: a line without one is a change that was done
    }
    for (int i = 0; ok && i < n; i++) source_clear(mods, item[i].id);
    for (; ok && done < n; done++) {
        const ModJournalItem *it = &item[done];
        char to[J_PATH];
        if (it->from) {
            snprintf(to, sizeof to, "%s/%s", mods, READY);
            plat_file_mkdir_p(to);
            j_path(to, mods, READY, it->id);
            ok = plat_fs_rename(it->from, to, 1) == PLAT_FS_OK;
        } else {
            one_version(mods, it->id);
            ok = in_there(mods, VERSIONS, it->id) && j_move(mods, VERSIONS, BACK, it->id);
        }
        if (!ok) break;
    }
    if (ok) {
        for (int i = 0; i < j->n; i++)
            if (j->at[i].group >= group) group = j->at[i].group + 1;
        for (int i = 0; i < n; i++) {
            ModJournalLine *l = &j->at[j->n++];
            *l = (ModJournalLine){.group = group, .back = !item[i].from, .own = item[i].own != 0, .mark = mod_mark(mods, item[i].id)};
            snprintf(l->id, sizeof l->id, "%s", item[i].id);
        }
        ok = j_write(mods, j);
        for (int i = 0; ok && i < n; i++) mod_journal_damaged_over(item[i].id);
    }
    while (!ok && done--) {
        const ModJournalItem *it = &item[done];
        char at[J_PATH];
        j_path(at, mods, READY, it->id);
        if (it->from) plat_fs_rename(at, it->from, 0);
        else j_move(mods, BACK, VERSIONS, it->id);
    }
    free(j);
    let_go_of(f);
    return ok;
}

int mod_journal_swap(const char *mods, const char *id, ModJournalPlaced placed) {
    int ok;
    PlatFile *f = hold(mods, 5000, &ok);
    if (!ok) return 0;
    Journal *j = j_read(mods);
    const int at = j ? line_of(j, id) : -1;
    ok = at >= 0 && run_group(mods, j, j->at[at].group, placed);
    free(j);
    let_go_of(f);
    return ok;
}

int mod_journal_drop(const char *mods, const char *id) {
    int ok;
    if (!id_ok(id)) return 0;
    PlatFile *f = hold(mods, 5000, &ok);
    if (!ok) return 0;
    Journal *j = j_read(mods);
    const int at = j ? line_of(j, id) : -1, group = at >= 0 ? j->at[at].group : 0;
    ok = at >= 0;
    const int done = ok && group_done(mods, j, group);
    for (int i = 0; ok && !done && i < j->n; i++)   // one that could not even be undone when it was refused
        if (j->at[i].group == group && half_done(mods, &j->at[i]) && !stale(mods, &j->at[i])) undo(mods, &j->at[i]), ok = in_there(mods, "", j->at[i].id);
    ok = ok && drop_group(mods, j, group);
    free(j);
    let_go_of(f);
    return ok;
}

int mod_journal_forget(const char *mods, const char *id) {
    char queue[J_PATH], vers[J_PATH];
    snprintf(queue, sizeof queue, "%s/.queue", mods), snprintf(vers, sizeof vers, "%s/%s", mods, VERSIONS);
    if (!j_there(queue) && !j_there(vers)) return 1;
    int ok;
    PlatFile *f = hold(mods, 5000, &ok);
    if (!ok) return 0;
    Journal *j = j_read(mods);
    const int at = j ? line_of(j, id) : -1;
    ok = j && !j->bad;
    if (at >= 0) line_cut(j, at), ok = j_write(mods, j);
    if (ok) mod_journal_damaged_over(id);
    static const char *const in[] = {BACK, OUT, VERSIONS};
    if (ok) j_discard(mods, READY, id);
    for (int i = 0; ok && i < 3; i++) version_discard(mods, in[i], id);
    free(j);
    let_go_of(f);
    return ok;
}

void mod_journal_placed(const char *mods, const char *id) {
    char path[J_PATH];
    int ok;
    mod_journal_damaged_over(id);
    j_path(path, mods, ".queue", "journal.txt");
    if (!j_there(path)) return;
    PlatFile *f = hold(mods, 5000, &ok);
    if (!ok) return;
    Journal *j = j_read(mods);
    const int at = j ? line_of(j, id) : -1;
    if (at >= 0) {
        line_cut(j, at);
        if (j_write(mods, j)) source_clear(mods, id);
    }
    free(j);
    let_go_of(f);
}

int mod_journal_lines(const char *mods, ModJournalLine *out, int cap) {
    Journal *j = j_read(mods);   // written whole through a rename: no lock
    const int n = j ? j->n < cap ? j->n : cap : 0;
    if (n) memcpy(out, j->at, (size_t)n * sizeof *out);
    free(j);
    return n;
}
