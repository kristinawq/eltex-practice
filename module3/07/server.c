#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "tcp_chat.h"

#define MAX_CLIENTS   64
#define MAX_EVENTS    32
#define MAX_OUT_BYTES (8 * 1024 * 1024)

typedef struct {
    int fd;
    int registered;
    int closing;
    int dropped;
    int want_out;
    char name[TC_NAME_SIZE];
    TcBuf in;
    TcBuf out;
} Client;

static Client clients[MAX_CLIENTS];
static int epoll_fd = -1;
static volatile sig_atomic_t stop_requested;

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
    return sigaction(SIGINT, &sa, NULL) < 0 || sigaction(SIGTERM, &sa, NULL) < 0 ? -1 : 0;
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

static void reset_client(Client *c)
{
    tc_buf_free(&c->in);
    tc_buf_free(&c->out);
    memset(c, 0, sizeof *c);
    c->fd = -1;
}

static void refresh_events(Client *c)
{
    struct epoll_event ev = { .events = EPOLLIN, .data.ptr = c };
    int need_out = c->out.len > 0;

    if (c->closing && !need_out) {
        c->dropped = 1;
        return;
    }
    if (need_out == c->want_out)
        return;
    if (need_out)
        ev.events |= EPOLLOUT;
    if (epoll_ctl(epoll_fd, EPOLL_CTL_MOD, c->fd, &ev) < 0)
        c->dropped = 1;
    else
        c->want_out = need_out;
}

static void send_frame(Client *c, TcType type, const TcField *parts, int count)
{
    if (c->dropped)
        return;
    if (tc_frame_append(&c->out, type, parts, count) < 0 || c->out.len > MAX_OUT_BYTES ||
        tc_buf_flush(c->fd, &c->out) < 0) {
        c->dropped = 1;
        return;
    }
    refresh_events(c);
}

static void broadcast(const Client *from, TcType type, const TcField *parts, int count)
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd >= 0 && clients[i].registered && &clients[i] != from)
            send_frame(&clients[i], type, parts, count);
    }
}

static void reject(Client *c, const char *reason)
{
    TcField part = { reason, strlen(reason) };

    send_frame(c, TC_ERROR, &part, 1);
    c->closing = 1;
    refresh_events(c);
}

static int name_in_use(const char *name, size_t len)
{
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd >= 0 && clients[i].registered &&
            strlen(clients[i].name) == len && memcmp(clients[i].name, name, len) == 0)
            return 1;
    }
    return 0;
}

static void handle_hello(Client *c, const TcFrame *frame)
{
    TcField name = { frame->payload, frame->len };

    if (c->registered) {
        c->dropped = 1;
        return;
    }
    if (!tc_valid_name(name.data, name.len)) {
        reject(c, "Некорректное имя");
        return;
    }
    if (name_in_use(name.data, name.len)) {
        reject(c, "Это имя уже занято");
        return;
    }
    memcpy(c->name, name.data, name.len);
    c->name[name.len] = '\0';
    c->registered = 1;
    printf("[сервер] %s подключился\n", c->name);
    fflush(stdout);
    broadcast(c, TC_JOIN, &name, 1);
}

static void handle_message(Client *c, const TcFrame *frame)
{
    TcField parts[2] = { { c->name, strlen(c->name) }, { frame->payload, frame->len } };

    if (!c->registered) {
        c->dropped = 1;
        return;
    }
    if (!tc_valid_text(frame->payload, frame->len)) {
        reject(c, "Некорректное сообщение");
        return;
    }
    broadcast(c, TC_MSG, parts, 2);
}

static void handle_file(Client *c, const TcFrame *frame)
{
    TcField given[2];
    TcField parts[3];

    if (!c->registered || tc_fields_split(frame, given, 2) < 0) {
        c->dropped = 1;
        return;
    }
    if (!tc_valid_file_name(given[0].data, given[0].len) || given[1].len > TC_FILE_MAX) {
        reject(c, "Некорректный файл");
        return;
    }
    parts[0].data = c->name;
    parts[0].len = strlen(c->name);
    parts[1] = given[0];
    parts[2] = given[1];
    printf("[сервер] %s отправляет файл (%zu байт)\n", c->name, given[1].len);
    fflush(stdout);
    broadcast(c, TC_FILE, parts, 3);
}

