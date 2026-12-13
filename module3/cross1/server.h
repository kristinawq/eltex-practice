#ifndef SERVER_H
#define SERVER_H

#include <stddef.h>
#include <stdint.h>

#include "clients.h"
#include "rawudp.h"

enum server_event {
    SERVER_IDLE,
    SERVER_ECHO,
    SERVER_CLOSE,
    SERVER_ERROR
};

struct server {
    int                sockfd;
    uint16_t           port;
    struct client_list clients;
};

struct server_report {
    struct datagram request;
    char            reply[REPLY_MAX];
    size_t          reply_len;
};

int  server_start(struct server *srv, uint16_t port);

enum server_event server_step(struct server *srv, struct server_report *rep);

void server_stop(struct server *srv);

size_t server_make_reply(char *out, size_t cap,
                         const char *msg, size_t len, unsigned long number);

#endif
