// The player's own values of facial hair (avatar_beard_fit.h; docs/character-creator-beards.md, "The player's own values").
//
// tools/beard_mod.py gives each male head a second set of the bones its mustaches hang on, and a third for its beards: skin
// bones of the same names, which the game poses like the first ones. The manifest names their numbers. The palette builder
// makes a bone's matrix from its pose and its inverse bind, so changing the inverse binds of a set moves, scales and tilts
// that style as one piece while it still follows the face, and the face itself, which hangs on the head's own bones, stays.
#include "avatar_beard_fit.h"
#include <math.h>
#include <string.h>
#include "avatar_beard.h"
#include "avatar_hair.h"
#include "creator_fit.h"
#include "host.h"
#include "mod_state.h"
#include "romfs_mods.h"
#include "platform/platform.h"

#define MODELS 8                  // the models dressed last: the creator's avatar, the player's in the field, and gone ones
#define SKIN_DATA 0x40            // the skin's model data: a "DMXM" file, at +8 the offset of its models, there at +MODEL_BONES the bone count
#define MODEL_MAGIC 0x4d584d44
#define MODEL_BONES 104
// A style is a shell 1 to 3 mm over a curved face, so at another size than its own a part of it sinks under the skin: the parts
// behind its front point move back when it grows, the ones of a flatter curve come to lie deeper when it shrinks. For each
// 100 % of change it goes this much forward, in meters: 1.2 mm at 115 %. Worked out on the seven faces with the donors' 12
// styles at 80 to 125 %: beside no forward move it halves what sinks in front of small ones and leaves next to none of large ones.
#define SIZE_FORWARD 0.008f

typedef struct { int moved; uint32_t bones, first, last; float m[4][4]; } Piece;   // m: four columns, the change in the model's space
typedef struct { uint64_t ctl; uint32_t face, style[2], fitted; Piece piece[2]; } Worn;   // piece[0] the Mustache, [1] the Beard;
                                                                                       // fitted: its head's bones when they matched, 0 before

// The models are kept newest first: the game may build a new one while a gone one's memory still names the same skin, and the
// first that names it counts, with values or without. models, n_models and heads[].piece are read and changed under
// fit_lock; heads[].skin is atomic, so the hook takes the lock only for a bone of such a head.
static PlatMutex fit_lock = PLAT_MUTEX_INIT;
static Worn models[MODELS];
static int n_models;
static uint32_t dressed;          // atomic: goes up with every change of models
static struct { uint64_t skin; Piece piece[2]; } heads[MODELS];
uint32_t avatar_beard_fit_heads;

void avatar_beard_fit_dressed(uint64_t ctl, uint32_t face, const uint32_t style[2]) {
    plat_mutex_lock(&fit_lock);
    int at = 0;
    while (at < n_models && models[at].ctl != ctl) at++;
    if (at || !n_models || models[0].face != face || memcmp(models[0].style, style, sizeof models[0].style)) {
        if (at == n_models && n_models < MODELS) n_models++;
        if (at == MODELS) at--;   // the one dressed the longest time ago makes room
        memmove(models + 1, models, sizeof models[0] * (size_t)at);
        models[0] = (Worn){.ctl = ctl, .face = face, .style = {style[0], style[1]}};
        __atomic_fetch_add(&dressed, 1, __ATOMIC_RELEASE);
    }
    plat_mutex_unlock(&fit_lock);
}

void avatar_beard_fit_undressed(uint64_t ctl) {
    plat_mutex_lock(&fit_lock);
    for (int i = 0; i < n_models; i++) {
        if (models[i].ctl != ctl) continue;
        memmove(models + i, models + i + 1, sizeof models[0] * (size_t)(n_models - i - 1));
        n_models--;
        __atomic_fetch_add(&dressed, 1, __ATOMIC_RELEASE);
        break;
    }
    plat_mutex_unlock(&fit_lock);
}

// The values as a change of the model's space: scaled and tilted (about the left-right axis) about the style's own point,
// which lies at its front, then shifted; another size also brings it forward a little (SIZE_FORWARD).
static void piece_matrix(Piece *p, const CreatorFit *v, const AvatarBeardBones *b) {
    float s = (float)v->size / 100.0f, a = (float)v->tilt * 3.14159265f / 180.0f, cs = s * cosf(a), sn = s * sinf(a);
    float x = (float)b->x / 1000.0f, y = (float)b->y / 1000.0f, z = (float)b->z / 1000.0f;
    const float m[4][4] = {{s, 0, 0, 0}, {0, cs, sn, 0}, {0, -sn, cs, 0},
                           {x - s * x + (float)v->x / 1000.0f, y - cs * y + sn * z + (float)v->y / 1000.0f, z - sn * y - cs * z + (float)v->z / 1000.0f + SIZE_FORWARD * fabsf(s - 1), 1}};
    memcpy(p->m, m, sizeof m);
    p->moved = 1, p->bones = b->bones, p->first = b->first, p->last = b->last;
}

