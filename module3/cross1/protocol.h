#ifndef PROTOCOL_H
#define PROTOCOL_H

#define MSG_MAX      1024
#define REPLY_MAX    (MSG_MAX + 32)
#define PACKET_MAX   65535

#define CLOSE_MSG     "\001__CLOSE__"
#define CLOSE_MSG_LEN (sizeof(CLOSE_MSG) - 1)

#endif
