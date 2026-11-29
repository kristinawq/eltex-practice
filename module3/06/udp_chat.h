#ifndef UDP_CHAT_H
#define UDP_CHAT_H

#include <netinet/in.h>
#include <stdint.h>

#define UDP_CHAT_DEFAULT_PORT  5000
#define UDP_CHAT_DEFAULT_ADDR  "255.255.255.255"
#define UDP_CHAT_NAME_SIZE     32
#define UDP_CHAT_TEXT_SIZE     256
#define UDP_CHAT_DATAGRAM_SIZE 512

typedef enum {
    UDP_CHAT_JOIN,
    UDP_CHAT_MSG,
    UDP_CHAT_LEAVE
} UdpChatType;

typedef struct {
    UdpChatType type;
    uint32_t id;
    char name[UDP_CHAT_NAME_SIZE];
    char text[UDP_CHAT_TEXT_SIZE];
} UdpChatMsg;

typedef struct {
    int fd;
    uint32_t id;
    struct sockaddr_in dest;
    char name[UDP_CHAT_NAME_SIZE];
} UdpChat;

int udp_chat_encode(const UdpChatMsg *msg, char *buf, size_t size);
int udp_chat_decode(const char *buf, UdpChatMsg *msg);

int udp_chat_open(UdpChat *chat, const char *name, unsigned short port, const char *addr);
int udp_chat_send(const UdpChat *chat, UdpChatType type, const char *text);
int udp_chat_receive(const UdpChat *chat, UdpChatMsg *msg, int timeout_ms);
int udp_chat_fd(const UdpChat *chat);
void udp_chat_close(UdpChat *chat);

#endif
