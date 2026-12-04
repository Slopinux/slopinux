/*
 * sloplogd: the in-memory journal daemon (D-019). It accepts framed records from
 * slopinit, login and other root-only writers (a few connections at once) and answers
 * snapshot queries from sloplog. It is an ordinary service, not part of PID 1; a
 * restart loses the volatile ring.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "protocol.h"

struct log_entry {
    unsigned long seq;
    unsigned long long timestamp;
    int pid;
    char service[64];
    char stream[4];
    unsigned short len;
    char data[SLOPLOG_ENTRY_MAX];
};

struct ingest {
    int fd;
    char buffer[SLOPLOG_HEADER_MAX + SLOPLOG_ENTRY_MAX];
    size_t len;
    int have_header;
    unsigned long long timestamp;
    int pid;
    char service[64];
    char stream[4];
    size_t payload_len;
    size_t payload_used;
    char payload[SLOPLOG_ENTRY_MAX];
};

static struct log_entry ring[SLOPLOG_RING_ENTRIES];
static unsigned int ring_start;
static unsigned int ring_count;
static unsigned long next_seq = 1;
static unsigned long dropped;
static int ingest_listener = -1;
static int query_listener = -1;
#define SLOPLOG_INGEST_CLIENTS 4
static struct ingest ingest_clients[SLOPLOG_INGEST_CLIENTS];

static int write_all(int fd, const void *buffer, size_t len)
{
    const unsigned char *p = buffer;
    size_t done = 0;

    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        done += (size_t)n;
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

static void add_entry(unsigned long long timestamp, int pid, const char *service,
                      const char *stream, const char *data, size_t len)
{
    struct log_entry *entry;

    if (len > SLOPLOG_ENTRY_MAX)
        len = SLOPLOG_ENTRY_MAX;
    if (ring_count == SLOPLOG_RING_ENTRIES) {
        ring_start = (ring_start + 1) % SLOPLOG_RING_ENTRIES;
        ring_count--;
        if (dropped != (unsigned long)-1)
            dropped++;
    }
    entry = &ring[(ring_start + ring_count) % SLOPLOG_RING_ENTRIES];
    entry->seq = next_seq++;
    entry->timestamp = timestamp;
    entry->pid = pid;
    (void)snprintf(entry->service, sizeof entry->service, "%s", service);
    (void)snprintf(entry->stream, sizeof entry->stream, "%s", stream);
    entry->len = (unsigned short)len;
    if (len != 0)
        memcpy(entry->data, data, len);
    ring_count++;
}

static int parse_header(struct ingest *client, char *line)
{
    char *save = NULL;
    char *tag = strtok_r(line, " ", &save);
    char *ts = strtok_r(NULL, " ", &save);
    char *pid = strtok_r(NULL, " ", &save);
    char *service = strtok_r(NULL, " ", &save);
    char *stream = strtok_r(NULL, " ", &save);
    char *len = strtok_r(NULL, " ", &save);
    unsigned long long stamp;
    unsigned int process;
    unsigned int payload;

    if (tag == NULL || strcmp(tag, "RECORD") != 0 || ts == NULL || pid == NULL ||
        service == NULL || stream == NULL || len == NULL ||
        strtok_r(NULL, " ", &save) != NULL)
        return -1;
    if (parse_u64(ts, &stamp) != 0 || parse_uint(pid, &process) != 0 ||
        parse_uint(len, &payload) != 0)
        return -1;
    if (strlen(service) >= sizeof client->service ||
        (strcmp(stream, "out") != 0 && strcmp(stream, "err") != 0) ||
        payload > SLOPLOG_ENTRY_MAX)
        return -1;
    client->timestamp = stamp;
    client->pid = (int)process;
    (void)snprintf(client->service, sizeof client->service, "%s", service);
    (void)snprintf(client->stream, sizeof client->stream, "%s", stream);
    client->payload_len = payload;
    client->payload_used = 0;
    return 0;
}

static void ingest_process(struct ingest *client)
{
    for (;;) {
        char *newline;

        if (!client->have_header) {
            newline = memchr(client->buffer, '\n', client->len);
            if (newline == NULL)
                return;
            *newline = '\0';
            if (parse_header(client, client->buffer) != 0) {
                (void)close(client->fd);
                client->fd = -1;
                client->len = 0;
                return;
            }
            {
                size_t used = (size_t)(newline - client->buffer) + 1;

                memmove(client->buffer, client->buffer + used, client->len - used);
                client->len -= used;
            }
            client->have_header = 1;
        }
        if (client->payload_len == 0) {
            add_entry(client->timestamp, client->pid, client->service,
                      client->stream, client->payload, 0);
            client->have_header = 0;
            continue;
        }
        if (client->len > 0 && client->have_header) {
            size_t need = client->payload_len - client->payload_used;
            size_t take = client->len < need ? client->len : need;

            memcpy(client->payload + client->payload_used, client->buffer, take);
            client->payload_used += take;
            memmove(client->buffer, client->buffer + take, client->len - take);
            client->len -= take;
            if (client->payload_used == client->payload_len) {
                add_entry(client->timestamp, client->pid, client->service,
                          client->stream, client->payload, client->payload_len);
                client->have_header = 0;
                client->payload_len = 0;
                continue;
            }
        }
        return;
    }
}

static void ingest_read(struct ingest *client)
{
    while (client->fd >= 0 && client->len < sizeof client->buffer) {
        ssize_t n = read(client->fd, client->buffer + client->len,
                         sizeof client->buffer - client->len);

        if (n > 0) {
            client->len += (size_t)n;
            ingest_process(client);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        (void)close(client->fd);
        client->fd = -1;
        client->len = 0;
        client->have_header = 0;
        return;
    }
    if (client->len == sizeof client->buffer) {
        /* A record that cannot fit is a protocol violation. */
        (void)close(client->fd);
        client->fd = -1;
        client->len = 0;
        client->have_header = 0;
    }
}

