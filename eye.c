/* eye.c — the living part: gaze spring, blinks, wandering, dozing off, eye strain, tremor. */
#include <math.h>
#include <stdlib.h>

#include "eye_priv.h"

#define TAU 6.283185307179586

#define GAZE_OMEGA 15.0   /* gaze spring stiffness, rad/s */
#define GAZE_ZETA 0.80    /* < 1: a hint of overshoot, feels alive */
#define YAW_MAX 0.55      /* soft limits of the gaze, rad */
#define PITCH_MAX 0.36
#define BLINK_CLOSE 0.075 /* blink phases, s */
#define BLINK_HOLD 0.025
#define BLINK_OPEN 0.16
#define WANDER_DELAY 2.5  /* stillness before tiny fixational saccades, s */
#define BORED_DELAY 14.0  /* stillness before glancing around, s */
#define DOZE_TIME 7.0     /* time to fall asleep, s */
#define WAKE_RATE 4.0     /* 1/s */
#define PUPIL_REST 0.40   /* pupil radius as a fraction of the iris */
#define SURPRISE_SPEED 2600.0 /* cursor speed that widens the eye, px/s */
#define DIRTY_PX 0.5      /* smaller changes of the picture wait for the next frame */

/* Eye strain: darting after a cursor shaken back and forth tires the eye. */
#define EFFORT_SPEED 1.0  /* gaze speed the eye keeps up for ever, rad/s */
#define LOAD_TIME 1.5     /* how long the eye feels its recent effort, s */
#define LOAD_FREE 0.45    /* effort it takes without strain: ordinary pointing stays below, rad/s */
#define STRAIN_GAIN 0.80  /* strain per rad of gaze travel beyond that */
#define RECOVER_DELAY 1.5 /* calm before the redness starts to fade, s */
#define RECOVER_TIME 25.0 /* a fully bloodshot eye clears in, s */
#define DIRTY_STRAIN 0.004 /* smaller changes of the strain wait for the next frame */

/* A sore eye trembles: the eyeball shivers and the lower lid twitches in bursts. */
#define ACHE_FROM 0.55    /* strain where the eye starts to hurt */
#define TREMOR_HZ 9.0     /* the shiver: knots of smooth noise per second */
#define TREMOR_FINE 2.7   /* a finer, faster shiver on top, times as fast */
#define TREMOR_YAW 0.030  /* rad at full strain: up to two cells sideways */
#define TREMOR_PITCH 0.020
#define TREMOR_WAVES 0.8  /* the shiver swells and eases, knots per second */
#define TWITCH_SLOT 2.0   /* s: at most one twitch in each slot */
#define TWITCH_ODDS 0.30  /* chance of a twitch in a slot when it just starts to hurt */
#define TWITCH_ODDS_MAX 0.85 /* ... and at full strain */
#define TWITCH_MIN 0.35   /* duration of a twitch, s */
#define TWITCH_MAX 0.90
#define TWITCH_HZ 11.0    /* flutter of the twitching lid */

static double rnd(Eye *e)
{
    uint64_t x = e->rng; /* xorshift64* */
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    e->rng = x;
    return (double)((x * 0x2545F4914F6CDD1DULL) >> 11) / 9007199254740992.0;
}

static double rrange(Eye *e, double a, double b) { return a + (b - a) * rnd(e); }

static double approach(double x, double target, double rate, double dt)
{
    return target + (x - target) * exp(-rate * dt);
}

static double soft_clamp(double v, double m) { return m * tanh(v / m); }

/* Periodic smooth value noise in [0, 1]. */
static void fill_noise(Eye *e, float *out, int knots)
{
    float v[512];
    if (knots > 512) knots = 512;
    for (int k = 0; k < knots; k++) v[k] = (float)rnd(e);
    for (int i = 0; i < FIBER_N; i++) {
        double p = (double)i * knots / FIBER_N;
        int k = (int)p;
        double f = p - k;
        f = f * f * (3 - 2 * f);
        out[i] = (float)(v[k] + (v[(k + 1) % knots] - v[k]) * f);
    }
}

static void build_textures(Eye *e)
{
    float hi[FIBER_N], lo[FIBER_N];
    fill_noise(e, hi, 170);
    fill_noise(e, lo, 46);
    for (int i = 0; i < FIBER_N; i++) {
        double f = 0.62 * hi[i] + 0.38 * lo[i];
        e->fiber[i] = (float)smoothstep(0.18, 0.82, f);
    }
    fill_noise(e, e->crypt, 22);
    fill_noise(e, e->vein, 300);
    for (int i = 0; i < FIBER_N; i++) /* a wavy ring between the pupil and iris zones */
        e->collar[i] = (float)(0.30 + 0.045 * sin(TAU * i / FIBER_N * 11 + 0.7));
    for (int i = 0; i <= TWIST_N; i++) { /* fibers wave and spiral a little */
        double t = (double)i / TWIST_N;
        e->twist[i] = (float)(6 * sin(t * 9.0) + 22 * t);
    }
}

