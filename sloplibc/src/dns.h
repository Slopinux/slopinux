#ifndef SLOP_DNS_H
#define SLOP_DNS_H

/*
 * DNS messages (RFC 1035 §4, RFC 3596 for AAAA; Stage 9 #4), internal to sloplibc's
 * resolver (slopresolv.h) and its tests. Building queries and
 * parsing replies are pure functions over byte buffers, so they are tested and fuzzed
 * without a network (D-069). Replies are untrusted: every read goes through a cursor,
 * compression pointers must point strictly backwards and a name is at most 255 bytes,
 * so reading a name always ends; CNAME chains are at most DNS_MAX_CNAMES long.
 */

#include <stddef.h>
#include <stdint.h>

#include <slopresolv.h>

#define DNS_TYPE_A     1
#define DNS_TYPE_CNAME 5
#define DNS_TYPE_AAAA  28
#define DNS_CLASS_IN   1

#define DNS_HEADER     12
#define DNS_MAX_WIRE   255  /* a name in wire form, with the root label */
#define DNS_MAX_TEXT   254  /* a name in text form without the final dot, plus NUL */
#define DNS_MAX_UDP    512  /* RFC 1035 §4.2.1; no EDNS */
#define DNS_MAX_ADDRS  8
#define DNS_MAX_CNAMES 8

enum dns_status {
    DNS_ANSWER,     /* at least one address */
    DNS_NODATA,     /* the name exists but has no address of this type */
    DNS_NXDOMAIN,   /* the name does not exist (RCODE 3) */
    DNS_SERVFAIL,   /* RCODE 2 */
    DNS_REFUSED,    /* any other error RCODE */
    DNS_TRUNCATED,  /* TC set: ask again over TCP */
    DNS_MISMATCH,   /* not the reply to this query (ID, QR or question): ignore it */
    DNS_MALFORMED,  /* the reply breaks the format or its limits */
};

struct dns_answer {
    int count;
    struct slop_addr addr[DNS_MAX_ADDRS];
    int cnames;                   /* CNAME records followed */
    uint8_t canon[DNS_MAX_WIRE];  /* the name the addresses belong to, wire form */
};

/*
 * Text name ("example.org" or "example.org.") to wire form. Labels are 1-63 bytes of
 * letters, digits, '-' and '_'. Returns the wire length or -1.
 */
int slop_dns_encode_name(const char *text, uint8_t *out, size_t size);
/* Wire name to text without the final dot ("." for the root); -1 if it does not fit. */
int slop_dns_name_text(const uint8_t *wire, char *out, size_t size);
/* Case-insensitive comparison of two wire names (RFC 4343). */
int slop_dns_name_equal(const uint8_t *a, const uint8_t *b);

/* A recursive query for qname/qtype/IN. Returns its length or 0 if size is too small. */
size_t slop_dns_build_query(uint8_t *buf, size_t size, uint16_t id, const uint8_t *qname,
                       uint16_t qtype);

/*
 * Read a possibly compressed name at *pos of msg into out (wire form, at least
 * DNS_MAX_WIRE bytes) and move *pos past it. 0 or -1 for a malformed name.
 */
int slop_dns_read_name(const uint8_t *msg, size_t len, size_t *pos, uint8_t *out);

/*
 * Check that msg answers the query (id, qname, qtype) and collect its addresses.
 * answer->count is above 0 exactly when the result is DNS_ANSWER.
 */
enum dns_status slop_dns_parse_reply(const uint8_t *msg, size_t len, uint16_t id,
                                const uint8_t *qname, uint16_t qtype,
                                struct dns_answer *answer);

#endif
