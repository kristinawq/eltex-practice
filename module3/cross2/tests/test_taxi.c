#include "unity.h"
#include "taxi_proto.h"

#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

void setUp(void) {}
void tearDown(void) {}

/* ---------- разбор ---------- */

void test_parse_seconds_valid(void)
{
    unsigned v = 0;

    TEST_ASSERT_EQUAL_INT(0, taxi_parse_seconds("1", &v));
    TEST_ASSERT_EQUAL_UINT(1, v);
    TEST_ASSERT_EQUAL_INT(0, taxi_parse_seconds("86400", &v));
    TEST_ASSERT_EQUAL_UINT(86400, v);
}

void test_parse_seconds_invalid(void)
{
    unsigned v = 0;

    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("0", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("86401", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("-5", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("+5", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("5s", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("1234567890", &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds(NULL, &v));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_seconds("5", NULL));
}

void test_parse_request(void)
{
    TaxiCmd c;

    TEST_ASSERT_EQUAL_INT(0, taxi_parse_request("STATUS", &c));
    TEST_ASSERT_EQUAL_INT(TAXI_CMD_STATUS, c.type);
    TEST_ASSERT_EQUAL_INT(0, taxi_parse_request("TASK 7", &c));
    TEST_ASSERT_EQUAL_INT(TAXI_CMD_TASK, c.type);
    TEST_ASSERT_EQUAL_UINT(7, c.seconds);
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request("TASK", &c));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request("TASK 0", &c));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request("TASK 1 2", &c));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request("STATUS ", &c));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request("status", &c));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request("", &c));
    TEST_ASSERT_EQUAL_INT(-1, taxi_parse_request(NULL, &c));
}

/* ---------- состояние driver ---------- */

static void handle(DriverState *d, TaxiCmdType type, unsigned sec, long long now, char *reply,
                   unsigned *timer)
{
    TaxiCmd c = { type, sec };

    TEST_ASSERT_EQUAL_INT(0, driver_handle(d, &c, now, reply, 64, timer));
}

void test_driver_starts_available(void)
{
    DriverState d;
    char r[64];
    unsigned t = 9;

    driver_init(&d);
    handle(&d, TAXI_CMD_STATUS, 0, 0, r, &t);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    TEST_ASSERT_EQUAL_UINT(0, t);
}

void test_driver_task_then_busy_then_available(void)
{
    DriverState d;
    char r[64];
    unsigned t;

    driver_init(&d);
    handle(&d, TAXI_CMD_TASK, 5, 1000, r, &t);
    TEST_ASSERT_EQUAL_STRING("OK", r);
    TEST_ASSERT_EQUAL_UINT(5, t);
    handle(&d, TAXI_CMD_STATUS, 0, 1000, r, &t);
    TEST_ASSERT_EQUAL_STRING("Busy 5", r);
    handle(&d, TAXI_CMD_STATUS, 0, 3500, r, &t);
    TEST_ASSERT_EQUAL_STRING("Busy 3", r);                 /* 2.5 с остались -> округление вверх */
    handle(&d, TAXI_CMD_TASK, 9, 3500, r, &t);
    TEST_ASSERT_EQUAL_STRING("ERROR Busy 3", r);
    TEST_ASSERT_EQUAL_UINT(0, t);                          /* таймер не перезапускается */
    driver_finish(&d);
    handle(&d, TAXI_CMD_STATUS, 0, 6000, r, &t);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    handle(&d, TAXI_CMD_TASK, 2, 6000, r, &t);
    TEST_ASSERT_EQUAL_STRING("OK", r);
}

void test_driver_remaining_at_least_one(void)
{
    DriverState d;
    char r[64];
    unsigned t;

    driver_init(&d);
    handle(&d, TAXI_CMD_TASK, 1, 0, r, &t);
    handle(&d, TAXI_CMD_STATUS, 0, 5000, r, &t);           /* таймер ещё не обработан */
    TEST_ASSERT_EQUAL_STRING("Busy 1", r);
}

