#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "unity.h"
#include "tcp_chat.h"

#define SERVER_BIN  "./chat_server"
#define SERVER_PORT 26001
#define WAIT_MS     2000
#define SILENCE_MS  300

static pid_t server_pid;
static char payload_copy[TC_MAX_PAYLOAD + 1];
static size_t payload_size;

typedef struct {
    int fd;
    TcBuf in;
} Conn;

void setUp(void) {}
void tearDown(void) {}

static TcField field(const char *text)
{
    TcField f = { text, strlen(text) };

    return f;
}

static void append_frame(TcBuf *buf, TcType type, const char *text)
{
    TcField part = field(text);

    TEST_ASSERT_EQUAL_INT(0, tc_frame_append(buf, type, &part, 1));
}

static void test_buf_append_and_consume(void)
{
    TcBuf buf = { 0 };

    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, "hello", 5));
    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, " world", 6));
    TEST_ASSERT_EQUAL_UINT(11, buf.len);
    TEST_ASSERT_EQUAL_MEMORY("hello world", buf.data, 11);
    tc_buf_consume(&buf, 6);
    TEST_ASSERT_EQUAL_UINT(5, buf.len);
    TEST_ASSERT_EQUAL_MEMORY("world", buf.data, 5);
    tc_buf_consume(&buf, 100);
    TEST_ASSERT_EQUAL_UINT(0, buf.len);
    tc_buf_free(&buf);
    TEST_ASSERT_NULL(buf.data);
}

static void test_buf_bad_arguments(void)
{
    TcBuf buf = { 0 };

    TEST_ASSERT_EQUAL_INT(-1, tc_buf_append(NULL, "x", 1));
    TEST_ASSERT_EQUAL_INT(-1, tc_buf_append(&buf, NULL, 1));
    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, NULL, 0));
    tc_buf_consume(NULL, 1);
    tc_buf_free(NULL);
}

static void test_buf_releases_large_memory(void)
{
    TcBuf buf = { 0 };
    static char big[200 * 1024];

    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, big, sizeof big));
    tc_buf_consume(&buf, sizeof big);
    TEST_ASSERT_NULL(buf.data);
    TEST_ASSERT_EQUAL_UINT(0, buf.cap);
}

static void test_frame_header_layout(void)
{
    TcBuf buf = { 0 };

    append_frame(&buf, TC_MSG, "abc");
    TEST_ASSERT_EQUAL_UINT(TC_HEADER_SIZE + 3, buf.len);
    TEST_ASSERT_EQUAL_UINT8(TC_MSG, (unsigned char)buf.data[0]);
    TEST_ASSERT_EQUAL_UINT8(0, (unsigned char)buf.data[1]);
    TEST_ASSERT_EQUAL_UINT8(0, (unsigned char)buf.data[2]);
    TEST_ASSERT_EQUAL_UINT8(0, (unsigned char)buf.data[3]);
    TEST_ASSERT_EQUAL_UINT8(3, (unsigned char)buf.data[4]);
    tc_buf_free(&buf);
}

static void test_frame_roundtrip(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;

    append_frame(&buf, TC_HELLO, "alice");
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_INT(TC_HELLO, frame.type);
    TEST_ASSERT_EQUAL_UINT(5, frame.len);
    TEST_ASSERT_EQUAL_UINT(buf.len, frame.total);
    TEST_ASSERT_EQUAL_MEMORY("alice", frame.payload, 5);
    tc_buf_free(&buf);
}

static void test_frame_empty_payload(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;
    TcField part = { "", 0 };

    TEST_ASSERT_EQUAL_INT(0, tc_frame_append(&buf, TC_MSG, &part, 1));
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_UINT(0, frame.len);
    tc_buf_free(&buf);
}

static void test_frame_partial_data_waits(void)
{
    TcBuf full = { 0 };
    TcBuf part = { 0 };
    TcFrame frame;

    append_frame(&full, TC_MSG, "partial frame");
    for (size_t cut = 0; cut < full.len; cut++) {
        part.len = 0;
        TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&part, full.data, cut));
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, tc_frame_parse(&part, &frame), "неполный кадр");
    }
    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&part, full.data + part.len, full.len - part.len));
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&part, &frame));
    tc_buf_free(&full);
    tc_buf_free(&part);
}

