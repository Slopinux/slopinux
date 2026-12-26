/*
 * slopctl with another socket, for test_slopctl.py: the program's own source, but connect() goes to the
 * socket SOCKET instead of PID 1's. So it can run on the build host, where it must never reach
 * a real slopinit.
 *
 * usage: slopctl-at-path SOCKET [ARGUMENT...]
 */
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static const char *test_socket;

static int test_connect(int fd, const struct sockaddr *address, socklen_t length)
{
    static const char wanted[] = "/run/slop/control.sock";
    const struct sockaddr_un *given = (const struct sockaddr_un *)address;
    struct sockaddr_un other;

    if (length != offsetof(struct sockaddr_un, sun_path) + sizeof wanted ||
        given->sun_family != AF_UNIX || strcmp(given->sun_path, wanted) != 0 ||
        strlen(test_socket) >= sizeof other.sun_path)
        _exit(99);
    memset(&other, 0, sizeof other);
    other.sun_family = AF_UNIX;
    memcpy(other.sun_path, test_socket, strlen(test_socket) + 1);
    return connect(fd, (const struct sockaddr *)&other, sizeof other);
}

#define connect test_connect
#define main program_main
int program_main(int argc, char **argv);
#include "../../slopctl/slopctl.c"
#undef main

int main(int argc, char **argv)
{
    if (argc < 2)
        return 98;
    test_socket = argv[1];
    return program_main(argc - 1, argv + 1);
}
