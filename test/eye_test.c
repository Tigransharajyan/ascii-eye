#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "eye.h"
#include "eye_priv.h"

enum {
    GRID_COLS = 240,
    GRID_ROWS = 63,
    CELL_W = 8,
    CELL_H = 17,
    HZ = 60,
    EYE_SEED = 7,
    BLOODY_R_MIN = 0x60,
    MAX_RESTED_BLOODY = 5,
    MIN_STRAINED_BLOODY = 100,
    CRIMSON_MIN_DELTA = 200,
};

static const double DT = 1.0 / HZ;
static const double CENTER_X = 960.0;
static const double CENTER_Y = 540.0;
static const double TAU = 6.283185307179586;

static const double POINT_PERIOD = 1.5;
static const double POINT_MOVE = 0.35;
static const double POINT_TIME = 60.0;
static const double MAX_POINTING_STRAIN = 0.02;

static const double SWEEP_AMP = 800.0;
static const double SWEEP_HZ = 0.25;
static const double SWEEP_TIME = 10.0;

static const double SHAKE_AMP = 700.0;
static const double SHAKE_HZ = 2.0;
static const double SHAKE_TIME = 6.0;
static const double MIN_SHAKE_STRAIN = 0.9;

static const double RECOVER_EARLY = 1.0;
static const double STRAIN_HOLD_TOL = 0.01;
static const double RECOVER_FULL = 40.0;
static const double RECOVER_MID = 15.0; /* past the sore, trembling part of the recovery */
static const double WAKE_WINDOW = 2.0;
static const double MAX_WAKE_WAIT = 1.5;
static const double REDRAW_WAIT = 0.3;
static const double REST_TIME = 3.0;
static const double BLOODY_RG_RATIO = 2.5;
static const double SETTLE_TIME = 1.0 / 60; /* one tick of rest: the load is still high */
static const double LONG_PAUSE = 600.0;  /* no ticks, e.g. covered by a fullscreen window */
static const double TINY_STRAIN = 0.003; /* below the redraw threshold */
static const double MAX_BUILD_SECONDS = 0.25;
static const double SORE_TIME = 1.0;    /* rest after shaking: still sore */
static const double MIN_TREMOR_PX = 3.0; /* the iris shivers at least this far */
static const double MAX_TREMOR_PX = 32.0; /* four cells */
static const double HOLD_TIME = 12.0;    /* long enough for several twitch slots */
static const double MIN_TWITCH = 0.5;
static const double MILD_STRAIN = 0.55; /* reddened, but not sore yet: the sore point itself */
static const double ACHE_POINT = 0.55;
static const double SLEEP_AFTER = 1.0;
static const double DOZE_OFF = 10.0;

static int g_checks;
static int g_failed;

#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        g_checks++;                                                        \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: FAIL: %s\n", __FILE__, __LINE__, msg); \
            g_failed++;                                                    \
        }                                                                  \
    } while (0)

static Eye *make_eye(const char *theme)
{
    EyeConfig cfg = {.theme = theme, .sleep_after = 0, .seed = EYE_SEED};
    Eye *e = eye_new(GRID_COLS, GRID_ROWS, CELL_W, CELL_H, &cfg);
    CHECK(e != NULL, "eye_new succeeds");
    return e;
}

static double step_still(Eye *e, double *t, double x, double y, double secs)
{
    int n = (int)llround(secs * HZ);
    double wait = 0.0;
    for (int i = 0; i < n; i++) {
        *t += DT;
        wait = eye_tick(e, *t, x, y, 1);
    }
    return wait;
}

static void shake_eye(Eye *e, double *t)
{
    int n = (int)llround(SHAKE_TIME * HZ);
    eye_tick(e, *t, CENTER_X, CENTER_Y, 1);
    for (int i = 0; i < n; i++) {
        *t += DT;
        double x = CENTER_X + SHAKE_AMP * sin(TAU * SHAKE_HZ * (*t));
        eye_tick(e, *t, x, CENTER_Y, 1);
    }
}

