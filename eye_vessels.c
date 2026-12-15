/* eye_vessels.c — the blood vessels of a strained eye.
 * They are grown once as random walks on the eyeball and kept as polylines in the gaze
 * frame, so they turn with the eye. Every point knows the strain at which it turns red:
 * trunks redden first at the far corners and creep toward the iris as the strain grows,
 * their branches and capillaries follow.
 * Each frame the visible vessels are projected and drawn like the lids are: one stroke
 * per cell, picked by the run of the line through the cell and by where in the cell it
 * lies, so a gentle meander reads as ‾—_ rather than a saw of slashes.
 *
 * A point at angle t from the gaze axis g and turn p around it is
 *   cos t * g + sin t * (cos p * e1 + sin p * e2),
 * with e1, e2 the tangent basis of the iris (eye_draw.c). A vessel heading h moves
 * toward the axis by cos h and around it, toward growing p, by sin h. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "eye_priv.h"

#define TAU 6.283185307179586

#define STEP 0.005     /* rad of arc between the points of a vessel */
#define TRUNKS 18      /* vessels that come in from under the lids and the corners */
#define STEEPEST 1.2   /* rad off the way to the iris: steeper would stand on end as | */
#define TUCKED 0.25    /* rad: a trunk starts this far behind the edge of the open eye */
#define DEPTH 3        /* branch generations */
#define MAX_POINTS 65536
#define MAX_PENDING 512 /* branches waiting to grow */
#define LIMBUS (IRIS_ANGLE * 1.12) /* vessels stop short of the iris, rad from the axis */
#define FADE 0.08      /* strain over which a point turns from clear to red */
#define MIN_RUN 0.25   /* of a cell width: a shorter run of a line through a cell is left out */
#define STROKE_W 0.35  /* vessels at least this heavy are drawn as lines, thinner ones as dots */
#define GLOW_FG 0.85   /* how far the sclera's stipple next to a vessel turns to blood */
#define GLOW_BG 0.30   /* how far the background under and around a vessel turns to blood */

/* Full-width strokes at three heights within a cell, as in the lid line art. */
static const struct {
    uint32_t ch;
    double y;
} FLAT[] = {{0x203E, 0.19}, {0x2014, 0.58}, {'_', 0.86}};

typedef struct {
    double t, p, heading; /* position, rad; heading, rad (0: toward the iris) */
    double weight;        /* 1: a trunk at the rim .. a thin capillary */
    double taper;         /* weight lost per rad of arc */
    double level;         /* strain at which it reddens here */
    double slope;         /* a branch: growth of level per rad of arc */
    double rim, span;     /* a trunk: level where it comes into view, and its rise to the iris */
    double in_view;       /* a trunk: rad from the axis where it comes into view */
    double length;        /* rad of arc left */
    int depth;
} Vessel;

typedef struct {
    Eye *e;
    uint64_t rng;
    VesselPt *pt;
    int n, cap;
    Vessel pending[MAX_PENDING];
    int n_pending;
} Gen;

static double rnd(Gen *g)
{
    uint64_t x = g->rng; /* xorshift64*, as in eye.c */
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    g->rng = x;
    return (double)((x * 0x2545F4914F6CDD1DULL) >> 11) / 9007199254740992.0;
}

static double rrange(Gen *g, double a, double b) { return a + (b - a) * rnd(g); }

/* ---- growing ------------------------------------------------------------ */

static int push_point(Gen *g, const Vessel *v, int first)
{
    if (g->n == g->cap) {
        if (g->cap >= MAX_POINTS) return 0; /* enough vessels: the rest stay clear */
        int cap = g->cap ? g->cap * 2 : 4096;
        VesselPt *pt = realloc(g->pt, (size_t)cap * sizeof *pt);
        if (!pt) return -1;
        g->pt = pt;
        g->cap = cap;
    }
    double s = sin(v->t);
    g->pt[g->n++] = (VesselPt){
        .a = (float)(s * cos(v->p)),
        .b = (float)(s * sin(v->p)),
        .c = (float)cos(v->t),
        .level = (float)v->level,
        .weight = (float)v->weight,
        .first = (uint8_t)first,
    };
    return 1;
}

static void fork_branch(Gen *g, const Vessel *v)
{
    if (g->n_pending == MAX_PENDING) return;
    Vessel b = *v;
    b.depth++;
    double spread = b.depth > 1 ? rrange(g, 0.6, 1.3) : rrange(g, 0.4, 0.9); /* capillaries roam */
    b.heading = v->heading + (rnd(g) < 0.5 ? -1 : 1) * spread;
    /* a branch is a lesser vessel; past that, capillaries */
    b.weight = v->weight * (b.depth == 1 ? rrange(g, 0.70, 0.85) : rrange(g, 0.40, 0.60));
    b.length = rrange(g, 0.06, 0.30) / b.depth;
    b.taper = 0.35 * b.weight / b.length; /* thins by a third by its tip */
    b.level = v->level + rrange(g, 0.04, 0.15);
    b.slope = rrange(g, 0.6, 1.4);
    g->pending[g->n_pending++] = b;
}

