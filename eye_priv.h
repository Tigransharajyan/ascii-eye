/* eye_priv.h — internals shared by eye.c (simulation) and eye_draw.c (picture). */
#ifndef EYE_PRIV_H
#define EYE_PRIV_H

#include "eye.h"

#define FIBER_N 1024    /* angular resolution of the iris texture, power of two */
#define SUB_X 2         /* samples per cell, horizontally */
#define SUB_Y 2         /* samples per cell, vertically */
#define IRIS_ANGLE 0.40 /* angular radius of the iris on the eyeball, rad */
#define SHAPE_N 2048    /* resolution of the tabulated lid profiles */
#define TWIST_N 256     /* resolution of the tabulated fiber twist */
#define TWITCH_LIFT 0.16 /* how far a twitch pulls the lower lid up, of its height */
#define EYE_DRAWN_N 6

typedef struct {
    float r, g, b;
} Rgb;

/* A point of a blood vessel on the unit eyeball, in the gaze frame (e1, e2, g). */
typedef struct {
    float a, b, c;
    float level;   /* strain at which it turns red */
    float weight;  /* 1: a trunk at the rim .. a thin capillary by the iris */
    uint8_t first; /* starts a new vessel */
} VesselPt;

/* The vessels crossing one cell in a frame: their length, doubled-angle direction,
 * length-weighted height in the cell, the heaviest of them, and the glow of vessels
 * nearby. */
typedef struct {
    float len, c2, s2, y, weight, glow;
} VesselAcc;

typedef struct {
    const char *name;
    uint32_t bg, bg_eye;
    Rgb sclera, vein, iris_in, iris_out, limbal, lid, lash, crease, glint, haze;
    Rgb blood; /* a strained eye: vessels, flushed sclera, sore lids */
} Theme;

struct Eye {
    /* geometry, pixels */
    int cols, rows, cell_w, cell_h;
    double ex, ey;    /* eye center */
    double A, Bu, Bl; /* half width of the opening, upper and lower lid height */
    double R;         /* eyeball radius */
    double view_dist; /* distance from the eye to the plane the cursor lives in */

    const Theme *theme;
    double sleep_after;
    uint64_t rng;

    EyeCell *backdrop;       /* static picture behind the eye */
    float *lid_up, *lid_low; /* per sample column, scratch for eye_draw */
    float fiber[FIBER_N], crypt[FIBER_N], vein[FIBER_N];
    float collar[FIBER_N];       /* radius of the collarette ring, by angle */
    float twist[TWIST_N + 1];    /* angular shift of the fibers, by radius */
    float shape_up[SHAPE_N + 1], shape_low[SHAPE_N + 1];
    VesselPt *vessel; /* blood vessels, see eye_vessels.c */
    int n_vessel;
    VesselAcc *vessel_acc; /* per cell, scratch for eye_draw; all zero between frames */
    int *vessel_touched, n_touched; /* cells with vessels this frame */

    int started;
    double now;

    int has_cursor;
    double cx, cy, last_move, speed;

    double yaw, pitch, vyaw, vpitch; /* gaze, rad (pitch > 0 looks down) */
    double look_yaw, look_pitch;     /* where the eye wants to look */
    double wander_yaw, wander_pitch, next_wander;

    int blink_on, blink_again;
    double blink_start, blink_hold, next_blink, blink; /* blink: 0 open .. 1 shut */
    double squint, drowse, alert, pupil, open;
    double strain, load, last_strained; /* strain: 0 rested .. 1 bloodshot; load: recent effort */
    double tremor_yaw, tremor_pitch; /* a sore eyeball shivers: added to the gaze when drawn */
    double twitch;                   /* 0 .. 1: the lower lid pulled up by a twitch */
    uint32_t noise_seed;             /* for the tremor and the twitches */
    /* yaw, pitch (with the tremor), open, pupil, strain, twitch as last drawn;
     * NaN before the first frame */
    double drawn[EYE_DRAWN_N];
};

const Theme *theme_find(const char *name);
uint32_t rgb_pack(Rgb c, double k);
Rgb rgb_mix(Rgb a, Rgb b, double t);
Rgb rgb_unpack(uint32_t c);

void eye_build_backdrop(Eye *e);
void eye_build_shapes(Eye *e);
int eye_build_vessels(Eye *e); /* -1 on OOM */
/* Draws the reddened vessels over the sclera, for the gaze basis e1, e2, g. */
void eye_draw_vessels(Eye *e, const double e1[3], const double e2[3], const double g[3],
                      EyeCell *grid);
uint32_t eye_hash(uint32_t a, uint32_t b, uint32_t seed);

/* Lid edges (y offsets from the eye center) at horizontal offset x, for openness `open`. */
void eye_lids_at(const Eye *e, double x, double open, double *yu, double *yl);

static inline double clamp01(double x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }

/* With constant edges the reciprocal folds at compile time: a multiply, not a divide. */
static inline double smoothstep(double a, double b, double x)
{
    double t = clamp01((x - a) * (1.0 / (b - a)));
    return t * t * (3 - 2 * t);
}

#endif
