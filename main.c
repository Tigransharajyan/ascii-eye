/* main.c — ascii-eye: a living ASCII eye wallpaper for Hyprland. */
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "app.h"
#include "dump.h"
#include "font.h"

typedef struct {
    const char *font;
    int font_size;
    EyeConfig eye;
    DumpOptions dump;
} Options;

static void usage(FILE *out)
{
    fputs("usage: ascii-eye [options]\n"
          "  --theme NAME        amber (default), matrix, ice, crimson\n"
          "  --font FAMILY       monospace font (default \"JetBrains Mono\")\n"
          "  --font-size PX      glyph size in pixels (default 14)\n"
          "  --sleep SECONDS     doze off after this much cursor stillness, 0 = never (default 90)\n"
          "  --seed N            randomness seed\n"
          "  --dump FILE.ppm     render one frame without Wayland and exit\n"
          "  --dump-size WxH     (default 1920x1080)\n"
          "  --dump-time T       seconds simulated before the snapshot (default 3)\n"
          "  --dump-cursor X,Y   cursor position (default the center)\n"
          "  --dump-from X,Y     cursor position before the last --dump-ago seconds\n"
          "  --dump-ago T        when the cursor jumped from --dump-from to --dump-cursor\n",
          out);
}

static int parse_pair(const char *s, char sep, double *a, double *b)
{
    char fmt[16];
    snprintf(fmt, sizeof fmt, "%%lf%c%%lf", sep);
    return sscanf(s, fmt, a, b) == 2 ? 0 : -1;
}

static int parse_option(Options *o, int c, const char *arg)
{
    double w, h;
    switch (c) {
    case 't': o->eye.theme = arg; return 0;
    case 'f': o->font = arg; return 0;
    case 'z': o->font_size = atoi(arg); return o->font_size >= 6 && o->font_size <= 96 ? 0 : -1;
    case 's': o->eye.sleep_after = atof(arg); return 0;
    case 'r': o->eye.seed = strtoull(arg, NULL, 0); return 0;
    case 'd': o->dump.path = arg; return 0;
    case 'S':
        if (parse_pair(arg, 'x', &w, &h) < 0 || w < 64 || h < 64) return -1;
        o->dump.width = (int)w, o->dump.height = (int)h;
        return 0;
    case 'T': o->dump.time = atof(arg); return o->dump.time >= 0 ? 0 : -1;
    case 'C': return parse_pair(arg, ',', &o->dump.cx, &o->dump.cy);
    case 'F': return parse_pair(arg, ',', &o->dump.from_x, &o->dump.from_y);
    case 'A': o->dump.move_ago = atof(arg); return 0;
    }
    return -1;
}

static int parse_args(Options *o, int argc, char **argv)
{
    static const struct option longs[] = {
        {"theme", required_argument, 0, 't'},     {"font", required_argument, 0, 'f'},
        {"font-size", required_argument, 0, 'z'}, {"sleep", required_argument, 0, 's'},
        {"seed", required_argument, 0, 'r'},      {"dump", required_argument, 0, 'd'},
        {"dump-size", required_argument, 0, 'S'}, {"dump-time", required_argument, 0, 'T'},
        {"dump-cursor", required_argument, 0, 'C'}, {"dump-from", required_argument, 0, 'F'},
        {"dump-ago", required_argument, 0, 'A'},  {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0},
    };
    int c;
    while ((c = getopt_long(argc, argv, "h", longs, NULL)) != -1) {
        if (c == 'h') {
            usage(stdout);
            exit(0);
        }
        if (c == '?' || parse_option(o, c, optarg) < 0) {
            if (c != '?') fprintf(stderr, "ascii-eye: bad value for an option: %s\n", optarg);
            usage(stderr);
            return -1;
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    Options o = {
        .font = "JetBrains Mono",
        .font_size = 14,
        .eye = {.sleep_after = 90, .seed = (uint64_t)time(NULL) * 2654435761u},
        .dump = {.width = 1920, .height = 1080, .time = 3.0, .cx = -1, .cy = -1},
    };
    if (parse_args(&o, argc, argv) < 0) return 2;
    Font *font = font_open(o.font, o.font_size);
    if (!font) return 1;
    int rc;
    if (o.dump.path) {
        if (o.dump.cx < 0) o.dump.cx = o.dump.width / 2.0, o.dump.cy = o.dump.height / 2.0;
        rc = dump_ppm(font, &o.eye, &o.dump);
    } else {
        rc = app_run(font, &o.eye);
    }
    font_close(font);
    return rc == 0 ? 0 : 1;
}
