/*
 * Tests of sloplibc's resolver (slopresolv.h; Stage 9 criteria 3 and 4, D-074), built
 * with UBSan traps so undefined behaviour stops the program.
 *
 *   resolv-test unit      hand-made DNS messages and the API's argument handling
 *   resolv-test fuzz N    N generated DNS replies (deterministic seed)
 *   resolv-test lookup [-4|-6] [-c RESOLV_CONF] [-H HOSTS] [-p PORT] [-t MS] NAME
 *                         slop_resolve(), printed like `slopnet lookup`
 *   resolv-test connect [-c RESOLV_CONF] [-H HOSTS] [-p PORT] HOST TCP_PORT MS
 *                         slop_tcp_connect(), then copy up to 4 KiB the server sends
 *
 * The lookup and connect modes are driven by tests/sloplibc/resolv_test.py against a
 * scripted DNS server and TCP servers on loopback. The fuzz inputs are valid replies
 * with bytes flipped, cut, extended or overwritten with compression pointers and
 * length fields, or plain random bytes; every other one is parsed from an odd address.
 * The DNS cases moved here from the slopnet parser test with the resolver.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <slopresolv.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "dns.h"

#define NAME "resolv-test"

static int failures;
static int checks;

static void expect(int ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        (void)printf("%s: FAIL: %s\n", NAME, what);
    }
}

/* ------------------------------------------------------------------ DNS */

struct msg {
    uint8_t b[2048];
    size_t len;
};

static void put(struct msg *m, const void *data, size_t n)
{
    memcpy(m->b + m->len, data, n);
    m->len += n;
}

static void put16(struct msg *m, unsigned v)
{
    uint8_t x[2] = { (uint8_t)(v >> 8), (uint8_t)v };

    put(m, x, 2);
}
static void put_name(struct msg *m, const char *text)
{
    uint8_t w[DNS_MAX_WIRE];
    int n = slop_dns_encode_name(text, w, sizeof w);

    put(m, w, (size_t)n);
}

/* Header and question; ancount is filled in by the caller's answers. */
static void dns_head(struct msg *m, unsigned id, unsigned flags, unsigned qd, unsigned an,
                     const char *qname, unsigned qtype)
{
    m->len = 0;
    put16(m, id);
    put16(m, flags);
    put16(m, qd);
    put16(m, an);
    put16(m, 0);
    put16(m, 0);
    if (qd > 0) {
        put_name(m, qname);
        put16(m, qtype);
        put16(m, DNS_CLASS_IN);
    }
}

static void dns_rr_head(struct msg *m, unsigned type, unsigned rdlen)
{
    put16(m, type);
    put16(m, DNS_CLASS_IN);
    put16(m, 0);
    put16(m, 60);
    put16(m, rdlen);
}

static const uint8_t ptr_q[2] = { 0xc0, 0x0c };

static void a_reply(struct msg *m, unsigned id, int count)
{
    dns_head(m, id, 0x8180, 1, (unsigned)count, "a.test", DNS_TYPE_A);
    for (int i = 0; i < count; i++) {
        uint8_t ip[4] = { 192, 0, 2, (uint8_t)(1 + i) };

        put(m, ptr_q, 2);
        dns_rr_head(m, DNS_TYPE_A, 4);
        put(m, ip, 4);
    }
}

static enum dns_status parse_a(const struct msg *m, unsigned id, struct dns_answer *ans)
{
    uint8_t q[DNS_MAX_WIRE];

    (void)slop_dns_encode_name("a.test", q, sizeof q);
    return slop_dns_parse_reply(m->b, m->len, (uint16_t)id, q, DNS_TYPE_A, ans);
}

