// The library's jobs as the mod catalog shows them (mod_catalog.h, "the library's jobs", and mod_catalog_job.h): what
// modlib_status says, matched to a row, in the menu language.
#include "mod_catalog_job.h"

#include <stdio.h>
#include <string.h>

#include "mod_catalog_deps.h"
#include "mod_journal.h"
#include "mod_library.h"
#include "mod_settings.h"   // MOD_LIMIT
#include "romfs_mods.h"
#include "ui_text.h"

void cat_job_remove(const CatRow *r) {
    if (r->flags & CAT_F_PARTS) modlib_remove_group(r->id);
    else modlib_remove(r->id);
}

int cat_job_remove_part(int row, const char *part) {
    const CatRow *r = cat_row(row);
    char id[CAT_ID];
    if (!r || !cat_part_id(row, part, id, sizeof id)) return 0;
    if (r->setting_count == 1) cat_job_remove(r);
    else modlib_remove(id);
    return 1;
}

void cat_why_text(int why, int job, const char *english, char *out, size_t cap) {
    static const UiTextId kText[] = {
        [MODLIB_WHY_OFFLINE] = UI_CAT_JOB_WHY_OFFLINE, [MODLIB_WHY_CHECKSUM] = UI_CAT_JOB_WHY_CHECKSUM,
        [MODLIB_WHY_SPACE] = UI_CAT_JOB_WHY_SPACE, [MODLIB_WHY_IN_USE] = UI_CAT_JOB_WHY_IN_USE,
        [MODLIB_WHY_NEEDS_GAME] = UI_CAT_JOB_WHY_NEEDS_GAME, [MODLIB_WHY_NOT_LISTED] = UI_CAT_JOB_WHY_NOT_LISTED,
        [MODLIB_WHY_OTHER_SITE] = UI_CAT_JOB_OTHER_SITE, [MODLIB_WHY_KEPT_YOURS] = UI_CAT_JOB_WHY_KEPT_YOURS,
        [MODLIB_WHY_SAME_ID] = UI_CAT_JOB_WHY_SAME_ID, [MODLIB_WHY_BAD_FILE] = UI_CAT_JOB_WHY_BAD_FILE,
        [MODLIB_WHY_CANT_WRITE] = UI_CAT_JOB_WHY_CANT_WRITE, [MODLIB_WHY_LIST_TOO_NEW] = UI_CAT_JOB_WHY_LIST_TOO_NEW,
        [MODLIB_WHY_COOP_ROOM] = UI_CAT_WHY_COOP_ROOM, [MODLIB_WHY_SCRIPT] = UI_CAT_JOB_WHY_SCRIPT,
    };
    if (cap) out[0] = 0;
    if (why == MODLIB_WHY_NONE) return;
    if (why == MODLIB_WHY_LUA_LIMIT) {
        snprintf(out, cap, menu_text(UI_CAT_ORDER_WHY_LUA_LIMIT), MOD_LIMIT);
        return;
    }
    if (why == MODLIB_WHY_FILES_LIMIT) {
        snprintf(out, cap, menu_text(UI_CAT_QUEUE_WHY_FILES), ROMFS_MODS_MAX);
        return;
    }
    if (why > 0 && why < (int)(sizeof kText / sizeof *kText) && kText[why]) {
        snprintf(out, cap, "%s", menu_text(kText[why]));
        return;
    }
    const int said = english && english[0];
    if (said && !strcmp(menu_lang(), "en")) {   // it names the mod and what failed already
        snprintf(out, cap, "%s", english);
        return;
    }
    snprintf(out, cap, "%s", menu_text(job == CAT_JOB_REMOVING ? UI_CAT_JOB_CANT_REMOVE : job == CAT_JOB_UPDATING ? UI_CAT_JOB_CANT_UPDATE
                                                                                                              : UI_CAT_JOB_CANT_INSTALL));
    const size_t n = strlen(out);
    if (said && n + 1 < cap) {
        out[n] = ' ';
        snprintf(out + n + 1, cap - n - 1, menu_text(UI_CAT_JOB_IN_ENGLISH), english);
    }
}

int cat_job_line(const CatJob *job, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (job->state == CAT_JOB_FAILED) return snprintf(out, cap, menu_text(UI_CAT_LIBRARY_FAILED), job->why), 1;
    if (job->state == CAT_JOB_LEFT) snprintf(out, cap, "%s", job->why);
    return 0;
}

