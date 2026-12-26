// The SDL3 back end of the window (gfx_wsys.h), for hosts without Win32: the window on a thread of its own that also
// runs SDL's event loop, F11 fullscreen, the settings XCX_WINDOW_SIZE and XCX_FULLSCREEN (window, borderless over the
// display, or exclusive fullscreen at the desktop's mode), the display's refresh rate, focus, the Vulkan surface. The
// swapchain and the present are gfx_present.c's. Keyboard and mouse events go to input_sdl.c and to the menu
// (ui/menu_sdl.cpp).
//
// SDL wants its video calls on the thread that initialised video, so this thread does them all: the others hand it
// work through run_on_window (a user event and a wait) or post a user event; the clipboard waits a short while only
// (plat_clipboard_get and plat_clipboard_set below). Video is initialised before the window
// exists: the Vulkan instance asks for SDL's surface extensions first (gfx_window_vk_extensions), the window comes with
// gfx_window_start (wsys_open).
//
// XCX_WINDOW_SIZE is in pixels. On a display that scales windows (Wayland, HiDPI) the window asks for its pixels in
// the display's units (SDL_GetWindowDisplayScale), and SDL reports mouse positions in those units: input_sdl.c and the
// menu scale them back (gfx_window_sdl_density).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "cfg.h"
#include "gfx.h"
#include "gfx_wsys.h"
#include "input.h"
#include "input_sdl.h"
#include "ui/menu.h"
#include "vk.h"
#include "platform/platform.h"

static SDL_Window *g_win;
static uint32_t g_ev_base;               // SDL_RegisterEvents: the user events below
enum { EV_RUN, EV_SETTINGS, EV_CLOSE, EV_CLIP, EV_COUNT };
static PlatEvent g_video_ready;          // manual-reset: SDL video is up (or failed)
static int g_video_ok;
static PlatOnce g_thread_once = PLAT_ONCE_INIT;
static uint32_t g_window_tid;            // the window thread, which runs the video calls
static volatile int32_t g_density_milli = 1000;   // pixels per window unit, x1000

// ---- work on the window thread
typedef struct {
    void (*fn)(void *arg);
    void *arg;
    PlatEvent done;
} RunReq;

static void run_on_window(void (*fn)(void *arg), void *arg) {
    if (plat_thread_id() == g_window_tid) {
        fn(arg);
        return;
    }
    RunReq r = {fn, arg};
    plat_event_init(&r.done, 1, 0);
    SDL_Event e = {.user = {.type = g_ev_base + EV_RUN, .data1 = &r}};
    if (!SDL_PushEvent(&e)) rt_fatal("gfx: cannot reach the window thread (%s)", SDL_GetError());
    plat_event_wait(&r.done);
}

// ---- the system clipboard (platform.h): a request the window thread runs and the caller waits for at most CLIP_WAIT_NS.
// SDL's own read can wait for the program that holds the text, which stalls this thread's events too; the caller gets
// "nothing" after the wait instead of hanging with it. The request is on the heap and shared: whoever lets go of it
// last frees it, so a caller that gave up leaves nothing behind for the window thread to trip over.
#define CLIP_WAIT_NS 250000000ull
typedef struct {
    int set;               // 1 put text, 0 read it
    int refs;              // the caller's and the window thread's
    PlatEvent done;
    char *text;            // set: a copy of the text; get: what was read, cut at cap - 1 bytes (window thread writes)
    size_t cap;            // get: the caller's buffer size
    int ok;                // window thread: the call worked
} ClipReq;

static void clip_release(ClipReq *r) {
    if (__atomic_sub_fetch(&r->refs, 1, __ATOMIC_ACQ_REL)) return;
    free(r->text);
    free(r);
}

// Window thread.
static void clip_run(ClipReq *r) {
    if (r->set) {
        r->ok = SDL_SetClipboardText(r->text);
    } else {
        char *s = SDL_GetClipboardText();   // "" when there is no text
        size_t n = s ? strlen(s) : 0;
        if (n > r->cap - 1) n = r->cap - 1;
        r->text = s ? malloc(n + 1) : NULL;
        if (r->text) memcpy(r->text, s, n), r->text[n] = 0, r->ok = 1;
        SDL_free(s);
    }
    plat_event_set(&r->done);
    clip_release(r);
}

