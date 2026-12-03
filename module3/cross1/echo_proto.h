#ifndef ECHO_PROTO_H
#define ECHO_PROTO_H

#include "client_table.h"

#include <stddef.h>
#include <stdint.h>

#define ECHO_DEFAULT_PORT  7000
#define ECHO_TEXT_MAX      1000
#define ECHO_REPLY_MAX     (ECHO_TEXT_MAX + 32)

/* Служебные сообщения начинаются с байта 0x04 (EOT), которого нет в обычном тексте. */
#define ECHO_CLOSE_MSG     "\x04" "CLOSE"
#define ECHO_CLOSED_MSG    "\x04" "CLOSED"

typedef enum {
    ECHO_IGNORE,       /* мусор: ничего не отвечаем и не считаем */
    ECHO_REPLY,        /* ответить эхом с номером */
    ECHO_CLOSED_ACK,   /* клиент закрылся, подтверждаем */
    ECHO_ERROR         /* внутренняя ошибка (память, переполнение таблицы) */
} EchoAction;

int echo_valid_text(const unsigned char *text, size_t len);
int echo_is_close(const unsigned char *payload, size_t len);
int echo_is_closed_ack(const unsigned char *payload, size_t len);

/* Обработка одного сообщения от клиента ip:port. Заполняет reply/reply_len. */
EchoAction echo_process(ClientTable *table, uint32_t ip, uint16_t port,
                        const unsigned char *payload, size_t len,
                        char *reply, size_t reply_size, size_t *reply_len);

#endif
