#ifndef SNIFFER_H
#define SNIFFER_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define SN_MAC_LEN        6
#define SN_FRAME_MAX      65536
#define SN_PREVIEW_MAX    48
#define SN_DNS_PORT       53
#define SN_CHAT_PORT      5000
#define SN_LINE_MAX       512

typedef struct {
    unsigned char src_mac[SN_MAC_LEN];
    unsigned char dst_mac[SN_MAC_LEN];
    uint32_t src_ip;
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port; 
    uint16_t udp_length; 
    const unsigned char *payload; 
    size_t payload_len;
} UdpPacket;

typedef struct SnFilter {
    const char *name;
    const char *description;
    int (*match)(const struct SnFilter *self, const UdpPacket *pkt);
    unsigned short port;
} SnFilter;

enum {
    SN_PARSE_ERROR = -1, 
    SN_PARSE_SKIP  = 0, 
    SN_PARSE_OK    = 1
};

int sn_parse_frame(const unsigned char *frame, size_t len, UdpPacket *pkt);

int sn_filter_find(const char *spec, SnFilter *out);
const SnFilter *sn_filter_list(size_t *count);
int sn_chat_payload(const UdpPacket *pkt, char *type, size_t type_size,
                    char *name, size_t name_size, char *text, size_t text_size);
int sn_dns_summary(const UdpPacket *pkt, char *out, size_t size);

void sn_format_mac(const unsigned char *mac, char *out, size_t size);
void sn_format_ip(uint32_t ip, char *out, size_t size);
void sn_format_packet(const UdpPacket *pkt, const char *filter_name, unsigned long number,
                      double elapsed, char *out, size_t size);

typedef struct {
    int fd;
    int loopback_index;
    struct timespec started;
    unsigned long captured;
    unsigned long seen;
} SnCapture;

int sn_capture_open(SnCapture *cap, const char *ifname);
int sn_capture_next(SnCapture *cap, const SnFilter *filter, int timeout_ms,
                    unsigned char *frame, size_t frame_size, UdpPacket *pkt);
double sn_capture_elapsed(const SnCapture *cap);
void sn_capture_close(SnCapture *cap);

#endif