// Lets the window thread run r and waits; 1 when it ran in time and worked, with its result in r. The caller keeps its
// own reference and lets go of it after reading the result.
static int clip_call(ClipReq *r) {
    int in_time = 0;
    if (!g_win) return 0;   // no window yet, no clipboard (a window's thread runs SDL's event loop)
    if (plat_thread_id() == g_window_tid) {
        r->refs++;
        clip_run(r);
        in_time = r->ok;
    } else {
        SDL_Event e = {.user = {.type = g_ev_base + EV_CLIP, .data1 = r}};
        r->refs++;
        if (SDL_PushEvent(&e)) in_time = plat_event_wait_ns(&r->done, CLIP_WAIT_NS);
        else clip_release(r);
    }
    return in_time && r->ok;
}

static ClipReq *clip_new(int set, size_t cap) {
    ClipReq *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->set = set, r->cap = cap, r->refs = 1;
    plat_event_init(&r->done, 1, 0);
    return r;
}

int plat_clipboard_set(const char *utf8) {
    ClipReq *r = clip_new(1, 0);
    if (!r) return 0;
    r->text = strdup(utf8);
    if (!r->text) {
        clip_release(r);
        return 0;
    }
    int ok = clip_call(r);
    clip_release(r);
    return ok;
}

size_t plat_clipboard_get(char *out, size_t cap) {
    if (!cap) return 0;
    out[0] = 0;
    ClipReq *r = clip_new(0, cap);
    if (!r) return 0;
    size_t n = 0;
    if (clip_call(r) && r->text) {
        n = strlen(r->text);
        memcpy(out, r->text, n + 1);
    }
    clip_release(r);
    return n;
}

static void post(int ev) {
    SDL_Event e = {.user = {.type = g_ev_base + (uint32_t)ev}};
    SDL_PushEvent(&e);
}

double gfx_window_sdl_density(void) { return __atomic_load_n(&g_density_milli, __ATOMIC_RELAXED) / 1000.0; }

SDL_Window *gfx_window_sdl(void) { return g_win; }

// ---- settings: size and window mode
static char g_applied_size[32];
static int g_applied_mode;
static volatile int32_t g_mode;            // the GFX_ mode the window is in (the window thread writes)
static int g_last_full = GFX_BORDERLESS;   // window thread: the mode F11 goes to from a window

static void note_applied(void) {
    snprintf(g_applied_size, sizeof g_applied_size, "%s", cfg_value("XCX_WINDOW_SIZE"));
    g_applied_mode = gfx_cfg_window_mode();
}

static int is_fullscreen(void) { return (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN) != 0; }

int gfx_window_mode(void) { return plat_cas32(&g_mode, 0, 0); }

const void *wsys_swapchain_next(void) { return NULL; }   // SDL picks borderless or exclusive itself

// The window's size in its units for w x h pixels.
static void set_pixel_size(int w, int h) {
    float scale = SDL_GetWindowDisplayScale(g_win);
    if (!(scale > 0)) scale = 1;
    SDL_SetWindowSize(g_win, (int)(w / scale + 0.5f), (int)(h / scale + 0.5f));
}

// The fullscreen mode SDL uses for mode: NULL for Borderless (a window over the display), the display's desktop mode
// for Fullscreen (exclusive, without changing the resolution).
static void pick_fullscreen_mode(int mode) {
    const SDL_DisplayMode *dm = mode == GFX_FULLSCREEN ? SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(g_win)) : NULL;
    if (!SDL_SetWindowFullscreenMode(g_win, dm)) rt_log("gfx: SDL_SetWindowFullscreenMode failed (%s)", SDL_GetError());
}

// Window thread: the window takes mode. Between the two full modes SDL switches the fullscreen mode in place.
static void set_mode(int mode) {
    input_cursor_suspend(1);
    if (mode != GFX_WINDOWED) pick_fullscreen_mode(mode);
    SDL_SetWindowFullscreen(g_win, mode != GFX_WINDOWED);
    SDL_SyncWindow(g_win);
    input_cursor_suspend(0);
    if (mode != GFX_WINDOWED) g_last_full = mode;
    if (plat_xchg32(&g_mode, mode) != mode) {
        gfx_window_mark_dirty();
        rt_log("gfx: window mode %s",
               mode == GFX_BORDERLESS ? "borderless" : mode == GFX_FULLSCREEN ? "fullscreen" : "window");
    }
}