static void test_frame_two_in_one_buffer(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;

    append_frame(&buf, TC_MSG, "first");
    append_frame(&buf, TC_MSG, "second");
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_MEMORY("first", frame.payload, frame.len);
    tc_buf_consume(&buf, frame.total);
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_MEMORY("second", frame.payload, frame.len);
    tc_buf_consume(&buf, frame.total);
    TEST_ASSERT_EQUAL_INT(0, tc_frame_parse(&buf, &frame));
    tc_buf_free(&buf);
}

static void test_frame_rejects_bad_type(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;
    const char zero_type[] = { 0, 0, 0, 0, 0 };
    const char huge_type[] = { 99, 0, 0, 0, 0 };

    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, zero_type, sizeof zero_type));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_INT(EPROTO, errno);
    buf.len = 0;
    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, huge_type, sizeof huge_type));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_parse(&buf, &frame));
    buf.len = 0;
    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, huge_type, 1));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_parse(&buf, &frame));
    tc_buf_free(&buf);
}

static void test_frame_rejects_huge_length(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;
    const char header[] = { TC_MSG, (char)0xff, (char)0xff, (char)0xff, (char)0xff };

    TEST_ASSERT_EQUAL_INT(0, tc_buf_append(&buf, header, sizeof header));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_INT(EPROTO, errno);
    tc_buf_free(&buf);
}

static void test_frame_append_bad_arguments(void)
{
    TcBuf buf = { 0 };
    TcField part = field("x");

    TEST_ASSERT_EQUAL_INT(-1, tc_frame_append(NULL, TC_MSG, &part, 1));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_append(&buf, TC_MSG, NULL, 1));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_append(&buf, TC_MSG, &part, 0));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_append(&buf, (TcType)0, &part, 1));
    TEST_ASSERT_EQUAL_INT(-1, tc_frame_append(&buf, (TcType)77, &part, 1));
    TEST_ASSERT_EQUAL_UINT(0, buf.len);
}

static void test_frame_append_too_big(void)
{
    TcBuf buf = { 0 };
    static char big[TC_MAX_PAYLOAD + 1];
    TcField part = { big, sizeof big };

    TEST_ASSERT_EQUAL_INT(-1, tc_frame_append(&buf, TC_FILE, &part, 1));
    TEST_ASSERT_EQUAL_INT(EMSGSIZE, errno);
    TEST_ASSERT_EQUAL_UINT(0, buf.len);
}

static void test_fields_split_two_and_three(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;
    TcField parts[3] = { field("anna"), field("file.txt"), { "da\0ta", 5 } };
    TcField got[3];

    TEST_ASSERT_EQUAL_INT(0, tc_frame_append(&buf, TC_FILE, parts, 3));
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_INT(0, tc_fields_split(&frame, got, 3));
    TEST_ASSERT_EQUAL_UINT(4, got[0].len);
    TEST_ASSERT_EQUAL_MEMORY("anna", got[0].data, 4);
    TEST_ASSERT_EQUAL_UINT(8, got[1].len);
    TEST_ASSERT_EQUAL_UINT(5, got[2].len);
    TEST_ASSERT_EQUAL_MEMORY("da\0ta", got[2].data, 5);

    TEST_ASSERT_EQUAL_INT(0, tc_fields_split(&frame, got, 2));
    TEST_ASSERT_EQUAL_UINT(4, got[0].len);
    TEST_ASSERT_EQUAL_UINT(8 + 1 + 5, got[1].len);
    tc_buf_free(&buf);
}

static void test_fields_split_single_and_missing(void)
{
    TcBuf buf = { 0 };
    TcFrame frame;
    TcField got[3];

    append_frame(&buf, TC_MSG, "no separators");
    TEST_ASSERT_EQUAL_INT(1, tc_frame_parse(&buf, &frame));
    TEST_ASSERT_EQUAL_INT(0, tc_fields_split(&frame, got, 1));
    TEST_ASSERT_EQUAL_UINT(13, got[0].len);
    TEST_ASSERT_EQUAL_INT(-1, tc_fields_split(&frame, got, 2));
    TEST_ASSERT_EQUAL_INT(EPROTO, errno);
    TEST_ASSERT_EQUAL_INT(-1, tc_fields_split(&frame, got, 3));
    TEST_ASSERT_EQUAL_INT(-1, tc_fields_split(NULL, got, 2));
    TEST_ASSERT_EQUAL_INT(-1, tc_fields_split(&frame, NULL, 2));
    TEST_ASSERT_EQUAL_INT(-1, tc_fields_split(&frame, got, 0));
    tc_buf_free(&buf);
}

