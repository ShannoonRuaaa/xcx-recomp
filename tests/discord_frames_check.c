// In-memory IPC checks of the production Discord reader and presence thread. No Discord client is contacted.
// Adapted from TotK Recomp's
// tests/discord_frames_check.c (https://github.com/valentderah/totk-pc-recomp @
// a08476d1d70f9b88148bf60b630d14201d849fcb, MIT, Copyright (c) 2026 Valiantsin Dzerakh), for XCX's non-blocking
// plat_ipc_read (int64_t, what is there now) and a clock that only moves when the reader sleeps. Built and run by
// tests/discord_frames_check.py.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include "discord_rpc.c"

struct PlatIpc {
    uint8_t input[4096], output[4096];
    size_t input_n, read_at, output_n, chunk;
    int closed, write_fail, read_calls;
};

static uint64_t clock_ms;
uint64_t plat_now_ns(void) { return clock_ms * 1000000ull; }   // platform.h: plat_now_ms is this / 1e6
// Drive the production loop through off, on, off. Stop after the first poll with presence disabled again.
static jmp_buf done;
static int tick, running, connects;
static PlatIpc client;
const char rt_game_name[] = "2.0.0", rt_port_version[] = "0.3.7+test";
uint64_t plat_process_uptime_ns(void) { return 1000000000ull; }
uint64_t plat_unix_time_ns(void) { return 2000000000ull; }
uint32_t plat_process_id(void) { return 7; }
unsigned cfg_version(void) { return tick + 1; }
int cfg_bool(const char *name) { return !strcmp(name, "XCX_DISCORD_RPC") && tick == 1; }
PlatIpc *plat_ipc_connect(const char *name) { (void)name; connects++; return &client; }
void plat_ipc_close(PlatIpc *p) { p->closed = 1; }
int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    (void)fn; (void)arg; (void)name; (void)stack;
    return 0;
}
void plat_sleep_ms(uint32_t ms) {
    clock_ms += ms;
    if (running && ms == 500 && ++tick == 3) longjmp(done, 1);
}

int64_t plat_ipc_read(PlatIpc *p, void *out, size_t n) {
    p->read_calls++;
    if (p->closed) return -1;
    size_t available = p->input_n - p->read_at;
    if (!available) return 0;
    size_t take = available < n ? available : n;
    if (p->chunk && take > p->chunk) take = p->chunk;
    memcpy(out, p->input + p->read_at, take);
    p->read_at += take;
    return (int64_t)take;
}

int plat_ipc_write(PlatIpc *p, const void *data, size_t n) {
    if (p->write_fail || n > sizeof p->output - p->output_n) return 0;
    memcpy(p->output + p->output_n, data, n);
    p->output_n += n;
    return 1;
}

// The settings stubs: cfg_value returns the set value, or the row's default when nothing is set (the same pointer,
// as cfg.c does); cfg_meta carries the default.
static const char *cfg_set_value, *cfg_def_value = "";
const char *cfg_value(const char *name) { return cfg_set_value ? cfg_set_value : cfg_meta(name)->def; }
const CfgMeta *cfg_meta(const char *name) {
    static CfgMeta m;
    if (running) {
#define CFG_ROW(key, section, fallback, values, live) if (!strcmp(name, "XCX_" key)) { m.def = fallback; return &m; }
#define CFG_CREDIT(...)
#include "cfg_rows/discord.inc"
#undef CFG_CREDIT
#undef CFG_ROW
    }
    m.key = name;
    m.def = cfg_def_value;
    return &m;
}
static int log_calls;
void rt_log(const char *fmt, ...) { (void)fmt; log_calls++; }

static int checks, failures;
#define CHECK(condition, name) do { \
    checks++; \
    if (!(condition)) { failures++; printf("FAIL Discord frames: %s\n", name); } \
} while (0)

static void append_frame(PlatIpc *p, uint32_t op, const char *payload) {
    size_t n = strlen(payload);
    if (n + 8 > sizeof p->input - p->input_n) {
        fprintf(stderr, "Discord fixture input overflow\n");
        return;
    }
    le32(p->input + p->input_n, op);
    le32(p->input + p->input_n + 4, (uint32_t)n);
    memcpy(p->input + p->input_n + 8, payload, n);
    p->input_n += 8 + n;
}

