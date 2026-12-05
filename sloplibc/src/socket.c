/*
 * Sockets and poll(2): Unix-domain sockets for slopinit's control and journal channels
 * (D-019), and the datagram, message and option calls slopnet needs (Stage 9 #1).
 * Thin wrappers over the x86_64 socket syscalls; no address-family abstraction.
 */

#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <sys/socket.h>

#include "slop_syscall.h"

static long result(long ret)
{
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

int socket(int domain, int type, int protocol)
{
    return (int)result(slop_syscall3(SLOP_SYS_socket, (long)domain, (long)type,
                                     (long)protocol));
}

int socketpair(int domain, int type, int protocol, int sv[2])
{
    return (int)result(slop_syscall4(SLOP_SYS_socketpair, (long)domain, (long)type,
                                     (long)protocol, (long)sv));
}

int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen)
{
    return (int)result(slop_syscall3(SLOP_SYS_bind, (long)sockfd, (long)addr,
                                     (long)addrlen));
}

int listen(int sockfd, int backlog)
{
    return (int)result(slop_syscall2(SLOP_SYS_listen, (long)sockfd, (long)backlog));
}

int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return (int)result(slop_syscall3(SLOP_SYS_accept, (long)sockfd, (long)addr,
                                     (long)addrlen));
}

int accept4(int sockfd, struct sockaddr *addr, socklen_t *addrlen, int flags)
{
    return (int)result(slop_syscall4(SLOP_SYS_accept4, (long)sockfd, (long)addr,
                                     (long)addrlen, (long)flags));
}

int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen)
{
    return (int)result(slop_syscall3(SLOP_SYS_connect, (long)sockfd, (long)addr,
                                     (long)addrlen));
}

int shutdown(int sockfd, int how)
{
    return (int)result(slop_syscall2(SLOP_SYS_shutdown, (long)sockfd, (long)how));
}

ssize_t send(int sockfd, const void *buf, size_t len, int flags)
{
    return (ssize_t)result(slop_syscall6(SLOP_SYS_sendto, (long)sockfd, (long)buf,
                                         (long)len, (long)flags, 0, 0));
}

ssize_t recv(int sockfd, void *buf, size_t len, int flags)
{
    return (ssize_t)result(slop_syscall6(SLOP_SYS_recvfrom, (long)sockfd, (long)buf,
                                         (long)len, (long)flags, 0, 0));
}

ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest, socklen_t addrlen)
{
    return (ssize_t)result(slop_syscall6(SLOP_SYS_sendto, (long)sockfd, (long)buf,
                                         (long)len, (long)flags, (long)dest,
                                         (long)addrlen));
}

ssize_t recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src, socklen_t *addrlen)
{
    return (ssize_t)result(slop_syscall6(SLOP_SYS_recvfrom, (long)sockfd, (long)buf,
                                         (long)len, (long)flags, (long)src,
                                         (long)addrlen));
}

ssize_t sendmsg(int sockfd, const struct msghdr *msg, int flags)
{
    return (ssize_t)result(slop_syscall3(SLOP_SYS_sendmsg, (long)sockfd, (long)msg,
                                         (long)flags));
}

ssize_t recvmsg(int sockfd, struct msghdr *msg, int flags)
{
    return (ssize_t)result(slop_syscall3(SLOP_SYS_recvmsg, (long)sockfd, (long)msg,
                                         (long)flags));
}

int setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen)
{
    return (int)result(slop_syscall5(SLOP_SYS_setsockopt, (long)sockfd, (long)level,
                                     (long)optname, (long)optval, (long)optlen));
}

int getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen)
{
    return (int)result(slop_syscall5(SLOP_SYS_getsockopt, (long)sockfd, (long)level,
                                     (long)optname, (long)optval, (long)optlen));
}

int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return (int)result(slop_syscall3(SLOP_SYS_getsockname, (long)sockfd, (long)addr,
                                     (long)addrlen));
}

int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen)
{
    return (int)result(slop_syscall3(SLOP_SYS_getpeername, (long)sockfd, (long)addr,
                                     (long)addrlen));
}

int poll(struct pollfd *fds, nfds_t nfds, int timeout)
{
    return (int)result(slop_syscall3(SLOP_SYS_poll, (long)fds, (long)nfds,
                                     (long)timeout));
}
