#ifndef DRIVER_H
#define DRIVER_H

#include <stdint.h>

#include "protocol.h"

struct driver_state {
    int     busy;
    int64_t busy_until;
};

enum driver_action {
    DRIVER_CONTINUE,
    DRIVER_STOP
};

void driver_init(struct driver_state *st);
int64_t driver_now_ms(void);
void driver_refresh(struct driver_state *st, int64_t now);
int driver_timeout_ms(const struct driver_state *st, int64_t now);
int driver_remaining_sec(const struct driver_state *st, int64_t now);
enum driver_action driver_handle(struct driver_state *st,
                                 const struct message *req, int64_t now,
                                 struct message *resp);
int driver_run(int fd);

#endif
