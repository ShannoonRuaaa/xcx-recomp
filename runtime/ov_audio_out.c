// nn::audio AudioOut on SDL3: XCX DE mixes its own sound and sends all of it through AudioOut; it never opens the audio
// renderer (audren.c). Each open AudioOut is an SDL audio stream of 16-bit samples at 48 kHz with the channel count the
// game asked for: 1, 2 or 6 (it asks for 6 when the output device reports 5.1, audio_out_device_channels).
// AppendAudioOutBuffer queues a buffer's data on the stream; a buffer is released once the device has consumed every
// byte up to its end, which GetReleasedAudioOutBuffer reports in append order. Without an audio device the data is
// consumed at the real-time rate, so the game's pacing stays the same.
//
// Guest layouts (SDK 19.3.2): AudioOutBuffer {next, data, capacity, size} at +0, +8, +0x10, +0x18, filled by the SDK's
// own SetAudioOutBufferInfo; AudioOutParameter {int32 sample rate, uint16 channel count, uint16 0xCAFE}, 0 meaning the
// default; AudioOut header {uint32 sampleRate, uint32 channelCount, uint32 sampleFormat, uint32 state} at +0, +4, +8,
// +0xc (sdk+0x1e73d0 OpenAudioOut). Wwise's CAkSinkSwitch::Term (main+0xb1de90) checks *(uint32_t *)audioOut != 0
// (sampleRate) before calling StopAudioOut/CloseAudioOut, so leaving it zero caused Wwise to skip StopAudioOut and
// CloseAudioOut on shutdown or sink reset.
#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "platform/platform.h"

#define OUT_MAX 8
#define QUEUE_MAX 64
#define RATE 48000
#define FMT_PCM16 2
enum { STATE_STARTED = 0, STATE_STOPPED = 1 };

typedef struct { uint64_t buf, end; } Queued;   // end: total bytes appended once this buffer's data is in
typedef struct {
    uint64_t guest, event;   // event: the SystemEvent of the overloads that take one, signalled on release; 0 if none
    uint32_t channels, state, gen;   // gen: the device generation it was opened in (settle_channels)
    uint32_t retired;   // its stream was closed by retire_streams; reopened if the count stays the same (revive_streams)
    float volume;
    SDL_AudioStream *stream;
    uint64_t appended, consumed_at_stop, start_ns;   // byte counts; start_ns: the device-less clock
    Queued q[QUEUE_MAX];
    int nq;
    double level[6]; uint64_t level_frames;   // XCX_TRACE=audio: sum of squares per channel (level_note)
} Out;

static Out outs[OUT_MAX];
static PlatMutex lock = PLAT_MUTEX_INIT;
static int sdl_ready = -1;
static int suspended;   // audio_out_suspend: out of focus, every started stream is paused
static uint32_t device_gen;   // bumped when the speaker setup changes while the game runs (settle_channels)
static uint32_t decided_gen;  // the device generation the reported count was decided in; new AudioOuts take it

static uint64_t setting_check(void);
static uint64_t now_ns(void) { return plat_now_ns(); }

static Out *find(uint64_t guest) {
    for (int i = 0; i < OUT_MAX; i++)
        if (outs[i].guest == guest) return &outs[i];
    return NULL;
}

static uint32_t frame_bytes(const Out *o) { return 2 * o->channels; }

// Bytes the device has taken so far. Under lock.
static uint64_t consumed(const Out *o) {
    if (o->state != STATE_STARTED) return o->consumed_at_stop;
    if (o->stream) {
        int queued = SDL_GetAudioStreamQueued(o->stream);
        return queued < 0 || (uint64_t)queued > o->appended ? o->consumed_at_stop : o->appended - (uint64_t)queued;
    }
    if (suspended) return o->consumed_at_stop;
    uint64_t played = o->consumed_at_stop + (now_ns() - o->start_ns) * RATE / 1000000000 * frame_bytes(o);
    return played < o->appended ? played : o->appended;
}

