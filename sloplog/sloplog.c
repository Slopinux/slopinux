/*
 * sloplog: journal query client (D-019). It asks sloplogd for a snapshot and, with -f,
 * polls for new records with after=<last sequence>.
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "protocol.h"

struct options {
    const char *service;
    unsigned int tail;
    int follow;
};

static int query_path(char *path, size_t cap)
{
    const char *dir = getenv(SLOPLOG_SOCKET_DIR_ENV);

    if (dir == NULL)
        dir = SLOPLOG_SOCKET_DIR;
    return snprintf(path, cap, "%s/logq.sock", dir) < (int)cap ? 0 : -1;
}

static int connect_query(void)
{
    struct sockaddr_un addr;
    char path[108];
    socklen_t len;
    int fd;

    if (query_path(path, sizeof path) != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        (void)close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    (void)strcpy(addr.sun_path, path);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, len) != 0) {
        (void)close(fd);
        return -1;
    }
    return fd;
}

static int read_line(int fd, char *buffer, size_t cap)
{
    size_t used = 0;

    while (used + 1 < cap) {
        char c;
        ssize_t n = read(fd, &c, 1);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        if (c == '\n')
            break;
        buffer[used++] = c;
    }
    buffer[used] = '\0';
    return (int)used;
}

static int read_exact(int fd, char *buffer, size_t len)
{
    size_t used = 0;

    while (used < len) {
        ssize_t n = read(fd, buffer + used, len - used);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        used += (size_t)n;
    }
    return 0;
}

static int parse_u64(const char *text, unsigned long long *value)
{
    unsigned long long number = 0;

    if (text == NULL || *text == '\0')
        return -1;
    while (*text != '\0') {
        unsigned int digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned int)(*text - '0');
        if (number > (0xffffffffffffffffULL - digit) / 10ULL)
            return -1;
        number = number * 10ULL + digit;
        text++;
    }
    *value = number;
    return 0;
}

static int parse_uint(const char *text, unsigned int *value)
{
    unsigned long long number;

    if (parse_u64(text, &number) != 0 || number > 0xffffffffULL)
        return -1;
    *value = (unsigned int)number;
    return 0;
}

static void print_prefix(unsigned long long timestamp, int pid,
                         const char *service, const char *stream)
{
    time_t seconds = (time_t)(timestamp / 1000000000ULL);
    struct tm tm;
    char when[32];

    if (localtime_r(&seconds, &tm) != NULL &&
        strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm) != 0)
        (void)printf("%s ", when);
    else
        (void)printf("%llu ", timestamp);
    (void)printf("%s[%d]%s: ", service, pid,
                 strcmp(stream, "err") == 0 ? "!" : "");
}

static int query_once(const struct options *options, unsigned long long after,
                      unsigned long long *next_seq, unsigned long *dropped)
{
    char request[512];
    char line[512];
    char payload[SLOPLOG_ENTRY_MAX];
    int fd;
    int n;

    fd = connect_query();
    if (fd < 0) {
        (void)fprintf(stderr, "sloplog: cannot connect to %s: errno %d\n",
                      SLOPLOG_QUERY_SOCKET, errno);
        return -1;
    }
    if (options->service != NULL)
        n = snprintf(request, sizeof request,
                     "QUERY service=%s tail=%u after=%llu\n", options->service,
                     options->tail, after);
    else
        n = snprintf(request, sizeof request, "QUERY tail=%u after=%llu\n",
                     options->tail, after);
    if (n <= 0 || (size_t)n >= sizeof request ||
        write(fd, request, (size_t)n) != (ssize_t)n) {
        (void)fprintf(stderr, "sloplog: cannot send the query: errno %d\n", errno);
        (void)close(fd);
        return -1;
    }

    for (;;) {
        char *save = NULL;
        char *tag;
        char *seq;
        char *stamp;
        char *pid;
        char *service;
        char *stream;
        char *len;
        unsigned long long seq_number;
        unsigned long long timestamp;
        unsigned int process;
        unsigned int payload_len;

        if (read_line(fd, line, sizeof line) < 0) {
            (void)fprintf(stderr, "sloplog: malformed response\n");
            (void)close(fd);
            return -1;
        }
        tag = strtok_r(line, " ", &save);
        if (tag != NULL && strcmp(tag, "END") == 0) {
            char *next = strtok_r(NULL, " ", &save);
            char *lost = strtok_r(NULL, " ", &save);

            if (next != NULL && parse_u64(next, next_seq) != 0)
                *next_seq = after;
            if (lost != NULL) {
                unsigned long long value;

                if (parse_u64(lost, &value) == 0)
                    *dropped = (unsigned long)value;
            }
            (void)close(fd);
            return 0;
        }
        seq = strtok_r(NULL, " ", &save);
        stamp = strtok_r(NULL, " ", &save);
        pid = strtok_r(NULL, " ", &save);
        service = strtok_r(NULL, " ", &save);
        stream = strtok_r(NULL, " ", &save);
        len = strtok_r(NULL, " ", &save);
        if (tag == NULL || strcmp(tag, "ENTRY") != 0 || seq == NULL ||
            stamp == NULL || pid == NULL || service == NULL || stream == NULL ||
            len == NULL || parse_u64(seq, &seq_number) != 0 ||
            parse_u64(stamp, &timestamp) != 0 || parse_uint(pid, &process) != 0 ||
            parse_uint(len, &payload_len) != 0 || payload_len > sizeof payload) {
            (void)fprintf(stderr, "sloplog: malformed entry\n");
            (void)close(fd);
            return -1;
        }
        if (read_exact(fd, payload, payload_len) != 0) {
            (void)fprintf(stderr, "sloplog: truncated entry\n");
            (void)close(fd);
            return -1;
        }
        print_prefix(timestamp, (int)process, service, stream);
        if (payload_len > 0)
            (void)fwrite(payload, 1, payload_len, stdout);
        if (payload_len == 0 || payload[payload_len - 1] != '\n')
            (void)putchar('\n');
        *next_seq = seq_number;
    }
}

static void usage(void)
{
    (void)printf("usage: sloplog [-u SERVICE] [-n COUNT] [-f]\n");
}

int main(int argc, char **argv)
{
    struct options options = { NULL, 0, 0 };
    int i;
    unsigned long long after = 0;
    unsigned long long next_seq = 0;
    unsigned long dropped = 0;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        }
        if (strcmp(argv[i], "-f") == 0) {
            options.follow = 1;
        } else if (strcmp(argv[i], "-u") == 0 && i + 1 < argc) {
            options.service = argv[++i];
        } else if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) {
            if (parse_uint(argv[++i], &options.tail) != 0) {
                usage();
                return 2;
            }
        } else {
            usage();
            return 2;
        }
    }
    if (options.follow && options.tail == 0)
        options.tail = 10;

    for (;;) {
        unsigned long old_dropped = dropped;

        if (query_once(&options, after, &next_seq, &dropped) != 0)
            return 1;
        if (dropped != old_dropped) {
            if (dropped > old_dropped)
                (void)fprintf(stderr,
                              "sloplog: %lu record(s) dropped by the ring\n",
                              dropped - old_dropped);
            else
                (void)fprintf(stderr, "sloplog: the journal was restarted\n");
        }
        if (!options.follow) {
            (void)fflush(stdout);
            return 0;
        }
        if (next_seq == 0 || next_seq < after)
            after = 0;
        else
            after = next_seq - 1;
        options.tail = 0;
        {
            struct timespec delay = { 0, 250000000L };

            while (nanosleep(&delay, &delay) != 0 && errno == EINTR)
                ;
        }
    }
}
