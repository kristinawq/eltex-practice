#ifndef CLIENT_TABLE_H
#define CLIENT_TABLE_H

#include <stddef.h>
#include <stdint.h>

#define CT_INITIAL_BUCKETS  16
#define CT_MAX_CLIENTS      100000

/* Узел цепочки: один клиент (ip:port) и его счётчик сообщений. */
typedef struct CtEntry {
    uint32_t ip;                 /* сетевой порядок байт */
    uint16_t port;               /* порядок хоста */
    unsigned long counter;
    struct CtEntry *next;        /* следующий узел в той же корзине */
} CtEntry;

/* Хеш-таблица с цепочками. buckets — массив из nbuckets указателей на списки. */
typedef struct {
    CtEntry **buckets;
    size_t nbuckets;             /* всегда степень двойки */
    size_t count;
} ClientTable;

int ct_init(ClientTable *t);
void ct_free(ClientTable *t);

/* Увеличивает счётчик клиента (создаёт запись при первом сообщении), возвращает новое
   значение через number. -1: ENOMEM или ENOSPC (достигнут CT_MAX_CLIENTS). */
int ct_next_number(ClientTable *t, uint32_t ip, uint16_t port, unsigned long *number);

/* Удаляет клиента. 1 — был, 0 — не было. */
int ct_remove(ClientTable *t, uint32_t ip, uint16_t port);

/* Текущее значение счётчика, 0 если клиента нет. */
unsigned long ct_peek(const ClientTable *t, uint32_t ip, uint16_t port);
size_t ct_count(const ClientTable *t);

#endif
