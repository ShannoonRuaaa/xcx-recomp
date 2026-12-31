// Saves that need a mod, drawn in the catalog's boxes (the words: mod_catalog_saves.h). Menu thread only.
#pragma once
extern "C" {
#include "mod_catalog_saves.h"
}

namespace catsaves {

// What a confirm says about saves: the sentence of each mod that turns on (under its name, unless it is main, the mod
// the prompt already names, alone), then the saves that need what turns off. Draws nothing when there is nothing to say.
void ask_body(const CatSavesAsk &a, int main, float scale);
// Called right after a box's last answer, the one that changes nothing: it takes the cursor when saves turn out to need what goes off
// while the box is up (it starts there when they did from the start).
void wary_cursor(const CatSavesAsk &a);

}   // namespace catsaves
