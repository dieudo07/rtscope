/*
 * RTScope - command interpreter.
 *
 * The same commands are accepted from two places:
 *   - write() to /dev/rtscope  (POSIX file I/O through the resource manager)
 *   - the telemetry TCP link   (used by the dashboard)
 *
 * Grammar: one command per line, "#" starts a comment.
 *
 *   rate <hz>            set the control loop rate (50..50000)
 *   setpoint <value>     target position (-10..10)
 *   disturbance <value>  inject a constant velocity disturbance
 *   load <n>             background CPU load threads (0..64)
 *   start | stop         enable/disable the controller
 *   reset                clear statistics, integrator and disturbance
 *   status               print the current snapshot
 *   help                 print this text
 */
#include "rtscope.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *HELP =
    "commands: rate <hz> | setpoint <v> | disturbance <v> | load <n> | "
    "start | stop | reset | status";

static int apply_one(char *line)
{
    char verb[32];
    double d;
    unsigned u;

    if (sscanf(line, "%31s", verb) != 1)
        return 0;

    if (strcasecmp(verb, "rate") == 0) {
        if (sscanf(line, "%*s %u", &u) != 1 || u < 50 || u > 50000) {
            fprintf(stderr, "rtscope: rate must be 50..50000 Hz\n");
            return -1;
        }
        control_set_rate(u);
        return 0;
    }

    if (strcasecmp(verb, "setpoint") == 0) {
        if (sscanf(line, "%*s %lf", &d) != 1) {
            fprintf(stderr, "rtscope: setpoint needs a number\n");
            return -1;
        }
        control_set_setpoint(d);
        return 0;
    }

    if (strcasecmp(verb, "disturbance") == 0) {
        if (sscanf(line, "%*s %lf", &d) != 1) {
            fprintf(stderr, "rtscope: disturbance needs a number\n");
            return -1;
        }
        control_set_disturbance(d);
        return 0;
    }

    if (strcasecmp(verb, "load") == 0) {
        if (sscanf(line, "%*s %u", &u) != 1) {
            fprintf(stderr, "rtscope: load needs a thread count\n");
            return -1;
        }
        stress_set(u);
        return 0;
    }

    if (strcasecmp(verb, "start") == 0) {
        control_set_running(1);
        return 0;
    }

    if (strcasecmp(verb, "stop") == 0) {
        control_set_running(0);
        return 0;
    }

    if (strcasecmp(verb, "reset") == 0) {
        control_reset();
        stats_reset();
        return 0;
    }

    if (strcasecmp(verb, "status") == 0) {
        char buf[2048];

        stats_format(buf, sizeof buf);
        fputs(buf, stdout);
        return 0;
    }

    if (strcasecmp(verb, "help") == 0) {
        printf("%s\n", HELP);
        return 0;
    }

    fprintf(stderr, "rtscope: unknown command '%s' (%s)\n", verb, HELP);
    return -1;
}

int commands_apply(const char *text)
{
    char line[256];
    const char *p = text;
    int rc = 0;

    if (text == NULL)
        return -1;

    while (*p != '\0') {
        size_t i = 0;
        char *start;
        char *end;

        while (*p != '\0' && *p != '\n' && i < sizeof line - 1)
            line[i++] = *p++;
        line[i] = '\0';
        if (*p == '\n')
            p++;

        start = line;
        while (*start == ' ' || *start == '\t' || *start == '\r')
            start++;
        end = start + strlen(start);
        while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
            *--end = '\0';

        if (*start == '\0' || *start == '#')
            continue;

        if (apply_one(start) < 0)
            rc = -1;
    }

    return rc;
}
