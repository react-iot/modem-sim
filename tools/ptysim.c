/*
 * ptysim - run the modemsim core on a Linux pseudo-terminal.
 *
 * Use this tool to try the AT interface with no hardware:
 *     ./build/ptysim            (prints the pty path, for example /dev/pts/5)
 *     picocom /dev/pts/5
 * Type control lines on stdin to change the scenario: "net none", "sim absent",
 * "rssi -105", "action reset", "status".
 * Data mode has no PPP here: after CONNECT, the tool discards the bytes.
 */
#define _XOPEN_SOURCE 600
#include "modemsim.h"

#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int pty_fd;

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

static void io_write(void *ctx, int port, const uint8_t *data, size_t len)
{
    (void)ctx;
    (void)port;
    if (write(pty_fd, data, len) < 0) {
        perror("write");
    }
}

static void io_enter(void *ctx, int port) { (void)ctx; (void)port; fprintf(stderr, "[data mode: start]\n"); }
static void io_exit(void *ctx, int port) { (void)ctx; (void)port; fprintf(stderr, "[data mode: end]\n"); }

int main(int argc, char **argv)
{
    const ms_profile_t *profile = ms_profile_find(argc > 1 ? argv[1] : "bg96");
    if (profile == NULL) {
        fprintf(stderr, "usage: %s [bg96|ec25|generic]\n", argv[0]);
        return 2;
    }
    pty_fd = posix_openpt(O_RDWR | O_NOCTTY);
    if (pty_fd < 0 || grantpt(pty_fd) != 0 || unlockpt(pty_fd) != 0) {
        perror("pty");
        return 1;
    }
    printf("%s\n", ptsname(pty_fd));
    fflush(stdout);

    static ms_modem_t m;
    const ms_io_t io = {.write = io_write, .data_enter = io_enter, .data_exit = io_exit};
    ms_init(&m, profile, &io, now_ms());

    struct pollfd fds[2] = {{.fd = pty_fd, .events = POLLIN}, {.fd = STDIN_FILENO, .events = POLLIN}};
    int nfds = 2;
    for (;;) {
        poll(fds, (nfds_t)nfds, 20);
        uint32_t now = now_ms();
        if (fds[0].revents & POLLIN) {
            uint8_t buf[256];
            ssize_t n = read(pty_fd, buf, sizeof(buf));
            if (n > 0) {
                if (!ms_in_data_mode(&m, 0)) {
                    ms_rx(&m, 0, buf, (size_t)n, now);
                } else {
                    ms_data_rx(&m, 0, buf, (size_t)n, now);
                }
            }
        }
        if (nfds == 2 && (fds[1].revents & (POLLIN | POLLHUP))) {
            char line[128];
            if (fgets(line, sizeof(line), stdin) == NULL) {
                nfds = 1; /* stdin closed: continue with the pty only */
            } else {
                line[strcspn(line, "\r\n")] = '\0';
                char *value = strchr(line, ' ');
                if (strcmp(line, "status") == 0) {
                    char json[1024];
                    ms_status_json(&m, json, sizeof(json));
                    fprintf(stderr, "%s\n", json);
                } else if (value != NULL) {
                    *value++ = '\0';
                    fprintf(stderr, "%s\n", ms_ctl_set(&m, line, value, now) ? "ok" : "not valid");
                }
            }
        }
        ms_tick(&m, now);
    }
}