// A MODLIB_JOB_* as the catalog says it. INSTALL on an installed row: another mod with its id takes its place.
static int job_state(int kind) {
    return kind == MODLIB_JOB_REMOVE ? CAT_JOB_REMOVING : kind == MODLIB_JOB_UPDATE ? CAT_JOB_UPDATING : CAT_JOB_INSTALLING;
}

// Whether the library's job on id is one on row r: a part of an entry in parts, "<entry>.<part>", is one on the entry.
static int job_of(const CatRow *r, const char *id) {
    const size_t n = strlen(r->id);
    if (strncmp(id, r->id, n)) return 0;
    return !id[n] || (id[n] == '.' && ((r->flags & CAT_F_PARTS) || ((r->flags & CAT_F_AVAILABLE) && (r->flags & CAT_F_MANUAL))) && cat_find(id) < 0);
}

int cat_row_job(int row, CatJob *out) {
    memset(out, 0, sizeof *out);
    out->progress = -1;
    const CatRow *r = cat_row(row);
    if (!r) return CAT_JOB_NONE;
    ModLibStatus st;
    modlib_status(&st);
    if (st.state == MODLIB_WORKING && job_of(r, st.job)) {
        out->state = job_state(st.job_kind);
        if (st.total && out->state != CAT_JOB_REMOVING) {
            const double p = (double)st.done / (double)st.total;
            out->progress = p > 1 ? 1.0f : (float)p;
        }
    } else if (st.state != MODLIB_WORKING && st.last_outcome == MODLIB_DONE_FAILED && st.last_reason != MODLIB_WHY_STOPPED &&
               job_of(r, st.last_id)) {   // one the player canceled has nothing to say
        // the player's own answer is no failure
        out->state = st.last_reason == MODLIB_WHY_KEPT_YOURS || st.last_reason == MODLIB_WHY_SAME_ID ? CAT_JOB_LEFT : CAT_JOB_FAILED;
        cat_why_text(st.last_reason ? st.last_reason : MODLIB_WHY_OTHER, job_state(st.last_kind), st.last_message, out->why, sizeof out->why);
    }
    char id[65];
    for (int i = 0, why; !out->state && (why = mod_journal_damaged_at(i, id)); i++)   // what waited for this start of the game
        if (job_of(r, id))
            out->state = CAT_JOB_FAILED, snprintf(out->why, sizeof out->why, "%s", menu_text(why == MOD_JOURNAL_TOUCHED ? UI_CAT_QUEUE_TOUCHED
                : why == MOD_JOURNAL_WITH ? UI_CAT_QUEUE_WITH : why == MOD_JOURNAL_LOST ? UI_CAT_QUEUE_LOST : UI_CAT_QUEUE_DAMAGED));
    return out->state;
}

int cat_library_busy(char *name, size_t cap) {
    ModLibStatus st;
    modlib_status(&st);
    if (name && cap) {
        name[0] = 0;
        if (st.state == MODLIB_WORKING && !cat_mod_name(st.job, name, cap)) snprintf(name, cap, "%s", st.job);
    }
    return st.state != MODLIB_IDLE;
}

int cat_library_state(void) {
    ModLibStatus st;
    modlib_status(&st);
    if (st.state == MODLIB_LOADING) return CAT_LIBRARY_READING;   // index_reason is still the last reading's
    if (st.index_ok) return CAT_LIBRARY_OK;
    return st.index_reason == MODLIB_WHY_LIST_TOO_NEW ? CAT_LIBRARY_TOO_NEW : CAT_LIBRARY_OFFLINE;
}

void cat_library_retry(void) { modlib_refresh(); }

void cat_library_offline_text(char *out, size_t cap) {
    const int lib = cat_library_state();
    if (cap) out[0] = 0;
    if (lib == CAT_LIBRARY_OFFLINE) snprintf(out, cap, "%s", menu_text(UI_CAT_LIBRARY_OFFLINE));
    else if (lib == CAT_LIBRARY_TOO_NEW) snprintf(out, cap, "%s", menu_text(UI_CAT_JOB_WHY_LIST_TOO_NEW));
}

// The host a browser goes to: what is before an @ is a user name, and it takes \ for /.
static void host_of(const char *url, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (strncmp(url, "https://", 8)) return;
    const char *host = url + 8, *end = host + strcspn(host, "/?#\\");
    for (const char *p = host; p < end; p++)
        if (*p == '@') host = p + 1;
    if (!strncasecmp(host, "www.", 4)) host += 4;
    const char *port = memchr(host, ':', (size_t)(end - host));
    snprintf(out, cap, "%.*s", (int)((port ? port : end) - host), host);
}

