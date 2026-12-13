#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/udp.h>

#include "rawudp.h"

struct pseudo_header {
    uint32_t saddr;
    uint32_t daddr;
    uint8_t  zero;
    uint8_t  protocol;
    uint16_t udp_len;
};

int rawudp_open(int timeout_sec)
{
    int sockfd = socket(AF_INET, SOCK_RAW, IPPROTO_UDP);
    if (sockfd < 0)
        return -1;

    int on = 1;
    if (setsockopt(sockfd, IPPROTO_IP, IP_HDRINCL, &on, sizeof(on)) < 0)
        goto fail;

    struct timeval tv;
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    if (setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0)
        goto fail;

    return sockfd;

fail:
    {
        int saved = errno;
        close(sockfd);
        errno = saved;
    }
    return -1;
}

void rawudp_close(int sockfd)
{
    if (sockfd >= 0)
        close(sockfd);
}

uint16_t rawudp_checksum(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t sum = 0;

    while (len > 1) {
        uint16_t word;
        memcpy(&word, p, 2);
        sum += word;
        p += 2;
        len -= 2;
    }

    if (len == 1) {
        uint16_t word = 0;
        memcpy(&word, p, 1);
        sum += word;
    }

    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);

    return (uint16_t)~sum;
}

static uint16_t udp_checksum(const struct iphdr *ip, const struct udphdr *udp,
                             size_t udp_len)
{
    uint8_t buf[sizeof(struct pseudo_header) + sizeof(struct udphdr) + REPLY_MAX];
    struct pseudo_header ph;

    ph.saddr    = ip->saddr;
    ph.daddr    = ip->daddr;
    ph.zero     = 0;
    ph.protocol = IPPROTO_UDP;
    ph.udp_len  = htons((uint16_t)udp_len);

    memcpy(buf, &ph, sizeof(ph));
    memcpy(buf + sizeof(ph), udp, udp_len);

    uint16_t sum = rawudp_checksum(buf, sizeof(ph) + udp_len);

    return sum == 0 ? 0xFFFF : sum;
}

size_t rawudp_build(uint8_t *packet, size_t cap,
                    const struct sockaddr_in *src,
                    const struct sockaddr_in *dst,
                    const void *data, size_t len)
{
    size_t udp_len = sizeof(struct udphdr) + len;
    size_t total   = sizeof(struct iphdr) + udp_len;

    if (len > REPLY_MAX || total > cap)
        return 0;

    struct iphdr  ip;
    struct udphdr udp;

    memset(&ip, 0, sizeof(ip));
    ip.version  = 4;
    ip.ihl      = sizeof(struct iphdr) / 4;
    ip.tos      = 0;
    ip.tot_len  = htons((uint16_t)total);
    ip.id       = 0;
    ip.frag_off = 0;
    ip.ttl      = 64;
    ip.protocol = IPPROTO_UDP;
    ip.check    = 0;
    ip.saddr    = src->sin_addr.s_addr;
    ip.daddr    = dst->sin_addr.s_addr;

    memset(&udp, 0, sizeof(udp));
    udp.source = src->sin_port;
    udp.dest   = dst->sin_port;
    udp.len    = htons((uint16_t)udp_len);
    udp.check  = 0;

    uint8_t *udp_pos  = packet + sizeof(ip);
    uint8_t *data_pos = udp_pos + sizeof(udp);

    memcpy(packet, &ip, sizeof(ip));
    memcpy(udp_pos, &udp, sizeof(udp));
    memcpy(data_pos, data, len);

    udp.check = udp_checksum(&ip, (const struct udphdr *)udp_pos, udp_len);
    memcpy(udp_pos, &udp, sizeof(udp));

    return total;
}

int rawudp_parse(const uint8_t *packet, size_t size, struct datagram *out)
{
    struct iphdr  ip;
    struct udphdr udp;

    if (size < sizeof(ip))
        return RAW_SKIP;
    memcpy(&ip, packet, sizeof(ip));

    size_t ip_len = (size_t)ip.ihl * 4;
    if (ip.version != 4 || ip.protocol != IPPROTO_UDP ||
        ip_len < sizeof(ip) || size < ip_len + sizeof(udp))
        return RAW_SKIP;

    memcpy(&udp, packet + ip_len, sizeof(udp));

    size_t udp_len = ntohs(udp.len);
    if (udp_len < sizeof(udp) || udp_len > size - ip_len)
        return RAW_SKIP;

    size_t data_len = udp_len - sizeof(udp);
    if (data_len > sizeof(out->data))
        return RAW_SKIP;

    memset(&out->src, 0, sizeof(out->src));
    out->src.sin_family      = AF_INET;
    out->src.sin_addr.s_addr = ip.saddr;
    out->src.sin_port        = udp.source;

    memset(&out->dst, 0, sizeof(out->dst));
    out->dst.sin_family      = AF_INET;
    out->dst.sin_addr.s_addr = ip.daddr;
    out->dst.sin_port        = udp.dest;

    out->len = data_len;
    memcpy(out->data, packet + ip_len + sizeof(udp), data_len);

    return RAW_OK;
}

int rawudp_send(int sockfd,
                const struct sockaddr_in *src,
                const struct sockaddr_in *dst,
                const void *data, size_t len)
{
    uint8_t packet[sizeof(struct iphdr) + sizeof(struct udphdr) + REPLY_MAX];

    size_t total = rawudp_build(packet, sizeof(packet), src, dst, data, len);
    if (total == 0) {
        errno = EMSGSIZE;
        return -1;
    }

    ssize_t sent = sendto(sockfd, packet, total, 0,
                          (const struct sockaddr *)dst, sizeof(*dst));

    return sent < 0 ? -1 : 0;
}

int rawudp_recv(int sockfd, uint16_t local_port, struct datagram *out)
{
    static uint8_t packet[PACKET_MAX];
    struct sockaddr_in from;
    socklen_t from_len = sizeof(from);

    ssize_t n = recvfrom(sockfd, packet, sizeof(packet), 0,
                         (struct sockaddr *)&from, &from_len);
    if (n < 0)
        return RAW_ERR;

    if (rawudp_parse(packet, (size_t)n, out) != RAW_OK)
        return RAW_SKIP;

    if (out->dst.sin_port != local_port)
        return RAW_SKIP;

    return RAW_OK;
}

void rawudp_drain(int sockfd)
{
    uint8_t byte;

    for (int i = 0; i < 10000; i++) {
        if (recv(sockfd, &byte, sizeof(byte), MSG_DONTWAIT) < 0)
            break;
    }
}
