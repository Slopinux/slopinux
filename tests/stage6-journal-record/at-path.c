/*
 * stage6-journal-record with another socket, for test_record.py: the program's own source, but
 * connect() goes to the socket SOCKET instead of sloplogd's. So it can run on the build host.
 *
 * usage: stage6-journal-record-at-path SOCKET [ARGUMENT...]
 */
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static const char *test_socket;

static int test_connect(int fd, const struct sockaddr *address, socklen_t length)
{
    const struct sockaddr_un *wanted = (const struct sockaddr_un *)address;
    struct sockaddr_un other;

    if (length != sizeof other || wanted->sun_family != AF_UNIX ||
        strcmp(wanted->sun_path, "/run/slop/log.sock") != 0 ||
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
#include "../../stage6-journal-record/journal-record.c"
#undef main

int main(int argc, char **argv)
{
    if (argc < 2)
        return 98;
    test_socket = argv[1];
    return program_main(argc - 1, argv + 1);
}
