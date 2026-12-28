// Checks of the production output device pick (runtime/audio_mixer.c, from "// XCX_AUDIO_DEVICE" to
// "static void output_open") against a fake SDL playback device list. Built and run by
// tests/audio_device_check.py. The pick is by the name SDL reports, so ids are only ever compared here.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t SDL_AudioDeviceID;
#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK 0xffffffffu
enum { AUDIO_DEVICE_NAME_MAX = 256 };
enum { SDL_INIT_AUDIO = 0x10 };

static int audio_up = 1, list_calls, name_calls;
static const char long_name[] =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static const struct { uint32_t id; const char *name; } devices[] = {
    {1, "Speakers"}, {2, "Headphones"}, {3, "Speakers"}, {4, ""}, {5, long_name}, {6, NULL},
};

SDL_AudioDeviceID *SDL_GetAudioPlaybackDevices(int *count) {
    list_calls++;
    SDL_AudioDeviceID *ids = malloc(sizeof(devices) * sizeof(SDL_AudioDeviceID));
    for (size_t i = 0; i < sizeof devices / sizeof *devices; i++) ids[i] = devices[i].id;
    *count = (int)(sizeof devices / sizeof *devices);
    return ids;
}

const char *SDL_GetAudioDeviceName(SDL_AudioDeviceID id) {
    name_calls++;
    for (size_t i = 0; i < sizeof devices / sizeof *devices; i++)
        if (devices[i].id == id) return devices[i].name;
    return NULL;
}

void SDL_free(void *p) { free(p); }
int SDL_WasInit(uint32_t flags) { return audio_up && (flags & SDL_INIT_AUDIO) != 0; }

#include "audio_device.c"

static int checks, failures;
#define CHECK(condition, name) do { \
    checks++; \
    if (!(condition)) { failures++; printf("FAIL audio device: %s\n", name); } \
} while (0)

static void check_pick(const char *want, SDL_AudioDeviceID expect, int expect_found, const char *name) {
    int found = -1;
    SDL_AudioDeviceID id = device_pick(want, &found);
    CHECK(id == expect && found == expect_found, name);
}

int main(void) {
    CHECK(device_is_default(NULL), "unset is the system default");
    CHECK(device_is_default(""), "empty is the system default");
    CHECK(device_is_default("default"), "\"default\" is the system default");
    CHECK(!device_is_default("Speakers"), "a device name is not the system default");

    list_calls = name_calls = 0;
    check_pick(NULL, SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 1, "unset picks the system default, found");
    CHECK(list_calls == 0 && name_calls == 0, "the system default asks SDL nothing");
    check_pick("", SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 1, "empty picks the system default");
    check_pick("default", SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 1, "\"default\" picks the system default");
    CHECK(list_calls == 0 && name_calls == 0, "default spellings ask SDL nothing");

    check_pick("Headphones", 2, 1, "a listed device picks its id");
    check_pick("Speakers", 1, 1, "a repeated name picks the first device");
    check_pick("Unplugged", SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 0, "an unplugged name falls back, not found");
    check_pick("speakers", SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 0, "the pick is case-sensitive");

    audio_up = 0;
    char names[4][AUDIO_DEVICE_NAME_MAX];
    CHECK(audio_output_devices(names, 4) == 0, "no list while SDL audio is not up");
    audio_up = 1;
    CHECK(audio_output_devices(names, 4) == 3, "empty, over-long and unnamed devices are left out");
    CHECK(!strcmp(names[0], "Speakers") && !strcmp(names[1], "Headphones") && !strcmp(names[2], "Speakers"),
          "the list keeps SDL's order and repeats");
    CHECK(audio_output_devices(names, 2) == 2 && !strcmp(names[1], "Headphones"), "the list stops at max");

    CHECK(!device_switch_needed(1, 0, 1), "the worker stays on the device it plays on");
    CHECK(device_switch_needed(1, 0, 2), "the worker moves to a different device");
    CHECK(!device_switch_needed(1, 2, 2), "the worker does not retry a device that just failed to open");
    CHECK(device_switch_needed(1, 2, 3), "the worker moves on when the list leads elsewhere");
    CHECK(device_switch_needed(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, 0, 2),
          "the worker moves off the system default to a chosen device");

    printf("Audio device pick: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
