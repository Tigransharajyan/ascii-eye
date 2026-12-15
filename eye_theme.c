/* eye_theme.c — color themes. */
#include <string.h>

#include "eye_priv.h"

static const Theme THEMES[] = {
    {
        .name = "amber",
        .bg = 0x07090d, .bg_eye = 0x0a0d12,
        .sclera = {0.80f, 0.84f, 0.90f}, .vein = {0.86f, 0.34f, 0.30f},
        .iris_in = {1.00f, 0.72f, 0.30f}, .iris_out = {0.22f, 0.74f, 0.68f},
        .limbal = {0.05f, 0.22f, 0.28f}, .lid = {0.92f, 0.78f, 0.66f},
        .lash = {0.95f, 0.90f, 0.84f}, .crease = {0.58f, 0.48f, 0.42f},
        .glint = {1.00f, 1.00f, 1.00f}, .haze = {0.20f, 0.27f, 0.36f},
        .blood = {0.95f, 0.16f, 0.14f},
    },
    {
        .name = "matrix",
        .bg = 0x020604, .bg_eye = 0x030a05,
        .sclera = {0.55f, 0.85f, 0.60f}, .vein = {0.20f, 0.55f, 0.28f},
        .iris_in = {0.80f, 1.00f, 0.55f}, .iris_out = {0.10f, 0.78f, 0.32f},
        .limbal = {0.02f, 0.25f, 0.08f}, .lid = {0.40f, 0.95f, 0.50f},
        .lash = {0.65f, 1.00f, 0.72f}, .crease = {0.15f, 0.45f, 0.22f},
        .glint = {0.92f, 1.00f, 0.92f}, .haze = {0.06f, 0.26f, 0.12f},
        .blood = {0.95f, 0.20f, 0.16f},
    },
    {
        .name = "ice",
        .bg = 0x05080d, .bg_eye = 0x070b12,
        .sclera = {0.82f, 0.89f, 0.96f}, .vein = {0.50f, 0.62f, 0.92f},
        .iris_in = {0.78f, 0.96f, 1.00f}, .iris_out = {0.22f, 0.48f, 0.98f},
        .limbal = {0.04f, 0.08f, 0.28f}, .lid = {0.70f, 0.80f, 0.94f},
        .lash = {0.88f, 0.93f, 1.00f}, .crease = {0.34f, 0.42f, 0.56f},
        .glint = {1.00f, 1.00f, 1.00f}, .haze = {0.14f, 0.20f, 0.34f},
        .blood = {0.92f, 0.18f, 0.32f},
    },
    {
        .name = "crimson",
        .bg = 0x0a0506, .bg_eye = 0x0e0708,
        .sclera = {0.90f, 0.84f, 0.82f}, .vein = {0.92f, 0.22f, 0.22f},
        .iris_in = {1.00f, 0.62f, 0.28f}, .iris_out = {0.86f, 0.10f, 0.14f},
        .limbal = {0.26f, 0.02f, 0.04f}, .lid = {0.90f, 0.62f, 0.56f},
        .lash = {0.97f, 0.84f, 0.80f}, .crease = {0.50f, 0.24f, 0.24f},
        .glint = {1.00f, 1.00f, 1.00f}, .haze = {0.32f, 0.10f, 0.12f},
        .blood = {1.00f, 0.10f, 0.10f},
    },
};

int eye_theme_known(const char *name)
{
    for (size_t i = 0; i < sizeof THEMES / sizeof THEMES[0]; i++)
        if (name && strcmp(THEMES[i].name, name) == 0) return 1;
    return 0;
}

const Theme *theme_find(const char *name)
{
    if (name && *name) {
        for (size_t i = 0; i < sizeof THEMES / sizeof THEMES[0]; i++)
            if (strcmp(THEMES[i].name, name) == 0) return &THEMES[i];
    }
    return &THEMES[0];
}

static uint32_t channel(float v, double k)
{
    return (uint32_t)(clamp01(v * k) * 255.0 + 0.5);
}

uint32_t rgb_pack(Rgb c, double k)
{
    return channel(c.r, k) << 16 | channel(c.g, k) << 8 | channel(c.b, k);
}

Rgb rgb_unpack(uint32_t c)
{
    return (Rgb){((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f};
}

Rgb rgb_mix(Rgb a, Rgb b, double t)
{
    float u = (float)t;
    return (Rgb){a.r + (b.r - a.r) * u, a.g + (b.g - a.g) * u, a.b + (b.b - a.b) * u};
}