static void test_dns_names(void)
{
    static const char *const good[] = {
        "a", "a.test", "a.test.", "x-y_z.example.org", ".",
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijk.org",
    };
    static const char *const bad[] = {
        "", "..", "a..b", ".a", "a b", "a/b", "a\x01", "a.test..",
        "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijkl.org",
    };
    uint8_t w[DNS_MAX_WIRE];
    char text[DNS_MAX_TEXT];
    char long_name[300];

    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++)
        expect(slop_dns_encode_name(good[i], w, sizeof w) > 0, good[i]);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        expect(slop_dns_encode_name(bad[i], w, sizeof w) < 0, "an invalid name is rejected");
    /* 63 labels of 3 bytes: 252 + root = 253 bytes of wire form fits; 64 do not. */
    memset(long_name, 0, sizeof long_name);
    for (int i = 0; i < 63; i++)
        memcpy(long_name + i * 4, "abc.", 4);
    long_name[63 * 4 - 1] = '\0';
    expect(slop_dns_encode_name(long_name, w, sizeof w) == 253, "a 253-byte wire name fits");
    long_name[63 * 4 - 1] = '.';
    memcpy(long_name + 63 * 4, "abcd", 5);
    expect(slop_dns_encode_name(long_name, w, sizeof w) < 0, "a name over 255 bytes is rejected");
    expect(slop_dns_encode_name("a.test", w, 5) < 0, "encoding into a short buffer fails");
    (void)slop_dns_encode_name("Ab.Test", w, sizeof w);
    expect(slop_dns_name_text(w, text, sizeof text) == 0 && strcmp(text, "Ab.Test") == 0,
           "wire name back to text");
    {
        const uint8_t odd[] = { 3, 'a', 0x07, '.', 0 };

        expect(slop_dns_name_text(odd, text, sizeof text) == 0 && strcmp(text, "a??") == 0,
               "control bytes and dots inside a label print as '?'");
    }
    expect(slop_dns_name_text(w, text, 4) < 0, "name text into a short buffer fails");
    {
        uint8_t x[DNS_MAX_WIRE];

        (void)slop_dns_encode_name("ac.TEST", x, sizeof x);
        expect(slop_dns_name_equal(w, x) == 0, "different names differ");
        (void)slop_dns_encode_name("ab.TEST", x, sizeof x);
        (void)slop_dns_encode_name("ab.test", w, sizeof w);
        expect(slop_dns_name_equal(w, x) == 1, "names compare without case");
    }
}

static void test_dns_query(void)
{
    uint8_t q[DNS_MAX_WIRE];
    uint8_t buf[DNS_MAX_UDP];
    size_t len;

    (void)slop_dns_encode_name("a.test", q, sizeof q);
    len = slop_dns_build_query(buf, sizeof buf, 0xbeef, q, DNS_TYPE_AAAA);
    expect(len == 12 + 8 + 4, "query length");
    expect(buf[0] == 0xbe && buf[1] == 0xef && buf[2] == 0x01 && buf[3] == 0 &&
           buf[5] == 1 && buf[7] == 0, "query header: ID, RD, one question");
    expect(buf[len - 3] == DNS_TYPE_AAAA && buf[len - 1] == DNS_CLASS_IN, "query type, class");
    expect(slop_dns_build_query(buf, 20, 1, q, DNS_TYPE_A) == 0, "a short query buffer fails");
}

