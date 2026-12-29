// Which elements of an interface list move to a screen edge with a pane on an ultrawide frame. Kept apart from
// nvn_api_cmd.c (ui_edge_pane, which explains the panes) so that tests/wide_fit_check.c can run it.
#pragma once
#include <stdint.h>

#define UI_PANE_MAX 4
#define UI_PANE_SLACK 0.01f  // how far past a shade's inner end its elements may begin
#define UI_PANE_ABOVE 0.1f   // clip-space height above a shade whose elements still belong to its pane (the name row)

// The elements whose children are being drawn, from the nearest one up.
#define UI_GROUPS 6
typedef struct { uint64_t of[UI_GROUPS]; } ui_groups_t;
typedef struct { int any; float lo, hi, ylo, yhi; ui_groups_t common; } ui_offscreen_t;
typedef struct { int n; float lo[UI_PANE_MAX], hi[UI_PANE_MAX], ylo[UI_PANE_MAX], yhi[UI_PANE_MAX];
                 int side[UI_PANE_MAX]; uint64_t group[UI_PANE_MAX], layout[UI_PANE_MAX]; ui_offscreen_t off; } ui_panes_t;

static int ui_has_group(const ui_groups_t *g, uint64_t group) {
    for (int i = 0; i < UI_GROUPS; i++) if (g->of[i] == group) return 1;
    return 0;
}

// As the pause pane slides out, its last digits can be wholly off the canvas before its border is
// drawn (#166). Keep the bounds and shared ancestors of the offscreen elements. They are evidence
// of a scrolling layer unless the moving border encloses them all under its own parent.
static void ui_note_offscreen(ui_offscreen_t *o, ui_groups_t g, float lo, float hi, float ylo, float yhi) {
    if (!o->any) {
        *o = (ui_offscreen_t){1, lo, hi, ylo, yhi, g};
        return;
    }
    if (lo < o->lo) o->lo = lo;
    if (hi > o->hi) o->hi = hi;
    if (ylo < o->ylo) o->ylo = ylo;
    if (yhi > o->yhi) o->yhi = yhi;
    for (int i = 0; i < UI_GROUPS; i++)
        if (o->common.of[i] && !ui_has_group(&g, o->common.of[i])) o->common.of[i] = 0;
}

static int ui_scrolls(const ui_offscreen_t *o, uint64_t group, float lo, float hi, float ylo, float yhi) {
    return o->any && (!group || o->lo < lo || o->hi > hi || o->ylo < ylo || o->yhi > yhi ||
                      !ui_has_group(&o->common, group));
}

// Whether an element belongs to pane i. Its own elements hang off the same parent as the shade, at any depth, and lie on
// the shade's side of its inner end, level with it or in the row just above. A pane right inside a layout made at run
// time (layout: the parent of the shade's parent, or 0) also carries what that layout holds beside it, wherever that lies
// across the canvas: the pause menu's Skell box ends the bottom row to the left of the character pane at 16:9, slides
// with it, and has to stay beside Battle Points on a wider frame (#166). The box is taken by its parent, as a whole: by
// position its numbers were taken for the pane's and went without the box.
static int ui_in_pane(const ui_panes_t *p, int i, const ui_groups_t *g, float lo, float hi, float ylo, float yhi) {
    if (ylo > p->yhi[i] + UI_PANE_ABOVE || yhi < p->ylo[i]) return 0;
    if (p->group[i] && !ui_has_group(g, p->group[i])) return p->layout[i] && ui_has_group(g, p->layout[i]);
    return p->side[i] > 0 ? lo >= p->lo[i] - UI_PANE_SLACK : hi <= p->hi[i] + UI_PANE_SLACK;
}