// The SDL device pulls on its own thread: a release there wakes a game waiting on the buffer event. SDL holds the
// stream's lock around this callback, and the functions below hold `lock` while they call into the stream
// (consumed), so waiting for `lock` here deadlocks with them: the game's audio thread then never returns from
// GetReleasedAudioOutBuffer, keeps its virtual core, and the threads bound to that core stop (XCX after New Game).
// A busy `lock` skips this pull; the next one, a few milliseconds later, signals the release.
static void SDLCALL device_pull(void *user, SDL_AudioStream *s, int additional, int total) {
    (void)s, (void)additional, (void)total;
    Out *o = user;
    uint64_t ev = 0;
    if (!plat_mutex_trylock_shared(&lock)) return;
    if (o->guest && o->event && o->nq && consumed(o) >= o->q[0].end) ev = o->event;
    plat_mutex_unlock_shared(&lock);
    if (ev) kern_signal_system_event(ev);
}

static uint32_t open_out(Cpu *c, uint64_t guest, uint64_t event, const uint8_t *param) {
    if (!guest) rt_fatal("nn::audio::OpenAudioOut: null AudioOut");
    int32_t rate = 0;
    uint16_t channels = 0;
    if (param) memcpy(&rate, param, 4), memcpy(&channels, param + 4, 2);
    if (rate && rate != RATE) rt_log("audout: the game asked for %d Hz; the output runs at %d Hz", rate, RATE);
    if (!channels) channels = 2;
    if (channels != 1 && channels != 2 && channels != 6) rt_fatal("audout: %u channels", channels);
    if (event) kern_bind_system_event(c, event, 1);
    // After a device notification the game opens its AudioOut again without closing the old one, at the same address
    // or a new one. XCX has a single AudioOut, so every Out from an earlier device generation is retired here: its
    // slot is freed and its stream destroyed (after the unlock, as in ov_close). Unbinding the callback first keeps a
    // pull already under way off the slot's new contents. The old streams go before the new one opens: SDL keeps a
    // physical device at the channel count it opened with while any stream is open on it (settle_channels), so a
    // 6-channel stream opened next to a stereo one would be mixed down to two.
    SDL_AudioStream *stale[OUT_MAX];
    // The slots are freed only after the streams are gone: until then they stay findable, so a call on the old
    // AudioOut from another thread meanwhile finds it (on the device-less clock) rather than failing.
    int nstale = 0, retired = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < OUT_MAX; i++) {
        Out *x = &outs[i];
        if (!x->guest || (x->guest != guest && x->gen == decided_gen)) continue;
        if (!x->stream) continue;
        SDL_SetAudioStreamGetCallback(x->stream, NULL, NULL);
        stale[nstale++] = x->stream;
        x->stream = NULL;
        x->consumed_at_stop = x->appended, x->start_ns = now_ns();
    }
    plat_mutex_unlock(&lock);
    if (nstale) {
        int away = kern_core_away();
        for (int i = 0; i < nstale; i++) SDL_DestroyAudioStream(stale[i]);
        kern_core_back(&away);
    }
    plat_mutex_lock(&lock);
    for (int i = 0; i < OUT_MAX; i++) {
        Out *x = &outs[i];
        if (!x->guest || (x->guest != guest && x->gen == decided_gen)) continue;
        retired += x->gen != decided_gen;
        memset(x, 0, sizeof *x);
    }
    Out *o = find(0);
    if (!o) rt_fatal("audout: more than %d AudioOuts open", OUT_MAX);
    if (sdl_ready < 0) sdl_ready = SDL_InitSubSystem(SDL_INIT_AUDIO) ? 1 : 0;
    *o = (Out){.guest = guest, .event = event, .channels = channels, .state = STATE_STOPPED, .gen = decided_gen,
               .volume = 1.0f};
    SDL_AudioSpec dev = {0};
    if (sdl_ready) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16LE, channels, RATE};
        o->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (o->stream) {
            SDL_SetAudioStreamGetCallback(o->stream, device_pull, o);
            // The count the device itself runs at: fewer than the stream's means SDL mixes the stream down
            if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(o->stream), &dev, NULL)) dev.channels = 0;
        }
    }
    ST32(guest + 0x0, RATE);
    ST32(guest + 0x4, channels);
    ST32(guest + 0x8, FMT_PCM16);
    ST32(guest + 0xc, STATE_STOPPED);
    int has_stream = o->stream != NULL;
    plat_mutex_unlock(&lock);
    char devch[48] = "";
    if (dev.channels) snprintf(devch, sizeof devch, " (the device runs %d channels)", dev.channels);
    rt_log("audout: opened %#llx (event %#llx), %u channels at %d Hz, %s%s%s", (unsigned long long)guest,
           (unsigned long long)event, channels, RATE, has_stream ? "on the default device" : "without a device (timed)",
           devch, retired ? ", in place of the one opened before the speaker setup changed" : "");
    return 0;
}

