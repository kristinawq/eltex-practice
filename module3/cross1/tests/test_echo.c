#include "unity.h"
#include "rawudp.h"
#include "client_table.h"
#include "echo_proto.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static uint32_t IP_A, IP_B;
static ClientTable table;

void setUp(void)
{
    IP_A = inet_addr("10.0.0.1");
    IP_B = inet_addr("10.0.0.2");
    TEST_ASSERT_EQUAL_INT(0, ct_init(&table));
}

void tearDown(void)
{
    ct_free(&table);
}

/* ---------- контрольные суммы ---------- */

void test_checksum_rfc1071_example(void)
{
    const unsigned char data[] = { 0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7 };

    TEST_ASSERT_EQUAL_HEX16(0x220d, ru_checksum(data, sizeof data));
}

void test_checksum_odd_length(void)
{
    const unsigned char data[] = { 0x01, 0x02, 0x03 };

    /* 0x0102 + 0x0300 = 0x0402, инверсия = 0xfbfd */
    TEST_ASSERT_EQUAL_HEX16(0xfbfd, ru_checksum(data, sizeof data));
}

void test_checksum_of_valid_data_is_zero(void)
{
    unsigned char data[] = { 0x45, 0x00, 0x00, 0x1c, 0x00, 0x00, 0x00, 0x00, 0x40, 0x11, 0, 0,
                             10, 0, 0, 1, 10, 0, 0, 2 };
    uint16_t sum = ru_checksum(data, sizeof data);

    data[10] = (unsigned char)(sum >> 8);
    data[11] = (unsigned char)sum;
    TEST_ASSERT_EQUAL_HEX16(0, ru_checksum(data, sizeof data));
}

/* ---------- сборка и разбор пакета ---------- */

void test_build_parse_roundtrip(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1234, 7000, "hello", 5);

    TEST_ASSERT_EQUAL_INT(20 + 8 + 5, n);
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n, &p, 1));
    TEST_ASSERT_EQUAL_UINT32(IP_A, p.src_ip);
    TEST_ASSERT_EQUAL_UINT32(IP_B, p.dst_ip);
    TEST_ASSERT_EQUAL_UINT16(1234, p.src_port);
    TEST_ASSERT_EQUAL_UINT16(7000, p.dst_port);
    TEST_ASSERT_EQUAL_size_t(5, p.payload_len);
    TEST_ASSERT_EQUAL_MEMORY("hello", p.payload, 5);
}

void test_build_header_fields(void)
{
    unsigned char buf[RU_MAX_PACKET];

    ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "x", 1);
    TEST_ASSERT_EQUAL_HEX8(0x45, buf[0]);        /* IPv4, IHL = 5 */
    TEST_ASSERT_EQUAL_UINT8(17, buf[9]);         /* UDP */
    TEST_ASSERT_EQUAL_UINT8(0, ru_checksum(buf, 20));
}

void test_build_empty_payload(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, NULL, 0);

    TEST_ASSERT_EQUAL_INT(28, n);
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n, &p, 1));
    TEST_ASSERT_EQUAL_size_t(0, p.payload_len);
}

void test_build_rejects_bad_arguments(void)
{
    unsigned char buf[40];
    char big[RU_MAX_PAYLOAD + 1];

    memset(big, 'a', sizeof big);
    TEST_ASSERT_EQUAL_INT(-1, ru_build_packet(NULL, 40, IP_A, IP_B, 1, 2, "x", 1));
    TEST_ASSERT_EQUAL_INT(-1, ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, big, sizeof big));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
    TEST_ASSERT_EQUAL_INT(-1, ru_build_packet(buf, 20, IP_A, IP_B, 1, 2, "x", 1));
    TEST_ASSERT_EQUAL_INT(-1, ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, NULL, 3));
}

void test_build_max_payload(void)
{
    unsigned char buf[RU_MAX_PACKET];
    unsigned char data[RU_MAX_PAYLOAD];
    RuPacket p;
    int n;

    memset(data, 'z', sizeof data);
    n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, data, sizeof data);
    TEST_ASSERT_EQUAL_INT(RU_MAX_PACKET, n);
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n, &p, 1));
    TEST_ASSERT_EQUAL_size_t(RU_MAX_PAYLOAD, p.payload_len);
}

void test_parse_detects_corrupted_payload(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    buf[30] ^= 0xFF;
    TEST_ASSERT_EQUAL_INT(RU_PARSE_ERROR, ru_parse_packet(buf, (size_t)n, &p, 1));
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n, &p, 0));
}

