#include "echo_proto.h"
#include "rawudp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

/* sigaction без SA_RESTART: блокирующий poll() прерывается и мы видим флаг. */
static int install_signals(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGINT, &sa, NULL) < 0 || sigaction(SIGTERM, &sa, NULL) < 0 ||
        sigaction(SIGHUP, &sa, NULL) < 0)
        return -1;
    return 0;
}

static int parse_port(const char *text, unsigned short *port)
{
    char *end;
    unsigned long value;

    if (text == NULL || *text < '0' || *text > '9')
        return -1;
    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || value < 1 || value > 65535)
        return -1;
    *port = (unsigned short)value;
    return 0;
}

static int is_unicast(uint32_t ip_net)
{
    uint32_t ip = ntohl(ip_net);

    return ip != 0 && ip != 0xFFFFFFFFu && (ip >> 28) != 0xE;   /* не 0.0.0.0, не broadcast, не multicast */
}

static void show_text(const char *prefix, const unsigned char *data, size_t len)
{
    printf("%s\"", prefix);
    for (size_t i = 0; i < len; i++)
        putchar(data[i] >= 0x20 && data[i] != 0x7F ? data[i] : '.');
    printf("\"");
}

static void handle_packet(int fd, ClientTable *table, const RuPacket *in, unsigned short server_port)
{
    char reply[ECHO_REPLY_MAX];
    unsigned char packet[RU_MAX_PACKET];
    char client[INET_ADDRSTRLEN + 8];
    char ip_text[INET_ADDRSTRLEN];
    size_t reply_len = 0;
    EchoAction action;
    int packet_len;

    if (in->dst_port != server_port || in->src_port == 0 ||
        !is_unicast(in->src_ip) || !is_unicast(in->dst_ip))
        return;

    action = echo_process(table, in->src_ip, in->src_port, in->payload, in->payload_len,
                          reply, sizeof reply, &reply_len);
    inet_ntop(AF_INET, &in->src_ip, ip_text, sizeof ip_text);
    snprintf(client, sizeof client, "%s:%u", ip_text, in->src_port);

    switch (action) {
    case ECHO_REPLY:
        printf("[сервер] %s: ", client);
        show_text("", in->payload, in->payload_len);
        show_text(" -> ", (const unsigned char *)reply, reply_len);
        printf("\n");
        break;
    case ECHO_CLOSED_ACK:
        printf("[сервер] %s закрыл соединение, счётчик сброшен (клиентов: %zu)\n",
               client, ct_count(table));
        break;
    case ECHO_IGNORE:
        return;
    case ECHO_ERROR:
        fprintf(stderr, "[сервер] не удалось обработать пакет от %s: %s\n", client, strerror(errno));
        return;
    }
    fflush(stdout);

    /* Ответ: адреса и порты меняются местами. Источник — тот адрес, на который писал клиент. */
    packet_len = ru_build_packet(packet, sizeof packet, in->dst_ip, in->src_ip,
                                 in->dst_port, in->src_port, reply, reply_len);
    if (packet_len < 0 || ru_send(fd, packet, (size_t)packet_len, in->src_ip) < 0)
        fprintf(stderr, "[сервер] не удалось отправить ответ %s: %s\n", client, strerror(errno));
}

int main(int argc, char *argv[])
{
    static unsigned char buffer[RU_RECV_BUFFER];
    unsigned short port = ECHO_DEFAULT_PORT;
    ClientTable table;
    int raw_fd, reserve_fd;
    unsigned long handled = 0;

    if (argc > 2 || (argc == 2 && parse_port(argv[1], &port) < 0)) {
        fprintf(stderr, "Использование: %s [порт]\n", argv[0]);
        return 1;
    }
    if (install_signals() < 0) {
        perror("sigaction");
        return 1;
    }
    if (ct_init(&table) < 0) {
        perror("Не удалось создать таблицу клиентов");
        return 1;
    }
    raw_fd = ru_open_socket();
    if (raw_fd < 0) {
        fprintf(stderr, "Не удалось открыть сырой сокет (%s). Нужны права root: sudo %s\n",
                strerror(errno), argv[0]);
        ct_free(&table);
        return 1;
    }
    reserve_fd = ru_bind_port(port);
    if (reserve_fd < 0) {
        fprintf(stderr, "Порт %u занят или недоступен: %s\n", port, strerror(errno));
        close(raw_fd);
        ct_free(&table);
        return 1;
    }
    printf("[сервер] слушаю UDP-порт %u (сырой сокет). Остановка: Ctrl+C\n", port);
    fflush(stdout);

    while (!stop_requested) {
        struct pollfd pfd = { .fd = raw_fd, .events = POLLIN };
        RuPacket in;
        ssize_t got;

        if (poll(&pfd, 1, -1) < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        got = recv(raw_fd, buffer, sizeof buffer, 0);
        if (got < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            perror("recv");
            break;
        }
        if (ru_parse_packet(buffer, (size_t)got, &in, 1) != RU_PARSE_OK)
            continue;
        if (in.dst_port == port)
            handled++;
        handle_packet(raw_fd, &table, &in, port);
    }

    printf("\n[сервер] остановка: принято пакетов на порт %u: %lu, активных клиентов: %zu\n",
           port, handled, ct_count(&table));
    close(reserve_fd);
    close(raw_fd);
    ct_free(&table);
    return 0;
}