static void set_geometry(Eye *e, int cols, int rows, int cell_w, int cell_h)
{
    double w = (double)cols * cell_w, h = (double)rows * cell_h;
    e->cols = cols;
    e->rows = rows;
    e->cell_w = cell_w;
    e->cell_h = cell_h;
    e->ex = w * 0.5;
    e->ey = h * 0.5;
    e->A = fmin(w * 0.30, h * 0.60);
    e->Bu = e->A * 0.44;
    e->Bl = e->A * 0.36;
    e->R = e->A * 1.04;
    e->view_dist = fmax(w, h) * 0.92;
}

Eye *eye_new(int cols, int rows, int cell_w, int cell_h, const EyeConfig *cfg)
{
    if (cols <= 0 || rows <= 0 || cell_w <= 0 || cell_h <= 0) return NULL;
    Eye *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->backdrop = calloc((size_t)cols * rows, sizeof *e->backdrop);
    e->lid_up = calloc((size_t)cols * SUB_X, sizeof *e->lid_up);
    e->lid_low = calloc((size_t)cols * SUB_X, sizeof *e->lid_low);
    if (!e->backdrop || !e->lid_up || !e->lid_low) {
        eye_free(e);
        return NULL;
    }
    set_geometry(e, cols, rows, cell_w, cell_h);
    e->theme = theme_find(cfg ? cfg->theme : NULL);
    e->sleep_after = cfg ? cfg->sleep_after : 0;
    e->rng = (cfg && cfg->seed) ? cfg->seed : 0x9E3779B97F4A7C15ULL;
    build_textures(e);
    eye_build_shapes(e);
    eye_build_backdrop(e);
    if (eye_build_vessels(e) < 0) {
        eye_free(e);
        return NULL;
    }
    e->noise_seed = (uint32_t)(e->rng >> 32);
    e->drowse = 1.0; /* the eye opens when it starts */
    e->pupil = PUPIL_REST;
    for (int i = 0; i < EYE_DRAWN_N; i++) e->drawn[i] = NAN;
    return e;
}

void eye_free(Eye *e)
{
    if (!e) return;
    free(e->backdrop);
    free(e->lid_up);
    free(e->lid_low);
    free(e->vessel);
    free(e->vessel_acc);
    free(e->vessel_touched);
    free(e);
}

/* ---- attention ---------------------------------------------------------- */

static void cursor_angles(const Eye *e, double *yaw, double *pitch)
{
    *yaw = 0;
    *pitch = 0;
    if (!e->has_cursor) return;
    *yaw = atan2(e->cx - e->ex, e->view_dist);
    *pitch = atan2(e->cy - e->ey, e->view_dist);
}

static void start_blink(Eye *e, double now)
{
    e->blink_on = 1;
    e->blink_start = now;
    e->blink_hold = BLINK_HOLD + 0.30 * e->strain * e->strain; /* a tired eye stays shut longer */
}

static void wake_up(Eye *e, double now)
{
    e->alert = 1.0;
    e->blink_again = 1; /* a startled double blink once the lids are up */
    e->next_blink = now + 0.35;
}

static void track_cursor(Eye *e, double now, double dt, double cx, double cy, int has)
{
    double moved = 0;
    if (has && e->has_cursor) moved = hypot(cx - e->cx, cy - e->cy);
    else if (has != e->has_cursor) moved = 1;
    e->has_cursor = has;
    if (has) {
        e->cx = cx;
        e->cy = cy;
    }
    e->speed *= exp(-6.0 * dt);
    if (moved < 0.5) return;
    if (dt > 0) e->speed = fmax(e->speed, moved / fmax(dt, 1.0 / 120));
    if (e->drowse > 0.3) wake_up(e, now);
    e->last_move = now;
    e->wander_yaw = e->wander_pitch = 0;
    e->next_wander = now + WANDER_DELAY;
}

