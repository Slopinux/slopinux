/*
 * A bounded HTTP/1.1 GET client for repositories (docs/SLOPPKG.md §9, D-065).
 *
 * Nothing it receives is trusted: index signatures and package hashes are checked by
 * the callers. The response parser is a strict streaming state machine (it is fed the
 * bytes as they arrive and is fuzzed on its own): status line, headers, then a body
 * delimited by Content-Length, by chunked transfer coding, or by the connection close.
 * Hosts are numeric IPv4 addresses until the Stage 9 resolver is merged (D-065).
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "sloppkg.h"

#define HEAD_MAX 16384          /* status line and headers together */
#define HEADERS_MAX 100
#define IO_TIMEOUT_MS 10000     /* a server silent for this long is given up */

/* ---- the response parser ----------------------------------------------------------- */

enum { ST_HEAD, ST_BODY_LENGTH, ST_BODY_CLOSE, ST_CHUNK_SIZE, ST_CHUNK_DATA,
       ST_CHUNK_CRLF, ST_TRAILER, ST_DONE };

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int name_is(const char *name, size_t len, const char *want)
{
    size_t i;

    if (strlen(want) != len)
        return 0;
    for (i = 0; i < len; i++)
        if (lower((unsigned char)name[i]) != want[i])
            return 0;
    return 1;
}

static int token_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c != 0 && strchr("!#$%&'*+-.^_`|~", c) != NULL);
}

static int fail_with(struct sp_http *h, const char *why)
{
    if (h->state != ST_DONE + 1)
        sp_err(h->err, "HTTP: %s", why);
    h->state = ST_DONE + 1; /* failed; every later call fails too */
    return -1;
}

void sp_http_init(struct sp_http *h, int out, unsigned long max, char *err)
{
    memset(h, 0, sizeof *h);
    h->out = out;
    h->max = max;
    h->err = err;
    h->state = ST_HEAD;
}

static int emit(struct sp_http *h, const unsigned char *p, size_t n)
{
    if (n > h->max - h->body)
        return fail_with(h, "the body is larger than allowed");
    if (h->out >= 0 && sp_write_full(h->out, p, n) != 0)
        return fail_with(h, "cannot write the body");
    h->body += n;
    return 0;
}

/* Parse the complete status line and headers in h->head[0..h->head_len). */
static int parse_head(struct sp_http *h)
{
    char *p = h->head, *end = h->head + h->head_len;
    char *line_end;
    int headers = 0, have_length = 0, chunked = 0;
    unsigned long length = 0;

    line_end = strstr(p, "\r\n");
    if (line_end == NULL)
        return fail_with(h, "no status line");
    if (line_end - p < 12 || strncmp(p, "HTTP/1.", 7) != 0 || (p[7] != '0' && p[7] != '1') ||
        p[8] != ' ' || p[9] < '1' || p[9] > '5' || p[10] < '0' || p[10] > '9' ||
        p[11] < '0' || p[11] > '9' || (line_end - p > 12 && p[12] != ' '))
        return fail_with(h, "malformed status line");
    {
        char *c;

        for (c = p + 12; c < line_end; c++)
            if ((unsigned char)*c < 0x20 && *c != '\t')
                return fail_with(h, "control byte in the status line");
    }
    h->status = (p[9] - '0') * 100 + (p[10] - '0') * 10 + (p[11] - '0');
    p = line_end + 2;
    while (p < end) {
        char *colon, *value, *vend, *c;

        line_end = strstr(p, "\r\n");
        if (line_end == NULL)
            return fail_with(h, "malformed header block");
        if (line_end == p)
            break; /* the empty line */
        if (++headers > HEADERS_MAX)
            return fail_with(h, "too many headers");
        for (colon = p; colon < line_end && token_char((unsigned char)*colon); colon++)
            ;
        if (colon == p || colon == line_end || *colon != ':')
            return fail_with(h, "malformed header line");
        value = colon + 1;
        while (value < line_end && (*value == ' ' || *value == '\t'))
            value++;
        vend = line_end;
        while (vend > value && (vend[-1] == ' ' || vend[-1] == '\t'))
            vend--;
        for (c = value; c < vend; c++)
            if (((unsigned char)*c < 0x20 && *c != '\t') || (unsigned char)*c == 0x7f)
                return fail_with(h, "control byte in a header value");
        if (name_is(p, (size_t)(colon - p), "content-length")) {
            unsigned long v;

            if (have_length ||
                sp_parse_decimal(value, (size_t)(vend - value), 0x7fffffffffffffffUL, &v) != 0)
                return fail_with(h, "bad or repeated Content-Length");
            have_length = 1;
            length = v;
        } else if (name_is(p, (size_t)(colon - p), "transfer-encoding")) {
            if (chunked || !name_is(value, (size_t)(vend - value), "chunked"))
                return fail_with(h, "unsupported Transfer-Encoding");
            chunked = 1;
        }
        p = line_end + 2;
    }
    if (p >= end)
        return fail_with(h, "malformed header block");
    if (h->status != 200) {
        char why[64];

        (void)snprintf(why, sizeof why, "the server answered %d", h->status);
        return fail_with(h, why);
    }
    if (have_length && chunked)
        return fail_with(h, "both Content-Length and chunked");
    if (have_length && length > h->max)
        return fail_with(h, "Content-Length is larger than allowed");
    if (chunked) {
        h->state = ST_CHUNK_SIZE;
    } else if (have_length) {
        h->state = length == 0 ? ST_DONE : ST_BODY_LENGTH;
        h->left = length;
    } else {
        h->state = ST_BODY_CLOSE;
    }
    h->line_len = 0;
    return 0;
}