// Result OpenDefaultAudioOut(AudioOut *, const AudioOutParameter &)
static void ov_open_default(Cpu *c) { ret_x(c, open_out(c, arg_x(c, 0), 0, arg_p(c, 1))); }
// Result OpenDefaultAudioOut(AudioOut *, os::SystemEvent *, const AudioOutParameter &)
static void ov_open_default_event(Cpu *c) { ret_x(c, open_out(c, arg_x(c, 0), arg_x(c, 1), arg_p(c, 2))); }
// Result OpenAudioOut(AudioOut *, const char *name, const AudioOutParameter &): every name is the default device
static void ov_open_named(Cpu *c) { ret_x(c, open_out(c, arg_x(c, 0), 0, arg_p(c, 2))); }
// Result OpenAudioOut(AudioOut *, os::SystemEvent *, const char *name, const AudioOutParameter &)
static void ov_open_named_event(Cpu *c) { ret_x(c, open_out(c, arg_x(c, 0), arg_x(c, 1), arg_p(c, 3))); }

static Out *need(Cpu *c, const char *fn) {
    Out *o = find(arg_x(c, 0));
    if (!o || !arg_x(c, 0)) rt_fatal("nn::audio::%s(%#llx): not an open AudioOut", fn, (unsigned long long)arg_x(c, 0));
    return o;
}

// void CloseAudioOut(AudioOut *)
static void ov_close(Cpu *c) {
    plat_mutex_lock(&lock);
    Out *o = need(c, "CloseAudioOut");
    uint64_t guest = o->guest;
    SDL_AudioStream *s = o->stream;
    memset(o, 0, sizeof *o);
    ST32(guest + 0x0, 0u);
    ST32(guest + 0xc, STATE_STOPPED);
    plat_mutex_unlock(&lock);
    if (s) {
        int away = kern_core_away();
        SDL_DestroyAudioStream(s);
        kern_core_back(&away);
    }
}

// Out of focus (ov_system.c oe_set_focus): the device stops pulling every started stream, so the queued sound holds
// and no buffer is released until the focus returns, as on a suspended console. Polling callers without a SystemEvent
// (Wwise CAkSinkSwitch and XCX's movie audio player) park in GetReleasedAudioOutBuffer via oe_wait_focus() (which
// releases their virtual core while waiting) so they neither trip hardware-hang watchdogs nor starve the render thread.
void audio_out_suspend(int on) {
    plat_mutex_lock(&lock);
    if (on != suspended) {
        if (on) {
            for (int i = 0; i < OUT_MAX; i++) {
                Out *o = &outs[i];
                if (!o->guest || o->state != STATE_STARTED) continue;
                if (o->stream) SDL_PauseAudioStreamDevice(o->stream);
                else o->consumed_at_stop = consumed(o);
            }
            suspended = 1;
        } else {
            suspended = 0;
            uint64_t t = now_ns();
            for (int i = 0; i < OUT_MAX; i++) {
                Out *o = &outs[i];
                if (!o->guest || o->state != STATE_STARTED) continue;
                if (o->stream) SDL_ResumeAudioStreamDevice(o->stream);
                else o->start_ns = t;
            }
        }
    }
    plat_mutex_unlock(&lock);
}