static void handle_frame(Client *c, const TcFrame *frame)
{
    switch (frame->type) {
    case TC_HELLO:
        handle_hello(c, frame);
        break;
    case TC_MSG:
        handle_message(c, frame);
        break;
    case TC_FILE:
        handle_file(c, frame);
        break;
    default:
        c->dropped = 1;
        break;
    }
}

static void on_readable(Client *c)
{
    TcFrame frame;
    ssize_t received = tc_buf_fill(c->fd, &c->in);
    int rc = 0;

    if (received == 0) {
        c->dropped = 1;
        return;
    }
    if (received < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
            c->dropped = 1;
        return;
    }
    while (!c->dropped && !c->closing && (rc = tc_frame_parse(&c->in, &frame)) == 1) {
        handle_frame(c, &frame);
        tc_buf_consume(&c->in, frame.total);
    }
    if (rc < 0)
        c->dropped = 1;
}

static void on_writable(Client *c)
{
    if (tc_buf_flush(c->fd, &c->out) < 0) {
        c->dropped = 1;
        return;
    }
    refresh_events(c);
}

static void remove_client(Client *c)
{
    char name[TC_NAME_SIZE];
    int was_registered = c->registered;
    TcField part;

    memcpy(name, c->name, sizeof name);
    epoll_ctl(epoll_fd, EPOLL_CTL_DEL, c->fd, NULL);
    close(c->fd);
    reset_client(c);
    if (was_registered) {
        printf("[сервер] %s отключился\n", name);
        fflush(stdout);
        part.data = name;
        part.len = strlen(name);
        broadcast(NULL, TC_LEAVE, &part, 1);
    }
}

static void sweep(void)
{
    int removed;

    do {
        removed = 0;
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].fd >= 0 && clients[i].dropped) {
                remove_client(&clients[i]);
                removed = 1;
            }
        }
    } while (removed);
}

static void accept_clients(int listen_fd)
{
    for (;;) {
        int fd = accept4(listen_fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        Client *slot = NULL;
        struct epoll_event ev = { .events = EPOLLIN };

        if (fd < 0) {
            if (errno == EINTR)
                continue;
            return;
        }
        for (int i = 0; i < MAX_CLIENTS && slot == NULL; i++) {
            if (clients[i].fd < 0)
                slot = &clients[i];
        }
        if (slot == NULL) {
            close(fd);
            continue;
        }
        slot->fd = fd;
        ev.data.ptr = slot;
        if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
            close(fd);
            reset_client(slot);
        }
    }
}

static void serve(int listen_fd)
{
    struct epoll_event events[MAX_EVENTS];

    while (!stop_requested) {
        int ready = epoll_wait(epoll_fd, events, MAX_EVENTS, -1);

        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("epoll_wait");
            return;
        }
        for (int i = 0; i < ready; i++) {
            Client *c = events[i].data.ptr;
            uint32_t flags = events[i].events;

            if (c == NULL) {
                accept_clients(listen_fd);
                continue;
            }
            if (flags & EPOLLIN)
                on_readable(c);
            if ((flags & EPOLLOUT) && !c->dropped)
                on_writable(c);
            if ((flags & (EPOLLERR | EPOLLHUP)) && !(flags & EPOLLIN))
                c->dropped = 1;
        }
        sweep();
    }
}

int main(int argc, char *argv[])
{
    unsigned short port = TC_DEFAULT_PORT;
    struct epoll_event ev = { .events = EPOLLIN, .data.ptr = NULL };
    int listen_fd;

    if (argc > 2 || (argc == 2 && parse_port(argv[1], &port) < 0)) {
        fprintf(stderr, "Использование: %s [порт]\n", argv[0]);
        return 1;
    }
    for (int i = 0; i < MAX_CLIENTS; i++)
        clients[i].fd = -1;
    if (install_signals() < 0) {
        perror("sigaction");
        return 1;
    }
    listen_fd = tc_listen(port);
    if (listen_fd < 0 || tc_set_nonblocking(listen_fd) < 0) {
        perror("Не удалось запустить сервер");
        return 1;
    }
    epoll_fd = epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd < 0 || epoll_ctl(epoll_fd, EPOLL_CTL_ADD, listen_fd, &ev) < 0) {
        perror("epoll");
        return 1;
    }
    printf("[сервер] слушаю порт %u\n", port);
    fflush(stdout);

    serve(listen_fd);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd >= 0) {
            close(clients[i].fd);
            reset_client(&clients[i]);
        }
    }
    close(listen_fd);
    close(epoll_fd);
    printf("[сервер] остановлен\n");
    return 0;
}