static void test_ordinary_pointing(void)
{
    static const double targets[][2] = {
        {120.0, 100.0},  {1800.0, 960.0}, {1760.0, 120.0}, {160.0, 940.0},
        {960.0, 120.0},  {1800.0, 540.0}, {120.0, 540.0},  {960.0, 960.0},
    };
    enum { N_TARGETS = (int)(sizeof targets / sizeof targets[0]) };

    Eye *e = make_eye(NULL);
    if (!e) return;

    double t = 0.0;
    double max_strain = 0.0;
    int n = (int)llround(POINT_TIME * HZ);
    eye_tick(e, t, targets[0][0], targets[0][1], 1);
    for (int i = 0; i < n; i++) {
        t += DT;
        int seg = (int)(t / POINT_PERIOD);
        double phase = t - seg * POINT_PERIOD;
        const double *a = targets[seg % N_TARGETS];
        const double *b = targets[(seg + 1) % N_TARGETS];
        double x = b[0];
        double y = b[1];
        if (phase < POINT_MOVE) {
            double u = phase / POINT_MOVE;
            double s = u * u * (3.0 - 2.0 * u);
            x = a[0] + (b[0] - a[0]) * s;
            y = a[1] + (b[1] - a[1]) * s;
        }
        eye_tick(e, t, x, y, 1);
        if (e->strain > max_strain) max_strain = e->strain;
    }
    printf("test 1 pointing: max_strain = %.6f\n", max_strain);
    CHECK(max_strain < MAX_POINTING_STRAIN, "ordinary pointing keeps strain < 0.02");
    eye_free(e);
}

static void test_slow_sweep(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;

    double t = 0.0;
    double max_strain = 0.0;
    int n = (int)llround(SWEEP_TIME * HZ);
    eye_tick(e, t, CENTER_X, CENTER_Y, 1);
    for (int i = 0; i < n; i++) {
        t += DT;
        double x = CENTER_X + SWEEP_AMP * sin(TAU * SWEEP_HZ * t);
        eye_tick(e, t, x, CENTER_Y, 1);
        if (e->strain > max_strain) max_strain = e->strain;
    }
    printf("test 2 slow sweep: max_strain = %.6f\n", max_strain);
    CHECK(max_strain == 0.0, "slow sweep leaves strain == 0");
    eye_free(e);
}

static void test_shaking(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;

    double t = 0.0;
    shake_eye(e, &t);
    printf("test 3 shaking: strain = %.6f\n", e->strain);
    CHECK(e->strain > MIN_SHAKE_STRAIN, "shaking raises strain > 0.9");
    eye_free(e);
}

static void test_recovery(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;

    double t = 0.0;
    shake_eye(e, &t);
    double s_shake = e->strain;

    step_still(e, &t, CENTER_X, CENTER_Y, RECOVER_EARLY);
    double s_early = e->strain;
    CHECK(s_early >= s_shake - STRAIN_HOLD_TOL, "strain holds steady for first 1.0 s of rest");

    step_still(e, &t, CENTER_X, CENTER_Y, RECOVER_FULL);
    double s_full = e->strain;
    printf("test 4 recovery: s_shake = %.6f, after 1s = %.6f, after +40s = %.6f\n",
           s_shake, s_early, s_full);
    CHECK(s_full == 0.0, "strain clears to 0 after 40 s more rest");
    eye_free(e);
}