// Result StartAudioOut(AudioOut *)
static void ov_start(Cpu *c) {
    plat_mutex_lock(&lock);
    Out *o = need(c, "StartAudioOut");
    if (o->state != STATE_STARTED) {
        o->state = STATE_STARTED;
        o->start_ns = now_ns();
        ST32(o->guest + 0xc, STATE_STARTED);
        if (o->stream && !suspended) SDL_ResumeAudioStreamDevice(o->stream);
    }
    plat_mutex_unlock(&lock);
    ret_x(c, 0);
}

// void StopAudioOut(AudioOut *)
static void ov_stop(Cpu *c) {
    plat_mutex_lock(&lock);
    Out *o = need(c, "StopAudioOut");
    if (o->state == STATE_STARTED) {
        o->consumed_at_stop = consumed(o);
        o->state = STATE_STOPPED;
        ST32(o->guest + 0xc, STATE_STOPPED);
        if (o->stream) SDL_PauseAudioStreamDevice(o->stream);
    }
    plat_mutex_unlock(&lock);
}

// XCX_VOLUME (0..100, the player's volume, see audio_mixer.c host_volume) applies to this output too, so a muted game
// is silent here as through the renderer. Parsed again when cfg_version changes. Called with `lock` held.
static float player_volume(void) {
    static float v = 1.0f;
    static unsigned seen = ~0u;
    unsigned ver = cfg_version();
    if (ver == seen) return v;
    seen = ver;
    double pct = cfg_double("XCX_VOLUME");
    v = (float)((pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100);
    return v;
}

// XCX_TRACE=audio: every 5 s of appended sound, the RMS of each channel as the game wrote it (before the volume, so a
// muted test run still shows which speakers carry sound: at 5.1, FL FR C LFE RL RR). Called with `lock` held.
static void level_note(Out *o, const int16_t *pcm, uint64_t frames) {
    unsigned n = o->channels;
    for (uint64_t k = 0; k < frames; k++)
        for (unsigned ch = 0; ch < n; ch++) {
            double x = pcm[k * n + ch] / 32768.0;
            o->level[ch] += x * x;
        }
    o->level_frames += frames;
    if (o->level_frames < 5u * RATE) return;
    char line[160];
    int at = 0;
    for (unsigned ch = 0; ch < n && at < (int)sizeof line; ch++)
        at += snprintf(line + at, sizeof line - (size_t)at, " %.4f", sqrt(o->level[ch] / (double)o->level_frames));
    rt_log("audout: %#llx rms per channel over 5 s (%s):%s", (unsigned long long)o->guest,
           n == 6 ? "FL FR C LFE RL RR" : n == 2 ? "L R" : "mono", line);
    memset(o->level, 0, sizeof o->level);
    o->level_frames = 0;
}

// bool AppendAudioOutBuffer(AudioOut *, AudioOutBuffer *)
static void ov_append(Cpu *c) {
    uint64_t buf = arg_x(c, 1);
    if (!buf) rt_fatal("nn::audio::AppendAudioOutBuffer: null buffer");
    const void *data = (const void *)(uintptr_t)LD64(buf + 8);
    uint64_t size = LD64(buf + 0x18);
    plat_mutex_lock(&lock);
    Out *o = need(c, "AppendAudioOutBuffer");
    uint64_t notify = setting_check();
    int ok = o->nq < QUEUE_MAX;
    if (ok) {
        size -= size % frame_bytes(o);
        if (o->stream && size) {
            SDL_SetAudioStreamGain(o->stream, o->volume * player_volume());
            SDL_PutAudioStreamData(o->stream, data, (int)size);
        }
        if ((rt_trace & RT_TRACE_AUDIO) && size) level_note(o, data, size / frame_bytes(o));
        o->appended += size;
        o->q[o->nq++] = (Queued){buf, o->appended};
    }
    plat_mutex_unlock(&lock);
    if (notify) kern_signal_system_event(notify);
    ret_x(c, (uint64_t)ok);
}

// Pop the oldest buffer if the device has finished it. Under exclusive `lock`.
static uint64_t pop_released(Out *o) {
    if (!o->nq || consumed(o) < o->q[0].end) return 0;
    uint64_t buf = o->q[0].buf;
    memmove(o->q, o->q + 1, (size_t)--o->nq * sizeof *o->q);
    return buf;
}

// AudioOutBuffer *GetReleasedAudioOutBuffer(AudioOut *): the oldest buffer the device has finished, else NULL
static void ov_released(Cpu *c) {
    uint64_t guest = arg_x(c, 0);
    plat_mutex_lock(&lock);
    Out *o = need(c, "GetReleasedAudioOutBuffer");
    uint64_t buf = pop_released(o);
    int wait = !buf && suspended && o->state == STATE_STARTED && o->nq > 0 && !o->event;
    plat_mutex_unlock(&lock);
    if (wait) {
        oe_wait_focus();
        plat_mutex_lock(&lock);
        o = find(guest);
        if (o) buf = pop_released(o);
        plat_mutex_unlock(&lock);
    }
    ret_x(c, buf);
}

// bool ContainsAudioOutBuffer(const AudioOut *, const AudioOutBuffer *)
static void ov_contains(Cpu *c) {
    int found = 0;
    plat_mutex_lock_shared(&lock);
    Out *o = need(c, "ContainsAudioOutBuffer");
    for (int i = 0; i < o->nq && !found; i++) found = o->q[i].buf == arg_x(c, 1);
    plat_mutex_unlock_shared(&lock);
    ret_x(c, (uint64_t)found);
}

// bool FlushAudioOutBuffers(AudioOut *): drops the data not played yet; the buffers are released at once
static void ov_flush(Cpu *c) {
    plat_mutex_lock(&lock);
    Out *o = need(c, "FlushAudioOutBuffers");
    if (o->stream) SDL_ClearAudioStream(o->stream);
    o->consumed_at_stop = o->appended;
    o->start_ns = now_ns();
    for (int i = 0; i < o->nq; i++) o->q[i].end = 0;
    plat_mutex_unlock(&lock);
    ret_x(c, 1);
}

static void ov_state(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    uint32_t s = need(c, "GetAudioOutState")->state;
    plat_mutex_unlock_shared(&lock);
    ret_x(c, s);
}
static void ov_channels(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    uint32_t n = need(c, "GetAudioOutChannelCount")->channels;
    plat_mutex_unlock_shared(&lock);
    ret_x(c, n);
}
static void ov_rate(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    need(c, "GetAudioOutSampleRate");
    plat_mutex_unlock_shared(&lock);
    ret_x(c, RATE);
}
static void ov_format(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    need(c, "GetAudioOutSampleFormat");
    plat_mutex_unlock_shared(&lock);
    ret_x(c, FMT_PCM16);
}
static void ov_buffer_count(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    int n = need(c, "GetAudioOutBufferCount")->nq;
    plat_mutex_unlock_shared(&lock);
    ret_x(c, (uint64_t)n);
}
static void ov_played(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    Out *o = need(c, "GetAudioOutPlayedSampleCount");
    uint64_t n = consumed(o) / frame_bytes(o);
    plat_mutex_unlock_shared(&lock);
    ret_x(c, n);
}
static void ov_get_volume(Cpu *c) {
    plat_mutex_lock_shared(&lock);
    float v = need(c, "GetAudioOutVolume")->volume;
    plat_mutex_unlock_shared(&lock);
    ret_s(c, v);
}
static void ov_set_volume(Cpu *c) {
    plat_mutex_lock(&lock);
    need(c, "SetAudioOutVolume")->volume = arg_s(c, 0);
    plat_mutex_unlock(&lock);
}

// ---- the output device as the game sees it: one TV output, stereo or 5.1
// (audio_out_device_channels)
#define DEVICE_NAME "AudioTvOutput"
// Result GetActiveAudioDeviceName(AudioDeviceName *out): 256 bytes
static void ov_device_name(Cpu *c) {
    char *out = arg_p(c, 0);
    if (out) memset(out, 0, 256), memcpy(out, DEVICE_NAME, sizeof DEVICE_NAME);
    ret_x(c, 0);
}
// XCX_SPEAKER_SETUP (the Sound tab's Speaker setup): the channel count the output device reports. stereo gives 2; 5.1
// gives 6; auto gives 6 when the default playback device has at least six channels (a 5.1 or 7.1 speaker setup; SDL
// places 5.1 on 7.1) and 2 otherwise; any other value gives 2, with a log line. The game asks for it before it opens its
// AudioOut and then mixes for that many channels (FL FR C LFE RL RR, SDL's 5.1 order). The renderer's IAudioDevice
// (audio_mixer.c) reports the same count. Called with `lock` held.
static int decide_channels(void) {
    const char *want = cfg_value("XCX_SPEAKER_SETUP");
    if (!strcmp(want, "5.1")) return 6;
    if (!strcmp(want, "auto")) {
        if (sdl_ready < 0) sdl_ready = SDL_InitSubSystem(SDL_INIT_AUDIO) ? 1 : 0;
        SDL_AudioSpec dev = {0};
        if (sdl_ready && SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &dev, NULL)) {
            static int told_channels;
            if (dev.channels != told_channels)
                rt_log("audout: speaker_setup auto: the default device has %d channels, so %s", dev.channels,
                       dev.channels >= 6 ? "5.1" : "stereo");
            told_channels = dev.channels;
            return dev.channels >= 6 ? 6 : 2;
        }
        static int told;
        if (!told++) rt_log("audout: speaker_setup auto: no default device format (%s), so stereo", SDL_GetError());
        return 2;
    }
    static char told_value[32];
    if (strcmp(want, "stereo") && strncmp(told_value, want, sizeof told_value - 1)) {
        snprintf(told_value, sizeof told_value, "%s", want);
        rt_log("audout: speaker_setup=%s is not stereo, 5.1 or auto: stereo", want);
    }
    return 2;
}

