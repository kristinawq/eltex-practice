#include "taxi_proto.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define REPLY_TIMEOUT_SEC 3

typedef struct {
    pid_t pid;
    int fd;             /* наш конец socketpair; -1 = driver завершился */
    LineBuf lb;
} Driver;

static Driver *drivers;
static size_t driver_count;
static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void install_signals(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);            /* без SA_RESTART: select вернётся с EINTR */
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
}

static Driver *find_driver(pid_t pid)
{
    for (size_t i = 0; i < driver_count; i++)
        if (drivers[i].pid == pid && drivers[i].fd >= 0)
            return &drivers[i];
    return NULL;
}

static void drop_driver(Driver *d)
{
    close(d->fd);
    d->fd = -1;
    waitpid(d->pid, NULL, 0);
}

static void create_driver(void)
{
    int sv[2];
    pid_t pid;
    Driver *grown;

    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0) {
        perror("socketpair");
        return;
    }
    grown = realloc(drivers, (driver_count + 1) * sizeof *drivers);
    if (grown == NULL) {
        close(sv[0]);
        close(sv[1]);
        puts("нет памяти");
        return;
    }
    drivers = grown;
    fflush(stdout);
    pid = fork();
    if (pid < 0) {
        perror("fork");
        close(sv[0]);
        close(sv[1]);
        return;
    }
    if (pid == 0) {
        close(sv[0]);
        for (size_t i = 0; i < driver_count; i++)   /* чужие сокеты driver-у не нужны */
            if (drivers[i].fd >= 0)
                close(drivers[i].fd);
        _exit(driver_run(sv[1]));
    }
    close(sv[1]);
    drivers[driver_count].pid = pid;
    drivers[driver_count].fd = sv[0];
    lb_init(&drivers[driver_count].lb);
    driver_count++;
    printf("driver создан, pid %d\n", (int)pid);
}

/* Отправляет запрос и ждёт одну строку ответа. 0 = успех, -1 = driver недоступен. */
static int request(Driver *d, const char *text, char *reply, size_t size)
{
    char msg[TAXI_LINE_MAX];

    snprintf(msg, sizeof msg, "%s\n", text);
    if (taxi_write_all(d->fd, msg, strlen(msg)) != 0) {
        drop_driver(d);
        return -1;
    }
    for (;;) {
        fd_set rd;
        struct timeval tv = { REPLY_TIMEOUT_SEC, 0 };
        int r;

        if (lb_next(&d->lb, reply, size))
            return 0;
        FD_ZERO(&rd);
        FD_SET(d->fd, &rd);
        r = select(d->fd + 1, &rd, NULL, NULL, &tv);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0 || lb_fill(&d->lb, d->fd) <= 0) {
            drop_driver(d);
            return -1;
        }
    }
}

static void cmd_task(char *pid_text, char *sec_text)
{
    char reply[TAXI_LINE_MAX], req[TAXI_LINE_MAX];
    unsigned seconds;
    long pid;
    char *end;
    Driver *d;

    pid = pid_text ? strtol(pid_text, &end, 10) : 0;
    if (pid_text == NULL || sec_text == NULL || *end != '\0' || pid <= 0 ||
        taxi_parse_seconds(sec_text, &seconds) != 0) {
        printf("использование: send_task <pid> <секунды 1..%u>\n", TAXI_MAX_TASK_SECONDS);
        return;
    }
    d = find_driver((pid_t)pid);
    if (d == NULL) {
        printf("driver %ld не найден\n", pid);
        return;
    }
    snprintf(req, sizeof req, "TASK %u", seconds);
    if (request(d, req, reply, sizeof reply) != 0)
        printf("driver %ld завершился\n", pid);
    else
        printf("driver %ld: %s\n", pid, reply);
}

static void cmd_status(char *pid_text)
{
    char reply[TAXI_LINE_MAX];
    char *end;
    long pid = pid_text ? strtol(pid_text, &end, 10) : 0;
    Driver *d;

    if (pid_text == NULL || *end != '\0' || pid <= 0) {
        puts("использование: get_status <pid>");
        return;
    }
    d = find_driver((pid_t)pid);
    if (d == NULL) {
        printf("driver %ld не найден\n", pid);
        return;
    }
    if (request(d, "STATUS", reply, sizeof reply) != 0)
        printf("driver %ld завершился\n", pid);
    else
        printf("driver %ld: %s\n", pid, reply);
}