static void test_wake_during_recovery(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;

    double t = 0.0;
    shake_eye(e, &t);
    double wait0 = step_still(e, &t, CENTER_X, CENTER_Y, RECOVER_MID);
    CHECK(isfinite(wait0) && wait0 >= 0.0 && wait0 <= MAX_WAKE_WAIT,
          "eye_tick returns finite wait <= 1.5 at 15 s of rest");

    int all_bounded = 1;
    double max_wait = wait0;
    int n = (int)llround(WAKE_WINDOW * HZ);
    for (int i = 0; i < n; i++) {
        t += DT;
        double wait = eye_tick(e, t, CENTER_X, CENTER_Y, 1);
        if (!isfinite(wait) || wait < 0.0 || wait > MAX_WAKE_WAIT) all_bounded = 0;
        if (isfinite(wait) && wait > max_wait) max_wait = wait;
    }
    printf("test 5 wake: max_wait = %.6f, strain = %.6f\n", max_wait, e->strain);
    CHECK(all_bounded && max_wait > 0.0,
          "eye_tick returns positive finite wait <= 1.5 during recovery");
    eye_free(e);
}

static void test_redraw_during_recovery(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;

    EyeCell *grid = malloc((size_t)GRID_COLS * GRID_ROWS * sizeof *grid);
    CHECK(grid != NULL, "grid allocation succeeds");
    if (!grid) {
        eye_free(e);
        return;
    }

    double t = 0.0;
    shake_eye(e, &t);
    step_still(e, &t, CENTER_X, CENTER_Y, RECOVER_MID);
    eye_draw(e, grid);
    CHECK(eye_dirty(e) == 0, "eye_dirty is 0 right after eye_draw");
    step_still(e, &t, CENTER_X, CENTER_Y, REDRAW_WAIT);
    printf("test 6 redraw: dirty = %d, strain = %.6f\n", eye_dirty(e), e->strain);
    CHECK(eye_dirty(e) != 0, "eye_dirty nonzero 0.3 s later during recovery");

    free(grid);
    eye_free(e);
}

static int count_bloody_cells(const EyeCell *grid, int n)
{
    int count = 0;
    for (int i = 0; i < n; i++) {
        if (grid[i].ch == ' ') continue;
        int r = (int)((grid[i].fg >> 16) & 0xff);
        int g = (int)((grid[i].fg >> 8) & 0xff);
        if (r > BLOODY_R_MIN && r > BLOODY_RG_RATIO * g) count++;
    }
    return count;
}

static void test_picture_theme(const char *theme, int red_baseline, EyeCell *grid)
{
    int n_cells = GRID_COLS * GRID_ROWS;
    Eye *rested = make_eye(theme);
    Eye *strained = make_eye(theme);
    if (!rested || !strained) {
        eye_free(rested);
        eye_free(strained);
        return;
    }

    double t_rest = 0.0;
    eye_tick(rested, t_rest, CENTER_X, CENTER_Y, 1);
    step_still(rested, &t_rest, CENTER_X, CENTER_Y, REST_TIME);
    eye_draw(rested, grid);
    int c_rest = count_bloody_cells(grid, n_cells);

    double t_strain = 0.0;
    shake_eye(strained, &t_strain);
    step_still(strained, &t_strain, CENTER_X, CENTER_Y, RECOVER_EARLY);
    eye_draw(strained, grid);
    int c_strain = count_bloody_cells(grid, n_cells);

    printf("test 7 picture (%s): rested = %d, strained = %d\n", theme, c_rest, c_strain);
    char msg[96];
    if (red_baseline) {
        /* Crimson's rested iris already has ~539 red cells; strained adds ~552 on the sclera. */
        snprintf(msg, sizeof msg, "%s: strained adds > %d bloody cells", theme, CRIMSON_MIN_DELTA);
        CHECK(c_strain > c_rest + CRIMSON_MIN_DELTA, msg);
    } else {
        snprintf(msg, sizeof msg, "%s: rested has < %d bloody cells", theme, MAX_RESTED_BLOODY);
        CHECK(c_rest < MAX_RESTED_BLOODY, msg);
        snprintf(msg, sizeof msg, "%s: strained has > %d bloody cells", theme, MIN_STRAINED_BLOODY);
        CHECK(c_strain > MIN_STRAINED_BLOODY, msg);
    }

    eye_free(rested);
    eye_free(strained);
}

