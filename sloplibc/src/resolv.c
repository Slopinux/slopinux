/*
 * Host name resolution (slopresolv.h; Stage 9 #4, D-073, D-074): the hosts file and
 * resolv.conf, DNS over UDP with retries across the nameservers, and TCP when a UDP
 * reply is truncated (RFC 1035 §4.2, RFC 7766). Each UDP query uses a connected
 * socket, so the kernel drops datagrams from any other address or port; the reply
 * must also carry the random query ID and repeat the question (slop_dns_parse_reply),
 * or it is ignored. No static state: everything lives on the stack or in the caller's
 * buffer.
 */

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <unistd.h>

#include "dns.h"
#include "lines.h"
#include "netutil.h"

#define DEFAULT_HOSTS "/etc/hosts"
#define DEFAULT_RESOLV "/etc/resolv.conf"
#define DEFAULT_TIMEOUT_MS 5000
#define DEFAULT_ATTEMPTS 2

/* Results of one exchange with one server besides the dns_status values (>= 0) and
 * a negative errno for a local error. */
#define EXCHANGE_NO_REPLY 100

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

/* Split off the next blank-separated word of *p; NULL at the end or a comment. */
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
    int v = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        if (*text < '0' || *text > '9')
            return -1;
        v = v * 10 + (*text - '0');
        if (v > max)
            return -1;
    }
    return v > 0 ? v : -1;
}

