#include "rawudp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define IP_VERSION_4    4
#define IP_FLAG_MF      0x2000
#define IP_OFFSET_MASK  0x1FFF
#define DEFAULT_TTL     64

static int fail(int err)
{
    errno = err;
    return -1;
}

static uint32_t sum_words(const unsigned char *data, size_t len, uint32_t sum)
{
    while (len > 1) {
        sum += (uint32_t)((data[0] << 8) | data[1]);
        data += 2;
        len -= 2;
    }
    if (len == 1)
        sum += (uint32_t)(data[0] << 8);
    return sum;
}

static uint16_t fold(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

uint16_t ru_checksum(const void *data, size_t len)
{
    return fold(sum_words(data, len, 0));
}

/* Псевдозаголовок: src(4) dst(4) 0 proto(17) длина UDP(2). */
static uint32_t pseudo_sum(uint32_t src_ip, uint32_t dst_ip, size_t udp_len)
{
    unsigned char pseudo[12];

    memcpy(pseudo, &src_ip, 4);
    memcpy(pseudo + 4, &dst_ip, 4);
    pseudo[8] = 0;
    pseudo[9] = IPPROTO_UDP;
    pseudo[10] = (unsigned char)(udp_len >> 8);
    pseudo[11] = (unsigned char)udp_len;
    return sum_words(pseudo, sizeof pseudo, 0);
}

uint16_t ru_udp_checksum(uint32_t src_ip, uint32_t dst_ip, const unsigned char *segment, size_t len)
{
    return fold(sum_words(segment, len, pseudo_sum(src_ip, dst_ip, len)));
}

int ru_build_packet(unsigned char *buf, size_t size, uint32_t src_ip, uint32_t dst_ip,
                    uint16_t src_port, uint16_t dst_port, const void *payload, size_t len)
{
    size_t udp_len = RU_UDP_HEADER_LEN + len;
    size_t total = RU_IP_HEADER_LEN + udp_len;
    unsigned char *udp;
    uint16_t sum;

    if (buf == NULL || (payload == NULL && len > 0) || len > RU_MAX_PAYLOAD || total > size)
        return fail(EINVAL);

    memset(buf, 0, RU_IP_HEADER_LEN);
    buf[0] = (IP_VERSION_4 << 4) | (RU_IP_HEADER_LEN / 4);
    buf[2] = (unsigned char)(total >> 8);
    buf[3] = (unsigned char)total;
    buf[6] = 0x40;                          /* флаг DF: не фрагментировать */
    buf[8] = DEFAULT_TTL;
    buf[9] = IPPROTO_UDP;
    memcpy(buf + 12, &src_ip, 4);
    memcpy(buf + 16, &dst_ip, 4);
    sum = ru_checksum(buf, RU_IP_HEADER_LEN);
    buf[10] = (unsigned char)(sum >> 8);
    buf[11] = (unsigned char)sum;

    udp = buf + RU_IP_HEADER_LEN;
    udp[0] = (unsigned char)(src_port >> 8);
    udp[1] = (unsigned char)src_port;
    udp[2] = (unsigned char)(dst_port >> 8);
    udp[3] = (unsigned char)dst_port;
    udp[4] = (unsigned char)(udp_len >> 8);
    udp[5] = (unsigned char)udp_len;
    udp[6] = udp[7] = 0;
    if (len > 0)
        memcpy(udp + RU_UDP_HEADER_LEN, payload, len);
    sum = ru_udp_checksum(src_ip, dst_ip, udp, udp_len);
    if (sum == 0)
        sum = 0xFFFF;                       /* 0 в UDP означает «без контрольной суммы» */
    udp[6] = (unsigned char)(sum >> 8);
    udp[7] = (unsigned char)sum;
    return (int)total;
}

static int is_local_traffic(uint32_t src_ip, uint32_t dst_ip)
{
    return (ntohl(src_ip) >> 24) == 127 || src_ip == dst_ip;
}

int ru_parse_packet(const unsigned char *buf, size_t len, RuPacket *pkt, int verify_checksum)
{
    size_t ip_len, total, udp_len;
    const unsigned char *udp;
    uint16_t frag, udp_sum;
    uint32_t src_ip, dst_ip;

    if (buf == NULL || pkt == NULL)
        return fail(EINVAL);
    if (len < RU_IP_HEADER_LEN || (buf[0] >> 4) != IP_VERSION_4)
        return RU_PARSE_ERROR;
    ip_len = (size_t)(buf[0] & 0x0F) * 4;
    total = (size_t)((buf[2] << 8) | buf[3]);
    if (ip_len < RU_IP_HEADER_LEN || total < ip_len + RU_UDP_HEADER_LEN || total > len)
        return RU_PARSE_ERROR;
    if (ru_checksum(buf, ip_len) != 0)
        return RU_PARSE_ERROR;
    if (buf[9] != IPPROTO_UDP)
        return RU_PARSE_SKIP;
    frag = (uint16_t)((buf[6] << 8) | buf[7]);
    if ((frag & (IP_FLAG_MF | IP_OFFSET_MASK)) != 0)
        return RU_PARSE_SKIP;               /* фрагменты не поддерживаются */

    udp = buf + ip_len;
    udp_len = (size_t)((udp[4] << 8) | udp[5]);
    if (udp_len != total - ip_len)
        return RU_PARSE_ERROR;
    memcpy(&src_ip, buf + 12, 4);
    memcpy(&dst_ip, buf + 16, 4);
    udp_sum = (uint16_t)((udp[6] << 8) | udp[7]);
    /* Пакеты, которые хост шлёт сам себе (адрес 127.x.x.x или src == dst), ядро не считает
       полностью: сумма досчитывается «потом» (checksum offload), и в сырой сокет попадает
       заготовка. Такие пакеты по проводу не ходили, портить их нечему, проверку пропускаем. */
    if (verify_checksum && udp_sum != 0 && !is_local_traffic(src_ip, dst_ip) &&
        ru_udp_checksum(src_ip, dst_ip, udp, udp_len) != 0)
        return RU_PARSE_ERROR;

    pkt->src_ip = src_ip;
    pkt->dst_ip = dst_ip;
    pkt->src_port = (uint16_t)((udp[0] << 8) | udp[1]);
    pkt->dst_port = (uint16_t)((udp[2] << 8) | udp[3]);
    pkt->payload = udp + RU_UDP_HEADER_LEN;
    pkt->payload_len = udp_len - RU_UDP_HEADER_LEN;
    return RU_PARSE_OK;
}

int ru_open_socket(void)
{
    int on = 1;
    int fd = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_UDP);

    if (fd < 0)
        return -1;
    if (setsockopt(fd, IPPROTO_IP, IP_HDRINCL, &on, sizeof on) < 0) {
        int saved = errno;

        close(fd);
        return fail(saved);
    }
    return fd;
}

