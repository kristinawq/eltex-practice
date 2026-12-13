#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "commands.h"
#include "protocol.h"

#define DELIMS " \t\r\n"
#define TOKENS_MAX 3

static int parse_number(const char *text, long *out)
{
    char *end = NULL;

    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0')
        return -1;

    *out = value;
    return 0;
}

static int parse_pid(const char *text, pid_t *pid)
{
    long value;

    if (parse_number(text, &value) < 0 || value < 1 || value > INT_MAX)
        return -1;

    *pid = (pid_t)value;
    return 0;
}

void command_parse(const char *line, struct command *cmd)
{
    char buf[COMMAND_LINE_MAX];
    char *tok[TOKENS_MAX];
    char *save = NULL;
    int n = 0;

    cmd->kind = CMD_INVALID;
    cmd->pid = 0;
    cmd->timer = 0;

    if (strlen(line) >= sizeof(buf))
        return;
    strcpy(buf, line);

    for (char *t = strtok_r(buf, DELIMS, &save); t != NULL;
         t = strtok_r(NULL, DELIMS, &save)) {
        if (n == TOKENS_MAX)
            return;
        tok[n++] = t;
    }

    if (n == 0) {
        cmd->kind = CMD_EMPTY;
        return;
    }

    if (strcmp(tok[0], "create_driver") == 0 && n == 1) {
        cmd->kind = CMD_CREATE;
    } else if (strcmp(tok[0], "get_drivers") == 0 && n == 1) {
        cmd->kind = CMD_GET_DRIVERS;
    } else if (strcmp(tok[0], "help") == 0 && n == 1) {
        cmd->kind = CMD_HELP;
    } else if (strcmp(tok[0], "exit") == 0 && n == 1) {
        cmd->kind = CMD_EXIT;
    } else if (strcmp(tok[0], "get_status") == 0 && n == 2) {
        if (parse_pid(tok[1], &cmd->pid) == 0)
            cmd->kind = CMD_GET_STATUS;
    } else if (strcmp(tok[0], "send_task") == 0 && n == 3) {
        long timer;

        if (parse_pid(tok[1], &cmd->pid) == 0 &&
            parse_number(tok[2], &timer) == 0 &&
            timer >= TASK_MIN && timer <= TASK_MAX) {
            cmd->timer = (int)timer;
            cmd->kind = CMD_SEND_TASK;
        }
    }
}
