#include "unity.h"
#include "sniffer.h"
#include "udp_chat.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static const unsigned char DST_MAC[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
static const unsigned char SRC_MAC[6] = { 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff };

typedef struct {
    int vlan;
    int ihl_words;
    int protocol;
    unsigned frag; 
    unsigned ethertype;
    int padding; 
    int udp_len_override;
    int ip_total_override;
} Spec;

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static size_t build(unsigned char *buf, const Spec *spec, unsigned short sport, unsigned short dport,
                    const void *payload, size_t plen)
{
    size_t off = 0, ip_off;
    int ihl = spec->ihl_words != 0 ? spec->ihl_words : 5;
    unsigned ethertype = spec->ethertype != 0 ? spec->ethertype : 0x0800;
    size_t ip_len = (size_t)ihl * 4 + 8 + plen;

    memset(buf, 0, 2048);
    memcpy(buf, DST_MAC, 6);
    memcpy(buf + 6, SRC_MAC, 6);
    off = 12;
    if (spec->vlan) {
        put16(buf + off, 0x8100);
        put16(buf + off + 2, 5);
        off += 4;
    }
    put16(buf + off, ethertype);
    off += 2;
    ip_off = off;
    buf[ip_off] = (unsigned char)(0x40 | ihl);
    put16(buf + ip_off + 2, spec->ip_total_override != 0 ? (unsigned)spec->ip_total_override : (unsigned)ip_len);
    put16(buf + ip_off + 6, spec->frag);
    buf[ip_off + 8] = 64;
    buf[ip_off + 9] = (unsigned char)(spec->protocol != 0 ? spec->protocol : 17);
    buf[ip_off + 12] = 192; buf[ip_off + 13] = 168; buf[ip_off + 14] = 1; buf[ip_off + 15] = 10;
    buf[ip_off + 16] = 192; buf[ip_off + 17] = 168; buf[ip_off + 18] = 1; buf[ip_off + 19] = 20;
    off = ip_off + (size_t)ihl * 4;
    put16(buf + off, sport);
    put16(buf + off + 2, dport);
    put16(buf + off + 4, spec->udp_len_override != 0 ? (unsigned)spec->udp_len_override : (unsigned)(8 + plen));
    memcpy(buf + off + 8, payload, plen);
    return off + 8 + plen + (size_t)spec->padding;
}

static unsigned char frame[2048];
static UdpPacket pkt;

void setUp(void) { memset(&pkt, 0, sizeof pkt); }
void tearDown(void) {}

void test_parse_plain_udp(void)
{
    Spec s = { 0 };
    size_t n = build(frame, &s, 5000, 5001, "hello", 5);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_MEMORY(SRC_MAC, pkt.src_mac, 6);
    TEST_ASSERT_EQUAL_MEMORY(DST_MAC, pkt.dst_mac, 6);
    TEST_ASSERT_EQUAL_UINT16(5000, pkt.src_port);
    TEST_ASSERT_EQUAL_UINT16(5001, pkt.dst_port);
    TEST_ASSERT_EQUAL_UINT16(13, pkt.udp_length);
    TEST_ASSERT_EQUAL_size_t(5, pkt.payload_len);
    TEST_ASSERT_EQUAL_MEMORY("hello", pkt.payload, 5);
    TEST_ASSERT_EQUAL_UINT32(inet_addr("192.168.1.10"), pkt.src_ip);
    TEST_ASSERT_EQUAL_UINT32(inet_addr("192.168.1.20"), pkt.dst_ip);
}

void test_parse_payload_points_into_frame(void)
{
    Spec s = { 0 };
    size_t n = build(frame, &s, 1, 2, "abc", 3);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_PTR(frame + 14 + 20 + 8, pkt.payload);
}

void test_parse_empty_payload(void)
{
    Spec s = { 0 };
    size_t n = build(frame, &s, 1, 2, "", 0);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_size_t(0, pkt.payload_len);
}

