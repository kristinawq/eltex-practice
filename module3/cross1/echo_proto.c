#include "echo_proto.h"

#include <stdio.h>
#include <string.h>

int echo_valid_text(const unsigned char *text, size_t len)
{
    if (text == NULL || len == 0 || len > ECHO_TEXT_MAX)
        return 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] < 0x20 || text[i] == 0x7F)
            return 0;
    }
    return 1;
}

static int equals(const unsigned char *payload, size_t len, const char *literal)
{
    return payload != NULL && len == strlen(literal) && memcmp(payload, literal, len) == 0;
}

int echo_is_close(const unsigned char *payload, size_t len)
{
    return equals(payload, len, ECHO_CLOSE_MSG);
}

int echo_is_closed_ack(const unsigned char *payload, size_t len)
{
    return equals(payload, len, ECHO_CLOSED_MSG);
}

EchoAction echo_process(ClientTable *table, uint32_t ip, uint16_t port,
                        const unsigned char *payload, size_t len,
                        char *reply, size_t reply_size, size_t *reply_len)
{
    unsigned long number;
    int written;

    if (table == NULL || reply == NULL || reply_len == NULL)
        return ECHO_ERROR;
    *reply_len = 0;

    if (echo_is_close(payload, len)) {
        ct_remove(table, ip, port);              /* повторное закрытие безопасно */
        if (reply_size < sizeof ECHO_CLOSED_MSG - 1)
            return ECHO_ERROR;
        memcpy(reply, ECHO_CLOSED_MSG, sizeof ECHO_CLOSED_MSG - 1);
        *reply_len = sizeof ECHO_CLOSED_MSG - 1;
        return ECHO_CLOSED_ACK;
    }
    if (!echo_valid_text(payload, len))
        return ECHO_IGNORE;
    if (reply_size < len + 24)                   /* пробел + число до 20 цифр + запас */
        return ECHO_ERROR;
    if (ct_next_number(table, ip, port, &number) < 0)
        return ECHO_ERROR;

    memcpy(reply, payload, len);
    written = snprintf(reply + len, reply_size - len, " %lu", number);
    if (written < 0 || (size_t)written >= reply_size - len)
        return ECHO_ERROR;
    *reply_len = len + (size_t)written;
    return ECHO_REPLY;
}