/* Collect a CRLF-terminated line of a chunked body into h->line (bounded). */
static int line_byte(struct sp_http *h, unsigned char c, int *complete)
{
    *complete = 0;
    if (h->line_len >= sizeof h->line - 1)
        return fail_with(h, "chunk line too long");
    h->line[h->line_len++] = (char)c;
    if (h->line_len >= 2 && h->line[h->line_len - 2] == '\r' && c == '\n') {
        h->line[h->line_len - 2] = '\0';
        h->line_len = 0;
        *complete = 1;
    } else if (c == '\n' || (h->line_len >= 2 && h->line[h->line_len - 2] == '\r')) {
        return fail_with(h, "bare CR or LF in a chunk line");
    }
    return 0;
}

static int chunk_size_line(struct sp_http *h)
{
    unsigned long size = 0;
    const char *p = h->line;
    size_t digits = 0;

    while (*p != '\0' && *p != ';') {
        int d;

        if (*p >= '0' && *p <= '9')
            d = *p - '0';
        else if (lower((unsigned char)*p) >= 'a' && lower((unsigned char)*p) <= 'f')
            d = lower((unsigned char)*p) - 'a' + 10;
        else
            return fail_with(h, "bad chunk size");
        if (++digits > 15)
            return fail_with(h, "chunk size too large");
        size = size * 16 + (unsigned long)d;
        p++;
    }
    if (digits == 0)
        return fail_with(h, "bad chunk size");
    if (*p == ';') {
        for (p++; *p != '\0'; p++)
            if ((unsigned char)*p < 0x20 && *p != '\t')
                return fail_with(h, "control byte in a chunk extension");
    }
    if (size > h->max - h->body)
        return fail_with(h, "the body is larger than allowed");
    if (size == 0) {
        h->state = ST_TRAILER;
        h->trailer_bytes = 0;
    } else {
        h->state = ST_CHUNK_DATA;
        h->left = size;
    }
    return 0;
}

