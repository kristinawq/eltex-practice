#include "sniffer.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define POLL_MS 200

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

static void usage(const char *program)
{
    fprintf(stderr,
            "Использование: %s [-f фильтр] [-i интерфейс] [-c число пакетов] [-t секунд] [-o файл]\n"
            "  -f  chat | chat:ПОРТ | dns | port:N | all (без -f фильтр выбирается из меню)\n"
            "  -i  интерфейс (по умолчанию все), например lo или eth0\n"
            "  -c  остановиться после N подходящих пакетов\n"
            "  -t  остановиться через N секунд\n"
            "  -o  дополнительно сохранять результат в файл\n"
            "Нужны права root (сырые сокеты).\n", program);
}

static int parse_number(const char *text, long min, long max, long *value)
{
    char *end;

    if (text == NULL || *text < '0' || *text > '9')
        return -1;
    errno = 0;
    *value = strtol(text, &end, 10);
    return (errno != 0 || *end != '\0' || *value < min || *value > max) ? -1 : 0;
}

static int choose_filter(SnFilter *filter)
{
    size_t count;
    const SnFilter *list = sn_filter_list(&count);
    char line[64];

    printf("Доступные фильтры:\n");
    for (size_t i = 0; i < count; i++)
        printf("  %zu) %-5s %s\n", i + 1, list[i].name, list[i].description);
    printf("Введите номер или имя (например, 1, dns, chat:6000, port:123): ");
    fflush(stdout);
    if (fgets(line, sizeof line, stdin) == NULL)
        return -1;
    line[strcspn(line, "\n")] = '\0';

    if (line[0] >= '1' && line[0] <= '9' && line[1] == '\0') {
        size_t index = (size_t)(line[0] - '1');

        if (index >= count)
            return -1;
        if (strcmp(list[index].name, "port") == 0) {
            long port;

            printf("Номер UDP-порта: ");
            fflush(stdout);
            if (fgets(line, sizeof line, stdin) == NULL)
                return -1;
            line[strcspn(line, "\n")] = '\0';
            if (parse_number(line, 1, 65535, &port) < 0)
                return -1;
            *filter = list[index];
            filter->port = (unsigned short)port;
            return 0;
        }
        *filter = list[index];
        return 0;
    }
    return sn_filter_find(line, filter);
}

static void emit(FILE *file, const char *text)
{
    fputs(text, stdout);
    fflush(stdout);
    if (file != NULL) {
        fputs(text, file);
        fflush(file);
    }
}

int main(int argc, char *argv[])
{
    SnFilter filter;
    SnCapture cap;
    FILE *out = NULL;
    const char *filter_spec = NULL, *ifname = NULL, *out_path = NULL;
    long max_packets = 0, max_seconds = 0;
    static unsigned char frame[SN_FRAME_MAX];
    char line[SN_LINE_MAX * 2];
    int opt;

    while ((opt = getopt(argc, argv, "f:i:c:t:o:h")) != -1) {
        switch (opt) {
        case 'f': filter_spec = optarg; break;
        case 'i': ifname = optarg; break;
        case 'o': out_path = optarg; break;
        case 'c':
            if (parse_number(optarg, 1, 1000000000L, &max_packets) < 0) {
                fprintf(stderr, "Некорректное значение -c: %s\n", optarg);
                return 1;
            }
            break;
        case 't':
            if (parse_number(optarg, 1, 86400, &max_seconds) < 0) {
                fprintf(stderr, "Некорректное значение -t: %s\n", optarg);
                return 1;
            }
            break;
        default:
            usage(argv[0]);
            return opt == 'h' ? 0 : 1;
        }
    }
    if (optind != argc) {
        usage(argv[0]);
        return 1;
    }

    if (filter_spec != NULL) {
        if (sn_filter_find(filter_spec, &filter) < 0) {
            fprintf(stderr, "Неизвестный или неполный фильтр: %s\n", filter_spec);
            usage(argv[0]);
            return 1;
        }
    } else if (choose_filter(&filter) < 0) {
        fprintf(stderr, "Фильтр не выбран\n");
        return 1;
    }

    if (out_path != NULL && (out = fopen(out_path, "w")) == NULL) {
        perror("Не удалось открыть файл результата");
        return 1;
    }
    if (install_signals() < 0) {
        perror("sigaction");
        return 1;
    }
    if (sn_capture_open(&cap, ifname) < 0) {
        fprintf(stderr, "Не удалось начать захват (%s). Запустите программу от root: sudo %s ...\n",
                strerror(errno), argv[0]);
        if (out != NULL)
            fclose(out);
        return 1;
    }

    snprintf(line, sizeof line, "Захват начат. Фильтр: %s (порт %u), интерфейс: %s. Остановка: Ctrl+C.\n\n",
             filter.name, filter.port, ifname != NULL ? ifname : "все");
    emit(out, line);

    while (!stop_requested) {
        UdpPacket pkt;
        int rc;

        if (max_seconds > 0 && sn_capture_elapsed(&cap) >= (double)max_seconds)
            break;
        rc = sn_capture_next(&cap, &filter, POLL_MS, frame, sizeof frame, &pkt);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            perror("Ошибка захвата");
            break;
        }
        if (rc != 1)
            continue;
        sn_format_packet(&pkt, filter.name, cap.captured, sn_capture_elapsed(&cap), line, sizeof line);
        emit(out, line);
        if (max_packets > 0 && cap.captured >= (unsigned long)max_packets)
            break;
    }

    snprintf(line, sizeof line, "\nЗахват завершён: %.3f с, принято сетевых кадров: %lu, подошло под фильтр: %lu\n",
             sn_capture_elapsed(&cap), cap.seen, cap.captured);
    emit(out, line);

    sn_capture_close(&cap);
    if (out != NULL)
        fclose(out);
    return 0;
}
