/* font.c — fontconfig lookup, FreeType rasterization, a lazy glyph cache. */
#include "font.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CACHE_SIZE 0x10000 /* codepoints up to U+FFFF are cached */

typedef struct {
    int w, h, left, top;
    uint8_t *alpha;
} Glyph;

struct Font {
    FT_Library lib;
    FT_Face face;
    int cell_w, cell_h, baseline;
    Glyph **cache;
    uint8_t ramp[256]; /* coverage boost: thin strokes stay readable on dark bg */
};

/* The file of the font fontconfig picks for `family`; with need_mono, NULL unless that
 * font is monospaced (fontconfig returns some font for any name, a missing one too). */
static char *find_font_file(const char *family, int need_mono)
{
    if (!FcInit()) return NULL;
    FcPattern *pat = FcNameParse((const FcChar8 *)family);
    char *path = NULL;
    if (pat) {
        FcConfigSubstitute(NULL, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult res;
        FcPattern *match = FcFontMatch(NULL, pat, &res);
        FcChar8 *file = NULL;
        int spacing = -1;
        if (match) FcPatternGetInteger(match, FC_SPACING, 0, &spacing);
        int mono = spacing == FC_MONO || spacing == FC_DUAL || spacing == FC_CHARCELL;
        if (match && FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch) {
            if (mono || !need_mono) path = strdup((const char *)file);
            else fprintf(stderr, "ascii-eye: \"%s\" is not a monospace font, using monospace\n", family);
        }
        if (match) FcPatternDestroy(match);
        FcPatternDestroy(pat);
    }
    FcFini(); /* the font cache is not needed after the lookup: give the memory back */
    return path;
}

static int load_face(Font *f, const char *family, int px)
{
    char *path = find_font_file(family, 1);
    if (!path) path = find_font_file("monospace", 0);
    if (!path) {
        fprintf(stderr, "ascii-eye: no font found for \"%s\"\n", family);
        return -1;
    }
    FT_Error err = FT_New_Face(f->lib, path, 0, &f->face);
    if (err) fprintf(stderr, "ascii-eye: cannot load font %s (FreeType error %d)\n", path, err);
    free(path);
    if (err) return -1;
    if (FT_Set_Pixel_Sizes(f->face, 0, (FT_UInt)px)) {
        fprintf(stderr, "ascii-eye: font size %d px is not supported\n", px);
        return -1;
    }
    return 0;
}

static void measure(Font *f)
{
    FT_Size_Metrics *m = &f->face->size->metrics;
    f->cell_h = (int)lround(m->height / 64.0);
    f->baseline = (int)lround(m->ascender / 64.0);
    f->cell_w = 0;
    if (!FT_Load_Char(f->face, 'M', FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT))
        f->cell_w = (int)lround(f->face->glyph->advance.x / 64.0);
    if (f->cell_w <= 0) f->cell_w = (int)lround(m->max_advance / 64.0);
    if (f->cell_h <= 0) f->cell_h = 2 * f->cell_w;
    for (int i = 0; i < 256; i++) f->ramp[i] = (uint8_t)lround(255.0 * pow(i / 255.0, 0.80));
}

Font *font_open(const char *family, int px)
{
    Font *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    if (FT_Init_FreeType(&f->lib)) {
        fprintf(stderr, "ascii-eye: FreeType init failed\n");
        free(f);
        return NULL;
    }
    f->cache = calloc(CACHE_SIZE, sizeof *f->cache);
    if (!f->cache || load_face(f, family ? family : "JetBrains Mono", px) < 0) {
        font_close(f);
        return NULL;
    }
    measure(f);
    return f;
}

void font_close(Font *f)
{
    if (!f) return;
    if (f->cache) {
        for (int i = 0; i < CACHE_SIZE; i++) {
            if (!f->cache[i]) continue;
            free(f->cache[i]->alpha);
            free(f->cache[i]);
        }
        free(f->cache);
    }
    if (f->face) FT_Done_Face(f->face);
    FT_Done_FreeType(f->lib);
    free(f);
}

int font_cell_w(const Font *f) { return f->cell_w; }
int font_cell_h(const Font *f) { return f->cell_h; }

/* The few non-ASCII line glyphs the eye uses, for fonts that lack them. */
static uint32_t stand_in(FT_Face face, uint32_t cp)
{
    if (cp < 128 || FT_Get_Char_Index(face, cp)) return cp;
    switch (cp) {
    case 0x203E: /* overline */
    case 0x2014: /* em dash */
        return '-';
    default:
        return '?';
    }
}

static Glyph *rasterize(Font *f, uint32_t cp)
{
    Glyph *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    cp = stand_in(f->face, cp);
    if (FT_Load_Char(f->face, cp, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) return g; /* blank */
    FT_GlyphSlot slot = f->face->glyph;
    FT_Bitmap *bm = &slot->bitmap;
    int mono = bm->pixel_mode == FT_PIXEL_MODE_MONO; /* bitmap fonts: one bit per pixel */
    if ((bm->pixel_mode != FT_PIXEL_MODE_GRAY && !mono) || !bm->width || !bm->rows) return g;
    g->alpha = malloc((size_t)bm->width * bm->rows);
    if (!g->alpha) return g;
    g->w = (int)bm->width;
    g->h = (int)bm->rows;
    g->left = slot->bitmap_left;
    g->top = slot->bitmap_top;
    for (int y = 0; y < g->h; y++) {
        const uint8_t *row = bm->buffer + y * bm->pitch;
        for (int x = 0; x < g->w; x++) {
            uint8_t v = mono ? (uint8_t)(((row[x >> 3] >> (7 - (x & 7))) & 1) * 255) : row[x];
            g->alpha[y * g->w + x] = f->ramp[v];
        }
    }
    return g;
}

static const Glyph *glyph(Font *f, uint32_t cp)
{
    static Glyph blank;
    if (cp >= CACHE_SIZE) return &blank;
    if (!f->cache[cp]) f->cache[cp] = rasterize(f, cp);
    return f->cache[cp] ? f->cache[cp] : &blank;
}

/* Per-channel lerp of two XRGB pixels, two channels at a time; a in 0..255. */
static uint32_t blend(uint32_t bg, uint32_t fg, unsigned a)
{
    a += a >> 7; /* 0..256 */
    uint32_t rb = ((bg & 0xff00ff) * (256 - a) + (fg & 0xff00ff) * a) >> 8;
    uint32_t g = ((bg & 0x00ff00) * (256 - a) + (fg & 0x00ff00) * a) >> 8;
    return (rb & 0xff00ff) | (g & 0x00ff00);
}

void font_paint_cell(Font *f, uint32_t *pixels, int stride, int x, int y, const EyeCell *cell)
{
    for (int r = 0; r < f->cell_h; r++) {
        uint32_t *row = pixels + (size_t)(y + r) * stride + x;
        for (int c = 0; c < f->cell_w; c++) row[c] = cell->bg;
    }
    if (cell->ch == ' ' || cell->ch == 0) return;
    const Glyph *g = glyph(f, cell->ch);
    int gy0 = f->baseline - g->top;
    for (int gy = 0; gy < g->h; gy++) {
        int py = gy0 + gy;
        if (py < 0 || py >= f->cell_h) continue;
        uint32_t *row = pixels + (size_t)(y + py) * stride + x;
        for (int gx = 0; gx < g->w; gx++) {
            int px = g->left + gx;
            unsigned a = g->alpha[gy * g->w + gx];
            if (px < 0 || px >= f->cell_w || !a) continue;
            row[px] = blend(cell->bg, cell->fg, a);
        }
    }
}
