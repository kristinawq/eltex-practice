#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <netinet/udp.h>

#include "unity.h"

#include "client.h"
#include "clients.h"
#include "netutil.h"
#include "protocol.h"
#include "rawudp.h"
#include "server.h"
#include "signals.h"

#define TEST_SERVER_PORT 45000
#define TEST_CLIENT_PORT 45001

static struct client_list list;

static struct sockaddr_in make_addr(const char *ip, uint16_t port)
{
    struct sockaddr_in a;

    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr(ip);
    return a;
}

void setUp(void)
{
    clients_init(&list);
}

void tearDown(void)
{
    clients_free(&list);
}

static void test_checksum_rfc1071_example(void)
{
    const uint8_t data[] = { 0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7 };
    const uint8_t expected[] = { 0x22, 0x0d };

    uint16_t sum = rawudp_checksum(data, sizeof(data));

    TEST_ASSERT_EQUAL_MEMORY(expected, &sum, sizeof(sum));
}

static void test_checksum_odd_length(void)
{
    const uint8_t data[] = { 0x01, 0x02, 0x03 };
    const uint8_t expected[] = { 0xfb, 0xfd };

    uint16_t sum = rawudp_checksum(data, sizeof(data));

    TEST_ASSERT_EQUAL_MEMORY(expected, &sum, sizeof(sum));
}

static void test_build_fills_headers(void)
{
    struct sockaddr_in src = make_addr("10.0.0.1", 50001);
    struct sockaddr_in dst = make_addr("10.0.0.2", 5000);
    uint8_t packet[256];
    struct iphdr ip;
    struct udphdr udp;

    size_t total = rawudp_build(packet, sizeof(packet), &src, &dst, "ping", 4);

    TEST_ASSERT_EQUAL_UINT(32, total);
    memcpy(&ip, packet, sizeof(ip));
    memcpy(&udp, packet + sizeof(ip), sizeof(udp));
    TEST_ASSERT_EQUAL_UINT(4, ip.version);
    TEST_ASSERT_EQUAL_UINT(5, ip.ihl);
    TEST_ASSERT_EQUAL_UINT(IPPROTO_UDP, ip.protocol);
    TEST_ASSERT_EQUAL_UINT16(32, ntohs(ip.tot_len));
    TEST_ASSERT_EQUAL_UINT32(src.sin_addr.s_addr, ip.saddr);
    TEST_ASSERT_EQUAL_UINT32(dst.sin_addr.s_addr, ip.daddr);
    TEST_ASSERT_EQUAL_UINT16(50001, ntohs(udp.source));
    TEST_ASSERT_EQUAL_UINT16(5000, ntohs(udp.dest));
    TEST_ASSERT_EQUAL_UINT16(12, ntohs(udp.len));
    TEST_ASSERT_EQUAL_MEMORY("ping", packet + 28, 4);
}

static void test_build_udp_checksum_is_valid(void)
{
    struct sockaddr_in src = make_addr("192.168.1.10", 50001);
    struct sockaddr_in dst = make_addr("192.168.1.20", 5000);
    uint8_t packet[256];
    uint8_t check[256];

    size_t total = rawudp_build(packet, sizeof(packet), &src, &dst, "hello", 5);
    size_t udp_len = total - 20;

    memcpy(check, &src.sin_addr.s_addr, 4);
    memcpy(check + 4, &dst.sin_addr.s_addr, 4);
    check[8] = 0;
    check[9] = IPPROTO_UDP;
    check[10] = (uint8_t)(udp_len >> 8);
    check[11] = (uint8_t)(udp_len & 0xFF);
    memcpy(check + 12, packet + 20, udp_len);

    TEST_ASSERT_EQUAL_HEX16(0, rawudp_checksum(check, 12 + udp_len));
}

static void test_build_rejects_small_buffer(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 5000);
    uint8_t packet[20];

    TEST_ASSERT_EQUAL_UINT(0, rawudp_build(packet, sizeof(packet), &a, &a, "x", 1));
}

static void test_build_rejects_too_long_data(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 5000);
    static uint8_t packet[4096];
    static char data[REPLY_MAX + 1];

    TEST_ASSERT_EQUAL_UINT(0, rawudp_build(packet, sizeof(packet), &a, &a,
                                           data, sizeof(data)));
}

static void test_parse_restores_built_packet(void)
{
    struct sockaddr_in src = make_addr("10.0.0.1", 50001);
    struct sockaddr_in dst = make_addr("10.0.0.2", 5000);
    uint8_t packet[256];
    static struct datagram d;

    size_t total = rawudp_build(packet, sizeof(packet), &src, &dst, "WAAAAAAAGH", 10);

    TEST_ASSERT_EQUAL_INT(RAW_OK, rawudp_parse(packet, total, &d));
    TEST_ASSERT_EQUAL_UINT32(src.sin_addr.s_addr, d.src.sin_addr.s_addr);
    TEST_ASSERT_EQUAL_UINT16(src.sin_port, d.src.sin_port);
    TEST_ASSERT_EQUAL_UINT32(dst.sin_addr.s_addr, d.dst.sin_addr.s_addr);
    TEST_ASSERT_EQUAL_UINT16(dst.sin_port, d.dst.sin_port);
    TEST_ASSERT_EQUAL_UINT(10, d.len);
    TEST_ASSERT_EQUAL_MEMORY("WAAAAAAAGH", d.data, 10);
}

