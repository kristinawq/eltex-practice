#ifndef TAXI_PROTO_H
#define TAXI_PROTO_H

#include <stddef.h>

#define TAXI_MAX_TASK_SECONDS 86400u
#define TAXI_LINE_MAX 256


typedef enum { TAXI_CMD_TASK, TAXI_CMD_STATUS } TaxiCmdType;

typedef struct {
    TaxiCmdType type;
    unsigned seconds;        
} TaxiCmd;

int taxi_parse_seconds(const char *text, unsigned *out);

int taxi_parse_request(const char *line, TaxiCmd *cmd);

typedef struct {
    int busy;
    long long deadline_ms;   
} DriverState;

void driver_init(DriverState *d);

int driver_handle(DriverState *d, const TaxiCmd *cmd, long long now_ms,
                  char *reply, size_t reply_size, unsigned *start_timer);

void driver_finish(DriverState *d);

long long taxi_now_ms(void);

typedef struct {
    char data[TAXI_LINE_MAX * 2];
    size_t len;
} LineBuf;

void lb_init(LineBuf *lb);

long lb_fill(LineBuf *lb, int fd);

int lb_next(LineBuf *lb, char *line, size_t size);

int taxi_write_all(int fd, const char *data, size_t len);

int driver_run(int fd);

#endif