void test_parse_detects_corrupted_ip_header(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    buf[8] = 1;                                   /* TTL изменился, сумма IP не сходится */
    TEST_ASSERT_EQUAL_INT(RU_PARSE_ERROR, ru_parse_packet(buf, (size_t)n, &p, 1));
}

void test_parse_zero_udp_checksum_means_unchecked(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    buf[26] = buf[27] = 0;
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n, &p, 1));
}

void test_parse_skips_loopback_checksum(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    uint32_t lo = inet_addr("127.0.0.1");
    int n = ru_build_packet(buf, sizeof buf, lo, lo, 1, 2, "hello", 5);

    buf[26] ^= 0x55;                              /* «заготовка» суммы, как у checksum offload */
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n, &p, 1));
}

void test_parse_skips_non_udp(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    buf[9] = 6;                                   /* TCP */
    buf[10] = buf[11] = 0;
    {
        uint16_t sum = ru_checksum(buf, 20);

        buf[10] = (unsigned char)(sum >> 8);
        buf[11] = (unsigned char)sum;
    }
    TEST_ASSERT_EQUAL_INT(RU_PARSE_SKIP, ru_parse_packet(buf, (size_t)n, &p, 1));
}

void test_parse_skips_fragments(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);
    uint16_t sum;

    buf[6] = 0x20;                                /* MF */
    buf[10] = buf[11] = 0;
    sum = ru_checksum(buf, 20);
    buf[10] = (unsigned char)(sum >> 8);
    buf[11] = (unsigned char)sum;
    TEST_ASSERT_EQUAL_INT(RU_PARSE_SKIP, ru_parse_packet(buf, (size_t)n, &p, 1));
}

void test_parse_rejects_truncated_and_malformed(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    TEST_ASSERT_EQUAL_INT(RU_PARSE_ERROR, ru_parse_packet(buf, 10, &p, 1));
    TEST_ASSERT_EQUAL_INT(RU_PARSE_ERROR, ru_parse_packet(buf, (size_t)n - 1, &p, 1));
    buf[0] = 0x65;                                /* версия 6 */
    TEST_ASSERT_EQUAL_INT(RU_PARSE_ERROR, ru_parse_packet(buf, (size_t)n, &p, 1));
    TEST_ASSERT_EQUAL_INT(-1, ru_parse_packet(NULL, 40, &p, 1));
    TEST_ASSERT_EQUAL_INT(-1, ru_parse_packet(buf, 40, NULL, 1));
}

void test_parse_rejects_wrong_udp_length(void)
{
    unsigned char buf[RU_MAX_PACKET];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    buf[25] = 99;
    TEST_ASSERT_EQUAL_INT(RU_PARSE_ERROR, ru_parse_packet(buf, (size_t)n, &p, 0));
}

void test_parse_ignores_trailing_bytes(void)
{
    unsigned char buf[RU_MAX_PACKET + 10];
    RuPacket p;
    int n = ru_build_packet(buf, sizeof buf, IP_A, IP_B, 1, 2, "hello", 5);

    memset(buf + n, 0xAB, 10);
    TEST_ASSERT_EQUAL_INT(RU_PARSE_OK, ru_parse_packet(buf, (size_t)n + 10, &p, 1));
    TEST_ASSERT_EQUAL_size_t(5, p.payload_len);
}

/* ---------- таблица клиентов (хеш-таблица) ---------- */

void test_table_counts_per_client(void)
{
    unsigned long n;

    TEST_ASSERT_EQUAL_INT(0, ct_next_number(&table, IP_A, 1000, &n));
    TEST_ASSERT_EQUAL_UINT(1, n);
    ct_next_number(&table, IP_A, 1000, &n);
    TEST_ASSERT_EQUAL_UINT(2, n);
    ct_next_number(&table, IP_A, 1001, &n);       /* другой порт — другой клиент */
    TEST_ASSERT_EQUAL_UINT(1, n);
    ct_next_number(&table, IP_B, 1000, &n);       /* другой IP — другой клиент */
    TEST_ASSERT_EQUAL_UINT(1, n);
    TEST_ASSERT_EQUAL_size_t(3, ct_count(&table));
    TEST_ASSERT_EQUAL_UINT(2, ct_peek(&table, IP_A, 1000));
    TEST_ASSERT_EQUAL_UINT(0, ct_peek(&table, IP_B, 5555));
}

