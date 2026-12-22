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
#include "util.h"   /* slopinit/util.h: slop_write_all */

struct options {
    const char *service;
    const char *ident;
    unsigned int tail;
    int follow;
};

struct stats {
    unsigned long long disk_drops;
    unsigned long long oversized;
    unsigned long long rate_limited;
    unsigned long long spoofed;
    unsigned long long no_credentials;
    unsigned long long malformed;
    unsigned long long refused_ingest;
    unsigned long long trusted_drops;
    unsigned long long untrusted_drops;
    unsigned long long byte_drops;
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

static void print_prefix(unsigned long long timestamp, int pid, unsigned int uid,
                         unsigned int gid, unsigned int origin,
                         const char *service, const char *ident,
                         const char *stream)
{
    time_t seconds = (time_t)(timestamp / 1000000000ULL);
    struct tm tm;
    char when[32];

    if (localtime_r(&seconds, &tm) != NULL &&
        strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &tm) != 0)
        (void)printf("%s ", when);
    else
        (void)printf("%llu ", timestamp);
    if (origin == 1)
        (void)printf("devlog:%s[%d] uid=%u gid=%u%s: ", ident, pid, uid, gid,
                     strcmp(stream, "err") == 0 ? "!" : "");
    else if (uid != 0 || gid != 0)
        (void)printf("%s[%d] uid=%u gid=%u%s: ", service, pid, uid, gid,
                     strcmp(stream, "err") == 0 ? "!" : "");
    else
        (void)printf("%s[%d]%s: ", service, pid,
                     strcmp(stream, "err") == 0 ? "!" : "");
}

/*
 * Print a record's message without letting it control the reader's terminal or pose
 * as another record. Messages come from any local user through /dev/log. Bytes
 * outside printable ASCII (escape sequences, other C0/C1 controls, DEL and raw
 * non-ASCII) are shown as \xHH, and a backslash as \\ so the escapes are unambiguous.
 * A newline inside the message starts an indented continuation line: every record
 * starts at column 0 with its timestamp, so a message cannot forge a separate record.
 */
static void print_payload(const unsigned char *payload, size_t length)
{
    size_t i;

    if (length > 0 && payload[length - 1] == '\n')
        length--;
    for (i = 0; i < length; i++) {
        unsigned char c = payload[i];

        if (c == '\n')
            (void)fputs("\n    ", stdout);
        else if (c == '\\')
            (void)fputs("\\\\", stdout);
        else if (c == '\t' || (c >= 0x20 && c < 0x7f))
            (void)putchar(c);
        else
            (void)printf("\\x%02x", (unsigned int)c);
    }
    (void)putchar('\n');
}

static void print_stats(const struct stats *old, const struct stats *stats)
{
    if (stats->disk_drops < old->disk_drops ||
        stats->oversized < old->oversized ||
        stats->rate_limited < old->rate_limited ||
        stats->spoofed < old->spoofed ||
        stats->no_credentials < old->no_credentials ||
        stats->malformed < old->malformed ||
        stats->refused_ingest < old->refused_ingest ||
        stats->trusted_drops < old->trusted_drops ||
        stats->untrusted_drops < old->untrusted_drops ||
        stats->byte_drops < old->byte_drops) {
        (void)fprintf(stderr, "sloplog: the journal daemon restarted\n");
        return;
    }
    if (stats->disk_drops > old->disk_drops)
        (void)fprintf(stderr,
                      "sloplog: %llu record(s) dropped because the journal could "
                      "not be written\n",
                      stats->disk_drops - old->disk_drops);
    if (stats->oversized > old->oversized)
        (void)fprintf(stderr, "sloplog: %llu oversized /dev/log datagram(s) "
                              "rejected\n",
                      stats->oversized - old->oversized);
    if (stats->rate_limited > old->rate_limited)
        (void)fprintf(stderr, "sloplog: %llu journal record(s) rate-limited\n",
                      stats->rate_limited - old->rate_limited);
    if (stats->spoofed > old->spoofed)
        (void)fprintf(stderr,
                      "sloplog: %llu /dev/log ident(s) matched a managed service "
                      "name\n",
                      stats->spoofed - old->spoofed);
    if (stats->no_credentials > old->no_credentials)
        (void)fprintf(stderr, "sloplog: %llu /dev/log datagram(s) had no "
                              "credentials\n",
                      stats->no_credentials - old->no_credentials);
    if (stats->malformed > old->malformed)
        (void)fprintf(stderr, "sloplog: %llu malformed /dev/log datagram(s)\n",
                      stats->malformed - old->malformed);
    if (stats->refused_ingest > old->refused_ingest)
        (void)fprintf(stderr,
                      "sloplog: %llu ingest connection(s) refused because all "
                      "slots were in use\n",
                      stats->refused_ingest - old->refused_ingest);
    if (stats->byte_drops > old->byte_drops)
        (void)fprintf(stderr,
                      "sloplog: %llu untrusted record(s) dropped by the storage quota\n",
                      stats->byte_drops - old->byte_drops);
}

