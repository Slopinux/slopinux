#ifndef SLOP_SYS_SOCKET_H
#define SLOP_SYS_SOCKET_H

#include <stddef.h>
#include <sys/types.h>
#include <sys/uio.h>

typedef unsigned short sa_family_t;

/* Address families and socket types used by Slopinux (socket(2), D-019, Stage 9 #1). */
#define AF_UNSPEC  0
#define AF_UNIX    1
#define AF_LOCAL   AF_UNIX
#define AF_INET    2
#define AF_INET6   10
#define AF_NETLINK 16
#define AF_PACKET  17
#define PF_UNSPEC  AF_UNSPEC
#define PF_UNIX    AF_UNIX
#define PF_INET    AF_INET
#define PF_INET6   AF_INET6
#define PF_NETLINK AF_NETLINK

#define SOCK_STREAM    1
#define SOCK_DGRAM     2
#define SOCK_RAW       3
#define SOCK_SEQPACKET 5
#define SOCK_NONBLOCK  04000
#define SOCK_CLOEXEC   02000000

/* socket(7) and unix(7) options at SOL_SOCKET (x86_64 values). */
#define SOL_SOCKET      1
#define SO_REUSEADDR    2
#define SO_TYPE         3
#define SO_ERROR        4
#define SO_BROADCAST    6
#define SO_SNDBUF       7
#define SO_RCVBUF       8
/* Deliver SCM_CREDENTIALS on a Unix socket (unix(7)); used by /dev/log (Stage 6 #7). */
#define SO_PASSCRED     16
/* Peer credentials of a connected AF_UNIX socket; used by slopctl's check. */
#define SO_PEERCRED     17
#define SO_RCVTIMEO     20
#define SO_SNDTIMEO     21
#define SO_BINDTODEVICE 25

#define SHUT_RD   0
#define SHUT_WR   1
#define SHUT_RDWR 2

#define MSG_PEEK     0x2
#define MSG_CTRUNC   0x08
#define MSG_TRUNC    0x20
#define MSG_DONTWAIT 0x40
#define MSG_WAITALL  0x100
#define MSG_NOSIGNAL 0x4000

/* Generic socket address; concrete layouts are in their family's header. */
struct sockaddr {
    sa_family_t sa_family;
    char sa_data[14];
};

/* Large and aligned enough for every address family (128 bytes, as the kernel's). */
struct sockaddr_storage {
    sa_family_t ss_family;
    char slop_pad[118];
    unsigned long slop_align;
};

/* sendmsg(2)/recvmsg(2) header in the x86_64 kernel layout. */
struct msghdr {
    void *msg_name;
    socklen_t msg_namelen;
    struct iovec *msg_iov;
    size_t msg_iovlen;
    void *msg_control;
    size_t msg_controllen;
    int msg_flags;
};

/* Ancillary data header and the Unix credential record (unix(7)). */
struct cmsghdr {
    size_t cmsg_len;
    int cmsg_level;
    int cmsg_type;
};

#define SCM_CREDENTIALS 2

/* Linux's struct ucred, returned for SO_PEERCRED on an AF_UNIX connection. */
struct ucred {
    pid_t pid;
    uid_t uid;
    gid_t gid;
};

#define CMSG_ALIGN(len) (((len) + sizeof(size_t) - 1) & ~(sizeof(size_t) - 1))
#define CMSG_DATA(cmsg) ((unsigned char *)(cmsg) + CMSG_ALIGN(sizeof(struct cmsghdr)))
#define CMSG_LEN(len) (CMSG_ALIGN(sizeof(struct cmsghdr)) + (len))
#define CMSG_SPACE(len) (CMSG_ALIGN(sizeof(struct cmsghdr)) + CMSG_ALIGN(len))

static inline struct cmsghdr *slop_cmsg_firsthdr(struct msghdr *msg)
{
    if (msg->msg_control == 0 || msg->msg_controllen < sizeof(struct cmsghdr))
        return 0;
    return (struct cmsghdr *)msg->msg_control;
}

static inline struct cmsghdr *slop_cmsg_nxthdr(struct msghdr *msg,
                                               struct cmsghdr *cmsg)
{
    size_t offset;

    if (cmsg->cmsg_len < sizeof(struct cmsghdr))
        return 0;
    offset = CMSG_ALIGN(cmsg->cmsg_len);
    if (offset > msg->msg_controllen ||
        msg->msg_controllen - offset < sizeof(struct cmsghdr))
        return 0;
    return (struct cmsghdr *)(void *)((unsigned char *)cmsg + offset);
}

#define CMSG_FIRSTHDR(msg) slop_cmsg_firsthdr(msg)
#define CMSG_NXTHDR(msg, cmsg) slop_cmsg_nxthdr((msg), (cmsg))

int socket(int domain, int type, int protocol);
int socketpair(int domain, int type, int protocol, int sv[2]);
int bind(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
int listen(int sockfd, int backlog);
int accept(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int accept4(int sockfd, struct sockaddr *addr, socklen_t *addrlen, int flags);
int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen);
int shutdown(int sockfd, int how);

/* send/recv are thin wrappers; MSG_NOSIGNAL avoids SIGPIPE on a closed peer. */
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest, socklen_t addrlen);
ssize_t recvfrom(int sockfd, void *buf, size_t len, int flags,
                 struct sockaddr *src, socklen_t *addrlen);
ssize_t sendmsg(int sockfd, const struct msghdr *msg, int flags);
ssize_t recvmsg(int sockfd, struct msghdr *msg, int flags);
int setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen);
int getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen);
int getsockname(int sockfd, struct sockaddr *addr, socklen_t *addrlen);
int getpeername(int sockfd, struct sockaddr *addr, socklen_t *addrlen);

#endif