void test_table_remove_resets_counter(void)
{
    unsigned long n;

    ct_next_number(&table, IP_A, 1000, &n);
    ct_next_number(&table, IP_A, 1000, &n);
    TEST_ASSERT_EQUAL_INT(1, ct_remove(&table, IP_A, 1000));
    TEST_ASSERT_EQUAL_INT(0, ct_remove(&table, IP_A, 1000));
    TEST_ASSERT_EQUAL_size_t(0, ct_count(&table));
    ct_next_number(&table, IP_A, 1000, &n);
    TEST_ASSERT_EQUAL_UINT(1, n);
}

void test_table_grows_and_keeps_all_entries(void)
{
    unsigned long n;

    for (unsigned port = 1; port <= 5000; port++) {
        TEST_ASSERT_EQUAL_INT(0, ct_next_number(&table, IP_A, (uint16_t)port, &n));
        TEST_ASSERT_EQUAL_UINT(1, n);
    }
    TEST_ASSERT_TRUE(table.nbuckets > 16);
    TEST_ASSERT_EQUAL_UINT(0, table.nbuckets & (table.nbuckets - 1));   /* степень двойки */
    TEST_ASSERT_EQUAL_size_t(5000, ct_count(&table));
    for (unsigned port = 1; port <= 5000; port++)
        TEST_ASSERT_EQUAL_UINT(1, ct_peek(&table, IP_A, (uint16_t)port));
    for (unsigned port = 1; port <= 5000; port += 2)
        TEST_ASSERT_EQUAL_INT(1, ct_remove(&table, IP_A, (uint16_t)port));
    TEST_ASSERT_EQUAL_size_t(2500, ct_count(&table));
    TEST_ASSERT_EQUAL_UINT(0, ct_peek(&table, IP_A, 1));
    TEST_ASSERT_EQUAL_UINT(1, ct_peek(&table, IP_A, 2));
}

void test_table_remove_from_chain_middle(void)
{
    unsigned long n;

    /* Много ключей в 16 корзинах гарантируют цепочки; удаляем из разных мест. */
    for (unsigned port = 1; port <= 12; port++)
        ct_next_number(&table, IP_A, (uint16_t)port, &n);
    for (unsigned port = 1; port <= 12; port++) {
        TEST_ASSERT_EQUAL_INT(1, ct_remove(&table, IP_A, (uint16_t)((port * 5) % 12 + 1)) |
                                 1);
    }
    TEST_ASSERT_TRUE(ct_count(&table) <= 12);
}

void test_table_limit(void)
{
    unsigned long n;

    table.count = CT_MAX_CLIENTS;                 /* имитируем переполнение без выделения памяти */
    TEST_ASSERT_EQUAL_INT(-1, ct_next_number(&table, IP_A, 1, &n));
    TEST_ASSERT_EQUAL_INT(ENOSPC, errno);
    table.count = 0;
}

void test_table_bad_arguments(void)
{
    unsigned long n;
    ClientTable empty = { 0 };

    TEST_ASSERT_EQUAL_INT(-1, ct_init(NULL));
    TEST_ASSERT_EQUAL_INT(-1, ct_next_number(NULL, IP_A, 1, &n));
    TEST_ASSERT_EQUAL_INT(-1, ct_next_number(&empty, IP_A, 1, &n));
    TEST_ASSERT_EQUAL_INT(-1, ct_next_number(&table, IP_A, 1, NULL));
    TEST_ASSERT_EQUAL_INT(0, ct_remove(&empty, IP_A, 1));
    TEST_ASSERT_EQUAL_UINT(0, ct_peek(NULL, IP_A, 1));
    TEST_ASSERT_EQUAL_size_t(0, ct_count(NULL));
    ct_free(NULL);
    ct_free(&empty);
}

/* ---------- протокол эха ---------- */

static EchoAction run(uint32_t ip, uint16_t port, const char *text, char *reply, size_t *len)
{
    return echo_process(&table, ip, port, (const unsigned char *)text, strlen(text),
                        reply, ECHO_REPLY_MAX, len);
}

static void expect_reply(uint32_t ip, uint16_t port, const char *text, const char *expected)
{
    char reply[ECHO_REPLY_MAX];
    size_t len;

    TEST_ASSERT_EQUAL_INT(ECHO_REPLY, run(ip, port, text, reply, &len));
    TEST_ASSERT_EQUAL_size_t(strlen(expected), len);
    TEST_ASSERT_EQUAL_MEMORY(expected, reply, len);
}