static int make_listener(const char *path)
{
    struct sockaddr_un addr;
    socklen_t len;
    int fd;

    (void)unlink(path);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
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
    if (bind(fd, (struct sockaddr *)&addr, len) != 0 ||
        chmod(path, 0600) != 0 || listen(fd, 8) != 0) {
        (void)close(fd);
        return -1;
    }
    return fd;
}

static int read_query_line(int fd, char *line, size_t cap)
{
    size_t used = 0;

    while (used + 1 < cap) {
        struct pollfd pfd;
        ssize_t n;

        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, 1000) <= 0)
            return -1;
        n = read(fd, line + used, cap - used - 1);
        if (n <= 0)
            return -1;
        used += (size_t)n;
        if (memchr(line, '\n', used) != NULL)
            break;
    }
    if (used == 0 || line[used - 1] != '\n')
        return -1;
    line[used - 1] = '\0';
    return (int)used;
}

static void handle_query(int fd)
{
    char line[256];
    char *save = NULL;
    char *tag;
    char *service = NULL;
    unsigned int tail = 0;
    unsigned int limit = 0;
    unsigned long long after = 0;
    unsigned int total = 0;
    unsigned int skip;
    unsigned int emitted = 0;
    unsigned int i;
    char header[SLOPLOG_HEADER_MAX];

    if (read_query_line(fd, line, sizeof line) < 0) {
        (void)close(fd);
        return;
    }
    tag = strtok_r(line, " ", &save);
    if (tag == NULL || strcmp(tag, "QUERY") != 0) {
        (void)close(fd);
        return;
    }
    while ((tag = strtok_r(NULL, " ", &save)) != NULL) {
        if (strncmp(tag, "service=", 8) == 0)
            service = tag + 8;
        else if (strncmp(tag, "tail=", 5) == 0 &&
                 parse_uint(tag + 5, &tail) != 0) {
            (void)close(fd);
            return;
        } else if (strncmp(tag, "limit=", 6) == 0 &&
                   parse_uint(tag + 6, &limit) != 0) {
            (void)close(fd);
            return;
        } else if (strncmp(tag, "after=", 6) == 0 &&
                   parse_u64(tag + 6, &after) != 0) {
            (void)close(fd);
            return;
        }
    }

    for (i = 0; i < ring_count; i++) {
        struct log_entry *entry =
            &ring[(ring_start + i) % SLOPLOG_RING_ENTRIES];

        if (entry->seq <= after)
            continue;
        if (service != NULL && strcmp(service, entry->service) != 0)
            continue;
        total++;
    }
    skip = tail != 0 && total > tail ? total - tail : 0;

    for (i = 0; i < ring_count; i++) {
        struct log_entry *entry =
            &ring[(ring_start + i) % SLOPLOG_RING_ENTRIES];
        int n;

        if (entry->seq <= after)
            continue;
        if (service != NULL && strcmp(service, entry->service) != 0)
            continue;
        if (skip != 0) {
            skip--;
            continue;
        }
        if (limit != 0 && emitted >= limit)
            break;
        n = snprintf(header, sizeof header, "ENTRY %lu %llu %d %s %s %u\n",
                     entry->seq, entry->timestamp, entry->pid, entry->service,
                     entry->stream, (unsigned int)entry->len);
        if (n <= 0 || (size_t)n >= sizeof header ||
            write_all(fd, header, (size_t)n) != 0 ||
            write_all(fd, entry->data, entry->len) != 0) {
            (void)close(fd);
            return;
        }
        emitted++;
    }
    {
        int n = snprintf(header, sizeof header, "END %lu %lu\n", next_seq, dropped);

        if (n > 0)
            (void)write_all(fd, header, (size_t)n);
    }
    (void)close(fd);
}

