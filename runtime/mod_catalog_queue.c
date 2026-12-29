// The catalog's installs, one after the other (mod_catalog_queue.h).
#include "mod_catalog_queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_job.h"
#include "mod_catalog_source.h"
#include "mod_library.h"
#include "ui_text.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define ROWS_MS 15000   // how long the rows may take to show what was placed

typedef struct {
    CatGetPlan plan;   // as the player said yes to it; while CHANGED, as it is now
    int turn_on;
    int state;         // CAT_QUEUE_*
    int started;       // WORKING: the library has it
    int serial;        // the library's number for it (modlib_install_set), kept after a failure
    int canceled;      // the player's Cancel, until the library has stopped
    int why;           // MODLIB_WHY_* of a failure
    uint64_t placed;   // PLACED: since when
    char message[400];
} Install;

static Install queue[CAT_QUEUE_MAX];
static int count;
static int behind;   // downloads done since the queue was last empty
static char said[512];
static int said_plain;

static const CatGetItem *the_mod(const Install *q) { return &q->plan.item[q->plan.n - 1]; }
static int is_update(const Install *q) { return the_mod(q)->act == CAT_GET_UPDATE; }
static const char *mod_id(const Install *q) { return the_mod(q)->id; }
static const char *mod_name(const Install *q) { return the_mod(q)->name; }

static void tell(int plain, const char *text) {
    snprintf(said, sizeof said, "%s", text);
    said_plain = plain;
}

static void drop_first(void) {
    memmove(queue, queue + 1, (size_t)--count * sizeof *queue);
    if (!count) behind = 0;
}

int cat_queue_add(const CatGetPlan *plan, int turn_on) {
    if (plan->cant_id[0]) return 0;
    if (!plan->n || (!plan->fetch && !turn_on)) return 1;   // what it asks for came with another install
    const char *id = plan->item[plan->n - 1].id;
    for (int i = 0; i < count; i++)
        if (!queue[i].canceled && !strcmp(mod_id(&queue[i]), id)) {
            queue[i].turn_on |= turn_on;
            return 1;
        }
    if (count == CAT_QUEUE_MAX) {
        tell(0, menu_text(UI_CAT_QUEUE_FULL));
        return 0;
    }
    Install *q = &queue[count++];
    memset(q, 0, sizeof *q);
    q->plan = *plan, q->turn_on = turn_on, q->state = CAT_QUEUE_WORKING;
    rt_log("mod queue: %s %d to download%s", id, plan->fetch, turn_on ? ", to turn on" : "");
    return 1;
}

static int has_item(const CatGetPlan *p, const char *id, int fetched) {
    for (int i = 0; i < p->n; i++)
        if (!strcmp(p->item[i].id, id)) return !fetched || p->item[i].act != CAT_GET_ON;
    return 0;
}
// Whether the question listed what p turns on at k.
static int has_on(const CatGetPlan *q, const CatPlan *p, int k) {
    if (!p->turn_on_part[k]) return has_item(q, cat_row(p->turn_on[k])->id, 0);
    for (int i = 0; i < q->n; i++)
        if (cat_part_setting(q->item[i].id) == p->turn_on_part[k] - 1) return 1;
    return 0;
}
static int goes_off(const CatGetPlan *p, const char *id) {
    for (int i = 0; i < p->off_n; i++)
        if (!strcmp(p->off[i], id)) return 1;
    return 0;
}

// Whether plan does something the player wasn't asked about.
static int asks_more(const CatGetPlan *plan, const CatGetPlan *yes, int turn_on) {
    for (int i = 0; i < plan->n; i++)
        if (plan->item[i].act != CAT_GET_ON ? !has_item(yes, plan->item[i].id, 1) : turn_on && !has_item(yes, plan->item[i].id, 0)) return 1;
    for (int i = 0; turn_on && i < plan->off_n; i++)
        if (!goes_off(yes, plan->off[i])) return 1;
    return 0;
}