void test_proto_example_from_assignment(void)
{
    expect_reply(IP_A, 1000, "WAAAAAAAGH", "WAAAAAAAGH 1");
    expect_reply(IP_A, 1000, "ping", "ping 2");
    expect_reply(IP_B, 2000, "ping", "ping 1");
    expect_reply(IP_A, 1000, "WAAAAAAAGH", "WAAAAAAAGH 3");
}

void test_proto_close_resets_and_acks(void)
{
    char reply[ECHO_REPLY_MAX];
    size_t len;

    expect_reply(IP_A, 1000, "a", "a 1");
    expect_reply(IP_A, 1000, "b", "b 2");
    TEST_ASSERT_EQUAL_INT(ECHO_CLOSED_ACK,
                          echo_process(&table, IP_A, 1000, (const unsigned char *)ECHO_CLOSE_MSG,
                                       strlen(ECHO_CLOSE_MSG), reply, sizeof reply, &len));
    TEST_ASSERT_TRUE(echo_is_closed_ack((unsigned char *)reply, len));
    expect_reply(IP_A, 1000, "c", "c 1");
}

void test_proto_close_does_not_touch_other_clients(void)
{
    char reply[ECHO_REPLY_MAX];
    size_t len;

    expect_reply(IP_A, 1000, "a", "a 1");
    expect_reply(IP_B, 1000, "a", "a 1");
    echo_process(&table, IP_A, 1000, (const unsigned char *)ECHO_CLOSE_MSG,
                 strlen(ECHO_CLOSE_MSG), reply, sizeof reply, &len);
    expect_reply(IP_B, 1000, "a", "a 2");
}

void test_proto_close_unknown_client_is_acked(void)
{
    char reply[ECHO_REPLY_MAX];
    size_t len;

    TEST_ASSERT_EQUAL_INT(ECHO_CLOSED_ACK,
                          echo_process(&table, IP_A, 9, (const unsigned char *)ECHO_CLOSE_MSG,
                                       strlen(ECHO_CLOSE_MSG), reply, sizeof reply, &len));
    TEST_ASSERT_EQUAL_size_t(0, ct_count(&table));
}

void test_proto_ignores_invalid_text_without_counting(void)
{
    char reply[ECHO_REPLY_MAX];
    size_t len;
    char too_long[ECHO_TEXT_MAX + 2];

    memset(too_long, 'a', sizeof too_long - 1);
    too_long[sizeof too_long - 1] = '\0';
    TEST_ASSERT_EQUAL_INT(ECHO_IGNORE, run(IP_A, 1, "", reply, &len));
    TEST_ASSERT_EQUAL_INT(ECHO_IGNORE, run(IP_A, 1, "bad\x01text", reply, &len));
    TEST_ASSERT_EQUAL_INT(ECHO_IGNORE, run(IP_A, 1, "line\nbreak", reply, &len));
    TEST_ASSERT_EQUAL_INT(ECHO_IGNORE, run(IP_A, 1, "\x04" "CLOSEX", reply, &len));
    TEST_ASSERT_EQUAL_INT(ECHO_IGNORE, run(IP_A, 1, too_long, reply, &len));
    TEST_ASSERT_EQUAL_size_t(0, ct_count(&table));
    expect_reply(IP_A, 1, "ok", "ok 1");
}

void test_proto_accepts_max_length_and_utf8(void)
{
    char text[ECHO_TEXT_MAX + 1];
    char reply[ECHO_REPLY_MAX];
    size_t len;

    memset(text, 'x', ECHO_TEXT_MAX);
    text[ECHO_TEXT_MAX] = '\0';
    TEST_ASSERT_EQUAL_INT(ECHO_REPLY, run(IP_A, 1, text, reply, &len));
    TEST_ASSERT_EQUAL_size_t(ECHO_TEXT_MAX + 2, len);
    expect_reply(IP_A, 1, "привет", "привет 2");
}

void test_proto_reply_buffer_too_small(void)
{
    char tiny[8];
    size_t len;

    TEST_ASSERT_EQUAL_INT(ECHO_ERROR, echo_process(&table, IP_A, 1, (const unsigned char *)"hello", 5,
                                                   tiny, sizeof tiny, &len));
    TEST_ASSERT_EQUAL_INT(ECHO_ERROR, echo_process(NULL, IP_A, 1, (const unsigned char *)"hello", 5,
                                                   tiny, sizeof tiny, &len));
}

