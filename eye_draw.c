/* eye_draw.c — turns the eye state into a grid of colored characters.
 * The eyeball is a sphere; the iris is a disc on it, so it foreshortens as the
 * eye turns. Each cell is supersampled and mapped onto a density ramp; the lids,
 * the crease and the line under the eye are drawn on top as line art. */
#include <math.h>
#include <string.h>

#include "eye_priv.h"

#define TAU 6.283185307179586

/* Ordered by measured ink coverage (JetBrains Mono), without the horizontal
 * - and = that turned smooth gradients into stripes. */
static const char RAMP[] = " .:;=+*#%@";
#define RAMP_N ((int)sizeof RAMP - 1)

enum { K_OUT, K_SCLERA, K_IRIS, K_PUPIL, K_GLINT, K_COUNT };

typedef struct {
    double x, y, z;
} V3;

#define GLOW 0.13 /* strength of the iris color on the background around the iris */
#define CORNEA_RIDE 0.55   /* cornea center distance from the eyeball center, in R */
#define CORNEA_RADIUS 0.48 /* in R */

typedef struct {
    V3 g, e1, e2; /* gaze, and the tangent basis of the iris */
    V3 light;
    V3 glint[2]; /* x, y: center on screen relative to the eye center; z: radius */
    double cos_iris, cos_cornea, cos_plain, cos_glow_in, cos_glow_out;
    double ix, iy; /* iris center on screen, relative to the eye center */
} Frame;

typedef struct {
    double L; /* brightness 0..1 */
    Rgb c;
    int kind;
    double fib;
} Sample;

static double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

static V3 norm3(V3 a)
{
    double l = sqrt(dot(a, a));
    return (V3){a.x / l, a.y / l, a.z / l};
}