static void test_dns_replies(void)
{
    static struct msg m;
    static struct dns_answer ans;
    uint8_t q[DNS_MAX_WIRE];

    (void)slop_dns_encode_name("a.test", q, sizeof q);
    a_reply(&m, 7, 2);
    expect(parse_a(&m, 7, &ans) == DNS_ANSWER && ans.count == 2 && ans.cnames == 0 &&
           ans.addr[1].bytes[3] == 2, "a reply with two A records");
    for (size_t cut = 0; cut < m.len; cut++) {
        enum dns_status st = slop_dns_parse_reply(m.b, cut, 7, q, DNS_TYPE_A, &ans);

        if (st == DNS_ANSWER || (cut >= 12 && st != DNS_MALFORMED)) {
            expect(0, "every truncation of a reply is malformed");
            break;
        }
    }
    expect(parse_a(&m, 8, &ans) == DNS_MISMATCH, "a wrong ID is a mismatch");
    m.b[2] &= 0x7f;
    expect(parse_a(&m, 7, &ans) == DNS_MISMATCH, "a query (QR clear) is a mismatch");
    m.b[2] |= 0x80;
    m.b[2] |= 0x02;
    expect(parse_a(&m, 7, &ans) == DNS_TRUNCATED, "TC set is truncated");
    m.b[2] &= (uint8_t)~0x02;
    m.b[3] = 0x82;
    expect(parse_a(&m, 7, &ans) == DNS_SERVFAIL, "RCODE 2 is SERVFAIL");
    m.b[3] = 0x83;
    expect(parse_a(&m, 7, &ans) == DNS_NXDOMAIN, "RCODE 3 is NXDOMAIN");
    m.b[3] = 0x85;
    expect(parse_a(&m, 7, &ans) == DNS_REFUSED, "RCODE 5 is refused");
    m.b[3] = 0x80;
    m.b[2] = 0x80 | (2 << 3);
    expect(parse_a(&m, 7, &ans) == DNS_MISMATCH, "a reply with another opcode is a mismatch");

    a_reply(&m, 7, 0);
    expect(parse_a(&m, 7, &ans) == DNS_NODATA, "no answers is NODATA");
    a_reply(&m, 7, 20);
    expect(parse_a(&m, 7, &ans) == DNS_ANSWER && ans.count == DNS_MAX_ADDRS,
           "at most 8 addresses are kept");

    dns_head(&m, 7, 0x8180, 2, 0, "a.test", DNS_TYPE_A);
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "two questions are malformed");
    dns_head(&m, 7, 0x8185, 0, 0, "a.test", DNS_TYPE_A);
    expect(parse_a(&m, 7, &ans) == DNS_REFUSED, "REFUSED without a question");
    dns_head(&m, 7, 0x8180, 0, 0, "a.test", DNS_TYPE_A);
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "NOERROR without a question");
    dns_head(&m, 7, 0x8180, 1, 0, "b.test", DNS_TYPE_A);
    expect(parse_a(&m, 7, &ans) == DNS_MISMATCH, "another question is a mismatch");
    dns_head(&m, 7, 0x8180, 1, 0, "A.TEST", DNS_TYPE_A);
    expect(parse_a(&m, 7, &ans) == DNS_NODATA, "the question compares without case");
    dns_head(&m, 7, 0x8180, 1, 0, "a.test", DNS_TYPE_AAAA);
    expect(parse_a(&m, 7, &ans) == DNS_MISMATCH, "another type is a mismatch");

    /* An A record with 5 bytes of data. */
    dns_head(&m, 7, 0x8180, 1, 1, "a.test", DNS_TYPE_A);
    put(&m, ptr_q, 2);
    dns_rr_head(&m, DNS_TYPE_A, 5);
    put(&m, "\1\2\3\4\5", 5);
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "an A record of 5 bytes is malformed");

    /* A good A record followed by a broken one: no address may be handed out. */
    dns_head(&m, 7, 0x8180, 1, 2, "a.test", DNS_TYPE_A);
    put(&m, ptr_q, 2);
    dns_rr_head(&m, DNS_TYPE_A, 4);
    put(&m, "\1\2\3\4", 4);
    put(&m, ptr_q, 2);
    dns_rr_head(&m, DNS_TYPE_A, 3);
    put(&m, "\1\2\3", 3);
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED && ans.count == 0,
           "a malformed reply hands out no address read before the error");

    /* RDLENGTH past the end. */
    dns_head(&m, 7, 0x8180, 1, 1, "a.test", DNS_TYPE_A);
    put(&m, ptr_q, 2);
    dns_rr_head(&m, DNS_TYPE_A, 40);
    put(&m, "\1\2\3\4", 4);
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "RDLENGTH beyond the reply is malformed");

    /* Owner names: a pointer to itself, a forward pointer, a reserved label type. */
    {
        static const uint8_t bad_owner[][2] = { { 0, 0 }, { 0, 2 }, { 0x40, 1 } };

        for (int k = 0; k < 3; k++) {
            uint8_t p[2];
            size_t at;

            dns_head(&m, 7, 0x8180, 1, 1, "a.test", DNS_TYPE_A);
            at = m.len;
            if (k < 2) {
                p[0] = (uint8_t)(0xc0 | ((at + bad_owner[k][1]) >> 8));
                p[1] = (uint8_t)(at + bad_owner[k][1]);
            } else {
                p[0] = bad_owner[k][0];
                p[1] = bad_owner[k][1];
            }
            put(&m, p, 2);
            dns_rr_head(&m, DNS_TYPE_A, 4);
            put(&m, "\1\2\3\4", 4);
            expect(parse_a(&m, 7, &ans) == DNS_MALFORMED,
                   k == 0 ? "a pointer to itself is malformed" :
                   k == 1 ? "a forward pointer is malformed" :
                            "a 0x40 label type is malformed");
        }
    }

    /* A name made of pointers that each add a 63-byte label: over 255 bytes. */
    {
        size_t first;
        size_t prev;
        uint8_t label[64];

        dns_head(&m, 7, 0x8180, 1, 1, "a.test", DNS_TYPE_A);
        memset(label + 1, 'x', 63);
        label[0] = 63;
        first = m.len;
        put(&m, label, 64);
        put(&m, ptr_q, 2);          /* x...x.a.test */
        prev = first;
        for (int i = 0; i < 4; i++) {
            uint8_t p[2] = { (uint8_t)(0xc0 | (prev >> 8)), (uint8_t)prev };
            size_t here = m.len;

            put(&m, label, 64);
            put(&m, p, 2);
            prev = here;
        }
        {
            uint8_t p[2] = { (uint8_t)(0xc0 | (prev >> 8)), (uint8_t)prev };
            size_t pos = m.len;
            uint8_t out[DNS_MAX_WIRE];

            put(&m, p, 2);
            expect(slop_dns_read_name(m.b, m.len, &pos, out) < 0,
                   "a compressed name over 255 bytes is malformed");
        }
    }

    /* CNAME chains: 8 links are followed, 9 are too many, a loop never ends. */
    for (int links = 8; links <= 9; links++) {
        char owner[16];
        char target[16];

        dns_head(&m, 7, 0x8180, 1, (unsigned)links + 1, "a.test", DNS_TYPE_A);
        for (int i = 0; i < links; i++) {
            uint8_t w[DNS_MAX_WIRE];
            int n;

            (void)snprintf(owner, sizeof owner, i ? "c%d.test" : "a.test", i);
            (void)snprintf(target, sizeof target, "c%d.test", i + 1);
            put_name(&m, owner);
            n = slop_dns_encode_name(target, w, sizeof w);
            dns_rr_head(&m, DNS_TYPE_CNAME, (unsigned)n);
            put(&m, w, (size_t)n);
        }
        put_name(&m, target);
        dns_rr_head(&m, DNS_TYPE_A, 4);
        put(&m, "\x0a\0\0\x01", 4);
        if (links == 8)
            expect(parse_a(&m, 7, &ans) == DNS_ANSWER && ans.cnames == 8,
                   "a chain of 8 CNAMEs is followed");
        else
            expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "a chain of 9 CNAMEs is malformed");
    }
    dns_head(&m, 7, 0x8180, 1, 2, "a.test", DNS_TYPE_A);
    put(&m, ptr_q, 2);
    dns_rr_head(&m, DNS_TYPE_CNAME, 8);
    put_name(&m, "b.test");
    put_name(&m, "b.test");
    dns_rr_head(&m, DNS_TYPE_CNAME, 2);
    put(&m, ptr_q, 2);
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "a CNAME loop is malformed");
    dns_head(&m, 7, 0x8180, 1, 2, "a.test", DNS_TYPE_A);
    for (int i = 0; i < 2; i++) {
        put(&m, ptr_q, 2);
        dns_rr_head(&m, DNS_TYPE_CNAME, 8);
        put_name(&m, i ? "c.test" : "b.test");
    }
    expect(parse_a(&m, 7, &ans) == DNS_MALFORMED, "two CNAMEs for one name are malformed");
}

