#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

#define TASK_MIN 1
#define TASK_MAX 86400

enum msg_type {
    MSG_NONE = 0,
    REQ_TASK,
    REQ_STATUS,
    REQ_STOP,
    RESP_ACCEPTED,
    RESP_BUSY,
    RESP_AVAILABLE
};

struct message {
    int32_t type;
    int32_t value;
};

#endif
