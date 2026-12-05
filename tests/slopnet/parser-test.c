/*
 * slopnet parser and DHCP state-machine tests (Stage 9 criteria 3 and 7; D-068).
 * Built with UBSan traps, so undefined behaviour stops the program.
 *
 *   slopnet-parser-test unit        hand-made inputs and DHCP lease scenarios
 *   slopnet-parser-test fuzz N      N generated inputs for each parser
 *
 * The fuzz mode is deterministic (fixed seed): each input is a valid message with
 * bytes flipped, cut, extended, or overwritten with compression pointers and length
 * fields, or plain random bytes; every other input is parsed from an odd address.
 * Prints one FAIL line per failed check and a summary; exit 0 only if all passed.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "dhcp.h"
#include "dns.h"
#include "netlink.h"

#define NAME "slopnet-parser-test"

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
    int n = dns_encode_name(text, w, sizeof w);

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

    (void)dns_encode_name("a.test", q, sizeof q);
    return dns_parse_reply(m->b, m->len, (uint16_t)id, q, DNS_TYPE_A, ans);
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
        expect(dns_encode_name(good[i], w, sizeof w) > 0, good[i]);
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        expect(dns_encode_name(bad[i], w, sizeof w) < 0, "an invalid name is rejected");
    /* 63 labels of 3 bytes: 252 + root = 253 bytes of wire form fits; 64 do not. */
    memset(long_name, 0, sizeof long_name);
    for (int i = 0; i < 63; i++)
        memcpy(long_name + i * 4, "abc.", 4);
    long_name[63 * 4 - 1] = '\0';
    expect(dns_encode_name(long_name, w, sizeof w) == 253, "a 253-byte wire name fits");
    long_name[63 * 4 - 1] = '.';
    memcpy(long_name + 63 * 4, "abcd", 5);
    expect(dns_encode_name(long_name, w, sizeof w) < 0, "a name over 255 bytes is rejected");
    expect(dns_encode_name("a.test", w, 5) < 0, "encoding into a short buffer fails");
    (void)dns_encode_name("Ab.Test", w, sizeof w);
    expect(dns_name_text(w, text, sizeof text) == 0 && strcmp(text, "Ab.Test") == 0,
           "wire name back to text");
    {
        const uint8_t odd[] = { 3, 'a', 0x07, '.', 0 };

        expect(dns_name_text(odd, text, sizeof text) == 0 && strcmp(text, "a??") == 0,
               "control bytes and dots inside a label print as '?'");
    }
    expect(dns_name_text(w, text, 4) < 0, "name text into a short buffer fails");
    {
        uint8_t x[DNS_MAX_WIRE];

        (void)dns_encode_name("ac.TEST", x, sizeof x);
        expect(dns_name_equal(w, x) == 0, "different names differ");
        (void)dns_encode_name("ab.TEST", x, sizeof x);
        (void)dns_encode_name("ab.test", w, sizeof w);
        expect(dns_name_equal(w, x) == 1, "names compare without case");
    }
}

static void test_dns_query(void)
{
    uint8_t q[DNS_MAX_WIRE];
    uint8_t buf[DNS_MAX_UDP];
    size_t len;

    (void)dns_encode_name("a.test", q, sizeof q);
    len = dns_build_query(buf, sizeof buf, 0xbeef, q, DNS_TYPE_AAAA);
    expect(len == 12 + 8 + 4, "query length");
    expect(buf[0] == 0xbe && buf[1] == 0xef && buf[2] == 0x01 && buf[3] == 0 &&
           buf[5] == 1 && buf[7] == 0, "query header: ID, RD, one question");
    expect(buf[len - 3] == DNS_TYPE_AAAA && buf[len - 1] == DNS_CLASS_IN, "query type, class");
    expect(dns_build_query(buf, 20, 1, q, DNS_TYPE_A) == 0, "a short query buffer fails");
}

