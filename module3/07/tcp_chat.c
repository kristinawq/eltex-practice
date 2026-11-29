#include "tcp_chat.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define BUF_START_CAP  256
#define BUF_KEEP_CAP   (64 * 1024)
#define READ_CHUNK     (16 * 1024)
#define SAVE_ATTEMPTS  100

static int fail(int err)
{
    errno = err;
    return -1;
}

int tc_buf_append(TcBuf *buf, const void *data, size_t len)
{
    if (buf == NULL || (data == NULL && len > 0))
        return fail(EINVAL);
    if (buf->len + len > buf->cap) {
        size_t cap = buf->cap > 0 ? buf->cap : BUF_START_CAP;
        char *grown;

        while (cap < buf->len + len)
            cap *= 2;
        grown = realloc(buf->data, cap);
        if (grown == NULL)
            return -1;
        buf->data = grown;
        buf->cap = cap;
    }
    if (len > 0)
        memcpy(buf->data + buf->len, data, len);
    buf->len += len;
    return 0;
}

void tc_buf_consume(TcBuf *buf, size_t len)
{
    if (buf == NULL)
        return;
    if (len >= buf->len)
        buf->len = 0;
    else {
        memmove(buf->data, buf->data + len, buf->len - len);
        buf->len -= len;
    }
    if (buf->len == 0 && buf->cap > BUF_KEEP_CAP)
        tc_buf_free(buf);
}

void tc_buf_free(TcBuf *buf)
{
    if (buf == NULL)
        return;
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

int tc_frame_append(TcBuf *out, TcType type, const TcField *parts, int count)
{
    size_t payload_len = 0;
    size_t old_len;
    unsigned char header[TC_HEADER_SIZE];
    uint32_t net_len;

    if (out == NULL || parts == NULL || count < 1 || type < TC_HELLO || type > TC_ERROR)
        return fail(EINVAL);
    for (int i = 0; i < count; i++)
        payload_len += parts[i].len;
    payload_len += (size_t)(count - 1);
    if (payload_len > TC_MAX_PAYLOAD)
        return fail(EMSGSIZE);

    old_len = out->len;
    header[0] = (unsigned char)type;
    net_len = htonl((uint32_t)payload_len);
    memcpy(header + 1, &net_len, sizeof net_len);
    if (tc_buf_append(out, header, sizeof header) < 0)
        return -1;
    for (int i = 0; i < count; i++) {
        if ((i > 0 && tc_buf_append(out, "", 1) < 0) ||
            tc_buf_append(out, parts[i].data, parts[i].len) < 0) {
            out->len = old_len;
            return -1;
        }
    }
    return 0;
}

int tc_frame_parse(const TcBuf *in, TcFrame *frame)
{
    unsigned char type;
    uint32_t net_len, len;

    if (in == NULL || frame == NULL)
        return fail(EINVAL);
    if (in->len < 1)
        return 0;
    type = (unsigned char)in->data[0];
    if (type < TC_HELLO || type > TC_ERROR)
        return fail(EPROTO);
    if (in->len < TC_HEADER_SIZE)
        return 0;
    memcpy(&net_len, in->data + 1, sizeof net_len);
    len = ntohl(net_len);
    if (len > TC_MAX_PAYLOAD)
        return fail(EPROTO);
    if (in->len < TC_HEADER_SIZE + (size_t)len)
        return 0;

    frame->type = (TcType)type;
    frame->payload = in->data + TC_HEADER_SIZE;
    frame->len = len;
    frame->total = TC_HEADER_SIZE + (size_t)len;
    return 1;
}

int tc_fields_split(const TcFrame *frame, TcField *fields, int count)
{
    const char *cursor, *separator;
    size_t left;

    if (frame == NULL || fields == NULL || count < 1)
        return fail(EINVAL);
    cursor = frame->payload;
    left = frame->len;
    for (int i = 0; i < count - 1; i++) {
        separator = left > 0 ? memchr(cursor, '\0', left) : NULL;
        if (separator == NULL)
            return fail(EPROTO);
        fields[i].data = cursor;
        fields[i].len = (size_t)(separator - cursor);
        left -= fields[i].len + 1;
        cursor = separator + 1;
    }
    fields[count - 1].data = cursor;
    fields[count - 1].len = left;
    return 0;
}

static int has_control_char(const char *text, size_t len, int allow_tab)
{
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)text[i];

        if ((c < 0x20 && !(allow_tab && c == '\t')) || c == 0x7f)
            return 1;
    }
    return 0;
}

int tc_valid_name(const char *name, size_t len)
{
    return name != NULL && len >= 1 && len < TC_NAME_SIZE && !has_control_char(name, len, 0);
}