int sp_http_feed(struct sp_http *h, const unsigned char *data, size_t n)
{
    size_t i = 0;

    while (i < n) {
        int complete;

        switch (h->state) {
        case ST_HEAD:
            if (data[i] == '\0')
                return fail_with(h, "NUL byte in the header block");
            if (h->head_len >= HEAD_MAX - 1)
                return fail_with(h, "header block too large");
            h->head[h->head_len++] = (char)data[i++];
            h->head[h->head_len] = '\0';
            if (h->head_len >= 4 && memcmp(h->head + h->head_len - 4, "\r\n\r\n", 4) == 0 &&
                parse_head(h) != 0)
                return -1;
            break;
        case ST_BODY_LENGTH:
        case ST_CHUNK_DATA: {
            size_t take = n - i < h->left ? n - i : (size_t)h->left;

            if (emit(h, data + i, take) != 0)
                return -1;
            i += take;
            h->left -= take;
            if (h->left == 0)
                h->state = h->state == ST_BODY_LENGTH ? ST_DONE : ST_CHUNK_CRLF;
            break;
        }
        case ST_BODY_CLOSE:
            if (emit(h, data + i, n - i) != 0)
                return -1;
            i = n;
            break;
        case ST_CHUNK_CRLF:
            if (line_byte(h, data[i++], &complete) != 0)
                return -1;
            if (complete) {
                if (h->line[0] != '\0')
                    return fail_with(h, "chunk data not followed by CRLF");
                h->state = ST_CHUNK_SIZE;
            }
            break;
        case ST_CHUNK_SIZE:
            if (line_byte(h, data[i++], &complete) != 0)
                return -1;
            if (complete && chunk_size_line(h) != 0)
                return -1;
            break;
        case ST_TRAILER:
            if (++h->trailer_bytes > HEAD_MAX)
                return fail_with(h, "trailer too large");
            if (line_byte(h, data[i++], &complete) != 0)
                return -1;
            if (complete && h->line[0] == '\0')
                h->state = ST_DONE;
            break;
        case ST_DONE:
            return fail_with(h, "data after the end of the response");
        default:
            return -1;
        }
    }
    return 0;
}

int sp_http_finish(struct sp_http *h)
{
    if (h->state == ST_DONE || h->state == ST_BODY_CLOSE)
        return 0;
    if (h->state == ST_DONE + 1)
        return -1;
    return fail_with(h, h->state == ST_HEAD ? "the connection closed before the headers ended"
                                            : "the connection closed before the body ended");
}

/* ---- the client ---------------------------------------------------------------------- */

/* Byte-for-byte the kernel's IPv4 socket address (16 bytes, network byte order). */
struct ipv4_address {
    unsigned short family;
    unsigned char port[2];
    unsigned char addr[4];
    unsigned char zero[8];
};

#define AF_INET_NUMBER 2

static int parse_ipv4(const char *text, size_t len, unsigned char out[4])
{
    size_t i = 0;
    int part;

    for (part = 0; part < 4; part++) {
        size_t start = i;
        unsigned long value;

        while (i < len && text[i] >= '0' && text[i] <= '9')
            i++;
        if (sp_parse_decimal(text + start, i - start, 255, &value) != 0)
            return -1;
        out[part] = (unsigned char)value;
        if (part < 3) {
            if (i >= len || text[i] != '.')
                return -1;
            i++;
        }
    }
    return i == len ? 0 : -1;
}

/* http://HOST[:PORT]/PATH, HOST a dotted IPv4 address. */
static int parse_url(const char *url, struct ipv4_address *sa, const char **host,
                     size_t *host_len, const char **path, char *err)
{
    const char *p = url + 7, *slash = strchr(p, '/'), *colon;
    unsigned long port = 80;

    if (slash == NULL)
        slash = p + strlen(p);
    colon = memchr(p, ':', (size_t)(slash - p));
    memset(sa, 0, sizeof *sa);
    sa->family = AF_INET_NUMBER;
    if (parse_ipv4(p, (size_t)((colon != NULL ? colon : slash) - p), sa->addr) != 0) {
        sp_err(err, "%s: only numeric IPv4 hosts are supported until the Stage 9 resolver "
               "is merged (D-065)", url);
        return -1;
    }
    if (colon != NULL && (sp_parse_decimal(colon + 1, (size_t)(slash - colon - 1), 65535,
                                           &port) != 0 || port == 0)) {
        sp_err(err, "%s: bad port", url);
        return -1;
    }
    sa->port[0] = (unsigned char)(port >> 8);
    sa->port[1] = (unsigned char)port;
    *host = p;
    *host_len = (size_t)(slash - p);
    *path = slash;
    return 0;
}

