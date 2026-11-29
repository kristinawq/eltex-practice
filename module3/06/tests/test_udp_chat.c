#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "unity.h"
#include "udp_chat.h"

#define TEST_PORT 54321
#define TEST_ADDR "127.255.255.255"
#define WAIT_MS   1000

void setUp(void) {}
void tearDown(void) {}

static UdpChat alice, bob;

static void open_pair(void)
{
    TEST_ASSERT_EQUAL_INT(0, udp_chat_open(&alice, "alice", TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_open(&bob, "bob", TEST_PORT, TEST_ADDR));
}

static void close_pair(void)
{
    udp_chat_close(&alice);
    udp_chat_close(&bob);
}

static void test_encode_decode_roundtrip(void)
{
    UdpChatMsg in = { .type = UDP_CHAT_MSG, .id = 4000000000u };
    UdpChatMsg out;
    char buf[UDP_CHAT_DATAGRAM_SIZE];

    strcpy(in.name, "alice");
    strcpy(in.text, "привет | мир");
    TEST_ASSERT_GREATER_THAN_INT(0, udp_chat_encode(&in, buf, sizeof buf));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_decode(buf, &out));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_MSG, out.type);
    TEST_ASSERT_EQUAL_UINT32(4000000000u, out.id);
    TEST_ASSERT_EQUAL_STRING("alice", out.name);
    TEST_ASSERT_EQUAL_STRING("привет | мир", out.text);
}

static void test_encode_format(void)
{
    UdpChatMsg msg = { .type = UDP_CHAT_JOIN, .id = 7 };
    char buf[UDP_CHAT_DATAGRAM_SIZE];

    strcpy(msg.name, "bob");
    msg.text[0] = '\0';
    TEST_ASSERT_EQUAL_INT(11, udp_chat_encode(&msg, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("JOIN|7|bob|", buf);
}

static void test_encode_small_buffer(void)
{
    UdpChatMsg msg = { .type = UDP_CHAT_MSG, .id = 1 };
    char buf[8];

    strcpy(msg.name, "alice");
    strcpy(msg.text, "hello");
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_encode(&msg, buf, sizeof buf));
    TEST_ASSERT_EQUAL_INT(EMSGSIZE, errno);
}

static void test_encode_bad_arguments(void)
{
    UdpChatMsg msg = { .type = (UdpChatType)99 };
    char buf[UDP_CHAT_DATAGRAM_SIZE];

    TEST_ASSERT_EQUAL_INT(-1, udp_chat_encode(NULL, buf, sizeof buf));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_encode(&msg, NULL, sizeof buf));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_encode(&msg, buf, sizeof buf));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
}

static void test_decode_all_types(void)
{
    UdpChatMsg msg;

    TEST_ASSERT_EQUAL_INT(0, udp_chat_decode("JOIN|1|a|", &msg));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_JOIN, msg.type);
    TEST_ASSERT_EQUAL_INT(0, udp_chat_decode("MSG|2|a|hi", &msg));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_MSG, msg.type);
    TEST_ASSERT_EQUAL_INT(0, udp_chat_decode("LEAVE|3|a|", &msg));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_LEAVE, msg.type);
}

static void test_decode_rejects_garbage(void)
{
    UdpChatMsg msg;
    const char *bad[] = {
        "", "hello", "MSG", "MSG|", "MSG|x|a|t", "MSG|-1|a|t", "MSG|1|a",
        "MSG|1||t", "BYE|1|a|t", "msg|1|a|t", "MSG|99999999999|a|t", "MSG||a|t"
    };

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, udp_chat_decode(bad[i], &msg), bad[i]);
        TEST_ASSERT_EQUAL_INT(EPROTO, errno);
    }
}

static void test_decode_rejects_long_fields(void)
{
    UdpChatMsg msg;
    char buf[UDP_CHAT_DATAGRAM_SIZE];

    memset(buf, 0, sizeof buf);
    strcpy(buf, "MSG|1|");
    memset(buf + 6, 'n', UDP_CHAT_NAME_SIZE);
    strcat(buf, "|t");
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_decode(buf, &msg));

    strcpy(buf, "MSG|1|a|");
    memset(buf + 8, 't', UDP_CHAT_TEXT_SIZE);
    buf[8 + UDP_CHAT_TEXT_SIZE] = '\0';
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_decode(buf, &msg));
}

static void test_decode_null_arguments(void)
{
    UdpChatMsg msg;

    TEST_ASSERT_EQUAL_INT(-1, udp_chat_decode(NULL, &msg));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_decode("MSG|1|a|t", NULL));
}

static void test_open_rejects_bad_arguments(void)
{
    UdpChat chat;
    char long_name[UDP_CHAT_NAME_SIZE + 1];

    memset(long_name, 'x', sizeof long_name - 1);
    long_name[sizeof long_name - 1] = '\0';

    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(NULL, "a", TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, NULL, TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, "", TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, long_name, TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, "a|b", TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, "a\nb", TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, "a", 0, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, "a", TEST_PORT, NULL));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_open(&chat, "a", TEST_PORT, "not-an-address"));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
}

static void test_two_clients_share_port(void)
{
    open_pair();
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, udp_chat_fd(&alice));
    TEST_ASSERT_NOT_EQUAL(udp_chat_fd(&alice), udp_chat_fd(&bob));
    TEST_ASSERT_NOT_EQUAL(alice.id, bob.id);
    close_pair();
}

