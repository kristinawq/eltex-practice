#ifndef NETUTIL_H
#define NETUTIL_H

#include <stdint.h>
#include <netinet/in.h>

int net_parse_port(const char *text, uint16_t *port);

int net_resolve(const char *host, uint16_t port, struct sockaddr_in *out);

int net_local_ip(const struct sockaddr_in *remote, struct in_addr *local);

#endif