int ru_send(int fd, const unsigned char *packet, size_t len, uint32_t dst_ip)
{
    struct sockaddr_in to = { .sin_family = AF_INET };
    ssize_t sent;

    to.sin_addr.s_addr = dst_ip;
    do {
        sent = sendto(fd, packet, len, 0, (struct sockaddr *)&to, sizeof to);
    } while (sent < 0 && errno == EINTR);
    return (sent < 0 || (size_t)sent != len) ? -1 : 0;
}

/* Обычный UDP-сокет, который никто не читает: он «занимает» порт и не даёт ядру
   отвечать ICMP «port unreachable». Буфер приёма делаем минимальным. */
static int make_reserve_socket(void)
{
    int small = 1;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);

    if (fd >= 0)
        setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &small, sizeof small);
    return fd;
}

int ru_bind_port(unsigned short port)
{
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(port) };
    int fd = make_reserve_socket();

    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (fd < 0)
        return -1;
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        int saved = errno;

        close(fd);
        return fail(saved);
    }
    return fd;
}

int ru_connect_port(uint32_t peer_ip, unsigned short peer_port, unsigned short local_port,
                    uint32_t *local_ip, unsigned short *chosen_port)
{
    struct sockaddr_in addr = { .sin_family = AF_INET };
    socklen_t addr_len = sizeof addr;
    int fd = make_reserve_socket();

    if (fd < 0)
        return -1;
    if (local_port != 0) {
        addr.sin_port = htons(local_port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0)
            goto error;
    }
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(peer_port);
    addr.sin_addr.s_addr = peer_ip;
    /* connect() у UDP ничего не отправляет: ядро лишь выбирает маршрут,
       исходящий адрес и (если порт не задан) свободный порт. */
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0)
        goto error;
    if (getsockname(fd, (struct sockaddr *)&addr, &addr_len) < 0)
        goto error;
    *local_ip = addr.sin_addr.s_addr;
    *chosen_port = ntohs(addr.sin_port);
    return fd;

error:
    {
        int saved = errno;

        close(fd);
        return fail(saved);
    }
}