// Window thread: the window takes the size and mode of the settings when they changed. A window resized by hand keeps
// its size when another setting changes.
static void apply_settings(void) {
    int size_changed = strcmp(cfg_value("XCX_WINDOW_SIZE"), g_applied_size) != 0, mode = gfx_cfg_window_mode();
    int mode_changed = mode != g_applied_mode;
    note_applied();
    if (size_changed) {
        int w, h;
        gfx_cfg_window_size(&w, &h);
        if (is_fullscreen()) SDL_SetWindowFullscreen(g_win, false);
        set_pixel_size(w, h);
        if (gfx_window_mode() != GFX_WINDOWED && !(mode_changed && mode == GFX_WINDOWED)) SDL_SetWindowFullscreen(g_win, true);
    }
    if (mode_changed && mode != gfx_window_mode()) set_mode(mode);
}

void gfx_window_apply_settings(void) {
    if (g_win) post(EV_SETTINGS);
}

void gfx_window_request_close(void) {
    if (g_win) post(EV_CLOSE);
}

// ---- the display's refresh rate and size
static void refresh_rate_update(void) {
    const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_win));
    double hz = 0;
    if (m && m->refresh_rate_denominator) hz = (double)m->refresh_rate_numerator / m->refresh_rate_denominator;
    else if (m) hz = m->refresh_rate;
    gfx_window_set_refresh(hz);
}

int gfx_window_monitor_size(int *w, int *h) {
    if (!g_win) return 0;
    const SDL_DisplayMode *m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_win));
    if (!m) return 0;
    *w = (int)(m->w * m->pixel_density + 0.5f);
    *h = (int)(m->h * m->pixel_density + 0.5f);
    return 1;
}

static void density_update(void) {
    float d = SDL_GetWindowPixelDensity(g_win);
    __atomic_store_n(&g_density_milli, (int32_t)((d > 0 ? d : 1) * 1000 + 0.5f), __ATOMIC_RELAXED);
}

// ---- the window thread
static void handle(const SDL_Event *e) {
    if (e->type == g_ev_base + EV_RUN) {
        RunReq *r = e->user.data1;
        r->fn(r->arg);
        plat_event_set(&r->done);
        return;
    }
    if (e->type == g_ev_base + EV_CLIP) {
        clip_run(e->user.data1);
        return;
    }
    if (e->type == g_ev_base + EV_SETTINGS) {
        if (g_win) apply_settings();
        return;
    }
    if (e->type == g_ev_base + EV_CLOSE) gfx_window_closed();
    if (!g_win) return;
    input_sdl_event(e);
    menu_sdl_event(e);
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
        // F11: a window goes to the full mode it was last in (Borderless at first), a full mode back to the window
        if (e->key.scancode == SDL_SCANCODE_F11 && !e->key.repeat) {
            set_mode(gfx_window_mode() == GFX_WINDOWED ? g_last_full : GFX_WINDOWED);
            // the menu shows it; the next start keeps it
            cfg_set("XCX_FULLSCREEN", gfx_window_mode_value(gfx_window_mode()));
            cfg_save();
            note_applied();
        }
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        density_update();
        gfx_window_mark_dirty();
        break;
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
        density_update();
        refresh_rate_update();
        gfx_window_mark_dirty();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        gfx_window_focus_changed(e->type == SDL_EVENT_WINDOW_FOCUS_GAINED);
        break;
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        gfx_window_closed();
        break;
    }
}

// The portable SDL lists X11 first. Follow SDL 3.4's SDL_waylandvideo.c Wayland_IsPreferred:
// prefer Wayland only when the compositor can pace the GPU with fifo-v1. Query the registry on a
// separate connection. Loading the client at runtime keeps X11-only builds and installations working.
#ifdef __linux__
struct wl_display;
struct wl_proxy;
struct wl_interface;

typedef struct { uint32_t id; int present; } FifoGlobal;

static void registry_global(void *data, struct wl_proxy *registry, uint32_t id, const char *name, uint32_t version) {
    if (!strcmp(name, "wp_fifo_manager_v1")) *(FifoGlobal *)data = (FifoGlobal){id, 1};
}

static void registry_remove(void *data, struct wl_proxy *registry, uint32_t id) {
    // A global can disappear before the initial roundtrip completes.
    FifoGlobal *fifo = data;
    if (fifo->id == id) fifo->present = 0;
}