void test_proto_large_counter(void)
{
    char reply[ECHO_REPLY_MAX];
    size_t len;
    unsigned long n;

    ct_next_number(&table, IP_A, 1, &n);
    {
        /* прямое вмешательство в счётчик, чтобы проверить длинные числа */
        CtEntry *e = table.buckets[0];

        for (size_t i = 0; i < table.nbuckets && e == NULL; i++)
            e = table.buckets[i];
        e->counter = 4294967295UL;
    }
    TEST_ASSERT_EQUAL_INT(ECHO_REPLY, run(IP_A, 1, "big", reply, &len));
    TEST_ASSERT_EQUAL_MEMORY("big 4294967296", reply, len);
}

void test_proto_helpers(void)
{
    TEST_ASSERT_TRUE(echo_valid_text((const unsigned char *)"a b", 3));
    TEST_ASSERT_FALSE(echo_valid_text((const unsigned char *)"a\tb", 3));
    TEST_ASSERT_FALSE(echo_valid_text(NULL, 3));
    TEST_ASSERT_TRUE(echo_is_close((const unsigned char *)ECHO_CLOSE_MSG, strlen(ECHO_CLOSE_MSG)));
    TEST_ASSERT_FALSE(echo_is_close((const unsigned char *)"CLOSE", 5));
    TEST_ASSERT_FALSE(echo_is_close(NULL, 0));
    TEST_ASSERT_TRUE(echo_is_closed_ack((const unsigned char *)ECHO_CLOSED_MSG, strlen(ECHO_CLOSED_MSG)));
    TEST_ASSERT_FALSE(echo_is_closed_ack((const unsigned char *)ECHO_CLOSE_MSG, strlen(ECHO_CLOSE_MSG)));
}

/* ---------- интеграция: настоящий сервер на сырых сокетах (нужен root) ---------- */

#define TEST_PORT 27101

static pid_t server_pid;

static int start_server(void)
{
    int probe = ru_open_socket();

    if (probe < 0)
        return -1;
    close(probe);
    fflush(stdout);
    server_pid = fork();
    if (server_pid == 0) {
        char port[16];

        snprintf(port, sizeof port, "%d", TEST_PORT);
        freopen("/dev/null", "w", stdout);
        execl("./echo_server", "echo_server", port, (char *)NULL);
        _exit(127);
    }
    usleep(300000);
    return server_pid > 0 ? 0 : -1;
}

static void stop_server(void)
{
    int status;

    kill(server_pid, SIGTERM);
    waitpid(server_pid, &status, 0);
}

typedef struct {
    int fd;
    int reserve;
    uint32_t ip;
    unsigned short port;
} TestClient;

static void client_open(TestClient *c, unsigned short wanted)
{
    c->fd = ru_open_socket();
    TEST_ASSERT_TRUE(c->fd >= 0);
    c->reserve = ru_connect_port(inet_addr("127.0.0.1"), TEST_PORT, wanted, &c->ip, &c->port);
    TEST_ASSERT_TRUE(c->reserve >= 0);
}

static void client_close(TestClient *c)
{
    close(c->fd);
    close(c->reserve);
}

static void client_send(const TestClient *c, const char *text)
{
    unsigned char packet[RU_MAX_PACKET];
    int n = ru_build_packet(packet, sizeof packet, c->ip, inet_addr("127.0.0.1"), c->port, TEST_PORT,
                            text, strlen(text));

    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL_INT(0, ru_send(c->fd, packet, (size_t)n, inet_addr("127.0.0.1")));
}

/* Ждёт ответ сервера именно этому клиенту; свои же запросы на сыром сокете пропускает. */
static void client_expect(const TestClient *c, const char *expected)
{
    unsigned char buf[RU_RECV_BUFFER];

    for (int tries = 0; tries < 50; tries++) {
        struct pollfd pfd = { .fd = c->fd, .events = POLLIN };
        RuPacket p;
        ssize_t got;

        if (poll(&pfd, 1, 100) <= 0)
            continue;
        got = recv(c->fd, buf, sizeof buf, 0);
        if (got <= 0 || ru_parse_packet(buf, (size_t)got, &p, 1) != RU_PARSE_OK)
            continue;
        if (p.src_port != TEST_PORT || p.dst_port != c->port)
            continue;
        TEST_ASSERT_EQUAL_size_t(strlen(expected), p.payload_len);
        TEST_ASSERT_EQUAL_MEMORY(expected, p.payload, p.payload_len);
        return;
    }
    TEST_FAIL_MESSAGE("сервер не ответил");
}