static int make_path(char *buffer, size_t cap, const char *name)
{
    const char *dir = getenv(SLOPLOG_SOCKET_DIR_ENV);

    if (dir == NULL)
        dir = SLOPLOG_SOCKET_DIR;
    return snprintf(buffer, cap, "%s/%s", dir, name) < (int)cap ? 0 : -1;
}

int main(void)
{
    struct pollfd fds[SLOPLOG_INGEST_CLIENTS + 2];
    sigset_t empty;
    char ingest_path[108];
    char query_path[108];
    const char *dir = getenv(SLOPLOG_SOCKET_DIR_ENV);
    int i;

    if (dir == NULL)
        dir = SLOPLOG_SOCKET_DIR;
    (void)sigemptyset(&empty);
    (void)sigprocmask(SIG_SETMASK, &empty, NULL);
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        (void)fprintf(stderr, "sloplogd: cannot create %s: errno %d\n", dir,
                      errno);
        return 1;
    }
    if (make_path(ingest_path, sizeof ingest_path, "log.sock") != 0 ||
        make_path(query_path, sizeof query_path, "logq.sock") != 0) {
        (void)fprintf(stderr, "sloplogd: socket path too long\n");
        return 1;
    }
    for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++)
        ingest_clients[i].fd = -1;
    (void)umask(077);
    ingest_listener = make_listener(ingest_path);
    query_listener = make_listener(query_path);
    (void)umask(022);
    if (ingest_listener < 0 || query_listener < 0) {
        (void)fprintf(stderr, "sloplogd: cannot bind sockets: errno %d\n", errno);
        return 1;
    }
    (void)printf("sloplogd: ready\n");
    (void)fflush(stdout);

    for (;;) {
        int ret;

        fds[0].fd = ingest_listener;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++) {
            fds[1 + i].fd = ingest_clients[i].fd;
            fds[1 + i].events = POLLIN;
            fds[1 + i].revents = 0;
        }
        fds[SLOPLOG_INGEST_CLIENTS + 1].fd = query_listener;
        fds[SLOPLOG_INGEST_CLIENTS + 1].events = POLLIN;
        fds[SLOPLOG_INGEST_CLIENTS + 1].revents = 0;
        ret = poll(fds, SLOPLOG_INGEST_CLIENTS + 2, -1);
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            (void)fprintf(stderr, "sloplogd: poll failed: errno %d\n", errno);
            return 1;
        }
        if (fds[SLOPLOG_INGEST_CLIENTS + 1].revents & POLLIN) {
            int fd = accept(query_listener, NULL, NULL);

            if (fd >= 0)
                handle_query(fd);
        }
        for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++) {
            if (ingest_clients[i].fd >= 0 && fds[1 + i].revents != 0)
                ingest_read(&ingest_clients[i]);
        }
        if (fds[0].revents & POLLIN) {
            int fd = accept4(ingest_listener, NULL, NULL,
                             SOCK_CLOEXEC | SOCK_NONBLOCK);

            if (fd >= 0) {
                int slot = -1;

                for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++) {
                    if (ingest_clients[i].fd < 0) {
                        slot = i;
                        break;
                    }
                }
                if (slot < 0) {
                    (void)close(fd);
                } else {
                    ingest_clients[slot].fd = fd;
                    ingest_clients[slot].len = 0;
                    ingest_clients[slot].have_header = 0;
                    ingest_clients[slot].payload_len = 0;
                    ingest_clients[slot].payload_used = 0;
                }
            }
        }
    }
}
