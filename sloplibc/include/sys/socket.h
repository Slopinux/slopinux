#ifndef SLOP_SYS_SOCKET_H
#define SLOP_SYS_SOCKET_H

#include <stddef.h>
#include <sys/types.h>

/* Address families and socket types used by Slopinux (socket(2), D-019). */
#define AF_UNIX 1
#define AF_LOCAL AF_UNIX

#define SOCK_STREAM    1
#define SOCK_DGRAM     2
#define SOCK_SEQPACKET 5
#define SOCK_NONBLOCK  04000
#define SOCK_CLOEXEC   02000000

#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_PEERCRED 17

#define SHUT_RD   0
#define SHUT_WR   1
#define SHUT_RDWR 2

#define MSG_NOSIGNAL 0x4000

/* Generic socket address; concrete layouts are in their family's header. */
struct sockaddr {
    unsigned short sa_family;
    char sa_data[14];
};

/* Linux's struct ucred, returned for SO_PEERCRED on an AF_UNIX connection. */
struct ucred {
    pid_t pid;
    uid_t uid;
    gid_t gid;
};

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
int getsockopt(int sockfd, int level, int option, void *value, socklen_t *len);

#endif
