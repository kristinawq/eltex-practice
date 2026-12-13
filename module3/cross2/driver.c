#include <time.h>

#include "driver.h"
#include "ipc.h"
#include "signals.h"

void driver_init(struct driver_state *st)
{
    st->busy = 0;
    st->busy_until = 0;
}

int64_t driver_now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void driver_refresh(struct driver_state *st, int64_t now)
{
    if (st->busy && now >= st->busy_until)
        st->busy = 0;
}

int driver_timeout_ms(const struct driver_state *st, int64_t now)
{
    if (!st->busy)
        return -1;
    if (now >= st->busy_until)
        return 0;
    return (int)(st->busy_until - now);
}

int driver_remaining_sec(const struct driver_state *st, int64_t now)
{
    if (!st->busy || now >= st->busy_until)
        return 0;
    return (int)((st->busy_until - now + 999) / 1000);
}

static void fill_status(const struct driver_state *st, int64_t now,
                        struct message *resp)
{
    if (st->busy) {
        resp->type = RESP_BUSY;
        resp->value = driver_remaining_sec(st, now);
    } else {
        resp->type = RESP_AVAILABLE;
        resp->value = 0;
    }
}

enum driver_action driver_handle(struct driver_state *st,
                                 const struct message *req, int64_t now,
                                 struct message *resp)
{
    resp->type = MSG_NONE;
    resp->value = 0;

    driver_refresh(st, now);

    switch (req->type) {
    case REQ_STOP:
        return DRIVER_STOP;
    case REQ_STATUS:
        fill_status(st, now, resp);
        break;
    case REQ_TASK:
        if (!st->busy && req->value >= TASK_MIN && req->value <= TASK_MAX) {
            st->busy = 1;
            st->busy_until = now + (int64_t)req->value * 1000;
            resp->type = RESP_ACCEPTED;
            resp->value = req->value;
        } else {
            fill_status(st, now, resp);
        }
        break;
    default:
        break;
    }
    return DRIVER_CONTINUE;
}

int driver_run(int fd)
{
    struct driver_state st;

    driver_init(&st);

    while (!signals_received()) {
        enum ipc_status s = ipc_wait(fd, driver_timeout_ms(&st, driver_now_ms()));

        if (s == IPC_TIMEOUT) {
            driver_refresh(&st, driver_now_ms());
            continue;
        }
        if (s == IPC_INTR)
            continue;
        if (s != IPC_OK)
            return -1;

        struct message req;
        struct message resp;

        s = ipc_recv(fd, &req);
        if (s == IPC_INTR)
            continue;
        if (s == IPC_CLOSED)
            return 0;
        if (s != IPC_OK)
            return -1;

        if (driver_handle(&st, &req, driver_now_ms(), &resp) == DRIVER_STOP)
            return 0;
        if (resp.type != MSG_NONE && ipc_send(fd, &resp) < 0)
            return -1;
    }
    return 0;
}
