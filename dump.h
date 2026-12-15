/* dump.h — headless rendering of one frame into a PPM, to look at the picture. */
#ifndef DUMP_H
#define DUMP_H

#include "eye.h"
#include "font.h"

typedef struct {
    const char *path;
    int width, height;
    double time;          /* simulated seconds before the snapshot */
    double cx, cy;        /* cursor, surface pixels */
    int has_cursor;       /* 0: the cursor sits at the center */
    double from_x, from_y; /* cursor before the last `move_ago` seconds */
    double move_ago;      /* 0: the cursor sat at (cx, cy) all the time */
    double shake;         /* the cursor darts left and right for the first `shake` seconds */
} DumpOptions;

int dump_ppm(Font *f, const EyeConfig *cfg, const DumpOptions *o);

#endif
