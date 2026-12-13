#ifndef TAXI_H
#define TAXI_H

#include <sys/types.h>

#include "registry.h"

#define REPLY_TIMEOUT_MS 3000

enum taxi_status {
    TAXI_OK,
    TAXI_NO_DRIVER,
    TAXI_GONE,
    TAXI_TIMEOUT,
    TAXI_ERROR
};

enum taxi_state {
    TAXI_AVAILABLE,
    TAXI_BUSY
};

struct taxi_reply {
    enum taxi_state state;
    int             remaining;
    int             accepted;
};

enum taxi_status taxi_create(struct registry *reg, pid_t *pid);
enum taxi_status taxi_send_task(struct registry *reg, pid_t pid, int seconds,
                                struct taxi_reply *reply);
enum taxi_status taxi_get_status(struct registry *reg, pid_t pid,
                                 struct taxi_reply *reply);
void taxi_shutdown(struct registry *reg);

#endif