void test_parse_vlan_tag(void)
{
    Spec s = { .vlan = 1 };
    size_t n = build(frame, &s, 53, 4000, "xy", 2);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_UINT16(53, pkt.src_port);
    TEST_ASSERT_EQUAL_size_t(2, pkt.payload_len);
}

void test_parse_ip_options(void)
{
    Spec s = { .ihl_words = 7 };
    size_t n = build(frame, &s, 10, 20, "data", 4);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_UINT16(10, pkt.src_port);
    TEST_ASSERT_EQUAL_MEMORY("data", pkt.payload, 4);
}

void test_parse_ethernet_padding_ignored(void)
{
    Spec s = { .padding = 20 };
    size_t n = build(frame, &s, 10, 20, "ab", 2);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_size_t(2, pkt.payload_len);
}

void test_parse_skips_non_ipv4(void)
{
    Spec s = { .ethertype = 0x0806 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_SKIP, sn_parse_frame(frame, n, &pkt));
}

void test_parse_skips_tcp(void)
{
    Spec s = { .protocol = 6 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_SKIP, sn_parse_frame(frame, n, &pkt));
}

void test_parse_skips_non_first_fragment(void)
{
    Spec s = { .frag = 0x00B9 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_SKIP, sn_parse_frame(frame, n, &pkt));
}

void test_parse_first_fragment_accepts_longer_udp_length(void)
{
    Spec s = { .frag = 0x2000, .udp_len_override = 3000 };
    size_t n = build(frame, &s, 1, 2, "partial", 7);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    TEST_ASSERT_EQUAL_size_t(7, pkt.payload_len);
}

void test_parse_too_short_ethernet(void)
{
    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, 13, &pkt));
}

void test_parse_truncated_ip_header(void)
{
    Spec s = { 0 };

    build(frame, &s, 1, 2, "x", 1);
    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, 14 + 10, &pkt));
}

void test_parse_ip_total_longer_than_frame(void)
{
    Spec s = { .ip_total_override = 500 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, n, &pkt));
}

void test_parse_ihl_too_small(void)
{
    Spec s = { 0 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    frame[14] = 0x44;
    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, n, &pkt));
}

void test_parse_wrong_ip_version(void)
{
    Spec s = { 0 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    frame[14] = 0x65;
    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, n, &pkt));
}

void test_parse_udp_length_beyond_ip_payload(void)
{
    Spec s = { .udp_len_override = 100 };
    size_t n = build(frame, &s, 1, 2, "x", 1);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, n, &pkt));
}

void test_parse_udp_length_below_header(void)
{
    Spec s = { .udp_len_override = 4 };
    size_t n = build(frame, &s, 1, 2, "xxxx", 4);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, n, &pkt));
}

void test_parse_ip_payload_shorter_than_udp_header(void)
{
    Spec s = { .ip_total_override = 24 };
    size_t n = build(frame, &s, 1, 2, "xxxx", 4);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_ERROR, sn_parse_frame(frame, n, &pkt));
}

void test_parse_null_arguments(void)
{
    TEST_ASSERT_EQUAL_INT(-1, sn_parse_frame(NULL, 100, &pkt));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
    TEST_ASSERT_EQUAL_INT(-1, sn_parse_frame(frame, 100, NULL));
}


static void make_chat(UdpPacket *p, unsigned short sport, unsigned short dport, const char *text)
{
    memset(p, 0, sizeof *p);
    p->src_port = sport;
    p->dst_port = dport;
    p->payload = (const unsigned char *)text;
    p->payload_len = strlen(text);
}

void test_filter_list_has_four(void)
{
    size_t count = 0;
    const SnFilter *list = sn_filter_list(&count);

    TEST_ASSERT_NOT_NULL(list);
    TEST_ASSERT_EQUAL_size_t(4, count);
}

void test_filter_find_chat_default_port(void)
{
    SnFilter f;

    TEST_ASSERT_EQUAL_INT(0, sn_filter_find("chat", &f));
    TEST_ASSERT_EQUAL_STRING("chat", f.name);
    TEST_ASSERT_EQUAL_UINT16(5000, f.port);
}

