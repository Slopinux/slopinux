#ifndef SLOP_SYS_UN_H
#define SLOP_SYS_UN_H

#include <sys/socket.h>

#define UNIX_PATH_MAX 108

/*
 * Unix-domain socket address (unix(7)). The kernel copies the first `addrlen` bytes;
 * sloplibc callers pass offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1 so
 * that the terminating NUL is included.
 */
struct sockaddr_un {
    unsigned short sun_family;
    char sun_path[UNIX_PATH_MAX];
};

#endif
