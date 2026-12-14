/* hypr_ipc.h — what the wallpaper needs from Hyprland: the cursor and whether it is covered. */
#ifndef HYPR_IPC_H
#define HYPR_IPC_H

/* Asks Hyprland for the cursor position (global layout coordinates).
 * Returns 0 on success, -1 if Hyprland is unreachable or the reply is odd. */
int hypr_cursor_pos(double *x, double *y);

/* Sets *fullscreen to whether the active workspace shows a fullscreen window.
 * Returns 0 on success, -1 on failure. */
int hypr_active_fullscreen(int *fullscreen);

/* Opens Hyprland's event socket, non-blocking. Returns the fd, or -1. */
int hypr_events_open(void);

/* Reads what is pending on the event socket.
 * Returns 1 if an event may have changed what covers the desktop, 0 if not,
 * -1 if the socket is closed or broken. */
int hypr_events_drain(int fd);

#endif