/* ------------------------------------------------------------------ API */

static void test_api(void)
{
    static struct slop_resolve_buffer buffer;
    struct slop_resolve_config missing = { "/nonexistent/hosts", "/nonexistent/resolv.conf", 0 };
    struct slop_resolve_config bad_port = { NULL, NULL, 65536 };
    struct slop_resolve_result res;
    struct slop_resolv_conf conf;
    struct slop_addr a[2];
    enum slop_resolve_status st;
    static const enum slop_resolve_status all[] = {
        SLOP_RESOLVE_FOUND, SLOP_RESOLVE_NO_NAME, SLOP_RESOLVE_NO_DATA,
        SLOP_RESOLVE_SERVER_FAILURE, SLOP_RESOLVE_NO_REPLY, SLOP_RESOLVE_NO_SERVERS,
        SLOP_RESOLVE_BAD_NAME, SLOP_RESOLVE_LOCAL_ERROR,
    };
    int fd;

    expect(slop_resolve(NULL, "a.test", AF_UNSPEC, 0, a, 2, NULL, &buffer) ==
           SLOP_RESOLVE_LOCAL_ERROR, "a NULL result is a local error");
    st = slop_resolve(NULL, "a.test", AF_UNSPEC, 0, a, 2, &res, NULL);
    expect(st == SLOP_RESOLVE_LOCAL_ERROR && res.error == EINVAL && res.count == 0,
           "a NULL buffer is EINVAL");
    st = slop_resolve(NULL, NULL, AF_UNSPEC, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_LOCAL_ERROR && res.error == EINVAL, "a NULL name is EINVAL");
    st = slop_resolve(NULL, "a.test", AF_UNIX, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_LOCAL_ERROR && res.error == EINVAL, "AF_UNIX is EINVAL");
    st = slop_resolve(NULL, "a.test", AF_UNSPEC, -1, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_LOCAL_ERROR && res.error == EINVAL,
           "a negative timeout is EINVAL");
    st = slop_resolve(&bad_port, "a.test", AF_UNSPEC, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_LOCAL_ERROR && res.error == EINVAL, "port 65536 is EINVAL");
    st = slop_resolve(NULL, "192.0.2.5", AF_UNSPEC, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_FOUND && res.count == 1 && a[0].family == AF_INET &&
           a[0].bytes[0] == 192 && a[0].bytes[3] == 5 && res.canonical[0] == '\0',
           "a numeric IPv4 name is returned as it is");
    st = slop_resolve(NULL, "2001:db8::5", AF_INET6, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_FOUND && res.count == 1 && a[0].family == AF_INET6 &&
           a[0].bytes[0] == 0x20 && a[0].bytes[15] == 5, "a numeric IPv6 name is returned");
    st = slop_resolve(NULL, "192.0.2.5", AF_INET6, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_NO_DATA && res.count == 0,
           "a numeric IPv4 name asked as IPv6 has no data");
    st = slop_resolve(NULL, "192.0.2.5", AF_UNSPEC, 0, a, 0, &res, &buffer);
    expect(st == SLOP_RESOLVE_LOCAL_ERROR && res.error == EINVAL, "max 0 is EINVAL");
    expect(slop_resolve(NULL, "bad name", AF_UNSPEC, 0, a, 2, &res, &buffer) ==
           SLOP_RESOLVE_BAD_NAME, "a space makes a bad name");
    expect(slop_resolve(NULL, "a..test", AF_UNSPEC, 0, a, 2, &res, &buffer) ==
           SLOP_RESOLVE_BAD_NAME, "an empty label makes a bad name");
    st = slop_resolve(&missing, "a.test", AF_UNSPEC, 0, a, 2, &res, &buffer);
    expect(st == SLOP_RESOLVE_NO_SERVERS && res.count == 0 && res.error == 0,
           "missing hosts and resolv.conf files mean no servers");
    expect(slop_resolv_conf_read("/nonexistent/resolv.conf", &conf) == 0 && conf.count == 0 &&
           conf.timeout_ms == 5000 && conf.attempts == 2,
           "a missing resolv.conf reads as no servers with the default options");
    expect(slop_resolv_conf_read("/", &conf) == -EINVAL, "a directory as resolv.conf is EINVAL");
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        const char *t = slop_resolve_text(all[i]);

        expect(t != NULL && t[0] != '\0', "every status has a text");
        for (size_t k = 0; k < i; k++)
            expect(strcmp(t, slop_resolve_text(all[k])) != 0, "status texts differ");
    }
    expect(strcmp(slop_resolve_text(SLOP_RESOLVE_NO_NAME), "no such name") == 0,
           "NO_NAME reads 'no such name'");
    expect(strcmp(slop_resolve_text((enum slop_resolve_status)99), "unknown status") == 0,
           "an unknown status has a text");
    expect(slop_tcp_connect_addrs(a, 1, 0, 1000) == -EINVAL, "connect to port 0 is EINVAL");
    expect(slop_tcp_connect_addrs(a, 1, 80, 0) == -EINVAL, "a zero connect timeout is EINVAL");
    expect(slop_tcp_connect_addrs(NULL, 1, 80, 1000) == -EINVAL, "NULL addresses are EINVAL");
    expect(slop_tcp_connect_addrs(a, 0, 80, 1000) == -ENOENT, "no addresses is ENOENT");
    fd = slop_tcp_connect(NULL, NULL, 80, 1000, &st, &buffer);
    expect(fd == -EINVAL, "connect to a NULL host is EINVAL");
    fd = slop_tcp_connect(NULL, "bad name", 80, 1000, &st, &buffer);
    expect(fd == -EINVAL && st == SLOP_RESOLVE_BAD_NAME, "connect to a bad name is EINVAL");
    fd = slop_tcp_connect(&missing, "a.test", 80, 1000, &st, &buffer);
    expect(fd == -ENOENT && st == SLOP_RESOLVE_NO_SERVERS,
           "connect without nameservers is ENOENT");
    fd = slop_tcp_connect(NULL, "192.0.2.5", 80, 1000, &st, NULL);
    expect(fd == -EINVAL, "connect without a buffer is EINVAL");
}

