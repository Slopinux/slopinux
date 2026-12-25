/*
 * PID 1's journal client. Each record is a separate queued buffer framed by
 * sloplog/protocol.h; a partial send is dropped when a connection dies, so a new
 * connection always starts at a RECORD header. The socket is non-blocking and a dead
 * or slow sloplogd never blocks PID 1 (D-019).
 */

#include <errno.h>
#include <slopio.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "../sloplog/protocol.h"
#include "logfwd.h"
#include "service.h"
#include "util.h"

#define LOG_QUEUE_MAX 65536
#define SERVICE_QUEUE_MAX (LOG_QUEUE_MAX / 4)
#define DROP_NOTE_MAX 512

/* Names survive restarts and table reordering. Both streams share a budget.
 * The extra slot is for PID 1; old names drain normally across reloads.
 * A slot also stays in use while it holds drops not attributed to a service. */
struct budget {
    size_t bytes;
    unsigned long dropped;
    char name[SLOP_NAME_MAX];
};
static struct budget budgets[SLOP_MAX_SERVICES + 1];

struct log_record {
    struct log_record *next;
    struct budget *budget;
    size_t len;
    size_t sent;
    char data[];
};

static int log_fd = -1;
static int pressure_connect_tried;
static void flush_queue(void);
static struct log_record *head;
static struct log_record *tail;
static size_t queued_bytes;
static unsigned long dropped_bytes;
static unsigned long unattributed_dropped;

#ifdef SLOPLOG_TEST
static size_t test_send_limit;
static int test_single_send;
static int test_fail_next_send;
static unsigned test_connects;

unsigned logfwd_test_connects(void)
{
    return test_connects;
}

void logfwd_test_set_send_limit(size_t limit)
{
    test_send_limit = limit;
}

void logfwd_test_set_single_send(int enabled)
{
    test_single_send = enabled;
}

void logfwd_test_fail_next_send(void)
{
    test_fail_next_send = 1;
}

size_t logfwd_test_dropped(void)
{
    return dropped_bytes;
}

size_t logfwd_test_queued(void)
{
    return queued_bytes;
}
#endif

void logfwd_init(void)
{
    while (head != NULL) {
        struct log_record *next = head->next;

        free(head);
        head = next;
    }
    tail = NULL;
    memset(budgets, 0, sizeof budgets);
    queued_bytes = 0;
    dropped_bytes = 0;
    unattributed_dropped = 0;
    log_fd = -1;
    pressure_connect_tried = 0;
}

static void logfwd_connect(void)
{
    struct sockaddr_un addr;
    const char *dir;
    char path[108];
    socklen_t len;
    int fd;

    if (log_fd >= 0)
        return;
    dir = getenv(SLOPLOG_SOCKET_DIR_ENV);
    if (dir == NULL)
        dir = SLOPLOG_SOCKET_DIR;
    if (snprintf(path, sizeof path, "%s/log.sock", dir) >= (int)sizeof path)
        return;
#ifdef SLOPLOG_TEST
    test_connects++;
#endif
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        (void)close(fd);
        return;
    }
    (void)strcpy(addr.sun_path, path);
    len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + strlen(path) + 1);
    if (connect(fd, (struct sockaddr *)&addr, len) != 0) {
        (void)close(fd);
        return;
    }
    log_fd = fd;
}

static void add_dropped(unsigned long *counter, size_t len)
{
    if (*counter + len < *counter)
        *counter = (unsigned long)-1;
    else
        *counter += (unsigned long)len;
}

static void logfwd_drop(struct budget *budget, size_t len)
{
    add_dropped(&dropped_bytes, len);
    if (budget == NULL)
        add_dropped(&unattributed_dropped, len);
    else
        add_dropped(&budget->dropped, len);
}

static struct budget *service_budget(const char *name)
{
    struct budget *unused = NULL;

    for (size_t i = 0; i < sizeof budgets / sizeof budgets[0]; i++) {
        if (budgets[i].bytes == 0 && budgets[i].dropped == 0) {
            if (unused == NULL)
                unused = &budgets[i];
        } else if (strcmp(budgets[i].name, name) == 0) {
            return &budgets[i];
        }
    }
    if (unused == NULL || strlen(name) >= sizeof unused->name)
        return NULL;
    unused->bytes = 0;
    unused->dropped = 0;
    (void)strcpy(unused->name, name);
    return unused;
}

void logfwd_record_identity(const char *service, int pid, const char *stream,
                            uid_t uid, gid_t gid, const char *data, size_t len)
{
    char header[SLOPLOG_HEADER_MAX];
    struct log_record *record;
    size_t total;
    int header_len;

    if (len == 0)
        return;
    if (len > SLOPLOG_ENTRY_MAX)
        len = SLOPLOG_ENTRY_MAX;
    if (uid != 0 || gid != 0)
        header_len = snprintf(header, sizeof header,
                              "RECORD %llu %d %s %s %lu uid=%u gid=%u\n",
                              slop_realtime_ns(), pid, service, stream,
                              (unsigned long)len, (unsigned int)uid,
                              (unsigned int)gid);
    else
        header_len = snprintf(header, sizeof header, "RECORD %llu %d %s %s %lu\n",
                              slop_realtime_ns(), pid, service, stream,
                              (unsigned long)len);
    if (header_len <= 0 || (size_t)header_len >= sizeof header)
        return;
    total = (size_t)header_len + len;
    struct budget *budget = service_budget(service);
    if (budget == NULL || total > SERVICE_QUEUE_MAX - budget->bytes ||
        total > LOG_QUEUE_MAX - queued_bytes) {
        /* One non-blocking flush can free this service's slot or the queue, so
         * a normal burst larger than its share still passes while the daemon
         * is live. Retry once per supervisor pass, not once per line. */
        if (log_fd >= 0 || !pressure_connect_tried) {
            if (log_fd < 0)
                pressure_connect_tried = 1;
            flush_queue();
        }
        /* The flush may have freed or reassigned this slot. */
        budget = service_budget(service);
        if (budget == NULL || total > SERVICE_QUEUE_MAX - budget->bytes ||
            total > LOG_QUEUE_MAX - queued_bytes) {
            logfwd_drop(budget, total);
            return;
        }
    }
    record = malloc(sizeof *record + total);
    if (record == NULL) {
        logfwd_drop(budget, total);
        return;
    }
    record->next = NULL;
    record->budget = budget;
    budget->bytes += total;
    record->len = total;
    record->sent = 0;
    memcpy(record->data, header, (size_t)header_len);
    memcpy(record->data + header_len, data, len);
    if (tail == NULL)
        head = record;
    else
        tail->next = record;
    tail = record;
    queued_bytes += total;
}

