// The question before a save loads that needs a mod which isn't running (saves_need.h): Continue on the title screen or a
// slot of the game's Load screen was picked, and the press is held back until the player answers. A box of ours in the F1
// menu's look, because the game has no dialog that takes our choices. Menu thread only.
#pragma once

// Every frame; open: the menu is open, text: a text entry is, failed: the menu can't draw (the save then loads as picked).
// True when the menu should open for the question.
bool saves_ask_tick(bool open, bool text, bool failed);
// Draws the question; false when there is none. *close: it was answered, and the menu it opened closes.
bool saves_ask_box(float scale, bool *close);