/* ----------------------------------------------------------------- fuzz */

static uint64_t rng = 0x9e3779b97f4a7c15ULL;

static uint64_t next_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static size_t below(size_t n)
{
    return n == 0 ? 0 : (size_t)(next_rand() % n);
}

/* Mutate seed into out (capacity cap); returns the new length. */
static size_t mutate(const uint8_t *seed, size_t len, uint8_t *out, size_t cap)
{
    size_t n = len < cap ? len : cap;
    int kind = (int)below(7);

    memcpy(out, seed, n);
    switch (kind) {
    case 0: /* random bytes */
        n = below(cap < 700 ? cap : 700);
        for (size_t i = 0; i < n; i++)
            out[i] = (uint8_t)next_rand();
        break;
    case 1: /* flip a few bytes */
        for (int k = 1 + (int)below(8); k > 0 && n > 0; k--) {
            /* Two statements: C leaves the order of two draws in one expression
             * unspecified. The value is drawn first, as GCC did before, so the
             * inputs and the counts they give stay the same. */
            uint8_t flip = (uint8_t)(1 + below(255));

            out[below(n)] ^= flip;
        }
        break;
    case 2: /* cut */
        n = below(n + 1);
        break;
    case 3: /* extend with random bytes, up to oversized */
        while (n < cap && below(64) != 0) {
            size_t more = below(cap - n < 4096 ? cap - n : 4096) + 1;

            for (size_t i = 0; i < more && n < cap; i++)
                out[n++] = (uint8_t)next_rand();
        }
        break;
    case 4: /* compression-pointer-like pairs anywhere */
        for (int k = 1 + (int)below(4); k > 1 && n > 1; k--) {
            size_t at = below(n - 1);

            out[at] = (uint8_t)(0xc0 | below(4));
            out[at + 1] = (uint8_t)next_rand();
        }
        break;
    case 5: /* overwrite a 16- or 32-bit field with an extreme value */
        if (n >= 4) {
            static const uint32_t extremes[] = { 0, 1, 3, 4, 0xff, 0xffff, 0x7fffffff,
                                                 0xffffffff, 16, 15, 17, 512, 576 };
            uint32_t v = extremes[below(sizeof extremes / sizeof extremes[0])];
            size_t at = below(n - 3);

            if (below(2))
                memcpy(out + at, &v, 4);
            else
                memcpy(out + at, &v, 2);
        }
        break;
    default: /* splice the seed's tail onto itself */
        if (n > 2) {
            size_t from = below(n);
            size_t to = below(n);
            size_t count = n - (from > to ? from : to);

            memmove(out + to, out + from, count);
        }
        break;
    }
    return n;
}
/* 1 if a wire name has labels of at most 63 bytes and at most 255 bytes in all. */
static int wire_ok(const uint8_t *name)
{
    size_t i = 0;

    while (name[i] != 0) {
        if (name[i] > 63)
            return 0;
        i += (size_t)name[i] + 1;
        if (i >= DNS_MAX_WIRE)
            return 0;
    }
    return 1;
}
static void fuzz(long count)
{
    static uint8_t space[70001];
    static struct msg seeds[4];
    struct dns_answer ans;
    uint8_t q[DNS_MAX_WIRE];
    long bad_dns = 0;

    (void)slop_dns_encode_name("a.test", q, sizeof q);
    a_reply(&seeds[0], 7, 3);
    {
        struct msg *m = &seeds[1];

        dns_head(m, 7, 0x8180, 1, 2, "a.test", DNS_TYPE_A);
        put(m, ptr_q, 2);
        dns_rr_head(m, DNS_TYPE_CNAME, 6);
        put(m, "\x03mid\xc0\x0e", 6);
        put_name(m, "mid.test");
        dns_rr_head(m, DNS_TYPE_A, 4);
        put(m, "\1\2\3\4", 4);
    }
    dns_head(&seeds[2], 7, 0x8380, 1, 0, "a.test", DNS_TYPE_A);
    for (long i = 0; i < count; i++) {
        uint8_t *buf = space + (i & 1);
        const struct msg *sd = &seeds[i % 3];
        size_t len = mutate(sd->b, sd->len, buf, sizeof space - 1);
        enum dns_status st = slop_dns_parse_reply(buf, len, 7, q, DNS_TYPE_A, &ans);
        uint8_t name[DNS_MAX_WIRE];
        size_t pos = len > 0 ? below(len) : 0;

        if ((int)st < DNS_ANSWER || st > DNS_MALFORMED || ans.count < 0 ||
            ans.count > DNS_MAX_ADDRS || ans.cnames > DNS_MAX_CNAMES ||
            (st == DNS_ANSWER) != (ans.count > 0)) {
            (void)printf("%s: input %ld: status %d, %d addresses, %d CNAMEs\n", NAME, i,
                         (int)st, ans.count, ans.cnames);
            expect(0, "slop_dns_parse_reply returns a defined status and bounded answer");
            break;
        }
        if (slop_dns_read_name(buf, len, &pos, name) == 0 && (pos > len || wire_ok(name) == 0)) {
            expect(0, "slop_dns_read_name stays within the message and the name limit");
            break;
        }
        bad_dns += st == DNS_MALFORMED;
        checks++;
    }
    (void)printf("%s: fuzz: %ld DNS replies (%ld malformed)\n", NAME, count, bad_dns);
}