static void test_dns_replies(void)
{
    static struct msg m;
    static struct dns_answer ans;
    uint8_t q[DNS_MAX_WIRE];

    (void)dns_encode_name("a.test", q, sizeof q);
    a_reply(&m, 7, 2);
    expect(parse_a(&m, 7, &ans) == DNS_ANSWER && ans.count == 2 && ans.cnames == 0 &&
           ans.addr[1].bytes[3] == 2, "a reply with two A records");
    for (size_t cut = 0; cut < m.len; cut++) {
        enum dns_status st = dns_parse_reply(m.b, cut, 7, q, DNS_TYPE_A, &ans);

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
            expect(dns_read_name(m.b, m.len, &pos, out) < 0,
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
            n = dns_encode_name(target, w, sizeof w);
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

/* -------------------------------------------------------------- netlink */

struct nl_count {
    int messages;
    int attrs;
    int bad_attrs;
};

static int count_cb(const struct nlmsg *msg, void *ctx)
{
    struct nl_count *n = ctx;
    struct cursor body = msg->body;
    struct ifinfomsg info;
    struct nlattr attr;
    int ret;

    n->messages++;
    cur_bytes(&body, &info, sizeof info);
    if (body.failed)
        return -EBADMSG;
    while ((ret = nl_attr_next(&body, &attr)) == 1)
        n->attrs++;
    if (ret < 0) {
        n->bad_attrs++;
        return -EBADMSG;
    }
    return 0;
}

static void nl_put_hdr(struct msg *m, uint32_t len, uint16_t type, uint16_t flags,
                       uint32_t seq, uint32_t pid)
{
    put(m, &len, 4);
    put(m, &type, 2);
    put(m, &flags, 2);
    put(m, &seq, 4);
    put(m, &pid, 4);
}

static void nl_put_attr(struct msg *m, uint16_t len, uint16_t type, const void *v, size_t n)
{
    static const uint8_t zero[4];

    put(m, &len, 2);
    put(m, &type, 2);
    put(m, v, n);
    put(m, zero, ((n + 3) & ~(size_t)3) - n);
}

/* Two RTM_NEWLINK messages with attributes, then NLMSG_DONE. */
static void nl_dump(struct msg *m)
{
    struct ifinfomsg info;

    m->len = 0;
    memset(&info, 0, sizeof info);
    for (int i = 0; i < 2; i++) {
        size_t start = m->len;
        uint32_t len;

        nl_put_hdr(m, 0, RTM_NEWLINK, NLM_F_MULTI, 9, 1234);
        info.ifi_index = i + 1;
        put(m, &info, sizeof info);
        nl_put_attr(m, 7, IFLA_IFNAME, i ? "eth" : "lo\0", 3);
        nl_put_attr(m, 8, IFLA_MTU, "\xdc\x05\0\0", 4);
        len = (uint32_t)(m->len - start);
        memcpy(m->b + start, &len, 4);
    }
    nl_put_hdr(m, 20, NLMSG_DONE, NLM_F_MULTI, 9, 1234);
    put(m, "\0\0\0\0", 4);
}

static void test_netlink(void)
{
    static struct msg m;
    struct nl_count n;
    int32_t err;
    uint16_t bad_len;

    nl_dump(&m);
    memset(&n, 0, sizeof n);
    expect(nl_parse(m.b, m.len, 9, 1234, count_cb, &n) == 1 && n.messages == 2 &&
           n.attrs == 4, "a dump of two links ends with DONE");
    memset(&n, 0, sizeof n);
    expect(nl_parse(m.b, m.len, 8, 1234, count_cb, &n) == 0 && n.messages == 0,
           "messages of another sequence number are ignored");
    for (size_t cut = 1; cut < m.len; cut++) {
        int ret;

        memset(&n, 0, sizeof n);
        ret = nl_parse(m.b, cut, 9, 1234, count_cb, &n);
        if (ret == 1 || (ret != 0 && ret != -EBADMSG)) {
            expect(0, "a truncated dump never completes");
            break;
        }
    }
    memcpy(&bad_len, "\x03\x00", 2);  /* an attribute length under 4 */
    memcpy(m.b + 32, &bad_len, 2);
    memset(&n, 0, sizeof n);
    expect(nl_parse(m.b, m.len, 9, 1234, count_cb, &n) == -EBADMSG && n.bad_attrs == 1,
           "an attribute shorter than its header is malformed");
    nl_dump(&m);
    memcpy(&bad_len, "\xff\x00", 2);  /* an attribute running past its message */
    memcpy(m.b + 32, &bad_len, 2);
    memset(&n, 0, sizeof n);
    expect(nl_parse(m.b, m.len, 9, 1234, count_cb, &n) == -EBADMSG,
           "an attribute longer than its message is malformed");
    nl_dump(&m);
    m.b[0] = 15;
    expect(nl_parse(m.b, m.len, 9, 1234, count_cb, &n) == -EBADMSG,
           "a message length under the header size is malformed");
    nl_dump(&m);
    m.b[1] = 0x10;
    expect(nl_parse(m.b, m.len, 9, 1234, count_cb, &n) == -EBADMSG,
           "a message length past the datagram is malformed");

    m.len = 0;
    nl_put_hdr(&m, 36, NLMSG_ERROR, 0, 9, 1234);
    err = -EPERM;
    put(&m, &err, 4);
    put(&m, m.b, 16);
    expect(nl_parse(m.b, m.len, 9, 1234, NULL, NULL) == -EPERM, "NLMSG_ERROR gives its errno");
    err = 0;
    memcpy(m.b + 16, &err, 4);
    expect(nl_parse(m.b, m.len, 9, 1234, NULL, NULL) == 1, "error 0 is an acknowledgement");
    err = 5;
    memcpy(m.b + 16, &err, 4);
    expect(nl_parse(m.b, m.len, 9, 1234, NULL, NULL) == -EBADMSG, "a positive error is malformed");
    err = -5000;
    memcpy(m.b + 16, &err, 4);
    expect(nl_parse(m.b, m.len, 9, 1234, NULL, NULL) == -EBADMSG,
           "an error below -4095 is malformed");
    m.len = 0;
    nl_put_hdr(&m, 16, NLMSG_ERROR, 0, 9, 1234);
    expect(nl_parse(m.b, m.len, 9, 1234, NULL, NULL) == -EBADMSG,
           "NLMSG_ERROR without its code is malformed");
    m.len = 0;
    nl_put_hdr(&m, 16, 7, 0, 9, 1234);
    expect(nl_parse(m.b, m.len, 9, 1234, NULL, NULL) == -EBADMSG,
           "a reserved control type is malformed");
    expect(nl_parse(m.b, 0, 9, 1234, NULL, NULL) == 0, "an empty datagram asks for more");
}

/* ----------------------------------------------------------------- DHCP */

static const uint8_t mac[6] = { 0x52, 0x54, 0, 0x12, 0x34, 0x56 };
static const uint8_t srv_a[4] = { 10, 0, 2, 2 };
static const uint8_t srv_b[4] = { 10, 0, 2, 3 };
static const uint8_t ip15[4] = { 10, 0, 2, 15 };
static const uint8_t ip16[4] = { 10, 0, 2, 16 };

struct server_reply {
    uint8_t type;
    const uint8_t *yiaddr;
    const uint8_t *server;
    uint32_t lease;
    uint32_t t1;
    uint32_t t2;
    int mask_prefix;   /* 0: no option 1 */
};

static void opt(struct msg *m, uint8_t code, const void *v, uint8_t n)
{
    put(m, &code, 1);
    put(m, &n, 1);
    put(m, v, n);
}

static void opt32(struct msg *m, uint8_t code, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };

    opt(m, code, b, 4);
}

static void dhcp_reply(struct msg *m, uint32_t xid, const struct server_reply *r)
{
    static const uint8_t cookie[4] = { 99, 130, 83, 99 };
    static const uint8_t dns[12] = { 10, 0, 2, 3, 9, 9, 9, 9, 1, 1, 1, 1 };

    memset(m->b, 0, DHCP_FIXED);
    m->b[0] = 2;
    m->b[1] = 1;
    m->b[2] = 6;
    m->b[4] = (uint8_t)(xid >> 24);
    m->b[5] = (uint8_t)(xid >> 16);
    m->b[6] = (uint8_t)(xid >> 8);
    m->b[7] = (uint8_t)xid;
    if (r->yiaddr != NULL)
        memcpy(m->b + 16, r->yiaddr, 4);
    memcpy(m->b + 28, mac, 6);
    m->len = DHCP_FIXED;
    put(m, cookie, 4);
    opt(m, 53, &r->type, 1);
    if (r->server != NULL)
        opt(m, 54, r->server, 4);
    if (r->lease != 0)
        opt32(m, 51, r->lease);
    if (r->t1 != 0)
        opt32(m, 58, r->t1);
    if (r->t2 != 0)
        opt32(m, 59, r->t2);
    if (r->mask_prefix > 0)
        opt32(m, 1, 0xffffffffU << (32 - r->mask_prefix));
    opt(m, 3, srv_a, 4);
    opt(m, 6, dns, 12);
    put(m, "\xff", 1);
}

/* Find option `code` in a client message; its length, or -1. */
static int find_opt(const uint8_t *buf, size_t len, uint8_t code, const uint8_t **value)
{
    size_t pos = DHCP_FIXED + 4;

    while (pos + 1 < len && buf[pos] != 255) {
        if (buf[pos] == 0) {
            pos++;
            continue;
        }
        if (buf[pos] == code) {
            *value = buf + pos + 2;
            return buf[pos + 1];
        }
        pos += 2 + (size_t)buf[pos + 1];
    }
    return -1;
}

static int sent_type(const struct dhcp_action *a)
{
    const uint8_t *v;

    if (!a->send || find_opt(a->buf, a->len, 53, &v) != 1)
        return -1;
    return v[0];
}

static void test_dhcp_messages(void)
{
    static struct msg m;
    static struct dhcp_msg d;
    uint8_t buf[DHCP_MAX_LEN];
    const uint8_t *v;
    size_t len;
    struct server_reply r = { DHCPACK, ip15, srv_a, 3600, 0, 0, 24 };

    len = dhcp_build(buf, sizeof buf, DHCPDISCOVER, 0x01020304, mac, 3, NULL, NULL, NULL);
    expect(len == 300 && buf[0] == 1 && buf[1] == 1 && buf[2] == 6 && buf[4] == 1 &&
           buf[7] == 4 && buf[9] == 3 && buf[10] == 0x80 && memcmp(buf + 28, mac, 6) == 0 &&
           buf[236] == 99 && buf[239] == 99, "DISCOVER: fixed fields, broadcast flag, cookie");
    expect(find_opt(buf, len, 53, &v) == 1 && v[0] == DHCPDISCOVER &&
           find_opt(buf, len, 55, &v) == 6 && find_opt(buf, len, 50, &v) < 0,
           "DISCOVER options");
    len = dhcp_build(buf, sizeof buf, DHCPREQUEST, 1, mac, 0, ip15, NULL, NULL);
    expect(buf[10] == 0 && memcmp(buf + 12, ip15, 4) == 0 && find_opt(buf, len, 54, &v) < 0,
           "a renewing REQUEST has ciaddr, no broadcast flag and no server ID");
    expect(dhcp_build(buf, 300, DHCPDISCOVER, 1, mac, 0, NULL, NULL, NULL) == 0,
           "building into a short buffer fails");

    dhcp_reply(&m, 77, &r);
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_OK && d.type == DHCPACK &&
           d.prefix == 24 && d.lease == 3600 && d.have_server && d.have_router && d.ndns == 3 &&
           memcmp(d.yiaddr, ip15, 4) == 0, "a full ACK parses");
    expect(dhcp_parse(m.b, m.len, 78, mac, &d) == DHCP_NOT_OURS, "another xid is not ours");
    m.b[33] ^= 1;
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_NOT_OURS, "another MAC is not ours");
    m.b[33] ^= 1;
    m.b[0] = 1;
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_NOT_OURS, "a BOOTREQUEST is not ours");
    m.b[0] = 2;
    m.b[237] = 0;
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_BAD, "a wrong cookie is bad");
    m.b[237] = 130;
    for (size_t cut = 0; cut < DHCP_MIN_LEN; cut++) {
        if (dhcp_parse(m.b, cut, 77, mac, &d) != DHCP_BAD) {
            expect(0, "a message shorter than 240 bytes is bad");
            break;
        }
    }
    expect(dhcp_parse(m.b, m.len - 1, 77, mac, &d) == DHCP_OK, "a missing END is tolerated");
    expect(dhcp_parse(m.b, m.len - 3, 77, mac, &d) == DHCP_BAD,
           "an option cut by the end of the datagram is bad");

    m.len = DHCP_FIXED + 4;
    opt(&m, 53, "\5", 1);
    opt32(&m, 1, 0xff00ff00U);
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_BAD, "a non-contiguous mask is bad");
    m.len = DHCP_FIXED + 4;
    opt(&m, 53, "\5\5", 2);
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_BAD, "a 2-byte message type is bad");
    m.len = DHCP_FIXED + 4;
    opt(&m, 54, srv_a, 4);
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_BAD, "no message type is bad");
    m.len = DHCP_FIXED + 4;
    opt(&m, 53, "\2", 1);
    opt(&m, 53, "\5", 1);
    opt(&m, 3, "\1\2\3", 3);
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_BAD, "a 3-byte router is bad");
    m.len = DHCP_FIXED + 4;
    opt(&m, 53, "\2", 1);
    opt(&m, 53, "\5", 1);
    put(&m, "\0\0\0", 3);
    opt(&m, 52, "\3", 1);
    put(&m, "\xff", 1);
    expect(dhcp_parse(m.b, m.len, 77, mac, &d) == DHCP_OK && d.type == DHCPOFFER,
           "the first copy of an option counts; pads and overload are skipped");
}