static void test_picture(void)
{
    static const struct {
        const char *name;
        int red_baseline;
    } themes[] = {
        {"amber", 0},
        {"matrix", 0},
        {"ice", 0},
        {"crimson", 1},
    };
    EyeCell *grid = malloc((size_t)GRID_COLS * GRID_ROWS * sizeof *grid);
    CHECK(grid != NULL, "grid allocation succeeds");
    if (!grid) return;

    for (size_t i = 0; i < sizeof themes / sizeof themes[0]; i++)
        test_picture_theme(themes[i].name, themes[i].red_baseline, grid);

    free(grid);
}

/* A long gap between ticks right after shaking heals the eye instead of restarting the strain. */
static void test_long_pause_after_shaking(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;
    double t = 0.0;
    shake_eye(e, &t);
    step_still(e, &t, CENTER_X, CENTER_Y, SETTLE_TIME);
    CHECK(e->load > 0.55, "load still high just after shaking"); /* > 0.45 after a 0.25 s step */
    t += LONG_PAUSE;
    eye_tick(e, t, CENTER_X, CENTER_Y, 1);
    CHECK(e->strain == 0.0, "strain clears over a long pause between ticks");
    eye_free(e);
}

/* Tiny and narrow surfaces must not stall building the vessel map. */
static void test_tiny_surfaces(void)
{
    static const int SIZES[][4] = {{1, 1, 8, 19}, {100, 1, 8, 17}, {29, 23, 8, 17}, {3, 40, 58, 117}};
    for (size_t i = 0; i < sizeof SIZES / sizeof SIZES[0]; i++) {
        const int *z = SIZES[i];
        EyeConfig cfg = {.theme = NULL, .sleep_after = 0, .seed = EYE_SEED};
        clock_t c0 = clock();
        Eye *e = eye_new(z[0], z[1], z[2], z[3], &cfg);
        double secs = (double)(clock() - c0) / CLOCKS_PER_SEC;
        CHECK(e != NULL, "eye_new succeeds on a tiny surface");
        CHECK(secs < MAX_BUILD_SECONDS, "eye_new on a tiny surface is quick");
        if (!e) continue;
        EyeCell *grid = calloc((size_t)z[0] * z[1], sizeof *grid);
        double t = 0.0;
        shake_eye(e, &t);
        if (grid) eye_draw(e, grid);
        free(grid);
        eye_free(e);
    }
}

/* Strain that heals back to zero redraws the rested picture, however small it was. */
static void test_tiny_strain_heals_visibly(void)
{
    Eye *e = make_eye(NULL);
    EyeCell *grid = calloc((size_t)GRID_COLS * GRID_ROWS, sizeof *grid);
    if (e && grid) {
        double t = 0.0;
        step_still(e, &t, CENTER_X, CENTER_Y, REST_TIME);
        e->strain = TINY_STRAIN;
        eye_draw(e, grid);
        e->strain = 0.0;
        CHECK(eye_dirty(e) != 0, "eye_dirty once a tiny strain is gone");
    }
    free(grid);
    eye_free(e);
}

/* Keeps the strain where it is: the eye stays strained however long it rests.
 * Returns the share of ticks after which the eye may rest. */
static double hold_strain(Eye *e, double *t, double strain, double secs)
{
    int n = (int)llround(secs * HZ), resting = 0;
    for (int i = 0; i < n; i++) {
        *t += DT;
        e->strain = strain;
        e->last_strained = *t;
        if (eye_tick(e, *t, CENTER_X, CENTER_Y, 1) > 0) resting++;
    }
    return n ? (double)resting / n : 0.0;
}