static void check_fragmented_payload(void) {
    PlatIpc p = {.chunk = 2};
    append_frame(&p, OP_FRAME, "abcdef");
    char out[32]; memset(out, '!', sizeof out);
    uint32_t op = 0;
    int result = read_one_frame(&p, &op, out, sizeof out, 100);
    CHECK(result == 1 && op == OP_FRAME && !memcmp(out, "abcdef\0", 7) && p.read_at == p.input_n,
          "fragmented header and payload retain every byte");
}

static void check_fragmented_ping(void) {
    PlatIpc p = {.chunk = 2};
    append_frame(&p, OP_PING, "abcdef");
    append_frame(&p, OP_FRAME, "next");
    char out[32]; memset(out, '!', sizeof out);
    uint32_t op = 0;
    int result = read_frame(&p, &op, out, sizeof out, 100);
    uint8_t expected[14];
    le32(expected, OP_PONG); le32(expected + 4, 6); memcpy(expected + 8, "abcdef", 6);
    CHECK(p.output_n == sizeof expected && !memcmp(p.output, expected, sizeof expected),
          "fragmented Ping is echoed with its exact payload and length");
    CHECK(result == 1 && op == OP_FRAME && !memcmp(out, "next\0", 5) && p.read_at == p.input_n,
          "the Ready frame following a fragmented Ping stays intact");
}

static void check_oversized_frame(void) {
    PlatIpc p = {0};
    append_frame(&p, OP_FRAME, "abcdefghijkl");
    append_frame(&p, OP_FRAME, "next");
    char out[5]; memset(out, '!', sizeof out);
    uint32_t op = 0;
    int result = read_one_frame(&p, &op, out, sizeof out, 100);
    CHECK(result == 1 && op == OP_FRAME && !memcmp(out, "abcd\0", 5),
          "an oversized frame retains the first cap-1 bytes");
    result = read_one_frame(&p, &op, out, sizeof out, 100);
    CHECK(result == 1 && op == OP_FRAME && !memcmp(out, "next\0", 5) && p.read_at == p.input_n,
          "the discarded oversized suffix is drained before the next frame");
}

static void check_deadlines(void) {
    char out[32]; memset(out, '!', sizeof out);
    uint32_t op = 0;
    clock_ms = 0;
    PlatIpc header = {0};   // nothing arrives: the header deadline passes, polling every 5 ms
    int result = read_one_frame(&header, &op, out, sizeof out, 100);
    CHECK(result == 0 && clock_ms == 100, "an empty header times out as 0 after the deadline");
    clock_ms = 0;
    PlatIpc payload = {0};
    append_frame(&payload, OP_FRAME, "abcdef");
    payload.input_n = 8;   // the header arrived; the peer has not supplied the payload yet
    result = read_one_frame(&payload, &op, out, sizeof out, 100);
    CHECK(result == -1 && clock_ms == 100, "a header without its payload times out as -1");
    clock_ms = 0;
    PlatIpc partial_head = {0};
    append_frame(&partial_head, OP_FRAME, "abcdef");
    partial_head.input_n = 3;
    result = read_one_frame(&partial_head, &op, out, sizeof out, 100);
    CHECK(result == -1, "a partial header times out as -1");
    clock_ms = 0;
    PlatIpc partial_body = {0};
    append_frame(&partial_body, OP_FRAME, "abcdef");
    partial_body.input_n = 10;
    result = read_one_frame(&partial_body, &op, out, sizeof out, 100);
    CHECK(result == -1, "a partial payload times out as -1");
}

static void check_other_outcomes(void) {
    char out[32]; memset(out, '!', sizeof out);
    uint32_t op = 0;
    PlatIpc empty = {0};
    CHECK(read_one_frame(&empty, &op, out, sizeof out, 0) == 0, "no bytes before deadline returns timeout");
    PlatIpc closed = {.closed = 1};
    CHECK(read_one_frame(&closed, &op, out, sizeof out, 100) == -1, "closed IPC returns failure");
    PlatIpc close_frame = {0};
    append_frame(&close_frame, OP_CLOSE, "gone");
    CHECK(read_frame(&close_frame, &op, out, sizeof out, 100) == -1, "Close frame ends the connection");
    PlatIpc failed_write = {.write_fail = 1};
    append_frame(&failed_write, OP_PING, "ping");
    CHECK(read_frame(&failed_write, &op, out, sizeof out, 100) == -1, "failed Pong write ends the connection");
    PlatIpc no_payload = {0};
    append_frame(&no_payload, OP_FRAME, "");
    out[0] = '!';
    CHECK(read_one_frame(&no_payload, &op, out, sizeof out, 100) == 1 && op == OP_FRAME && !out[0],
          "empty frame payload is terminated");
}

