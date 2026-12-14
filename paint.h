/* paint.h — placing the cell grid on a pixel surface. */
#ifndef PAINT_H
#define PAINT_H

#include <stdint.h>

#include "eye.h"
#include "font.h"

typedef struct {
    int width, height;  /* surface, pixels */
    int cols, rows;     /* grid */
    int cell_w, cell_h; /* cell, pixels */
    int off_x, off_y;   /* top-left corner of the grid, pixels (the grid is centered) */
} Layout;

Layout layout_make(int width, int height, int cell_w, int cell_h);

static inline int cell_eq(const EyeCell *a, const EyeCell *b)
{
    return a->ch == b->ch && a->fg == b->fg && a->bg == b->bg;
}

/* Fills the strips around the grid with `color`. */
void paint_margins(uint32_t *px, const Layout *l, uint32_t color);

/* Paints the cells of `grid` that differ from `painted` (every cell when `full`),
 * then makes `painted` equal to `grid`. */
void paint_grid(Font *f, uint32_t *px, const Layout *l, const EyeCell *grid, EyeCell *painted, int full);

#endif
