#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "commands.h"
#include "protocol.h"
#include "registry.h"
#include "signals.h"
#include "taxi.h"

static void print_help(void)
{
    printf("Команды:\n"
           "  create_driver\n"
           "  send_task <pid> <task_timer>   (%d..%d секунд)\n"
           "  get_status <pid>\n"
           "  get_drivers\n"
           "  help\n"
           "  exit\n", TASK_MIN, TASK_MAX);
}

static const char *failure_text(enum taxi_status st)
{
    switch (st) {
    case TAXI_NO_DRIVER: return "Нет такого driver";
    case TAXI_GONE:      return "Driver завершился и удалён из списка";
    case TAXI_TIMEOUT:   return "Driver не ответил вовремя";
    default:             return "Внутренняя ошибка";
    }
}

static void print_state(const struct taxi_reply *r)
{
    if (r->state == TAXI_BUSY)
        printf("Busy %d\n", r->remaining);
    else
        printf("Available\n");
}

static void do_create(struct registry *reg)
{
    pid_t pid;

    if (taxi_create(reg, &pid) == TAXI_OK)
        printf("Driver создан, pid: %d\n", (int)pid);
    else
        perror("create_driver");
}

static void do_send_task(struct registry *reg, const struct command *cmd)
{
    struct taxi_reply r;
    enum taxi_status st = taxi_send_task(reg, cmd->pid, cmd->timer, &r);

    if (st != TAXI_OK)
        printf("Ошибка: %s\n", failure_text(st));
    else if (r.accepted)
        printf("Задача принята: driver %d занят на %d с\n",
               (int)cmd->pid, cmd->timer);
    else
        printf("Error: Busy %d\n", r.remaining);
}

static void do_get_status(struct registry *reg, const struct command *cmd)
{
    struct taxi_reply r;
    enum taxi_status st = taxi_get_status(reg, cmd->pid, &r);

    if (st != TAXI_OK)
        printf("Ошибка: %s\n", failure_text(st));
    else
        print_state(&r);
}

static void do_get_drivers(struct registry *reg)
{
    pid_t pids[1024];
    size_t count = 0;

    for (struct driver_node *cur = reg->head;
         cur != NULL && count < sizeof(pids) / sizeof(pids[0]);
         cur = cur->next)
        pids[count++] = cur->pid;

    if (count == 0) {
        printf("Drivers нет\n");
        return;
    }

    for (size_t i = 0; i < count; i++) {
        struct taxi_reply r;
        enum taxi_status st = taxi_get_status(reg, pids[i], &r);

        printf("%d: ", (int)pids[i]);
        if (st == TAXI_OK)
            print_state(&r);
        else
            printf("%s\n", failure_text(st));
    }
}

int main(void)
{
    struct registry reg;
    char line[COMMAND_LINE_MAX + 2];
    int status = EXIT_SUCCESS;

    if (signals_install() < 0) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    registry_init(&reg);
    printf("Опорный пункт такси. Команда help покажет список.\n");

    while (!signals_received()) {
        printf("> ");
        fflush(stdout);

        if (fgets(line, sizeof(line), stdin) == NULL)
            break;

        struct command cmd;
        command_parse(line, &cmd);

        if (cmd.kind == CMD_EXIT)
            break;

        switch (cmd.kind) {
        case CMD_CREATE:      do_create(&reg); break;
        case CMD_SEND_TASK:   do_send_task(&reg, &cmd); break;
        case CMD_GET_STATUS:  do_get_status(&reg, &cmd); break;
        case CMD_GET_DRIVERS: do_get_drivers(&reg); break;
        case CMD_HELP:        print_help(); break;
        case CMD_INVALID:     printf("Неверная команда. help - список команд\n"); break;
        default:              break;
        }
    }

    printf("\nЗавершение работы, останавливаю drivers: %zu\n", reg.size);
    taxi_shutdown(&reg);
    return status;
}
