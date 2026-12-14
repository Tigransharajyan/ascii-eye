/* app.c — the Wayland wallpaper: a background layer surface driven by the eye.
 * Frames are produced only while the eye moves, paced by frame callbacks; each
 * frame repaints and damages only the cells that changed. */
#include "app.h"

#include <errno.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "hypr_ipc.h"
#include "paint.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#define HIDDEN_AFTER 1.0  /* s without a frame callback: the surface is probably hidden */
#define HIDDEN_FPS 5.0
#define ACTIVE_FOR 1.5    /* s after the last cursor move with per-frame polling */
#define POLL_ACTIVE (1.0 / 60)
#define POLL_IDLE 0.1
#define POLL_ASLEEP 0.25
#define POLL_RETRY 1.0    /* Hyprland unreachable */
#define WS_SETTLE 0.05    /* s to let a burst of Hyprland events pass before asking */
#define EVENTS_RETRY 5.0  /* s between attempts to reach Hyprland's event socket */
#define REOPEN_DELAY 0.5  /* s to let a returning monitor settle before a new surface */
#define MAX_SIDE 16384    /* larger surfaces are refused: 4 * 16384^2 still fits wl_shm's int32 */
#define MAX_OUTPUTS 16

typedef struct {
    struct wl_buffer *wl;
    uint32_t *px;
    size_t size;
    int busy, valid;
    EyeCell *painted; /* what this buffer currently shows */
} Buffer;

typedef struct {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer;
    struct wl_callback *frame_cb;

    Font *font;
    EyeConfig cfg;
    Eye *eye;
    Layout lay;
    EyeCell *grid, *shown; /* the wanted picture, the committed picture */
    int shown_valid;
    Buffer buf[2];

    int configured, closed, failed, throttled;
    uint32_t outputs[MAX_OUTPUTS]; /* registry names of the monitors */
    int n_outputs;
    double reopen_at;              /* when a closed surface may be made again */
    int events_fd, hidden;   /* Hyprland event socket; a fullscreen window covers us */
    double ws_check_at;      /* when to ask Hyprland whether we are covered */
    double frame_sent, last_render, next_tick, next_poll, last_move;
    double cx, cy;
    int has_cursor, cursor_dirty;
    sigset_t run_mask;       /* SIGINT/SIGTERM are let in only while waiting in ppoll */
} App;

static volatile sig_atomic_t quit_flag = 0;

