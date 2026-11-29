#include "sniffer.h"

#include "udp_chat.h"

#include <arpa/inet.h>
#include <errno.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define ETH_HEADER_LEN   14
#define VLAN_TAG_LEN     4
#define IP_MIN_HEADER    20
#define UDP_HEADER_LEN   8
#define DNS_HEADER_LEN   12
#define IP_FLAG_MF       0x2000
#define IP_OFFSET_MASK   0x1FFF

static int fail(int err)
{
    errno = err;
    return -1;
}

static uint16_t read_u16(const unsigned char *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

int sn_parse_frame(const unsigned char *frame, size_t len, UdpPacket *pkt)
{
    const unsigned char *ip, *udp;
    size_t offset = ETH_HEADER_LEN;
    size_t ip_header_len, ip_total, ip_payload;
    uint16_t ethertype, frag;
    int first_fragment_of_many;

    if (frame == NULL || pkt == NULL)
        return fail(EINVAL);
    if (len < ETH_HEADER_LEN)
        return SN_PARSE_ERROR;

    ethertype = read_u16(frame + 12);
    while (ethertype == ETH_P_8021Q || ethertype == 0x88A8) {
        if (len < offset + VLAN_TAG_LEN + 2)
            return SN_PARSE_ERROR;
        ethertype = read_u16(frame + offset + 2);
        offset += VLAN_TAG_LEN;
    }
    if (ethertype != ETH_P_IP)
        return SN_PARSE_SKIP;

    if (len < offset + IP_MIN_HEADER)
        return SN_PARSE_ERROR;
    ip = frame + offset;
    if ((ip[0] >> 4) != 4)
        return SN_PARSE_ERROR;
    ip_header_len = (size_t)(ip[0] & 0x0F) * 4;
    ip_total = read_u16(ip + 2);
    if (ip_header_len < IP_MIN_HEADER || ip_total < ip_header_len ||
        len < offset + ip_total)
        return SN_PARSE_ERROR;
    if (ip[9] != IPPROTO_UDP)
        return SN_PARSE_SKIP;

    frag = read_u16(ip + 6);
    if ((frag & IP_OFFSET_MASK) != 0)
        return SN_PARSE_SKIP; 
    first_fragment_of_many = (frag & IP_FLAG_MF) != 0;

    ip_payload = ip_total - ip_header_len;
    if (ip_payload < UDP_HEADER_LEN)
        return SN_PARSE_ERROR;
    udp = ip + ip_header_len;

    memset(pkt, 0, sizeof *pkt);
    memcpy(pkt->dst_mac, frame, SN_MAC_LEN);
    memcpy(pkt->src_mac, frame + SN_MAC_LEN, SN_MAC_LEN);
    memcpy(&pkt->src_ip, ip + 12, sizeof pkt->src_ip);
    memcpy(&pkt->dst_ip, ip + 16, sizeof pkt->dst_ip);
    pkt->src_port = read_u16(udp);
    pkt->dst_port = read_u16(udp + 2);
    pkt->udp_length = read_u16(udp + 4);
    if (pkt->udp_length < UDP_HEADER_LEN)
        return SN_PARSE_ERROR;
    if (!first_fragment_of_many && pkt->udp_length > ip_payload)
        return SN_PARSE_ERROR;

    pkt->payload = udp + UDP_HEADER_LEN;
    pkt->payload_len = first_fragment_of_many ? ip_payload - UDP_HEADER_LEN
                                              : (size_t)pkt->udp_length - UDP_HEADER_LEN;
    return SN_PARSE_OK;
}

int sn_chat_payload(const UdpPacket *pkt, char *type, size_t type_size,
                    char *name, size_t name_size, char *text, size_t text_size)
{
    static const char *const TYPE_TEXT[] = { "JOIN", "MSG", "LEAVE" };
    char datagram[UDP_CHAT_DATAGRAM_SIZE + 1];
    UdpChatMsg msg;

    if (pkt == NULL || pkt->payload_len == 0 || pkt->payload_len > UDP_CHAT_DATAGRAM_SIZE)
        return 0;
    memcpy(datagram, pkt->payload, pkt->payload_len);
    datagram[pkt->payload_len] = '\0';
    if (udp_chat_decode(datagram, &msg) < 0)
        return 0;
    if (type != NULL)
        snprintf(type, type_size, "%s", TYPE_TEXT[msg.type]);
    if (name != NULL)
        snprintf(name, name_size, "%s", msg.name);
    if (text != NULL)
        snprintf(text, text_size, "%s", msg.text);
    return 1;
}

static const char *dns_type_name(unsigned type, char *buf, size_t size)
{
    switch (type) {
    case 1:  return "A";
    case 2:  return "NS";
    case 5:  return "CNAME";
    case 6:  return "SOA";
    case 12: return "PTR";
    case 15: return "MX";
    case 16: return "TXT";
    case 28: return "AAAA";
    case 255: return "ANY";
    default:
        snprintf(buf, size, "TYPE%u", type);
        return buf;
    }
}

static int dns_read_name(const unsigned char *msg, size_t len, size_t *pos, char *out, size_t size)
{
    size_t p = *pos, used = 0;

    for (;;) {
        unsigned label;

        if (p >= len)
            return -1;
        label = msg[p++];
        if (label == 0)
            break;
        if ((label & 0xC0) != 0 || p + label > len)
            return -1; 
        if (used + label + 2 > size)
            return -1;
        if (used > 0)
            out[used++] = '.';
        for (unsigned i = 0; i < label; i++) {
            unsigned char c = msg[p + i];

            out[used++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
        p += label;
    }
    out[used] = '\0';
    if (used == 0 && size > 1)
        snprintf(out, size, ".");
    *pos = p;
    return 0;
}

int sn_dns_summary(const UdpPacket *pkt, char *out, size_t size)
{
    const unsigned char *d;
    char name[256], type_buf[16];
    size_t pos = DNS_HEADER_LEN;
    unsigned id, flags, qd, an, rcode, qtype;
    int response;

    if (pkt == NULL || pkt->payload_len < DNS_HEADER_LEN)
        return 0;
    d = pkt->payload;
    id = read_u16(d);
    flags = read_u16(d + 2);
    qd = read_u16(d + 4);
    an = read_u16(d + 6);
    response = (flags & 0x8000) != 0;
    rcode = flags & 0x000F;

    if (qd == 0 || dns_read_name(d, pkt->payload_len, &pos, name, sizeof name) < 0 ||
        pos + 4 > pkt->payload_len) {
        snprintf(out, size, "DNS %s id=0x%04x", response ? "response" : "query", id);
        return 1;
    }
    qtype = read_u16(d + pos);
    if (response)
        snprintf(out, size, "DNS response id=0x%04x %s %s rcode=%u answers=%u", id,
                 dns_type_name(qtype, type_buf, sizeof type_buf), name, rcode, an);
    else
        snprintf(out, size, "DNS query id=0x%04x %s %s", id,
                 dns_type_name(qtype, type_buf, sizeof type_buf), name);
    return 1;
}

static int match_all(const SnFilter *self, const UdpPacket *pkt)
{
    (void)self;
    (void)pkt;
    return 1;
}

static int match_port(const SnFilter *self, const UdpPacket *pkt)
{
    return pkt->src_port == self->port || pkt->dst_port == self->port;
}

static int match_chat(const SnFilter *self, const UdpPacket *pkt)
{
    return match_port(self, pkt) && sn_chat_payload(pkt, NULL, 0, NULL, 0, NULL, 0);
}

static int match_dns(const SnFilter *self, const UdpPacket *pkt)
{
    return match_port(self, pkt) && pkt->payload_len >= DNS_HEADER_LEN;
}

static const SnFilter FILTERS[] = {
    { "chat", "сообщения чата из задания 6 (порт 5000, формат TYPE|id|имя|текст)", match_chat, SN_CHAT_PORT },
    { "dns",  "DNS-запросы и ответы (UDP, порт 53)",                                match_dns,  SN_DNS_PORT },
    { "port", "любые UDP-пакеты с заданным портом (port:N)",                        match_port, 0 },
    { "all",  "все UDP-пакеты",                                                      match_all,  0 }
};

const SnFilter *sn_filter_list(size_t *count)
{
    if (count != NULL)
        *count = sizeof FILTERS / sizeof FILTERS[0];
    return FILTERS;
}

static int parse_filter_port(const char *text, unsigned short *port)
{
    char *end;
    unsigned long value;

    if (text == NULL || *text < '0' || *text > '9')
        return -1;
    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || value < 1 || value > 65535)
        return -1;
    *port = (unsigned short)value;
    return 0;
}

int sn_filter_find(const char *spec, SnFilter *out)
{
    const char *colon;
    size_t name_len, count;
    const SnFilter *list = sn_filter_list(&count);

    if (spec == NULL || out == NULL)
        return fail(EINVAL);
    colon = strchr(spec, ':');
    name_len = colon != NULL ? (size_t)(colon - spec) : strlen(spec);

    for (size_t i = 0; i < count; i++) {
        if (strlen(list[i].name) != name_len || strncmp(list[i].name, spec, name_len) != 0)
            continue;
        *out = list[i];
        if (colon == NULL)
            return strcmp(out->name, "port") == 0 ? fail(EINVAL) : 0;
        if (strcmp(out->name, "all") == 0 || strcmp(out->name, "dns") == 0)
            return fail(EINVAL);
        return parse_filter_port(colon + 1, &out->port);
    }
    return fail(ENOENT);
}

void sn_format_mac(const unsigned char *mac, char *out, size_t size)
{
    snprintf(out, size, "%02x:%02x:%02x:%02x:%02x:%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

void sn_format_ip(uint32_t ip, char *out, size_t size)
{
    struct in_addr addr = { .s_addr = ip };

    if (inet_ntop(AF_INET, &addr, out, (socklen_t)size) == NULL && size > 0)
        out[0] = '\0';
}

static void preview(const UdpPacket *pkt, char *out, size_t size)
{
    size_t shown = pkt->payload_len < SN_PREVIEW_MAX ? pkt->payload_len : SN_PREVIEW_MAX;
    size_t used = 0;

    for (size_t i = 0; i < shown && used + 1 < size; i++) {
        unsigned char c = pkt->payload[i];

        out[used++] = (c >= 0x20 && c < 0x7F) ? (char)c : '.';
    }
    out[used] = '\0';
}

void sn_format_packet(const UdpPacket *pkt, const char *filter_name, unsigned long number,
                      double elapsed, char *out, size_t size)
{
    char src_mac[18], dst_mac[18], src_ip[INET_ADDRSTRLEN], dst_ip[INET_ADDRSTRLEN];
    char info[SN_LINE_MAX] = "";

    sn_format_mac(pkt->src_mac, src_mac, sizeof src_mac);
    sn_format_mac(pkt->dst_mac, dst_mac, sizeof dst_mac);
    sn_format_ip(pkt->src_ip, src_ip, sizeof src_ip);
    sn_format_ip(pkt->dst_ip, dst_ip, sizeof dst_ip);

    if (strcmp(filter_name, "chat") == 0) {
        char type[8], name[UDP_CHAT_NAME_SIZE], text[UDP_CHAT_TEXT_SIZE];

        if (sn_chat_payload(pkt, type, sizeof type, name, sizeof name, text, sizeof text))
            snprintf(info, sizeof info, "ЧАТ %s от %s%s%s", type, name,
                     text[0] != '\0' ? ": " : "", text);
    } else if (strcmp(filter_name, "dns") == 0) {
        sn_dns_summary(pkt, info, sizeof info);
    }
    if (info[0] == '\0') {
        char text[SN_PREVIEW_MAX + 1];

        preview(pkt, text, sizeof text);
        snprintf(info, sizeof info, "данные: \"%s\"%s", text,
                 pkt->payload_len > SN_PREVIEW_MAX ? "..." : "");
    }

    snprintf(out, size,
             "#%lu  t=%.6f с\n"
             "    MAC: %s -> %s\n"
             "    IP:  %s -> %s\n"
             "    UDP: порт %u -> %u, длина %u (данных %zu байт)\n"
             "    %s\n",
             number, elapsed, src_mac, dst_mac, src_ip, dst_ip,
             pkt->src_port, pkt->dst_port, pkt->udp_length, pkt->payload_len, info);
}

int sn_capture_open(SnCapture *cap, const char *ifname)
{
    struct sockaddr_ll bind_addr = { .sll_family = AF_PACKET, .sll_protocol = htons(ETH_P_ALL) };
    int fd;

    if (cap == NULL)
        return fail(EINVAL);
    memset(cap, 0, sizeof *cap);
    cap->fd = -1;

    if (ifname != NULL) {
        bind_addr.sll_ifindex = (int)if_nametoindex(ifname);
        if (bind_addr.sll_ifindex == 0)
            return fail(ENODEV);
    }
    fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
    if (fd < 0)
        return -1;
    if (ifname != NULL && bind(fd, (struct sockaddr *)&bind_addr, sizeof bind_addr) < 0) {
        int saved = errno;

        close(fd);
        return fail(saved);
    }
    cap->fd = fd;
    cap->loopback_index = (int)if_nametoindex("lo");
    clock_gettime(CLOCK_MONOTONIC, &cap->started);
    return 0;
}

double sn_capture_elapsed(const SnCapture *cap)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - cap->started.tv_sec) +
           (double)(now.tv_nsec - cap->started.tv_nsec) / 1e9;
}

int sn_capture_next(SnCapture *cap, const SnFilter *filter, int timeout_ms,
                    unsigned char *frame, size_t frame_size, UdpPacket *pkt)
{
    struct pollfd pfd = { .fd = cap->fd, .events = POLLIN };
    struct sockaddr_ll from;
    socklen_t from_len = sizeof from;
    ssize_t got;
    int ready;

    ready = poll(&pfd, 1, timeout_ms);
    if (ready < 0)
        return -1;
    if (ready == 0)
        return 2;

    got = recvfrom(cap->fd, frame, frame_size, 0, (struct sockaddr *)&from, &from_len);
    if (got < 0)
        return (errno == EINTR || errno == EAGAIN) ? 0 : -1;
    cap->seen++;
    if (from.sll_ifindex == cap->loopback_index && from.sll_pkttype == PACKET_OUTGOING)
        return 0;
    if (sn_parse_frame(frame, (size_t)got, pkt) != SN_PARSE_OK)
        return 0;
    if (!filter->match(filter, pkt))
        return 0;
    cap->captured++;
    return 1;
}

void sn_capture_close(SnCapture *cap)
{
    if (cap == NULL || cap->fd < 0)
        return;
    close(cap->fd);
    cap->fd = -1;
}
