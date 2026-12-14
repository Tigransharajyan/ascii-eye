/* font.h — monospace glyph rendering into XRGB8888 pixels. */
#ifndef FONT_H
#define FONT_H

#include <stdint.h>

#include "eye.h"

typedef struct Font Font;

/* Finds `family` through fontconfig (falls back to "monospace") at `px` pixels. */
Font *font_open(const char *family, int px);
void font_close(Font *f);

int font_cell_w(const Font *f);
int font_cell_h(const Font *f);

/* Paints one cell (bg fill + glyph) with its top-left corner at (x, y). */
void font_paint_cell(Font *f, uint32_t *pixels, int stride, int x, int y, const EyeCell *cell);

#endif
