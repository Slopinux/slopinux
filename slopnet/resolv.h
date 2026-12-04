#ifndef SLOPNET_RESOLV_H
#define SLOPNET_RESOLV_H

/*
 * Name resolution (Stage 9 #4): /etc/hosts first, then DNS through the nameservers of
 * /etc/resolv.conf. No search domains, no caching, no EDNS, no DNSSEC.
 */

#include "dns.h"
#include "slopnet.h"

#define RESOLV_CONF_PATH "/etc/resolv.conf"
#define HOSTS_PATH "/etc/hosts"
#define RESOLV_MAX_NS 3

struct resolver {
    int count;
    struct net_addr ns[RESOLV_MAX_NS];
    unsigned int port;      /* 53, or another for tests */
    int timeout_ms;         /* per query: `options timeout:N` (1-30 s), default 5 s */
    int attempts;           /* rounds over all servers: `options attempts:N` (1-5), 2 */
};

enum lookup_status {
    LOOKUP_FOUND,
    LOOKUP_NODATA,       /* the name has no address of the asked family */
    LOOKUP_NXDOMAIN,
    LOOKUP_SERVFAIL,     /* every server that answered reported a failure */
    LOOKUP_NO_REPLY,     /* no server answered in time */
    LOOKUP_BAD_REPLY,    /* only malformed replies */
    LOOKUP_NO_SERVERS,
    LOOKUP_ERROR,        /* a local error (socket, randomness) */
};

/* Read resolv.conf. A missing file gives no servers. 0 or a negative errno. */
int resolver_load(struct resolver *r, const char *path);

/*
 * Addresses for name in a hosts file, of family (AF_INET, AF_INET6 or AF_UNSPEC for
 * both), in file order. Returns the number found (at most max), 0 if none or the file
 * is missing, or a negative errno.
 */
int hosts_find(const char *path, const char *name, int family, struct net_addr *out,
               int max);

/* Ask the nameservers for qname/qtype. */
enum lookup_status resolve_dns(const struct resolver *r, const uint8_t *qname,
                               uint16_t qtype, struct dns_answer *answer);

const char *lookup_status_text(enum lookup_status status);

#endif