/* Walks one vessel to its end, queueing its branches. -1 on OOM. */
static int grow(Gen *g, Vessel v)
{
    static const double BRANCH_RATE[DEPTH + 1] = {6, 6, 5, 0}; /* forks per rad of arc */
    /* tortuous, like a dilated vessel: a broad meander and a fine kink on top of it */
    double wave = rrange(g, 0, TAU), wave_k = TAU / rrange(g, 0.10, 0.20);
    double wave_a = rrange(g, 0.50, 0.95);
    double kink = rrange(g, 0, TAU), kink_k = TAU / rrange(g, 0.035, 0.06);
    double kink_a = rrange(g, 0.10, 0.22), drift = 0;
    double pull = v.depth == 0 ? 3.0 : v.depth == 1 ? 1.5 : 0.6; /* trunks head for the iris */
    for (double s = 0; s < v.length; s += STEP) {
        if (v.t < LIMBUS || v.t > TAU / 2 - 0.2 || v.level >= 1) break;
        int ok = push_point(g, &v, s == 0);
        if (ok <= 0) return ok;
        double h = v.heading + wave_a * sin(wave) + kink_a * sin(kink);
        h = STEEPEST * tanh(h / STEEPEST);
        /* The heading is meant as seen from the front, where the sphere foreshortens the
         * way out by cos t: a vessel near a corner that strays sideways at all would stand
         * on end. So the sideways step shrinks with it. */
        double side = sin(h) * fmax(cos(v.t), 0.15), toward = cos(h);
        double len = STEP / hypot(side, toward);
        v.t -= len * toward;
        v.p += len * side / fmax(sin(v.t), 0.05);
        wave += STEP * wave_k;
        kink += STEP * kink_k;
        drift = 0.97 * drift + rrange(g, -1, 1) * 0.6;
        v.heading += STEP * (drift * 2 - pull * v.heading);
        if (v.depth) v.level += STEP * v.slope;
        else /* a trunk reddens from the corners in, however it wanders */
            v.level = v.rim + v.span * clamp01((v.in_view - v.t) / (v.in_view - LIMBUS));
        v.weight = fmax(v.weight - STEP * v.taper, 0.15);
        if (rnd(g) < BRANCH_RATE[v.depth] * STEP) fork_branch(g, &v);
    }
    return 0;
}

/* Where a trunk comes into view of an eye that looks straight ahead: a point on the edge
 * of a lid, more often toward the corners. Returns 0 where that lid edge covers the iris. */
static int edge_point(Gen *g, int i, double *t, double *p)
{
    const Eye *e = g->e;
    double r = rnd(g), s = (i % 2 ? 1 : -1) * (1 - 0.85 * r * r);
    double x = s * e->A, yu, yl;
    eye_lids_at(e, x * 0.999, 1.0, &yu, &yl); /* fully open, the gaze level */
    double u = x / e->R, v = (rnd(g) < 0.5 ? yu : yl) / e->R, r2 = u * u + v * v;
    if (r2 >= 1) return 0;
    *t = acos(sqrt(1 - r2));
    *p = atan2(v, u);
    return *t > LIMBUS + 0.12;
}

static Vessel trunk(Gen *g, int i)
{
    double edge = 0, p = 0;
    for (int tries = 0; tries < 16 && !edge_point(g, i, &edge, &p); tries++) {}
    if (edge <= LIMBUS + 0.12) edge = 1.2, p = i % 2 ? 0 : TAU / 2; /* a corner, then */
    double t = fmin(edge + TUCKED, TAU / 2 - 0.3);
    double rim = rrange(g, 0.0, 0.12), at_iris = rrange(g, 0.40, 0.80);
    double reach = (t - LIMBUS) * 1.5; /* the path wanders: longer than the straight way */
    double weight = rrange(g, 0.8, 1.0);
    return (Vessel){
        .t = t,
        .p = remainder(p, TAU),
        .heading = rrange(g, -0.3, 0.3),
        .weight = weight,
        .taper = 0.45 * weight / reach,
        .level = rim,
        .rim = rim,
        .span = at_iris - rim,
        .in_view = edge,
        .length = reach * 2, /* on until the limbus */
        .depth = 0,
    };
}