/* A sore eye shivers while it rests: it animates, and the drawn gaze moves a few pixels. */
static void test_tremor_when_sore(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;
    double t = 0.0;
    shake_eye(e, &t);
    step_still(e, &t, CENTER_X, CENTER_Y, SORE_TIME);
    double lo = INFINITY, hi = -INFINITY, max_wait = 0.0;
    int n = (int)llround(SORE_TIME * HZ);
    for (int i = 0; i < n; i++) {
        t += DT;
        max_wait = fmax(max_wait, eye_tick(e, t, CENTER_X, CENTER_Y, 1));
        double x = e->R * (e->yaw + e->tremor_yaw);
        lo = fmin(lo, x);
        hi = fmax(hi, x);
    }
    printf("test 11 tremor: strain = %.3f, swing = %.2f px\n", e->strain, hi - lo);
    CHECK(max_wait == 0.0, "a sore eye animates every frame");
    CHECK(hi - lo > MIN_TREMOR_PX, "a sore eye shivers by a few pixels");
    CHECK(hi - lo < MAX_TREMOR_PX, "the shiver stays small");
    CHECK(fabs(e->vyaw) < 1e-3 && fabs(e->vpitch) < 1e-3, "the shiver stays out of the gaze spring");
    CHECK(e->tremor_pitch != 0.0, "the shiver is vertical too");

    Eye *twin = make_eye(NULL);
    if (twin) {
        double t2 = 0.0;
        shake_eye(twin, &t2);
        step_still(twin, &t2, CENTER_X, CENTER_Y, 2 * SORE_TIME);
        CHECK(t2 == t && twin->tremor_yaw == e->tremor_yaw && twin->twitch == e->twitch,
              "the same seed trembles the same way");
        eye_free(twin);
    }

    eye_tick(e, NAN, CENTER_X, CENTER_Y, 1);
    eye_tick(e, INFINITY, CENTER_X, CENTER_Y, 1);
    CHECK(e->now == t && isfinite(e->tremor_yaw) && isfinite(e->twitch),
          "a broken clock reading is ignored");
    step_still(e, &t, CENTER_X, CENTER_Y, RECOVER_FULL);
    CHECK(e->strain == 0.0 && e->tremor_yaw == 0.0, "and the eye still heals afterwards");
    eye_free(e);
}

/* Huge clock readings (years of uptime and far beyond) keep the tremor finite. */
static void test_tremor_huge_time(void)
{
    static const double TIMES[] = {1e9, 3e15, 1e19, 1e300};
    for (size_t k = 0; k < sizeof TIMES / sizeof TIMES[0]; k++) {
        Eye *e = make_eye(NULL);
        if (!e) return;
        double t = TIMES[k];
        hold_strain(e, &t, 1.0, SORE_TIME);
        CHECK(isfinite(e->tremor_yaw) && isfinite(e->tremor_pitch) && isfinite(e->twitch),
              "the tremor stays finite at huge times");
        eye_free(e);
    }
}

/* Once the strain falls to the sore point, the trembling picture is replaced by a still one. */
static void test_tremor_fades_out(void)
{
    Eye *e = make_eye(NULL);
    EyeCell *grid = calloc((size_t)GRID_COLS * GRID_ROWS, sizeof *grid);
    if (e && grid) {
        double t = 0.0;
        shake_eye(e, &t);
        int n = (int)llround(RECOVER_FULL * HZ), trembled = 0;
        for (int i = 0; i < n && e->strain > ACHE_POINT; i++) {
            t += DT;
            eye_tick(e, t, CENTER_X, CENTER_Y, 1);
            if (eye_dirty(e)) eye_draw(e, grid);
            if (e->drawn[0] != e->yaw) trembled = 1;
        }
        CHECK(trembled, "the picture trembled while sore");
        double wait = step_still(e, &t, CENTER_X, CENTER_Y, DT);
        if (eye_dirty(e)) eye_draw(e, grid);
        CHECK(e->tremor_yaw == 0.0 && e->twitch == 0.0, "the tremor stops at the sore point");
        CHECK(e->drawn[0] == e->yaw && e->drawn[1] == e->pitch && e->drawn[5] == 0.0,
              "the last picture drawn is still");
        CHECK(wait > 0.0 || e->blink_on, "the eye rests once the tremor stops");
    }
    free(grid);
    eye_free(e);
}