/* ------------------------------------------------------- lookup / connect */

static int parse_number(const char *text, long max, long *value)
{
    long v = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        if (*text < '0' || *text > '9')
            return -1;
        v = v * 10 + (*text - '0');
        if (v > max)
            return -1;
    }
    *value = v;
    return 0;
}

/* Options shared by lookup and connect; returns the index of the first operand or -1. */
static int parse_options(int argc, char **argv, int allow_family, int *family,
                         long *timeout, struct slop_resolve_config *config)
{
    int i;
    long v;

    for (i = 2; i < argc && argv[i][0] == '-' && argv[i][1] != '\0'; i++) {
        if (allow_family && strcmp(argv[i], "-4") == 0 && *family == AF_UNSPEC)
            *family = AF_INET;
        else if (allow_family && strcmp(argv[i], "-6") == 0 && *family == AF_UNSPEC)
            *family = AF_INET6;
        else if (i + 1 < argc && strcmp(argv[i], "-c") == 0)
            config->resolv_path = argv[++i];
        else if (i + 1 < argc && strcmp(argv[i], "-H") == 0)
            config->hosts_path = argv[++i];
        else if (i + 1 < argc && strcmp(argv[i], "-p") == 0 &&
                 parse_number(argv[i + 1], 65535, &v) == 0 && v > 0) {
            config->port = (unsigned int)v;
            i++;
        } else if (allow_family && i + 1 < argc && strcmp(argv[i], "-t") == 0 &&
                   parse_number(argv[i + 1], 600000, &v) == 0) {
            *timeout = v;
            i++;
        } else
            return -1;
    }
    return i;
}

