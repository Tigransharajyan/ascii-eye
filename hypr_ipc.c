/* hypr_ipc.c — Hyprland's command socket (one short request per call) and event socket. */
#include "hypr_ipc.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static int socket_path(struct sockaddr_un *addr, const char *name)
{
    const char *run = getenv("XDG_RUNTIME_DIR"), *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!run || !sig) return -1;
    memset(addr, 0, sizeof *addr);
    addr->sun_family = AF_UNIX;
    int n = snprintf(addr->sun_path, sizeof addr->sun_path, "%s/hypr/%s/%s", run, sig, name);
    return (n > 0 && (size_t)n < sizeof addr->sun_path) ? 0 : -1;
}

static int connect_to(const char *name, int flags)
{
    struct sockaddr_un addr;
    if (socket_path(&addr, name) < 0) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | flags, 0);
    if (fd < 0) return -1;
    if (!(flags & SOCK_NONBLOCK)) {
        struct timeval tv = {.tv_sec = 0, .tv_usec = 50000};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    }
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Sends `req` and reads the whole reply into buf (NUL-terminated). Returns its length or -1. */
static int request(const char *req, char *buf, size_t cap)
{
    int fd = connect_to(".socket.sock", 0);
    if (fd < 0) return -1;
    size_t len = 0, rlen = strlen(req);
    if (send(fd, req, rlen, MSG_NOSIGNAL) == (ssize_t)rlen) { /* no SIGPIPE if Hyprland hangs up */
        ssize_t n;
        while (len < cap - 1 && (n = read(fd, buf + len, cap - 1 - len)) > 0) len += (size_t)n;
    }
    close(fd);
    buf[len] = 0;
    return len ? (int)len : -1;
}

int hypr_cursor_pos(double *x, double *y)
{
    char buf[64];
    if (request("cursorpos", buf, sizeof buf) < 0) return -1;
    return sscanf(buf, "%lf , %lf", x, y) == 2 ? 0 : -1;
}

int hypr_active_fullscreen(int *fullscreen)
{
    char buf[2048];
    if (request("j/activeworkspace", buf, sizeof buf) < 0) return -1;
    const char *key = strstr(buf, "\"hasfullscreen\"");
    if (!key) return -1;
    const char *colon = strchr(key, ':');
    if (!colon) return -1;
    colon++;
    while (*colon == ' ') colon++;
    *fullscreen = strncmp(colon, "true", 4) == 0;
    return 0;
}

int hypr_events_open(void) { return connect_to(".socket2.sock", SOCK_NONBLOCK); }

static int relevant(const char *line)
{
    static const char *const names[] = {"workspace", "focusedmon", "fullscreen", "openwindow",
                                        "closewindow", "movewindow", "activespecial",
                                        "monitoradded", "monitorremoved"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        size_t n = strlen(names[i]);
        if (strncmp(line, names[i], n) == 0) return 1; /* also matches the v2 variants */
    }
    return 0;
}

int hypr_events_drain(int fd)
{
    static char partial[256]; /* the start of a line split across reads */
    static size_t plen = 0;
    char buf[4096];
    int hit = 0;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n == 0) return -1;
        if (n < 0) return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? hit : -1;
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] != '\n') {
                if (plen < sizeof partial - 1) partial[plen++] = buf[i];
                continue;
            }
            partial[plen] = 0;
            hit |= relevant(partial);
            plen = 0;
        }
    }
}
