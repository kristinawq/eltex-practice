#ifndef RAWUDP_H
#define RAWUDP_H

#include <stddef.h>
#include <stdint.h>

#define RU_IP_HEADER_LEN   20
#define RU_UDP_HEADER_LEN  8
#define RU_MAX_PAYLOAD     1400
#define RU_MAX_PACKET      (RU_IP_HEADER_LEN + RU_UDP_HEADER_LEN + RU_MAX_PAYLOAD)
#define RU_RECV_BUFFER     65536

/* Разобранный пакет. payload ведёт внутрь исходного буфера. */
typedef struct {
    uint32_t src_ip;               /* сетевой порядок байт */
    uint32_t dst_ip;               /* сетевой порядок байт */
    uint16_t src_port;             /* порядок хоста */
    uint16_t dst_port;             /* порядок хоста */
    const unsigned char *payload;
    size_t payload_len;
} RuPacket;

enum {
    RU_PARSE_ERROR = -1,   /* пакет повреждён */
    RU_PARSE_SKIP  = 0,    /* корректный, но не наш: не UDP, фрагмент */
    RU_PARSE_OK    = 1
};

/* Контрольные суммы (RFC 1071) */
uint16_t ru_checksum(const void *data, size_t len);
uint16_t ru_udp_checksum(uint32_t src_ip, uint32_t dst_ip, const unsigned char *segment, size_t len);

/* Сборка IP+UDP пакета в buf. Возвращает длину пакета или -1. */
int ru_build_packet(unsigned char *buf, size_t size, uint32_t src_ip, uint32_t dst_ip,
                    uint16_t src_port, uint16_t dst_port, const void *payload, size_t len);

/* Разбор пакета, полученного с сырого сокета (начинается с IP-заголовка). */
int ru_parse_packet(const unsigned char *buf, size_t len, RuPacket *pkt, int verify_checksum);

/* Сокеты */
int ru_open_socket(void);
int ru_send(int fd, const unsigned char *packet, size_t len, uint32_t dst_ip);
int ru_bind_port(unsigned short port);
int ru_connect_port(uint32_t peer_ip, unsigned short peer_port, unsigned short local_port,
                    uint32_t *local_ip, unsigned short *chosen_port);

#endif