static void wander(Eye *e, double now)
{
    if (now - e->last_move < BORED_DELAY) { /* tiny fixational saccades */
        e->wander_yaw = rrange(e, -0.035, 0.035);
        e->wander_pitch = rrange(e, -0.025, 0.025);
        e->next_wander = now + rrange(e, 1.2, 3.5);
        return;
    }
    int back = rnd(e) < 0.35; /* bored: glance around, sometimes back at the cursor */
    e->wander_yaw = back ? 0 : rrange(e, -0.45, 0.45);
    e->wander_pitch = back ? 0 : rrange(e, -0.25, 0.20);
    e->next_wander = now + rrange(e, 2.0, 5.5);
}

static void choose_focus(Eye *e, double now)
{
    double yaw, pitch;
    cursor_angles(e, &yaw, &pitch);
    if (now >= e->next_wander && e->drowse < 0.5) wander(e, now);
    yaw = soft_clamp(yaw + e->wander_yaw, YAW_MAX);
    pitch = soft_clamp(pitch + e->wander_pitch, PITCH_MAX);
    if (e->drowse > 0.97) { /* asleep: the eye stays where it is */
        yaw = e->yaw;
        pitch = e->pitch;
    }
    double jump = fabs(yaw - e->look_yaw) + fabs(pitch - e->look_pitch);
    if (jump > 0.3 && !e->blink_on && rnd(e) < 0.3) start_blink(e, now);
    e->look_yaw = yaw;
    e->look_pitch = pitch;
}

/* ---- lids --------------------------------------------------------------- */

static double blink_curve(double t, double hold)
{
    if (t < BLINK_CLOSE) {
        double x = t / BLINK_CLOSE;
        return x * x;
    }
    if (t < BLINK_CLOSE + hold) return 1;
    return 1 - smoothstep(0, 1, (t - BLINK_CLOSE - hold) / BLINK_OPEN);
}

static void update_blink(Eye *e, double now)
{
    if (!e->blink_on && now >= e->next_blink && e->drowse < 0.6) {
        start_blink(e, now);
        e->next_blink = now + rrange(e, 2.5, 7.0) * (1 - 0.6 * e->strain);
        if (rnd(e) < 0.15 + 0.35 * e->strain) e->blink_again = 1;
    }
    if (!e->blink_on) {
        e->blink = 0;
        return;
    }
    double t = now - e->blink_start;
    if (t < BLINK_CLOSE + e->blink_hold + BLINK_OPEN) {
        e->blink = blink_curve(t, e->blink_hold);
        return;
    }
    e->blink_on = 0;
    e->blink = 0;
    if (e->blink_again) {
        e->blink_again = 0;
        e->next_blink = now + 0.06;
    }
}

static double iris_screen_radius(const Eye *e) { return e->R * sin(IRIS_ANGLE); }

/* 1 while the cursor hovers over the iris: the eye narrows, suspicious. */
static double squint_target(const Eye *e)
{
    if (!e->has_cursor || e->drowse > 0.1) return 0;
    double ix = e->ex + e->R * sin(e->yaw) * cos(e->pitch);
    double iy = e->ey + e->R * sin(e->pitch);
    double r = iris_screen_radius(e);
    return 1 - smoothstep(r * 0.55, r * 1.05, hypot(e->cx - ix, e->cy - iy));
}

static double pupil_target(const Eye *e)
{
    return PUPIL_REST + 0.14 * e->alert - 0.10 * e->squint + 0.08 * e->drowse;
}

static double openness(const Eye *e)
{
    double d = smoothstep(0, 1, e->drowse);
    double awake = 1 - d;
    awake += 0.20 * sin(e->drowse * TAU * 2.5) * d * (1 - d) * 4; /* fighting sleep */
    double o = (1 - e->blink) * fmax(awake, 0);
    o *= (1 - 0.16 * e->squint) * (1 + 0.12 * e->alert) * (1 - 0.15 * e->strain); /* heavy lids */
    return fmin(fmax(o, 0), 1.15);
}

static void update_lids(Eye *e, double now, double dt)
{
    int sleepy = e->sleep_after > 0 && now - e->last_move > e->sleep_after;
    if (sleepy) e->drowse = fmin(1, e->drowse + dt / DOZE_TIME);
    else e->drowse = fmax(0, e->drowse - dt * WAKE_RATE);
    e->alert *= exp(-2.2 * dt);
    double surprise = clamp01((e->speed - SURPRISE_SPEED) / 3000);
    if (surprise > e->alert) e->alert = surprise;
    double sq = squint_target(e);
    e->squint = approach(e->squint, sq, sq > e->squint ? 1.6 : 5.0, dt);
    update_blink(e, now);
    e->open = openness(e);
}

/* ---- strain ------------------------------------------------------------- */