static void test_valid_name(void)
{
    char long_name[TC_NAME_SIZE + 1];

    memset(long_name, 'a', TC_NAME_SIZE);
    TEST_ASSERT_TRUE(tc_valid_name("alice", 5));
    TEST_ASSERT_TRUE(tc_valid_name("Анна", strlen("Анна")));
    TEST_ASSERT_TRUE(tc_valid_name(long_name, TC_NAME_SIZE - 1));
    TEST_ASSERT_FALSE(tc_valid_name(long_name, TC_NAME_SIZE));
    TEST_ASSERT_FALSE(tc_valid_name("", 0));
    TEST_ASSERT_FALSE(tc_valid_name(NULL, 3));
    TEST_ASSERT_FALSE(tc_valid_name("a\nb", 3));
    TEST_ASSERT_FALSE(tc_valid_name("a\0b", 3));
    TEST_ASSERT_FALSE(tc_valid_name("\033[31m", 5));
}

static void test_valid_text(void)
{
    static char long_text[TC_TEXT_MAX + 1];

    memset(long_text, 'x', sizeof long_text);
    TEST_ASSERT_TRUE(tc_valid_text("привет", strlen("привет")));
    TEST_ASSERT_TRUE(tc_valid_text("a\tb", 3));
    TEST_ASSERT_TRUE(tc_valid_text(long_text, TC_TEXT_MAX));
    TEST_ASSERT_FALSE(tc_valid_text(long_text, TC_TEXT_MAX + 1));
    TEST_ASSERT_FALSE(tc_valid_text("", 0));
    TEST_ASSERT_FALSE(tc_valid_text(NULL, 1));
    TEST_ASSERT_FALSE(tc_valid_text("a\nb", 3));
    TEST_ASSERT_FALSE(tc_valid_text("a\0b", 3));
    TEST_ASSERT_FALSE(tc_valid_text("\033[2J", 4));
}

static void test_valid_file_name(void)
{
    char long_name[TC_FILE_NAME_MAX + 1];

    memset(long_name, 'f', sizeof long_name);
    TEST_ASSERT_TRUE(tc_valid_file_name("report.txt", 10));
    TEST_ASSERT_TRUE(tc_valid_file_name(".hidden", 7));
    TEST_ASSERT_TRUE(tc_valid_file_name("..a", 3));
    TEST_ASSERT_TRUE(tc_valid_file_name(long_name, TC_FILE_NAME_MAX));
    TEST_ASSERT_FALSE(tc_valid_file_name(long_name, TC_FILE_NAME_MAX + 1));
    TEST_ASSERT_FALSE(tc_valid_file_name("", 0));
    TEST_ASSERT_FALSE(tc_valid_file_name(NULL, 1));
    TEST_ASSERT_FALSE(tc_valid_file_name(".", 1));
    TEST_ASSERT_FALSE(tc_valid_file_name("..", 2));
    TEST_ASSERT_FALSE(tc_valid_file_name("../x", 4));
    TEST_ASSERT_FALSE(tc_valid_file_name("a/b", 3));
    TEST_ASSERT_FALSE(tc_valid_file_name("a\nb", 3));
}

static void make_temp_dir(char *dir, size_t size)
{
    snprintf(dir, size, "/tmp/tcp_chat_test_XXXXXX");
    TEST_ASSERT_NOT_NULL(mkdtemp(dir));
}

static void remove_dir_files(const char *dir)
{
    char command[256];

    snprintf(command, sizeof command, "rm -rf %s", dir);
    TEST_ASSERT_EQUAL_INT(0, system(command));
}