static int wait_for(int fd, short events, char *err)
{
    struct pollfd pfd;
    int n;

    pfd.fd = fd;
    pfd.events = events;
    pfd.revents = 0;
    do
        n = poll(&pfd, 1, IO_TIMEOUT_MS);
    while (n < 0 && errno == EINTR);
    if (n == 0) {
        sp_err(err, "HTTP: the server did not answer within %d s", IO_TIMEOUT_MS / 1000);
        return -1;
    }
    if (n < 0) {
        sp_err(err, "HTTP: poll: %s", strerror(errno));
        return -1;
    }
    return 0;
}

long sp_http_get(const char *base_url, const char *name, int out, unsigned long max,
                 char *err)
{
    static struct sp_http h; /* 16 KiB of header buffer: kept off the stack */
    struct ipv4_address sa;
    struct sp_buf request = {0};
    const char *host, *path;
    size_t host_len, sent = 0;
    int fd, rc;

    if (parse_url(base_url, &sa, &host, &host_len, &path, err) != 0)
        return -1;
    if (sp_buf_appends(&request, "GET ") != 0 || sp_buf_appends(&request, path) != 0 ||
        sp_buf_appends(&request, "/") != 0 || sp_buf_appends(&request, name) != 0 ||
        sp_buf_appends(&request, " HTTP/1.1\r\nHost: ") != 0 ||
        sp_buf_append(&request, host, host_len) != 0 ||
        sp_buf_appends(&request, "\r\nUser-Agent: sloppkg/1\r\nAccept-Encoding: identity\r\n"
                                 "Connection: close\r\n\r\n") != 0) {
        sp_buf_free(&request);
        sp_err(err, "out of memory");
        return -1;
    }
    fd = socket(AF_INET_NUMBER, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        sp_err(err, "HTTP: socket: %s", strerror(errno));
        sp_buf_free(&request);
        return -1;
    }
    rc = connect(fd, (const struct sockaddr *)&sa, sizeof sa);
    if (rc != 0 && errno == EINPROGRESS) {
        if (wait_for(fd, POLLOUT, err) != 0)
            goto fail;
        /* A second connect reports the outcome: 0 or EISCONN when connected. */
        rc = connect(fd, (const struct sockaddr *)&sa, sizeof sa);
        if (rc != 0 && errno == EISCONN)
            rc = 0;
    }
    if (rc != 0) {
        sp_err(err, "HTTP: connect to %.*s: %s", (int)host_len, host, strerror(errno));
        goto fail;
    }
    while (sent < request.len) {
        ssize_t n = send(fd, request.data + sent, request.len - sent, MSG_NOSIGNAL);

        if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (wait_for(fd, POLLOUT, err) != 0)
                goto fail;
            continue;
        }
        if (n <= 0) {
            sp_err(err, "HTTP: send: %s", strerror(errno));
            goto fail;
        }
        sent += (size_t)n;
    }
    sp_http_init(&h, out, max, err);
    for (;;) {
        unsigned char chunk[65536];
        ssize_t n = recv(fd, chunk, sizeof chunk, 0);

        if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (wait_for(fd, POLLIN, err) != 0)
                goto fail;
            continue;
        }
        if (n < 0) {
            sp_err(err, "HTTP: recv: %s", strerror(errno));
            goto fail;
        }
        if (n == 0)
            break;
        if (sp_http_feed(&h, chunk, (size_t)n) != 0)
            goto fail;
    }
    if (sp_http_finish(&h) != 0)
        goto fail;
    (void)close(fd);
    sp_buf_free(&request);
    return (long)h.body;
fail:
    (void)close(fd);
    sp_buf_free(&request);
    return -1;
}