// The count as last reported. SDL opens a physical device with the channel count of the first stream on it and keeps
// it while any stream stays open, and SDL_GetAudioDeviceFormat then reports that count rather than the device's own
// (SDL_audio.c OpenPhysicalAudioDevice). So a stream opened at 6 channels next to a stereo one is mixed down to two
// (only the front speakers play), and auto, asked while a stream is open, sees the count the stream opened with.
//
// So a change of the setting while the game runs (cfg_version, then the setting's own value) does not decide the count
// at once. It starts a new device generation and fires the device notification the game took
// (AcquireAudioDeviceNotificationForOutput), as a console does when it is docked or undocked. The game then asks the
// count again: every stream from an older generation is closed first (retire_streams), the device closes with the last
// of them, and the count is decided with nothing open. The game then opens its AudioOut again with that count, and the
// device opens again with it. Settled under `lock`; returns the event to signal after the unlock, or 0.
static int reported;
static unsigned reported_ver = ~0u;
static char reported_setting[32];
static int count_stale = 1;   // the count is decided again at the next ask (set at start-up and by a change)
static uint64_t notify_ev;    // the game's device notification event, 0 until it takes one
static uint64_t settle_channels(void) {
    unsigned ver = cfg_version();
    if (ver == reported_ver) return 0;
    reported_ver = ver;
    const char *want = cfg_value("XCX_SPEAKER_SETUP");
    if (!strncmp(want, reported_setting, sizeof reported_setting - 1)) return 0;
    snprintf(reported_setting, sizeof reported_setting, "%s", want);
    // Before the first count, or before the game took the notification, nothing would open again: decide at the next
    // ask, as at start-up.
    count_stale = 1;
    if (!reported || !notify_ev) return 0;
    device_gen++;
    return notify_ev;
}

