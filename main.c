/* main.c — ascii-eye: a living ASCII eye wallpaper for Hyprland. */
#include <errno.h>
#include <getopt.h>
#include <math.h>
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
          "  --dump-ago T        when the cursor jumped from --dump-from to --dump-cursor\n"
          "  --dump-shake T      shake the cursor left and right for the first T seconds\n",
          out);
}

#define MAX_DUMP_SIDE 16384
#define MAX_SECONDS 3600.0 /* --dump-time, --dump-ago */
#define FAR 1e6            /* cursor coordinates beyond this are nonsense */

/* The whole string must be a finite number within [lo, hi]: "14px", "nan", "1e999" fail. */
static int parse_double(const char *s, double lo, double hi, double *out)
{
    char *end;
    errno = 0;
    double v = strtod(s, &end);
    if (end == s || *end || errno == ERANGE || !isfinite(v) || v < lo || v > hi) return -1;
    *out = v;
    return 0;
}

static int parse_int(const char *s, int lo, int hi, int *out)
{
    double v;
    if (parse_double(s, lo, hi, &v) < 0 || v != floor(v)) return -1;
    *out = (int)v;
    return 0;
}

/* "A<sep>B", each part a number within [lo, hi]. */
static int parse_pair(const char *s, char sep, double lo, double hi, double *a, double *b)
{
    const char *mid = strchr(s, sep);
    char first[64];
    if (!mid || (size_t)(mid - s) >= sizeof first) return -1;
    memcpy(first, s, (size_t)(mid - s));
    first[mid - s] = 0;
    return parse_double(first, lo, hi, a) == 0 && parse_double(mid + 1, lo, hi, b) == 0 ? 0 : -1;
}

static int parse_seed(const char *s, uint64_t *out)
{
    char *end;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 0);
    if (end == s || *end || errno == ERANGE || strchr(s, '-')) return -1;
    *out = v;
    return 0;
}

static int parse_size(const char *s, int *w, int *h)
{
    double dw, dh;
    if (parse_pair(s, 'x', 64, MAX_DUMP_SIDE, &dw, &dh) < 0 || dw != floor(dw) || dh != floor(dh))
        return -1;
    *w = (int)dw;
    *h = (int)dh;
    return 0;
}

static int parse_option(Options *o, int c, const char *arg)
{
    DumpOptions *d = &o->dump;
    switch (c) {
    case 't': o->eye.theme = arg; return eye_theme_known(arg) ? 0 : -1;
    case 'f': o->font = arg; return *arg ? 0 : -1;
    case 'z': return parse_int(arg, 6, 96, &o->font_size);
    case 's': return parse_double(arg, 0, 86400, &o->eye.sleep_after);
    case 'r': return parse_seed(arg, &o->eye.seed);
    case 'd': d->path = arg; return 0;
    case 'S': return parse_size(arg, &d->width, &d->height);
    case 'T': return parse_double(arg, 0, MAX_SECONDS, &d->time);
    case 'C': d->has_cursor = 1; return parse_pair(arg, ',', -FAR, FAR, &d->cx, &d->cy);
    case 'F': return parse_pair(arg, ',', -FAR, FAR, &d->from_x, &d->from_y);
    case 'A': return parse_double(arg, 0, MAX_SECONDS, &d->move_ago);
    case 'K': return parse_double(arg, 0, MAX_SECONDS, &d->shake);
    }
    return -1;
}

static const char *option_name(const struct option *longs, int c)
{
    for (; longs->name; longs++)
        if (longs->val == c) return longs->name;
    return "?";
}

static int parse_args(Options *o, int argc, char **argv)
{
    static const struct option longs[] = {
        {"theme", required_argument, 0, 't'},     {"font", required_argument, 0, 'f'},
        {"font-size", required_argument, 0, 'z'}, {"sleep", required_argument, 0, 's'},
        {"seed", required_argument, 0, 'r'},      {"dump", required_argument, 0, 'd'},
        {"dump-size", required_argument, 0, 'S'}, {"dump-time", required_argument, 0, 'T'},
        {"dump-cursor", required_argument, 0, 'C'}, {"dump-from", required_argument, 0, 'F'},
        {"dump-ago", required_argument, 0, 'A'},  {"dump-shake", required_argument, 0, 'K'},
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0},
    };
    int c;
    while ((c = getopt_long(argc, argv, "h", longs, NULL)) != -1) {
        if (c == 'h') {
            usage(stdout);
            exit(0);
        }
        if (c == '?' || parse_option(o, c, optarg) < 0) {
            if (c != '?')
                fprintf(stderr, "ascii-eye: bad value for --%s: %s\n", option_name(longs, c), optarg);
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
        .dump = {.width = 1920, .height = 1080, .time = 3.0},
    };
    if (parse_args(&o, argc, argv) < 0) return 2;
    Font *font = font_open(o.font, o.font_size);
    if (!font) return 1;
    int rc;
    if (o.dump.path) {
        if (!o.dump.has_cursor) o.dump.cx = o.dump.width / 2.0, o.dump.cy = o.dump.height / 2.0;
        rc = dump_ppm(font, &o.eye, &o.dump);
    } else {
        rc = app_run(font, &o.eye);
    }
    font_close(font);
    return rc == 0 ? 0 : 1;
}
