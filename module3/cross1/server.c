#include <errno.h>
#include <string.h>
#include <arpa/inet.h>

#include "server.h"

int server_start(struct server *srv, uint16_t port)
{
    clients_init(&srv->clients);
    srv->port   = htons(port);
    srv->sockfd = rawudp_open(1);
    return srv->sockfd < 0 ? -1 : 0;
}

size_t server_make_reply(char *out, size_t cap,
                         const char *msg, size_t len, unsigned long number)
{
    char   digits[24];
    size_t n = 0;

    do {
        digits[n++] = (char)('0' + number % 10);
        number /= 10;
    } while (number > 0);

    if (len + 1 + n > cap)
        return 0;

    memcpy(out, msg, len);
    out[len] = ' ';

    for (size_t i = 0; i < n; i++)
        out[len + 1 + i] = digits[n - 1 - i];

    return len + 1 + n;
}

static int is_close(const struct datagram *d)
{
    return d->len == CLOSE_MSG_LEN &&
           memcmp(d->data, CLOSE_MSG, CLOSE_MSG_LEN) == 0;
}

enum server_event server_step(struct server *srv, struct server_report *rep)
{
    int rc = rawudp_recv(srv->sockfd, srv->port, &rep->request);

    if (rc == RAW_ERR) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return SERVER_IDLE;
        return SERVER_ERROR;
    }
    if (rc == RAW_SKIP)
        return SERVER_IDLE;

    const struct datagram *req = &rep->request;

    if (is_close(req)) {
        clients_remove(&srv->clients, &req->src);
        return SERVER_CLOSE;
    }

    if (req->len > MSG_MAX)
        return SERVER_IDLE;

    unsigned long number = clients_next_number(&srv->clients, &req->src);
    if (number == 0) {
        errno = ENOMEM;
        return SERVER_ERROR;
    }

    rep->reply_len = server_make_reply(rep->reply, sizeof(rep->reply),
                                       req->data, req->len, number);

    if (rawudp_send(srv->sockfd, &req->dst, &req->src,
                    rep->reply, rep->reply_len) < 0)
        return SERVER_ERROR;

    return SERVER_ECHO;
}

void server_stop(struct server *srv)
{
    clients_free(&srv->clients);
    rawudp_close(srv->sockfd);
    srv->sockfd = -1;
}
