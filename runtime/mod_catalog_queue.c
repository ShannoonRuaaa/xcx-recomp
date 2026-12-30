// The catalog's installs, one after the other (mod_catalog_queue.h).
#include "mod_catalog_queue.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_catalog_collection_off.h"
#include "mod_catalog_found.h"
#include "mod_catalog_job.h"
#include "mod_catalog_saves.h"
#include "mod_catalog_source.h"
#include "mod_catalog_withdrawn.h"
#include "mod_library.h"
#include "saves_need.h"
#include "ui_text.h"

void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#define ROWS_MS 15000   // how long the rows may take to show what was placed

typedef struct {
    CatGetPlan plan;   // as the player said yes to it; while CHANGED, as it is now
    int turn_on;
    char collection[CAT_ID];   // the one it turns on for, "" none
    int from_setup;    // a setup that was applied wants it on
    int asked;         // the player asked for it by hand or with a collection
    int state;         // CAT_QUEUE_*
    int started;       // WORKING: the library has it
    int serial;        // the library's number for it (modlib_install_set), kept after a failure
    int canceled;      // the player's Cancel, until the library has stopped
    int why;           // MODLIB_WHY_* of a failure
    uint64_t placed;   // PLACED: since when
    ModFile *files;    // the player's own files, one for each item of plan; NULL for the library's downloads
    char entry[CAT_ID], entry_name[CAT_NAME];   // ... the mod they are of
    ModFileError file_why;   // ... FAILED on one of them
    char message[400];
    uint32_t told[CAT_GET_MAX * 2];   // what the player was told about saves before they said to turn it on (saves_words)
    int told_n;
    char told_lang[16];   // ... in this language
} Install;

static Install queue[CAT_QUEUE_MAX];
static int count;
static int behind;   // downloads done since the queue was last empty
static char said[CAT_QUEUE_NOTE];
static int said_plain;

static int goes_on(const Install *q) { return q->turn_on || q->from_setup; }
static const CatGetItem *the_mod(const Install *q) { return &q->plan.item[q->plan.n - 1]; }
static int is_update(const Install *q) { return !q->files && the_mod(q)->act == CAT_GET_UPDATE; }
static const char *mod_id(const Install *q) { return q->files ? q->entry : the_mod(q)->id; }
static const char *mod_name(const Install *q) { return q->files ? q->entry_name : the_mod(q)->name; }

