#include <errno.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>

#include "ipc.h"

int ipc_pair(int fds[2])
{
    return socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fds);
}

int ipc_send(int fd, const struct message *msg)
{
    ssize_t n = send(fd, msg, sizeof(*msg), MSG_NOSIGNAL);

    return n == (ssize_t)sizeof(*msg) ? 0 : -1;
}

enum ipc_status ipc_wait(int fd, int timeout_ms)
{
    fd_set readfds;
    struct timeval tv;
    struct timeval *ptv = NULL;

    if (fd < 0 || fd >= FD_SETSIZE) {
        errno = EBADF;
        return IPC_ERROR;
    }

    FD_ZERO(&readfds);
    FD_SET(fd, &readfds);

    if (timeout_ms >= 0) {
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        ptv = &tv;
    }

    int rc = select(fd + 1, &readfds, NULL, NULL, ptv);
    if (rc < 0)
        return errno == EINTR ? IPC_INTR : IPC_ERROR;
    if (rc == 0)
        return IPC_TIMEOUT;
    return IPC_OK;
}

enum ipc_status ipc_recv(int fd, struct message *msg)
{
    ssize_t n = recv(fd, msg, sizeof(*msg), 0);

    if (n < 0) {
        if (errno == EINTR)
            return IPC_INTR;
        return errno == ECONNRESET ? IPC_CLOSED : IPC_ERROR;
    }
    if (n == 0)
        return IPC_CLOSED;
    if (n != (ssize_t)sizeof(*msg))
        return IPC_ERROR;
    return IPC_OK;
}

void ipc_close(int fd)
{
    if (fd >= 0)
        close(fd);
}