static void test_parse_skips_truncated_packet(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 5000);
    uint8_t packet[256];
    static struct datagram d;

    size_t total = rawudp_build(packet, sizeof(packet), &a, &a, "ping", 4);

    TEST_ASSERT_EQUAL_INT(RAW_SKIP, rawudp_parse(packet, 10, &d));
    TEST_ASSERT_EQUAL_INT(RAW_SKIP, rawudp_parse(packet, 27, &d));
    TEST_ASSERT_EQUAL_INT(RAW_SKIP, rawudp_parse(packet, total - 1, &d));
}

static void test_parse_skips_not_udp(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 5000);
    uint8_t packet[256];
    static struct datagram d;

    size_t total = rawudp_build(packet, sizeof(packet), &a, &a, "ping", 4);
    packet[9] = IPPROTO_TCP;

    TEST_ASSERT_EQUAL_INT(RAW_SKIP, rawudp_parse(packet, total, &d));
}

static void test_clients_count_separately(void)
{
    struct sockaddr_in first = make_addr("127.0.0.1", 50001);
    struct sockaddr_in second = make_addr("127.0.0.1", 50002);

    TEST_ASSERT_EQUAL_UINT(1, clients_next_number(&list, &first));
    TEST_ASSERT_EQUAL_UINT(2, clients_next_number(&list, &first));
    TEST_ASSERT_EQUAL_UINT(1, clients_next_number(&list, &second));
    TEST_ASSERT_EQUAL_UINT(3, clients_next_number(&list, &first));
    TEST_ASSERT_EQUAL_UINT(2, list.size);
}

static void test_clients_differ_by_ip(void)
{
    struct sockaddr_in first = make_addr("10.0.0.1", 50001);
    struct sockaddr_in second = make_addr("10.0.0.2", 50001);

    clients_next_number(&list, &first);

    TEST_ASSERT_NULL(clients_find(&list, &second));
    TEST_ASSERT_EQUAL_UINT(1, clients_next_number(&list, &second));
}

static void test_clients_remove_resets_counter(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 50001);

    clients_next_number(&list, &a);
    clients_next_number(&list, &a);

    TEST_ASSERT_EQUAL_INT(1, clients_remove(&list, &a));
    TEST_ASSERT_NULL(clients_find(&list, &a));
    TEST_ASSERT_EQUAL_UINT(1, clients_next_number(&list, &a));
}

static void test_clients_remove_from_middle(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 1001);
    struct sockaddr_in b = make_addr("127.0.0.1", 1002);
    struct sockaddr_in c = make_addr("127.0.0.1", 1003);

    clients_next_number(&list, &a);
    clients_next_number(&list, &b);
    clients_next_number(&list, &c);

    TEST_ASSERT_EQUAL_INT(1, clients_remove(&list, &b));
    TEST_ASSERT_NOT_NULL(clients_find(&list, &a));
    TEST_ASSERT_NULL(clients_find(&list, &b));
    TEST_ASSERT_NOT_NULL(clients_find(&list, &c));
    TEST_ASSERT_EQUAL_UINT(2, list.size);
}

static void test_clients_remove_unknown(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 50001);

    TEST_ASSERT_EQUAL_INT(0, clients_remove(&list, &a));
}

static void test_clients_free_empties_list(void)
{
    struct sockaddr_in a = make_addr("127.0.0.1", 50001);

    clients_next_number(&list, &a);
    clients_free(&list);

    TEST_ASSERT_NULL(list.head);
    TEST_ASSERT_EQUAL_UINT(0, list.size);
}

static void test_reply_appends_number(void)
{
    char out[REPLY_MAX];

    size_t len = server_make_reply(out, sizeof(out), "ping", 4, 2);

    TEST_ASSERT_EQUAL_UINT(6, len);
    TEST_ASSERT_EQUAL_MEMORY("ping 2", out, 6);
}

static void test_reply_with_long_number(void)
{
    char out[REPLY_MAX];

    size_t len = server_make_reply(out, sizeof(out), "a", 1, 1234567);

    TEST_ASSERT_EQUAL_UINT(9, len);
    TEST_ASSERT_EQUAL_MEMORY("a 1234567", out, 9);
}

static void test_reply_rejects_small_buffer(void)
{
    char out[5];

    TEST_ASSERT_EQUAL_UINT(0, server_make_reply(out, sizeof(out), "ping", 4, 1));
}

static void test_parse_port_valid(void)
{
    uint16_t port = 0;

    TEST_ASSERT_EQUAL_INT(0, net_parse_port("1", &port));
    TEST_ASSERT_EQUAL_UINT16(1, port);
    TEST_ASSERT_EQUAL_INT(0, net_parse_port("65535", &port));
    TEST_ASSERT_EQUAL_UINT16(65535, port);
}

