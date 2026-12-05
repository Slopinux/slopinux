/* Clock, poll and address helpers for the resolver and TCP connect (see netutil.h). */

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <time.h>

#include "netutil.h"

long long slop_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

int slop_wait_fd(int fd, short events, long long deadline)
{
    for (;;) {
        struct pollfd pfd = { fd, events, 0 };
        long long left = deadline - slop_now_ms();
        int ret;

        if (left <= 0)
            return 0;
        if (left > 0x7fffffffLL)
            left = 0x7fffffffLL;
        ret = poll(&pfd, 1, (int)left);
        if (ret < 0 && errno == EINTR)
            continue;
        if (ret < 0)
            return -errno;
        if (ret > 0)
            return 1;
    }
}

int slop_addr_parse(const char *text, struct slop_addr *addr)
{
    memset(addr, 0, sizeof *addr);
    if (inet_pton(AF_INET, text, addr->bytes) == 1) {
        addr->family = AF_INET;
        return 0;
    }
    if (inet_pton(AF_INET6, text, addr->bytes) == 1) {
        addr->family = AF_INET6;
        return 0;
    }
    return -1;
}

socklen_t slop_addr_sockaddr(const struct slop_addr *addr, unsigned int port,
                             struct sockaddr_storage *out)
{
    memset(out, 0, sizeof *out);
    if (addr->family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)out;

        sin->sin_family = AF_INET;
        sin->sin_port = htons((uint16_t)port);
        memcpy(&sin->sin_addr, addr->bytes, 4);
        return sizeof *sin;
    }
    if (addr->family == AF_INET6) {
        struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)out;

        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons((uint16_t)port);
        memcpy(&sin6->sin6_addr, addr->bytes, 16);
        return sizeof *sin6;
    }
    return 0;
}