static void on_signal(int sig)
{
    (void)sig;
    quit_flag = 1;
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* ---- buffers ------------------------------------------------------------ */

static void on_release(void *data, struct wl_buffer *wl)
{
    (void)wl;
    ((Buffer *)data)->busy = 0;
}

static const struct wl_buffer_listener buffer_listener = {.release = on_release};

static void buffer_destroy(Buffer *b)
{
    if (b->wl) wl_buffer_destroy(b->wl);
    if (b->px) munmap(b->px, b->size);
    free(b->painted);
    memset(b, 0, sizeof *b);
}

static int buffer_create(App *a, Buffer *b)
{
    int stride = a->lay.width * 4;
    b->size = (size_t)stride * a->lay.height;
    b->painted = calloc((size_t)a->lay.cols * a->lay.rows, sizeof *b->painted);
    int fd = memfd_create("ascii-eye", MFD_CLOEXEC);
    if (!b->painted || fd < 0 || ftruncate(fd, (off_t)b->size) < 0) {
        fprintf(stderr, "ascii-eye: cannot allocate a %zu byte buffer: %s\n", b->size, strerror(errno));
        if (fd >= 0) close(fd);
        return -1;
    }
    b->px = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (b->px == MAP_FAILED) {
        b->px = NULL;
        close(fd);
        fprintf(stderr, "ascii-eye: mmap failed: %s\n", strerror(errno));
        return -1;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(a->shm, fd, (int32_t)b->size);
    if (pool) {
        b->wl = wl_shm_pool_create_buffer(pool, 0, a->lay.width, a->lay.height, stride,
                                          WL_SHM_FORMAT_XRGB8888);
        wl_shm_pool_destroy(pool);
    }
    close(fd);
    if (!b->wl) {
        fprintf(stderr, "ascii-eye: cannot create a wl_buffer\n");
        return -1;
    }
    wl_buffer_add_listener(b->wl, &buffer_listener, b);
    return 0;
}

/* The first buffer always exists; the second appears only if the compositor holds the first. */
static Buffer *free_buffer(App *a)
{
    for (int i = 0; i < 2; i++)
        if (a->buf[i].wl && !a->buf[i].busy) return &a->buf[i];
    if (a->buf[1].wl) return NULL; /* both held: wait for a release */
    if (buffer_create(a, &a->buf[1]) == 0) return &a->buf[1];
    buffer_destroy(&a->buf[1]);
    a->failed = 1; /* out of memory: better to exit than to spin */
    return NULL;
}

/* ---- size --------------------------------------------------------------- */

static void drop_size(App *a)
{
    buffer_destroy(&a->buf[0]);
    buffer_destroy(&a->buf[1]);
    eye_free(a->eye);
    free(a->grid);
    free(a->shown);
    a->eye = NULL;
    a->grid = a->shown = NULL;
    a->shown_valid = 0;
}

static void set_opaque(App *a)
{
    struct wl_region *r = wl_compositor_create_region(a->compositor);
    wl_region_add(r, 0, 0, a->lay.width, a->lay.height);
    wl_surface_set_opaque_region(a->surface, r);
    wl_region_destroy(r);
}

static int resize(App *a, int w, int h)
{
    drop_size(a);
    if (a->frame_cb) { /* the old size's frame: show the new size at once instead */
        wl_callback_destroy(a->frame_cb);
        a->frame_cb = NULL;
    }
    a->throttled = 0;
    a->lay = layout_make(w, h, font_cell_w(a->font), font_cell_h(a->font));
    if (!a->lay.cols || !a->lay.rows) {
        fprintf(stderr, "ascii-eye: a %dx%d surface is smaller than one %dx%d character cell\n", w,
                h, a->lay.cell_w, a->lay.cell_h);
        return -1;
    }
    size_t n = (size_t)a->lay.cols * a->lay.rows;
    a->eye = eye_new(a->lay.cols, a->lay.rows, a->lay.cell_w, a->lay.cell_h, &a->cfg);
    a->grid = calloc(n, sizeof *a->grid);
    a->shown = calloc(n, sizeof *a->shown);
    if (!a->eye || !a->grid || !a->shown || buffer_create(a, &a->buf[0]) < 0) {
        fprintf(stderr, "ascii-eye: cannot set up a %dx%d surface\n", w, h);
        return -1;
    }
    set_opaque(a);
    a->next_tick = 0;
    return 0;
}

/* ---- layer surface ------------------------------------------------------ */

static void on_configure(void *data, struct zwlr_layer_surface_v1 *l, uint32_t serial,
                         uint32_t w, uint32_t h)
{
    App *a = data;
    zwlr_layer_surface_v1_ack_configure(l, serial);
    if (w == 0 || h == 0) return; /* "choose yourself": keep the size we have */
    if (w > MAX_SIDE || h > MAX_SIDE) {
        fprintf(stderr, "ascii-eye: a %ux%u surface is too large (at most %d per side)\n", w, h,
                MAX_SIDE);
        a->failed = 1;
        return;
    }
    if (a->configured && (int)w == a->lay.width && (int)h == a->lay.height) return;
    if (resize(a, (int)w, (int)h) < 0) a->failed = 1;
    a->configured = 1;
}

/* The monitor went away (switched off or unplugged): the loop drops the surface and
 * makes a new one once a monitor is there again. */
static void on_closed(void *data, struct zwlr_layer_surface_v1 *l)
{
    App *a = data;
    (void)l;
    a->closed = 1;
    a->reopen_at = fmax(a->reopen_at, now_s() + REOPEN_DELAY);
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = on_configure,
    .closed = on_closed,
};

static void on_global(void *data, struct wl_registry *reg, uint32_t name, const char *iface,
                      uint32_t version)
{
    App *a = data;
    if (strcmp(iface, wl_compositor_interface.name) == 0 && version >= 4)
        a->compositor = wl_registry_bind(reg, name, &wl_compositor_interface, 4);
    else if (strcmp(iface, wl_shm_interface.name) == 0)
        a->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    else if (strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0)
        a->layer_shell = wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface,
                                          version < 4 ? version : 4);
    else if (strcmp(iface, wl_output_interface.name) == 0 && a->n_outputs < MAX_OUTPUTS) {
        a->outputs[a->n_outputs++] = name; /* only counted: the compositor picks the output */
        a->reopen_at = now_s() + REOPEN_DELAY;
    }
}

static void on_global_remove(void *data, struct wl_registry *reg, uint32_t name)
{
    App *a = data;
    (void)reg;
    for (int i = 0; i < a->n_outputs; i++) {
        if (a->outputs[i] != name) continue;
        a->outputs[i] = a->outputs[--a->n_outputs];
        return;
    }
}

static const struct wl_registry_listener registry_listener = {
    .global = on_global,
    .global_remove = on_global_remove,
};

static int create_surface(App *a)
{
    a->surface = wl_compositor_create_surface(a->compositor);
    a->layer = zwlr_layer_shell_v1_get_layer_surface(
        a->layer_shell, a->surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "ascii-eye");
    zwlr_layer_surface_v1_set_size(a->layer, 0, 0);
    zwlr_layer_surface_v1_set_anchor(a->layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                                   ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_exclusive_zone(a->layer, -1);
    zwlr_layer_surface_v1_set_keyboard_interactivity(a->layer, 0);
    zwlr_layer_surface_v1_add_listener(a->layer, &layer_listener, a);
    struct wl_region *empty = wl_compositor_create_region(a->compositor);
    wl_surface_set_input_region(a->surface, empty); /* clicks fall through */
    wl_region_destroy(empty);
    wl_surface_commit(a->surface);
    return wl_display_roundtrip(a->display) < 0 ? -1 : 0;
}

static void drop_surface(App *a)
{
    if (a->frame_cb) wl_callback_destroy(a->frame_cb);
    a->frame_cb = NULL;
    drop_size(a);
    if (a->layer) zwlr_layer_surface_v1_destroy(a->layer);
    if (a->surface) wl_surface_destroy(a->surface);
    a->layer = NULL;
    a->surface = NULL;
    a->configured = a->throttled = 0;
}

/* After `closed`: wait for a monitor, then start over with a fresh surface (and eye). */
static int revive(App *a, double now)
{
    if (a->surface) drop_surface(a);
    if (a->n_outputs == 0 || now < a->reopen_at) return 0;
    a->closed = 0;
    return create_surface(a);
}

/* ---- frames ------------------------------------------------------------- */

static void on_frame_done(void *data, struct wl_callback *cb, uint32_t ms)
{
    App *a = data;
    (void)ms;
    wl_callback_destroy(cb);
    a->frame_cb = NULL;
    a->throttled = 0;
}

static const struct wl_callback_listener frame_listener = {.done = on_frame_done};

/* Damages the bounding box of the cells that differ from the committed picture. */
static int damage(App *a)
{
    const Layout *l = &a->lay;
    if (!a->shown_valid) {
        wl_surface_damage_buffer(a->surface, 0, 0, l->width, l->height);
        memcpy(a->shown, a->grid, (size_t)l->cols * l->rows * sizeof *a->grid);
        a->shown_valid = 1;
        return 1;
    }
    int r0 = l->rows, r1 = -1, c0 = l->cols, c1 = -1;
    for (int r = 0; r < l->rows; r++) {
        for (int c = 0; c < l->cols; c++) {
            int i = r * l->cols + c;
            if (cell_eq(&a->grid[i], &a->shown[i])) continue;
            a->shown[i] = a->grid[i];
            if (r < r0) r0 = r;
            if (r > r1) r1 = r;
            if (c < c0) c0 = c;
            if (c > c1) c1 = c;
        }
    }
    if (r1 < 0) return 0;
    wl_surface_damage_buffer(a->surface, l->off_x + c0 * l->cell_w, l->off_y + r0 * l->cell_h,
                             (c1 - c0 + 1) * l->cell_w, (r1 - r0 + 1) * l->cell_h);
    return 1;
}

static void paint_buffer(App *a, Buffer *b)
{
    if (!b->valid) paint_margins(b->px, &a->lay, a->grid[0].bg);
    paint_grid(a->font, b->px, &a->lay, a->grid, b->painted, !b->valid);
    b->valid = 1;
}

static void render(App *a, double now)
{
    Buffer *b = free_buffer(a);
    if (!b) return; /* wait for a release */
    double wait = eye_tick(a->eye, now, a->cx - a->lay.off_x, a->cy - a->lay.off_y, a->has_cursor);
    a->cursor_dirty = 0;
    a->last_render = now;
    int changed = eye_dirty(a->eye);
    if (changed) {
        eye_draw(a->eye, a->grid);
        paint_buffer(a, b);
    }
    if (!changed || !damage(a)) { /* nothing visible changed: keep the pace without a frame callback */
        a->next_tick = now + fmax(wait, 1.0 / 60);
        return;
    }
    a->next_tick = now + wait;
    wl_surface_attach(a->surface, b->wl, 0, 0);
    a->frame_cb = wl_surface_frame(a->surface);
    wl_callback_add_listener(a->frame_cb, &frame_listener, a);
    wl_surface_commit(a->surface);
    b->busy = 1;
    a->frame_sent = now;
}

/* ---- cursor and the loop ------------------------------------------------ */

static void poll_cursor(App *a, double now)
{
    double x, y;
    if (hypr_cursor_pos(&x, &y) < 0) {
        a->cursor_dirty |= a->has_cursor;
        a->has_cursor = 0;
        a->next_poll = now + POLL_RETRY;
        return;
    }
    if (!a->has_cursor || x != a->cx || y != a->cy) {
        a->cx = x;
        a->cy = y;
        a->cursor_dirty = 1;
        a->last_move = now;
    }
    a->has_cursor = 1;
    double step = now - a->last_move < ACTIVE_FOR ? POLL_ACTIVE
                  : isinf(a->next_tick)        ? POLL_ASLEEP
                                               : POLL_IDLE;
    a->next_poll = now + step;
}

static int buffer_available(const App *a)
{
    return (a->buf[0].wl && !a->buf[0].busy) || !a->buf[1].wl || !a->buf[1].busy;
}

/* A frame callback that never comes means the surface is hidden: fall back to a slow pace. */
static void check_hidden(App *a, double now)
{
    if (!a->frame_cb || now - a->frame_sent < HIDDEN_AFTER) return;
    wl_callback_destroy(a->frame_cb);
    a->frame_cb = NULL;
    a->throttled = 1;
}

static int can_render(const App *a, double now)
{
    if (a->closed || !a->configured || !a->eye || a->frame_cb || !buffer_available(a)) return 0;
    if (a->hidden && a->shown_valid) return 0; /* covered, but a new surface still gets its first frame */
    return !a->throttled || now >= a->last_render + 1.0 / HIDDEN_FPS; /* as in next_deadline */
}

static double next_deadline(const App *a)
{
    if (a->closed) return a->n_outputs ? a->reopen_at : INFINITY; /* a new monitor wakes us */
    if (a->hidden && (a->shown_valid || !a->eye)) /* nothing to do until the desktop shows again */
        return a->ws_check_at;
    double d = fmin(a->next_poll, a->ws_check_at);
    if (!a->configured || !a->eye) return d; /* no size yet: nothing to draw on */
    if (a->frame_cb) return fmin(d, a->frame_sent + HIDDEN_AFTER);
    if (!buffer_available(a)) return d;
    double tick = a->cursor_dirty ? 0 : a->next_tick;
    if (a->throttled) tick = fmax(tick, a->last_render + 1.0 / HIDDEN_FPS);
    return fmin(d, tick);
}

static void set_hidden(App *a, int hidden, double now)
{
    if (a->hidden && !hidden) { /* back in view: catch up at once */
        a->next_poll = now;
        a->next_tick = now;
    }
    a->hidden = hidden;
}

/* Hyprland said something about workspaces or windows: ask again once the burst is over. */
static void read_hypr_events(App *a, short revents)
{
    double now = now_s();
    int r = (revents & POLLIN) ? hypr_events_drain(a->events_fd) : -1;
    if (r > 0) a->ws_check_at = fmin(a->ws_check_at, now + WS_SETTLE);
    if (r >= 0) return;
    close(a->events_fd); /* Hyprland went away: stop pausing on its behalf, try again later */
    a->events_fd = -1;
    set_hidden(a, 0, now);
    a->ws_check_at = now + EVENTS_RETRY;
}

static void check_covered(App *a, double now)
{
    if (now < a->ws_check_at) return;
    a->ws_check_at = INFINITY;
    if (a->events_fd < 0) a->events_fd = hypr_events_open();
    if (a->events_fd < 0) { /* without events we would never learn that we are uncovered */
        set_hidden(a, 0, now);
        a->ws_check_at = now + EVENTS_RETRY;
        return;
    }
    int fullscreen = 0;
    if (hypr_active_fullscreen(&fullscreen) < 0) fullscreen = 0;
    set_hidden(a, fullscreen, now);
}

/* NULL means wait without a deadline. */
static const struct timespec *poll_timeout(double timeout, struct timespec *ts)
{
    if (isinf(timeout)) return NULL;
    timeout = fmin(fmax(timeout, 0), 3600.0);
    ts->tv_sec = (time_t)timeout;
    ts->tv_nsec = (long)((timeout - (double)ts->tv_sec) * 1e9);
    return ts;
}

static int wait_events(App *a, double timeout)
{
    struct wl_display *d = a->display;
    while (wl_display_prepare_read(d) != 0)
        if (wl_display_dispatch_pending(d) < 0) return -1;
    if (wl_display_flush(d) < 0 && errno != EAGAIN) {
        wl_display_cancel_read(d);
        return -1;
    }
    struct pollfd p[2] = {{.fd = wl_display_get_fd(d), .events = POLLIN},
                          {.fd = a->events_fd, .events = POLLIN}};
    struct timespec ts;
    int n = ppoll(p, a->events_fd >= 0 ? 2 : 1, poll_timeout(timeout, &ts), &a->run_mask);
    if (n > 0 && (p[0].revents & POLLIN)) {
        if (wl_display_read_events(d) < 0) return -1;
    } else {
        wl_display_cancel_read(d);
        if (n < 0 && errno != EINTR) return -1;
        if (n > 0 && (p[0].revents & (POLLERR | POLLHUP))) return -1;
    }
    if (n > 0 && a->events_fd >= 0 && p[1].revents) read_hypr_events(a, p[1].revents);
    return wl_display_dispatch_pending(d) < 0 ? -1 : 0;
}

static int loop(App *a)
{
    while (!quit_flag && !a->failed) {
        double now = now_s();
        if (a->closed && revive(a, now) < 0) return -1;
        if (a->failed) break; /* set by a configure inside revive's roundtrip */
        check_covered(a, now);
        if (!a->hidden && !a->closed && now >= a->next_poll) poll_cursor(a, now);
        check_hidden(a, now);
        if ((a->cursor_dirty || now >= a->next_tick) && can_render(a, now)) render(a, now);
        if (wait_events(a, next_deadline(a) - now_s()) < 0) {
            fprintf(stderr, "ascii-eye: lost the Wayland connection\n");
            return -1;
        }
    }
    return a->failed ? -1 : 0;
}

/* ---- setup -------------------------------------------------------------- */

static int connect_wayland(App *a)
{
    a->display = wl_display_connect(NULL);
    if (!a->display) {
        fprintf(stderr, "ascii-eye: cannot connect to the Wayland display\n");
        return -1;
    }
    a->registry = wl_display_get_registry(a->display); /* kept: monitors come and go */
    wl_registry_add_listener(a->registry, &registry_listener, a);
    if (wl_display_roundtrip(a->display) < 0) return -1;
    if (!a->compositor || !a->shm || !a->layer_shell) {
        fprintf(stderr, "ascii-eye: the compositor lacks wl_compositor v4, wl_shm or wlr-layer-shell\n");
        return -1;
    }
    return 0;
}

static void teardown(App *a)
{
    drop_surface(a);
    if (a->events_fd >= 0) close(a->events_fd);
    if (a->layer_shell) { /* the destroy request exists only since v3 */
        if (zwlr_layer_shell_v1_get_version(a->layer_shell) >= ZWLR_LAYER_SHELL_V1_DESTROY_SINCE_VERSION)
            zwlr_layer_shell_v1_destroy(a->layer_shell);
        else
            wl_proxy_destroy((struct wl_proxy *)a->layer_shell);
    }
    if (a->shm) wl_shm_destroy(a->shm);
    if (a->compositor) wl_compositor_destroy(a->compositor);
    if (a->registry) wl_registry_destroy(a->registry);
    if (a->display) wl_display_disconnect(a->display);
}

int app_run(Font *font, const EyeConfig *cfg)
{
    App a = {.font = font, .cfg = *cfg, .events_fd = hypr_events_open(), .ws_check_at = 0};
    struct sigaction sa = {.sa_handler = on_signal};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    /* Block the quit signals everywhere but inside ppoll, so one can never slip in
     * between the loop's check and an endless wait. */
    sigset_t quit;
    sigemptyset(&quit);
    sigaddset(&quit, SIGINT);
    sigaddset(&quit, SIGTERM);
    sigprocmask(SIG_BLOCK, &quit, &a.run_mask);
    sigdelset(&a.run_mask, SIGINT);
    sigdelset(&a.run_mask, SIGTERM);
    int rc = -1;
    if (connect_wayland(&a) == 0) {
        a.closed = 1; /* the loop makes the surface, as soon as there is a monitor */
        a.reopen_at = 0; /* the monitors listed at startup need no settling time */
        rc = loop(&a);
    }
    teardown(&a);
    return rc;
}