// Closes the SDL stream of every AudioOut from an older device generation, so the device closes with the last of them.
// Their buffers count as consumed from here: the game is about to open its AudioOut again and drops them. Takes `lock`
// itself; the streams are destroyed after the unlock (as in ov_close).
static void retire_streams(void) {
    SDL_AudioStream *stale[OUT_MAX];
    uint64_t wake[OUT_MAX];
    int nstale = 0, nwake = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < OUT_MAX; i++) {
        Out *x = &outs[i];
        if (!x->guest || !x->stream || x->gen == device_gen) continue;
        SDL_SetAudioStreamGetCallback(x->stream, NULL, NULL);
        stale[nstale++] = x->stream;
        x->stream = NULL;
        x->retired = 1;
        x->consumed_at_stop = x->appended, x->start_ns = now_ns();
        // Its device pull no longer runs, so a game thread waiting on its buffer event is woken here: every queued
        // buffer is released now.
        if (x->event && x->nq) wake[nwake++] = x->event;
    }
    plat_mutex_unlock(&lock);
    for (int i = 0; i < nstale; i++) SDL_DestroyAudioStream(stale[i]);
    for (int i = 0; i < nwake; i++) kern_signal_system_event(wake[i]);
}

// When a change leaves the count as it was (5.1 to auto on a 5.1 device, say), the game keeps the AudioOut it has and
// opens none: each stream retire_streams closed is opened again for its AudioOut, with the same channel count, and the
// AudioOut joins the current generation. Without this the game's sound stops until a change of count. Under `lock`.
static void revive_streams(void) {
    for (int i = 0; i < OUT_MAX; i++) {
        Out *x = &outs[i];
        if (!x->guest || !x->retired || x->stream) continue;
        x->retired = 0;
        x->gen = decided_gen;
        if (!sdl_ready) continue;
        SDL_AudioSpec spec = {SDL_AUDIO_S16LE, (int)x->channels, RATE};
        x->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (!x->stream) continue;
        // The retired buffers already count as consumed (retire_streams), so the stream starts empty at `appended`: the
        // sound appended between the retire and here (the time it takes to close the device and decide) is not played.
        SDL_SetAudioStreamGetCallback(x->stream, device_pull, x);
        SDL_SetAudioStreamGain(x->stream, x->volume * player_volume());
        if (x->state == STATE_STARTED && !suspended) SDL_ResumeAudioStreamDevice(x->stream);
        SDL_AudioSpec dev = {0};
        if (!SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(x->stream), &dev, NULL)) dev.channels = 0;
        rt_log("audout: opened %#llx again, %u channels: the speaker setup changed but the count did not (the device "
               "runs %d channels)", (unsigned long long)x->guest, x->channels, dev.channels);
    }
}