static void test_save_file_unique_names(void)
{
    char dir[64], first[300], second[300], third[300];
    char content[8];
    int fd;

    make_temp_dir(dir, sizeof dir);
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "a.txt", "one", 3, first, sizeof first));
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "a.txt", "two", 3, second, sizeof second));
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "a.txt", "tri", 3, third, sizeof third));
    TEST_ASSERT_NOT_EQUAL(0, strcmp(first, second));
    TEST_ASSERT_NOT_EQUAL(0, strcmp(second, third));

    fd = open(second, O_RDONLY);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
    TEST_ASSERT_EQUAL_INT(3, (int)read(fd, content, sizeof content));
    TEST_ASSERT_EQUAL_MEMORY("two", content, 3);
    close(fd);
    remove_dir_files(dir);
}

static void test_save_file_binary_and_empty(void)
{
    char dir[64], path[300], back[8];
    const char binary[] = { 0, 1, 2, 0, (char)0xff };
    int fd;

    make_temp_dir(dir, sizeof dir);
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "bin", binary, sizeof binary, path, sizeof path));
    fd = open(path, O_RDONLY);
    TEST_ASSERT_EQUAL_INT(5, (int)read(fd, back, sizeof back));
    TEST_ASSERT_EQUAL_MEMORY(binary, back, 5);
    close(fd);
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "empty", NULL, 0, path, sizeof path));
    remove_dir_files(dir);
}