static void prefer_wayland(void) {
    const char *display = getenv("WAYLAND_DISPLAY");
    // WAYLAND_SOCKET gives SDL one inherited connection. A probe would consume it.
    if (!display || !*display || getenv("WAYLAND_SOCKET") || SDL_GetHint(SDL_HINT_VIDEO_DRIVER) ||
        getenv("SDL_VIDEODRIVER")) return;
    void *lib = plat_lib_open("libwayland-client.so.0");
    if (!lib) return;
    struct wl_display *(*connect_display)(const char *) = plat_lib_sym(lib, "wl_display_connect");
    void (*disconnect)(struct wl_display *) = plat_lib_sym(lib, "wl_display_disconnect");
    int (*roundtrip)(struct wl_display *) = plat_lib_sym(lib, "wl_display_roundtrip");
    struct wl_proxy *(*request)(struct wl_proxy *, uint32_t, const struct wl_interface *, ...) =
        plat_lib_sym(lib, "wl_proxy_marshal_constructor");
    int (*listen)(struct wl_proxy *, void (**)(void), void *) = plat_lib_sym(lib, "wl_proxy_add_listener");
    void (*destroy)(struct wl_proxy *) = plat_lib_sym(lib, "wl_proxy_destroy");
    const struct wl_interface *iface = plat_lib_sym(lib, "wl_registry_interface");
    if (connect_display && disconnect && roundtrip && request && listen && destroy && iface) {
        struct wl_display *d = connect_display(display);
        if (d) {
            // wl_display.get_registry is request 1. The two events in wire order are global and global_remove.
            struct wl_proxy *registry = request((struct wl_proxy *)d, 1, iface, NULL);
            if (registry) {
                void (*events[])(void) = {(void (*)(void))registry_global, (void (*)(void))registry_remove};
                FifoGlobal fifo = {0};
                if (!listen(registry, events, &fifo) && roundtrip(d) >= 0 && fifo.present)
                    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland,x11", SDL_HINT_DEFAULT);
                destroy(registry);
            }
            disconnect(d);
        }
    }
    plat_lib_close(lib);
}
#endif

static void window_main(void *arg) {
    (void)arg;
    g_window_tid = plat_thread_id();
    SDL_SetHint(SDL_HINT_APP_ID, "xcx-recomp");   // Wayland's app id: the desktop file and the taskbar match it
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "0");
#ifdef __linux__
    prefer_wayland();
#endif
    g_video_ok = SDL_Init(SDL_INIT_VIDEO);
    if (!g_video_ok) rt_log("gfx: SDL video init failed (%s)", SDL_GetError());
    // SDL's Vulkan queries need its Vulkan loader, which a window would load at creation: the instance and the device
    // are made before the window.
    else if (!SDL_Vulkan_LoadLibrary(NULL)) {
        rt_log("gfx: SDL cannot load Vulkan (%s)", SDL_GetError());
        g_video_ok = 0;
    } else {
        g_ev_base = SDL_RegisterEvents(EV_COUNT);
        rt_log("gfx: SDL %d.%d.%d, video driver %s", SDL_VERSIONNUM_MAJOR(SDL_GetVersion()),
               SDL_VERSIONNUM_MINOR(SDL_GetVersion()), SDL_VERSIONNUM_MICRO(SDL_GetVersion()), SDL_GetCurrentVideoDriver());
    }
    plat_event_set(&g_video_ready);
    if (!g_video_ok) return;
    for (;;) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 100)) handle(&e);
        else input_sdl_idle();   // a cursor change requested from another thread meanwhile
    }
}

static void video_start(void *arg) {
    (void)arg;
    plat_event_init(&g_video_ready, 1, 0);
    if (!plat_thread_spawn(window_main, NULL, "window", 0)) rt_fatal("gfx: cannot start the window thread");
    plat_event_wait(&g_video_ready);
}

static int video_up(void) {
    plat_once(&g_thread_once, video_start, NULL);
    return g_video_ok;
}

int gfx_window_vk_extensions(const char **out, int max) {
    if (!video_up()) return 0;
    Uint32 n = 0;
    const char *const *ext = SDL_Vulkan_GetInstanceExtensions(&n);
    if (!ext) {
        rt_log("gfx: SDL_Vulkan_GetInstanceExtensions failed (%s)", SDL_GetError());
        return 0;
    }
    int k = 0;
    for (Uint32 i = 0; i < n && k < max; i++) out[k++] = ext[i];
    return k;
}