// The library takes no job of this install. Busy: the next tick asks again. Else asking again changes nothing, and the ones behind it
// would never get their turn: it ends as a failure, with its question.
static void refused(Install *q) {
    ModLibStatus lib;
    modlib_status(&lib);
    if (lib.state != MODLIB_IDLE) return;
    q->state = CAT_QUEUE_FAILED, q->why = MODLIB_WHY_OTHER, q->serial = 0, q->message[0] = 0;
    rt_log("mod queue: the library refused %s", the_mod(q)->id);
}

// Hands the first install to the library, planned again: the installs before it may have brought something it needs, and the
// library's list may have changed.
static void begin(Install *q, uint64_t now) {
    ModLibStatus lib;
    ModLibAsk ask;
    modlib_status(&lib);
    if (lib.state != MODLIB_IDLE || modlib_ask(&ask)) return;   // another job, or a question another job would drop
    static CatGetPlan plan;
    const int row = cat_find(the_mod(q)->id);
    if (row < 0 || !(is_update(q) ? cat_get_update(row, &plan) : cat_get_plan(row, &plan))) {
        char t[sizeof said];
        snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_GONE), the_mod(q)->name, row < 0 ? the_mod(q)->name : plan.cant_name,
                 row < 0 ? menu_text(UI_CAT_JOB_WHY_NOT_LISTED) : plan.cant_why);
        tell(0, t);
        rt_log("mod queue: %s can't be had any more", the_mod(q)->id);
        modlib_stop(q->serial);   // what an earlier try left
        drop_first();
        return;
    }
    if (is_update(q) && !q->turn_on) cat_get_only_fetched(&plan);
    if (asks_more(&plan, &q->plan, q->turn_on)) {
        q->plan = plan, q->state = CAT_QUEUE_CHANGED;
        rt_log("mod queue: %s needs more than was asked", the_mod(q)->id);
        return;
    }
    if (!plan.n) {   // here and on already
        drop_first();
        return;
    }
    q->plan = plan;
    if (!plan.fetch) {   // here already: another install brought it
        q->state = CAT_QUEUE_PLACED, q->placed = now;
        return;
    }
    char ids[CAT_GET_MAX][65];
    int n = 0;
    for (int i = 0; i < plan.n; i++)
        if (plan.item[i].act != CAT_GET_ON) snprintf(ids[n++], sizeof *ids, "%s", plan.item[i].id);
    const int serial = modlib_install_set((const char (*)[65])ids, n);
    if (serial) q->started = 1, q->serial = serial;
    else refused(q);
}

// The library's word on the first install.
static void follow(Install *q, uint64_t now) {
    ModLibSetStatus s;
    modlib_set_status(&s);
    const int ours = s.serial == q->serial;
    if (ours && (s.state == MODLIB_SET_RUNNING || s.state == MODLIB_SET_ASKED)) return;   // asked: ui/catalog_replace.cpp has the question
    q->started = 0;
    if (!ours) {   // it ended and another install took its place before this look: begin finds out what is here
        if (q->canceled) drop_first();
    } else if (s.state == MODLIB_SET_DONE) {
        behind += q->plan.fetch;
        q->state = CAT_QUEUE_PLACED, q->placed = now;
    } else if (s.state == MODLIB_SET_STOPPED || q->canceled) {
        drop_first();
    } else if (s.why == MODLIB_WHY_KEPT_YOURS || s.why == MODLIB_WHY_SAME_ID) {   // the player's own answer
        char why[400], t[sizeof said], name[CAT_NAME];
        cat_why_text(s.why, CAT_JOB_INSTALLING, s.message, why, sizeof why);
        if (!cat_mod_name(s.id, name, sizeof name)) snprintf(name, sizeof name, "%s", s.id);
        snprintf(t, sizeof t, "%s: %s", name, why);
        tell(1, t);
        drop_first();
    } else {
        q->state = CAT_QUEUE_FAILED, q->why = s.why;
        snprintf(q->message, sizeof q->message, "%s", s.message);
        rt_log("mod queue: %s stands still at %s, reason %d: %s", mod_id(q), s.id, s.why, s.message);
    }
}

