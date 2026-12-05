/*
 * slopnet connect: open a TCP connection and copy what the server sends to stdout
 * (Stage 9 #5). The connection comes from sloplibc's slop_tcp_connect() (D-074),
 * which tries every address of HOST in order within the timeout. Reading stops at end
 * of stream, after 4 KiB, or when nothing arrives for the timeout. Exit 0 if the
 * connection was made, 1 if not, 2 on usage errors.
 */

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <slopresolv.h>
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

int cmd_connect(int argc, char **argv)
{
    static struct slop_resolve_buffer buffer;
    enum slop_resolve_status st;
    unsigned long seconds = 5;
    unsigned long port;
    struct sockaddr_storage peer;
    socklen_t peer_len = sizeof peer;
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
    fd = slop_tcp_connect(NULL, argv[i], (unsigned int)port, (int)(seconds * 1000), &st,
                          &buffer);
    if (fd < 0) {
        if (st != SLOP_RESOLVE_FOUND && st != SLOP_RESOLVE_LOCAL_ERROR)
            net_error("%s: %s", argv[i], slop_resolve_text(st));
        else
            net_error("connect %s port %lu: %s", argv[i], port, strerror(-fd));
        return NET_FAIL;
    }
    if (getpeername(fd, (struct sockaddr *)&peer, &peer_len) == 0 &&
        (peer.ss_family == AF_INET || peer.ss_family == AF_INET6)) {
        struct slop_addr a = { peer.ss_family, { 0 } };

        if (peer.ss_family == AF_INET)
            memcpy(a.bytes, &((struct sockaddr_in *)&peer)->sin_addr, 4);
        else
            memcpy(a.bytes, &((struct sockaddr_in6 *)&peer)->sin6_addr, 16);
        (void)fprintf(stderr, "slopnet: connected to %s port %lu\n", net_addr_text(&a, text),
                      port);
    } else {
        (void)fprintf(stderr, "slopnet: connected to %s port %lu\n", argv[i], port);
    }
    while (total < CONNECT_MAX_READ) {
        ssize_t n;

        if (wait_fd(fd, POLLIN, seconds) < 0)
            break;
        n = recv(fd, buf, sizeof buf < CONNECT_MAX_READ - total ? sizeof buf
                                                                : CONNECT_MAX_READ - total, 0);
        if (n < 0 && errno == EINTR)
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
