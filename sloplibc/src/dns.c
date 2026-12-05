/* DNS query building and reply parsing (RFC 1035 §3-4, RFC 3596; D-068). */

#include <string.h>
#include <sys/socket.h>

#include <slopcursor.h>
#include "dns.h"

#define FLAG_QR 0x8000
#define FLAG_TC 0x0200
#define FLAG_RD 0x0100
#define OPCODE(flags) (((flags) >> 11) & 0x0f)
#define RCODE(flags) ((flags) & 0x000f)

static int label_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

int slop_dns_encode_name(const char *text, uint8_t *out, size_t size)
{
    size_t pos = 0;
    const char *p = text;

    if (*p == '\0' || size < 1)
        return -1;
    if (strcmp(p, ".") == 0) {
        out[0] = 0;
        return 1;
    }
    while (*p != '\0') {
        size_t n = 0;

        while (p[n] != '\0' && p[n] != '.') {
            if (!label_char(p[n]))
                return -1;
            n++;
        }
        if (n == 0 || n > 63)
            return -1;
        if (pos + 1 + n + 1 > size || pos + 1 + n + 1 > DNS_MAX_WIRE)
            return -1;
        out[pos++] = (uint8_t)n;
        memcpy(out + pos, p, n);
        pos += n;
        p += n;
        if (*p == '.')
            p++;
    }
    out[pos++] = 0;
    return (int)pos;
}

int slop_dns_name_text(const uint8_t *wire, char *out, size_t size)
{
    size_t in = 0;
    size_t len = 0;

    if (size < 2)
        return -1;
    if (wire[0] == 0) {
        out[0] = '.';
        out[1] = '\0';
        return 0;
    }
    while (wire[in] != 0) {
        uint8_t n = wire[in++];

        if (len != 0) {
            if (len + 1 >= size)
                return -1;
            out[len++] = '.';
        }
        for (uint8_t i = 0; i < n; i++, in++) {
            char c = (char)wire[in];

            if (len + 1 >= size)
                return -1;
            /* A name from the network is shown, never interpreted. */
            out[len++] = (c > ' ' && c < 127 && c != '.') ? c : '?';
        }
    }
    out[len] = '\0';
    return 0;
}

static uint8_t lower(uint8_t c)
{
    return (c >= 'A' && c <= 'Z') ? (uint8_t)(c + 32) : c;
}

int slop_dns_name_equal(const uint8_t *a, const uint8_t *b)
{
    size_t i = 0;

    for (;;) {
        uint8_t n = a[i];

        if (n != b[i])
            return 0;
        if (n == 0)
            return 1;
        i++;
        for (uint8_t k = 0; k < n; k++, i++) {
            if (lower(a[i]) != lower(b[i]))
                return 0;
        }
    }
}

static size_t wire_len(const uint8_t *name)
{
    size_t i = 0;

    while (name[i] != 0)
        i += (size_t)name[i] + 1;
    return i + 1;
}

size_t slop_dns_build_query(uint8_t *buf, size_t size, uint16_t id, const uint8_t *qname,
                       uint16_t qtype)
{
    size_t qlen = wire_len(qname);
    size_t len = DNS_HEADER + qlen + 4;

    if (size < len)
        return 0;
    memset(buf, 0, DNS_HEADER);
    buf[0] = (uint8_t)(id >> 8);
    buf[1] = (uint8_t)id;
    buf[2] = (uint8_t)(FLAG_RD >> 8);
    buf[5] = 1; /* QDCOUNT */
    memcpy(buf + DNS_HEADER, qname, qlen);
    buf[DNS_HEADER + qlen] = (uint8_t)(qtype >> 8);
    buf[DNS_HEADER + qlen + 1] = (uint8_t)qtype;
    buf[DNS_HEADER + qlen + 2] = 0;
    buf[DNS_HEADER + qlen + 3] = DNS_CLASS_IN;
    return len;
}

int slop_dns_read_name(const uint8_t *msg, size_t len, size_t *pos, uint8_t *out)
{
    struct slop_cursor c;
    size_t out_len = 0;
    size_t end = 0;      /* where the caller continues: after the first pointer */
    int jumped = 0;

    slop_cur_init(&c, msg, len);
    slop_cur_seek(&c, *pos);
    for (;;) {
        size_t here = c.pos;
        uint8_t n = slop_cur_u8(&c);

        if (c.failed)
            return -1;
        if ((n & 0xc0) == 0xc0) {
            size_t target = ((size_t)(n & 0x3f) << 8) | slop_cur_u8(&c);

            if (c.failed)
                return -1;
            /* Pointers must go strictly backwards: a loop is impossible. */
            if (target >= here)
                return -1;
            if (!jumped)
                end = c.pos;
            jumped = 1;
            slop_cur_seek(&c, target);
            continue;
        }
        if ((n & 0xc0) != 0)
            return -1; /* the 0x40 and 0x80 label types are not used (RFC 6891) */
        if (out_len + 1 + n > DNS_MAX_WIRE)
            return -1;
        out[out_len++] = n;
        if (n == 0)
            break;
        slop_cur_bytes(&c, out + out_len, n);
        if (c.failed)
            return -1;
        out_len += n;
    }
    *pos = jumped ? end : c.pos;
    return 0;
}

struct record {
    uint8_t owner[DNS_MAX_WIRE];
    uint16_t type;
    uint16_t class;
    size_t rdata;     /* offset of RDATA in the message */
    uint16_t rdlen;
};

