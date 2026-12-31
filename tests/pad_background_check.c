// Checks of the production background gamepad pick (runtime/input_map.c, input_pad_background_pick) for every
// setting and Steam state. Built and run by tests/pad_background_check.py.
#include <stdio.h>
#include <string.h>

#include "pad_background.c"

static int checks, failures;
#define CHECK(condition, name) do { \
    checks++; \
    if (!(condition)) { failures++; printf("FAIL pad background: %s\n", name); } \
} while (0)

int main(void) {
    CHECK(input_pad_background_pick("1", 0) == 1, "\"1\" keeps input outside Steam");
    CHECK(input_pad_background_pick("1", 1) == 1, "\"1\" keeps input under Steam");
    CHECK(input_pad_background_pick("0", 0) == 0, "\"0\" pauses input outside Steam");
    CHECK(input_pad_background_pick("0", 1) == 0, "\"0\" pauses input under Steam");
    CHECK(input_pad_background_pick("auto", 0) == 1, "auto keeps input outside Steam");
    CHECK(input_pad_background_pick("auto", 1) == 0, "auto pauses input under Steam (the overlay's gamepad)");
    CHECK(input_pad_background_pick(NULL, 0) == 1, "unset keeps input outside Steam");
    CHECK(input_pad_background_pick(NULL, 1) == 0, "unset pauses input under Steam");
    CHECK(input_pad_background_pick("", 0) == 1, "empty keeps input outside Steam");
    CHECK(input_pad_background_pick("AUTO", 1) == 0, "anything else behaves as auto under Steam");
    CHECK(input_pad_background_pick("2", 0) == 1, "anything else behaves as auto outside Steam");
    printf("Pad background pick: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
