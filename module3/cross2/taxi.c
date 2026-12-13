#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "driver.h"
#include "ipc.h"
#include "signals.h"
#include "taxi.h"

enum taxi_status taxi_create(struct registry *reg, pid_t *pid)
{
    int fds[2];

    if (ipc_pair(fds) < 0)
        return TAXI_ERROR;

    pid_t child = fork();
    if (child < 0) {
        int saved = errno;
        ipc_close(fds[0]);
        ipc_close(fds[1]);
        errno = saved;
        return TAXI_ERROR;
    }

    if (child == 0) {
        signals_ignore_interrupt();
        ipc_close(fds[0]);
        registry_free(reg);
        int rc = driver_run(fds[1]);
        ipc_close(fds[1]);
        _exit(rc == 0 ? 0 : 1);
    }

    ipc_close(fds[1]);

    if (registry_add(reg, child, fds[0]) < 0) {
        ipc_close(fds[0]);
        waitpid(child, NULL, 0);
        errno = ENOMEM;
        return TAXI_ERROR;
    }

    *pid = child;
    return TAXI_OK;
}

static enum taxi_status request(struct registry *reg, pid_t pid,
                                const struct message *req,
                                struct message *resp)
{
    struct driver_node *node = registry_find(reg, pid);
    if (node == NULL)
        return TAXI_NO_DRIVER;

    enum ipc_status s = IPC_OK;

    if (ipc_send(node->fd, req) < 0) {
        s = IPC_CLOSED;
    } else {
        do {
            s = ipc_wait(node->fd, REPLY_TIMEOUT_MS);
            if (s == IPC_INTR && signals_received())
                return TAXI_ERROR;
        } while (s == IPC_INTR);

        if (s == IPC_OK) {
            do {
                s = ipc_recv(node->fd, resp);
            } while (s == IPC_INTR && !signals_received());
        }
    }

    if (s == IPC_OK)
        return TAXI_OK;
    if (s == IPC_TIMEOUT)
        return TAXI_TIMEOUT;
    if (s == IPC_CLOSED) {
        registry_remove(reg, pid);
        waitpid(pid, NULL, 0);
        return TAXI_GONE;
    }
    return TAXI_ERROR;
}

static enum taxi_status convert(enum taxi_status st, const struct message *resp,
                                struct taxi_reply *reply)
{
    if (st != TAXI_OK)
        return st;

    reply->accepted = resp->type == RESP_ACCEPTED;
    reply->remaining = resp->value;
    reply->state = resp->type == RESP_BUSY ? TAXI_BUSY : TAXI_AVAILABLE;

    if (resp->type == RESP_ACCEPTED) {
        reply->state = TAXI_BUSY;
    } else if (resp->type != RESP_BUSY && resp->type != RESP_AVAILABLE) {
        return TAXI_ERROR;
    }
    return TAXI_OK;
}

enum taxi_status taxi_send_task(struct registry *reg, pid_t pid, int seconds,
                                struct taxi_reply *reply)
{
    struct message req = { REQ_TASK, seconds };
    struct message resp = { MSG_NONE, 0 };

    return convert(request(reg, pid, &req, &resp), &resp, reply);
}

enum taxi_status taxi_get_status(struct registry *reg, pid_t pid,
                                 struct taxi_reply *reply)
{
    struct message req = { REQ_STATUS, 0 };
    struct message resp = { MSG_NONE, 0 };

    return convert(request(reg, pid, &req, &resp), &resp, reply);
}

void taxi_shutdown(struct registry *reg)
{
    struct message stop = { REQ_STOP, 0 };

    for (struct driver_node *cur = reg->head; cur != NULL; cur = cur->next) {
        ipc_send(cur->fd, &stop);
        ipc_close(cur->fd);
        cur->fd = -1;
        waitpid(cur->pid, NULL, 0);
    }
    registry_free(reg);
}