int tc_valid_text(const char *text, size_t len)
{
    return text != NULL && len >= 1 && len <= TC_TEXT_MAX && !has_control_char(text, len, 1);
}

int tc_valid_file_name(const char *name, size_t len)
{
    if (name == NULL || len < 1 || len > TC_FILE_NAME_MAX)
        return 0;
    if (memchr(name, '/', len) != NULL || has_control_char(name, len, 0))
        return 0;
    return !(len == 1 && name[0] == '.') && !(len == 2 && name[0] == '.' && name[1] == '.');
}

# слушающий сокет
int tc_listen(unsigned short port)
{
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(port) };
    int on = 1;
    int fd;

    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) < 0 ||
        bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0 ||
        listen(fd, SOMAXCONN) < 0) {
        int saved = errno;

        close(fd);
        return fail(saved);
    }
    return fd;
}

#клиентское подключение
int tc_connect(const char *addr_text, unsigned short port)
{
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(port) };
    int fd;

    if (addr_text == NULL || port == 0 || inet_pton(AF_INET, addr_text, &addr.sin_addr) != 1)
        return fail(EINVAL);
    fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        int saved = errno;

        close(fd);
        return fail(saved);
    }
    return fd;
}

int tc_set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);

    if (flags < 0)
        return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int tc_send_all(int fd, const void *data, size_t len)
{
    const char *cursor = data;

    while (len > 0) {
        ssize_t sent = send(fd, cursor, len, MSG_NOSIGNAL);

        if (sent < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        cursor += sent;
        len -= (size_t)sent;
    }
    return 0;
}

# прочитать один кусок в буфер
ssize_t tc_buf_fill(int fd, TcBuf *in)
{
    char chunk[READ_CHUNK];
    ssize_t received = recv(fd, chunk, sizeof chunk, 0);

    if (received > 0 && tc_buf_append(in, chunk, (size_t)received) < 0)
        return -1;
    return received;
}

int tc_buf_flush(int fd, TcBuf *out)
{
    while (out->len > 0) {
        ssize_t sent = send(fd, out->data, out->len, MSG_NOSIGNAL);

        if (sent < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            return -1;
        }
        tc_buf_consume(out, (size_t)sent);
    }
    return 0;
}

int tc_read_file(const char *path, char **data, size_t *len)
{
    struct stat st;
    char *content;
    size_t total = 0;
    int fd;

    if (path == NULL || data == NULL || len == NULL)
        return fail(EINVAL);
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) < 0) {
        int err = errno;

        close(fd);
        return fail(err);
    }
    if (!S_ISREG(st.st_mode) || st.st_size > TC_FILE_MAX) {
        close(fd);
        return fail(S_ISREG(st.st_mode) ? EFBIG : EINVAL);
    }
    content = malloc(st.st_size > 0 ? (size_t)st.st_size : 1);
    if (content == NULL) {
        close(fd);
        return -1;
    }
    while (total < (size_t)st.st_size) {
        ssize_t got = read(fd, content + total, (size_t)st.st_size - total);

        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            break;
        total += (size_t)got;
    }
    close(fd);
    *data = content;
    *len = total;
    return 0;
}

static int write_all(int fd, const char *data, size_t len)
{
    while (len > 0) {
        ssize_t written = write(fd, data, len);

        if (written < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += written;
        len -= (size_t)written;
    }
    return 0;
}

int tc_save_file(const char *dir, const char *name, const void *data, size_t len,
                 char *saved, size_t saved_size)
{
    int fd = -1;

    if (dir == NULL || name == NULL || saved == NULL || (data == NULL && len > 0) ||
        !tc_valid_file_name(name, strlen(name)))
        return fail(EINVAL);
    if (mkdir(dir, 0700) < 0 && errno != EEXIST)
        return -1;

    for (int attempt = 0; attempt < SAVE_ATTEMPTS && fd < 0; attempt++) {
        int needed;

        if (attempt == 0)
            needed = snprintf(saved, saved_size, "%s/%s", dir, name);
        else
            needed = snprintf(saved, saved_size, "%s/%s.%d", dir, name, attempt);
        if (needed < 0 || (size_t)needed >= saved_size)
            return fail(ENAMETOOLONG);
        fd = open(saved, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0 && errno != EEXIST)
            return -1;
    }
    if (fd < 0)
        return fail(EEXIST);
    if (write_all(fd, data, len) < 0) {
        int saved_errno = errno;

        close(fd);
        unlink(saved);
        return fail(saved_errno);
    }
    return close(fd);
}
