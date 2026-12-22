/*
 * tee: copy standard input to standard output and to named files.
 * -a appends instead of truncating. Write failures name the failed output and
 * do not stop the remaining outputs.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

struct tee_output {
    int fd;
    const char *name;
};

static int write_all(int fd, const char *data, size_t length)
{
    while (length > 0) {
        ssize_t written = write(fd, data, length);

        if (written < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (written == 0) {
            errno = EIO;
            return -1;
        }
        data += written;
        length -= (size_t)written;
    }
    return 0;
}

int cmd_tee(int argc, char **argv)
{
    int append = 0;
    int first = 1;
    int result = 0;
    int stdout_failed = 0;
    int count = 0;
    int live_files = 0;
    struct tee_output *outputs = NULL;
    char buffer[8192];
    const struct sigaction ignore_pipe = { .sa_handler = SIG_IGN };

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        }
        if (strcmp(argv[first], "-a") == 0) {
            append = 1;
            first++;
        } else {
            return box_usage("[-a] [FILE...]");
        }
    }
    /* A disconnected reader must fail only its own output with EPIPE. */
    if (sigaction(SIGPIPE, &ignore_pipe, NULL) != 0) {
        box_perror("SIGPIPE");
        return 1;
    }
    if (argc - first > 0) {
        outputs = calloc((size_t)(argc - first), sizeof *outputs);
    } else {
        outputs = calloc(1, sizeof *outputs);
    }
    if (outputs == NULL) {
        box_error("out of memory");
        return 1;
    }
    /* If stdout is closed, open() may reuse descriptor 1 for a file. */
    if (fcntl(1, F_GETFD) < 0) {
        box_perror("standard output");
        stdout_failed = 1;
        result = 1;
    }
    for (int i = first; i < argc; i++) {
        int flags = O_WRONLY | O_CREAT | O_CLOEXEC |
                    (append ? O_APPEND : O_TRUNC);
        int fd = open(argv[i], flags, 0666);

        if (fd < 0) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        outputs[count].fd = fd;
        outputs[count].name = argv[i];
        count++;
    }
    live_files = count;
    while (!stdout_failed || live_files > 0) {
        ssize_t got = read(0, buffer, sizeof buffer);

        if (got < 0) {
            if (errno == EINTR)
                continue;
            box_perror("standard input");
            result = 1;
            break;
        }
        if (got == 0)
            break;
        if (!stdout_failed &&
            write_all(1, buffer, (size_t)got) != 0) {
            box_error("standard output: write error: %s", strerror(errno));
            stdout_failed = 1;
            result = 1;
        }
        for (int i = 0; i < count; i++) {
            if (outputs[i].fd < 0)
                continue;
            if (write_all(outputs[i].fd, buffer, (size_t)got) != 0) {
                int saved = errno;

                (void)close(outputs[i].fd);
                outputs[i].fd = -1;
                live_files--;
                errno = saved;
                box_perror(outputs[i].name);
                result = 1;
            }
        }
    }
    for (int i = 0; i < count; i++) {
        if (outputs[i].fd < 0)
            continue;
        if (close(outputs[i].fd) != 0) {
            box_perror(outputs[i].name);
            result = 1;
        }
    }
    free(outputs);
    return result;
}