int eye_build_vessels(Eye *e)
{
    size_t cells = (size_t)e->cols * e->rows;
    e->vessel_acc = calloc(cells, sizeof *e->vessel_acc);
    e->vessel_touched = malloc(cells * sizeof *e->vessel_touched);
    Gen *g = calloc(1, sizeof *g);
    if (!e->vessel_acc || !e->vessel_touched || !g) {
        free(g);
        return -1;
    }
    /* its own random stream: the vessels do not shift the blinks and saccades of a seed */
    g->e = e;
    g->rng = e->rng ^ 0xB10D5EEDF00DULL;
    if (!g->rng) g->rng = 1;
    int rc = 0;
    for (int i = 0; i < TRUNKS && rc == 0; i++) {
        rc = grow(g, trunk(g, i));
        while (rc == 0 && g->n_pending > 0) rc = grow(g, g->pending[--g->n_pending]);
    }
    e->vessel = g->pt;
    e->n_vessel = g->n;
    free(g);
    return rc;
}

/* ---- drawing ------------------------------------------------------------ */

/* Adds the stretch of a vessel from (x0, y0) to (x1, y1), grid pixels, to the cell it lies in. */
static void add_piece(Eye *e, double x0, double y0, double x1, double y1, double weight)
{
    double dx = x1 - x0, dy = y1 - y0, len = hypot(dx, dy);
    double mx = 0.5 * (x0 + x1), my = 0.5 * (y0 + y1);
    if (len < 1e-6 || mx < 0 || my < 0) return;
    int c = (int)(mx / e->cell_w), r = (int)(my / e->cell_h);
    int k = (int)(mx * SUB_X / e->cell_w);
    if (c >= e->cols || r >= e->rows) return;
    if (my - e->ey <= e->lid_up[k] || my - e->ey >= e->lid_low[k]) return; /* under a lid */
    int i = r * e->cols + c;
    VesselAcc *a = &e->vessel_acc[i];
    if (a->len == 0 && a->glow == 0) e->vessel_touched[e->n_touched++] = i;
    a->len += (float)len;
    a->c2 += (float)((dx * dx - dy * dy) / len); /* doubled angle: a line has no direction */
    a->s2 += (float)(2 * dx * dy / len);
    a->y += (float)((my / e->cell_h - r) * len);
    if (weight > a->weight) a->weight = (float)weight;
}

/* The same for a stretch that may cross cells (big eye, small font): in pieces of at most
 * half a cell, each to its own cell. */
static void add_run(Eye *e, double x0, double y0, double x1, double y1, double weight)
{
    double span = fmax(fabs(x1 - x0) / e->cell_w, fabs(y1 - y0) / e->cell_h);
    int n = (int)fmin(ceil(span * 2), 64);
    if (n <= 1) {
        add_piece(e, x0, y0, x1, y1, weight);
        return;
    }
    for (int i = 0; i < n; i++) {
        double a = (double)i / n, b = (double)(i + 1) / n;
        add_piece(e, x0 + (x1 - x0) * a, y0 + (y1 - y0) * a, x0 + (x1 - x0) * b,
                  y0 + (y1 - y0) * b, weight);
    }
}

/* The stroke for a line through a cell: angle, screen y down; y: its height in the cell, 0..1. */
static uint32_t vessel_char(const Eye *e, double angle, double y)
{
    double rows_per_col = tan(angle) * e->cell_w / e->cell_h;
    if (fabs(rows_per_col) > 3.0) return '|';
    if (fabs(rows_per_col) >= 0.6) return rows_per_col > 0 ? '\\' : '/';
    int best = 0;
    for (int i = 1; i < 3; i++)
        if (fabs(FLAT[i].y - y) < fabs(FLAT[best].y - y)) best = i;
    return FLAT[best].ch;
}

/* Over the iris, vessels stay hidden: they end at the limbus, but a cell is coarse. */
static int over_iris(const Eye *e, const double g[3], int r, int c)
{
    double u = ((c + 0.5) * e->cell_w - e->ex) / e->R, v = ((r + 0.5) * e->cell_h - e->ey) / e->R;
    double r2 = u * u + v * v;
    if (r2 >= 1) return 0;
    return u * g[0] + v * g[1] + sqrt(1 - r2) * g[2] > cos(IRIS_ANGLE * 1.08);
}

/* Spreads a soft glow from every cell a vessel crosses onto its neighbours: two columns
 * each way, a row each way (cells are about twice as tall as wide). */