// Under fit_lock: which styles of the models move, and how. How many models have one.
static int work_out(void) {
    uint32_t n[2];
    uint64_t styles;
    int moved = 0, on = avatar_hair_fit_on() && avatar_beard_installed(n, &styles);
    for (int i = 0; i < n_models; i++) {
        Worn *w = &models[i];
        for (int k = 0; k < 2; k++) {
            CreatorFit v;
            AvatarBeardBones b;
            w->piece[k].moved = 0;
            if (on && w->style[k] && creator_fit_get_facial(w->face, k, w->style[k], styles, &v) && avatar_beard_bones(w->face, k, w->style[k], &b))
                piece_matrix(&w->piece[k], &v, &b);
        }
        moved += w->piece[0].moved || w->piece[1].moved;
    }
    return moved;
}

// How many bones the model file of a skin has, 0 when it can't be told. The model may be gone: only mapped pages are read.
static uint32_t skin_bones(uint64_t skin) {
    uint64_t data;
    uint32_t head[3], bones;   // the magic, a version, the offset of the models
    if (!mem_alias_read(skin + SKIN_DATA, &data, sizeof data) || !data || !mem_alias_read(data, head, sizeof head) || head[0] != MODEL_MAGIC) return 0;
    return mem_alias_read(data + head[2] + MODEL_BONES, &bones, sizeof bones) ? bones : 0;
}

void avatar_beard_fit_present(void) {
    static uint32_t dressed_was, changes_was, mods_was;   // this and the next one: the present's thread alone
    static int moved;
    uint32_t now = __atomic_load_n(&dressed, __ATOMIC_ACQUIRE), changes = creator_fit_changes();
    // The mods' switches too: runtime/mod_state.c answers for the feature from the list it has read, which follows the
    // generation by up to half a second.
    uint32_t mods = now ? romfs_mods_generation() + mod_state_switches() : 0;
    int again = now != dressed_was || (now && (changes != changes_was || mods != mods_was));
    if (!again && !moved) return;
    dressed_was = now, changes_was = changes, mods_was = mods;
    plat_mutex_lock(&fit_lock);
    if (again) moved = work_out();
    uint32_t n = 0;
    int n_named = 0;
    uint64_t named[MODELS];   // the head skins of the models, newest first
    for (int i = 0; i < n_models && moved; i++) {
        Worn *w = &models[i];
        uint64_t skin = avatar_hair_head_skin(w->ctl);
        int k = 0;
        while (k < n_named && named[k] != skin) k++;
        if (!skin || k < n_named) continue;   // no head yet, or a newer model's
        named[n_named++] = skin;
        const Piece *any = w->piece[0].moved ? &w->piece[0] : &w->piece[1];
        if (!any->moved) continue;
        uint32_t bones = skin_bones(skin);
        if (bones != any->bones) {   // not the head the manifest speaks of: the mod was put in or built again since it was loaded
            // A gone model's memory may name anything, so only the newest model with a head is reported, and not one whose
            // head matched these bones before.
            static uint64_t said;
            if (n_named == 1 && bones && w->fitted != any->bones && said != skin) {
                rt_log("avatar beard: a head of %u bones, not face %u's %u: the player's own values are not shown on it", bones, w->face, any->bones);
                said = skin;
            }
            continue;
        }
        w->fitted = bones;
        memcpy(heads[n].piece, w->piece, sizeof w->piece);
        __atomic_store_n(&heads[n++].skin, skin, __ATOMIC_RELAXED);
    }
    for (uint32_t i = n; i < MODELS; i++) __atomic_store_n(&heads[i].skin, 0, __ATOMIC_RELAXED);
    plat_mutex_unlock(&fit_lock);
    if (__atomic_exchange_n(&avatar_beard_fit_heads, n, __ATOMIC_ACQ_REL) != n) avatar_hair_need(AVATAR_HAIR_NEED_FACIAL, n != 0);
}

int avatar_beard_fit_ibind(__uint128_t m[4], uint64_t skin, uint32_t bone) {
    int at = 0;
    while (at < MODELS && __atomic_load_n(&heads[at].skin, __ATOMIC_RELAXED) != skin) at++;
    if (at == MODELS) return 0;
    plat_mutex_lock_shared(&fit_lock);
    if (heads[at].skin == skin)
        for (int k = 0; k < 2; k++) {
            const Piece *p = &heads[at].piece[k];
            if (!p->moved || bone < p->first || bone > p->last) continue;
            typedef float V4 __attribute__((vector_size(16)));
            V4 b[4], r[4];   // the bind's columns, and those of bind * m
            memcpy(b, m, sizeof b);
            for (int j = 0; j < 4; j++) r[j] = b[0] * p->m[j][0] + b[1] * p->m[j][1] + b[2] * p->m[j][2] + b[3] * p->m[j][3];
            memcpy(m, r, sizeof r);
        }
    plat_mutex_unlock_shared(&fit_lock);
    return 1;
}