static V3 cross(V3 a, V3 b)
{
    return (V3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

static double sq(double x) { return x * x; }

/* ---- lids --------------------------------------------------------------- */

/* Lid profiles over s = x / A in [-1, 1]; tabulated once, pow() is costly per frame.
 * Full in the middle; the exponent reaches 1 at the ends, so the corners come to a point
 * instead of a vertical edge. */
static double profile_up(double s)
{
    double q = 1 - s * s, s4 = s * s * s * s;
    return q <= 0 ? 0 : pow(q, 0.62 + 0.38 * s4) * (1 - 0.12 * s);
}

static double profile_low(double s)
{
    double q = 1 - s * s, s4 = s * s * s * s;
    return q <= 0 ? 0 : pow(q, 0.85 + 0.15 * s4) * (1 + 0.16 * s);
}

void eye_build_shapes(Eye *e)
{
    for (int i = 0; i <= SHAPE_N; i++) {
        double s = 2.0 * i / SHAPE_N - 1;
        e->shape_up[i] = (float)profile_up(s);
        e->shape_low[i] = (float)profile_low(s);
    }
}

static double lookup(const float *tab, double s)
{
    if (s <= -1 || s >= 1) return 0;
    double p = (s + 1) * 0.5 * SHAPE_N;
    int i = (int)p;
    if (i >= SHAPE_N) return 0; /* s just below 1 can round up to the last entry */
    return tab[i] + (tab[i + 1] - tab[i]) * (p - i);
}

static double shape_up(const Eye *e, double s) { return lookup(e->shape_up, s); }
static double shape_low(const Eye *e, double s) { return lookup(e->shape_low, s); }

static double tilt(const Eye *e, double s) { return -0.045 * e->A * fmax(-1, fmin(1, s)); }

void eye_lids_at(const Eye *e, double x, double open, double *yu, double *yl)
{
    double s = x / e->A, t = tilt(e, s);
    double fu = shape_up(e, s), fl = shape_low(e, s);
    double look = e->R * sin(e->pitch); /* the upper lid follows the gaze */
    double up = -e->Bu * fu + 0.30 * look * fu + t;
    double low = e->Bl * fl + 0.10 * look * fl + t - TWITCH_LIFT * e->Bl * e->twitch * fl;
    double shut = 0.45 * e->Bl * fl + t;
    *yu = shut + (up - shut) * open;
    *yl = shut + (low - shut) * sqrt(open);
}

static double upper_lid(const Eye *e, double x)
{
    double yu, yl;
    eye_lids_at(e, x, e->open, &yu, &yl);
    return yu;
}

static double lower_lid(const Eye *e, double x)
{
    double yu, yl;
    eye_lids_at(e, x, e->open, &yu, &yl);
    return yl;
}

/* The skin fold above the lid: it follows the lid half way when the lid drops. */
static double crease(const Eye *e, double x)
{
    double yu_open, yl;
    eye_lids_at(e, x, 1.0, &yu_open, &yl);
    double gap = 0.27 * e->Bu * shape_up(e, x / e->A);
    double y = 0.55 * (yu_open - gap) + 0.45 * (upper_lid(e, x) - gap);
    return fmin(y, upper_lid(e, x) - 1.3 * e->cell_h);
}

static double under_eye(const Eye *e, double x)
{
    double s = x / e->A;
    double fl = shape_low(e, s);
    return e->Bl * 1.45 * fl + 0.05 * e->R * sin(e->pitch) * fl + tilt(e, s);
}

static void compute_lids(const Eye *e)
{
    int n = e->cols * SUB_X;
    for (int k = 0; k < n; k++) {
        double x = (k + 0.5) * e->cell_w / SUB_X - e->ex, yu = 0, yl = 0;
        if (fabs(x) < e->A) eye_lids_at(e, x, e->open, &yu, &yl);
        e->lid_up[k] = (float)yu;
        e->lid_low[k] = (float)yl;
    }
}

/* ---- the eyeball -------------------------------------------------------- */

static Frame frame_setup(const Eye *e)
{
    Frame f;
    double yaw = e->yaw + e->tremor_yaw, pitch = e->pitch + e->tremor_pitch;
    double cp = cos(pitch);
    f.g = (V3){sin(yaw) * cp, sin(pitch), cos(yaw) * cp};
    f.e1 = norm3((V3){f.g.z, 0, -f.g.x});
    f.e2 = cross(f.g, f.e1);
    f.light = norm3((V3){-0.22, -0.38, 0.90});
    f.cos_iris = cos(IRIS_ANGLE);
    f.cos_cornea = cos(IRIS_ANGLE * 1.2);
    f.cos_plain = cos(IRIS_ANGLE * 1.2 + 0.05); /* margin: half a cell diagonal */
    f.cos_glow_in = cos(IRIS_ANGLE * 0.95);
    f.cos_glow_out = cos(IRIS_ANGLE * 1.25);
    f.ix = e->R * f.g.x;
    f.iy = e->R * f.g.y;
    /* The cornea is a smaller sphere riding on the eyeball: its reflections move
     * with the gaze, but only about half as far as the iris does. */
    V3 h1 = norm3((V3){-0.30, -0.42, 1}), h2 = norm3((V3){0.26, 0.30, 1});
    double ride = CORNEA_RIDE * e->R, rc = CORNEA_RADIUS * e->R;
    double wet = 1 + 0.35 * e->strain; /* a tired eye waters: bigger reflections */
    f.glint[0] = (V3){ride * f.g.x + rc * h1.x, ride * f.g.y + rc * h1.y, 0.042 * e->R * wet};
    f.glint[1] = (V3){ride * f.g.x + rc * h2.x, ride * f.g.y + rc * h2.y, 0.020 * e->R * wet};
    return f;
}

static void shade_sclera(const Eye *e, const Frame *f, V3 n, Sample *s)
{
    double diff = fmax(0, dot(n, f->light));
    double side = smoothstep(0.40, 0.95, fabs(n.x));
    double p = n.y / (fabs(n.x) + fabs(n.y) + 1e-9); /* pseudo-angle, -1..1 */
    int i = (int)((p + 1) * 0.25 * (FIBER_N - 1)) + (n.x < 0 ? FIBER_N / 2 : 0);
    double vein = smoothstep(0.74, 0.95, e->vein[i & (FIBER_N - 1)]) * side;
    s->kind = K_SCLERA;
    s->L = (0.05 + 0.42 * diff * diff) * (1 - 0.30 * vein);
    s->c = rgb_mix(e->theme->sclera, e->theme->vein, 0.75 * vein);
    if (e->strain <= 0) return;
    double t = acos(fmin(dot(n, f->g), 1)); /* bloodshot: reddest in the corners */
    double red = e->strain * (0.55 + 0.40 * smoothstep(0.55, 1.25, t));
    s->c = rgb_mix(s->c, rgb_mix(e->theme->blood, e->theme->sclera, 0.30), red);
    s->L *= 1 + 0.30 * red; /* inflamed: the sclera shows more */
}

/* atan2 within ~1e-5 rad: the iris texture has 1024 steps per turn anyway. */
static double fast_atan2(double y, double x)
{
    double ax = fabs(x), ay = fabs(y);
    double a = fmin(ax, ay) / (fmax(ax, ay) + 1e-12), s = a * a;
    double r = ((-0.0464964749 * s + 0.15931422) * s - 0.327622764) * s * a + a;
    if (ay > ax) r = TAU / 4 - r;
    if (x < 0) r = TAU / 2 - r;
    return y < 0 ? -r : r;
}

static double iris_light(const Eye *e, double t, double collar_t, int i)
{
    double fib = e->fiber[i];
    double crypt = e->crypt[(i / 2 + (int)(t * 3.0) * 331) & (FIBER_N - 1)];
    double L = 0.40 + 0.60 * fib;
    double mid = smoothstep(0.30, 0.45, t) * (1 - smoothstep(0.70, 0.85, t));
    L *= 1 - 0.55 * smoothstep(0.32, 0.18, crypt) * mid; /* crypts */
    double q = 1 - fmin(sq((t - collar_t) * (1 / 0.06)) * 0.25, 1);
    L += 0.28 * sq(q * q);                               /* collarette, ~exp(-x^2) */
    L *= 1 - 0.80 * smoothstep(0.80, 1.0, t);            /* limbal ring */
    L *= 0.45 + 0.55 * smoothstep(0.0, 0.08, t);         /* pupil ruff */
    return L;
}

static void shade_iris(const Eye *e, const Frame *f, V3 n, double c, Sample *s)
{
    /* angle from the gaze axis: 2 asin(chord / 2), the series is exact enough below 0.5 rad */
    double chord2 = fmax(0, 2 - 2 * c), chord = sqrt(chord2);
    double rho = chord * (1 + chord2 / 24) / IRIS_ANGLE;
    if (rho < e->pupil) {
        s->kind = K_PUPIL;
        s->L = 0;
        s->c = (Rgb){0, 0, 0};
        return;
    }
    const Theme *th = e->theme;
    double t = fmin((rho - e->pupil) / (1 - e->pupil), 1);
    double turn = fast_atan2(dot(n, f->e2), dot(n, f->e1)) / TAU + 0.5; /* 0..1 */
    int a = (int)(turn * FIBER_N) & (FIBER_N - 1);
    int i = (int)(turn * FIBER_N + e->twist[(int)(t * TWIST_N)]) & (FIBER_N - 1);
    double collar_t = e->collar[a];
    Rgb col = rgb_mix(th->iris_in, th->iris_out,
                      smoothstep(collar_t - 0.02, collar_t + 0.30, t));
    s->kind = K_IRIS;
    s->fib = e->fiber[i];
    s->L = clamp01(iris_light(e, t, collar_t, i) * (0.75 + 0.25 * fmax(0, dot(n, f->light))));
    s->c = rgb_mix(col, th->limbal, 0.85 * smoothstep(0.82, 1.0, t));
}

static void add_glints(const Eye *e, const Frame *f, double x, double y, Sample *s)
{
    double k = 0;
    for (int i = 0; i < 2; i++) {
        const V3 *g = &f->glint[i]; /* x, y: center; z: radius */
        double dx = (x - g->x) * (1 / 1.3), dy = y - g->y, d2 = dx * dx + dy * dy;
        if (d2 >= g->z * g->z * 1.21) continue;
        k = fmax(k, 1 - smoothstep(g->z * 0.7, g->z * 1.1, sqrt(d2)));
    }
    if (k <= 0) return;
    s->L += (1 - s->L) * k;
    s->c = rgb_mix(s->c, e->theme->glint, k);
    if (k > 0.5) s->kind = K_GLINT;
}

static double lid_shadow(const Eye *e, double y, double yu, double yl)
{
    double up = smoothstep(0, 0.32 * e->Bu, y - yu);
    double low = smoothstep(0, 0.12 * e->Bl, yl - y);
    return (0.26 + 0.74 * up) * (0.55 + 0.45 * low);
}

static void shade_sample(const Eye *e, const Frame *f, double x, double y, int k, Sample *s)
{
    double yu = e->lid_up[k], yl = e->lid_low[k];
    if (y <= yu || y >= yl) {
        s->kind = K_OUT;
        return;
    }
    double u = x / e->R, v = y / e->R, r2 = u * u + v * v;
    if (r2 >= 0.995) {
        s->kind = K_SCLERA;
        s->L = 0.05;
        s->c = e->theme->sclera;
        return;
    }
    V3 n = {u, v, sqrt(1 - r2)};
    double c = dot(n, f->g);
    if (c > f->cos_iris) shade_iris(e, f, n, c, s);
    else shade_sclera(e, f, n, s);
    if (c > f->cos_cornea) add_glints(e, f, x, y, s);
    s->L *= lid_shadow(e, y, yu, yl);
}

/* A stroke character for a direction (dx, dy), screen y pointing down. */
static uint32_t stroke_char(double dx, double dy)
{
    double a = atan2(-dy, dx);
    if (a < 0) a += TAU / 2;
    double deg = a * 360 / TAU;
    if (deg < 22 || deg > 158) return '-';
    if (deg > 66 && deg < 114) return '|';
    return deg < 90 ? '/' : '\\';
}

static uint32_t cell_char(const Eye *e, const Frame *f, const int *counts, double L,
                          double fib, int r, int c)
{
    const int N = SUB_X * SUB_Y;
    if (counts[K_PUPIL] * 2 > N && !counts[K_GLINT]) return ' ';
    double dx = (c + 0.5) * e->cell_w - e->ex - f->ix;
    double dy = (r + 0.5) * e->cell_h - e->ey - f->iy;
    if (counts[K_IRIS] == N && fib > 0.60 && L > 0.30) return stroke_char(dx, dy); /* radial fibers */
    /* static per-cell noise: breaks flat bands without flickering */
    double dither = (eye_hash((uint32_t)c, (uint32_t)r, 0x5eed) & 255) / 256.0 - 0.5;
    if (counts[K_SCLERA] == N) { /* a quiet stipple, so the iris stands out */
        double v = L + 0.06 * dither;
        return v > 0.30 ? ';' : v > 0.20 ? ':' : v > 0.10 ? '.' : ' ';
    }

    int i = (int)(L * (RAMP_N - 1) + 0.5 + 0.8 * dither);
    return (uint32_t)RAMP[i < 0 ? 0 : (i >= RAMP_N ? RAMP_N - 1 : i)];
}

static int outside_opening(const Eye *e, int r, int c)
{
    double top = r * e->cell_h - e->ey, bottom = top + e->cell_h;
    for (int i = 0; i < SUB_X; i++) {
        int k = c * SUB_X + i;
        if (bottom > e->lid_up[k] && top < e->lid_low[k]) return 0;
    }
    return 1;
}

/* A cell of plain sclera, clear of the lids and the cornea, is smooth: one sample is enough. */
static int plain_sclera(const Eye *e, const Frame *f, int r, int c, Sample *s)
{
    int k = c * SUB_X;
    double top = r * e->cell_h - e->ey, bottom = top + e->cell_h;
    for (int i = 0; i < SUB_X; i++)
        if (top <= e->lid_up[k + i] || bottom >= e->lid_low[k + i]) return 0;
    double x = (c + 0.5) * e->cell_w - e->ex, y = top + 0.5 * e->cell_h;
    double u = x / e->R, v = y / e->R, r2 = u * u + v * v;
    if (r2 >= 0.995) return 0;
    V3 n = {u, v, sqrt(1 - r2)};
    if (dot(n, f->g) > f->cos_plain) return 0;
    shade_sclera(e, f, n, s);
    s->L *= lid_shadow(e, y, e->lid_up[k], e->lid_low[k]);
    return 1;
}

/* How flushed the sclera behind a cell is, 0..1: a strained eye reddens from the corners. */
static double flush(const Eye *e, const Frame *f, int r, int c)
{
    double u = ((c + 0.5) * e->cell_w - e->ex) / e->R, v = ((r + 0.5) * e->cell_h - e->ey) / e->R;
    double r2 = u * u + v * v;
    if (r2 >= 1) return e->strain;
    double cg = u * f->g.x + v * f->g.y + sqrt(1 - r2) * f->g.z;
    return e->strain * (0.30 + 0.70 * smoothstep(0.55, 1.25, acos(fmin(cg, 1))));
}

/* 1 under the iris, fading out across the limbus; follows the iris as it foreshortens. */
static double iris_glow(const Eye *e, const Frame *f, int r, int c)
{
    double u = ((c + 0.5) * e->cell_w - e->ex) / e->R, v = ((r + 0.5) * e->cell_h - e->ey) / e->R;
    double r2 = u * u + v * v;
    if (r2 >= 1) return 0;
    double cg = u * f->g.x + v * f->g.y + sqrt(1 - r2) * f->g.z;
    return smoothstep(f->cos_glow_out, f->cos_glow_in, cg);
}

static void shade_cell(const Eye *e, const Frame *f, int r, int c, EyeCell *cell)
{
    const int N = SUB_X * SUB_Y;
    int counts[K_COUNT] = {0};
    double sum_l = 0, sum_fib = 0;
    Rgb sum = {0, 0, 0};
    Sample one;
    if (outside_opening(e, r, c)) return;
    if (plain_sclera(e, f, r, c, &one)) {
        counts[K_SCLERA] = N;
        sum_l = one.L * N;
        sum = (Rgb){one.c.r * N, one.c.g * N, one.c.b * N};
    } else {
        for (int j = 0; j < SUB_Y; j++) {
            double y = (r + (j + 0.5) / SUB_Y) * e->cell_h - e->ey;
            for (int i = 0; i < SUB_X; i++) {
                int k = c * SUB_X + i;
                Sample s = {.fib = 0};
                shade_sample(e, f, (k + 0.5) * e->cell_w / SUB_X - e->ex, y, k, &s);
                counts[s.kind]++;
                if (s.kind == K_OUT) continue;
                sum_l += s.L;
                sum.r += s.c.r, sum.g += s.c.g, sum.b += s.c.b;
                if (s.kind == K_IRIS) sum_fib += s.fib;
            }
        }
    }
    int inside = N - counts[K_OUT];
    if (!inside) return;
    double L = clamp01(sum_l / N);
    Rgb col = {sum.r / inside, sum.g / inside, sum.b / inside};
    cell->fg = rgb_pack(col, 0.30 + 0.85 * L);
    cell->ch = cell_char(e, f, counts, L, sum_fib / N, r, c);
    if (inside * 2 < N) return; /* mostly behind a lid: keep the backdrop's background */
    cell->bg = e->theme->bg_eye;
    if (e->strain > 0 && counts[K_SCLERA] == inside)
        cell->bg = rgb_pack(rgb_mix(rgb_unpack(cell->bg), e->theme->blood, 0.20 * flush(e, f, r, c)), 1);
    double glow = GLOW * iris_glow(e, f, r, c) * (1 - (double)counts[K_PUPIL] / N);
    if (glow > 0.004) /* a soft halo of iris color, none inside the pupil */
        cell->bg = rgb_pack(rgb_mix(rgb_unpack(cell->bg),
                                    counts[K_IRIS] * 2 >= N ? col : e->theme->iris_out, glow), 1);
}

/* ---- line art ----------------------------------------------------------- */

static void put(const Eye *e, EyeCell *grid, int r, int c, uint32_t ch, uint32_t fg)
{
    if (r < 0 || r >= e->rows || c < 0 || c >= e->cols) return;
    EyeCell *cell = &grid[r * e->cols + c];
    cell->ch = ch;
    cell->fg = fg;
}

/* Full-width strokes at three heights within a cell, as fractions of its height. */
static const struct {
    uint32_t ch;
    double y;
} STROKES[] = {{0x203E, 0.19}, {0x2014, 0.58}, {'_', 0.86}};

/* Which side of a line holds the eye's opening; a stroke would hide what it covers there. */
enum { OPEN_NONE, OPEN_ABOVE, OPEN_BELOW };
#define HIDE_COST 0.2 /* rows of position error worth trading for one cell of hidden eye */

/* Places a near-flat line at y (in rows): the stroke closest to y, preferring a cell
 * that shows nothing of the eye. */
static void put_flat(const Eye *e, EyeCell *grid, int c, double y, int open, uint32_t fg)
{
    int best_r = 0;
    uint32_t best_ch = '_';
    double best = INFINITY;
    for (int r = (int)floor(y) - 1; r <= (int)floor(y) + 1; r++) {
        double hidden = open == OPEN_BELOW ? clamp01(r + 1 - y)
                        : open == OPEN_ABOVE ? clamp01(y - r)
                                             : 0;
        for (int i = 0; i < 3; i++) {
            double cost = fabs(r + STROKES[i].y - y) + HIDE_COST * hidden;
            if (cost < best) {
                best = cost;
                best_r = r;
                best_ch = STROKES[i].ch;
            }
        }
    }
    put(e, grid, best_r, c, best_ch, fg);
}

/* One character per column along y = fn(x), for |x| < smax * A. */
static void draw_curve(const Eye *e, EyeCell *grid, double (*fn)(const Eye *, double),
                       double smax, int open, Rgb col, double k)
{
    int c0 = (int)floor((e->ex - e->A * smax) / e->cell_w);
    int c1 = (int)ceil((e->ex + e->A * smax) / e->cell_w);
    for (int c = c0; c <= c1; c++) {
        double xl = c * e->cell_w - e->ex, xc = xl + 0.5 * e->cell_w;
        double s = fabs(xc) / e->A;
        if (s >= smax) continue;
        uint32_t fg = rgb_pack(col, k * (1 - 0.6 * smoothstep(smax * 0.7, smax, s)));
        double yl = (e->ey + fn(e, xl)) / e->cell_h;
        double ym = (e->ey + fn(e, xc)) / e->cell_h;
        double yr = (e->ey + fn(e, xl + e->cell_w)) / e->cell_h;
        double slope = yr - yl;
        if (fabs(slope) < 0.6) {
            put_flat(e, grid, c, ym, open, fg);
            continue;
        }
        uint32_t ch = fabs(slope) > 3.0 ? '|' : (slope < 0 ? '/' : '\\');
        int top = (int)floor(fmin(yl, yr)), bot = (int)floor(fmax(yl, yr));
        for (int r = top; r <= bot && r - top < 6; r++) put(e, grid, r, c, ch, fg);
    }
}

static void draw_line_art(const Eye *e, EyeCell *grid)
{
    const Theme *th = e->theme;
    double s = e->strain; /* sore red rims, puffy bags under a tired eye */
    draw_curve(e, grid, under_eye, 0.55 + 0.15 * s, OPEN_NONE,
               rgb_mix(th->crease, th->blood, 0.35 * s), 0.45 + 0.15 * s);
    draw_curve(e, grid, lower_lid, 1.0, OPEN_ABOVE, rgb_mix(th->lid, th->blood, 0.60 * s), 0.75);
    draw_curve(e, grid, crease, 0.62, OPEN_NONE, th->crease, 0.75);
    draw_curve(e, grid, upper_lid, 1.0, OPEN_BELOW, rgb_mix(th->lid, th->blood, 0.35 * s), 1.15);
}

/* ---- backdrop ----------------------------------------------------------- */

uint32_t eye_hash(uint32_t a, uint32_t b, uint32_t seed)
{
    uint32_t h = a * 0x8da6b343u ^ b * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

static void backdrop_cell(const Eye *e, int r, int c, uint32_t seed, EyeCell *cell)
{
    static const char DUST[] = ".'`:,";
    const Theme *th = e->theme;
    cell->ch = ' ';
    cell->fg = th->bg;
    cell->bg = th->bg;
    double x = ((c + 0.5) * e->cell_w - e->ex) / (e->A * 1.30);
    double y = ((r + 0.5) * e->cell_h - e->ey) / (e->A * 0.80);
    double d = sqrt(x * x + y * y);
    double ring = 0.5 + 0.5 * cos(d * TAU * 3.0);
    double halo = exp(-sq((d - 1.25) / 0.6));
    double density = (0.30 * halo * (0.25 + 0.75 * ring * ring) + 0.010) * smoothstep(0.80, 0.98, d);
    uint32_t h = eye_hash((uint32_t)c, (uint32_t)r, seed);
    if ((h & 0xffff) / 65536.0 >= density) return;
    cell->ch = (uint32_t)DUST[(h >> 16) % (sizeof DUST - 1)];
    cell->fg = rgb_pack(th->haze, (0.35 + 0.65 * halo) * (0.6 + 0.5 * (h >> 24) / 255.0));
}

void eye_build_backdrop(Eye *e)
{
    uint32_t seed = (uint32_t)(e->rng >> 32);
    for (int r = 0; r < e->rows; r++)
        for (int c = 0; c < e->cols; c++)
            backdrop_cell(e, r, c, seed, &e->backdrop[r * e->cols + c]);
}

/* ---- entry -------------------------------------------------------------- */

void eye_draw(Eye *e, EyeCell *grid)
{
    e->drawn[0] = e->yaw + e->tremor_yaw;
    e->drawn[1] = e->pitch + e->tremor_pitch;
    e->drawn[2] = e->open;
    e->drawn[3] = e->pupil;
    e->drawn[4] = e->strain;
    e->drawn[5] = e->twitch;
    memcpy(grid, e->backdrop, (size_t)e->cols * e->rows * sizeof *grid);
    compute_lids(e);
    Frame f = frame_setup(e);
    int r0 = (int)floor((e->ey - e->Bu * 1.2 - 0.32 * e->R) / e->cell_h) - 1;
    int r1 = (int)ceil((e->ey + e->Bl * 1.2 + 0.12 * e->R) / e->cell_h) + 1;
    int c0 = (int)floor((e->ex - e->A) / e->cell_w);
    int c1 = (int)ceil((e->ex + e->A) / e->cell_w);
    if (r0 < 0) r0 = 0;
    if (r1 > e->rows) r1 = e->rows;
    if (c0 < 0) c0 = 0;
    if (c1 > e->cols) c1 = e->cols;
    for (int r = r0; r < r1; r++)
        for (int c = c0; c < c1; c++) shade_cell(e, &f, r, c, &grid[r * e->cols + c]);
    eye_draw_vessels(e, (double[3]){f.e1.x, f.e1.y, f.e1.z}, (double[3]){f.e2.x, f.e2.y, f.e2.z},
                     (double[3]){f.g.x, f.g.y, f.g.z}, grid);
    draw_line_art(e, grid);
}
