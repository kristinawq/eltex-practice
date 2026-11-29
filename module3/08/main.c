#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "udp_chat.h"

static volatile sig_atomic_t sigint_received;

static void on_sigint(int sig)
{
    (void)sig;
    sigint_received = 1;
}

static int install_sigint(void)
{
    struct sigaction sa;

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;
    sigemptyset(&sa.sa_mask);
    return sigaction(SIGINT, &sa, NULL);
}

static int parse_port(const char *text, unsigned short *port)
{
    char *end;
    long value;

    errno = 0;
    value = strtol(text, &end, 10);
    if (errno != 0 || *end != '\0' || end == text || value < 1 || value > 65535)
        return -1;
    *port = (unsigned short)value;
    return 0;
}

static void show_message(const UdpChatMsg *msg)
{
    switch (msg->type) {
    case UDP_CHAT_JOIN:
        printf("* В сети появился новый участник: %s\n", msg->name);
        break;
    case UDP_CHAT_LEAVE:
        printf("* Участник %s не в сети\n", msg->name);
        break;
    case UDP_CHAT_MSG:
        printf("%s: %s\n", msg->name, msg->text);
        break;
    }
    fflush(stdout);
}

static int read_and_send(const UdpChat *chat)
{
    char line[UDP_CHAT_TEXT_SIZE];

    if (fgets(line, sizeof line, stdin) == NULL)
        return 0;
    line[strcspn(line, "\n")] = '\0';
    if (strcmp(line, "exit") == 0)
        return 0;
    if (line[0] == '\0')
        return 1;
    if (udp_chat_send(chat, UDP_CHAT_MSG, line) < 0) {
        perror("Не удалось отправить сообщение");
        return 0;
    }
    return 1;
}

static void run(const UdpChat *chat)
{
    struct pollfd fds[2] = {
        { .fd = STDIN_FILENO,       .events = POLLIN },
        { .fd = udp_chat_fd(chat),  .events = POLLIN }
    };
    UdpChatMsg msg;
    int running = 1;

    while (running && !sigint_received) {
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            return;
        }
        if (fds[1].revents & POLLIN) {
            int rc = udp_chat_receive(chat, &msg, 0);

            if (rc > 0)
                show_message(&msg);
            else if (rc < 0 && errno != EINTR)
                perror("Ошибка приёма");
        }
        if (fds[0].revents & (POLLIN | POLLHUP))
            running = read_and_send(chat);
    }
}

int main(int argc, char *argv[])
{
    UdpChat chat;
    unsigned short port = UDP_CHAT_DEFAULT_PORT;
    const char *addr = UDP_CHAT_DEFAULT_ADDR;

    if (argc < 2 || argc > 4) {
        fprintf(stderr, "Использование: %s <имя> [порт] [адрес рассылки]\n", argv[0]);
        return 1;
    }
    if (argc >= 3 && parse_port(argv[2], &port) < 0) {
        fprintf(stderr, "Некорректный порт: %s\n", argv[2]);
        return 1;
    }
    if (argc == 4)
        addr = argv[3];

    setvbuf(stdin, NULL, _IONBF, 0);
    if (install_sigint() < 0) {
        perror("sigaction");
        return 1;
    }
    if (udp_chat_open(&chat, argv[1], port, addr) < 0) {
        perror("Не удалось открыть чат");
        return 1;
    }
    if (udp_chat_send(&chat, UDP_CHAT_JOIN, "") < 0) {
        perror("Не удалось отправить приветствие");
        udp_chat_close(&chat);
        return 1;
    }
    printf("Вы в чате как %s. Для выхода введите exit или нажмите Ctrl+C.\n", argv[1]);
    fflush(stdout);

    run(&chat);

    if (udp_chat_send(&chat, UDP_CHAT_LEAVE, "") < 0)
        perror("Не удалось отправить прощание");
    udp_chat_close(&chat);
    return 0;
}