/* Read one resource record at *pos. 0 or -1. */
static int read_record(const uint8_t *msg, size_t len, size_t *pos, struct record *rr)
{
    struct slop_cursor c;

    if (slop_dns_read_name(msg, len, pos, rr->owner) < 0)
        return -1;
    slop_cur_init(&c, msg, len);
    slop_cur_seek(&c, *pos);
    rr->type = slop_cur_be16(&c);
    rr->class = slop_cur_be16(&c);
    (void)slop_cur_be32(&c); /* TTL: nothing is cached */
    rr->rdlen = slop_cur_be16(&c);
    rr->rdata = c.pos;
    slop_cur_skip(&c, rr->rdlen);
    if (c.failed)
        return -1;
    *pos = c.pos;
    return 0;
}

/*
 * One pass over the answer section for the name `want`: collect its addresses of
 * qtype, or the CNAME target into `next`. Returns 0, 1 if a CNAME was found, -1 if
 * the section is malformed.
 */
static int scan_answers(const uint8_t *msg, size_t len, size_t start, unsigned int count,
                        const uint8_t *want, uint16_t qtype, struct dns_answer *answer,
                        uint8_t *next)
{
    struct record rr;
    size_t pos = start;
    int found_cname = 0;

    for (unsigned int i = 0; i < count; i++) {
        if (read_record(msg, len, &pos, &rr) < 0)
            return -1;
        if (rr.class != DNS_CLASS_IN || !slop_dns_name_equal(rr.owner, want))
            continue;
        if (rr.type == DNS_TYPE_CNAME) {
            size_t rd = rr.rdata;

            if (found_cname)
                return -1; /* two CNAMEs for one name (RFC 1034 §3.6.2) */
            if (slop_dns_read_name(msg, len, &rd, next) < 0 || rd != rr.rdata + rr.rdlen)
                return -1;
            found_cname = 1;
        } else if (rr.type == qtype && (qtype == DNS_TYPE_A || qtype == DNS_TYPE_AAAA)) {
            size_t want_len = qtype == DNS_TYPE_A ? 4 : 16;
            struct slop_addr *a;

            if (rr.rdlen != want_len)
                return -1;
            if (answer->count == DNS_MAX_ADDRS)
                continue; /* more than we report: the rest are ignored */
            a = &answer->addr[answer->count++];
            memset(a, 0, sizeof *a);
            a->family = qtype == DNS_TYPE_A ? AF_INET : AF_INET6;
            memcpy(a->bytes, msg + rr.rdata, want_len);
        }
    }
    return found_cname;
}

static enum dns_status parse_reply(const uint8_t *msg, size_t len, uint16_t id,
                                   const uint8_t *qname, uint16_t qtype,
                                   struct dns_answer *answer)
{
    uint8_t name[DNS_MAX_WIRE];
    uint8_t next[DNS_MAX_WIRE];
    struct slop_cursor c;
    uint16_t flags;
    unsigned int qdcount;
    unsigned int ancount;
    size_t pos;
    size_t answers;

    memset(answer, 0, sizeof *answer);
    slop_cur_init(&c, msg, len);
    if (slop_cur_be16(&c) != id || c.failed)
        return c.failed ? DNS_MALFORMED : DNS_MISMATCH;
    flags = slop_cur_be16(&c);
    qdcount = slop_cur_be16(&c);
    ancount = slop_cur_be16(&c);
    (void)slop_cur_be16(&c); /* NSCOUNT */
    (void)slop_cur_be16(&c); /* ARCOUNT */
    if (c.failed)
        return DNS_MALFORMED;
    if (!(flags & FLAG_QR) || OPCODE(flags) != 0)
        return DNS_MISMATCH;
    /*
     * A reply repeats the question. Some servers leave it out of an error reply
     * (FORMERR, REFUSED): with the right ID that is the server refusing.
     */
    if (qdcount == 0 && RCODE(flags) != 0)
        return RCODE(flags) == 2 ? DNS_SERVFAIL : DNS_REFUSED;
    if (qdcount != 1)
        return DNS_MALFORMED;
    pos = c.pos;
    if (slop_dns_read_name(msg, len, &pos, name) < 0)
        return DNS_MALFORMED;
    slop_cur_seek(&c, pos);
    if (slop_cur_be16(&c) != qtype || slop_cur_be16(&c) != DNS_CLASS_IN) {
        if (c.failed)
            return DNS_MALFORMED;
        return DNS_MISMATCH;
    }
    if (c.failed)
        return DNS_MALFORMED;
    if (!slop_dns_name_equal(name, qname))
        return DNS_MISMATCH;
    if (flags & FLAG_TC)
        return DNS_TRUNCATED;
    switch (RCODE(flags)) {
    case 0:
        break;
    case 2:
        return DNS_SERVFAIL;
    case 3:
        return DNS_NXDOMAIN;
    default:
        return DNS_REFUSED;
    }
    answers = c.pos;
    memcpy(answer->canon, qname, wire_len(qname));
    for (;;) {
        int ret = scan_answers(msg, len, answers, ancount, answer->canon, qtype, answer,
                               next);

        if (ret < 0)
            return DNS_MALFORMED;
        if (answer->count > 0)
            return DNS_ANSWER;
        if (ret == 0)
            return DNS_NODATA;
        if (answer->cnames == DNS_MAX_CNAMES)
            return DNS_MALFORMED; /* a CNAME loop or an over-long chain */
        answer->cnames++;
        memcpy(answer->canon, next, wire_len(next));
    }
}

enum dns_status slop_dns_parse_reply(const uint8_t *msg, size_t len, uint16_t id,
                                const uint8_t *qname, uint16_t qtype,
                                struct dns_answer *answer)
{
    enum dns_status st = parse_reply(msg, len, id, qname, qtype, answer);

    /* Addresses seen before a reply turned out bad are never handed out. */
    if (st != DNS_ANSWER)
        answer->count = 0;
    return st;
}
