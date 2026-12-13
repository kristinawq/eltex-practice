#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netdb.h>

#include "client.h"
#include "netutil.h"
#include "signals.h"

static int read_line(char *buf, size_t cap, size_t *len)
{
    if (fgets(buf, (int)cap, stdin) == NULL)
        return 0;

    size_t n = strlen(buf);

    if (n > 0 && buf[n - 1] == '\n') {
        buf[--n] = '\0';
    } else if (!feof(stdin)) {
        int c;
        while ((c = getchar()) != '\n' && c != EOF)
            ;
        return -1;
    }

    *len = n;
    return 1;
}

int main(int argc, char *argv[])
{
    uint16_t server_port, client_port;

    if (argc != 4 ||
        net_parse_port(argv[2], &server_port) < 0 ||
        net_parse_port(argv[3], &client_port) < 0 ||
        server_port == client_port) {
        fprintf(stderr,
                "Использование: %s <сервер> <порт_сервера> <порт_клиента>\n"
                "Порты клиента и сервера должны различаться.\n", argv[0]);
        return EXIT_FAILURE;
    }

    struct sockaddr_in server;
    if (net_resolve(argv[1], server_port, &server) < 0) {
        herror("gethostbyname");
        return EXIT_FAILURE;
    }

    if (signals_install() < 0) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    struct client cl;
    if (client_start(&cl, &server, client_port) < 0) {
        perror("Не удалось запустить клиента (нужен sudo)");
        return EXIT_FAILURE;
    }

    printf("Клиент запущен. Выход: /exit, Ctrl+D или Ctrl+C.\n");

    int status = EXIT_SUCCESS;
    char line[MSG_MAX + 2];
    static struct datagram reply;

    while (!signals_received()) {
        printf("> ");
        fflush(stdout);

        size_t len = 0;
        int rc = read_line(line, sizeof(line), &len);

        if (rc == 0)
            break;
        if (rc < 0) {
            printf("Сообщение длиннее %d байт\n", MSG_MAX);
            continue;
        }
        if (strcmp(line, "/exit") == 0)
            break;
        if (len == 0)
            continue;

        if (client_send(&cl, line, len) < 0) {
            perror("sendto");
            status = EXIT_FAILURE;
            break;
        }

        enum client_result res = client_wait_reply(&cl, &reply);

        if (res == CLIENT_REPLY) {
            printf("Ответ сервера: %.*s\n", (int)reply.len, reply.data);
        } else if (res == CLIENT_TIMEOUT) {
            printf("Сервер не ответил за %d с\n", CLIENT_TIMEOUT_SEC);
        } else if (res == CLIENT_INTERRUPTED) {
            break;
        } else {
            perror("recvfrom");
            status = EXIT_FAILURE;
            break;
        }
    }

    if (client_send_close(&cl) < 0) {
        perror("Не удалось отправить сообщение о закрытии");
        status = EXIT_FAILURE;
    } else {
        printf("\nСерверу отправлено сообщение о закрытии\n");
    }

    client_stop(&cl);
    return status;
}
