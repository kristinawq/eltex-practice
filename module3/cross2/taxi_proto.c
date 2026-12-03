#include "taxi_proto.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

long long taxi_now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int taxi_parse_seconds(const char *text, unsigned *out)
{
    unsigned long value = 0;
    size_t len;

    if (text == NULL || out == NULL)
        return -1;
    len = strlen(text);
    if (len == 0 || len > 6)
        return -1;
    for (size_t i = 0; i < len; i++) {
        if (text[i] < '0' || text[i] > '9')
            return -1;
        value = value * 10 + (unsigned long)(text[i] - '0');
    }
    if (value < 1 || value > TAXI_MAX_TASK_SECONDS)
        return -1;
    *out = (unsigned)value;
    return 0;
}

int taxi_parse_request(const char *line, TaxiCmd *cmd)
{
    if (line == NULL || cmd == NULL)
        return -1;
    if (strcmp(line, "STATUS") == 0) {
        cmd->type = TAXI_CMD_STATUS;
        cmd->seconds = 0;
        return 0;
    }
    if (strncmp(line, "TASK ", 5) == 0 && taxi_parse_seconds(line + 5, &cmd->seconds) == 0) {
        cmd->type = TAXI_CMD_TASK;
        return 0;
    }
    return -1;
}

void driver_init(DriverState *d)
{
    d->busy = 0;
    d->deadline_ms = 0;
}

static long long remaining_seconds(const DriverState *d, long long now_ms)
{
    long long left = (d->deadline_ms - now_ms + 999) / 1000;   /* округляем вверх */

    return left < 1 ? 1 : left;
}

int driver_handle(DriverState *d, const TaxiCmd *cmd, long long now_ms,
                  char *reply, size_t reply_size, unsigned *start_timer)
{
    if (d == NULL || cmd == NULL || reply == NULL || reply_size == 0 || start_timer == NULL)
        return -1;
    *start_timer = 0;
    if (cmd->type == TAXI_CMD_STATUS) {
        if (d->busy)
            snprintf(reply, reply_size, "Busy %lld", remaining_seconds(d, now_ms));
        else
            snprintf(reply, reply_size, "Available");
        return 0;
    }
    if (d->busy) {
        snprintf(reply, reply_size, "ERROR Busy %lld", remaining_seconds(d, now_ms));
        return 0;
    }
    d->busy = 1;
    d->deadline_ms = now_ms + (long long)cmd->seconds * 1000;
    *start_timer = cmd->seconds;
    snprintf(reply, reply_size, "OK");
    return 0;
}

void driver_finish(DriverState *d)
{
    d->busy = 0;
}

void lb_init(LineBuf *lb)
{
    lb->len = 0;
}

long lb_fill(LineBuf *lb, int fd)
{
    ssize_t n;

    if (lb->len == sizeof lb->data)
        lb->len = 0;                     /* строка без '\n' слишком длинная: выбрасываем */
    do {
        n = read(fd, lb->data + lb->len, sizeof lb->data - lb->len);
    } while (n < 0 && errno == EINTR);
    if (n > 0)
        lb->len += (size_t)n;
    return n;
}

int lb_next(LineBuf *lb, char *line, size_t size)
{
    char *nl = memchr(lb->data, '\n', lb->len);
    size_t n;

    if (nl == NULL)
        return 0;
    n = (size_t)(nl - lb->data);
    if (n > 0 && lb->data[n - 1] == '\r')
        n--;
    if (n >= size)
        n = size - 1;
    memcpy(line, lb->data, n);
    line[n] = '\0';
    lb->len -= (size_t)(nl - lb->data) + 1;
    memmove(lb->data, nl + 1, lb->len);
    return 1;
}

int taxi_write_all(int fd, const char *data, size_t len)
{
    while (len > 0) {
        ssize_t n = write(fd, data, len);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}