static int cmd_lookup(int argc, char **argv)
{
    static struct slop_resolve_buffer buffer;
    struct slop_resolve_config config = { NULL, NULL, 0 };
    struct slop_addr addrs[16];
    struct slop_resolve_result res;
    enum slop_resolve_status st;
    char text[INET6_ADDRSTRLEN];
    int family = AF_UNSPEC;
    long timeout = 0;
    int i = parse_options(argc, argv, 1, &family, &timeout, &config);

    if (i < 0 || i != argc - 1) {
        (void)fprintf(stderr, "usage: %s lookup [-4|-6] [-c RESOLV] [-H HOSTS] [-p PORT] "
                      "[-t MS] NAME\n", NAME);
        return 2;
    }
    st = slop_resolve(&config, argv[i], family, (int)timeout, addrs, 16, &res, &buffer);
    if (st != SLOP_RESOLVE_FOUND) {
        if (st == SLOP_RESOLVE_LOCAL_ERROR)
            (void)fprintf(stderr, "%s: %s: %s: %s\n", NAME, argv[i], slop_resolve_text(st),
                          strerror(res.error));
        else
            (void)fprintf(stderr, "%s: %s: %s\n", NAME, argv[i], slop_resolve_text(st));
        return st == SLOP_RESOLVE_BAD_NAME ? 2 : 1;
    }
    if (res.canonical[0] != '\0')
        (void)printf("%s cname %s\n", argv[i], res.canonical);
    for (size_t k = 0; k < res.count; k++)
        (void)printf("%s %s %s\n", argv[i], addrs[k].family == AF_INET ? "inet" : "inet6",
                     inet_ntop(addrs[k].family, addrs[k].bytes, text, sizeof text));
    return fflush(stdout) == 0 ? 0 : 1;
}

