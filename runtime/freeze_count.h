// When the game is frozen and when it goes on, from the time of its last frame, looked at once a second (boot.c freeze_watch).
#pragma once
#include <stdint.h>

typedef struct {
    int64_t seen, stalled, frozen_at;   // the last frame's time, how long there was none, the last frame's time at the freeze
    int frozen;
} FreezeCount;
enum { FREEZE_NOTHING, FREEZE_BEGAN, FREEZE_ENDED };

// last: the time of the last frame; step: since the last look; waits: having no frame is fine now (out of focus, a wait for the player).
static inline int freeze_look(FreezeCount *c, int64_t last, int64_t step, int waits, int64_t limit) {
    if (last != c->seen) {   // frames again
        c->seen = last, c->stalled = 0;
        if (!c->frozen) return FREEZE_NOTHING;
        c->frozen = 0;
        return FREEZE_ENDED;
    }
    if (c->frozen) return FREEZE_NOTHING;
    if (waits) return c->stalled = 0, FREEZE_NOTHING;
    // a step far past a second is the PC waking from sleep or hibernation (the clock ran on): count one second, not the time asleep. A watch
    // thread that was starved instead counts on from there: a freeze still shows.
    c->stalled += step < 2000 ? step : 1000;
    if (c->stalled < limit) return FREEZE_NOTHING;
    c->frozen = 1, c->frozen_at = last;
    return FREEZE_BEGAN;
}