void test_driver_handle_bad_arguments(void)
{
    DriverState d;
    TaxiCmd c = { TAXI_CMD_STATUS, 0 };
    char r[64];
    unsigned t;

    driver_init(&d);
    TEST_ASSERT_EQUAL_INT(-1, driver_handle(NULL, &c, 0, r, sizeof r, &t));
    TEST_ASSERT_EQUAL_INT(-1, driver_handle(&d, NULL, 0, r, sizeof r, &t));
    TEST_ASSERT_EQUAL_INT(-1, driver_handle(&d, &c, 0, NULL, sizeof r, &t));
    TEST_ASSERT_EQUAL_INT(-1, driver_handle(&d, &c, 0, r, 0, &t));
    TEST_ASSERT_EQUAL_INT(-1, driver_handle(&d, &c, 0, r, sizeof r, NULL));
}

void test_now_is_monotonic(void)
{
    long long a = taxi_now_ms();
    long long b = taxi_now_ms();

    TEST_ASSERT_TRUE(b >= a);
}

/* ---------- буфер строк ---------- */

void test_linebuf_splits_lines(void)
{
    LineBuf lb;
    int p[2];
    char line[TAXI_LINE_MAX];

    TEST_ASSERT_EQUAL_INT(0, pipe(p));
    lb_init(&lb);
    TEST_ASSERT_EQUAL_INT(0, taxi_write_all(p[1], "one\ntw", 6));
    TEST_ASSERT_EQUAL_INT(6, (int)lb_fill(&lb, p[0]));
    TEST_ASSERT_EQUAL_INT(1, lb_next(&lb, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("one", line);
    TEST_ASSERT_EQUAL_INT(0, lb_next(&lb, line, sizeof line));   /* "tw" — ещё не строка */
    TEST_ASSERT_EQUAL_INT(0, taxi_write_all(p[1], "o\r\n\n", 4));
    lb_fill(&lb, p[0]);
    TEST_ASSERT_EQUAL_INT(1, lb_next(&lb, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("two", line);                        /* '\r' убран */
    TEST_ASSERT_EQUAL_INT(1, lb_next(&lb, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("", line);
    TEST_ASSERT_EQUAL_INT(0, lb_next(&lb, line, sizeof line));
    close(p[1]);
    TEST_ASSERT_EQUAL_INT(0, (int)lb_fill(&lb, p[0]));            /* EOF */
    close(p[0]);
}

void test_linebuf_overflow_resets(void)
{
    LineBuf lb;
    int p[2];
    char big[TAXI_LINE_MAX * 2];
    char line[TAXI_LINE_MAX];

    TEST_ASSERT_EQUAL_INT(0, pipe(p));
    lb_init(&lb);
    memset(big, 'x', sizeof big);
    taxi_write_all(p[1], big, sizeof big);
    lb_fill(&lb, p[0]);
    TEST_ASSERT_EQUAL_INT(0, lb_next(&lb, line, sizeof line));
    taxi_write_all(p[1], "ok\n", 3);
    lb_fill(&lb, p[0]);                                           /* буфер был полон -> сброс */
    TEST_ASSERT_EQUAL_INT(1, lb_next(&lb, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("ok", line);
    close(p[0]);
    close(p[1]);
}

void test_linebuf_truncates_long_line_to_output(void)
{
    LineBuf lb;
    int p[2];
    char line[4];

    TEST_ASSERT_EQUAL_INT(0, pipe(p));
    lb_init(&lb);
    taxi_write_all(p[1], "abcdefgh\n", 9);
    lb_fill(&lb, p[0]);
    TEST_ASSERT_EQUAL_INT(1, lb_next(&lb, line, sizeof line));
    TEST_ASSERT_EQUAL_STRING("abc", line);
    close(p[0]);
    close(p[1]);
}

/* ---------- интеграция: настоящий процесс driver ---------- */

typedef struct {
    pid_t pid;
    int fd;
    LineBuf lb;
} Peer;

static void peer_start(Peer *p)
{
    int sv[2];

    TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    p->pid = fork();
    if (p->pid == 0) {
        close(sv[0]);
        _exit(driver_run(sv[1]));
    }
    close(sv[1]);
    p->fd = sv[0];
    lb_init(&p->lb);
}

static void peer_ask(Peer *p, const char *req, char *reply, size_t size)
{
    char msg[TAXI_LINE_MAX];

    snprintf(msg, sizeof msg, "%s\n", req);
    TEST_ASSERT_EQUAL_INT(0, taxi_write_all(p->fd, msg, strlen(msg)));
    for (;;) {
        fd_set rd;
        struct timeval tv = { 3, 0 };

        if (lb_next(&p->lb, reply, size))
            return;
        FD_ZERO(&rd);
        FD_SET(p->fd, &rd);
        TEST_ASSERT_TRUE_MESSAGE(select(p->fd + 1, &rd, NULL, NULL, &tv) > 0, "нет ответа");
        TEST_ASSERT_TRUE(lb_fill(&p->lb, p->fd) > 0);
    }
}

static int peer_stop(Peer *p)
{
    int status = 0;

    close(p->fd);
    waitpid(p->pid, &status, 0);
    return status;
}

void test_integration_task_lifecycle(void)
{
    Peer p;
    char r[TAXI_LINE_MAX];

    peer_start(&p);
    peer_ask(&p, "STATUS", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    peer_ask(&p, "TASK 1", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("OK", r);
    peer_ask(&p, "TASK 5", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("ERROR Busy 1", r);
    peer_ask(&p, "STATUS", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("Busy 1", r);
    usleep(1300000);                                              /* ждём timerfd */
    peer_ask(&p, "STATUS", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    peer_ask(&p, "TASK 1", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("OK", r);                            /* снова можно */
    TEST_ASSERT_EQUAL_INT(0, peer_stop(&p));                      /* EOF -> код 0, без зависания */
}

void test_integration_bad_request_and_pipelining(void)
{
    Peer p;
    char r[TAXI_LINE_MAX];

    peer_start(&p);
    peer_ask(&p, "HELLO", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("ERROR bad request", r);
    /* два запроса одним write: ответы приходят по порядку */
    TEST_ASSERT_EQUAL_INT(0, taxi_write_all(p.fd, "STATUS\nSTATUS\n", 14));
    peer_ask(&p, "TASK 0", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    peer_ask(&p, "", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    peer_ask(&p, "", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("ERROR bad request", r);
    peer_ask(&p, "", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("ERROR bad request", r);
    TEST_ASSERT_EQUAL_INT(0, peer_stop(&p));
}

void test_integration_driver_ignores_sigint(void)
{
    Peer p;
    char r[TAXI_LINE_MAX];

    peer_start(&p);
    peer_ask(&p, "STATUS", r, sizeof r);
    kill(p.pid, SIGINT);
    usleep(100000);
    peer_ask(&p, "STATUS", r, sizeof r);
    TEST_ASSERT_EQUAL_STRING("Available", r);
    TEST_ASSERT_EQUAL_INT(0, peer_stop(&p));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_seconds_valid);
    RUN_TEST(test_parse_seconds_invalid);
    RUN_TEST(test_parse_request);
    RUN_TEST(test_driver_starts_available);
    RUN_TEST(test_driver_task_then_busy_then_available);
    RUN_TEST(test_driver_remaining_at_least_one);
    RUN_TEST(test_driver_handle_bad_arguments);
    RUN_TEST(test_now_is_monotonic);
    RUN_TEST(test_linebuf_splits_lines);
    RUN_TEST(test_linebuf_overflow_resets);
    RUN_TEST(test_linebuf_truncates_long_line_to_output);
    RUN_TEST(test_integration_task_lifecycle);
    RUN_TEST(test_integration_bad_request_and_pipelining);
    RUN_TEST(test_integration_driver_ignores_sigint);
    return UNITY_END();
}
