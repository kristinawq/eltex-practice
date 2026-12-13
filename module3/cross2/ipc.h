#ifndef IPC_H
#define IPC_H

#include "protocol.h"

enum ipc_status {
    IPC_OK,
    IPC_TIMEOUT,
    IPC_INTR,
    IPC_CLOSED,
    IPC_ERROR
};

int ipc_pair(int fds[2]);
int ipc_send(int fd, const struct message *msg);
enum ipc_status ipc_wait(int fd, int timeout_ms);
enum ipc_status ipc_recv(int fd, struct message *msg);
void ipc_close(int fd);

#endif
