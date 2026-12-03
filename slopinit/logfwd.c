/*
 * PID 1's journal client. Records are framed by sloplog/protocol.h and queued in a
 * bounded buffer; the socket is non-blocking and a dead or slow sloplogd only causes
 * records to be dropped, never a blocked PID 1 (D-019).
 */

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "../sloplog/protocol.h"
#include "logfwd.h"
#include "util.h"

#define LOG_BUF_SIZE 65536

static int log_fd = -1;
static char log_buf[LOG_BUF_SIZE];
static size_t log_len;
static unsigned long dropped_bytes;

void logfwd_init(void)
{
    log_fd = -1;
    log_len = 0;
    dropped_bytes = 0;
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

static void logfwd_drop(size_t len)
{
    if (dropped_bytes + len < dropped_bytes)
        dropped_bytes = (unsigned long)-1;
    else
        dropped_bytes += (unsigned long)len;
}

static void logfwd_append(const char *data, size_t len)
{
    if (len > sizeof log_buf - log_len) {
        logfwd_drop(len);
        return;
    }
    memcpy(log_buf + log_len, data, len);
    log_len += len;
}

void logfwd_record(const char *service, int pid, const char *stream,
                   const char *data, size_t len)
{
    char header[SLOPLOG_HEADER_MAX];
    int header_len;

    if (len == 0)
        return;
    if (len > SLOPLOG_ENTRY_MAX)
        len = SLOPLOG_ENTRY_MAX;
    header_len = snprintf(header, sizeof header, "RECORD %llu %d %s %s %lu\n",
                          slop_realtime_ns(), pid, service, stream,
                          (unsigned long)len);
    if (header_len <= 0 || (size_t)header_len >= sizeof header)
        return;
    if (log_len + (size_t)header_len + len > sizeof log_buf) {
        logfwd_drop((size_t)header_len + len);
        return;
    }
    logfwd_append(header, (size_t)header_len);
    logfwd_append(data, len);
}

void logfwd_flush(void)
{
    logfwd_connect();
    while (log_fd >= 0 && log_len > 0) {
        ssize_t n = send(log_fd, log_buf, log_len, MSG_NOSIGNAL);

        if (n > 0) {
            memmove(log_buf, log_buf + n, log_len - (size_t)n);
            log_len -= (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        (void)close(log_fd);
        log_fd = -1;
        return;
    }
    if (log_len == 0 && dropped_bytes != 0) {
        /* The next flush reports the loss once the channel is healthy. */
        char note[128];
        int note_len = snprintf(note, sizeof note,
                                "journal: %lu bytes dropped while unavailable\n",
                                dropped_bytes);

        if (note_len > 0 && (size_t)note_len < sizeof note) {
            dropped_bytes = 0;
            logfwd_record("slopinit", (int)getpid(), "err", note,
                          (size_t)note_len);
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