static void check_read_setting(void) {
    char out[64];
    cfg_set_value = "12345678901234567890";
    cfg_def_value = "";
    log_calls = 0;
    CHECK(read_setting("XCX_DISCORD_APP_ID", out, sizeof out, valid_app_id) && !strcmp(out, "12345678901234567890")
          && !log_calls, "a set app id is used as is");
    cfg_set_value = "12x";   // not digits: no usable default either
    CHECK(!read_setting("XCX_DISCORD_APP_ID", out, sizeof out, valid_app_id) && !out[0] && log_calls == 1,
          "a set value that does not fit is refused and logged");
    cfg_set_value = NULL;   // unset: the default pointer, not a player mistake
    log_calls = 0;
    CHECK(!read_setting("XCX_DISCORD_APP_ID", out, sizeof out, valid_app_id) && !out[0] && !log_calls,
          "an unset app id is quietly not configured");
    cfg_set_value = "12x";
    cfg_def_value = "999";
    log_calls = 0;
    CHECK(read_setting("XCX_DISCORD_APP_ID", out, sizeof out, valid_app_id) && !strcmp(out, "999") && log_calls == 1,
          "a bad set value falls back to a usable default");
    cfg_set_value = "totk_512x512";
    cfg_def_value = "";
    CHECK(read_setting("XCX_DISCORD_IMAGE", out, sizeof out, valid_image_key) && !strcmp(out, "totk_512x512"),
          "an asset key with letters, digits and underscore is used");
    cfg_set_value = "bad key!";
    CHECK(!read_setting("XCX_DISCORD_IMAGE", out, sizeof out, valid_image_key) && !out[0],
          "an asset key with spaces or punctuation is refused");
}

static void check_replies(void) {
    PlatIpc p = {.chunk = 3};
    append_frame(&p, OP_FRAME, "{\"cmd\":\"DISPATCH\",\"evt\":\"ERROR\"}");
    append_frame(&p, OP_FRAME, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{\"v\":1}}");
    append_frame(&p, OP_FRAME, "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"7\",\"evt\":\"ERROR\"}");
    append_frame(&p, OP_FRAME, "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"6\"}");
    append_frame(&p, OP_FRAME, "{\"evt\":null,\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"7\"}");
    CHECK(!read_reply(&p, NULL), "a rejected handshake is not Ready");
    CHECK(read_reply(&p, NULL), "Ready with nested data");
    CHECK(!read_reply(&p, "7"), "a command error does not confirm the activity");
    CHECK(!read_reply(&p, "7"), "a stale reply does not confirm the activity");
    CHECK(read_reply(&p, "7"), "the matching reply confirms the activity");
    CHECK(!read_reply(&p, "8"), "silence does not confirm the activity");
}

static void check_presence(void) {
    cfg_set_value = NULL;
    running = 1;
    CHECK(!strcmp(cfg_value("XCX_DISCORD_RPC"), "0"), "presence is opt-in");
    append_frame(&client, OP_FRAME, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
    append_frame(&client, OP_FRAME, "{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"1\"}");
    if (!setjmp(done)) discord_main(NULL);
    running = 0;
    CHECK(connects == 1 && client.read_at == client.input_n, "one handshake and one acknowledged activity");
    const char hello[] = "{\"v\":1,\"client_id\":\"1587154868681056318\"}";
    CHECK(!memcmp(client.output + 8, hello, strlen(hello)), "uses the project application");
    client.output[sizeof client.output - 1] = 0;
    CHECK(strstr((char *)client.output + 16 + strlen(hello), "\"large_image\":\"logo\""), "uses the logo");
    CHECK(client.closed, "turning presence off closes the pipe on the next poll");
}

int main(void) {
    check_presence();
    check_replies();
    check_fragmented_payload();
    check_fragmented_ping();
    check_oversized_frame();
    check_deadlines();
    check_other_outcomes();
    check_read_setting();
    printf("Discord frame reader: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
