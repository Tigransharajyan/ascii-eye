/* eye.h — the eye model: simulation + picture, independent of Wayland. */
#ifndef EYE_H
#define EYE_H

#include <stdint.h>

typedef struct {
    uint32_t ch; /* Unicode codepoint; ' ' = empty cell */
    uint32_t fg; /* 0xRRGGBB */
    uint32_t bg; /* 0xRRGGBB */
} EyeCell;

typedef struct {
    const char *theme;  /* NULL or "" = default theme */
    double sleep_after; /* seconds of cursor stillness before the eye dozes off; <= 0 = never */
    uint64_t seed;      /* randomness seed (blinks, saccades, texture) */
} EyeConfig;

typedef struct Eye Eye;

/* Grid of cols x rows cells, each cell_w x cell_h pixels. Returns NULL on OOM. */
Eye *eye_new(int cols, int rows, int cell_w, int cell_h, const EyeConfig *cfg);
void eye_free(Eye *eye);

/* Advance the simulation to `now` (monotonic seconds).
 * (cx, cy): cursor in surface pixels, (0,0) = top-left of the grid; has_cursor = 0 if unknown.
 * Returns seconds until the eye next needs a tick when the cursor stays still:
 *   0        -> animating, tick again on the next frame
 *   > 0      -> may sleep that long
 *   INFINITY -> fully idle, tick again only when the cursor moves */
double eye_tick(Eye *eye, double now, double cx, double cy, int has_cursor);

/* Fill grid[rows * cols] (row-major) with the current picture. */
void eye_draw(const Eye *eye, EyeCell *grid);

#endif
