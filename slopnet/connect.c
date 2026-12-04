/*
 * slopnet connect: open a TCP connection and copy what the server sends to stdout
 * (Stage 9 #5). Reading stops at end of stream, after 4 KiB, or when nothing arrives
 * for the timeout. Exit 0 if the connection was made, 1 if not, 2 on usage errors.
 */

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "slopnet.h"

#define CONNECT_USAGE "connect [-W SECONDS] HOST PORT"
#define CONNECT_MAX_READ 4096

static int wait_fd(int fd, short events, unsigned long seconds)
{
    struct pollfd pfd;
    int ret;

    pfd.fd = fd;
    pfd.events = events;
    pfd.revents = 0;
    do {
        ret = poll(&pfd, 1, (int)(seconds * 1000));
    } while (ret < 0 && errno == EINTR);
    if (ret < 0)
        return -errno;
    return ret == 0 ? -ETIMEDOUT : 0;
}

static int open_connection(const struct net_addr *dst, unsigned int port,
                           unsigned long seconds)
{
    struct sockaddr_storage to;
    socklen_t to_len;
    int error = 0;
    socklen_t error_len = sizeof error;
    int fd;
    int ret;

    memset(&to, 0, sizeof to);
    if (dst->family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&to;

        sin->sin_family = AF_INET;
        sin->sin_port = htons((uint16_t)port);
        memcpy(&sin->sin_addr, dst->bytes, 4);
        to_len = sizeof *sin;
    } else {
        struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&to;

        sin6->sin6_family = AF_INET6;
        sin6->sin6_port = htons((uint16_t)port);
        memcpy(&sin6->sin6_addr, dst->bytes, 16);
        to_len = sizeof *sin6;
    }
    fd = socket(dst->family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_TCP);
    if (fd < 0)
        return -errno;
    if (connect(fd, (struct sockaddr *)&to, to_len) == 0)
        return fd;
    if (errno != EINPROGRESS) {
        ret = -errno;
        (void)close(fd);
        return ret;
    }
    ret = wait_fd(fd, POLLOUT, seconds);
    if (ret == 0 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0)
        ret = -errno;
    if (ret == 0 && error != 0)
        ret = -error;
    if (ret < 0) {
        (void)close(fd);
        return ret;
    }
    return fd;
}

int cmd_connect(int argc, char **argv)
{
    unsigned long seconds = 5;
    unsigned long port;
    struct net_addr dst;
    char text[INET6_ADDRSTRLEN];
    char buf[512];
    size_t total = 0;
    int i = 1;
    int fd;

    if (argc > 2 && strcmp(argv[1], "-W") == 0) {
        if (net_parse_uint(argv[2], 60, &seconds) < 0 || seconds == 0)
            return net_usage(CONNECT_USAGE);
        i = 3;
    }
    if (argc - i != 2)
        return net_usage(CONNECT_USAGE);
    if (net_parse_uint(argv[i + 1], 65535, &port) < 0 || port == 0) {
        net_error("%s: port must be 1-65535", argv[i + 1]);
        return NET_USAGE;
    }
    if (net_resolve_one(argv[i], &dst) < 0)
        return NET_FAIL;
    (void)net_addr_text(&dst, text);
    fd = open_connection(&dst, (unsigned int)port, seconds);
    if (fd < 0) {
        net_error("connect %s port %lu: %s", text, port, strerror(-fd));
        return NET_FAIL;
    }
    (void)fprintf(stderr, "slopnet: connected to %s port %lu\n", text, port);
    while (total < CONNECT_MAX_READ) {
        ssize_t n;

        if (wait_fd(fd, POLLIN, seconds) < 0)
            break;
        n = recv(fd, buf, sizeof buf < CONNECT_MAX_READ - total ? sizeof buf
                                                                : CONNECT_MAX_READ - total, 0);
        if (n < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (n <= 0)
            break;
        if (fwrite(buf, 1, (size_t)n, stdout) != (size_t)n)
            break;
        total += (size_t)n;
    }
    (void)close(fd);
    return net_flush_stdout();
}
