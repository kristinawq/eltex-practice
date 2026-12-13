#include <errno.h>
#include <string.h>
#include <time.h>
#include <arpa/inet.h>

#include "client.h"
#include "netutil.h"
#include "signals.h"

int client_start(struct client *cl, const struct sockaddr_in *server,
                 uint16_t local_port)
{
    cl->sockfd = -1;
    cl->server = *server;

    memset(&cl->local, 0, sizeof(cl->local));
    cl->local.sin_family = AF_INET;
    cl->local.sin_port   = htons(local_port);

    if (net_local_ip(server, &cl->local.sin_addr) < 0)
        return -1;

    cl->sockfd = rawudp_open(1);
    return cl->sockfd < 0 ? -1 : 0;
}

int client_send(struct client *cl, const char *msg, size_t len)
{
    rawudp_drain(cl->sockfd);
    return rawudp_send(cl->sockfd, &cl->local, &cl->server, msg, len);
}

enum client_result client_wait_reply(struct client *cl, struct datagram *reply)
{
    time_t deadline = time(NULL) + CLIENT_TIMEOUT_SEC;

    while (time(NULL) <= deadline) {
        if (signals_received())
            return CLIENT_INTERRUPTED;

        int rc = rawudp_recv(cl->sockfd, cl->local.sin_port, reply);

        if (rc == RAW_ERR) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                continue;
            return CLIENT_ERROR;
        }

        if (rc == RAW_OK &&
            reply->src.sin_addr.s_addr == cl->server.sin_addr.s_addr &&
            reply->src.sin_port == cl->server.sin_port)
            return CLIENT_REPLY;
    }
    return CLIENT_TIMEOUT;
}

int client_send_close(struct client *cl)
{
    return rawudp_send(cl->sockfd, &cl->local, &cl->server,
                       CLOSE_MSG, CLOSE_MSG_LEN);
}

void client_stop(struct client *cl)
{
    rawudp_close(cl->sockfd);
    cl->sockfd = -1;
}
