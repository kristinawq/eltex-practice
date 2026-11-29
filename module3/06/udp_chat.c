#include "udp_chat.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

static const char *const TYPE_NAMES[] = { "JOIN", "MSG", "LEAVE" };
#define TYPE_COUNT ((int)(sizeof TYPE_NAMES / sizeof TYPE_NAMES[0]))
#define SEPARATOR '|'

static int valid_name(const char *name)
{
    size_t len;

    if (name == NULL)
        return 0;
    len = strlen(name);
    if (len == 0 || len >= UDP_CHAT_NAME_SIZE)
        return 0;
    return strpbrk(name, "|\r\n") == NULL;
}

static int fail(int err)
{
    errno = err;
    return -1;
}

int udp_chat_encode(const UdpChatMsg *msg, char *buf, size_t size)
{
    int len;

    if (msg == NULL || buf == NULL || msg->type < 0 || msg->type >= TYPE_COUNT)
        return fail(EINVAL);
    len = snprintf(buf, size, "%s%c%u%c%s%c%s", TYPE_NAMES[msg->type], SEPARATOR,
                   (unsigned)msg->id, SEPARATOR, msg->name, SEPARATOR, msg->text);
    if (len < 0 || (size_t)len >= size)
        return fail(EMSGSIZE);
    return len;
}

int udp_chat_decode(const char *buf, UdpChatMsg *msg)
{
    char *end;
    const char *id_part, *name_part, *text_part, *sep;
    size_t name_len, text_len;
    int type;

    if (buf == NULL || msg == NULL)
        return fail(EINVAL);

    sep = strchr(buf, SEPARATOR);
    if (sep == NULL)
        return fail(EPROTO);
    for (type = 0; type < TYPE_COUNT; type++) {
        if (strlen(TYPE_NAMES[type]) == (size_t)(sep - buf) &&
            strncmp(buf, TYPE_NAMES[type], sep - buf) == 0)
            break;
    }
    if (type == TYPE_COUNT)
        return fail(EPROTO);

    id_part = sep + 1;
    if (*id_part < '0' || *id_part > '9')
        return fail(EPROTO);
    errno = 0;
    unsigned long id = strtoul(id_part, &end, 10);
    if (errno != 0 || *end != SEPARATOR || id > UINT32_MAX)
        return fail(EPROTO);

    name_part = end + 1;
    sep = strchr(name_part, SEPARATOR);
    if (sep == NULL)
        return fail(EPROTO);
    name_len = (size_t)(sep - name_part);
    if (name_len == 0 || name_len >= UDP_CHAT_NAME_SIZE)
        return fail(EPROTO);

    text_part = sep + 1;
    text_len = strlen(text_part);
    if (text_len >= UDP_CHAT_TEXT_SIZE)
        return fail(EPROTO);

    msg->type = (UdpChatType)type;
    msg->id = (uint32_t)id;
    memcpy(msg->name, name_part, name_len);
    msg->name[name_len] = '\0';
    memcpy(msg->text, text_part, text_len + 1);
    return 0;
}

static int enable_option(int fd, int option)
{
    int on = 1;

    return setsockopt(fd, SOL_SOCKET, option, &on, sizeof on);
}

int udp_chat_open(UdpChat *chat, const char *name, unsigned short port, const char *addr)
{
    struct sockaddr_in local = { .sin_family = AF_INET, .sin_port = htons(port) };

    if (chat == NULL || addr == NULL || port == 0 || !valid_name(name))
        return fail(EINVAL);

    memset(chat, 0, sizeof *chat);
    chat->fd = -1;
    chat->dest.sin_family = AF_INET;
    chat->dest.sin_port = htons(port);
    if (inet_pton(AF_INET, addr, &chat->dest.sin_addr) != 1)
        return fail(EINVAL);
    local.sin_addr.s_addr = htonl(INADDR_ANY);

    if (getrandom(&chat->id, sizeof chat->id, 0) != (ssize_t)sizeof chat->id)
        return -1;
    strcpy(chat->name, name);

    chat->fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (chat->fd < 0)
        return -1;
    if (enable_option(chat->fd, SO_BROADCAST) < 0 ||
        enable_option(chat->fd, SO_REUSEADDR) < 0 ||
        bind(chat->fd, (struct sockaddr *)&local, sizeof local) < 0) {
        int saved = errno;

        close(chat->fd);
        chat->fd = -1;
        return fail(saved);
    }
    return 0;
}

int udp_chat_send(const UdpChat *chat, UdpChatType type, const char *text)
{
    UdpChatMsg msg = { .type = type, .id = 0 };
    char datagram[UDP_CHAT_DATAGRAM_SIZE];
    int len;

    if (chat == NULL || chat->fd < 0 || text == NULL || strlen(text) >= UDP_CHAT_TEXT_SIZE)
        return fail(EINVAL);

    msg.id = chat->id;
    strcpy(msg.name, chat->name);
    strcpy(msg.text, text);
    len = udp_chat_encode(&msg, datagram, sizeof datagram);
    if (len < 0)
        return -1;
    if (sendto(chat->fd, datagram, (size_t)len, 0,
               (const struct sockaddr *)&chat->dest, sizeof chat->dest) != len)
        return -1;
    return 0;
}

int udp_chat_receive(const UdpChat *chat, UdpChatMsg *msg, int timeout_ms)
{
    struct pollfd pfd;
    char datagram[UDP_CHAT_DATAGRAM_SIZE + 1];
    ssize_t len;
    int ready;

    if (chat == NULL || chat->fd < 0 || msg == NULL)
        return fail(EINVAL);

    pfd.fd = chat->fd;
    pfd.events = POLLIN;
    ready = poll(&pfd, 1, timeout_ms);
    if (ready <= 0)
        return ready;

    len = recvfrom(chat->fd, datagram, UDP_CHAT_DATAGRAM_SIZE, 0, NULL, NULL);
    if (len < 0)
        return -1;
    datagram[len] = '\0';

    if (udp_chat_decode(datagram, msg) < 0 || msg->id == chat->id)
        return 0;
    return 1;
}

int udp_chat_fd(const UdpChat *chat)
{
    return chat != NULL ? chat->fd : -1;
}

void udp_chat_close(UdpChat *chat)
{
    if (chat == NULL || chat->fd < 0)
        return;
    close(chat->fd);
    chat->fd = -1;
}