static void spread_glow(Eye *e)
{
    static const float KERNEL[3][5] = {
        {0.15f, 0.35f, 0.50f, 0.35f, 0.15f},
        {0.35f, 0.75f, 1.00f, 0.75f, 0.35f},
        {0.15f, 0.35f, 0.50f, 0.35f, 0.15f},
    };
    int n = e->n_touched;
    for (int j = 0; j < n; j++) {
        int i = e->vessel_touched[j], r = i / e->cols, c = i % e->cols;
        float w = e->vessel_acc[i].weight;
        if (w < STROKE_W || e->vessel_acc[i].len < MIN_RUN * e->cell_w) continue; /* lines glow */
        for (int dr = -1; dr <= 1; dr++) {
            for (int dc = -2; dc <= 2; dc++) {
                int rr = r + dr, cc = c + dc;
                if (rr < 0 || rr >= e->rows || cc < 0 || cc >= e->cols) continue;
                VesselAcc *a = &e->vessel_acc[rr * e->cols + cc];
                float glow = w * KERNEL[dr + 1][dc + 2];
                if (glow <= 0) continue;
                if (a->len == 0 && a->glow == 0) e->vessel_touched[e->n_touched++] = rr * e->cols + cc;
                if (glow > a->glow) a->glow = glow;
            }
        }
    }
}

/* A cell of open sclera, off the iris: as in shade_cell, most of its samples clear of the lids. */
static int open_sclera(const Eye *e, const double g[3], int r, int c)
{
    int open = 0;
    for (int j = 0; j < SUB_Y; j++) {
        double y = (r + (j + 0.5) / SUB_Y) * e->cell_h - e->ey;
        for (int i = 0; i < SUB_X; i++) {
            int k = c * SUB_X + i;
            open += y > e->lid_up[k] && y < e->lid_low[k];
        }
    }
    return open * 2 >= SUB_X * SUB_Y && !over_iris(e, g, r, c);
}

static void put_vessel(Eye *e, const double g[3], int i, EyeCell *cell)
{
    VesselAcc a = e->vessel_acc[i];
    memset(&e->vessel_acc[i], 0, sizeof a);
    int r = i / e->cols, c = i % e->cols;
    if (!open_sclera(e, g, r, c)) return;
    const Theme *th = e->theme;
    Rgb deep = rgb_mix(th->blood, (Rgb){0, 0, 0}, 0.55);
    cell->bg = rgb_pack(rgb_mix(rgb_unpack(cell->bg), deep, GLOW_BG * a.glow), 1);
    if (a.len < MIN_RUN * e->cell_w) { /* next to a vessel: the stipple reddens */
        Rgb fg = rgb_unpack(cell->fg);
        double lum = fmax(fg.r, fmax(fg.g, fg.b));
        cell->fg = rgb_pack(rgb_mix(fg, rgb_mix((Rgb){0, 0, 0}, th->blood, lum), GLOW_FG * a.glow), 1);
        return;
    }
    double w = a.weight;
    Rgb pink = rgb_mix(th->blood, th->sclera, 0.45);
    if (w < STROKE_W) { /* a capillary: a trail of red dots through the stipple */
        if (cell->ch == ' ') cell->ch = '.';
        cell->fg = rgb_pack(rgb_mix(pink, th->blood, 0.5), 0.35 + 0.8 * w);
        return;
    }
    cell->ch = vessel_char(e, 0.5 * atan2(a.s2, a.c2), a.y / a.len);
    /* trunks: deep and saturated; branches: fainter, pinker */
    cell->fg = rgb_pack(rgb_mix(pink, th->blood, 0.35 + 0.65 * w), 0.55 + 0.50 * w);
}

void eye_draw_vessels(Eye *e, const double e1[3], const double e2[3], const double g[3],
                      EyeCell *grid)
{
    if (e->strain <= 0) return;
    e->n_touched = 0;
    double px = 0, py = 0;
    int prev = 0; /* the previous point is drawable */
    for (int i = 0; i < e->n_vessel; i++) {
        const VesselPt *p = &e->vessel[i];
        double vis = clamp01((e->strain - p->level) / FADE);
        double z = p->a * e1[2] + p->b * e2[2] + p->c * g[2];
        double x = e->ex + e->R * (p->a * e1[0] + p->b * e2[0] + p->c * g[0]);
        double y = e->ey + e->R * (p->a * e1[1] + p->b * e2[1] + p->c * g[1]);
        int ok = vis > 0 && z > 0.05; /* reddened, and on the near side of the eyeball */
        if (ok && prev && !p->first) add_run(e, px, py, x, y, p->weight * vis);
        px = x;
        py = y;
        prev = ok;
    }
    spread_glow(e);
    for (int j = 0; j < e->n_touched; j++)
        put_vessel(e, g, e->vessel_touched[j], &grid[e->vessel_touched[j]]);
}