void cat_part_site(const CatRow *r, const char *page, char *out, size_t cap) {
    char home[CAT_LINK];
    host_of(page, out, cap);
    host_of(r->homepage, home, sizeof home);
    if (!strcasecmp(out, home) && cap) out[0] = 0;
}

void cat_row_site(const CatRow *r, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (r->source == CAT_SRC_NEXUS || r->source == CAT_SRC_GAMEBANANA) {
        snprintf(out, cap, "%s", cat_source_name(r->source));
        return;
    }
    host_of(r->homepage, out, cap);
}

int cat_update_line(const CatRow *r, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (!(r->flags & CAT_F_UPDATE)) return 0;
    if (r->version[0]) snprintf(out, cap, menu_text(UI_CAT_JOB_UPDATE), r->update_version, r->version);
    else snprintf(out, cap, menu_text(UI_CAT_JOB_UPDATE_ONLY), r->update_version);
    return 1;
}

int cat_back_label(const CatRow *r, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (r->flags & (CAT_F_AVAILABLE | CAT_F_PARTS)) return 0;
    if (r->waits & CAT_WAITS_QUEUED) {
        if (r->version[0]) snprintf(out, cap, menu_text(UI_CAT_QUEUE_STAY), r->version);
        else snprintf(out, cap, "%s", menu_text(UI_CAT_QUEUE_STAY_PLAIN));
    } else if (!r->kept) {
        return 0;
    } else {
        snprintf(out, cap, "%s", menu_text(UI_CAT_QUEUE_BACK_PLAIN));
    }
    return 1;
}

int cat_waits_line(const CatRow *r, char *out, size_t cap) {
    if (cap) out[0] = 0;
    const char *to = r->waits & CAT_WAITS_QUEUED ? r->wait_version : r->version;
    if (r->waits & CAT_WAITS_BACK) {
        if (to[0]) snprintf(out, cap, menu_text(UI_CAT_QUEUE_WAITS_BACK), to);
        else snprintf(out, cap, "%s", menu_text(UI_CAT_QUEUE_WAITS_BACK_PLAIN));
        return 1;
    }
    if ((r->waits & CAT_WAITS_UPDATE) && to[0]) snprintf(out, cap, menu_text(UI_CAT_JOB_WAITS_UPDATE), to);
    else if (r->waits & CAT_WAITS_UPDATE) snprintf(out, cap, "%s", menu_text(UI_CAT_JOB_WAITS_UPDATE_PLAIN));
    else if (r->waits & CAT_WAITS_SETTING) snprintf(out, cap, "%s", menu_text(UI_CAT_JOB_WAITS_SETTING));
    else return 0;
    return 1;
}

void cat_missing_need(const CatDep *d, char *name, size_t name_cap, char *out, size_t cap) {
    const CatRow *r = cat_row(cat_find(cat_dep_row_id(d)));
    snprintf(name, name_cap, "%s", r && !d->entry[0] ? r->name : d->name[0] ? d->name : d->id);
    char site[CAT_LINK] = "";
    if (r && d->entry[0]) cat_row_site(r, site, sizeof site);
    if (site[0]) snprintf(out, cap, menu_text(UI_CAT_JOB_NEED_SITE), site);   // a part: got with its entry, from its page
    else if (!r || !(r->flags & CAT_F_AVAILABLE)) {
        const int lib = cat_library_state();
        snprintf(out, cap, "%s", menu_text(lib == CAT_LIBRARY_OK ? UI_CAT_JOB_NEED_NOWHERE : lib == CAT_LIBRARY_OFFLINE ? UI_CAT_JOB_NEED_OFFLINE
                                           : lib == CAT_LIBRARY_TOO_NEW ? UI_CAT_JOB_NEED_TOO_NEW : UI_CAT_JOB_NEED_PLAIN));
    } else if ((d->range_bad || (d->range[0] && r->version[0])) && cat_dep_matches(d, r->version) != 1) {
        snprintf(out, cap, menu_text(UI_CAT_JOB_NEED_VERSION), r->version);
    } else if (r->flags & CAT_F_MANUAL) {
        cat_row_site(r, site, sizeof site);
        if (site[0]) snprintf(out, cap, menu_text(UI_CAT_JOB_NEED_SITE), site);
        else snprintf(out, cap, "%s", menu_text(UI_CAT_JOB_NEED_PLAIN));
    } else {
        snprintf(out, cap, "%s", menu_text(r->unmet[0] ? UI_CAT_JOB_NEED_UNMET : UI_CAT_JOB_NEED_LIBRARY));
    }
}