// What r says about saves, as a number; 0 when it says nothing. id: the row it counts for, an entry's for its parts. own: with the mod's
// own words, not only which saves it is about.
static uint32_t saves_words(const char *id, const CatRow *r, int own) {
    if (!r || !r->saves_which) return 0;
    uint32_t h = 2166136261u ^ (uint32_t)r->saves_which;   // FNV-1a
    for (const char *p = id; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    h *= 16777619u;
    for (const char *p = own ? r->saves_text : ""; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    return h ? h : 1;
}
static int was_told(const Install *q, uint32_t words) {
    for (int i = 0; i < q->told_n; i++)
        if (q->told[i] == words) return 1;
    return 0;
}

// The player said to turn plan on: their question showed what the rows say about saves now. The one of a collection or a setup names what
// comes, not a mod it needs that is here and off. A file nobody knows has no row, and a mod's own mod.json may say more than the library's
// page: turn_on and turn_on_parts find what the question didn't have.
static void note_told(Install *q, const CatGetPlan *plan, int only_comes) {
    snprintf(q->told_lang, sizeof q->told_lang, "%s", menu_lang());
    for (int i = 0; i < plan->n; i++) {
        if (only_comes && plan->item[i].act == CAT_GET_ON) continue;
        const CatSetting *part = cat_setting(cat_part_setting(plan->item[i].id));
        const CatRow *r = cat_row(q->files ? cat_find(q->entry) : part ? part->row : cat_find(plan->item[i].id));
        for (int own = 0; r && own < 2; own++) {
            const uint32_t words = saves_words(r->id, r, own);
            if (words && !was_told(q, words) && q->told_n < CAT_GET_MAX * 2) q->told[q->told_n++] = words;
        }
    }
}

// What a mod says about saves when the player's question did not; NULL when there is nothing new. id: the mod's or a part's, row: its row.
// placed: this install brought it, so its files say it. Only which saves it is about counts in another menu language than the
// question's, and for files without a card, whose words the question took from the library's page.
static const char *untold(const Install *q, const char *id, int row, int placed) {
    static CatRow now;
    now = *cat_row(row);
    const int read = placed ? cat_saves_placed(id, &now) : 0;
    const uint32_t words = saves_words(cat_row(row)->id, &now, read != 2 && !strcmp(q->told_lang, menu_lang()));
    return words && !was_told(q, words) ? cat_saves_sentence(&now) : NULL;
}

static void tell(int plain, const char *text) {
    snprintf(said, sizeof said, "%s", text);
    said_plain = plain;
}

static char (*order)[CAT_ID];   // cat_queue_order
static int order_n;

void cat_queue_order(const char (*ids)[CAT_ID], int n) {
    free(order);
    order_n = 0;
    order = n > 1 ? malloc((size_t)n * sizeof *order) : NULL;
    if (order) memcpy(order, ids, (size_t)n * sizeof *order), order_n = n;
}

static void drop_first(void) {
    if (queue[0].files) free(queue[0].files), mod_files_tidy();
    memmove(queue, queue + 1, (size_t)--count * sizeof *queue);
    if (!count) behind = 0, cat_queue_order(NULL, 0);
}

int cat_queue_add(const CatGetPlan *plan, int turn_on) { return cat_queue_add_for(plan, turn_on, ""); }

static int queue_up(const CatGetPlan *plan, int turn_on, const char *collection, int setup) {
    if (plan->cant_id[0]) return 0;
    if (!plan->n || (!plan->fetch && !turn_on)) return 1;   // what it asks for came with another install
    const char *id = plan->item[plan->n - 1].id;
    for (int i = 0; i < count; i++)
        if (!queue[i].canceled && !strcmp(mod_id(&queue[i]), id)) {
            Install *q = &queue[i];
            if (turn_on) note_told(q, plan, setup || collection[0]);
            if (setup) return q->from_setup = 1;
            if (collection[0] && !q->collection[0] && !q->turn_on) snprintf(q->collection, sizeof q->collection, "%s", collection);
            q->turn_on |= turn_on, q->asked = 1;
            return 1;
        }
    if (count == CAT_QUEUE_MAX) {
        tell(0, menu_text(UI_CAT_QUEUE_FULL));
        return 0;
    }
    Install *q = &queue[count++];
    memset(q, 0, sizeof *q);
    q->plan = *plan, q->turn_on = turn_on && !setup, q->from_setup = setup, q->asked = !setup, q->state = CAT_QUEUE_WORKING;
    snprintf(q->collection, sizeof q->collection, "%s", collection);
    if (turn_on) note_told(q, plan, setup || collection[0]);
    rt_log("mod queue: %s %d to download%s", id, plan->fetch, turn_on ? ", to turn on" : "");
    return 1;
}

int cat_queue_add_for(const CatGetPlan *plan, int turn_on, const char *collection) { return queue_up(plan, turn_on, collection, 0); }
int cat_queue_add_setup(const CatGetPlan *plan) { return queue_up(plan, 1, "", 1); }

int cat_queue_end_setup(void) {
    int ended = 0;
    for (int i = count; i-- > 0;) {
        Install *q = &queue[i];
        if (!q->from_setup) continue;
        q->from_setup = 0;
        if (q->asked) continue;
        ended++;
        rt_log("mod queue: %s was for a setup that is gone", mod_id(q));
        if (i) {
            memmove(q, q + 1, (size_t)(--count - i) * sizeof *q);
            continue;
        }
        if (q->state != CAT_QUEUE_PLACED) modlib_stop(q->serial);
        if (q->started) q->canceled = 1;   // as cat_queue_cancel
        else drop_first();
    }
    cat_queue_order(NULL, 0);
    return ended;
}

// Whether files are the ones q installs. Not by their ids: the same unknown file gets another one each time it is picked. Two versions
// picked out of one archive are two mods.
static int same_files(const Install *q, const ModFile *files, int n) {
    for (int i = 0; q->files && i < n; i++) {
        int k = 0;
        while (k < q->plan.n && (strcmp(q->files[k].path, files[i].path) || q->files[k].size != files[i].size ||
                                 q->files[k].mtime != files[i].mtime || strcmp(q->files[k].layout.top, files[i].layout.top))) k++;
        if (k == q->plan.n) return 0;
    }
    return q->files != NULL;
}

int cat_queue_add_files(const CatGetPlan *plan, int turn_on, const char *entry, const char *name, ModFile *files) {
    if (!files) {
        char t[sizeof said];
        snprintf(t, sizeof t, "%s: %s", name, menu_text(UI_CAT_FILE_GONE));
        tell(0, t);
        return 0;
    }
    for (int i = 0; i < count; i++)
        if (!queue[i].canceled && same_files(&queue[i], files, plan->n)) {   // another part, or another mod, waits its turn
            char t[sizeof said];
            queue[i].turn_on |= turn_on;
            if (turn_on) note_told(&queue[i], plan, 0);
            snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_SAME_FILE), name);
            tell(1, t);
            return free(files), 1;
        }
    if (count == CAT_QUEUE_MAX) {
        tell(0, menu_text(UI_CAT_QUEUE_FULL));
        return free(files), 0;
    }
    Install *q = &queue[count++];
    memset(q, 0, sizeof *q);
    q->plan = *plan, q->turn_on = turn_on, q->asked = 1, q->state = CAT_QUEUE_WORKING, q->files = files;
    snprintf(q->entry, sizeof q->entry, "%s", entry), snprintf(q->entry_name, sizeof q->entry_name, "%s", name);
    if (turn_on) note_told(q, plan, 0);
    rt_log("mod queue: %s, %d of the player's files%s", entry, plan->n, turn_on ? ", to turn on" : "");
    return 1;
}

