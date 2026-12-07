/*
 * rtscope-ctl - command line client for /dev/rtscope.
 *
 * Deliberately trivial: open(), read(), write(). No private protocol, no
 * shared library. If this program works, any POSIX program on the target can
 * drive the real-time loop the same way.
 *
 *   rtscope-ctl                      same as "status"
 *   rtscope-ctl status               print one snapshot
 *   rtscope-ctl watch                print a snapshot every second
 *   rtscope-ctl rate 2000            set the loop rate
 *   rtscope-ctl setpoint 0.5         change the target position
 *   rtscope-ctl load 4               start 4 background load threads
 *   rtscope-ctl disturbance 2.0      inject a disturbance
 *   rtscope-ctl reset                clear statistics
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "rtscope.h"

static int do_status(void)
{
    char    buf[4096];
    ssize_t n;
    int     fd;

    fd = open(RTSCOPE_DEVICE, O_RDONLY);
    if (fd < 0) {
        perror(RTSCOPE_DEVICE);
        return 1;
    }

    n = read(fd, buf, sizeof buf - 1);
    close(fd);

    if (n < 0) {
        perror("read");
        return 1;
    }

    buf[n] = '\0';
    fputs(buf, stdout);
    return 0;
}

static int do_watch(void)
{
    for (;;) {
        if (do_status() != 0)
            return 1;
        printf("\n");
        fflush(stdout);
        sleep(1);
    }
}

int main(int argc, char **argv)
{
    char cmd[512];
    size_t len = 0;
    int fd;
    int i;

    if (argc < 2 || strcmp(argv[1], "status") == 0)
        return do_status();

    if (strcmp(argv[1], "watch") == 0)
        return do_watch();

    if (strcmp(argv[1], "help") == 0 || strcmp(argv[1], "-h") == 0) {
        printf("usage: rtscope-ctl [status|watch|help|command [args...]]\n"
               "commands: rate <hz> | setpoint <v> | disturbance <v> | "
               "load <n> | start | stop | reset | status\n");
        return 0;
    }

    cmd[0] = '\0';
    for (i = 1; i < argc && len < sizeof cmd - 2; i++) {
        size_t alen = strlen(argv[i]);

        if (i > 1 && len < sizeof cmd - 2)
            cmd[len++] = ' ';
        if (alen > sizeof cmd - 2 - len)
            alen = sizeof cmd - 2 - len;
        memcpy(cmd + len, argv[i], alen);
        len += alen;
    }
    cmd[len++] = '\n';
    cmd[len]   = '\0';

    fd = open(RTSCOPE_DEVICE, O_WRONLY);
    if (fd < 0) {
        perror(RTSCOPE_DEVICE);
        return 1;
    }

    if (write(fd, cmd, len) < 0) {
        perror("write");
        close(fd);
        return 1;
    }

    close(fd);
    printf("ok\n");
    return 0;
}
