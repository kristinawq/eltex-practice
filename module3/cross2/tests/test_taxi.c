#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "unity.h"

#include "commands.h"
#include "driver.h"
#include "ipc.h"
#include "protocol.h"
#include "registry.h"
#include "signals.h"
#include "taxi.h"

static struct registry reg;

void setUp(void)
{
    registry_init(&reg);
}

void tearDown(void)
{
    taxi_shutdown(&reg);
}

static void test_parse_simple_commands(void)
{
    struct command c;

    command_parse("create_driver\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_CREATE, c.kind);
    command_parse("get_drivers", &c);
    TEST_ASSERT_EQUAL_INT(CMD_GET_DRIVERS, c.kind);
    command_parse("help", &c);
    TEST_ASSERT_EQUAL_INT(CMD_HELP, c.kind);
    command_parse("exit\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_EXIT, c.kind);
}

static void test_parse_empty_line(void)
{
    struct command c;

    command_parse("\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_EMPTY, c.kind);
    command_parse("   \t \n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_EMPTY, c.kind);
}

static void test_parse_send_task(void)
{
    struct command c;

    command_parse("send_task 1234 15\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_SEND_TASK, c.kind);
    TEST_ASSERT_EQUAL_INT(1234, c.pid);
    TEST_ASSERT_EQUAL_INT(15, c.timer);
}

static void test_parse_send_task_extra_spaces(void)
{
    struct command c;

    command_parse("  send_task   77    3  \n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_SEND_TASK, c.kind);
    TEST_ASSERT_EQUAL_INT(77, c.pid);
    TEST_ASSERT_EQUAL_INT(3, c.timer);
}

static void test_parse_send_task_invalid(void)
{
    struct command c;

    command_parse("send_task\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 12\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 12 0\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 12 -4\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 12 86401\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task abc 5\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 0 5\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 12 5x\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("send_task 12 5 7\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
}

static void test_parse_get_status(void)
{
    struct command c;

    command_parse("get_status 4321\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_GET_STATUS, c.kind);
    TEST_ASSERT_EQUAL_INT(4321, c.pid);
    command_parse("get_status\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("get_status -1\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
}

static void test_parse_unknown_and_extra(void)
{
    struct command c;

    command_parse("fly_away\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
    command_parse("create_driver now\n", &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
}

static void test_parse_too_long_line(void)
{
    struct command c;
    char line[COMMAND_LINE_MAX + 10];

    memset(line, 'a', sizeof(line) - 1);
    line[sizeof(line) - 1] = '\0';
    command_parse(line, &c);
    TEST_ASSERT_EQUAL_INT(CMD_INVALID, c.kind);
}

static void test_driver_starts_available(void)
{
    struct driver_state st;
    struct message req = { REQ_STATUS, 0 };
    struct message resp;

    driver_init(&st);

    TEST_ASSERT_EQUAL_INT(DRIVER_CONTINUE, driver_handle(&st, &req, 1000, &resp));
    TEST_ASSERT_EQUAL_INT(RESP_AVAILABLE, resp.type);
    TEST_ASSERT_EQUAL_INT(-1, driver_timeout_ms(&st, 1000));
}

static void test_driver_accepts_task(void)
{
    struct driver_state st;
    struct message req = { REQ_TASK, 5 };
    struct message resp;

    driver_init(&st);
    driver_handle(&st, &req, 1000, &resp);

    TEST_ASSERT_EQUAL_INT(RESP_ACCEPTED, resp.type);
    TEST_ASSERT_EQUAL_INT(5, resp.value);
    TEST_ASSERT_EQUAL_INT(5000, driver_timeout_ms(&st, 1000));
}

static void test_driver_busy_reports_remaining(void)
{
    struct driver_state st;
    struct message task = { REQ_TASK, 5 };
    struct message status = { REQ_STATUS, 0 };
    struct message resp;

    driver_init(&st);
    driver_handle(&st, &task, 1000, &resp);

    driver_handle(&st, &status, 3000, &resp);
    TEST_ASSERT_EQUAL_INT(RESP_BUSY, resp.type);
    TEST_ASSERT_EQUAL_INT(3, resp.value);

    driver_handle(&st, &status, 3001, &resp);
    TEST_ASSERT_EQUAL_INT(3, resp.value);

    driver_handle(&st, &status, 5999, &resp);
    TEST_ASSERT_EQUAL_INT(1, resp.value);
}

static void test_driver_rejects_task_when_busy(void)
{
    struct driver_state st;
    struct message first = { REQ_TASK, 10 };
    struct message second = { REQ_TASK, 2 };
    struct message resp;

    driver_init(&st);
    driver_handle(&st, &first, 0, &resp);
    driver_handle(&st, &second, 4000, &resp);

    TEST_ASSERT_EQUAL_INT(RESP_BUSY, resp.type);
    TEST_ASSERT_EQUAL_INT(6, resp.value);
    TEST_ASSERT_EQUAL_INT(6000, driver_timeout_ms(&st, 4000));
}

static void test_driver_becomes_available(void)
{
    struct driver_state st;
    struct message task = { REQ_TASK, 2 };
    struct message status = { REQ_STATUS, 0 };
    struct message resp;

    driver_init(&st);
    driver_handle(&st, &task, 0, &resp);

    driver_handle(&st, &status, 2000, &resp);
    TEST_ASSERT_EQUAL_INT(RESP_AVAILABLE, resp.type);

    driver_handle(&st, &task, 2000, &resp);
    TEST_ASSERT_EQUAL_INT(RESP_ACCEPTED, resp.type);
}

static void test_driver_refresh_clears_busy(void)
{
    struct driver_state st;
    struct message task = { REQ_TASK, 1 };
    struct message resp;

    driver_init(&st);
    driver_handle(&st, &task, 0, &resp);

    driver_refresh(&st, 999);
    TEST_ASSERT_EQUAL_INT(1, st.busy);
    driver_refresh(&st, 1000);
    TEST_ASSERT_EQUAL_INT(0, st.busy);
    TEST_ASSERT_EQUAL_INT(-1, driver_timeout_ms(&st, 1000));
}

static void test_driver_stop_and_unknown(void)
{
    struct driver_state st;
    struct message stop = { REQ_STOP, 0 };
    struct message junk = { 99, 0 };
    struct message resp;

    driver_init(&st);

    TEST_ASSERT_EQUAL_INT(DRIVER_CONTINUE, driver_handle(&st, &junk, 0, &resp));
    TEST_ASSERT_EQUAL_INT(MSG_NONE, resp.type);
    TEST_ASSERT_EQUAL_INT(DRIVER_STOP, driver_handle(&st, &stop, 0, &resp));
}

static void test_driver_rejects_bad_task_value(void)
{
    struct driver_state st;
    struct message bad = { REQ_TASK, 0 };
    struct message resp;

    driver_init(&st);
    driver_handle(&st, &bad, 0, &resp);

    TEST_ASSERT_EQUAL_INT(RESP_AVAILABLE, resp.type);
    TEST_ASSERT_EQUAL_INT(0, st.busy);
}

static void test_registry_keeps_order(void)
{
    struct registry r;

    registry_init(&r);
    TEST_ASSERT_EQUAL_INT(0, registry_add(&r, 10, dup(0)));
    TEST_ASSERT_EQUAL_INT(0, registry_add(&r, 20, dup(0)));
    TEST_ASSERT_EQUAL_INT(0, registry_add(&r, 30, dup(0)));

    TEST_ASSERT_EQUAL_INT(3, r.size);
    TEST_ASSERT_EQUAL_INT(10, r.head->pid);
    TEST_ASSERT_EQUAL_INT(20, r.head->next->pid);
    TEST_ASSERT_EQUAL_INT(30, r.head->next->next->pid);
    registry_free(&r);
}

static void test_registry_find_and_remove(void)
{
    struct registry r;

    registry_init(&r);
    registry_add(&r, 10, dup(0));
    registry_add(&r, 20, dup(0));
    registry_add(&r, 30, dup(0));

    TEST_ASSERT_NOT_NULL(registry_find(&r, 20));
    TEST_ASSERT_NULL(registry_find(&r, 99));
    TEST_ASSERT_EQUAL_INT(1, registry_remove(&r, 20));
    TEST_ASSERT_NULL(registry_find(&r, 20));
    TEST_ASSERT_EQUAL_INT(0, registry_remove(&r, 20));
    TEST_ASSERT_EQUAL_INT(1, registry_remove(&r, 10));
    TEST_ASSERT_EQUAL_INT(1, registry_remove(&r, 30));
    TEST_ASSERT_EQUAL_INT(0, r.size);
    TEST_ASSERT_NULL(r.head);
    registry_free(&r);
}

static void test_ipc_roundtrip(void)
{
    int fds[2];
    struct message out = { REQ_TASK, 42 };
    struct message in = { MSG_NONE, 0 };

    TEST_ASSERT_EQUAL_INT(0, ipc_pair(fds));
    TEST_ASSERT_EQUAL_INT(0, ipc_send(fds[0], &out));
    TEST_ASSERT_EQUAL_INT(IPC_OK, ipc_wait(fds[1], 1000));
    TEST_ASSERT_EQUAL_INT(IPC_OK, ipc_recv(fds[1], &in));
    TEST_ASSERT_EQUAL_INT(REQ_TASK, in.type);
    TEST_ASSERT_EQUAL_INT(42, in.value);
    ipc_close(fds[0]);
    ipc_close(fds[1]);
}

static void test_ipc_wait_timeout(void)
{
    int fds[2];

    TEST_ASSERT_EQUAL_INT(0, ipc_pair(fds));
    TEST_ASSERT_EQUAL_INT(IPC_TIMEOUT, ipc_wait(fds[0], 50));
    ipc_close(fds[0]);
    ipc_close(fds[1]);
}

static void test_ipc_keeps_message_boundaries(void)
{
    int fds[2];
    struct message a = { REQ_TASK, 1 };
    struct message b = { REQ_STATUS, 2 };
    struct message in;

    TEST_ASSERT_EQUAL_INT(0, ipc_pair(fds));
    ipc_send(fds[0], &a);
    ipc_send(fds[0], &b);

    TEST_ASSERT_EQUAL_INT(IPC_OK, ipc_recv(fds[1], &in));
    TEST_ASSERT_EQUAL_INT(REQ_TASK, in.type);
    TEST_ASSERT_EQUAL_INT(IPC_OK, ipc_recv(fds[1], &in));
    TEST_ASSERT_EQUAL_INT(REQ_STATUS, in.type);
    ipc_close(fds[0]);
    ipc_close(fds[1]);
}

static void test_ipc_detects_closed_peer(void)
{
    int fds[2];
    struct message in;

    TEST_ASSERT_EQUAL_INT(0, ipc_pair(fds));
    ipc_close(fds[0]);

    TEST_ASSERT_EQUAL_INT(IPC_OK, ipc_wait(fds[1], 1000));
    TEST_ASSERT_EQUAL_INT(IPC_CLOSED, ipc_recv(fds[1], &in));
    ipc_close(fds[1]);
}

static void test_taxi_create_gives_distinct_pids(void)
{
    pid_t a = 0;
    pid_t b = 0;
    struct taxi_reply r;

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_create(&reg, &a));
    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_create(&reg, &b));
    TEST_ASSERT_TRUE(a > 0 && b > 0 && a != b);
    TEST_ASSERT_EQUAL_INT(2, reg.size);

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_get_status(&reg, a, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_AVAILABLE, r.state);
}

static void test_taxi_unknown_pid(void)
{
    struct taxi_reply r;

    TEST_ASSERT_EQUAL_INT(TAXI_NO_DRIVER, taxi_get_status(&reg, 999999, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_NO_DRIVER, taxi_send_task(&reg, 999999, 1, &r));
}

static void test_taxi_task_lifecycle(void)
{
    pid_t pid = 0;
    struct taxi_reply r;

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_create(&reg, &pid));

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_send_task(&reg, pid, 1, &r));
    TEST_ASSERT_EQUAL_INT(1, r.accepted);

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_send_task(&reg, pid, 5, &r));
    TEST_ASSERT_EQUAL_INT(0, r.accepted);
    TEST_ASSERT_EQUAL_INT(TAXI_BUSY, r.state);
    TEST_ASSERT_EQUAL_INT(1, r.remaining);

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_get_status(&reg, pid, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_BUSY, r.state);

    usleep(1150000);

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_get_status(&reg, pid, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_AVAILABLE, r.state);
    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_send_task(&reg, pid, 1, &r));
    TEST_ASSERT_EQUAL_INT(1, r.accepted);
}

static void test_taxi_drivers_are_independent(void)
{
    pid_t a = 0;
    pid_t b = 0;
    struct taxi_reply r;

    taxi_create(&reg, &a);
    taxi_create(&reg, &b);

    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_send_task(&reg, a, 30, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_get_status(&reg, b, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_AVAILABLE, r.state);
    TEST_ASSERT_EQUAL_INT(TAXI_OK, taxi_get_status(&reg, a, &r));
    TEST_ASSERT_EQUAL_INT(TAXI_BUSY, r.state);
}

static void test_taxi_dead_driver_is_removed(void)
{
    pid_t pid = 0;
    struct taxi_reply r;

    taxi_create(&reg, &pid);
    kill(pid, SIGKILL);

    TEST_ASSERT_EQUAL_INT(TAXI_GONE, taxi_get_status(&reg, pid, &r));
    TEST_ASSERT_EQUAL_INT(0, reg.size);
    TEST_ASSERT_EQUAL_INT(TAXI_NO_DRIVER, taxi_get_status(&reg, pid, &r));
}

static void test_taxi_shutdown_reaps_children(void)
{
    pid_t a = 0;
    pid_t b = 0;

    taxi_create(&reg, &a);
    taxi_create(&reg, &b);
    taxi_shutdown(&reg);

    TEST_ASSERT_EQUAL_INT(0, reg.size);
    TEST_ASSERT_EQUAL_INT(-1, waitpid(a, NULL, WNOHANG));
    TEST_ASSERT_EQUAL_INT(-1, waitpid(b, NULL, WNOHANG));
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

    RUN_TEST(test_parse_simple_commands);
    RUN_TEST(test_parse_empty_line);
    RUN_TEST(test_parse_send_task);
    RUN_TEST(test_parse_send_task_extra_spaces);
    RUN_TEST(test_parse_send_task_invalid);
    RUN_TEST(test_parse_get_status);
    RUN_TEST(test_parse_unknown_and_extra);
    RUN_TEST(test_parse_too_long_line);
    RUN_TEST(test_driver_starts_available);
    RUN_TEST(test_driver_accepts_task);
    RUN_TEST(test_driver_busy_reports_remaining);
    RUN_TEST(test_driver_rejects_task_when_busy);
    RUN_TEST(test_driver_becomes_available);
    RUN_TEST(test_driver_refresh_clears_busy);
    RUN_TEST(test_driver_stop_and_unknown);
    RUN_TEST(test_driver_rejects_bad_task_value);
    RUN_TEST(test_registry_keeps_order);
    RUN_TEST(test_registry_find_and_remove);
    RUN_TEST(test_ipc_roundtrip);
    RUN_TEST(test_ipc_wait_timeout);
    RUN_TEST(test_ipc_keeps_message_boundaries);
    RUN_TEST(test_ipc_detects_closed_peer);
    RUN_TEST(test_taxi_create_gives_distinct_pids);
    RUN_TEST(test_taxi_unknown_pid);
    RUN_TEST(test_taxi_task_lifecycle);
    RUN_TEST(test_taxi_drivers_are_independent);
    RUN_TEST(test_taxi_dead_driver_is_removed);
    RUN_TEST(test_taxi_shutdown_reaps_children);
    RUN_TEST(test_signal_sets_flag);

    return UNITY_END();
}