static int has_item(const CatGetPlan *p, const char *id, int fetched) {
    for (int i = 0; i < p->n; i++)
        if (!strcmp(p->item[i].id, id)) return !fetched || p->item[i].act != CAT_GET_ON;
    return 0;
}
// The question's line for what p turns on at k; NULL when it had none.
static const CatGetItem *item_on(const CatGetPlan *q, const CatPlan *p, int k) {
    for (int i = 0; i < q->n; i++)
        if (p->turn_on_part[k] ? cat_part_setting(q->item[i].id) == p->turn_on_part[k] - 1 : !strcmp(q->item[i].id, cat_row(p->turn_on[k])->id)) return &q->item[i];
    return NULL;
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
    memset(&q->file_why, 0, sizeof q->file_why);
    rt_log("mod queue: the library refused %s", the_mod(q)->id);
}

// Hands the first install to the library, planned again: the installs before it may have brought something it needs, and the
// library's list may have changed.
static void begin(Install *q, uint64_t now) {
    ModLibStatus lib;
    ModLibAsk ask;
    modlib_status(&lib);
    if (lib.state != MODLIB_IDLE || modlib_ask(&ask)) return;   // another job, or a question another job would drop
    if (q->files) {
        const int own = mod_files_install(q->files, q->plan.n);
        if (own) q->started = 1, q->serial = own;
        else refused(q);
        return;
    }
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
    if (is_update(q) && !goes_on(q)) cat_get_only_fetched(&plan);
    if (asks_more(&plan, &q->plan, goes_on(q))) {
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
        if (q->files) snprintf(name, sizeof name, "%s", mod_name(q));
        else if (!cat_mod_name(s.id, name, sizeof name)) snprintf(name, sizeof name, "%s", s.id);
        snprintf(t, sizeof t, "%s: %s", name, why);
        tell(1, t);
        drop_first();
    } else {
        q->state = CAT_QUEUE_FAILED, q->why = s.why;
        snprintf(q->message, sizeof q->message, "%s", s.message);
        char file[96];
        if (!q->files || !mod_files_failed(&q->file_why, file)) memset(&q->file_why, 0, sizeof q->file_why);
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

// Notes what turned on for a collection, so that turning it off takes these along and no others.
static CatIdList on_for;            // for cat_queue_collection_on
static char on_for_id[CAT_ID];
int cat_queue_collection_on(char id[CAT_ID], CatIdList *out) {
    if (!on_for.count) return 0;
    memcpy(id, on_for_id, CAT_ID);
    *out = on_for;
    on_for.count = 0;
    return 1;
}
static void note_for(const Install *q, const CatIdList *turned) {
    if (q->collection[0]) {
        if (strcmp(on_for_id, q->collection)) on_for.count = 0, snprintf(on_for_id, sizeof on_for_id, "%s", q->collection);
        for (int i = 0; i < turned->count; i++) cat_id_list_add(&on_for, turned->id[i]);
    }
    for (int i = 0; q->collection[0] && turned->count && i < cat_collection_count(); i++)
        if (!strcmp(cat_collection(i)->id, q->collection))
            return cat_collection_notes_add(cat_collection(i), (const char (*)[CAT_ID])turned->id, turned->count);
}

// Turns row on with what it needs: only what the question listed changes. 0 when it stays off, and is told.
static int turn_on(const Install *q, int row) {
    static CatPlan p;
    cat_collection_notes_watch();   // one that came back off is out of the collections' notes: on again, it is the player's own
    cat_plan_on(&row, 1, &p);
    if (p.blocked[0]) return left_off(q, p.blocked);
    int listed = 1;
    for (int i = 0; i < p.turn_on_count; i++) listed &= item_on(&q->plan, &p, i) != NULL;
    for (int i = 0; i < p.turn_off_count; i++) listed &= goes_off(&q->plan, cat_row(p.turn_off[i])->id);
    if (!listed) return left_off(q, menu_text(UI_CAT_QUEUE_WHY_MORE));
    const CatRow *mod = cat_row(cat_find(mod_id(q)));
    for (int i = 0; i <= p.turn_on_count && !(is_update(q) && mod && mod->on); i++) {   // an update of a mod that is on goes on with it
        const int need = i < p.turn_on_count, it = need ? p.turn_on[i] : row;
        const CatGetItem *line = need ? item_on(&q->plan, &p, i) : NULL;
        const char *id = need ? line->id : cat_row(row)->id;
        const int placed = has_item(&q->plan, id, 1);
        if (cat_row(it)->on && !(need && placed)) continue;   // on already; a part of it that is new may say more
        const char *saves = untold(q, id, it, placed);
        if (!saves) continue;
        char t[CAT_NAME + CAT_SAVES_TEXT + 4];
        snprintf(t, sizeof t, need ? "%s: %s" : "%.0s%s", need ? line->name : "", saves);
        return left_off(q, t);
    }
    static CatIdList turned;   // whole mods that were off
    turned.count = 0;
    for (int i = 0; i <= p.turn_on_count + p.turn_off_count; i++) {
        const int off = i < p.turn_off_count, k = i - p.turn_off_count;
        const int it = off ? p.turn_off[i] : k < p.turn_on_count ? p.turn_on[k] : row;
        (void)modlib_refusal();   // one left by another switch is not this one's
        if (!off && !cat_row(it)->on) cat_id_list_add(&turned, cat_row(it)->id);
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
    note_for(q, &turned);
    for (int i = 0; i < order_n; i++)
        if (!strcmp(order[i], the_mod(q)->id)) {
            if (!cat_load_order_set((const char (*)[CAT_ID])order, order_n)) rt_log("mod queue: the load order was not kept");
            break;
        }
    rt_log("mod queue: %s is on, %d more on, %d off", cat_row(row)->id, p.turn_on_count, p.turn_off_count);
    return 1;
}

// The same for parts the player downloaded: the new ones, but one that another part holds stays off beside it, and so do those that say
// something about saves the question did not.
static void turn_on_parts(const Install *q) {
    char off[CAT_LABEL * 2] = "", why_off[CAT_SAVES_TEXT] = "";
    for (int i = 0; i < q->plan.n; i++) {
        const int at = q->plan.item[i].act == CAT_GET_INSTALL ? cat_part_setting(q->plan.item[i].id) : -1;
        const CatSetting *part = cat_setting(at);
        if (at < 0 || !part) continue;
        int held = part->held_by[0] != 0;
        for (int k = 0; k < q->plan.n && !held; k++) {
            const size_t n = strlen(part->key);
            for (const char *p = q->files[k].row.includes; k != i && *p && !held; p += strcspn(p, ","), p += *p == ',')
                held = strcspn(p, ",") == n && !strncmp(p, part->key, n) && !cat_withdrawn(q->entry, q->files[k].row.part);
        }
        if (held || cat_withdrawn(q->entry, part->key)) continue;
        if (!strcmp(part->stored, "b:1")) continue;   // it was on, and stays
        const char *saves = untold(q, q->plan.item[i].id, part->row, 1);
        if (saves) {
            const size_t k = strlen(off);
            if (k + strlen(part->label) + 3 <= sizeof off) snprintf(off + k, sizeof off - k, "%s%s", k ? ", " : "", part->label);
            snprintf(why_off, sizeof why_off, "%s", saves);
            rt_log("mod queue: %s stays off: %s", q->plan.item[i].id, saves);
            continue;
        }
        (void)modlib_refusal();
        if (!cat_set_on_part(at, 1)) continue;
        char why[300], t[CAT_LABEL + 304];
        const int reason = modlib_refusal();
        if (reason) cat_why_text(reason, CAT_JOB_NONE, "", why, sizeof why);
        else snprintf(why, sizeof why, "%s", menu_text(UI_CAT_REFUSED_WHY));
        snprintf(t, sizeof t, "%s: %s", part->label, why);
        left_off(q, t);
        return;
    }
    if (off[0]) {   // by name: the others of the entry may be on
        char t[sizeof said];
        snprintf(t, sizeof t, menu_text(UI_CAT_QUEUE_LEFT_OFF), off, why_off);
        tell(0, t);
        return;
    }
    rt_log("mod queue: the new parts of %s are on", q->entry);
}

// Waits until the rows show what was placed, then turns it on.
static void settle(Install *q, uint64_t now) {
    if (saves_need_asking(NULL)) {   // its box holds row numbers (ui/saves_ask.cpp): the rows stay as they are under it
        q->placed = now;
        return;
    }
    cat_refresh();   // the catalog may be closed
    for (int i = 0; i < q->plan.n; i++) {
        const CatGetItem *it = &q->plan.item[i];
        const CatRow *r = cat_row(cat_find(it->id));
        const CatSetting *part = cat_setting(cat_part_setting(it->id));   // one part of an entry that is here: it has no row
        if (part && (!q->files || it->act != CAT_GET_UPDATE || !strcmp(cat_part_version_next(part), it->version))) continue;
        if (!part && r && !(r->flags & CAT_F_AVAILABLE) && (it->act != CAT_GET_UPDATE || !(r->flags & (q->files ? CAT_F_UPDATE_PAGE : CAT_F_UPDATE)))) continue;
        if (now - q->placed < ROWS_MS) return;
        if (goes_on(q)) left_off(q, menu_text(UI_CAT_REFUSED_WHY));
        return drop_first();
    }
    for (int i = 0; i < q->plan.n; i++) {   // what the player installed is no news to them; what they updated says so until they look
        if (q->plan.item[i].act != CAT_GET_INSTALL) continue;
        const int part = cat_part_setting(q->plan.item[i].id);
        cat_row_seen(part >= 0 ? cat_setting(part)->row : cat_find(q->plan.item[i].id));
    }
    const int row = cat_find(mod_id(q));
    if (goes_on(q) && row >= 0) {
        // The new version of a mod that runs comes at the next start, and the row still says what the old one needs: what the new one
        // does goes on here, by the plan.
        int ok = 1;
        for (int i = 0; ok && !q->files && i < q->plan.n - 1 && (cat_row(row)->waits & CAT_WAITS_QUEUED); i++)
            if (cat_part_setting(q->plan.item[i].id) < 0) ok = turn_on(q, cat_find(q->plan.item[i].id));
        if (q->files && (cat_row(row)->flags & CAT_F_PARTS)) turn_on_parts(q);
        else if (ok && (!q->files || the_mod(q)->act == CAT_GET_INSTALL)) turn_on(q, row);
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
        if (q->file_why.archive || q->file_why.layout || q->file_why.other) cat_file_why(&q->file_why, s->why, sizeof s->why);
        else cat_why_text(q->why ? q->why : MODLIB_WHY_OTHER, CAT_JOB_INSTALLING, q->message, s->why, sizeof s->why);
        s->fetched = !q->files && (q->why == MODLIB_WHY_OFFLINE || q->why == MODLIB_WHY_CHECKSUM || q->why == MODLIB_WHY_SPACE || q->why == MODLIB_WHY_BAD_FILE || q->why == MODLIB_WHY_SCRIPT);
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
    memset(&q->file_why, 0, sizeof q->file_why);
    if (q->state == CAT_QUEUE_CHANGED && !is_update(q)) q->turn_on = what == CAT_QUEUE_YES_ON, q->from_setup = 0, q->asked = 1;   // the player's own word now
    if (q->state == CAT_QUEUE_CHANGED && goes_on(q)) note_told(q, &q->plan, 0);
    q->state = CAT_QUEUE_WORKING;
}

void cat_queue_cancel(void) {
    if (!count) return;
    Install *q = &queue[0];
    rt_log("mod queue: canceled at %s, %d more waited", mod_id(q), count - 1);
    while (count > 1) free(queue[--count].files);
    if (q->state == CAT_QUEUE_PLACED) return;   // it is here: it turns on as asked
    modlib_stop(q->serial);
    if (q->started) q->turn_on = q->from_setup = 0, q->canceled = 1;   // the library's last word follows: stopped, or placed just before
    else drop_first();
}

int cat_queue_waits(const char *id) {
    CatQueueStatus s;
    if (!count) return 0;
    cat_queue_status(&s);
    if (queue[0].files && !strcmp(queue[0].entry, id) && (queue[0].started || queue[0].state == CAT_QUEUE_PLACED)) return 0;
    if (queue[0].state == CAT_QUEUE_PLACED ? has_item(&queue[0].plan, id, 1) : queue[0].started && !strcmp(s.id, id)) return 0;
    for (int i = 0; i < count; i++)
        if (!queue[i].canceled && (has_item(&queue[i].plan, id, 1) || (queue[i].files && !strcmp(queue[i].entry, id)))) return 1;
    return 0;
}

int cat_queue_note(char *out, size_t cap, int *plain) {
    if (!said[0]) return 0;
    snprintf(out, cap, "%s", said);
    *plain = said_plain;
    said[0] = 0;
    return 1;
}
