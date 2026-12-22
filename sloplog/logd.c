/*
 * sloplogd: the persistent journal daemon (Stage 6 #7, D-053).
 *
 * Root-only Unix stream sockets keep the Stage 3 protocol: slopinit and the fixed
 * login writer send managed records to /run/slop/log.sock, and sloplog queries
 * /run/slop/logq.sock. /dev/log is a separate root:root 0666 datagram socket whose
 * records use kernel-supplied SCM_CREDENTIALS and a sanitized sender-declared ident;
 * that ident is never a managed service name. Records are appended to
 * /var/log/slop/journal.log with a checksum and fsync.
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
#include <time.h>
#include <unistd.h>

#include "config.h"
#include "journal.h"
#include "protocol.h"
#include "ratelimit.h"

#define KNOWN_SERVICES 64

struct log_ingest {
    int fd;
    char buffer[SLOPLOG_HEADER_MAX + SLOPLOG_ENTRY_MAX];
    size_t len;
    int have_header;
    unsigned long long timestamp;
    int pid;
    uid_t uid;
    gid_t gid;
    int has_uid;
    char service[JOURNAL_SERVICE_MAX];
    char stream[4];
    size_t payload_len;
    size_t payload_used;
    char payload[SLOPLOG_ENTRY_MAX];
};

struct emit_context {
    int fd;
    unsigned long long skip;
    unsigned int limit;
    unsigned int emitted;
    int failed;
};

static struct journal_store journal;
static struct journal_store untrusted;
static struct rate_table byte_limits;
static unsigned long long byte_drops;
static unsigned long long trusted_drops;
static unsigned long long untrusted_drops;
static struct sloplog_config configuration;
#define SLOPLOG_INGEST_CLIENTS 4
static struct log_ingest ingest_clients[SLOPLOG_INGEST_CLIENTS];
static struct rate_table rate_limits;
static char known_services[KNOWN_SERVICES][JOURNAL_SERVICE_MAX];
static unsigned int known_service_count;
static unsigned long long oversized_datagrams;
static unsigned long long rate_limited_datagrams;
static unsigned long long spoofed_idents;
static unsigned long long missing_credentials;
static unsigned long long malformed_datagrams;
static unsigned long long refused_ingest_connections;
static int ingest_refusing;
static uid_t daemon_uid;
static gid_t daemon_gid;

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

static unsigned long long realtime_ns(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_REALTIME, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000000000ULL +
           (unsigned long long)ts.tv_nsec;
}

static unsigned long long monotonic_ns(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (unsigned long long)ts.tv_sec * 1000000000ULL +
           (unsigned long long)ts.tv_nsec;
}

static int valid_service_name(const char *name)
{
    size_t length = 0;

    if (name == NULL || *name == '\0')
        return 0;
    while (name[length] != '\0') {
        char c = name[length];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        length++;
        if (length >= JOURNAL_SERVICE_MAX)
            return 0;
    }
    return 1;
}

static int valid_ident_name(const char *name)
{
    size_t length = 0;

    if (name == NULL || *name == '\0')
        return 0;
    while (name[length] != '\0') {
        char c = name[length];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
        length++;
        if (length >= JOURNAL_IDENT_MAX)
            return 0;
    }
    return 1;
}

static void copy_text(char *destination, size_t capacity, const char *source)
{
    size_t length = strlen(source);

    if (length >= capacity)
        length = capacity - 1;
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static void remember_service(const char *service)
{
    unsigned int i;

    for (i = 0; i < known_service_count; i++) {
        if (strcmp(known_services[i], service) == 0)
            return;
    }
    if (known_service_count < KNOWN_SERVICES) {
        copy_text(known_services[known_service_count], JOURNAL_SERVICE_MAX,
                  service);
        known_service_count++;
    }
}

static int is_known_service(const char *ident)
{
    unsigned int i;

    for (i = 0; i < known_service_count; i++) {
        if (strcmp(known_services[i], ident) == 0)
            return 1;
    }
    return 0;
}

static void add_entry(int trusted, unsigned int origin, unsigned long long timestamp,
                      int pid, uid_t uid, gid_t gid, const char *service,
                      const char *ident, const char *stream, const char *data,
                      size_t len)
{
    struct journal_record record;
    struct journal_store *ring = trusted ? &journal : &untrusted;

    memset(&record, 0, sizeof record);
    record.timestamp_ns = timestamp;
    record.pid = pid;
    record.uid = uid;
    record.gid = gid;
    record.origin = origin;
    record.stream = strcmp(stream, "err") == 0 ? JOURNAL_STREAM_ERR
                                               : JOURNAL_STREAM_OUT;
    if (service != NULL && *service != '\0')
        copy_text(record.service, sizeof record.service, service);
    if (ident != NULL && *ident != '\0')
        copy_text(record.ident, sizeof record.ident, ident);
    if (len > JOURNAL_DATA_MAX)
        len = JOURNAL_DATA_MAX;
    record.len = (unsigned int)len;
    if (len != 0)
        memcpy(record.data, data, len);
    if (origin == JOURNAL_ORIGIN_MANAGED)
        remember_service(service);
    if (!trusted) {
        unsigned int cost = JOURNAL_HEADER_SIZE + (unsigned int)strlen(record.service)
                            + (unsigned int)strlen(record.ident) + record.len;
        if (!untrusted.keep_files || !rate_charge(&byte_limits, uid, monotonic_ns(), cost)) {
            byte_drops++;
            untrusted_drops++;
            return;
        }
    }
    ring->next_seq = journal.next_seq;
    if (journal_append(ring, &record) != 0) {
        if (trusted)
            trusted_drops++;
        else
            untrusted_drops++;
        return;
    }
    journal.next_seq = ring->next_seq;
}

static int parse_header(struct log_ingest *client, char *line)
{
    char *save = NULL;
    char *tag = strtok_r(line, " ", &save);
    char *fields[5];
    size_t field_count = 0;
    int have_uid = 0;
    int have_gid = 0;
    uid_t uid = daemon_uid;
    gid_t gid = daemon_gid;
    char *ts;
    char *pid;
    char *service;
    char *stream;
    char *len;
    char *token;
    unsigned long long stamp;
    unsigned int process;
    unsigned int payload;
    unsigned int number;

    if (tag == NULL || strcmp(tag, "RECORD") != 0)
        return -1;
    while ((token = strtok_r(NULL, " ", &save)) != NULL) {
        if (strncmp(token, "uid=", 4) == 0) {
            if (have_uid || parse_uint(token + 4, &number) != 0)
                return -1;
            uid = (uid_t)number;
            have_uid = 1;
        } else if (strncmp(token, "gid=", 4) == 0) {
            if (have_gid || parse_uint(token + 4, &number) != 0)
                return -1;
            gid = (gid_t)number;
            have_gid = 1;
        } else {
            if (field_count >= 5)
                return -1;
            fields[field_count++] = token;
        }
    }
    if (field_count != 5 || have_uid != have_gid)
        return -1;
    ts = fields[0];
    pid = fields[1];
    service = fields[2];
    stream = fields[3];
    len = fields[4];
    if (parse_u64(ts, &stamp) != 0 || parse_uint(pid, &process) != 0 ||
        parse_uint(len, &payload) != 0)
        return -1;
    if (!valid_service_name(service) ||
        (strcmp(stream, "out") != 0 && strcmp(stream, "err") != 0) ||
        payload > SLOPLOG_ENTRY_MAX)
        return -1;
    client->timestamp = stamp;
    client->pid = (int)process;
    client->uid = uid;
    client->gid = gid;
    client->has_uid = have_uid;
    copy_text(client->service, sizeof client->service, service);
    copy_text(client->stream, sizeof client->stream, stream);
    client->payload_len = payload;
    client->payload_used = 0;
    return 0;
}

static void ingest_add(struct log_ingest *client)
{
    if (client->has_uid && client->uid != 0 &&
        !rate_allow(&rate_limits, client->uid, monotonic_ns())) {
        rate_limited_datagrams++;
        untrusted_drops++;
        return;
    }
    add_entry(!client->has_uid || client->uid == 0, JOURNAL_ORIGIN_MANAGED,
              client->timestamp, client->pid, client->uid,
              client->gid, client->service, "", client->stream, client->payload,
              client->payload_len);
}

static void ingest_process(struct log_ingest *client)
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
            ingest_add(client);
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
                ingest_add(client);
                client->have_header = 0;
                client->payload_len = 0;
                continue;
            }
        }
        return;
    }
}

static void ingest_read(struct log_ingest *client)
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

static void devlog_read(int fd)
{
    for (;;) {
        char buffer[JOURNAL_DATA_MAX + 1];
        union {
            struct cmsghdr align;
            char data[CMSG_SPACE(sizeof(struct ucred))];
        } control;
        struct iovec iov;
        struct msghdr message;
        struct ucred credentials;
        struct cmsghdr *cmsg;
        char ident[JOURNAL_IDENT_MAX];
        char *newline;
        size_t ident_len;
        size_t message_len;
        const char *payload;
        ssize_t n;
        int have_credentials = 0;
        size_t i;

        memset(&message, 0, sizeof message);
        memset(&iov, 0, sizeof iov);
        memset(control.data, 0, sizeof control.data);
        iov.iov_base = buffer;
        iov.iov_len = sizeof buffer;
        message.msg_iov = &iov;
        message.msg_iovlen = 1;
        message.msg_control = control.data;
        message.msg_controllen = sizeof control.data;
        n = recvmsg(fd, &message, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return;
            (void)fprintf(stderr, "sloplogd: /dev/log recvmsg failed: errno %d\n",
                          errno);
            return;
        }
        if (n > JOURNAL_DATA_MAX || (message.msg_flags & MSG_TRUNC) != 0) {
            oversized_datagrams++;
            continue;
        }
        for (cmsg = CMSG_FIRSTHDR(&message); cmsg != NULL;
             cmsg = CMSG_NXTHDR(&message, cmsg)) {
            if (cmsg->cmsg_level == SOL_SOCKET &&
                cmsg->cmsg_type == SCM_CREDENTIALS &&
                cmsg->cmsg_len >= CMSG_LEN(sizeof credentials)) {
                memcpy(&credentials, CMSG_DATA(cmsg), sizeof credentials);
                have_credentials = 1;
            }
        }
        if (!have_credentials) {
            missing_credentials++;
            continue;
        }
        if (!rate_allow(&rate_limits, credentials.uid, monotonic_ns())) {
            rate_limited_datagrams++;
            untrusted_drops++;
            continue;
        }
        newline = memchr(buffer, '\n', (size_t)n);
        if (newline == NULL) {
            malformed_datagrams++;
            continue;
        }
        ident_len = (size_t)(newline - buffer);
        if (ident_len >= JOURNAL_IDENT_MAX)
            ident_len = JOURNAL_IDENT_MAX - 1;
        for (i = 0; i < ident_len; i++) {
            char c = buffer[i];

            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')
                ident[i] = c;
            else
                ident[i] = '_';
        }
        ident[ident_len] = '\0';
        if (ident_len == 0)
            copy_text(ident, sizeof ident, "unknown");
        if (is_known_service(ident))
            spoofed_idents++;
        payload = newline + 1;
        message_len = (size_t)n - (size_t)(newline - buffer) - 1;
        add_entry(0, JOURNAL_ORIGIN_DEVLOG, realtime_ns(), credentials.pid,
                  credentials.uid, credentials.gid, "", ident, "out", payload,
                  message_len);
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

static int make_devlog(const char *path)
{
    struct sockaddr_un addr;
    struct stat st;
    socklen_t len;
    int enabled = 1;
    int fd;

    if (lstat(path, &st) == 0) {
        if (!S_ISSOCK(st.st_mode)) {
            errno = EEXIST;
            return -1;
        }
        if (unlink(path) != 0)
            return -1;
    } else if (errno != ENOENT) {
        return -1;
    }
    fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_PASSCRED, &enabled, sizeof enabled) != 0) {
        (void)close(fd);
        return -1;
    }
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        (void)close(fd);
        errno = ENAMETOOLONG;
        return -1;
    }
    (void)strcpy(addr.sun_path, path);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
    if (bind(fd, (struct sockaddr *)&addr, len) != 0 || chmod(path, 0666) != 0 ||
        (geteuid() == 0 && chown(path, 0, 0) != 0)) {
        int saved = errno;

        (void)close(fd);
        (void)unlink(path);
        errno = saved;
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

static int count_visit(const struct journal_record *record, void *context)
{
    unsigned long long *total = context;

    (void)record;
    (*total)++;
    return 0;
}

static int emit_visit(const struct journal_record *record, void *context)
{
    struct emit_context *emit = context;
    char header[SLOPLOG_HEADER_MAX];
    const char *service = record->service[0] != '\0' ? record->service : "-";
    const char *ident = record->ident[0] != '\0' ? record->ident : "-";
    const char *stream = record->stream == JOURNAL_STREAM_ERR ? "err" : "out";
    int n;

    if (emit->skip != 0) {
        emit->skip--;
        return 0;
    }
    if (emit->limit != 0 && emit->emitted >= emit->limit)
        return 1;
    n = snprintf(header, sizeof header,
                 "ENTRY %llu %llu %d %u %u %u %s %s %s %u\n", record->seq,
                 record->timestamp_ns, record->pid, (unsigned int)record->uid,
                 (unsigned int)record->gid, record->origin, service, ident,
                 stream, record->len);
    if (n <= 0 || (size_t)n >= sizeof header ||
        write_all(emit->fd, header, (size_t)n) != 0 ||
        (record->len != 0 && write_all(emit->fd, record->data, record->len) != 0)) {
        emit->failed = 1;
        return 1;
    }
    emit->emitted++;
    return 0;
}

static void handle_query(int fd)
{
    char line[256];
    char *save = NULL;
    char *tag;
    char *service = NULL;
    char service_copy[JOURNAL_SERVICE_MAX];
    char *ident_filter = NULL;
    char ident_copy[JOURNAL_IDENT_MAX];
    unsigned int tail = 0;
    unsigned int limit = 0;
    unsigned long long after = 0;
    unsigned long long total = 0;
    unsigned long long skip;
    struct emit_context emit;
    char footer[SLOPLOG_HEADER_MAX];
    int status;
    int n;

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
        if (strncmp(tag, "service=", 8) == 0) {
            if (!valid_service_name(tag + 8)) {
                (void)close(fd);
                return;
            }
            copy_text(service_copy, sizeof service_copy, tag + 8);
            service = service_copy;
        } else if (strncmp(tag, "ident=", 6) == 0) {
            if (!valid_ident_name(tag + 6)) {
                (void)close(fd);
                return;
            }
            copy_text(ident_copy, sizeof ident_copy, tag + 6);
            ident_filter = ident_copy;
        } else if (strncmp(tag, "tail=", 5) == 0 &&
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

    status = journal_merge(&journal, &untrusted, after, service, ident_filter, count_visit,
                          &total);
    if (status != 0) {
        (void)close(fd);
        return;
    }
    skip = tail != 0 && total > tail ? total - tail : 0;
    memset(&emit, 0, sizeof emit);
    emit.fd = fd;
    emit.skip = skip;
    emit.limit = limit;
    status = journal_merge(&journal, &untrusted, after, service, ident_filter, emit_visit,
                          &emit);
    if (status < 0 || emit.failed) {
        (void)close(fd);
        return;
    }
    n = snprintf(footer, sizeof footer,
                 "END %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu\n",
                 journal.next_seq, journal.disk_drops + untrusted.disk_drops, oversized_datagrams,
                 rate_limited_datagrams, spoofed_idents, missing_credentials,
                 malformed_datagrams, refused_ingest_connections,
                 trusted_drops, untrusted_drops, byte_drops);
    if (n > 0 && (size_t)n < sizeof footer)
        (void)write_all(fd, footer, (size_t)n);
    (void)close(fd);
}

static int make_path(char *buffer, size_t cap, const char *dir, const char *name)
{
    int n = snprintf(buffer, cap, "%s/%s", dir, name);

    return n > 0 && (size_t)n < cap ? 0 : -1;
}

static const char *environment_or(const char *name, const char *fallback)
{
    const char *value = getenv(name);

    return value != NULL && *value != '\0' ? value : fallback;
}

int main(void)
{
    struct pollfd fds[SLOPLOG_INGEST_CLIENTS + 3];
    sigset_t empty;
    char ingest_path[108];
    char query_path[108];
    const char *socket_dir;
    const char *journal_dir;
    const char *devlog_path;
    const char *config_path;
    int ingest_listener;
    int query_listener;
    int devlog_listener;
    int i;

    /* A query client may hang up before its answer is written. Without this the
     * write raises SIGPIPE and kills the daemon; with it, write fails with EPIPE and
     * only that client is dropped. */
    {
        struct sigaction ignore;

        memset(&ignore, 0, sizeof ignore);
        ignore.sa_handler = SIG_IGN;
        if (sigaction(SIGPIPE, &ignore, NULL) != 0) {
            (void)fprintf(stderr, "sloplogd: cannot ignore SIGPIPE: errno %d\n", errno);
            return 1;
        }
    }
    for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++) {
        ingest_clients[i].fd = -1;
        ingest_clients[i].len = 0;
        ingest_clients[i].have_header = 0;
    }
    daemon_uid = getuid();
    daemon_gid = getgid();
    socket_dir = environment_or(SLOPLOG_SOCKET_DIR_ENV, SLOPLOG_SOCKET_DIR);
    journal_dir = environment_or(SLOPLOG_JOURNAL_DIR_ENV, SLOPLOG_JOURNAL_DIR);
    devlog_path = environment_or(SLOPLOG_DEV_LOG_ENV, SLOPLOG_DEV_LOG);
    config_path = environment_or(SLOPLOG_CONFIG_ENV, SLOPLOG_CONFIG);
    sloplog_config_load(config_path, &configuration);
    rate_init(&rate_limits, configuration.rate, configuration.burst);
    rate_init(&byte_limits, 65536, 131072);

    (void)sigemptyset(&empty);
    (void)sigprocmask(SIG_SETMASK, &empty, NULL);
    if (mkdir(socket_dir, 0755) != 0 && errno != EEXIST) {
        (void)fprintf(stderr, "sloplogd: cannot create %s: errno %d\n", socket_dir,
                      errno);
        return 1;
    }
    if (make_path(ingest_path, sizeof ingest_path, socket_dir, "log.sock") != 0 ||
        make_path(query_path, sizeof query_path, socket_dir, "logq.sock") != 0) {
        (void)fprintf(stderr, "sloplogd: socket path too long\n");
        return 1;
    }
    (void)umask(077);
    char other[JOURNAL_PATH_MAX];
    unsigned int shared = configuration.keep_files / 2;
    int len = snprintf(other, sizeof other, "%s/untrusted", journal_dir);

    untrusted.fd = -1;
    if (len < 0 || (size_t)len >= sizeof other ||
        journal_open(&journal, journal_dir, configuration.max_file_size,
                     configuration.keep_files - shared) != 0 ||
        (shared && journal_open(&untrusted, other, configuration.max_file_size, shared) != 0) ||
        journal_trim(&journal) != 0) {
        (void)fprintf(stderr, "sloplogd: cannot open %s: errno %d\n", journal_dir,
                      errno);
        return 1;
    }
    if (!shared)
        memcpy(untrusted.dir, other, (size_t)len + 1);
    if (journal_trim(&untrusted) != 0) {
        (void)fprintf(stderr, "sloplogd: cannot trim %s: errno %d\n", other, errno);
        return 1;
    }
    if (untrusted.next_seq > journal.next_seq)
        journal.next_seq = untrusted.next_seq;
    ingest_listener = make_listener(ingest_path);
    query_listener = make_listener(query_path);
    devlog_listener = make_devlog(devlog_path);
    (void)umask(022);
    if (ingest_listener < 0 || query_listener < 0 || devlog_listener < 0) {
        (void)fprintf(stderr, "sloplogd: cannot bind sockets: errno %d\n", errno);
        journal_close(&journal);
        journal_close(&untrusted);
        return 1;
    }
    (void)printf("sloplogd: ready\n");
    (void)fflush(stdout);

    for (;;) {
        int ret;

        fds[0].fd = ingest_listener;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = query_listener;
        fds[1].events = POLLIN;
        fds[1].revents = 0;
        fds[2].fd = devlog_listener;
        fds[2].events = POLLIN;
        fds[2].revents = 0;
        for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++) {
            fds[3 + i].fd = ingest_clients[i].fd;
            fds[3 + i].events = POLLIN;
            fds[3 + i].revents = 0;
        }
        ret = poll(fds, SLOPLOG_INGEST_CLIENTS + 3, -1);
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            (void)fprintf(stderr, "sloplogd: poll failed: errno %d\n", errno);
            return 1;
        }
        if (fds[1].revents & POLLIN) {
            int fd = accept(query_listener, NULL, NULL);

            if (fd >= 0)
                handle_query(fd);
        }
        if (fds[2].revents & POLLIN)
            devlog_read(devlog_listener);
        for (i = 0; i < SLOPLOG_INGEST_CLIENTS; i++) {
            if (ingest_clients[i].fd >= 0 && fds[3 + i].revents != 0)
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
                    /* Root-only writers are few; refuse rather than evict PID 1. */
                    refused_ingest_connections++;
                    if (!ingest_refusing) {
                        ingest_refusing = 1;
                        (void)fprintf(stderr,
                                      "sloplogd: ingest connection refused: all "
                                      "%d ingest clients are in use\n",
                                      SLOPLOG_INGEST_CLIENTS);
                    }
                    (void)close(fd);
                } else {
                    ingest_refusing = 0;
                    ingest_clients[slot].fd = fd;
                    ingest_clients[slot].len = 0;
                    ingest_clients[slot].have_header = 0;
                }
            }
        }
    }
}
