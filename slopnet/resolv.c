/*
 * Resolver I/O (Stage 9 #4): resolv.conf and hosts files, DNS over UDP with retries
 * across the nameservers, and TCP when a UDP reply is truncated (RFC 1035 §4.2,
 * RFC 7766). Each UDP query uses a connected socket, so the kernel drops datagrams
 * from any other address or port; the reply must also carry the random query ID and
 * repeat the question (dns_parse_reply), or it is ignored.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "lines.h"
#include "resolv.h"

#define DEFAULT_TIMEOUT_MS 5000
#define DEFAULT_ATTEMPTS 2
#define TCP_MAX 65535

/* Result of one exchange with one server, besides the dns_status values. */
#define EXCHANGE_NO_REPLY (-1)
#define EXCHANGE_ERROR    (-2)

static long long now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* Split off the next blank-separated word of *p; NULL at the end. */
static char *next_word(char **p)
{
    char *s = *p;
    char *word;

    while (is_blank(*s))
        s++;
    if (*s == '\0' || *s == '#' || *s == ';')
        return NULL;
    word = s;
    while (*s != '\0' && !is_blank(*s))
        s++;
    if (*s != '\0')
        *s++ = '\0';
    *p = s;
    return word;
}

/* "timeout:N" style option value in [1, max]; -1 if malformed. */
static int option_value(const char *text, int max)
{
    unsigned long v;

    if (net_parse_uint(text, (unsigned long)max, &v) < 0 || v == 0)
        return -1;
    return (int)v;
}

int resolver_load(struct resolver *r, const char *path)
{
    struct lines l;
    char *line;
    int ret;

    memset(r, 0, sizeof *r);
    r->port = 53;
    r->timeout_ms = DEFAULT_TIMEOUT_MS;
    r->attempts = DEFAULT_ATTEMPTS;
    ret = lines_open(&l, path);
    if (ret == -ENOENT)
        return 0;
    if (ret < 0)
        return ret;
    while ((ret = lines_next(&l, &line)) == 1) {
        char *word = next_word(&line);

        if (word == NULL)
            continue;
        if (strcmp(word, "nameserver") == 0) {
            struct net_addr a;

            word = next_word(&line);
            /* Unusable entries (scoped addresses, names) are skipped like glibc does. */
            if (word != NULL && r->count < RESOLV_MAX_NS && net_parse_addr(word, &a) == 0)
                r->ns[r->count++] = a;
        } else if (strcmp(word, "options") == 0) {
            while ((word = next_word(&line)) != NULL) {
                int v;

                if (strncmp(word, "timeout:", 8) == 0 && (v = option_value(word + 8, 30)) > 0)
                    r->timeout_ms = v * 1000;
                else if (strncmp(word, "attempts:", 9) == 0 &&
                         (v = option_value(word + 9, 5)) > 0)
                    r->attempts = v;
            }
        }
        /* search, domain, sortlist and anything else: not supported, ignored. */
    }
    lines_close(&l);
    return ret < 0 ? ret : 0;
}

static int name_matches(const char *entry, const char *name)
{
    size_t a = strlen(entry);
    size_t b = strlen(name);

    if (a > 0 && entry[a - 1] == '.')
        a--;
    if (b > 0 && name[b - 1] == '.')
        b--;
    if (a != b || a == 0)
        return 0;
    for (size_t i = 0; i < a; i++) {
        char x = entry[i];
        char y = name[i];

        if (x >= 'A' && x <= 'Z')
            x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z')
            y = (char)(y + 32);
        if (x != y)
            return 0;
    }
    return 1;
}

int hosts_find(const char *path, const char *name, int family, struct net_addr *out,
               int max)
{
    struct lines l;
    char *line;
    int found = 0;
    int ret = lines_open(&l, path);

    if (ret == -ENOENT)
        return 0;
    if (ret < 0)
        return ret;
    while (found < max && (ret = lines_next(&l, &line)) == 1) {
        char *word = next_word(&line);
        struct net_addr a;

        if (word == NULL || net_parse_addr(word, &a) < 0)
            continue;
        if (family != AF_UNSPEC && a.family != family)
            continue;
        while ((word = next_word(&line)) != NULL) {
            if (name_matches(word, name)) {
                out[found++] = a;
                break;
            }
        }
    }
    lines_close(&l);
    return ret < 0 ? ret : found;
}

/* Wait for events on fd until deadline. 1 ready, 0 timed out, or a negative errno. */
static int wait_until(int fd, short events, long long deadline)
{
    for (;;) {
        struct pollfd pfd = { fd, events, 0 };
        long long left = deadline - now_ms();
        int ret;

        if (left <= 0)
            return 0;
        ret = poll(&pfd, 1, (int)left);
        if (ret < 0 && errno == EINTR)
            continue;
        if (ret < 0)
            return -errno;
        if (ret > 0)
            return 1;
    }
}

static int udp_exchange(const struct net_addr *server, unsigned int port,
                        const uint8_t *query, size_t qlen, uint16_t id,
                        const uint8_t *qname, uint16_t qtype, int timeout_ms,
                        struct dns_answer *answer)
{
    static uint8_t reply[DNS_MAX_UDP];
    struct sockaddr_storage to;
    socklen_t to_len = net_sockaddr(server, port, &to);
    long long deadline = now_ms() + timeout_ms;
    int fd = socket(server->family, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int result = EXCHANGE_NO_REPLY;

    if (fd < 0)
        return EXCHANGE_ERROR;
    if (connect(fd, (struct sockaddr *)&to, to_len) < 0 || send(fd, query, qlen, 0) < 0) {
        (void)close(fd);
        return EXCHANGE_NO_REPLY; /* unreachable server: try the next one */
    }
    for (;;) {
        ssize_t n;
        int ret = wait_until(fd, POLLIN, deadline);

        if (ret <= 0)
            break;
        n = recv(fd, reply, sizeof reply, MSG_TRUNC);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            break; /* ECONNREFUSED from an ICMP port unreachable, and the like */
        }
        /* MSG_TRUNC reports the datagram's real length: over 512 is out of spec. */
        if ((size_t)n > sizeof reply) {
            result = DNS_MALFORMED;
            break;
        }
        ret = (int)dns_parse_reply(reply, (size_t)n, id, qname, qtype, answer);
        if (ret != DNS_MISMATCH) {
            result = ret;
            break;
        }
    }
    (void)close(fd);
    return result;
}