static int cmd_connect(int argc, char **argv)
{
    static struct slop_resolve_buffer buffer;
    struct slop_resolve_config config = { NULL, NULL, 0 };
    enum slop_resolve_status st;
    char data[512];
    size_t total = 0;
    int family = AF_UNSPEC;
    long timeout = 0;
    long port;
    long ms;
    int flags;
    int fd_flags;
    int fd;
    int i = parse_options(argc, argv, 0, &family, &timeout, &config);

    if (i < 0 || i != argc - 3 || parse_number(argv[i + 1], 65535, &port) < 0 ||
        parse_number(argv[i + 2], 600000, &ms) < 0) {
        (void)fprintf(stderr, "usage: %s connect [-c RESOLV] [-H HOSTS] [-p PORT] HOST "
                      "TCP_PORT MS\n", NAME);
        return 2;
    }
    fd = slop_tcp_connect(&config, argv[i], (unsigned int)port, (int)ms, &st, &buffer);
    if (fd < 0) {
        (void)fprintf(stderr, "%s: connect %s: %s (resolve: %s)\n", NAME, argv[i],
                      strerror(-fd), slop_resolve_text(st));
        return 1;
    }
    flags = fcntl(fd, F_GETFL);
    fd_flags = fcntl(fd, F_GETFD);
    (void)printf("connected%s%s\n", flags >= 0 && !(flags & O_NONBLOCK) ? " blocking" : "",
                 fd_flags >= 0 && (fd_flags & FD_CLOEXEC) ? " cloexec" : "");
    while (total < 4096) {
        ssize_t n = read(fd, data, sizeof data < 4096 - total ? sizeof data : 4096 - total);

        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        (void)fwrite(data, 1, (size_t)n, stdout);
        total += (size_t)n;
    }
    (void)close(fd);
    return fflush(stdout) == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "unit") == 0) {
        test_dns_names();
        test_dns_query();
        test_dns_replies();
        test_api();
    } else if (argc == 3 && strcmp(argv[1], "fuzz") == 0) {
        long count;

        if (parse_number(argv[2], 10000000, &count) < 0 || count < 1) {
            (void)fprintf(stderr, "usage: %s unit | fuzz COUNT\n", argv[0]);
            return 2;
        }
        fuzz(count);
    } else if (argc >= 2 && strcmp(argv[1], "lookup") == 0) {
        return cmd_lookup(argc, argv);
    } else if (argc >= 2 && strcmp(argv[1], "connect") == 0) {
        return cmd_connect(argc, argv);
    } else {
        (void)fprintf(stderr, "usage: %s unit | fuzz COUNT | lookup ... | connect ...\n",
                      argv[0]);
        return 2;
    }
    if (failures != 0) {
        (void)printf("%s: FAIL (%d of %d checks)\n", NAME, failures, checks);
        return 1;
    }
    (void)printf("%s: PASS (%d checks)\n", NAME, checks);
    return 0;
}
