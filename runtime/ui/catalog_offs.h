// Turning off what a plan of the catalog lists, and on again as it was: for a switch that is refused halfway
// (ui/catalog_window.cpp, ui/saves_ask.cpp).
#pragma once
#include <string.h>

#include <vector>

extern "C" {
#include "mod_catalog.h"
}

// The mods the plan turns off, and the parts of theirs that were on, to turn the same ones on again.
struct Offs {
    const CatPlan &plan;
    int n = 0;   // how many of them are off now
    std::vector<int> parts;
    explicit Offs(const CatPlan &p) : plan(p) {
        for (int i = 0; i < p.turn_off_count; i++)
            for (int s = 0; (cat_row(p.turn_off[i])->flags & CAT_F_PARTS) && s < cat_setting_count(); s++)
                if (cat_setting(s)->row == p.turn_off[i] && !strcmp(cat_setting(s)->stored, "b:1")) parts.push_back(s);
    }
    // Whether each could go on again: one that is on and can't run could not.
    bool can_return() const {
        for (int i = 0; i < plan.turn_off_count; i++)
            if (cat_row(plan.turn_off[i])->health == CAT_HEALTH_BLOCKED) return false;
        return true;
    }
    int back() {   // the row that stays off, or -1: more than the limit were on, or a list can't be written
        int left = -1;
        while (n > 0) {
            const int row = plan.turn_off[--n];
            bool ok = true;
            if (!(cat_row(row)->flags & CAT_F_PARTS)) ok = cat_set_on(row, 1) == 0;
            else
                for (int s : parts)
                    if (cat_setting(s)->row == row) ok &= cat_set_on_part(s, 1) == 0;
            if (!ok) left = row;
        }
        return left;
    }
};