/* At full strain the lower lid twitches now and then, in bursts. */
static void test_twitch(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;
    double t = 0.0;
    step_still(e, &t, CENTER_X, CENTER_Y, REST_TIME);
    double max_twitch = 0.0, still_time = 0.0, lift = 0.0;
    int n = (int)llround(HOLD_TIME * HZ);
    for (int i = 0; i < n; i++) {
        hold_strain(e, &t, 1.0, DT);
        if (e->twitch == 0.0) still_time += DT;
        if (e->twitch > max_twitch) {
            double yu, yl, yl_still;
            eye_lids_at(e, 0, 1.0, &yu, &yl);
            double tw = e->twitch;
            e->twitch = 0.0;
            eye_lids_at(e, 0, 1.0, &yu, &yl_still);
            e->twitch = tw;
            max_twitch = tw;
            lift = yl_still - yl;
        }
    }
    printf("test 12 twitch: max = %.3f, lift = %.1f px, still %.1f of %.0f s\n", max_twitch,
           lift, still_time, HOLD_TIME);
    CHECK(max_twitch > MIN_TWITCH, "the lower lid twitches at full strain");
    CHECK(lift > 0.0, "a twitch pulls the lower lid up");
    CHECK(still_time > HOLD_TIME * 0.3, "twitches come in bursts, not all the time");
    eye_free(e);
}

/* Below the sore point, and once healed, the eye is calm and draws the plain picture. */
static void test_no_tremor_when_mild(void)
{
    Eye *e = make_eye(NULL);
    if (!e) return;
    double t = 0.0;
    step_still(e, &t, CENTER_X, CENTER_Y, REST_TIME);
    double resting = hold_strain(e, &t, MILD_STRAIN, HOLD_TIME);
    CHECK(e->tremor_yaw == 0.0 && e->tremor_pitch == 0.0 && e->twitch == 0.0,
          "a mildly strained eye does not tremble");
    CHECK(resting > 0.5, "a mildly strained eye rests between most frames (blinks aside)");

    shake_eye(e, &t);
    step_still(e, &t, CENTER_X, CENTER_Y, RECOVER_FULL);
    resting = hold_strain(e, &t, 0.0, HOLD_TIME);
    CHECK(e->tremor_yaw == 0.0 && e->tremor_pitch == 0.0 && e->twitch == 0.0,
          "the tremor is gone once the eye heals");
    CHECK(resting > 0.5, "a healed eye rests between most frames (blinks aside)");
    eye_free(e);
}

/* An eye that dozed off does not tremble, so it does not keep the screen busy. */
static void test_no_tremor_asleep(void)
{
    EyeConfig cfg = {.theme = NULL, .sleep_after = SLEEP_AFTER, .seed = EYE_SEED};
    Eye *e = eye_new(GRID_COLS, GRID_ROWS, CELL_W, CELL_H, &cfg);
    CHECK(e != NULL, "eye_new succeeds");
    if (!e) return;
    double t = 0.0;
    hold_strain(e, &t, 1.0, DOZE_OFF); /* trembling, it dozes off */
    double resting = hold_strain(e, &t, 1.0, SORE_TIME);
    CHECK(e->drowse >= 1.0, "the eye dozed off");
    CHECK(e->tremor_yaw == 0.0 && e->tremor_pitch == 0.0 && e->twitch == 0.0,
          "a sleeping eye does not tremble");
    CHECK(resting == 1.0, "a sleeping sore eye rests between all frames");
    eye_free(e);
}

int main(void)
{
    test_ordinary_pointing();
    test_slow_sweep();
    test_shaking();
    test_recovery();
    test_wake_during_recovery();
    test_redraw_during_recovery();
    test_picture();
    test_long_pause_after_shaking();
    test_tiny_surfaces();
    test_tiny_strain_heals_visibly();
    test_tremor_when_sore();
    test_twitch();
    test_no_tremor_when_mild();
    test_no_tremor_asleep();
    test_tremor_huge_time();
    test_tremor_fades_out();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
