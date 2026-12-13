#ifndef RAWUDP_H
#define RAWUDP_H

#include <stddef.h>
#include <stdint.h>
#include <netinet/in.h>

#include "protocol.h"

#define RAW_OK       1
#define RAW_SKIP     0
#define RAW_ERR    (-1)

struct datagram {
    struct sockaddr_in src;
    struct sockaddr_in dst;
    size_t             len;
    char               data[REPLY_MAX];
};

int rawudp_open(int timeout_sec);

void rawudp_close(int sockfd);

uint16_t rawudp_checksum(const void *data, size_t len);

size_t rawudp_build(uint8_t *packet, size_t cap,
                    const struct sockaddr_in *src,
                    const struct sockaddr_in *dst,
                    const void *data, size_t len);

int rawudp_parse(const uint8_t *packet, size_t size, struct datagram *out);

int rawudp_send(int sockfd,
                const struct sockaddr_in *src,
                const struct sockaddr_in *dst,
                const void *data, size_t len);

int rawudp_recv(int sockfd, uint16_t local_port, struct datagram *out);

void rawudp_drain(int sockfd);

#endif
