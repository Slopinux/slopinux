/*
 * slopctl: command-line client for slopinit's control socket (D-019).
 */

#include <errno.h>
#include <slopio.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "slopinit.h"

static void usage(void)
{
    (void)printf("usage: slopctl list|status NAME|start NAME|stop NAME|restart NAME|"
                 "reload [NAME]|enable [--now] NAME|disable NAME|poweroff|reboot\n");
}

static int upper_command(const char *command, char *out, size_t cap)
{
    size_t i = 0;

    while (command[i] != '\0' && i + 1 < cap) {
        char c = command[i];

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        out[i] = c;
        i++;
    }
    out[i] = '\0';
    return command[i] == '\0';
}

static int connect_control(void)
{
    struct sockaddr_un addr;
    socklen_t len;
    int fd;

    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(SLOPINIT_CONTROL_SOCKET) >= sizeof addr.sun_path) {
        (void)close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    (void)strcpy(addr.sun_path, SLOPINIT_CONTROL_SOCKET);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
                      strlen(SLOPINIT_CONTROL_SOCKET) + 1);
    if (connect(fd, (struct sockaddr *)&addr, len) != 0) {
        (void)close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char **argv)
{
    char command[32];
    char request[SLOPINIT_CONTROL_LINE_MAX];
    char response[65536];
    const char *name = NULL;
    int now = 0;
    size_t response_len = 0;
    int fd;
    int n;

    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage();
        return 0;
    }
    if (argc < 2 || argc > 4) {
        usage();
        return 2;
    }
    if (!upper_command(argv[1], command, sizeof command)) {
        usage();
        return 2;
    }
    if (strcmp(command, "LIST") == 0 || strcmp(command, "POWEROFF") == 0 ||
        strcmp(command, "REBOOT") == 0) {
        if (argc != 2) {
            usage();
            return 2;
        }
    } else if (strcmp(command, "RELOAD") == 0) {
        if (argc == 3)
            name = argv[2];
        else if (argc != 2) {
            usage();
            return 2;
        }
    } else if (strcmp(command, "ENABLE") == 0) {
        if (argc == 3) {
            name = argv[2];
        } else if (argc == 4) {
            if (strcmp(argv[2], "--now") == 0) {
                now = 1;
                name = argv[3];
            } else if (strcmp(argv[3], "--now") == 0) {
                now = 1;
                name = argv[2];
            } else {
                usage();
                return 2;
            }
        } else {
            usage();
            return 2;
        }
    } else {
        if (argc != 3) {
            usage();
            return 2;
        }
        name = argv[2];
    }
    if (strcmp(command, "ENABLE") == 0 && now)
        n = snprintf(request, sizeof request, "%s %s NOW\n", command, name);
    else if (name != NULL)
        n = snprintf(request, sizeof request, "%s %s\n", command, name);
    else
        n = snprintf(request, sizeof request, "%s\n", command);
    if (n <= 0 || (size_t)n >= sizeof request) {
        (void)fprintf(stderr, "slopctl: request too long\n");
        return 2;
    }

    fd = connect_control();
    if (fd < 0) {
        (void)fprintf(stderr, "slopctl: cannot connect to %s: errno %d\n",
                      SLOPINIT_CONTROL_SOCKET, errno);
        return 1;
    }
    if (slop_write_all(fd, request, (size_t)n) != 0) {
        (void)fprintf(stderr, "slopctl: cannot send the request: errno %d\n", errno);
        (void)close(fd);
        return 1;
    }
    while (response_len + 1 < sizeof response) {
        ssize_t got = read(fd, response + response_len,
                           sizeof response - response_len - 1);

        if (got > 0) {
            response_len += (size_t)got;
            continue;
        }
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0) {
            (void)fprintf(stderr, "slopctl: read failed: errno %d\n", errno);
            (void)close(fd);
            return 1;
        }
        break;
    }
    (void)close(fd);
    response[response_len] = '\0';

    if (strncmp(response, "ERR ", 4) == 0) {
        (void)fprintf(stderr, "slopctl: %s", response + 4);
        return 1;
    }
    if (strncmp(response, "OK\n", 3) != 0) {
        (void)fprintf(stderr, "slopctl: malformed response\n");
        return 1;
    }
    {
        /* Lines, and every answer to these three commands, end with END (slopinit.h). */
        int lines = strcmp(command, "LIST") == 0 || strcmp(command, "STATUS") == 0 ||
                    strcmp(command, "RELOAD") == 0;
        char *body = response + 3;
        char *end = strstr(response + 2, "\nEND\n");

        if (end != NULL) {
            end[1] = '\0';
        } else if (lines || body[0] != '\0') {
            (void)fprintf(stderr, "slopctl: incomplete response\n");
            return 1;
        }
        if (slop_write_all(1, body, strlen(body)) != 0) {
            (void)fprintf(stderr, "slopctl: cannot write the output: errno %d\n",
                          errno);
            return 1;
        }
    }
    return 0;
}
