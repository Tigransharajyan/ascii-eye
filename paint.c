/* paint.c — placing the cell grid on a pixel surface. */
#include "paint.h"

#include <stddef.h>

Layout layout_make(int width, int height, int cell_w, int cell_h)
{
    Layout l = {.width = width, .height = height, .cell_w = cell_w, .cell_h = cell_h};
    l.cols = cell_w > 0 ? width / cell_w : 0;
    l.rows = cell_h > 0 ? height / cell_h : 0;
    l.off_x = (width - l.cols * cell_w) / 2;
    l.off_y = (height - l.rows * cell_h) / 2;
    return l;
}

static void fill_rect(uint32_t *px, int stride, int x, int y, int w, int h, uint32_t color)
{
    for (int r = y; r < y + h; r++)
        for (int c = x; c < x + w; c++) px[(size_t)r * stride + c] = color;
}

void paint_margins(uint32_t *px, const Layout *l, uint32_t color)
{
    int gw = l->cols * l->cell_w, gh = l->rows * l->cell_h;
    fill_rect(px, l->width, 0, 0, l->width, l->off_y, color);
    fill_rect(px, l->width, 0, l->off_y + gh, l->width, l->height - l->off_y - gh, color);
    fill_rect(px, l->width, 0, l->off_y, l->off_x, gh, color);
    fill_rect(px, l->width, l->off_x + gw, l->off_y, l->width - l->off_x - gw, gh, color);
}

void paint_grid(Font *f, uint32_t *px, const Layout *l, const EyeCell *grid, EyeCell *painted, int full)
{
    for (int r = 0; r < l->rows; r++) {
        for (int c = 0; c < l->cols; c++) {
            int i = r * l->cols + c;
            if (!full && cell_eq(&grid[i], &painted[i])) continue;
            font_paint_cell(f, px, l->width, l->off_x + c * l->cell_w, l->off_y + r * l->cell_h, &grid[i]);
            painted[i] = grid[i];
        }
    }
}