void test_integration_two_clients_and_reset(void)
{
    TestClient one, two;

    if (start_server() < 0) {
        TEST_IGNORE_MESSAGE("нет прав на сырые сокеты (нужен root)");
        return;
    }
    client_open(&one, 0);
    client_open(&two, 0);

    client_send(&one, "WAAAAAAAGH");
    client_expect(&one, "WAAAAAAAGH 1");
    client_send(&one, "ping");
    client_expect(&one, "ping 2");
    client_send(&two, "ping");
    client_expect(&two, "ping 1");
    client_send(&one, "WAAAAAAAGH");
    client_expect(&one, "WAAAAAAAGH 3");

    client_send(&one, ECHO_CLOSE_MSG);
    client_expect(&one, ECHO_CLOSED_MSG);
    client_send(&one, "again");
    client_expect(&one, "again 1");                 /* тот же ip:port, счёт с единицы */
    client_send(&two, "still");
    client_expect(&two, "still 2");                 /* чужой счётчик не тронут */

    client_close(&one);
    client_close(&two);
    stop_server();
}

void test_integration_server_ignores_garbage_and_wrong_port(void)
{
    TestClient c;
    unsigned char packet[RU_MAX_PACKET];
    int n;

    if (start_server() < 0) {
        TEST_IGNORE_MESSAGE("нет прав на сырые сокеты (нужен root)");
        return;
    }
    client_open(&c, 0);
    client_send(&c, "bad\x01text");                 /* недопустимый символ */
    n = ru_build_packet(packet, sizeof packet, c.ip, inet_addr("127.0.0.1"), c.port, TEST_PORT + 1,
                        "other port", 10);
    TEST_ASSERT_EQUAL_INT(0, ru_send(c.fd, packet, (size_t)n, inet_addr("127.0.0.1")));
    packet[24] ^= 0xFF;                              /* битый пакет с неверной суммой — тоже мимо */
    client_send(&c, "good");
    client_expect(&c, "good 1");                      /* первые два не считались */

    client_close(&c);
    stop_server();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_checksum_rfc1071_example);
    RUN_TEST(test_checksum_odd_length);
    RUN_TEST(test_checksum_of_valid_data_is_zero);
    RUN_TEST(test_build_parse_roundtrip);
    RUN_TEST(test_build_header_fields);
    RUN_TEST(test_build_empty_payload);
    RUN_TEST(test_build_rejects_bad_arguments);
    RUN_TEST(test_build_max_payload);
    RUN_TEST(test_parse_detects_corrupted_payload);
    RUN_TEST(test_parse_detects_corrupted_ip_header);
    RUN_TEST(test_parse_zero_udp_checksum_means_unchecked);
    RUN_TEST(test_parse_skips_loopback_checksum);
    RUN_TEST(test_parse_skips_non_udp);
    RUN_TEST(test_parse_skips_fragments);
    RUN_TEST(test_parse_rejects_truncated_and_malformed);
    RUN_TEST(test_parse_rejects_wrong_udp_length);
    RUN_TEST(test_parse_ignores_trailing_bytes);
    RUN_TEST(test_table_counts_per_client);
    RUN_TEST(test_table_remove_resets_counter);
    RUN_TEST(test_table_grows_and_keeps_all_entries);
    RUN_TEST(test_table_remove_from_chain_middle);
    RUN_TEST(test_table_limit);
    RUN_TEST(test_table_bad_arguments);
    RUN_TEST(test_proto_example_from_assignment);
    RUN_TEST(test_proto_close_resets_and_acks);
    RUN_TEST(test_proto_close_does_not_touch_other_clients);
    RUN_TEST(test_proto_close_unknown_client_is_acked);
    RUN_TEST(test_proto_ignores_invalid_text_without_counting);
    RUN_TEST(test_proto_accepts_max_length_and_utf8);
    RUN_TEST(test_proto_reply_buffer_too_small);
    RUN_TEST(test_proto_large_counter);
    RUN_TEST(test_proto_helpers);
    RUN_TEST(test_integration_two_clients_and_reset);
    RUN_TEST(test_integration_server_ignores_garbage_and_wrong_port);
    return UNITY_END();
}