void logfwd_record(const char *service, int pid, const char *stream,
                   const char *data, size_t len)
{
    logfwd_record_identity(service, pid, stream, 0, 0, data, len);
}

static void pop_record(void)
{
    struct log_record *record = head;

    if (record == NULL)
        return;
    head = record->next;
    if (head == NULL)
        tail = NULL;
    queued_bytes -= record->len - record->sent;
    record->budget->bytes -= record->len;
    free(record);
}

static void drop_partial_head(void)
{
    if (head != NULL && head->sent != 0) {
        logfwd_drop(head->budget, head->len - head->sent);
        pop_record();
    }
}

static void connection_lost(void)
{
    drop_partial_head();
    if (log_fd >= 0)
        (void)close(log_fd);
    log_fd = -1;
}

static int append_note(char *note, size_t cap, size_t *used,
                       const char *format, ...)
{
    va_list ap;
    int n;

    if (*used >= cap)
        return -1;
    va_start(ap, format);
    n = vsnprintf(note + *used, cap - *used, format, ap);
    va_end(ap);
    if (n <= 0 || (size_t)n >= cap - *used)
        return -1;
    *used += (size_t)n;
    return 0;
}

/* Build a loss note that names the services whose records were dropped. The
 * table is bounded, so with many busy services the tail is summarised. */
static size_t build_drop_note(char *note, size_t cap)
{
    size_t used = 0;
    size_t listed = 0;
    size_t omitted = 0;

    if (cap < 2 ||
        append_note(note, cap - 1, &used,
                    "journal: %lu bytes dropped by forwarder:", dropped_bytes) != 0)
        return 0;
    for (size_t i = 0; i < sizeof budgets / sizeof budgets[0]; i++) {
        if (budgets[i].dropped == 0)
            continue;
        if (append_note(note, cap - 1, &used, " %s=%lu", budgets[i].name,
                        budgets[i].dropped) != 0) {
            omitted++;
            continue;
        }
        listed++;
    }
    if (unattributed_dropped != 0) {
        if (append_note(note, cap - 1, &used, " other=%lu",
                        unattributed_dropped) != 0)
            omitted++;
        else
            listed++;
    }
    if (omitted != 0)
        (void)append_note(note, cap - 1, &used, " (+%zu more)", omitted);
    if (listed == 0 && omitted == 0)
        return 0;
    if (used + 1 >= cap)
        return 0;
    note[used++] = '\n';
    note[used] = '\0';
    return used;
}

void logfwd_flush(void)
{
    pressure_connect_tried = 0;
    flush_queue();
}

static void flush_queue(void)
{
    logfwd_connect();
    while (log_fd >= 0 && head != NULL) {
        size_t chunk = head->len - head->sent;
        ssize_t n;
#ifdef SLOPLOG_TEST
        if (test_fail_next_send) {
            test_fail_next_send = 0;
            connection_lost();
            return;
        }
#endif
#ifdef SLOPLOG_TEST
        if (test_send_limit != 0 && chunk > test_send_limit)
            chunk = test_send_limit;
#endif
        n = send(log_fd, head->data + head->sent, chunk, MSG_NOSIGNAL);

        if (n > 0) {
            head->sent += (size_t)n;
            queued_bytes -= (size_t)n;
            if (head->sent == head->len)
                pop_record();
#ifdef SLOPLOG_TEST
            if (test_single_send)
                return;
#endif
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        /* A new connection must start at a record boundary. The unsent tail is lost. */
        connection_lost();
        return;
    }
    if (head == NULL && dropped_bytes != 0) {
        /* The next flush reports the loss once the channel is healthy. */
        char note[DROP_NOTE_MAX];
        size_t note_len = build_drop_note(note, sizeof note);

        if (note_len != 0) {
            dropped_bytes = 0;
            unattributed_dropped = 0;
            for (size_t i = 0; i < sizeof budgets / sizeof budgets[0]; i++)
                budgets[i].dropped = 0;
            logfwd_record("slopinit", (int)getpid(), "err", note, note_len);
        }
    }
}

void slop_log(const char *format, ...)
{
    char message[1024];
    va_list ap;
    int n;

    va_start(ap, format);
    n = vsnprintf(message, sizeof message, format, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if ((size_t)n >= sizeof message)
        n = (int)sizeof message - 1;
    (void)slop_write_all(1, message, (size_t)n);
    logfwd_record("slopinit", (int)getpid(), "out", message, (size_t)n);
}