/* Read exactly n bytes before the deadline. 0 or -1. */
static int read_full(int fd, uint8_t *buf, size_t n, long long deadline)
{
    size_t got = 0;

    while (got < n) {
        ssize_t r;

        if (wait_until(fd, POLLIN, deadline) <= 0)
            return -1;
        r = recv(fd, buf + got, n - got, 0);
        if (r < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (r <= 0)
            return -1;
        got += (size_t)r;
    }
    return 0;
}

static int tcp_exchange(const struct net_addr *server, unsigned int port,
                        const uint8_t *query, size_t qlen, uint16_t id,
                        const uint8_t *qname, uint16_t qtype, int timeout_ms,
                        struct dns_answer *answer)
{
    static uint8_t reply[TCP_MAX];
    uint8_t out[2 + DNS_MAX_UDP];
    uint8_t len_bytes[2];
    struct sockaddr_storage to;
    socklen_t to_len = net_sockaddr(server, port, &to);
    long long deadline = now_ms() + timeout_ms;
    int fd = socket(server->family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int error = 0;
    socklen_t error_len = sizeof error;
    size_t sent = 0;
    size_t reply_len;
    int result = EXCHANGE_NO_REPLY;

    if (fd < 0)
        return EXCHANGE_ERROR;
    if (connect(fd, (struct sockaddr *)&to, to_len) < 0) {
        if (errno != EINPROGRESS || wait_until(fd, POLLOUT, deadline) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0 || error != 0)
            goto done;
    }
    out[0] = (uint8_t)(qlen >> 8);
    out[1] = (uint8_t)qlen;
    memcpy(out + 2, query, qlen);
    while (sent < qlen + 2) {
        ssize_t w;

        if (wait_until(fd, POLLOUT, deadline) <= 0)
            goto done;
        w = send(fd, out + sent, qlen + 2 - sent, MSG_NOSIGNAL);
        if (w < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (w < 0)
            goto done;
        sent += (size_t)w;
    }
    if (read_full(fd, len_bytes, 2, deadline) < 0)
        goto done;
    reply_len = ((size_t)len_bytes[0] << 8) | len_bytes[1];
    if (read_full(fd, reply, reply_len, deadline) < 0)
        goto done;
    result = (int)dns_parse_reply(reply, reply_len, id, qname, qtype, answer);
    /* Over TCP there is one reply per query: a mismatch or a second TC is bad. */
    if (result == DNS_MISMATCH || result == DNS_TRUNCATED)
        result = DNS_MALFORMED;
done:
    (void)close(fd);
    return result;
}

enum lookup_status resolve_dns(const struct resolver *r, const uint8_t *qname,
                               uint16_t qtype, struct dns_answer *answer)
{
    uint8_t query[DNS_MAX_UDP];
    int saw_failure = 0;
    int saw_malformed = 0;

    if (r->count == 0)
        return LOOKUP_NO_SERVERS;
    for (int attempt = 0; attempt < r->attempts; attempt++) {
        for (int i = 0; i < r->count; i++) {
            uint16_t id;
            size_t qlen;
            int ret;

            if (getrandom(&id, sizeof id, 0) != (ssize_t)sizeof id)
                return LOOKUP_ERROR;
            qlen = dns_build_query(query, sizeof query, id, qname, qtype);
            if (qlen == 0)
                return LOOKUP_ERROR;
            ret = udp_exchange(&r->ns[i], r->port, query, qlen, id, qname, qtype,
                               r->timeout_ms, answer);
            if (ret == DNS_TRUNCATED)
                ret = tcp_exchange(&r->ns[i], r->port, query, qlen, id, qname, qtype,
                                   r->timeout_ms, answer);
            switch (ret) {
            case DNS_ANSWER:
                return LOOKUP_FOUND;
            case DNS_NODATA:
                return LOOKUP_NODATA;
            case DNS_NXDOMAIN:
                return LOOKUP_NXDOMAIN;
            case DNS_SERVFAIL:
            case DNS_REFUSED:
                saw_failure = 1;
                break;
            case DNS_MALFORMED:
                saw_malformed = 1;
                break;
            case EXCHANGE_ERROR:
                return LOOKUP_ERROR;
            default:
                break; /* no reply: the next server */
            }
        }
    }
    if (saw_failure)
        return LOOKUP_SERVFAIL;
    return saw_malformed ? LOOKUP_BAD_REPLY : LOOKUP_NO_REPLY;
}

const char *lookup_status_text(enum lookup_status status)
{
    switch (status) {
    case LOOKUP_FOUND: return "found";
    case LOOKUP_NODATA: return "no address of that family";
    case LOOKUP_NXDOMAIN: return "no such name";
    case LOOKUP_SERVFAIL: return "the nameservers failed to answer";
    case LOOKUP_NO_REPLY: return "no reply from the nameservers";
    case LOOKUP_BAD_REPLY: return "malformed reply from the nameservers";
    case LOOKUP_NO_SERVERS: return "no nameservers configured";
    case LOOKUP_ERROR: return "local error";
    }
    return "unknown";
}
