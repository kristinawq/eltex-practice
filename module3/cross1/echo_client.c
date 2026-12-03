#include "echo_proto.h"
#include "rawudp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CLOSE_ATTEMPTS    3
#define CLOSE_WAIT_MS     700

static volatile sig_atomic_t stop_requested;

typedef struct {
    int raw_fd;
    uint32_t local_ip;
    unsigned short local_port;
    uint32_t server_ip;
    unsigned short server_port;
} Client;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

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

static int parse_port(const char *text, unsigned short *port, int allow_zero)
{
    char *end;
    unsigned long value;

    if (text == NULL || *text < '0' || *text > '9')
        return -1;
    errno = 0;
    value = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || value > 65535 || (value == 0 && !allow_zero))
        return -1;
    *port = (unsigned short)value;
    return 0;
}

static void show_payload(const char *prefix, const unsigned char *data, size_t len)
{
    printf("%s", prefix);
    for (size_t i = 0; i < len; i++)
        putchar(data[i] >= 0x20 && data[i] != 0x7F ? data[i] : '.');
    printf("\n");
    fflush(stdout);
}

static int send_payload(const Client *c, const void *payload, size_t len)
{
    unsigned char packet[RU_MAX_PACKET];
    int total = ru_build_packet(packet, sizeof packet, c->local_ip, c->server_ip,
                                c->local_port, c->server_port, payload, len);

    if (total < 0)
        return -1;
    return ru_send(c->raw_fd, packet, (size_t)total, c->server_ip);
}

/* Читает один пакет с сырого сокета. Возвращает 1 и заполняет pkt, если пакет — ответ
   сервера именно нам; 0 — чужой пакет (в том числе наш же запрос, который видит сырой сокет);
   -1 — ошибка. */
static int receive_reply(const Client *c, unsigned char *buffer, size_t size, RuPacket *pkt)
{
    ssize_t got = recv(c->raw_fd, buffer, size, 0);

    if (got < 0)
        return (errno == EINTR || errno == EAGAIN) ? 0 : -1;
    if (ru_parse_packet(buffer, (size_t)got, pkt, 1) != RU_PARSE_OK)
        return 0;
    if (pkt->src_ip != c->server_ip || pkt->src_port != c->server_port ||
        pkt->dst_ip != c->local_ip || pkt->dst_port != c->local_port)
        return 0;
    return 1;
}

static long elapsed_ms(const struct timespec *since)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - since->tv_sec) * 1000 + (now.tv_nsec - since->tv_nsec) / 1000000;
}

/* Штатное закрытие: отправляем CLOSE и ждём подтверждения. UDP ненадёжен, поэтому
   до 3 попыток; даже без подтверждения клиент завершается. */
static void close_session(const Client *c, unsigned char *buffer, size_t size)
{
    for (int attempt = 1; attempt <= CLOSE_ATTEMPTS; attempt++) {
        struct timespec started;

        if (send_payload(c, ECHO_CLOSE_MSG, sizeof ECHO_CLOSE_MSG - 1) < 0) {
            perror("Не удалось отправить сообщение о закрытии");
            return;
        }
        clock_gettime(CLOCK_MONOTONIC, &started);
        for (;;) {
            struct pollfd pfd = { .fd = c->raw_fd, .events = POLLIN };
            long left = CLOSE_WAIT_MS - elapsed_ms(&started);
            RuPacket reply;
            int rc;

            if (left <= 0)
                break;
            rc = poll(&pfd, 1, (int)left);
            if (rc < 0 && errno != EINTR)
                return;
            if (rc <= 0)
                continue;
            rc = receive_reply(c, buffer, size, &reply);
            if (rc < 0)
                return;
            if (rc == 1) {
                if (echo_is_closed_ack(reply.payload, reply.payload_len)) {
                    printf("Соединение закрыто, сервер сбросил счётчик.\n");
                    return;
                }
                show_payload("сервер: ", reply.payload, reply.payload_len);
            }
        }
    }
    printf("Сервер не подтвердил закрытие (возможно, недоступен).\n");
}

static int handle_keyboard(const Client *c)
{
    char line[ECHO_TEXT_MAX + 4];
    size_t len;

    if (fgets(line, sizeof line, stdin) == NULL)
        return 0;                                    /* Ctrl+D */
    line[strcspn(line, "\n")] = '\0';
    len = strlen(line);
    if (strcmp(line, "exit") == 0)
        return 0;
    if (len == 0)
        return 1;
    if (!echo_valid_text((const unsigned char *)line, len)) {
        fprintf(stderr, "Сообщение должно быть от 1 до %d символов без управляющих\n", ECHO_TEXT_MAX);
        return 1;
    }
    if (send_payload(c, line, len) < 0) {
        perror("Не удалось отправить сообщение");
        return 0;
    }
    return 1;
}

int main(int argc, char *argv[])
{
    static unsigned char buffer[RU_RECV_BUFFER];
    Client c = { .server_port = ECHO_DEFAULT_PORT };
    const char *server_text = "127.0.0.1";
    unsigned short wanted_port = 0;
    int reserve_fd, running = 1;
    char local_text[INET_ADDRSTRLEN];

    if (argc > 4) {
        fprintf(stderr, "Использование: %s [адрес сервера] [порт сервера] [свой порт]\n", argv[0]);
        return 1;
    }
    if (argc >= 2)
        server_text = argv[1];
    if (inet_pton(AF_INET, server_text, &c.server_ip) != 1) {
        fprintf(stderr, "Некорректный IPv4-адрес сервера: %s\n", server_text);
        return 1;
    }
    if ((argc >= 3 && parse_port(argv[2], &c.server_port, 0) < 0) ||
        (argc == 4 && parse_port(argv[3], &wanted_port, 0) < 0)) {
        fprintf(stderr, "Некорректный порт\n");
        return 1;
    }
    if (install_signals() < 0) {
        perror("sigaction");
        return 1;
    }
    setvbuf(stdin, NULL, _IONBF, 0);

    c.raw_fd = ru_open_socket();
    if (c.raw_fd < 0) {
        fprintf(stderr, "Не удалось открыть сырой сокет (%s). Нужны права root: sudo %s\n",
                strerror(errno), argv[0]);
        return 1;
    }
    reserve_fd = ru_connect_port(c.server_ip, c.server_port, wanted_port, &c.local_ip, &c.local_port);
    if (reserve_fd < 0) {
        fprintf(stderr, "Не удалось выбрать адрес и порт отправителя: %s\n", strerror(errno));
        close(c.raw_fd);
        return 1;
    }
    inet_ntop(AF_INET, &c.local_ip, local_text, sizeof local_text);
    printf("Клиент %s:%u -> сервер %s:%u. Введите текст, для выхода: exit, Ctrl+D или Ctrl+C.\n",
           local_text, c.local_port, server_text, c.server_port);
    fflush(stdout);

    while (running && !stop_requested) {
        struct pollfd fds[2] = {
            { .fd = STDIN_FILENO, .events = POLLIN },
            { .fd = c.raw_fd,     .events = POLLIN }
        };
        RuPacket reply;

        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        if (fds[1].revents & POLLIN) {
            int rc = receive_reply(&c, buffer, sizeof buffer, &reply);

            if (rc < 0) {
                perror("recv");
                break;
            }
            if (rc == 1)
                show_payload("сервер: ", reply.payload, reply.payload_len);
        }
        if (running && (fds[0].revents & (POLLIN | POLLHUP)))
            running = handle_keyboard(&c);
    }

    close_session(&c, buffer, sizeof buffer);
    close(reserve_fd);
    close(c.raw_fd);
    return 0;
}
