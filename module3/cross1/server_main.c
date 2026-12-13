#include <stdio.h>
#include <stdlib.h>
#include <arpa/inet.h>

#include "server.h"
#include "netutil.h"
#include "signals.h"

static void print_addr(const struct sockaddr_in *a)
{
    char ip[INET_ADDRSTRLEN];

    if (inet_ntop(AF_INET, &a->sin_addr, ip, sizeof(ip)) != NULL)
        printf("%s:%u", ip, (unsigned)ntohs(a->sin_port));
}

int main(int argc, char *argv[])
{
    uint16_t port;

    if (argc != 2 || net_parse_port(argv[1], &port) < 0) {
        fprintf(stderr, "Использование: %s <порт_сервера>\n", argv[0]);
        return EXIT_FAILURE;
    }

    if (signals_install() < 0) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    struct server srv;
    if (server_start(&srv, port) < 0) {
        perror("Не удалось открыть raw-сокет (нужен sudo)");
        return EXIT_FAILURE;
    }

    printf("Сервер слушает порт %u. Ctrl+C - выход.\n", (unsigned)port);
    fflush(stdout);

    int status = EXIT_SUCCESS;
    static struct server_report rep;

    while (!signals_received()) {
        enum server_event ev = server_step(&srv, &rep);

        if (ev == SERVER_ECHO) {
            print_addr(&rep.request.src);
            printf(" -> \"%.*s\", ответ: \"%.*s\"\n",
                   (int)rep.request.len, rep.request.data,
                   (int)rep.reply_len, rep.reply);
        } else if (ev == SERVER_CLOSE) {
            print_addr(&rep.request.src);
            printf(" отключился, счётчик сброшен\n");
        } else if (ev == SERVER_ERROR) {
            perror("Ошибка сервера");
            status = EXIT_FAILURE;
            break;
        }
        fflush(stdout);
    }

    if (signals_received())
        printf("\nПолучен сигнал %d, сервер завершается\n", signals_received());

    server_stop(&srv);
    return status;
}