static int query_once(const struct options *options, unsigned long long after,
                      unsigned long long *next_seq, struct stats *stats)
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
    if (options->service != NULL && options->ident != NULL)
        n = snprintf(request, sizeof request,
                     "QUERY service=%s ident=%s tail=%u after=%llu\n",
                     options->service, options->ident, options->tail, after);
    else if (options->service != NULL)
        n = snprintf(request, sizeof request,
                     "QUERY service=%s tail=%u after=%llu\n", options->service,
                     options->tail, after);
    else if (options->ident != NULL)
        n = snprintf(request, sizeof request,
                     "QUERY ident=%s tail=%u after=%llu\n", options->ident,
                     options->tail, after);
    else
        n = snprintf(request, sizeof request, "QUERY tail=%u after=%llu\n",
                     options->tail, after);
    if (n <= 0 || (size_t)n >= sizeof request) {
        (void)fprintf(stderr, "sloplog: query too long\n");
        (void)close(fd);
        return -1;
    }
    if (slop_write_all(fd, request, (size_t)n) != 0) {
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
        char *uid;
        char *gid;
        char *origin;
        char *service;
        char *ident;
        char *stream;
        char *len;
        unsigned long long seq_number;
        unsigned long long timestamp;
        unsigned int process;
        unsigned int user;
        unsigned int group;
        unsigned int source;
        unsigned int payload_len;

        if (read_line(fd, line, sizeof line) < 0) {
            (void)fprintf(stderr, "sloplog: malformed response\n");
            (void)close(fd);
            return -1;
        }
        tag = strtok_r(line, " ", &save);
        if (tag != NULL && strcmp(tag, "END") == 0) {
            char *next = strtok_r(NULL, " ", &save);
            struct stats received = *stats;
            unsigned long long value;

            if (next != NULL && parse_u64(next, next_seq) != 0)
                *next_seq = after;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.disk_drops = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.oversized = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.rate_limited = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.spoofed = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.no_credentials = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.malformed = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.refused_ingest = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.trusted_drops = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.untrusted_drops = value;
            if (parse_u64(strtok_r(NULL, " ", &save), &value) == 0)
                received.byte_drops = value;
            *stats = received;
            (void)close(fd);
            return 0;
        }
        seq = strtok_r(NULL, " ", &save);
        stamp = strtok_r(NULL, " ", &save);
        pid = strtok_r(NULL, " ", &save);
        uid = strtok_r(NULL, " ", &save);
        gid = strtok_r(NULL, " ", &save);
        origin = strtok_r(NULL, " ", &save);
        service = strtok_r(NULL, " ", &save);
        ident = strtok_r(NULL, " ", &save);
        stream = strtok_r(NULL, " ", &save);
        len = strtok_r(NULL, " ", &save);
        if (tag == NULL || strcmp(tag, "ENTRY") != 0 || seq == NULL ||
            stamp == NULL || pid == NULL || uid == NULL || gid == NULL ||
            origin == NULL || service == NULL || ident == NULL ||
            stream == NULL || len == NULL ||
            parse_u64(seq, &seq_number) != 0 ||
            parse_u64(stamp, &timestamp) != 0 || parse_uint(pid, &process) != 0 ||
            parse_uint(uid, &user) != 0 || parse_uint(gid, &group) != 0 ||
            parse_uint(origin, &source) != 0 || source > 1 ||
            (strcmp(stream, "out") != 0 && strcmp(stream, "err") != 0) ||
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
        print_prefix(timestamp, (int)process, user, group, source, service, ident,
                     stream);
        print_payload((const unsigned char *)payload, payload_len);
        *next_seq = seq_number;
    }
}

static void usage(void)
{
    (void)printf("usage: sloplog [-u SERVICE] [-i IDENT] [-n COUNT] [-f]\n");
}

int main(int argc, char **argv)
{
    struct options options = { NULL, NULL, 0, 0 };
    int i;
    unsigned long long after = 0;
    unsigned long long next_seq = 0;
    struct stats stats = { 0 };

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        }
        if (strcmp(argv[i], "-f") == 0) {
            options.follow = 1;
        } else if (strcmp(argv[i], "-u") == 0 && i + 1 < argc) {
            options.service = argv[++i];
        } else if (strcmp(argv[i], "-i") == 0 && i + 1 < argc) {
            options.ident = argv[++i];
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
        struct stats old = stats;

        if (query_once(&options, after, &next_seq, &stats) != 0)
            return 1;
        print_stats(&old, &stats);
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