int audio_out_device_channels(void) {
    plat_mutex_lock(&lock);
    uint64_t ev = settle_channels();
    int decide = count_stale;
    plat_mutex_unlock(&lock);
    if (ev) kern_signal_system_event(ev);
    if (decide) {
        retire_streams();
        plat_mutex_lock(&lock);
        // Another caller (audio_mixer.c's device count) may have decided meanwhile: deciding again would see its count
        // as the old one and reopen a stream it retired at the old channel count.
        if (!count_stale) {
            int n = reported;
            plat_mutex_unlock(&lock);
            return n;
        }
        int n = decide_channels();
        decided_gen = device_gen;
        count_stale = 0;
        if (n != reported) rt_log("audout: the output device reports %d channels to the game", n);
        else revive_streams();
        reported = n;
        plat_mutex_unlock(&lock);
    }
    plat_mutex_lock(&lock);
    int n = reported;
    plat_mutex_unlock(&lock);
    return n;
}
// From ov_append, the game's audio thread, with `lock` held, a few hundred times a second: a cheap check that picks up
// a settings change. Returns the event to signal after the unlock, or 0.
static uint64_t setting_check(void) {
    return reported && cfg_version() != reported_ver ? settle_channels() : 0;
}
// int GetActiveAudioDeviceChannelCountForOutput()
static void ov_device_channels(Cpu *c) { ret_x(c, (uint64_t)audio_out_device_channels()); }
// Result AcquireAudioDeviceNotificationForOutput(os::SystemEvent *): fired when the speaker setup changes (settle_channels)
static void ov_device_notification(Cpu *c) {
    uint64_t ev = arg_x(c, 0);   // before the bind: its guest calls overwrite the argument registers
    kern_bind_system_event(c, ev, 1);
    plat_mutex_lock(&lock);
    notify_ev = ev;
    plat_mutex_unlock(&lock);
    ret_x(c, 0);
}

