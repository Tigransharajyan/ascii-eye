/* app.h — the Wayland wallpaper: a background layer surface driven by the eye. */
#ifndef APP_H
#define APP_H

#include "eye.h"
#include "font.h"

/* Runs until SIGINT/SIGTERM or until the compositor closes the surface.
 * Returns 0 on a clean exit, -1 on error. */
int app_run(Font *font, const EyeConfig *cfg);

#endif