static void test_message_reaches_other_client(void)
{
    UdpChatMsg msg;

    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, "hello"));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_MSG, msg.type);
    TEST_ASSERT_EQUAL_STRING("alice", msg.name);
    TEST_ASSERT_EQUAL_STRING("hello", msg.text);
    TEST_ASSERT_EQUAL_UINT32(alice.id, msg.id);
    close_pair();
}

static void test_own_message_is_ignored(void)
{
    UdpChatMsg msg;

    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, "echo"));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_receive(&alice, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    close_pair();
}

static void test_join_and_leave_are_delivered(void)
{
    UdpChatMsg msg;

    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_JOIN, ""));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_JOIN, msg.type);
    TEST_ASSERT_EQUAL_STRING("alice", msg.name);

    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_LEAVE, ""));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_INT(UDP_CHAT_LEAVE, msg.type);
    close_pair();
}

static void test_three_clients_all_receive(void)
{
    UdpChat carol;
    UdpChatMsg msg;

    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_open(&carol, "carol", TEST_PORT, TEST_ADDR));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, "all"));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&carol, &msg, WAIT_MS));
    udp_chat_close(&carol);
    close_pair();
}

static void test_messages_keep_order(void)
{
    UdpChatMsg msg;

    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, "one"));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, "two"));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_STRING("one", msg.text);
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_STRING("two", msg.text);
    close_pair();
}

static void test_receive_timeout(void)
{
    UdpChatMsg msg;

    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_receive(&bob, &msg, 50));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_receive(&bob, &msg, 0));
    close_pair();
}

static void test_max_length_message(void)
{
    UdpChatMsg msg;
    char text[UDP_CHAT_TEXT_SIZE];
    char too_long[UDP_CHAT_TEXT_SIZE + 1];

    memset(text, 'x', sizeof text - 1);
    text[sizeof text - 1] = '\0';
    memset(too_long, 'x', sizeof too_long - 1);
    too_long[sizeof too_long - 1] = '\0';
    open_pair();
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, text));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_STRING(text, msg.text);

    TEST_ASSERT_EQUAL_INT(-1, udp_chat_send(&alice, UDP_CHAT_MSG, too_long));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
    close_pair();
}

static void test_send_rejects_bad_arguments(void)
{
    open_pair();
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_send(NULL, UDP_CHAT_MSG, "x"));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_send(&alice, UDP_CHAT_MSG, NULL));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_send(&alice, (UdpChatType)99, "x"));
    close_pair();
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_send(&alice, UDP_CHAT_MSG, "x"));
}

static void send_raw(const char *text)
{
    struct sockaddr_in dest = { .sin_family = AF_INET, .sin_port = htons(TEST_PORT) };
    int on = 1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);

    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
    inet_pton(AF_INET, TEST_ADDR, &dest.sin_addr);
    TEST_ASSERT_EQUAL_INT((int)strlen(text),
                          (int)sendto(fd, text, strlen(text), 0, (struct sockaddr *)&dest, sizeof dest));
    close(fd);
}

static void test_foreign_garbage_is_ignored(void)
{
    UdpChatMsg msg;

    open_pair();
    send_raw("this is not a chat message");
    TEST_ASSERT_EQUAL_INT(0, udp_chat_receive(&bob, &msg, WAIT_MS));
    send_raw("MSG|1||no name");
    TEST_ASSERT_EQUAL_INT(0, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_INT(0, udp_chat_send(&alice, UDP_CHAT_MSG, "still works"));
    TEST_ASSERT_EQUAL_INT(1, udp_chat_receive(&bob, &msg, WAIT_MS));
    TEST_ASSERT_EQUAL_STRING("still works", msg.text);
    close_pair();
}

static void test_close_is_safe(void)
{
    UdpChat chat;

    udp_chat_close(NULL);
    TEST_ASSERT_EQUAL_INT(0, udp_chat_open(&chat, "a", TEST_PORT, TEST_ADDR));
    udp_chat_close(&chat);
    udp_chat_close(&chat);
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_fd(NULL));
    TEST_ASSERT_EQUAL_INT(-1, udp_chat_fd(&chat));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_encode_decode_roundtrip);
    RUN_TEST(test_encode_format);
    RUN_TEST(test_encode_small_buffer);
    RUN_TEST(test_encode_bad_arguments);
    RUN_TEST(test_decode_all_types);
    RUN_TEST(test_decode_rejects_garbage);
    RUN_TEST(test_decode_rejects_long_fields);
    RUN_TEST(test_decode_null_arguments);
    RUN_TEST(test_open_rejects_bad_arguments);
    RUN_TEST(test_two_clients_share_port);
    RUN_TEST(test_message_reaches_other_client);
    RUN_TEST(test_own_message_is_ignored);
    RUN_TEST(test_join_and_leave_are_delivered);
    RUN_TEST(test_three_clients_all_receive);
    RUN_TEST(test_messages_keep_order);
    RUN_TEST(test_receive_timeout);
    RUN_TEST(test_max_length_message);
    RUN_TEST(test_send_rejects_bad_arguments);
    RUN_TEST(test_foreign_garbage_is_ignored);
    RUN_TEST(test_close_is_safe);
    return UNITY_END();
}
