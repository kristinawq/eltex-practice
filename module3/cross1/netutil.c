#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#include "netutil.h"

int net_parse_port(const char *text, uint16_t *port)
{
    char *end = NULL;

    errno = 0;
    long value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value < 1 || value > 65535)
        return -1;

    *port = (uint16_t)value;
    return 0;
}

int net_resolve(const char *host, uint16_t port, struct sockaddr_in *out)
{
    struct hostent *hst = gethostbyname(host);
    if (hst == NULL || hst->h_addrtype != AF_INET)
        return -1;

    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port   = htons(port);
    memcpy(&out->sin_addr, hst->h_addr_list[0], sizeof(out->sin_addr));
    return 0;
}

int net_local_ip(const struct sockaddr_in *remote, struct in_addr *local)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return -1;

    struct sockaddr_in name;
    socklen_t len = sizeof(name);

    if (connect(fd, (const struct sockaddr *)remote, sizeof(*remote)) < 0 ||
        getsockname(fd, (struct sockaddr *)&name, &len) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -1;
    }

    close(fd);
    *local = name.sin_addr;
    return 0;
}
