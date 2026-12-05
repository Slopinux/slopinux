/*
 * TCP connect with a time limit (slopresolv.h; D-074): a non-blocking connect, a poll
 * for writability and the SO_ERROR check, over every resolved address in order. The
 * descriptor handed back is an ordinary blocking socket, so a later TLS layer or any
 * other caller can wrap it.
 */

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "netutil.h"

/* One attempt until deadline: a connected socket or a negative errno. */
static int connect_one(const struct slop_addr *addr, unsigned int port, long long deadline)
{
    struct sockaddr_storage to;
    socklen_t to_len = slop_addr_sockaddr(addr, port, &to);
    int error = 0;
    socklen_t error_len = sizeof error;
    int flags;
    int fd;
    int ret;

    if (to_len == 0)
        return -EAFNOSUPPORT;
    fd = socket(addr->family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, IPPROTO_TCP);
    if (fd < 0)
        return -errno;
    if (connect(fd, (struct sockaddr *)&to, to_len) < 0) {
        if (errno != EINPROGRESS) {
            ret = -errno;
            goto fail;
        }
        ret = slop_wait_fd(fd, POLLOUT, deadline);
        if (ret == 0)
            ret = -ETIMEDOUT;
        if (ret < 0)
            goto fail;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0) {
            ret = -errno;
            goto fail;
        }
        if (error != 0) {
            ret = -error;
            goto fail;
        }
    }
    flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) < 0) {
        ret = -errno;
        goto fail;
    }
    return fd;
fail:
    (void)close(fd);
    return ret;
}

int slop_tcp_connect_addrs(const struct slop_addr *addrs, size_t count,
                           unsigned int port, int timeout_ms)
{
    long long deadline;
    int ret = -ENOENT;

    if ((addrs == NULL && count > 0) || port == 0 || port > 65535 || timeout_ms <= 0)
        return -EINVAL;
    deadline = slop_now_ms() + timeout_ms;
    for (size_t i = 0; i < count; i++) {
        long long now = slop_now_ms();
        long long share;

        if (now >= deadline)
            return -ETIMEDOUT;
        /* An equal share of what is left for this and every later address. */
        share = (deadline - now) / (long long)(count - i);
        if (share < 1)
            share = 1;
        ret = connect_one(&addrs[i], port, now + share);
        if (ret >= 0)
            return ret;
    }
    return ret;
}

int slop_tcp_connect(const struct slop_resolve_config *config, const char *host,
                     unsigned int port, int timeout_ms,
                     enum slop_resolve_status *status,
                     struct slop_resolve_buffer *buffer)
{
    struct slop_addr addrs[16];
    struct slop_resolve_result result;
    enum slop_resolve_status st;
    long long start = slop_now_ms();
    long long left;

    if (status != NULL)
        *status = SLOP_RESOLVE_LOCAL_ERROR;
    if (host == NULL || port == 0 || port > 65535 || timeout_ms <= 0 || buffer == NULL)
        return -EINVAL;
    st = slop_resolve(config, host, AF_UNSPEC, timeout_ms, addrs,
                      sizeof addrs / sizeof addrs[0], &result, buffer);
    if (status != NULL)
        *status = st;
    switch (st) {
    case SLOP_RESOLVE_FOUND:
        break;
    case SLOP_RESOLVE_NO_NAME:
    case SLOP_RESOLVE_NO_DATA:
    case SLOP_RESOLVE_NO_SERVERS:
        return -ENOENT;
    case SLOP_RESOLVE_SERVER_FAILURE:
        return -EAGAIN;
    case SLOP_RESOLVE_NO_REPLY:
        return -ETIMEDOUT;
    case SLOP_RESOLVE_BAD_NAME:
        return -EINVAL;
    case SLOP_RESOLVE_LOCAL_ERROR:
    default:
        return result.error > 0 ? -result.error : -EIO;
    }
    left = timeout_ms - (slop_now_ms() - start);
    if (left <= 0)
        return -ETIMEDOUT;
    return slop_tcp_connect_addrs(addrs, result.count, port, (int)left);
}