static void test_save_file_rejects_bad_input(void)
{
    char dir[64], path[300];

    make_temp_dir(dir, sizeof dir);
    TEST_ASSERT_EQUAL_INT(-1, tc_save_file(dir, "../evil", "x", 1, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
    TEST_ASSERT_EQUAL_INT(-1, tc_save_file(dir, "a/b", "x", 1, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(-1, tc_save_file(dir, "", "x", 1, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(-1, tc_save_file(NULL, "a", "x", 1, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(-1, tc_save_file(dir, "a", "x", 1, path, 5));
    TEST_ASSERT_EQUAL_INT(ENAMETOOLONG, errno);
    remove_dir_files(dir);
}

static void test_read_file(void)
{
    char dir[64], path[300], *data = NULL;
    size_t size = 0;

    make_temp_dir(dir, sizeof dir);
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "r.txt", "content", 7, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(0, tc_read_file(path, &data, &size));
    TEST_ASSERT_EQUAL_UINT(7, size);
    TEST_ASSERT_EQUAL_MEMORY("content", data, 7);
    free(data);

    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "e.txt", NULL, 0, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(0, tc_read_file(path, &data, &size));
    TEST_ASSERT_EQUAL_UINT(0, size);
    free(data);
    remove_dir_files(dir);
}

static void test_read_file_errors(void)
{
    char dir[64], path[300], *data = NULL;
    static char big[TC_FILE_MAX + 1];
    size_t size = 0;

    make_temp_dir(dir, sizeof dir);
    TEST_ASSERT_EQUAL_INT(-1, tc_read_file("/nonexistent/file", &data, &size));
    TEST_ASSERT_EQUAL_INT(ENOENT, errno);
    TEST_ASSERT_EQUAL_INT(-1, tc_read_file(dir, &data, &size));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
    TEST_ASSERT_EQUAL_INT(-1, tc_read_file(NULL, &data, &size));
    TEST_ASSERT_EQUAL_INT(0, tc_save_file(dir, "big", big, sizeof big, path, sizeof path));
    TEST_ASSERT_EQUAL_INT(-1, tc_read_file(path, &data, &size));
    TEST_ASSERT_EQUAL_INT(EFBIG, errno);
    remove_dir_files(dir);
}

static void test_connect_bad_arguments(void)
{
    TEST_ASSERT_EQUAL_INT(-1, tc_connect(NULL, 1000));
    TEST_ASSERT_EQUAL_INT(-1, tc_connect("127.0.0.1", 0));
    TEST_ASSERT_EQUAL_INT(-1, tc_connect("not-an-address", 1000));
    TEST_ASSERT_EQUAL_INT(EINVAL, errno);
    TEST_ASSERT_EQUAL_INT(-1, tc_connect("127.0.0.1", 26999));
    TEST_ASSERT_EQUAL_INT(ECONNREFUSED, errno);
}

static void test_listen_port_in_use(void)
{
    int first = tc_listen(26002);
    int second = tc_listen(26002);

    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, first);
    TEST_ASSERT_EQUAL_INT(-1, second);
    TEST_ASSERT_EQUAL_INT(EADDRINUSE, errno);
    close(first);
}

static void start_server(void)
{
    fflush(stdout);
    server_pid = fork();
    TEST_ASSERT_NOT_EQUAL(-1, server_pid);
    if (server_pid == 0) {
        char port[16];

        snprintf(port, sizeof port, "%d", SERVER_PORT);
        freopen("/dev/null", "w", stdout);
        execl(SERVER_BIN, SERVER_BIN, port, (char *)NULL);
        _exit(127);
    }
}

static void stop_server(void)
{
    int status = 0;

    kill(server_pid, SIGINT);
    TEST_ASSERT_EQUAL_INT(server_pid, waitpid(server_pid, &status, 0));
    TEST_ASSERT_TRUE(WIFEXITED(status));
    TEST_ASSERT_EQUAL_INT(0, WEXITSTATUS(status));
}

static int connect_with_retry(void)
{
    for (int i = 0; i < 50; i++) {
        int fd = tc_connect("127.0.0.1", SERVER_PORT);

        if (fd >= 0)
            return fd;
        usleep(100000);
    }
    return -1;
}

static Conn open_conn(void)
{
    Conn c = { connect_with_retry(), { 0 } };

    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, c.fd);
    return c;
}

static void send_to(Conn *c, TcType type, const TcField *parts, int count)
{
    TcBuf out = { 0 };

    TEST_ASSERT_EQUAL_INT(0, tc_frame_append(&out, type, parts, count));
    TEST_ASSERT_EQUAL_INT(0, tc_send_all(c->fd, out.data, out.len));
    tc_buf_free(&out);
}

static void say_hello(Conn *c, const char *name)
{
    TcField part = field(name);

    send_to(c, TC_HELLO, &part, 1);
}

static void say(Conn *c, const char *text)
{
    TcField part = field(text);

    send_to(c, TC_MSG, &part, 1);
}

static int recv_frame(Conn *c, TcType *type, int timeout_ms)
{
    TcFrame frame;
    struct pollfd pfd = { .fd = c->fd, .events = POLLIN };

    for (;;) {
        int rc = tc_frame_parse(&c->in, &frame);

        if (rc < 0)
            return -1;
        if (rc == 1) {
            *type = frame.type;
            memcpy(payload_copy, frame.payload, frame.len);
            payload_size = frame.len;
            payload_copy[frame.len] = '\0';
            tc_buf_consume(&c->in, frame.total);
            return 1;
        }
        if (poll(&pfd, 1, timeout_ms) <= 0)
            return 0;
        if (tc_buf_fill(c->fd, &c->in) <= 0)
            return -2;
    }
}

static void expect_frame(Conn *c, TcType expected)
{
    TcType type = 0;

    TEST_ASSERT_EQUAL_INT_MESSAGE(1, recv_frame(c, &type, WAIT_MS), "кадр не получен");
    TEST_ASSERT_EQUAL_INT(expected, type);
}

static void expect_silence(Conn *c)
{
    TcType type;

    TEST_ASSERT_EQUAL_INT(0, recv_frame(c, &type, SILENCE_MS));
}

static void expect_closed(Conn *c)
{
    TcType type;

    TEST_ASSERT_EQUAL_INT(-2, recv_frame(c, &type, WAIT_MS));
}

static void close_conn(Conn *c)
{
    close(c->fd);
    tc_buf_free(&c->in);
}

static void test_server_join_and_message(void)
{
    Conn a, b;

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "boris");

    expect_frame(&a, TC_JOIN);
    TEST_ASSERT_EQUAL_STRING("boris", payload_copy);
    expect_silence(&b);

    say(&b, "привет");
    expect_frame(&a, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("boris\0привет", payload_copy, payload_size);
    expect_silence(&b);

    say(&a, "ответ");
    expect_frame(&b, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("anna\0ответ", payload_copy, payload_size);

    close_conn(&b);
    expect_frame(&a, TC_LEAVE);
    TEST_ASSERT_EQUAL_STRING("boris", payload_copy);
    close_conn(&a);
    stop_server();
}

static void test_server_three_clients_and_order(void)
{
    Conn a, b, c;

    start_server();
    a = open_conn();
    say_hello(&a, "a");
    b = open_conn();
    say_hello(&b, "b");
    c = open_conn();
    say_hello(&c, "c");
    expect_frame(&a, TC_JOIN);
    expect_frame(&a, TC_JOIN);
    expect_frame(&b, TC_JOIN);

    say(&a, "one");
    say(&a, "two");
    expect_frame(&b, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("a\0one", payload_copy, payload_size);
    expect_frame(&b, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("a\0two", payload_copy, payload_size);
    expect_frame(&c, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("a\0one", payload_copy, payload_size);
    expect_frame(&c, TC_MSG);
    expect_silence(&a);

    close_conn(&a);
    close_conn(&b);
    close_conn(&c);
    stop_server();
}

static void test_server_forwards_file_intact(void)
{
    Conn a, b;
    static char content[300 * 1024];
    TcField parts[2];

    for (size_t i = 0; i < sizeof content; i++)
        content[i] = (char)(i * 7 + (i >> 8));
    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "boris");
    expect_frame(&a, TC_JOIN);

    parts[0] = field("data.bin");
    parts[1].data = content;
    parts[1].len = sizeof content;
    send_to(&a, TC_FILE, parts, 2);

    expect_frame(&b, TC_FILE);
    TEST_ASSERT_EQUAL_UINT(strlen("anna") + 1 + strlen("data.bin") + 1 + sizeof content, payload_size);
    TEST_ASSERT_EQUAL_MEMORY("anna\0data.bin\0", payload_copy, 14);
    TEST_ASSERT_EQUAL_MEMORY(content, payload_copy + 14, sizeof content);
    expect_silence(&a);

    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_slow_reader_gets_large_file(void)
{
    Conn a, b;
    static char content[TC_FILE_MAX];
    TcField parts[2];

    memset(content, 'z', sizeof content);
    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "boris");
    expect_frame(&a, TC_JOIN);

    parts[0] = field("big.bin");
    parts[1].data = content;
    parts[1].len = sizeof content;
    for (int i = 0; i < 3; i++)
        send_to(&a, TC_FILE, parts, 2);
    say(&a, "after files");

    for (int i = 0; i < 3; i++) {
        expect_frame(&b, TC_FILE);
        TEST_ASSERT_EQUAL_UINT(strlen("anna") + 1 + strlen("big.bin") + 1 + sizeof content, payload_size);
    }
    expect_frame(&b, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("anna\0after files", payload_copy, payload_size);

    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_rejects_duplicate_name(void)
{
    Conn a, b;

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "anna");
    expect_frame(&b, TC_ERROR);
    expect_closed(&b);
    expect_silence(&a);
    say(&a, "still alive");
    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_rejects_bad_names(void)
{
    const char *bad[] = { "", "bad\nname", "\033[31mred" };

    start_server();
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        Conn c = open_conn();

        say_hello(&c, bad[i]);
        expect_frame(&c, TC_ERROR);
        expect_closed(&c);
        close_conn(&c);
    }
    stop_server();
}

static void test_server_message_before_hello_is_dropped(void)
{
    Conn a, b;

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say(&b, "I did not introduce myself");
    expect_closed(&b);
    expect_silence(&a);
    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_rejects_bad_message(void)
{
    Conn a, b;

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "boris");
    expect_frame(&a, TC_JOIN);

    say(&b, "line\nbreak");
    expect_frame(&b, TC_ERROR);
    expect_closed(&b);
    expect_frame(&a, TC_LEAVE);
    expect_silence(&a);
    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_rejects_bad_file(void)
{
    Conn a;
    TcField parts[2] = { field("../evil"), field("data") };
    TcField no_separator = field("no separator at all");

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    send_to(&a, TC_FILE, parts, 2);
    expect_frame(&a, TC_ERROR);
    expect_closed(&a);
    close_conn(&a);

    a = open_conn();
    say_hello(&a, "anna");
    send_to(&a, TC_FILE, &no_separator, 1);
    expect_closed(&a);
    close_conn(&a);
    stop_server();
}

static void test_server_survives_garbage(void)
{
    Conn a, b;
    const char garbage[] = { 99, 1, 2, 3, 4, 5, 6 };
    const char huge[] = { TC_MSG, (char)0x7f, (char)0xff, (char)0xff, (char)0xff };

    start_server();
    a = open_conn();
    say_hello(&a, "anna");

    b = open_conn();
    TEST_ASSERT_EQUAL_INT(0, tc_send_all(b.fd, garbage, sizeof garbage));
    expect_closed(&b);
    close_conn(&b);

    b = open_conn();
    TEST_ASSERT_EQUAL_INT(0, tc_send_all(b.fd, huge, sizeof huge));
    expect_closed(&b);
    close_conn(&b);

    b = open_conn();
    say_hello(&b, "boris");
    expect_frame(&a, TC_JOIN);
    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_split_frame_in_pieces(void)
{
    Conn a, b;
    TcBuf out = { 0 };
    TcField part = field("assembled from pieces");

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "boris");
    expect_frame(&a, TC_JOIN);

    TEST_ASSERT_EQUAL_INT(0, tc_frame_append(&out, TC_MSG, &part, 1));
    for (size_t i = 0; i < out.len; i++) {
        TEST_ASSERT_EQUAL_INT(0, tc_send_all(b.fd, out.data + i, 1));
        usleep(2000);
    }
    expect_frame(&a, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("boris\0assembled from pieces", payload_copy, payload_size);

    tc_buf_free(&out);
    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_two_frames_in_one_write(void)
{
    Conn a, b;
    TcBuf out = { 0 };

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    b = open_conn();
    say_hello(&b, "boris");
    expect_frame(&a, TC_JOIN);

    append_frame(&out, TC_MSG, "first");
    append_frame(&out, TC_MSG, "second");
    TEST_ASSERT_EQUAL_INT(0, tc_send_all(b.fd, out.data, out.len));
    expect_frame(&a, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("boris\0first", payload_copy, payload_size);
    expect_frame(&a, TC_MSG);
    TEST_ASSERT_EQUAL_MEMORY("boris\0second", payload_copy, payload_size);

    tc_buf_free(&out);
    close_conn(&a);
    close_conn(&b);
    stop_server();
}

static void test_server_name_reusable_after_leave(void)
{
    Conn a, b;

    start_server();
    a = open_conn();
    say_hello(&a, "anna");
    close_conn(&a);
    usleep(200000);
    b = open_conn();
    say_hello(&b, "anna");
    expect_silence(&b);
    say(&b, "I am back");
    close_conn(&b);
    stop_server();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_buf_append_and_consume);
    RUN_TEST(test_buf_bad_arguments);
    RUN_TEST(test_buf_releases_large_memory);
    RUN_TEST(test_frame_header_layout);
    RUN_TEST(test_frame_roundtrip);
    RUN_TEST(test_frame_empty_payload);
    RUN_TEST(test_frame_partial_data_waits);
    RUN_TEST(test_frame_two_in_one_buffer);
    RUN_TEST(test_frame_rejects_bad_type);
    RUN_TEST(test_frame_rejects_huge_length);
    RUN_TEST(test_frame_append_bad_arguments);
    RUN_TEST(test_frame_append_too_big);
    RUN_TEST(test_fields_split_two_and_three);
    RUN_TEST(test_fields_split_single_and_missing);
    RUN_TEST(test_valid_name);
    RUN_TEST(test_valid_text);
    RUN_TEST(test_valid_file_name);
    RUN_TEST(test_save_file_unique_names);
    RUN_TEST(test_save_file_binary_and_empty);
    RUN_TEST(test_save_file_rejects_bad_input);
    RUN_TEST(test_read_file);
    RUN_TEST(test_read_file_errors);
    RUN_TEST(test_connect_bad_arguments);
    RUN_TEST(test_listen_port_in_use);
    RUN_TEST(test_server_join_and_message);
    RUN_TEST(test_server_three_clients_and_order);
    RUN_TEST(test_server_forwards_file_intact);
    RUN_TEST(test_server_slow_reader_gets_large_file);
    RUN_TEST(test_server_rejects_duplicate_name);
    RUN_TEST(test_server_rejects_bad_names);
    RUN_TEST(test_server_message_before_hello_is_dropped);
    RUN_TEST(test_server_rejects_bad_message);
    RUN_TEST(test_server_rejects_bad_file);
    RUN_TEST(test_server_survives_garbage);
    RUN_TEST(test_server_split_frame_in_pieces);
    RUN_TEST(test_server_two_frames_in_one_write);
    RUN_TEST(test_server_name_reusable_after_leave);
    return UNITY_END();
}