int slop_resolv_conf_read(const char *path, struct slop_resolv_conf *conf)
{
    struct lines l;
    char *line;
    int ret;

    memset(conf, 0, sizeof *conf);
    conf->timeout_ms = DEFAULT_TIMEOUT_MS;
    conf->attempts = DEFAULT_ATTEMPTS;
    ret = slop_lines_open(&l, path != NULL ? path : DEFAULT_RESOLV,
                          path != NULL ? LINES_OWNER_CALLER : LINES_OWNER_SYSTEM);
    if (ret == -ENOENT)
        return 0;
    if (ret < 0)
        return ret;
    while ((ret = slop_lines_next(&l, &line)) == 1) {
        char *word = next_word(&line);

        if (word == NULL)
            continue;
        if (strcmp(word, "nameserver") == 0) {
            struct slop_addr a;

            word = next_word(&line);
            /* Unusable entries (scoped addresses, names) are skipped like glibc does. */
            if (word != NULL && conf->count < SLOP_RESOLVE_MAX_SERVERS &&
                slop_addr_parse(word, &a) == 0)
                conf->server[conf->count++] = a;
        } else if (strcmp(word, "options") == 0) {
            while ((word = next_word(&line)) != NULL) {
                int v;

                if (strncmp(word, "timeout:", 8) == 0 && (v = option_value(word + 8, 30)) > 0)
                    conf->timeout_ms = v * 1000;
                else if (strncmp(word, "attempts:", 9) == 0 &&
                         (v = option_value(word + 9, 5)) > 0)
                    conf->attempts = v;
            }
        }
        /* search, domain, sortlist and anything else: not supported, ignored. */
    }
    slop_lines_close(&l);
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

/* Addresses for name in a hosts file (NULL: the system's), in file order: the number
 * found (at most max), 0 if none or the file is missing, or a negative errno. */
static int hosts_find(const char *path, const char *name, int family,
                      struct slop_addr *out, size_t max)
{
    struct lines l;
    char *line;
    size_t found = 0;
    int ret = slop_lines_open(&l, path != NULL ? path : DEFAULT_HOSTS,
                              path != NULL ? LINES_OWNER_CALLER : LINES_OWNER_SYSTEM);

    if (ret == -ENOENT)
        return 0;
    if (ret < 0)
        return ret;
    while (found < max && (ret = slop_lines_next(&l, &line)) == 1) {
        char *word = next_word(&line);
        struct slop_addr a;

        if (word == NULL || slop_addr_parse(word, &a) < 0)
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
    slop_lines_close(&l);
    return ret < 0 ? ret : (int)found;
}

struct query {
    const struct slop_addr *server;
    unsigned int port;
    const uint8_t *packet;
    size_t len;
    uint16_t id;
    const uint8_t *qname;
    uint16_t qtype;
    long long deadline;
};

static int udp_exchange(const struct query *q, struct dns_answer *answer)
{
    uint8_t reply[DNS_MAX_UDP];
    struct sockaddr_storage to;
    socklen_t to_len = slop_addr_sockaddr(q->server, q->port, &to);
    int fd = socket(q->server->family, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int result = EXCHANGE_NO_REPLY;

    if (fd < 0)
        return -errno;
    if (connect(fd, (struct sockaddr *)&to, to_len) < 0 || send(fd, q->packet, q->len, 0) < 0) {
        (void)close(fd);
        return EXCHANGE_NO_REPLY; /* unreachable server: try the next one */
    }
    for (;;) {
        ssize_t n;
        int ret = slop_wait_fd(fd, POLLIN, q->deadline);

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
        ret = (int)slop_dns_parse_reply(reply, (size_t)n, q->id, q->qname, q->qtype, answer);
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

        if (slop_wait_fd(fd, POLLIN, deadline) <= 0)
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

static int tcp_exchange(const struct query *q, struct dns_answer *answer,
                        struct slop_resolve_buffer *buffer)
{
    uint8_t out[2 + DNS_MAX_UDP];
    uint8_t len_bytes[2];
    struct sockaddr_storage to;
    socklen_t to_len = slop_addr_sockaddr(q->server, q->port, &to);
    int fd = socket(q->server->family, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int error = 0;
    socklen_t error_len = sizeof error;
    size_t sent = 0;
    size_t reply_len;
    int result = EXCHANGE_NO_REPLY;

    if (fd < 0)
        return -errno;
    if (connect(fd, (struct sockaddr *)&to, to_len) < 0) {
        if (errno != EINPROGRESS || slop_wait_fd(fd, POLLOUT, q->deadline) <= 0 ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &error_len) < 0 || error != 0)
            goto done;
    }
    out[0] = (uint8_t)(q->len >> 8);
    out[1] = (uint8_t)q->len;
    memcpy(out + 2, q->packet, q->len);
    while (sent < q->len + 2) {
        ssize_t w;

        if (slop_wait_fd(fd, POLLOUT, q->deadline) <= 0)
            goto done;
        w = send(fd, out + sent, q->len + 2 - sent, MSG_NOSIGNAL);
        if (w < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (w < 0)
            goto done;
        sent += (size_t)w;
    }
    if (read_full(fd, len_bytes, 2, q->deadline) < 0)
        goto done;
    reply_len = ((size_t)len_bytes[0] << 8) | len_bytes[1];
    if (read_full(fd, buffer->message, reply_len, q->deadline) < 0)
        goto done;
    result = (int)slop_dns_parse_reply(buffer->message, reply_len, q->id, q->qname,
                                       q->qtype, answer);
    /* Over TCP there is one reply per query: a mismatch or a second TC is bad. */
    if (result == DNS_MISMATCH || result == DNS_TRUNCATED)
        result = DNS_MALFORMED;
done:
    (void)close(fd);
    return result;
}

static int random_id(uint16_t *id)
{
    for (;;) {
        ssize_t n = getrandom(id, sizeof *id, 0);

        if (n == (ssize_t)sizeof *id)
            return 0;
        if (n < 0 && errno != EINTR)
            return -errno;
    }
}

/* Ask the servers for qname/qtype until one gives a final answer or time runs out. */
static enum slop_resolve_status resolve_dns(const struct slop_resolv_conf *conf,
                                            unsigned int port, const uint8_t *qname,
                                            uint16_t qtype, long long deadline,
                                            struct dns_answer *answer, int *error,
                                            struct slop_resolve_buffer *buffer)
{
    uint8_t packet[DNS_MAX_UDP];
    int saw_failure = 0;

    if (conf->count == 0)
        return SLOP_RESOLVE_NO_SERVERS;
    for (int attempt = 0; attempt < conf->attempts; attempt++) {
        for (int i = 0; i < conf->count; i++) {
            struct query q;
            long long now = slop_now_ms();
            int ret;

            if (now >= deadline)
                goto out;
            q.server = &conf->server[i];
            q.port = port;
            q.packet = packet;
            q.qname = qname;
            q.qtype = qtype;
            q.deadline = deadline - now > conf->timeout_ms ? now + conf->timeout_ms : deadline;
            ret = random_id(&q.id);
            if (ret < 0) {
                *error = -ret;
                return SLOP_RESOLVE_LOCAL_ERROR;
            }
            q.len = slop_dns_build_query(packet, sizeof packet, q.id, qname, qtype);
            if (q.len == 0) {
                *error = EINVAL;
                return SLOP_RESOLVE_LOCAL_ERROR;
            }
            ret = udp_exchange(&q, answer);
            if (ret == DNS_TRUNCATED)
                ret = tcp_exchange(&q, answer, buffer);
            if (ret < 0) {
                *error = -ret;
                return SLOP_RESOLVE_LOCAL_ERROR;
            }
            switch (ret) {
            case DNS_ANSWER:
                return SLOP_RESOLVE_FOUND;
            case DNS_NODATA:
                return SLOP_RESOLVE_NO_DATA;
            case DNS_NXDOMAIN:
                return SLOP_RESOLVE_NO_NAME;
            case DNS_SERVFAIL:
            case DNS_REFUSED:
            case DNS_MALFORMED:
                saw_failure = 1;
                break;
            default:
                break; /* no reply: the next server */
            }
        }
    }
out:
    return saw_failure ? SLOP_RESOLVE_SERVER_FAILURE : SLOP_RESOLVE_NO_REPLY;
}

static void add_answer(const struct dns_answer *ans, struct slop_addr *addrs, size_t max,
                       struct slop_resolve_result *result)
{
    for (int i = 0; i < ans->count && result->count < max; i++)
        addrs[result->count++] = ans->addr[i];
    if (ans->cnames > 0 && result->canonical[0] == '\0' &&
        slop_dns_name_text(ans->canon, result->canonical, sizeof result->canonical) < 0)
        result->canonical[0] = '\0';
}

static enum slop_resolve_status local_error(struct slop_resolve_result *result, int error)
{
    result->error = error;
    return SLOP_RESOLVE_LOCAL_ERROR;
}

enum slop_resolve_status slop_resolve(const struct slop_resolve_config *config,
                                      const char *name, int family, int timeout_ms,
                                      struct slop_addr *addrs, size_t max,
                                      struct slop_resolve_result *result,
                                      struct slop_resolve_buffer *buffer)
{
    struct slop_resolve_config defaults = { NULL, NULL, 0 };
    struct slop_resolv_conf conf;
    struct dns_answer ans;
    uint8_t qname[DNS_MAX_WIRE];
    enum slop_resolve_status st4 = SLOP_RESOLVE_NO_DATA;
    enum slop_resolve_status st6 = SLOP_RESOLVE_NO_DATA;
    struct slop_addr numeric;
    long long deadline;
    int ret;

    if (result == NULL)
        return SLOP_RESOLVE_LOCAL_ERROR;
    memset(result, 0, sizeof *result);
    if (config == NULL)
        config = &defaults;
    if (name == NULL || (addrs == NULL && max > 0) || buffer == NULL || timeout_ms < 0 ||
        (family != AF_UNSPEC && family != AF_INET && family != AF_INET6) ||
        config->port > 65535)
        return local_error(result, EINVAL);
    deadline = timeout_ms > 0 ? slop_now_ms() + timeout_ms : SLOP_NO_DEADLINE;
    if (slop_addr_parse(name, &numeric) == 0) {
        if (family != AF_UNSPEC && numeric.family != family)
            return SLOP_RESOLVE_NO_DATA;
        if (max == 0)
            return local_error(result, EINVAL);
        addrs[result->count++] = numeric;
        return SLOP_RESOLVE_FOUND;
    }
    if (slop_dns_encode_name(name, qname, sizeof qname) < 0)
        return SLOP_RESOLVE_BAD_NAME;
    if (max == 0)
        return local_error(result, EINVAL);
    ret = hosts_find(config->hosts_path, name, family, addrs, max);
    if (ret < 0)
        return local_error(result, -ret);
    if (ret > 0) {
        result->count = (size_t)ret;
        return SLOP_RESOLVE_FOUND;
    }
    ret = slop_resolv_conf_read(config->resolv_path, &conf);
    if (ret < 0)
        return local_error(result, -ret);
    if (family != AF_INET6) {
        st4 = resolve_dns(&conf, config->port != 0 ? config->port : 53, qname, DNS_TYPE_A,
                          deadline, &ans, &result->error, buffer);
        if (st4 == SLOP_RESOLVE_FOUND)
            add_answer(&ans, addrs, max, result);
    }
    /* No AAAA query after a definite "no such name" or a local failure. */
    if (family != AF_INET && result->count < max && st4 != SLOP_RESOLVE_NO_NAME &&
        st4 != SLOP_RESOLVE_NO_SERVERS && st4 != SLOP_RESOLVE_LOCAL_ERROR) {
        st6 = resolve_dns(&conf, config->port != 0 ? config->port : 53, qname,
                          DNS_TYPE_AAAA, deadline, &ans, &result->error, buffer);
        if (st6 == SLOP_RESOLVE_FOUND)
            add_answer(&ans, addrs, max, result);
    }
    if (result->count > 0) {
        result->error = 0;
        return SLOP_RESOLVE_FOUND;
    }
    if (family == AF_INET6 || (st4 == SLOP_RESOLVE_NO_DATA && family == AF_UNSPEC))
        return st6;
    return st4;
}

const char *slop_resolve_text(enum slop_resolve_status status)
{
    switch (status) {
    case SLOP_RESOLVE_FOUND: return "found";
    case SLOP_RESOLVE_NO_NAME: return "no such name";
    case SLOP_RESOLVE_NO_DATA: return "no address of that family";
    case SLOP_RESOLVE_SERVER_FAILURE: return "the nameservers failed to answer";
    case SLOP_RESOLVE_NO_REPLY: return "no reply from the nameservers";
    case SLOP_RESOLVE_NO_SERVERS: return "no nameservers configured";
    case SLOP_RESOLVE_BAD_NAME: return "not an address or a valid host name";
    case SLOP_RESOLVE_LOCAL_ERROR: return "local error";
    }
    return "unknown status";
}