static double heal_rate(const Eye *e) { return e->drowse > 0.97 ? 3.0 : 1.0; } /* sleep heals */

/* The eye tires when it has to dart faster than it comes to rest: it reddens, its lids
 * grow heavy, it blinks more and lags behind. Calm, and sleep even more, heal it.
 * elapsed: real time since the last tick, which may exceed the simulation step dt. */
static void update_strain(Eye *e, double now, double dt, double elapsed)
{
    double effort = fmax(0, hypot(e->vyaw, e->vpitch) - EFFORT_SPEED);
    e->load *= exp(-(elapsed - dt) / LOAD_TIME); /* rested through a gap between ticks */
    e->load = approach(e->load, effort, 1 / LOAD_TIME, dt);
    if (e->load > LOAD_FREE) {
        e->strain = fmin(1, e->strain + STRAIN_GAIN * (e->load - LOAD_FREE) * dt);
        e->last_strained = now;
        return;
    }
    double calm = fmin(elapsed, now - e->last_strained - RECOVER_DELAY);
    if (calm <= 0 || e->strain <= 0) return;
    e->strain = fmax(0, e->strain - heal_rate(e) * calm / RECOVER_TIME);
}

/* Seconds until the fading redness changes visibly; INFINITY for a rested eye. */
static double strain_wake(const Eye *e, double now)
{
    if (e->strain <= 0) return INFINITY;
    double fade_from = e->last_strained + RECOVER_DELAY;
    if (now < fade_from) return fade_from - now;
    return DIRTY_STRAIN * RECOVER_TIME / heal_rate(e);
}

/* ---- tremor ------------------------------------------------------------- */

/* 0 .. 1: how much a strained eye hurts. It does not tremble rested or asleep. */
static double ache(const Eye *e)
{
    return smoothstep(ACHE_FROM, 1, e->strain) * (1 - smoothstep(0, 1, e->drowse));
}

static double hash01(const Eye *e, uint32_t a, uint32_t b)
{
    return eye_hash(a, b, e->noise_seed) / 4294967296.0;
}

/* A whole number of any size, wrapped into 32 bits without overflow. */
static uint32_t wrap32(double k)
{
    double m = fmod(k, 4294967296.0);
    return (uint32_t)(m < 0 ? m + 4294967296.0 : m);
}

/* Smooth value noise in [-1, 1]; a hash of time, so it takes nothing from the rng. */
static double noise(const Eye *e, uint32_t channel, double x)
{
    if (!isfinite(x)) return 0;
    double k = floor(x), f = x - k;
    uint32_t i = wrap32(k);
    double a = hash01(e, i, channel), b = hash01(e, i + 1, channel);
    f = f * f * (3 - 2 * f);
    return 2 * (a + (b - a) * f) - 1;
}

static double shiver(const Eye *e, uint32_t axis, double now)
{
    return 0.7 * noise(e, axis, now * TREMOR_HZ) +
           0.3 * noise(e, axis + 2, now * TREMOR_HZ * TREMOR_FINE);
}

/* 0 .. 1: the lower lid pulled up by a twitch. Each slot of time may hold one twitch:
 * a burst of flutter that swells and fades. */
static double twitch_at(const Eye *e, double now, double hurt)
{
    double slot = floor(now / TWITCH_SLOT);
    if (!isfinite(slot)) return 0;
    uint32_t i = wrap32(slot);
    if (hash01(e, i, 16) >= TWITCH_ODDS + (TWITCH_ODDS_MAX - TWITCH_ODDS) * hurt) return 0;
    double len = TWITCH_MIN + (TWITCH_MAX - TWITCH_MIN) * hash01(e, i, 17);
    double begin = slot * TWITCH_SLOT + (TWITCH_SLOT - len) * hash01(e, i, 18);
    double u = (now - begin) / len;
    if (!(u > 0 && u < 1)) return 0;
    double swell = sin(u * TAU / 2);
    double flutter = 0.5 - 0.5 * cos(TAU * TWITCH_HZ * (now - begin));
    return hurt * swell * swell * flutter;
}

static void update_tremor(Eye *e, double now)
{
    double hurt = ache(e);
    if (hurt <= 0) {
        e->tremor_yaw = e->tremor_pitch = e->twitch = 0;
        return;
    }
    double surge = hurt * (0.75 + 0.25 * noise(e, 4, now * TREMOR_WAVES));
    e->tremor_yaw = TREMOR_YAW * surge * shiver(e, 0, now);
    e->tremor_pitch = TREMOR_PITCH * surge * shiver(e, 1, now);
    e->twitch = twitch_at(e, now, hurt);
}

