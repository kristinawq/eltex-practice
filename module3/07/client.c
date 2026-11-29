#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tcp_chat.h"

#define RECEIVE_DIR  "received"
#define FILE_COMMAND "/file "
#define EXIT_COMMAND "/exit"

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
    if (errno != 0 || end == text || *end != '\0' || value < 1 || value > 65535)
        return -1;
    *port = (unsigned short)value;
    return 0;
}

static void show_file(const TcFrame *frame)
{
    TcField fields[3];
    char sender[TC_NAME_SIZE], file_name[TC_FILE_NAME_MAX + 1], saved[TC_FILE_NAME_MAX + 64];

    if (tc_fields_split(frame, fields, 3) < 0 || fields[0].len >= sizeof sender ||
        fields[1].len >= sizeof file_name) {
        fprintf(stderr, "Получен повреждённый файл\n");
        return;
    }
    memcpy(sender, fields[0].data, fields[0].len);
    sender[fields[0].len] = '\0';
    memcpy(file_name, fields[1].data, fields[1].len);
    file_name[fields[1].len] = '\0';

    if (tc_save_file(RECEIVE_DIR, file_name, fields[2].data, fields[2].len,
                     saved, sizeof saved) < 0)
        printf("* %s прислал файл %s, но сохранить не удалось: %s\n",
               sender, file_name, strerror(errno));
    else
        printf("* %s прислал файл %s (%zu байт), сохранён: %s\n",
               sender, file_name, fields[2].len, saved);
}

static int show_frame(const TcFrame *frame)
{
    TcField fields[2];

    switch (frame->type) {
    case TC_JOIN:
        printf("* В чате появился новый участник: %.*s\n", (int)frame->len, frame->payload);
        break;
    case TC_LEAVE:
        printf("* Участник %.*s отключился\n", (int)frame->len, frame->payload);
        break;
    case TC_MSG:
        if (tc_fields_split(frame, fields, 2) == 0)
            printf("%.*s: %.*s\n", (int)fields[0].len, fields[0].data,
                   (int)fields[1].len, fields[1].data);
        break;
    case TC_FILE:
        show_file(frame);
        break;
    case TC_ERROR:
        printf("Сервер отклонил подключение: %.*s\n", (int)frame->len, frame->payload);
        return 0;
    default:
        break;
    }
    fflush(stdout);
    return 1;
}

static int read_from_server(int fd, TcBuf *in)
{
    TcFrame frame;
    ssize_t received = tc_buf_fill(fd, in);
    int rc = 0;

    if (received == 0) {
        printf("Соединение с сервером закрыто\n");
        return 0;
    }
    if (received < 0) {
        if (errno == EINTR)
            return 1;
        perror("Ошибка приёма");
        return 0;
    }
    while ((rc = tc_frame_parse(in, &frame)) == 1) {
        int keep = show_frame(&frame);

        tc_buf_consume(in, frame.total);
        if (!keep)
            return 0;
    }
    if (rc < 0) {
        fprintf(stderr, "Сервер прислал некорректные данные\n");
        return 0;
    }
    return 1;
}

static int send_file(int fd, const char *path)
{
    TcField parts[2];
    TcBuf out = { 0 };
    char *data = NULL;
    size_t size = 0;
    const char *base = strrchr(path, '/');
    int rc = -1;

    base = base != NULL ? base + 1 : path;
    if (!tc_valid_file_name(base, strlen(base))) {
        fprintf(stderr, "Некорректное имя файла: %s\n", path);
        return 1;
    }
    if (tc_read_file(path, &data, &size) < 0) {
        fprintf(stderr, "Не удалось прочитать %s: %s\n", path,
                errno == EFBIG ? "файл больше 1 МиБ" : strerror(errno));
        return 1;
    }
    parts[0].data = base;
    parts[0].len = strlen(base);
    parts[1].data = data;
    parts[1].len = size;
    if (tc_frame_append(&out, TC_FILE, parts, 2) == 0 && tc_send_all(fd, out.data, out.len) == 0) {
        printf("* Файл %s отправлен (%zu байт)\n", base, size);
        fflush(stdout);
        rc = 0;
    } else {
        perror("Не удалось отправить файл");
    }
    tc_buf_free(&out);
    free(data);
    return rc == 0;
}

static int send_text(int fd, const char *text)
{
    TcField part = { text, strlen(text) };
    TcBuf out = { 0 };
    int ok;

    if (!tc_valid_text(text, part.len)) {
        fprintf(stderr, "Сообщение содержит недопустимые символы\n");
        return 1;
    }
    ok = tc_frame_append(&out, TC_MSG, &part, 1) == 0 && tc_send_all(fd, out.data, out.len) == 0;
    if (!ok)
        perror("Не удалось отправить сообщение");
    tc_buf_free(&out);
    return ok;
}

static int read_from_keyboard(int fd)
{
    char line[TC_TEXT_MAX + 2];

    if (fgets(line, sizeof line, stdin) == NULL)
        return 0;
    line[strcspn(line, "\n")] = '\0';
    if (strcmp(line, EXIT_COMMAND) == 0)
        return 0;
    if (line[0] == '\0')
        return 1;
    if (strncmp(line, FILE_COMMAND, strlen(FILE_COMMAND)) == 0)
        return send_file(fd, line + strlen(FILE_COMMAND));
    return send_text(fd, line);
}

static void run(int fd)
{
    struct pollfd fds[2] = {
        { .fd = STDIN_FILENO, .events = POLLIN },
        { .fd = fd,           .events = POLLIN }
    };
    TcBuf in = { 0 };
    int running = 1;

    while (running && !sigint_received) {
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }
        if (fds[1].revents & (POLLIN | POLLHUP | POLLERR))
            running = read_from_server(fd, &in);
        if (running && (fds[0].revents & (POLLIN | POLLHUP)))
            running = read_from_keyboard(fd);
    }
    tc_buf_free(&in);
}

static int say_hello(int fd, const char *name)
{
    TcField part = { name, strlen(name) };
    TcBuf out = { 0 };
    int ok = tc_frame_append(&out, TC_HELLO, &part, 1) == 0 &&
             tc_send_all(fd, out.data, out.len) == 0;

    tc_buf_free(&out);
    return ok ? 0 : -1;
}

int main(int argc, char *argv[])
{
    unsigned short port = TC_DEFAULT_PORT;
    const char *addr = TC_DEFAULT_ADDR;
    int fd;

    if (argc < 2 || argc > 4) {
        fprintf(stderr, "Использование: %s <имя> [адрес сервера] [порт]\n", argv[0]);
        return 1;
    }
    if (!tc_valid_name(argv[1], strlen(argv[1]))) {
        fprintf(stderr, "Некорректное имя (1-%d символов, без управляющих)\n", TC_NAME_SIZE - 1);
        return 1;
    }
    if (argc >= 3)
        addr = argv[2];
    if (argc == 4 && parse_port(argv[3], &port) < 0) {
        fprintf(stderr, "Некорректный порт: %s\n", argv[3]);
        return 1;
    }
    setvbuf(stdin, NULL, _IONBF, 0);
    if (install_sigint() < 0) {
        perror("sigaction");
        return 1;
    }
    fd = tc_connect(addr, port);
    if (fd < 0) {
        perror("Не удалось подключиться к серверу");
        return 1;
    }
    if (say_hello(fd, argv[1]) < 0) {
        perror("Не удалось отправить имя");
        close(fd);
        return 1;
    }
    printf("Подключено к %s:%u как %s. Команды: /file <путь>, /exit\n", addr, port, argv[1]);
    fflush(stdout);

    run(fd);
    close(fd);
    return 0;
}
