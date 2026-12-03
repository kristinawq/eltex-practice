#ifndef TAXI_PROTO_H
#define TAXI_PROTO_H

#include <stddef.h>

#define TAXI_MAX_TASK_SECONDS 86400u
#define TAXI_LINE_MAX 256

/* ---------- запросы CLI -> driver (одна строка текста) ---------- */

typedef enum { TAXI_CMD_TASK, TAXI_CMD_STATUS } TaxiCmdType;

typedef struct {
    TaxiCmdType type;
    unsigned seconds;           /* только для TAXI_CMD_TASK */
} TaxiCmd;

/* "5" -> 5; только цифры, диапазон 1..TAXI_MAX_TASK_SECONDS. 0 = успех, -1 = ошибка. */
int taxi_parse_seconds(const char *text, unsigned *out);

/* Разбирает строку "TASK <сек>" или "STATUS" (без '\n'). 0 = успех, -1 = ошибка. */
int taxi_parse_request(const char *line, TaxiCmd *cmd);

/* ---------- состояние driver ---------- */

typedef struct {
    int busy;
    long long deadline_ms;      /* момент окончания задачи (CLOCK_MONOTONIC) */
} DriverState;

void driver_init(DriverState *d);

/* Обрабатывает команду. Пишет ответ (без '\n') в reply.
   *start_timer = число секунд, если нужно взвести таймер, иначе 0. Возвращает 0 или -1. */
int driver_handle(DriverState *d, const TaxiCmd *cmd, long long now_ms,
                  char *reply, size_t reply_size, unsigned *start_timer);

/* Таймер сработал: задача закончилась. */
void driver_finish(DriverState *d);

long long taxi_now_ms(void);

/* ---------- буфер строк для потоковых сокетов ---------- */

typedef struct {
    char data[TAXI_LINE_MAX * 2];
    size_t len;
} LineBuf;

void lb_init(LineBuf *lb);

/* Один read() из fd в буфер. >0 байт, 0 = EOF, -1 = ошибка (errno). */
long lb_fill(LineBuf *lb, int fd);

/* Достаёт следующую полную строку (без '\n' и '\r') в line. 1 = есть, 0 = нет. */
int lb_next(LineBuf *lb, char *line, size_t size);

/* write() до конца. 0 или -1. */
int taxi_write_all(int fd, const char *data, size_t len);

/* ---------- процесс driver ---------- */

/* Главный цикл driver: select по сокету CLI и timerfd. Возвращает код выхода. */
int driver_run(int fd);

#endif