static void cmd_drivers(void)
{
    char reply[TAXI_LINE_MAX];
    int shown = 0;

    for (size_t i = 0; i < driver_count; i++) {
        if (drivers[i].fd < 0)
            continue;
        if (request(&drivers[i], "STATUS", reply, sizeof reply) == 0) {
            printf("pid %d: %s\n", (int)drivers[i].pid, reply);
            shown++;
        }
    }
    if (shown == 0)
        puts("драйверов нет");
}

static void print_help(void)
{
    puts("create_driver | send_task <pid> <секунды> | get_status <pid> | get_drivers | help | exit");
}

/* Возвращает 1, если нужно выйти. */
static int run_command(char *line)
{
    char *save = NULL;
    char *cmd = strtok_r(line, " \t", &save);
    char *a = strtok_r(NULL, " \t", &save);
    char *b = strtok_r(NULL, " \t", &save);
    char *c = strtok_r(NULL, " \t", &save);

    if (cmd == NULL)
        return 0;
    if (c != NULL || (strcmp(cmd, "send_task") != 0 && b != NULL)) {
        puts("лишние аргументы");
        return 0;
    }
    if (strcmp(cmd, "create_driver") == 0 && a == NULL)
        create_driver();
    else if (strcmp(cmd, "send_task") == 0)
        cmd_task(a, b);
    else if (strcmp(cmd, "get_status") == 0 && b == NULL)
        cmd_status(a);
    else if (strcmp(cmd, "get_drivers") == 0 && a == NULL)
        cmd_drivers();
    else if (strcmp(cmd, "help") == 0)
        print_help();
    else if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0)
        return 1;
    else
        puts("неизвестная команда (help — список)");
    return 0;
}

/* Драйвер закрыл сокет сам (убит/упал) — замечаем это через select. */
static void check_dead_drivers(fd_set *rd)
{
    for (size_t i = 0; i < driver_count; i++) {
        Driver *d = &drivers[i];
        char junk[TAXI_LINE_MAX];

        if (d->fd < 0 || !FD_ISSET(d->fd, rd))
            continue;
        if (lb_fill(&d->lb, d->fd) <= 0) {
            printf("\ndriver %d завершился\n", (int)d->pid);
            drop_driver(d);
        } else {
            while (lb_next(&d->lb, junk, sizeof junk))
                ;
        }
    }
}

int main(void)
{
    LineBuf input;
    int quit = 0;

    install_signals();
    lb_init(&input);
    puts("Такси: create_driver, send_task <pid> <сек>, get_status <pid>, get_drivers, exit");

    while (!quit && !stop_requested) {
        fd_set rd;
        int maxfd = STDIN_FILENO;
        char line[TAXI_LINE_MAX];

        printf("taxi> ");
        fflush(stdout);
        for (;;) {                       /* ждём ввод; драйверы тоже в select */
            FD_ZERO(&rd);
            FD_SET(STDIN_FILENO, &rd);
            for (size_t i = 0; i < driver_count; i++) {
                if (drivers[i].fd >= 0) {
                    FD_SET(drivers[i].fd, &rd);
                    if (drivers[i].fd > maxfd)
                        maxfd = drivers[i].fd;
                }
            }
            if (select(maxfd + 1, &rd, NULL, NULL, NULL) < 0) {
                if (errno == EINTR && !stop_requested)
                    continue;
                quit = 1;
                break;
            }
            check_dead_drivers(&rd);
            if (FD_ISSET(STDIN_FILENO, &rd))
                break;
        }
        if (quit)
            break;
        if (lb_fill(&input, STDIN_FILENO) <= 0) {   /* Ctrl+D */
            quit = 1;
            break;
        }
        while (!quit && lb_next(&input, line, sizeof line))
            quit = run_command(line);
    }

    puts(stop_requested ? "\nполучен сигнал, завершаю" : "завершаю");
    for (size_t i = 0; i < driver_count; i++)
        if (drivers[i].fd >= 0)
            drop_driver(&drivers[i]);     /* close -> EOF -> driver выходит -> waitpid */
    free(drivers);
    return 0;
}