static int left_off(const Install *q, const char *why) {
    const CatRow *r = cat_row(cat_find(mod_id(q)));
    char t[sizeof said];
    if (r && r->on) snprintf(t, sizeof t, "%s: %s", mod_name(q), why);   // updated while on: it is the new needs that stay off
    else snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_LEFT_OFF), mod_name(q), why);
    tell(0, t);
    rt_log("mod queue: %s stays %s: %s", mod_id(q), r && r->on ? "on, as it was" : "off", why);
    return 0;
}

// Turns row on with what it needs: only what the question listed changes. 0 when it stays off, and is told.
static int turn_on(const Install *q, int row) {
    static CatPlan p;
    cat_plan_on(&row, 1, &p);
    if (p.blocked[0]) return left_off(q, p.blocked);
    int listed = 1;
    for (int i = 0; i < p.turn_on_count; i++) listed &= has_on(&q->plan, &p, i);
    for (int i = 0; i < p.turn_off_count; i++) listed &= goes_off(&q->plan, cat_row(p.turn_off[i])->id);
    if (!listed) return left_off(q, menu_text(UI_CAT_QUEUE_WHY_MORE));
    for (int i = 0; i <= p.turn_on_count + p.turn_off_count; i++) {
        const int off = i < p.turn_off_count, k = i - p.turn_off_count;
        const int it = off ? p.turn_off[i] : k < p.turn_on_count ? p.turn_on[k] : row;
        (void)modlib_refusal();   // one left by another switch is not this one's
        if (!(!off && k < p.turn_on_count ? cat_plan_switch(&p, k, 1) : cat_set_on(it, !off))) continue;
        char why[300], t[400];
        const int reason = modlib_refusal();
        if (reason) cat_why_text(reason, CAT_JOB_NONE, "", why, sizeof why);
        else snprintf(why, sizeof why, "%s", menu_text(UI_CAT_REFUSED_WHY));
        snprintf(t, sizeof t, it == row ? "%.0s%s" : "%s: %s", cat_row(it)->name, why);
        while (i--) {   // the ones before it go back to how they were
            const int was_off = i >= p.turn_off_count;
            (void)(was_off ? cat_plan_switch(&p, i - p.turn_off_count, 0) : cat_set_on(p.turn_off[i], 1));
        }
        return left_off(q, t);   // one it needs is still off: neither goes on
    }
    rt_log("mod queue: %s is on, %d more on, %d off", cat_row(row)->id, p.turn_on_count, p.turn_off_count);
    return 1;
}

// Waits until the rows show what was placed, then turns it on.
static void settle(Install *q, uint64_t now) {
    cat_refresh();   // the catalog may be closed
    for (int i = 0; i < q->plan.n; i++) {
        const CatGetItem *it = &q->plan.item[i];
        const CatRow *r = cat_row(cat_find(it->id));
        if (cat_part_setting(it->id) >= 0) continue;   // one part of an entry that is here: it has no row
        if (r && !(r->flags & CAT_F_AVAILABLE) && (it->act != CAT_GET_UPDATE || !(r->flags & CAT_F_UPDATE))) continue;
        if (now - q->placed < ROWS_MS) return;
        if (q->turn_on) left_off(q, menu_text(UI_CAT_REFUSED_WHY));
        return drop_first();
    }
    for (int i = 0; i < q->plan.n; i++)   // what the player installed is no news to them; what they updated says so until they look
        if (q->plan.item[i].act == CAT_GET_INSTALL) cat_row_seen(cat_find(q->plan.item[i].id));
    const int row = cat_find(mod_id(q));
    if (q->turn_on && row >= 0) {
        // The new version of a mod that runs comes at the next start, and the row still says what the old one needs: what the new one
        // does goes on here, by the plan.
        int ok = 1;
        for (int i = 0; ok && i < q->plan.n - 1 && (cat_row(row)->waits & CAT_WAITS_QUEUED); i++)
            if (cat_part_setting(q->plan.item[i].id) < 0) ok = turn_on(q, cat_find(q->plan.item[i].id));
        if (ok) turn_on(q, row);
    }
    drop_first();
}