int gfx_window_vk_presentable(VkInstance inst, VkPhysicalDevice pd, uint32_t family) {
    return video_up() && SDL_Vulkan_GetPresentationSupport(inst, pd, family);
}

// ---- gfx_wsys.h
static int open_ok;

static void open_window(void *arg) {
    (void)arg;
    int w, h;
    gfx_cfg_window_size(&w, &h);
    g_win = SDL_CreateWindow("XCX Recomp", w, h, SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!g_win) {
        rt_log("gfx: SDL_CreateWindow failed (%s)", SDL_GetError());
        return;
    }
    set_pixel_size(w, h);   // w x h were window units; the setting is in pixels
    density_update();
    note_applied();
    refresh_rate_update();
    if (cfg_get("XCX_BACKGROUND_WINDOW")) rt_log("gfx: XCX_BACKGROUND_WINDOW has no effect with SDL windows");
    if (gfx_cfg_window_mode() != GFX_WINDOWED) set_mode(gfx_cfg_window_mode());
    SDL_SyncWindow(g_win);
    input_sdl_window(g_win);
    open_ok = 1;
}

int wsys_open(void) {
    if (!video_up()) return 0;
    if (!g_win) run_on_window(open_window, NULL);
    return open_ok;
}

typedef struct { VkInstance inst; VkSurfaceKHR surface; } SurfaceReq;

static void make_surface(void *arg) {
    SurfaceReq *r = arg;
    if (!SDL_Vulkan_CreateSurface(g_win, r->inst, NULL, &r->surface)) {
        rt_log("gfx: SDL_Vulkan_CreateSurface failed (%s)", SDL_GetError());
        r->surface = VK_NULL_HANDLE;
    }
}

VkSurfaceKHR wsys_surface(VkInstance inst) {
    SurfaceReq r = {inst, VK_NULL_HANDLE};
    run_on_window(make_surface, &r);
    return r.surface;
}

void wsys_client_size(int *w, int *h) {
    *w = *h = 0;
    if (g_win) SDL_GetWindowSizeInPixels(g_win, w, h);
}

int wsys_minimized(void) { return g_win && (SDL_GetWindowFlags(g_win) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)); }

static void resize_window(void *arg) {
    const int *wh = arg;
    set_pixel_size(wh[0], wh[1]);
    SDL_SyncWindow(g_win);
}

void wsys_resize(int w, int h) {
    int wh[2] = {w, h};
    run_on_window(resize_window, wh);
}

// ---- --probe-window: synthetic events through the event handler, on the window thread
static void probe_event(void *arg) { handle(arg); }

void wsys_probe_focus(int in) {
    SDL_Event e = {.window = {.type = in ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST,
                              .windowID = SDL_GetWindowID(g_win)}};
    run_on_window(probe_event, &e);
}

int wsys_probe_display_held(void) { return !SDL_ScreenSaverEnabled(); }

void wsys_probe_escape(void) {
    SDL_Event e = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = SDL_SCANCODE_ESCAPE, .key = SDLK_ESCAPE, .down = true,
                           .windowID = SDL_GetWindowID(g_win)}};
    run_on_window(probe_event, &e);
    e.key.type = SDL_EVENT_KEY_UP, e.key.down = false;
    run_on_window(probe_event, &e);
}

// SDL reports no activation by a title bar click: only the client click exists.
int wsys_probe_click(int where) {
    if (where == 2) return 0;
    SDL_Event e = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT, .down = true,
                              .windowID = SDL_GetWindowID(g_win)}};
    run_on_window(probe_event, &e);
    e.button.type = SDL_EVENT_MOUSE_BUTTON_UP, e.button.down = false;
    run_on_window(probe_event, &e);
    return 1;
}

// ---- text input for the text entry (swkbd_sdl.c): SDL_EVENT_TEXT_INPUT while on; SDL shows a screen keyboard where
// the host has one (Steam's on the Steam Deck)
static void text_input(void *arg) {
    if (*(int *)arg) SDL_StartTextInput(g_win);
    else SDL_StopTextInput(g_win);
}

void gfx_window_sdl_text_input(int on) {
    if (g_win) run_on_window(text_input, &on);
}