/* ---- motion ------------------------------------------------------------- */

static void spring(double *x, double *v, double target, double omega, double dt)
{
    int n = (int)ceil(dt * 240);
    if (n < 1) n = 1;
    double h = dt / n;
    for (int i = 0; i < n; i++) {
        double a = omega * omega * (target - *x) - 2 * GAZE_ZETA * omega * *v;
        *v += a * h;
        *x += *v * h;
    }
}

static int is_busy(const Eye *e)
{
    return e->blink_on || e->alert > 0.02 || (e->drowse > 0 && e->drowse < 1) ||
           e->load > LOAD_FREE || ache(e) > 0 ||
           fabs(e->look_yaw - e->yaw) > 1e-3 || fabs(e->vyaw) > 5e-3 ||
           fabs(e->look_pitch - e->pitch) > 1e-3 || fabs(e->vpitch) > 5e-3 ||
           fabs(e->pupil - pupil_target(e)) > 2e-3 ||
           fabs(e->squint - squint_target(e)) > 3e-3;
}

/* Snap settled values so that an idle eye draws exactly the same picture. */
static void snap(Eye *e)
{
    e->yaw = e->look_yaw;
    e->pitch = e->look_pitch;
    e->vyaw = e->vpitch = 0;
    e->alert = 0;
    e->squint = squint_target(e);
    e->pupil = pupil_target(e);
    e->open = openness(e);
}

static double next_wake(Eye *e, double now)
{
    if (is_busy(e)) return 0;
    snap(e);
    if (e->drowse >= 1) return fmax(strain_wake(e, now), 0.001); /* asleep until the cursor moves */
    double next = fmin(e->next_blink, e->next_wander);
    if (e->sleep_after > 0) next = fmin(next, e->last_move + e->sleep_after);
    return fmax(fmin(next - now, strain_wake(e, now)), 0.001);
}

static void start(Eye *e, double now, double cx, double cy, int has)
{
    e->started = 1;
    e->now = now;
    e->last_move = now;
    e->has_cursor = has;
    e->cx = cx;
    e->cy = cy;
    e->next_blink = now + rrange(e, 2.0, 4.0);
    e->next_wander = now + WANDER_DELAY;
    cursor_angles(e, &e->yaw, &e->pitch);
    e->yaw = soft_clamp(e->yaw, YAW_MAX);
    e->pitch = soft_clamp(e->pitch, PITCH_MAX);
    e->look_yaw = e->yaw;
    e->look_pitch = e->pitch;
}

int eye_dirty(const Eye *e)
{
    double iris = e->R * sin(IRIS_ANGLE);
    double yaw = e->yaw + e->tremor_yaw, pitch = e->pitch + e->tremor_pitch;
    double moved = fmax(fmax(fabs(yaw - e->drawn[0]), fabs(pitch - e->drawn[1])) * e->R,
                        fmax(fabs(e->open - e->drawn[2]) * e->Bu,
                             fabs(e->pupil - e->drawn[3]) * iris));
    moved = fmax(moved, fabs(e->twitch - e->drawn[5]) * TWITCH_LIFT * e->Bl);
    /* NaN, before the first frame, counts as moved */
    return !(moved < DIRTY_PX) || fabs(e->strain - e->drawn[4]) >= DIRTY_STRAIN ||
           (e->strain == 0 && e->drawn[4] > 0); /* back to the rested picture, exactly */
}

double eye_tick(Eye *e, double now, double cx, double cy, int has_cursor)
{
    if (!isfinite(cx) || !isfinite(cy)) has_cursor = 0; /* a NaN would stick in the springs */
    if (!isfinite(now)) now = e->now;                    /* and a broken clock in the timers */
    if (!e->started) start(e, now, cx, cy, has_cursor);
    double elapsed = now > e->now ? now - e->now : 0;
    double dt = fmin(elapsed, 0.25);
    e->now = now;

    track_cursor(e, now, dt, cx, cy, has_cursor);
    choose_focus(e, now);
    update_lids(e, now, dt);
    double omega = GAZE_OMEGA * (1 - 0.5 * e->drowse) * (1 - 0.3 * e->strain); /* tired: lags */
    spring(&e->yaw, &e->vyaw, e->look_yaw, omega, dt);
    spring(&e->pitch, &e->vpitch, e->look_pitch, omega, dt);
    e->pupil = approach(e->pupil, pupil_target(e), 5.0, dt);
    update_strain(e, now, dt, elapsed);
    update_tremor(e, now);
    return next_wake(e, now);
}
