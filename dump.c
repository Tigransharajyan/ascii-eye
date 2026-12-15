/* dump.c — headless rendering of one frame into a PPM, to look at the picture. */
#include "dump.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "paint.h"

static int write_ppm(const char *path, const uint32_t *px, int w, int h)
{
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        return -1;
    }
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        unsigned char rgb[3] = {(px[i] >> 16) & 255, (px[i] >> 8) & 255, px[i] & 255};
        fwrite(rgb, 1, 3, fp);
    }
    if (fclose(fp) != 0) {
        perror(path);
        return -1;
    }
    return 0;
}

#define SHAKE_HZ 2.5    /* back and forth per second */
#define SHAKE_REACH 0.4 /* of the image width, each way from the center */

static void simulate(Eye *e, const Layout *l, const DumpOptions *o)
{
    for (double t = 0; t <= o->time + 1e-9; t += 1.0 / 60) {
        int moved = o->move_ago > 0 && t >= o->time - o->move_ago;
        double x = moved ? o->cx : o->from_x, y = moved ? o->cy : o->from_y;
        if (o->move_ago <= 0) x = o->cx, y = o->cy;
        if (t < o->shake) { /* tire the eye out */
            x = o->width * (0.5 + SHAKE_REACH * sin(6.283185307179586 * SHAKE_HZ * t));
            y = o->height * 0.5;
        }
        eye_tick(e, t, x - l->off_x, y - l->off_y, 1);
    }
}

int dump_ppm(Font *f, const EyeConfig *cfg, const DumpOptions *o)
{
    Layout l = layout_make(o->width, o->height, font_cell_w(f), font_cell_h(f));
    if (!l.cols || !l.rows) {
        fprintf(stderr, "ascii-eye: a %dx%d image is smaller than one %dx%d character cell\n",
                o->width, o->height, l.cell_w, l.cell_h);
        return -1;
    }
    Eye *e = eye_new(l.cols, l.rows, l.cell_w, l.cell_h, cfg);
    EyeCell *grid = calloc((size_t)l.cols * l.rows, sizeof *grid);
    EyeCell *painted = calloc((size_t)l.cols * l.rows, sizeof *painted);
    uint32_t *px = calloc((size_t)o->width * o->height, sizeof *px);
    int rc = -1;
    if (!e || !grid || !painted || !px) {
        fprintf(stderr, "ascii-eye: out of memory\n");
        goto out;
    }
    simulate(e, &l, o);
    eye_draw(e, grid);
    paint_margins(px, &l, grid[0].bg);
    paint_grid(f, px, &l, grid, painted, 1);
    rc = write_ppm(o->path, px, o->width, o->height);
out:
    free(px);
    free(painted);
    free(grid);
    eye_free(e);
    return rc;
}