static void test_parse_port_invalid(void)
{
    uint16_t port = 0;

    TEST_ASSERT_EQUAL_INT(-1, net_parse_port("", &port));
    TEST_ASSERT_EQUAL_INT(-1, net_parse_port("0", &port));
    TEST_ASSERT_EQUAL_INT(-1, net_parse_port("-5", &port));
    TEST_ASSERT_EQUAL_INT(-1, net_parse_port("65536", &port));
    TEST_ASSERT_EQUAL_INT(-1, net_parse_port("50a", &port));
}

static void test_resolve_ip_string(void)
{
    struct sockaddr_in a;

    TEST_ASSERT_EQUAL_INT(0, net_resolve("127.0.0.1", 5000, &a));
    TEST_ASSERT_EQUAL_INT(AF_INET, a.sin_family);
    TEST_ASSERT_EQUAL_UINT16(5000, ntohs(a.sin_port));
    TEST_ASSERT_EQUAL_UINT32(inet_addr("127.0.0.1"), a.sin_addr.s_addr);
}

static void test_local_ip_for_loopback(void)
{
    struct sockaddr_in remote = make_addr("127.0.0.1", 5000);
    struct in_addr local;

    TEST_ASSERT_EQUAL_INT(0, net_local_ip(&remote, &local));
    TEST_ASSERT_EQUAL_UINT32(remote.sin_addr.s_addr, local.s_addr);
}

static enum server_event wait_event(struct server *srv, struct server_report *rep)
{
    for (int i = 0; i < 100; i++) {
        enum server_event ev = server_step(srv, rep);
        if (ev != SERVER_IDLE)
            return ev;
    }
    return SERVER_IDLE;
}

static void exchange(struct server *srv, struct client *cl,
                     const char *msg, const char *expected)
{
    static struct server_report rep;
    static struct datagram reply;

    TEST_ASSERT_EQUAL_INT(0, client_send(cl, msg, strlen(msg)));
    TEST_ASSERT_EQUAL_INT(SERVER_ECHO, wait_event(srv, &rep));
    TEST_ASSERT_EQUAL_INT(CLIENT_REPLY, client_wait_reply(cl, &reply));
    TEST_ASSERT_EQUAL_UINT(strlen(expected), reply.len);
    TEST_ASSERT_EQUAL_MEMORY(expected, reply.data, reply.len);
}

static void test_echo_over_loopback(void)
{
    struct server srv;
    struct client cl;
    static struct server_report rep;
    struct sockaddr_in addr = make_addr("127.0.0.1", TEST_SERVER_PORT);

    if (server_start(&srv, TEST_SERVER_PORT) < 0) {
        if (errno == EPERM || errno == EACCES)
            TEST_IGNORE_MESSAGE("raw socket requires root: sudo make test");
        TEST_FAIL_MESSAGE("server_start failed");
    }
    TEST_ASSERT_EQUAL_INT(0, client_start(&cl, &addr, TEST_CLIENT_PORT));

    exchange(&srv, &cl, "ping", "ping 1");
    exchange(&srv, &cl, "ping", "ping 2");

    TEST_ASSERT_EQUAL_INT(0, client_send_close(&cl));
    TEST_ASSERT_EQUAL_INT(SERVER_CLOSE, wait_event(&srv, &rep));
    TEST_ASSERT_EQUAL_UINT(0, srv.clients.size);

    exchange(&srv, &cl, "ping", "ping 1");

    client_stop(&cl);
    server_stop(&srv);
}

static void test_signal_sets_flag(void)
{
    TEST_ASSERT_EQUAL_INT(0, signals_install());
    TEST_ASSERT_EQUAL_INT(0, signals_received());

    raise(SIGTERM);

    TEST_ASSERT_EQUAL_INT(SIGTERM, signals_received());
}

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_checksum_rfc1071_example);
    RUN_TEST(test_checksum_odd_length);
    RUN_TEST(test_build_fills_headers);
    RUN_TEST(test_build_udp_checksum_is_valid);
    RUN_TEST(test_build_rejects_small_buffer);
    RUN_TEST(test_build_rejects_too_long_data);
    RUN_TEST(test_parse_restores_built_packet);
    RUN_TEST(test_parse_skips_truncated_packet);
    RUN_TEST(test_parse_skips_not_udp);
    RUN_TEST(test_clients_count_separately);
    RUN_TEST(test_clients_differ_by_ip);
    RUN_TEST(test_clients_remove_resets_counter);
    RUN_TEST(test_clients_remove_from_middle);
    RUN_TEST(test_clients_remove_unknown);
    RUN_TEST(test_clients_free_empties_list);
    RUN_TEST(test_reply_appends_number);
    RUN_TEST(test_reply_with_long_number);
    RUN_TEST(test_reply_rejects_small_buffer);
    RUN_TEST(test_parse_port_valid);
    RUN_TEST(test_parse_port_invalid);
    RUN_TEST(test_resolve_ip_string);
    RUN_TEST(test_local_ip_for_loopback);
    RUN_TEST(test_echo_over_loopback);
    RUN_TEST(test_signal_sets_flag);

    return UNITY_END();
}
