#ifndef COMMANDS_H
#define COMMANDS_H

#include <sys/types.h>

#define COMMAND_LINE_MAX 256

enum command_kind {
    CMD_EMPTY,
    CMD_CREATE,
    CMD_SEND_TASK,
    CMD_GET_STATUS,
    CMD_GET_DRIVERS,
    CMD_HELP,
    CMD_EXIT,
    CMD_INVALID
};

struct command {
    enum command_kind kind;
    pid_t             pid;
    int               timer;
};

void command_parse(const char *line, struct command *cmd);

#endif
