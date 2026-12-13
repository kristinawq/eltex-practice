#ifndef CLIENT_H
#define CLIENT_H

#include <stddef.h>
#include <stdint.h>
#include <netinet/in.h>

#include "rawudp.h"

#define CLIENT_TIMEOUT_SEC 3

enum client_result {
    CLIENT_REPLY,
    CLIENT_TIMEOUT,
    CLIENT_INTERRUPTED,
    CLIENT_ERROR
};

struct client {
    int                sockfd;
    struct sockaddr_in local;
    struct sockaddr_in server;
};

int client_start(struct client *cl, const struct sockaddr_in *server,
                 uint16_t local_port);

int client_send(struct client *cl, const char *msg, size_t len);

enum client_result client_wait_reply(struct client *cl, struct datagram *reply);

int client_send_close(struct client *cl);

void client_stop(struct client *cl);

#endif
