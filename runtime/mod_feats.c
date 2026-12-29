// Mods' feats (mod_feats.h): the declarations and the counts not yet taken, under one feats_lock that nothing slow holds.
#include "mod_feats.h"
#include "host.h"
#include "mod_state.h"
#include "platform/platform.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static PlatMutex feats_lock = PLAT_MUTEX_INIT;
static struct {
    char id[65];
    ModFeatSet *set[MOD_FEATS_SOURCES];
} feat_owners[MOD_FEATS_OWNERS];
static struct {
    char owner[65], id[MOD_FEAT_ID_MAX + 1];
    uint32_t add, best, loads;
} feat_counts[MOD_FEATS_ALL];
static int nfeat_counts;
static atomic_uint declared_changes;
static atomic_int unread;

// The set of a slot that counts (mod.json's over the script's); NULL when it has none. The feats_lock held.
static const ModFeatSet *counts_of(int i, int *source) {
    for (int s = 0; s < MOD_FEATS_SOURCES; s++)
        if (feat_owners[i].set[s]) {
            if (source) *source = s;
            return feat_owners[i].set[s];
        }
    return NULL;
}

static int slot_of(const char *owner) {
    for (int i = 0; i < MOD_FEATS_OWNERS; i++)
        if (!strcmp(feat_owners[i].id, owner)) return i;
    return -1;
}

int mod_feats_declare(const char *owner, int source, const ModFeatSet *set, char *err, size_t cap) {
    char spare[8];
    if (!err || !cap) err = spare, cap = sizeof spare;
    if (!owner || !owner[0] || strlen(owner) >= sizeof feat_owners[0].id || source < 0 || source >= MOD_FEATS_SOURCES)
        return snprintf(err, cap, "no owner"), 0;
    if (!mod_feats_check(set, err, cap)) return 0;
    ModFeatSet *copy = malloc(sizeof *copy);
    if (!copy) return snprintf(err, cap, "out of memory"), 0;
    *copy = *set;
    plat_mutex_lock(&feats_lock);
    int at = slot_of(owner), total = set->n;
    for (int i = 0; at < 0 && i < MOD_FEATS_OWNERS; i++)
        if (!counts_of(i, NULL)) at = i;
    for (int i = 0; i < MOD_FEATS_OWNERS; i++)
        if (i != at && counts_of(i, NULL)) total += counts_of(i, NULL)->n;
    const int ok = at >= 0 && total <= MOD_FEATS_ALL;
    if (ok) {
        if (strcmp(feat_owners[at].id, owner)) snprintf(feat_owners[at].id, sizeof feat_owners[at].id, "%s", owner);
        free(feat_owners[at].set[source]);
        feat_owners[at].set[source] = copy;
    }
    plat_mutex_unlock(&feats_lock);
    if (!ok) {
        free(copy);
        snprintf(err, cap, "no room: %d mods and %d feats at most between them", MOD_FEATS_OWNERS, MOD_FEATS_ALL);
        return 0;
    }
    atomic_fetch_add(&declared_changes, 1);
    return 1;
}

void mod_feats_drop(const char *owner, int source) {
    if (!owner || source < 0 || source >= MOD_FEATS_SOURCES) return;
    plat_mutex_lock(&feats_lock);
    const int at = slot_of(owner);
    const int had = at >= 0 && feat_owners[at].set[source];
    if (had) free(feat_owners[at].set[source]), feat_owners[at].set[source] = NULL;
    plat_mutex_unlock(&feats_lock);
    if (had) atomic_fetch_add(&declared_changes, 1);
}

int mod_feats_report(const char *owner, const char *id, int raise, uint32_t value) {
    if (!owner || !id) return 0;
    const uint32_t loads = mod_state_save_loads();   // a mod switch is the same save; read before the feats_lock
    plat_mutex_lock(&feats_lock);
    const int at = slot_of(owner);
    const ModFeatSet *set = at < 0 ? NULL : counts_of(at, NULL);
    int found = 0;
    for (int i = 0; set && i < set->n; i++) found |= !strcmp(set->feat[i].id, id);
    if (found && value) {
        int p = 0;
        while (p < nfeat_counts && (strcmp(feat_counts[p].owner, owner) || strcmp(feat_counts[p].id, id))) p++;
        if (p == nfeat_counts && nfeat_counts < MOD_FEATS_ALL) {
            snprintf(feat_counts[p].owner, sizeof feat_counts[p].owner, "%s", owner);
            snprintf(feat_counts[p].id, sizeof feat_counts[p].id, "%s", id);
            feat_counts[p].add = feat_counts[p].best = 0;
            nfeat_counts++;
        }
        if (p == nfeat_counts) {   // every entry is in use: one of another save, or taken, makes way
            for (p = 0; p < nfeat_counts && feat_counts[p].loads == loads && (feat_counts[p].add || feat_counts[p].best); p++) {}
            if (p < nfeat_counts) {
                snprintf(feat_counts[p].owner, sizeof feat_counts[p].owner, "%s", owner);
                snprintf(feat_counts[p].id, sizeof feat_counts[p].id, "%s", id);
                feat_counts[p].add = feat_counts[p].best = 0;
            }
        }
        if (p < nfeat_counts) {
            if (feat_counts[p].loads != loads) feat_counts[p].add = feat_counts[p].best = 0, feat_counts[p].loads = loads;
            if (!raise) feat_counts[p].add = value < UINT32_MAX - feat_counts[p].add ? feat_counts[p].add + value : UINT32_MAX;
            else if (value > feat_counts[p].best) feat_counts[p].best = value;
            atomic_store(&unread, 1);
        }
    }
    plat_mutex_unlock(&feats_lock);
    return found;
}

uint32_t mod_feats_changes(void) { return atomic_load(&declared_changes); }

int mod_feats_get(int i, char owner[65], ModFeatSet *set, int *source) {
    if (i < 0 || i >= MOD_FEATS_OWNERS) return 0;
    plat_mutex_lock(&feats_lock);
    const ModFeatSet *s = counts_of(i, source);
    if (s) snprintf(owner, 65, "%s", feat_owners[i].id), *set = *s;
    plat_mutex_unlock(&feats_lock);
    return s != NULL;
}

int mod_feats_waiting(void) { return atomic_exchange(&unread, 0); }

int mod_feats_take(const char *owner, const char *id, uint32_t loads, uint32_t *add, uint32_t *best) {
    int got = 0;
    *add = *best = 0;
    plat_mutex_lock(&feats_lock);
    for (int p = 0; p < nfeat_counts; p++) {
        if (strcmp(feat_counts[p].owner, owner) || strcmp(feat_counts[p].id, id)) continue;
        // a later save's than the caller knows of yet: it waits
        if ((int32_t)(feat_counts[p].loads - loads) > 0) { atomic_store(&unread, 1); break; }
        if (feat_counts[p].loads == loads) *add = feat_counts[p].add, *best = feat_counts[p].best, got = *add || *best;
        feat_counts[p].add = feat_counts[p].best = 0;
        break;
    }
    plat_mutex_unlock(&feats_lock);
    return got;
}