HOST_OVERRIDE("_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutERKNS0_17AudioOutParameterE", ov_open_default);
HOST_OVERRIDE("_ZN2nn5audio19OpenDefaultAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventERKNS0_17AudioOutParameterE",
              ov_open_default_event);
HOST_OVERRIDE("_ZN2nn5audio12OpenAudioOutEPNS0_8AudioOutEPKcRKNS0_17AudioOutParameterE", ov_open_named);
HOST_OVERRIDE("_ZN2nn5audio12OpenAudioOutEPNS0_8AudioOutEPNS_2os11SystemEventEPKcRKNS0_17AudioOutParameterE",
              ov_open_named_event);
HOST_OVERRIDE("_ZN2nn5audio13CloseAudioOutEPNS0_8AudioOutE", ov_close);
HOST_OVERRIDE("_ZN2nn5audio13StartAudioOutEPNS0_8AudioOutE", ov_start);
HOST_OVERRIDE("_ZN2nn5audio12StopAudioOutEPNS0_8AudioOutE", ov_stop);
HOST_OVERRIDE("_ZN2nn5audio20AppendAudioOutBufferEPNS0_8AudioOutEPNS0_14AudioOutBufferE", ov_append);
HOST_OVERRIDE("_ZN2nn5audio25GetReleasedAudioOutBufferEPNS0_8AudioOutE", ov_released);
HOST_OVERRIDE("_ZN2nn5audio22ContainsAudioOutBufferEPKNS0_8AudioOutEPKNS0_14AudioOutBufferE", ov_contains);
HOST_OVERRIDE("_ZN2nn5audio20FlushAudioOutBuffersEPNS0_8AudioOutE", ov_flush);
HOST_OVERRIDE("_ZN2nn5audio16GetAudioOutStateEPKNS0_8AudioOutE", ov_state);
HOST_OVERRIDE("_ZN2nn5audio23GetAudioOutChannelCountEPKNS0_8AudioOutE", ov_channels);
HOST_OVERRIDE("_ZN2nn5audio21GetAudioOutSampleRateEPKNS0_8AudioOutE", ov_rate);
HOST_OVERRIDE("_ZN2nn5audio23GetAudioOutSampleFormatEPKNS0_8AudioOutE", ov_format);
HOST_OVERRIDE("_ZN2nn5audio22GetAudioOutBufferCountEPKNS0_8AudioOutE", ov_buffer_count);
HOST_OVERRIDE("_ZN2nn5audio28GetAudioOutPlayedSampleCountEPKNS0_8AudioOutE", ov_played);
HOST_OVERRIDE("_ZN2nn5audio17GetAudioOutVolumeEPKNS0_8AudioOutE", ov_get_volume);
HOST_OVERRIDE("_ZN2nn5audio17SetAudioOutVolumeEPNS0_8AudioOutEf", ov_set_volume);
HOST_OVERRIDE("_ZN2nn5audio24GetActiveAudioDeviceNameEPNS0_15AudioDeviceNameE", ov_device_name);
HOST_OVERRIDE("_ZN2nn5audio30GetActiveAudioOutputDeviceNameEPNS0_15AudioDeviceNameE", ov_device_name);
HOST_OVERRIDE("_ZN2nn5audio41GetActiveAudioDeviceChannelCountForOutputEv", ov_device_channels);
HOST_OVERRIDE("_ZN2nn5audio39AcquireAudioDeviceNotificationForOutputEPNS_2os11SystemEventE", ov_device_notification);