void cat_queue_tick(uint64_t now) {
    if (!count) return;
    Install *q = &queue[0];
    if (q->state == CAT_QUEUE_PLACED) settle(q, now);
    else if (q->state != CAT_QUEUE_WORKING) return;
    else if (q->started) follow(q, now);
    else begin(q, now);
}

int cat_queue_status(CatQueueStatus *s) {
    memset(s, 0, sizeof *s);
    if (!count) return s->state = CAT_QUEUE_IDLE;
    const Install *q = &queue[0];
    s->state = q->state;
    s->of = q->plan.fetch;
    s->canceled = q->canceled;
    int at = 0;
    ModLibSetStatus lib;
    if (q->started || q->state == CAT_QUEUE_FAILED) {
        modlib_set_status(&lib);
        if (lib.serial == q->serial) at = lib.at, s->done = lib.done, s->total = lib.total, s->ready = lib.ready, s->stays = lib.stays != 0;
    }
    s->n = behind;
    for (int i = 0; i < count; i++) s->n += i || q->state != CAT_QUEUE_PLACED ? queue[i].plan.fetch : 0;
    s->at = q->state == CAT_QUEUE_PLACED ? behind : behind + at + 1;
    if (s->n < s->at) s->n = s->at;   // nothing left to download, only to turn on
    const CatGetItem *it = the_mod(q);
    for (int i = 0, k = 0; i < q->plan.n && q->state != CAT_QUEUE_PLACED; i++)
        if (q->plan.item[i].act != CAT_GET_ON && k++ == at) it = &q->plan.item[i];
    snprintf(s->id, sizeof s->id, "%s", it->id);
    snprintf(s->name, sizeof s->name, "%s", it->name);
    if (q->state == CAT_QUEUE_FAILED) {
        cat_why_text(q->why ? q->why : MODLIB_WHY_OTHER, CAT_JOB_INSTALLING, q->message, s->why, sizeof s->why);
        s->fetched = q->why == MODLIB_WHY_OFFLINE || q->why == MODLIB_WHY_CHECKSUM || q->why == MODLIB_WHY_SPACE || q->why == MODLIB_WHY_BAD_FILE;
    }
    return s->state;
}

const CatGetPlan *cat_queue_plan(void) { return count ? &queue[0].plan : NULL; }

void cat_queue_answer(int what) {
    if (!count || (queue[0].state != CAT_QUEUE_FAILED && queue[0].state != CAT_QUEUE_CHANGED)) return;
    Install *q = &queue[0];
    rt_log("mod queue: %s: %s", mod_id(q), what == CAT_QUEUE_NO ? "given up" : "goes on");
    if (what == CAT_QUEUE_NO) {
        modlib_stop(q->serial);
        drop_first();
        return;
    }
    if (q->state == CAT_QUEUE_CHANGED && !is_update(q)) q->turn_on = what == CAT_QUEUE_YES_ON;
    q->state = CAT_QUEUE_WORKING;
}

void cat_queue_cancel(void) {
    if (!count) return;
    Install *q = &queue[0];
    rt_log("mod queue: canceled at %s, %d more waited", mod_id(q), count - 1);
    count = 1;
    if (q->state == CAT_QUEUE_PLACED) return;   // it is here: it turns on as asked
    modlib_stop(q->serial);
    if (q->started) q->turn_on = 0, q->canceled = 1;   // the library's last word follows: stopped, or placed just before
    else drop_first();
}

int cat_queue_waits(const char *id) {
    CatQueueStatus s;
    if (!count) return 0;
    cat_queue_status(&s);
    if (queue[0].state == CAT_QUEUE_PLACED ? has_item(&queue[0].plan, id, 1) : queue[0].started && !strcmp(s.id, id)) return 0;
    for (int i = 0; i < count; i++)
        if (!queue[i].canceled && has_item(&queue[i].plan, id, 1)) return 1;
    return 0;
}

int cat_queue_note(char *out, size_t cap, int *plain) {
    if (!said[0]) return 0;
    snprintf(out, cap, "%s", said);
    *plain = said_plain;
    said[0] = 0;
    return 1;
}