void test_filter_find_chat_custom_port(void)
{
    SnFilter f;

    TEST_ASSERT_EQUAL_INT(0, sn_filter_find("chat:6000", &f));
    TEST_ASSERT_EQUAL_UINT16(6000, f.port);
}

void test_filter_find_dns_and_all(void)
{
    SnFilter f;

    TEST_ASSERT_EQUAL_INT(0, sn_filter_find("dns", &f));
    TEST_ASSERT_EQUAL_UINT16(53, f.port);
    TEST_ASSERT_EQUAL_INT(0, sn_filter_find("all", &f));
    TEST_ASSERT_EQUAL_STRING("all", f.name);
}

void test_filter_find_port(void)
{
    SnFilter f;

    TEST_ASSERT_EQUAL_INT(0, sn_filter_find("port:123", &f));
    TEST_ASSERT_EQUAL_UINT16(123, f.port);
}

void test_filter_find_rejects_bad_specs(void)
{
    SnFilter f;

    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("port", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("port:", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("port:0", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("port:65536", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("port:12ab", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("dns:5", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("all:1", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("chat:abc", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("tcp", &f));
    TEST_ASSERT_EQUAL_INT(ENOENT, errno);
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("", &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find(NULL, &f));
    TEST_ASSERT_EQUAL_INT(-1, sn_filter_find("all", NULL));
}

void test_filter_chat_matches_valid_message(void)
{
    SnFilter f;
    UdpPacket p;

    sn_filter_find("chat", &f);
    make_chat(&p, 5000, 5000, "MSG|12345|alice|hi");
    TEST_ASSERT_TRUE(f.match(&f, &p));
    make_chat(&p, 40000, 5000, "JOIN|1|bob|");
    TEST_ASSERT_TRUE(f.match(&f, &p));
    make_chat(&p, 5000, 40000, "LEAVE|1|bob|");
    TEST_ASSERT_TRUE(f.match(&f, &p));
}

void test_filter_chat_rejects_wrong_port_or_payload(void)
{
    SnFilter f;
    UdpPacket p;

    sn_filter_find("chat", &f);
    make_chat(&p, 4000, 4001, "MSG|12345|alice|hi");
    TEST_ASSERT_FALSE(f.match(&f, &p));
    make_chat(&p, 5000, 5000, "hello world");
    TEST_ASSERT_FALSE(f.match(&f, &p));
    make_chat(&p, 5000, 5000, "");
    TEST_ASSERT_FALSE(f.match(&f, &p));
    make_chat(&p, 5000, 5000, "BYE|1|a|b");
    TEST_ASSERT_FALSE(f.match(&f, &p));
}

void test_filter_chat_custom_port(void)
{
    SnFilter f;
    UdpPacket p;

    sn_filter_find("chat:6000", &f);
    make_chat(&p, 6000, 6000, "MSG|1|a|b");
    TEST_ASSERT_TRUE(f.match(&f, &p));
    make_chat(&p, 5000, 5000, "MSG|1|a|b");
    TEST_ASSERT_FALSE(f.match(&f, &p));
}

void test_filter_dns(void)
{
    SnFilter f;
    UdpPacket p;
    unsigned char dns[20] = { 0 };

    sn_filter_find("dns", &f);
    memset(&p, 0, sizeof p);
    p.src_port = 40000; p.dst_port = 53; p.payload = dns; p.payload_len = 20;
    TEST_ASSERT_TRUE(f.match(&f, &p));
    p.src_port = 53; p.dst_port = 40000;
    TEST_ASSERT_TRUE(f.match(&f, &p));
    p.payload_len = 11;
    TEST_ASSERT_FALSE(f.match(&f, &p));
    p.payload_len = 20; p.src_port = 1000; p.dst_port = 2000;
    TEST_ASSERT_FALSE(f.match(&f, &p));
}

void test_filter_port_and_all(void)
{
    SnFilter f;
    UdpPacket p;

    make_chat(&p, 1111, 123, "x");
    sn_filter_find("port:123", &f);
    TEST_ASSERT_TRUE(f.match(&f, &p));
    sn_filter_find("port:124", &f);
    TEST_ASSERT_FALSE(f.match(&f, &p));
    sn_filter_find("all", &f);
    TEST_ASSERT_TRUE(f.match(&f, &p));
}

void test_chat_payload_fields(void)
{
    UdpPacket p;
    char type[8], name[32], text[256];

    make_chat(&p, 5000, 5000, "MSG|77|alice|hello there");
    TEST_ASSERT_TRUE(sn_chat_payload(&p, type, sizeof type, name, sizeof name, text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("MSG", type);
    TEST_ASSERT_EQUAL_STRING("alice", name);
    TEST_ASSERT_EQUAL_STRING("hello there", text);
}

void test_chat_payload_not_terminated_in_frame(void)
{
    UdpPacket p;
    unsigned char raw[5] = { 'M', 'S', 'G', '|', '1' };

    memset(&p, 0, sizeof p);
    p.payload = raw;
    p.payload_len = sizeof raw;
    TEST_ASSERT_FALSE(sn_chat_payload(&p, NULL, 0, NULL, 0, NULL, 0));
}

void test_chat_payload_too_long(void)
{
    UdpPacket p;
    unsigned char big[UDP_CHAT_DATAGRAM_SIZE + 10];

    memset(big, 'a', sizeof big);
    memset(&p, 0, sizeof p);
    p.payload = big;
    p.payload_len = sizeof big;
    TEST_ASSERT_FALSE(sn_chat_payload(&p, NULL, 0, NULL, 0, NULL, 0));
    TEST_ASSERT_FALSE(sn_chat_payload(NULL, NULL, 0, NULL, 0, NULL, 0));
}

static size_t make_dns(unsigned char *buf, unsigned flags, unsigned an, unsigned qtype, const char *labels)
{
    size_t n = 12, len = strlen(labels);

    memset(buf, 0, 128);
    put16(buf, 0xBEEF);
    put16(buf + 2, flags);
    put16(buf + 4, 1);
    put16(buf + 6, an);
    memcpy(buf + n, labels, len + 1);
    n += len + 1;
    put16(buf + n, qtype);
    put16(buf + n + 2, 1);
    return n + 4;
}

void test_dns_summary_query(void)
{
    UdpPacket p;
    unsigned char d[128];
    char out[128];

    memset(&p, 0, sizeof p);
    p.payload = d;
    p.payload_len = make_dns(d, 0x0100, 0, 1, "\3www\7example\3com");
    TEST_ASSERT_TRUE(sn_dns_summary(&p, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("DNS query id=0xbeef A www.example.com", out);
}

void test_dns_summary_response(void)
{
    UdpPacket p;
    unsigned char d[128];
    char out[128];

    memset(&p, 0, sizeof p);
    p.payload = d;
    p.payload_len = make_dns(d, 0x8183, 2, 28, "\2ya\2ru");
    TEST_ASSERT_TRUE(sn_dns_summary(&p, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("DNS response id=0xbeef AAAA ya.ru rcode=3 answers=2", out);
}

void test_dns_summary_unknown_type(void)
{
    UdpPacket p;
    unsigned char d[128];
    char out[128];

    memset(&p, 0, sizeof p);
    p.payload = d;
    p.payload_len = make_dns(d, 0x0100, 0, 99, "\1a");
    sn_dns_summary(&p, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "TYPE99 a"));
}

void test_dns_summary_broken_name_falls_back(void)
{
    UdpPacket p;
    unsigned char d[128];
    char out[128];

    memset(&p, 0, sizeof p);
    p.payload = d;
    p.payload_len = make_dns(d, 0x0100, 0, 1, "\1a");
    d[12] = 50;
    TEST_ASSERT_TRUE(sn_dns_summary(&p, out, sizeof out));
    TEST_ASSERT_EQUAL_STRING("DNS query id=0xbeef", out);
}

void test_dns_summary_too_short(void)
{
    UdpPacket p;
    unsigned char d[8] = { 0 };
    char out[32] = "";

    memset(&p, 0, sizeof p);
    p.payload = d;
    p.payload_len = sizeof d;
    TEST_ASSERT_FALSE(sn_dns_summary(&p, out, sizeof out));
    TEST_ASSERT_FALSE(sn_dns_summary(NULL, out, sizeof out));
}

void test_format_mac_and_ip(void)
{
    char mac[18], ip[INET_ADDRSTRLEN];

    sn_format_mac(SRC_MAC, mac, sizeof mac);
    TEST_ASSERT_EQUAL_STRING("aa:bb:cc:dd:ee:ff", mac);
    sn_format_ip(inet_addr("10.1.2.3"), ip, sizeof ip);
    TEST_ASSERT_EQUAL_STRING("10.1.2.3", ip);
}

void test_format_packet_contains_required_fields(void)
{
    Spec s = { 0 };
    char out[SN_LINE_MAX * 2];
    size_t n = build(frame, &s, 5000, 5001, "MSG|9|alice|hi", 14);

    TEST_ASSERT_EQUAL_INT(SN_PARSE_OK, sn_parse_frame(frame, n, &pkt));
    sn_format_packet(&pkt, "chat", 3, 1.5, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "#3"));
    TEST_ASSERT_NOT_NULL(strstr(out, "t=1.500000"));
    TEST_ASSERT_NOT_NULL(strstr(out, "aa:bb:cc:dd:ee:ff -> 11:22:33:44:55:66"));
    TEST_ASSERT_NOT_NULL(strstr(out, "192.168.1.10 -> 192.168.1.20"));
    TEST_ASSERT_NOT_NULL(strstr(out, "5000 -> 5001"));
    TEST_ASSERT_NOT_NULL(strstr(out, "ЧАТ MSG от alice: hi"));
}

void test_format_packet_dns_and_raw(void)
{
    Spec s = { 0 };
    unsigned char d[128];
    char out[SN_LINE_MAX * 2];
    size_t dlen = make_dns(d, 0x0100, 0, 1, "\1a\3com");
    size_t n = build(frame, &s, 40000, 53, d, dlen);

    sn_parse_frame(frame, n, &pkt);
    sn_format_packet(&pkt, "dns", 1, 0.0, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "DNS query id=0xbeef A a.com"));

    n = build(frame, &s, 1, 2, "ab\x01zz", 5);
    sn_parse_frame(frame, n, &pkt);
    sn_format_packet(&pkt, "all", 1, 0.0, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "данные: \"ab.zz\""));
}

void test_format_packet_long_payload_is_cut(void)
{
    Spec s = { 0 };
    char big[200];
    char out[SN_LINE_MAX * 2];
    size_t n;

    memset(big, 'q', sizeof big);
    n = build(frame, &s, 1, 2, big, sizeof big);
    sn_parse_frame(frame, n, &pkt);
    sn_format_packet(&pkt, "all", 1, 0.0, out, sizeof out);
    TEST_ASSERT_NOT_NULL(strstr(out, "..."));
    TEST_ASSERT_NOT_NULL(strstr(out, "200 байт"));
}

void test_capture_open_unknown_interface(void)
{
    SnCapture cap;

    TEST_ASSERT_EQUAL_INT(-1, sn_capture_open(&cap, "nonexistent0"));
    TEST_ASSERT_EQUAL_INT(ENODEV, errno);
    TEST_ASSERT_EQUAL_INT(-1, sn_capture_open(NULL, "lo"));
}

void test_capture_loopback_end_to_end(void)
{
    SnCapture cap;
    SnFilter f;
    UdpPacket got;
    static unsigned char buf[SN_FRAME_MAX];
    struct sockaddr_in to = { .sin_family = AF_INET, .sin_port = htons(34567) };
    int sock, rc, matched = 0, spins = 0;

    if (sn_capture_open(&cap, "lo") < 0) {
        TEST_IGNORE_MESSAGE("нет прав на сырые сокеты (нужен root)");
        return;
    }
    TEST_ASSERT_EQUAL_INT(0, sn_filter_find("port:34567", &f));
    inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    TEST_ASSERT_TRUE(sock >= 0);
    TEST_ASSERT_EQUAL_INT(5, (int)sendto(sock, "probe", 5, 0, (struct sockaddr *)&to, sizeof to));

    while (spins++ < 20) {
        rc = sn_capture_next(&cap, &f, 100, buf, sizeof buf, &got);
        TEST_ASSERT_TRUE(rc >= 0);
        if (rc == 1) {
            matched++;
            TEST_ASSERT_EQUAL_UINT16(34567, got.dst_port);
            TEST_ASSERT_EQUAL_size_t(5, got.payload_len);
            TEST_ASSERT_EQUAL_MEMORY("probe", got.payload, 5);
            TEST_ASSERT_EQUAL_UINT32(inet_addr("127.0.0.1"), got.src_ip);
        }
    }
    TEST_ASSERT_EQUAL_INT(1, matched);
    TEST_ASSERT_EQUAL_UINT(1, cap.captured);
    TEST_ASSERT_TRUE(sn_capture_elapsed(&cap) > 0.0);
    close(sock);
    sn_capture_close(&cap);
    sn_capture_close(&cap);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_plain_udp);
    RUN_TEST(test_parse_payload_points_into_frame);
    RUN_TEST(test_parse_empty_payload);
    RUN_TEST(test_parse_vlan_tag);
    RUN_TEST(test_parse_ip_options);
    RUN_TEST(test_parse_ethernet_padding_ignored);
    RUN_TEST(test_parse_skips_non_ipv4);
    RUN_TEST(test_parse_skips_tcp);
    RUN_TEST(test_parse_skips_non_first_fragment);
    RUN_TEST(test_parse_first_fragment_accepts_longer_udp_length);
    RUN_TEST(test_parse_too_short_ethernet);
    RUN_TEST(test_parse_truncated_ip_header);
    RUN_TEST(test_parse_ip_total_longer_than_frame);
    RUN_TEST(test_parse_ihl_too_small);
    RUN_TEST(test_parse_wrong_ip_version);
    RUN_TEST(test_parse_udp_length_beyond_ip_payload);
    RUN_TEST(test_parse_udp_length_below_header);
    RUN_TEST(test_parse_ip_payload_shorter_than_udp_header);
    RUN_TEST(test_parse_null_arguments);
    RUN_TEST(test_filter_list_has_four);
    RUN_TEST(test_filter_find_chat_default_port);
    RUN_TEST(test_filter_find_chat_custom_port);
    RUN_TEST(test_filter_find_dns_and_all);
    RUN_TEST(test_filter_find_port);
    RUN_TEST(test_filter_find_rejects_bad_specs);
    RUN_TEST(test_filter_chat_matches_valid_message);
    RUN_TEST(test_filter_chat_rejects_wrong_port_or_payload);
    RUN_TEST(test_filter_chat_custom_port);
    RUN_TEST(test_filter_dns);
    RUN_TEST(test_filter_port_and_all);
    RUN_TEST(test_chat_payload_fields);
    RUN_TEST(test_chat_payload_not_terminated_in_frame);
    RUN_TEST(test_chat_payload_too_long);
    RUN_TEST(test_dns_summary_query);
    RUN_TEST(test_dns_summary_response);
    RUN_TEST(test_dns_summary_unknown_type);
    RUN_TEST(test_dns_summary_broken_name_falls_back);
    RUN_TEST(test_dns_summary_too_short);
    RUN_TEST(test_format_mac_and_ip);
    RUN_TEST(test_format_packet_contains_required_fields);
    RUN_TEST(test_format_packet_dns_and_raw);
    RUN_TEST(test_format_packet_long_payload_is_cut);
    RUN_TEST(test_capture_open_unknown_interface);
    RUN_TEST(test_capture_loopback_end_to_end);
    return UNITY_END();
}
