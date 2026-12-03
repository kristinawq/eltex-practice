#include "taxi_proto.h"

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/timerfd.h>
#include <unistd.h>

static int arm_timer(int tfd, unsigned seconds)
{
    struct itimerspec spec;

    memset(&spec, 0, sizeof spec);
    spec.it_value.tv_sec = (time_t)seconds;      /* однократный таймер, it_interval = 0 */
    return timerfd_settime(tfd, 0, &spec, NULL);
}

static int serve_line(int fd, int tfd, DriverState *state, const char *line)
{
    TaxiCmd cmd;
    char reply[TAXI_LINE_MAX];
    unsigned seconds = 0;

    if (taxi_parse_request(line, &cmd) != 0)
        snprintf(reply, sizeof reply, "ERROR bad request");
    else if (driver_handle(state, &cmd, taxi_now_ms(), reply, sizeof reply, &seconds) != 0)
        return -1;
    else if (seconds > 0 && arm_timer(tfd, seconds) != 0)
        return -1;
    strncat(reply, "\n", sizeof reply - strlen(reply) - 1);
    return taxi_write_all(fd, reply, strlen(reply));
}

int driver_run(int fd)
{
    DriverState state;
    LineBuf in;
    int tfd;
    int code = 0;

    signal(SIGINT, SIG_IGN);     /* Ctrl+C уходит всей группе; завершением управляет CLI */
    signal(SIGPIPE, SIG_IGN);
    driver_init(&state);
    lb_init(&in);
    tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
    if (tfd < 0)
        return 1;

    for (;;) {
        fd_set rd;
        int maxfd = fd > tfd ? fd : tfd;

        FD_ZERO(&rd);
        FD_SET(fd, &rd);
        FD_SET(tfd, &rd);
        if (select(maxfd + 1, &rd, NULL, NULL, NULL) < 0) {   /* спим без таймаута: будит ядро */
            if (errno == EINTR)
                continue;
            code = 1;
            break;
        }
        if (FD_ISSET(tfd, &rd)) {
            uint64_t expirations;

            if (read(tfd, &expirations, sizeof expirations) == (ssize_t)sizeof expirations)
                driver_finish(&state);
        }
        if (FD_ISSET(fd, &rd)) {
            char line[TAXI_LINE_MAX];
            long n = lb_fill(&in, fd);

            if (n <= 0)
                break;               /* CLI закрыл сокет (или упал) — выходим */
            while (lb_next(&in, line, sizeof line)) {
                if (serve_line(fd, tfd, &state, line) != 0) {
                    code = 1;
                    goto out;
                }
            }
        }
    }
out:
    close(tfd);
    close(fd);
    return code;
}