struct sim {
    struct dhcp_client c;
    struct dhcp_action a;
    struct msg m;
    long long now;
};

static void sim_reply(struct sim *s, const struct server_reply *r)
{
    dhcp_reply(&s->m, s->c.xid, r);
    dhcp_receive(&s->c, s->now, s->m.b, s->m.len, &s->a);
}

static void sim_tick(struct sim *s, long long now)
{
    s->now = now;
    dhcp_tick(&s->c, now, &s->a);
}

/* From start to BOUND with lease `lease` from server A at address .15. */
static void sim_bind(struct sim *s, uint32_t lease, uint32_t t1, uint32_t t2)
{
    struct server_reply offer = { DHCPOFFER, ip15, srv_a, lease, t1, t2, 24 };
    struct server_reply ack = { DHCPACK, ip15, srv_a, lease, t1, t2, 24 };

    dhcp_start(&s->c, mac, 0x1234, 0);
    sim_tick(s, 0);
    sim_reply(s, &offer);
    s->now = 100;
    sim_reply(s, &ack);
}

static void test_dhcp_client(void)
{
    static struct sim s;
    struct server_reply bad_offer = { DHCPOFFER, NULL, srv_a, 3600, 0, 0, 24 };
    struct server_reply no_server = { DHCPOFFER, ip15, NULL, 3600, 0, 0, 24 };
    struct server_reply offer_a = { DHCPOFFER, ip15, srv_a, 3600, 0, 0, 24 };
    struct server_reply offer_b = { DHCPOFFER, ip16, srv_b, 3600, 0, 0, 24 };
    struct server_reply ack_a = { DHCPACK, ip15, srv_a, 3600, 0, 0, 24 };
    struct server_reply ack_b = { DHCPACK, ip16, srv_b, 3600, 0, 0, 24 };
    struct server_reply ack_a16 = { DHCPACK, ip16, srv_a, 3600, 0, 0, 24 };
    struct server_reply nak_a = { DHCPNAK, NULL, srv_a, 0, 0, 0, 0 };
    struct server_reply nak_b = { DHCPNAK, NULL, srv_b, 0, 0, 0, 0 };
    const uint8_t *v;
    static const long long discover_at[] = { 0, 4000, 12000, 28000, 60000, 124000, 188000 };

    /* No answer: DISCOVER at 0, then after 4, 8, 16, 32, 64, 64 s. */
    dhcp_start(&s.c, mac, 0x1234, 0);
    for (size_t i = 0; i < sizeof discover_at / sizeof discover_at[0]; i++) {
        sim_tick(&s, discover_at[i] - 1);
        expect(!s.a.send || i == 0, "nothing is sent before the retransmission time");
        sim_tick(&s, discover_at[i]);
        expect(sent_type(&s.a) == DHCPDISCOVER && s.a.broadcast && s.c.state == DHCP_SELECTING,
               "an unanswered DISCOVER is repeated with backoff 4, 8, 16, 32, 64 s");
    }
    expect(s.c.wake_ms == 188000 + 64000, "the backoff stops at 64 s");
    expect(s.a.buf[8] == 0 && s.a.buf[9] == 188, "secs counts from the first DISCOVER");

    /* Offer selection: unusable offers and other transactions are ignored. */
    sim_reply(&s, &bad_offer);
    expect(!s.a.send && s.c.state == DHCP_SELECTING, "an offer of 0.0.0.0 is ignored");
    sim_reply(&s, &no_server);
    expect(!s.a.send && s.c.state == DHCP_SELECTING, "an offer without a server ID is ignored");
    dhcp_reply(&s.m, s.c.xid + 1, &offer_a);
    dhcp_receive(&s.c, s.now, s.m.b, s.m.len, &s.a);
    expect(!s.a.send && s.c.state == DHCP_SELECTING, "an offer for another xid is ignored");
    sim_reply(&s, &ack_a);
    expect(!s.a.send && s.c.state == DHCP_SELECTING, "an ACK while selecting is ignored");
    sim_reply(&s, &offer_a);
    expect(sent_type(&s.a) == DHCPREQUEST && s.a.broadcast && s.c.state == DHCP_REQUESTING &&
           find_opt(s.a.buf, s.a.len, 50, &v) == 4 && memcmp(v, ip15, 4) == 0 &&
           find_opt(s.a.buf, s.a.len, 54, &v) == 4 && memcmp(v, srv_a, 4) == 0,
           "the first usable offer is requested with its address and server ID");
    sim_reply(&s, &offer_b);
    expect(!s.a.send && s.c.state == DHCP_REQUESTING, "a second offer is ignored");
    sim_reply(&s, &ack_b);
    expect(!s.a.apply && s.c.state == DHCP_REQUESTING, "an ACK from another server is ignored");
    sim_reply(&s, &nak_b);
    expect(s.c.state == DHCP_REQUESTING, "a NAK from another server is ignored");
    sim_reply(&s, &ack_a);
    expect(s.a.apply && !s.a.remove && !s.a.send && s.c.state == DHCP_BOUND &&
           memcmp(s.c.lease.addr, ip15, 4) == 0 && s.c.lease.prefix == 24 &&
           s.c.lease.have_router && s.c.lease.ndns == 3,
           "the ACK binds the lease and asks for it to be applied");
    expect(s.c.wake_ms == s.now + 1800 * 1000LL, "T1 defaults to half the lease");
    expect(s.c.lease.t2 == 3150, "T2 defaults to 7/8 of the lease");

    /* NAK while requesting restarts after a pause; no address to remove. */
    dhcp_start(&s.c, mac, 0x1234, 0);
    sim_tick(&s, 0);
    sim_reply(&s, &offer_a);
    sim_reply(&s, &nak_a);
    expect(s.c.state == DHCP_INIT && !s.a.remove && !s.a.send && s.c.wake_ms == 4000,
           "a NAK restarts configuration after 4 s");
    sim_tick(&s, 4000);
    expect(sent_type(&s.a) == DHCPDISCOVER, "after a NAK a new DISCOVER goes out");

    /* An unanswered REQUEST is sent 4 times, then the client starts over. */
    dhcp_start(&s.c, mac, 0x1234, 0);
    sim_tick(&s, 0);
    sim_reply(&s, &offer_a);
    sim_tick(&s, 4000);
    sim_tick(&s, 12000);
    sim_tick(&s, 28000);
    expect(sent_type(&s.a) == DHCPREQUEST && s.c.tries == 4, "REQUEST is repeated 4 times");
    sim_tick(&s, 60000);
    expect(s.c.state == DHCP_INIT && !s.a.send, "then the client returns to INIT");
    sim_tick(&s, 60000);
    expect(sent_type(&s.a) == DHCPDISCOVER, "and discovers again at once");

    /* Renewal at T1 (lease 1000 s, bound at 0.1 s). */
    sim_bind(&s, 1000, 0, 0);
    expect(s.c.state == DHCP_BOUND && s.c.wake_ms == 100 + 500000, "T1 is at 500 s");
    sim_tick(&s, 400000);
    expect(!s.a.send && s.c.state == DHCP_BOUND, "nothing happens before T1");
    sim_tick(&s, 500100);
    expect(sent_type(&s.a) == DHCPREQUEST && !s.a.broadcast && s.c.state == DHCP_RENEWING &&
           memcmp(s.a.buf + 12, ip15, 4) == 0 && find_opt(s.a.buf, s.a.len, 50, &v) < 0 &&
           find_opt(s.a.buf, s.a.len, 54, &v) < 0,
           "at T1 a unicast REQUEST with ciaddr renews the lease");
    expect(s.c.wake_ms == 500100 + (875100 - 500100) / 2, "renewal is repeated halfway to T2");
    sim_reply(&s, &ack_b);
    expect(!s.a.apply && s.c.state == DHCP_RENEWING,
           "while renewing an ACK from another server is ignored");
    s.now = 600000;
    sim_reply(&s, &ack_a);
    expect(s.a.apply && !s.a.remove && s.c.state == DHCP_BOUND &&
           s.c.wake_ms == 600000 + 1800 * 1000LL,
           "the renewal ACK restarts the lease clock with its own times");

    /* No answer while renewing: REBINDING at T2, then expiry removes the address. */
    sim_bind(&s, 1000, 0, 0);
    sim_tick(&s, 500100);
    sim_tick(&s, s.c.wake_ms);
    expect(sent_type(&s.a) == DHCPREQUEST && !s.a.broadcast && s.c.state == DHCP_RENEWING,
           "renewal is repeated");
    while (s.c.state == DHCP_RENEWING && s.c.wake_ms < 875100)
        sim_tick(&s, s.c.wake_ms);
    expect(s.c.wake_ms == 875100, "the last renewal timer ends at T2");
    sim_tick(&s, 875100);
    expect(sent_type(&s.a) == DHCPREQUEST && s.a.broadcast && s.c.state == DHCP_REBINDING &&
           memcmp(s.a.buf + 12, ip15, 4) == 0, "at T2 the client rebinds by broadcast");
    {
        int ticks = 0;

        while (s.c.state == DHCP_REBINDING && ticks++ < 100) {
            long long when = s.c.wake_ms;

            sim_tick(&s, when);
            /* The last wait is cut short by the end of the lease. */
            if (s.c.state == DHCP_REBINDING)
                expect(s.a.send && s.a.broadcast &&
                       (s.c.wake_ms - when >= 60000 || s.c.wake_ms == 1000100),
                       "rebinding requests are at least 60 s apart");
        }
    }
    expect(s.now == 1000100 && s.c.state == DHCP_INIT && s.a.remove &&
           memcmp(s.a.removed.addr, ip15, 4) == 0 && !s.a.apply,
           "at the end of the lease the address is removed");
    sim_tick(&s, s.now);
    expect(sent_type(&s.a) == DHCPDISCOVER, "and discovery starts again");

    /* An ACK from another server while rebinding is accepted. */
    sim_bind(&s, 1000, 0, 0);
    sim_tick(&s, 500100);
    while (s.c.state == DHCP_RENEWING)
        sim_tick(&s, s.c.wake_ms);
    sim_reply(&s, &ack_b);
    expect(s.a.apply && s.a.remove && memcmp(s.a.removed.addr, ip15, 4) == 0 &&
           memcmp(s.c.lease.addr, ip16, 4) == 0 && s.c.state == DHCP_BOUND,
           "rebinding accepts any server; a new address replaces the old one");

    /* A NAK while renewing removes the address. */
    sim_bind(&s, 1000, 0, 0);
    sim_tick(&s, 500100);
    sim_reply(&s, &nak_a);
    expect(s.a.remove && s.c.state == DHCP_INIT && !s.c.have_lease,
           "a NAK while renewing removes the address and restarts");

    /* The server moves the address while renewing. */
    sim_bind(&s, 1000, 0, 0);
    sim_tick(&s, 500100);
    sim_reply(&s, &ack_a16);
    expect(s.a.remove && s.a.apply && memcmp(s.c.lease.addr, ip16, 4) == 0,
           "a renewal with another address replaces it");

    /* Server-supplied T1 and T2, used only when ordered. */
    sim_bind(&s, 1000, 100, 200);
    expect(s.c.lease.t1 == 100 && s.c.lease.t2 == 200 && s.c.wake_ms == 100 + 100000,
           "server T1 and T2 are used");
    sim_bind(&s, 1000, 300, 200);
    expect(s.c.lease.t1 == 500 && s.c.lease.t2 == 875, "T1 after T2 falls back to defaults");
    sim_bind(&s, 1000, 0, 2000);
    expect(s.c.lease.t1 == 500 && s.c.lease.t2 == 875, "T2 after the lease is ignored");

    /* An infinite lease is never renewed. */
    sim_bind(&s, DHCP_INFINITE, 0, 0);
    expect(s.c.state == DHCP_BOUND && s.c.wake_ms == 0x7fffffffffffffffLL,
           "an infinite lease sets no timer");
    sim_tick(&s, 1000000000LL);
    expect(!s.a.send && s.c.state == DHCP_BOUND, "and is never renewed");

    /* A lease without a mask gets the class default; mask 0 and lease 0 are refused. */
    {
        struct server_reply nomask = { DHCPOFFER, ip15, srv_a, 60, 0, 0, 0 };
        struct server_reply nolease = { DHCPOFFER, ip15, srv_a, 0, 0, 0, 24 };
        static const uint8_t mcast[4] = { 224, 0, 0, 1 };
        struct server_reply multicast = { DHCPOFFER, mcast, srv_a, 60, 0, 0, 24 };

        dhcp_start(&s.c, mac, 0x1234, 0);
        sim_tick(&s, 0);
        sim_reply(&s, &nolease);
        expect(s.c.state == DHCP_SELECTING, "an offer without a lease time is ignored");
        sim_reply(&s, &multicast);
        expect(s.c.state == DHCP_SELECTING, "an offer of a multicast address is ignored");
        sim_reply(&s, &nomask);
        expect(s.c.state == DHCP_REQUESTING && s.c.offer.prefix == 8,
               "an offer without a mask uses the class default (10/8)");
    }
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
        for (int k = 1 + (int)below(8); k > 0 && n > 0; k--)
            out[below(n)] ^= (uint8_t)(1 + below(255));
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

static int fuzz_nl_cb(const struct nlmsg *msg, void *ctx)
{
    struct cursor body = msg->body;
    struct nlattr attr;
    uint8_t head[16];
    int ret;

    (void)ctx;
    cur_bytes(&body, head, sizeof head);
    while ((ret = nl_attr_next(&body, &attr)) == 1) {
        uint8_t v[8];

        cur_bytes(&attr.value, v, attr.value.len < sizeof v ? attr.value.len : sizeof v);
    }
    return ret < 0 ? -EBADMSG : 0;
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
    static struct msg seed;
    static struct msg seeds[4];
    static struct dns_answer ans;
    static struct dhcp_msg d;
    static struct sim s;
    uint8_t q[DNS_MAX_WIRE];
    long bad_nl = 0;
    long bad_dns = 0;
    long bad_dhcp = 0;

    (void)dns_encode_name("a.test", q, sizeof q);
    for (long i = 0; i < count; i++) {
        uint8_t *buf = space + (i & 1); /* every other input starts at an odd address */
        size_t cap = sizeof space - 1;
        size_t len;
        int ret;

        nl_dump(&seed);
        len = mutate(seed.b, seed.len, buf, cap < 40000 ? cap : 40000);
        ret = nl_parse(buf, len, 9, 1234, fuzz_nl_cb, NULL);
        if (ret > 1 || ret < -4095) {
            expect(0, "nl_parse returns 1, 0 or a negative errno");
            break;
        }
        bad_nl += ret < 0;
        checks++;
    }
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
        enum dns_status st = dns_parse_reply(buf, len, 7, q, DNS_TYPE_A, &ans);
        uint8_t name[DNS_MAX_WIRE];
        size_t pos = len > 0 ? below(len) : 0;

        if ((int)st < DNS_ANSWER || st > DNS_MALFORMED || ans.count < 0 ||
            ans.count > DNS_MAX_ADDRS || ans.cnames > DNS_MAX_CNAMES ||
            (st == DNS_ANSWER) != (ans.count > 0)) {
            (void)printf("%s: input %ld: status %d, %d addresses, %d CNAMEs\n", NAME, i,
                         (int)st, ans.count, ans.cnames);
            expect(0, "dns_parse_reply returns a defined status and bounded answer");
            break;
        }
        if (dns_read_name(buf, len, &pos, name) == 0 && (pos > len || wire_ok(name) == 0)) {
            expect(0, "dns_read_name stays within the message and the name limit");
            break;
        }
        bad_dns += st == DNS_MALFORMED;
        checks++;
    }
    {
        struct server_reply r = { DHCPACK, ip15, srv_a, 3600, 1000, 2000, 24 };

        dhcp_reply(&seed, 0x1234, &r);
    }
    for (long i = 0; i < count; i++) {
        uint8_t *buf = space + (i & 1);
        size_t len = mutate(seed.b, seed.len, buf, 2048);
        enum dhcp_parse_result pr = dhcp_parse(buf, len, 0x1234, mac, &d);

        if ((int)pr < DHCP_OK || pr > DHCP_BAD || d.ndns > DHCP_MAX_DNS || d.prefix > 32) {
            expect(0, "dhcp_parse returns a defined result with bounded fields");
            break;
        }
        bad_dhcp += pr == DHCP_BAD;
        checks++;
        /* Feed the same bytes to the client in each state that reads messages. */
        sim_bind(&s, 1000, 0, 0);
        dhcp_receive(&s.c, s.now, buf, len, &s.a);
        dhcp_start(&s.c, mac, 0x1234, 0);
        sim_tick(&s, 0);
        dhcp_receive(&s.c, 1, buf, len, &s.a);
        if (s.c.state == DHCP_REQUESTING)
            dhcp_receive(&s.c, 2, buf, len, &s.a);
        if (s.c.have_lease && (s.c.lease.prefix < 1 || s.c.lease.prefix > 32)) {
            expect(0, "a lease from fuzzed input has a valid prefix");
            break;
        }
    }
    (void)printf("%s: fuzz: %ld inputs per parser (netlink %ld rejected, DNS %ld malformed, "
                 "DHCP %ld bad)\n", NAME, count, bad_nl, bad_dns, bad_dhcp);
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "unit") == 0) {
        test_dns_names();
        test_dns_query();
        test_dns_replies();
        test_netlink();
        test_dhcp_messages();
        test_dhcp_client();
    } else if (argc == 3 && strcmp(argv[1], "fuzz") == 0) {
        long count = 0;
        const char *d = argv[2];

        for (; *d >= '0' && *d <= '9' && count <= 10000000; d++)
            count = count * 10 + (*d - '0');
        if (*d != '\0' || d == argv[2] || count < 1 || count > 10000000) {
            (void)fprintf(stderr, "usage: %s unit | fuzz COUNT\n", argv[0]);
            return 2;
        }
        fuzz(count);
    } else {
        (void)fprintf(stderr, "usage: %s unit | fuzz COUNT\n", argv[0]);
        return 2;
    }
    if (failures != 0) {
        (void)printf("%s: FAIL (%d of %d checks)\n", NAME, failures, checks);
        return 1;
    }
    (void)printf("%s: PASS (%d checks)\n", NAME, checks);
    return 0;
}
