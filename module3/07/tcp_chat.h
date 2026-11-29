#ifndef TCP_CHAT_H
#define TCP_CHAT_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define TC_DEFAULT_PORT  6000
#define TC_DEFAULT_ADDR  "127.0.0.1"
#define TC_NAME_SIZE     32
#define TC_TEXT_MAX      1024
#define TC_FILE_NAME_MAX 255
#define TC_FILE_MAX      (1024 * 1024)
#define TC_HEADER_SIZE   5
#define TC_MAX_PAYLOAD   (TC_FILE_MAX + TC_FILE_NAME_MAX + TC_NAME_SIZE + 2)

typedef enum {
    TC_HELLO = 1,
    TC_JOIN,
    TC_LEAVE,
    TC_MSG,
    TC_FILE,
    TC_ERROR
} TcType;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} TcBuf;

typedef struct {
    const char *data;
    size_t len;
} TcField;

typedef struct {
    TcType type;
    const char *payload;
    size_t len;
    size_t total;
} TcFrame;

int tc_buf_append(TcBuf *buf, const void *data, size_t len);
void tc_buf_consume(TcBuf *buf, size_t len);
void tc_buf_free(TcBuf *buf);

int tc_frame_append(TcBuf *out, TcType type, const TcField *parts, int count);
int tc_frame_parse(const TcBuf *in, TcFrame *frame);
int tc_fields_split(const TcFrame *frame, TcField *fields, int count);

int tc_valid_name(const char *name, size_t len);
int tc_valid_text(const char *text, size_t len);
int tc_valid_file_name(const char *name, size_t len);

int tc_listen(unsigned short port);
int tc_connect(const char *addr, unsigned short port);
int tc_set_nonblocking(int fd);
int tc_send_all(int fd, const void *data, size_t len);
ssize_t tc_buf_fill(int fd, TcBuf *in);
int tc_buf_flush(int fd, TcBuf *out);

int tc_read_file(const char *path, char **data, size_t *len);
int tc_save_file(const char *dir, const char *name, const void *data, size_t len,
                 char *saved, size_t saved_size);

#endif
