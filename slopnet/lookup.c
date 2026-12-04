/*
 * slopnet lookup and the name resolution used by every command (Stage 9 #4).
 *
 *   slopnet lookup [-4|-6] [-c RESOLV_CONF] [-H HOSTS] [-p PORT] NAME
 *
 * A numeric NAME is printed as it is. Otherwise the hosts file is searched first;
 * if it has any address for NAME, DNS is not asked. Output, one line per address (in
 * hosts-file order, or IPv4 before IPv6 from DNS), after a `NAME cname CANONICAL`
 * line when DNS followed a CNAME:
 *   NAME inet ADDR
 *   NAME inet6 ADDR
 * Exit 0 if an address was found, 1 if not (the reason goes to stderr), 2 on usage
 * errors including a NAME that is not a valid host name.
 */

#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "resolv.h"
#include "slopnet.h"

#define LOOKUP_USAGE "lookup [-4|-6] [-c RESOLV_CONF] [-H HOSTS] [-p PORT] NAME"
#define LOOKUP_MAX (2 * DNS_MAX_ADDRS)

struct lookup_result {
    int count;
    struct net_addr addr[LOOKUP_MAX];
    char canon[DNS_MAX_TEXT];   /* "" unless DNS followed a CNAME */
    enum lookup_status status;  /* why nothing was found */
};

struct lookup_files {
    const char *resolv;
    const char *hosts;
    unsigned int port;
};

static void add_answer(struct lookup_result *res, const struct dns_answer *ans)
{
    for (int i = 0; i < ans->count && res->count < LOOKUP_MAX; i++)
        res->addr[res->count++] = ans->addr[i];
    if (ans->cnames > 0 && res->canon[0] == '\0')
        (void)dns_name_text(ans->canon, res->canon, sizeof res->canon);
}

/* 0 with res filled, -1 if name is not a valid host name, -2 for a local error. */
static int lookup(const struct lookup_files *f, const char *name, int family,
                  struct lookup_result *res)
{
    static struct dns_answer ans;
    uint8_t qname[DNS_MAX_WIRE];
    struct resolver r;
    enum lookup_status st4 = LOOKUP_NODATA;
    enum lookup_status st6 = LOOKUP_NODATA;
    struct net_addr numeric;
    int ret;

    memset(res, 0, sizeof *res);
    res->status = LOOKUP_NODATA;
    if (net_parse_addr(name, &numeric) == 0) {
        if (family != AF_UNSPEC && numeric.family != family)
            return 0;
        res->addr[res->count++] = numeric;
        res->status = LOOKUP_FOUND;
        return 0;
    }
    if (dns_encode_name(name, qname, sizeof qname) < 0)
        return -1;
    ret = hosts_find(f->hosts, name, family, res->addr, LOOKUP_MAX);
    if (ret < 0) {
        net_error("%s: %s", f->hosts, strerror(-ret));
        return -2;
    }
    if (ret > 0) {
        res->count = ret;
        res->status = LOOKUP_FOUND;
        return 0;
    }
    ret = resolver_load(&r, f->resolv);
    if (ret < 0) {
        net_error("%s: %s", f->resolv, strerror(-ret));
        return -2;
    }
    r.port = f->port;
    if (family != AF_INET6) {
        st4 = resolve_dns(&r, qname, DNS_TYPE_A, &ans);
        if (st4 == LOOKUP_FOUND)
            add_answer(res, &ans);
    }
    if (family != AF_INET && st4 != LOOKUP_NXDOMAIN && st4 != LOOKUP_NO_SERVERS &&
        st4 != LOOKUP_ERROR) {
        st6 = resolve_dns(&r, qname, DNS_TYPE_AAAA, &ans);
        if (st6 == LOOKUP_FOUND)
            add_answer(res, &ans);
    }
    if (res->count > 0)
        res->status = LOOKUP_FOUND;
    else if (family == AF_INET6 || st4 == LOOKUP_NODATA)
        res->status = st6;
    else
        res->status = st4;
    return 0;
}

int net_resolve_one(const char *host, struct net_addr *addr)
{
    static const struct lookup_files files = { RESOLV_CONF_PATH, HOSTS_PATH, 53 };
    static struct lookup_result res;
    int ret = lookup(&files, host, AF_UNSPEC, &res);

    if (ret == -1) {
        net_error("%s: not an address or a valid host name", host);
        return -1;
    }
    if (ret < 0)
        return -1;
    if (res.count == 0) {
        net_error("%s: %s", host, lookup_status_text(res.status));
        return -1;
    }
    *addr = res.addr[0];
    return 0;
}

int cmd_lookup(int argc, char **argv)
{
    static struct lookup_result res;
    struct lookup_files files = { RESOLV_CONF_PATH, HOSTS_PATH, 53 };
    int family = AF_UNSPEC;
    char text[INET6_ADDRSTRLEN];
    unsigned long port;
    int i;
    int ret;

    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-4") == 0 && family == AF_UNSPEC) {
            family = AF_INET;
        } else if (strcmp(argv[i], "-6") == 0 && family == AF_UNSPEC) {
            family = AF_INET6;
        } else if (i + 1 < argc && strcmp(argv[i], "-c") == 0) {
            files.resolv = argv[++i];
        } else if (i + 1 < argc && strcmp(argv[i], "-H") == 0) {
            files.hosts = argv[++i];
        } else if (i + 1 < argc && strcmp(argv[i], "-p") == 0) {
            if (net_parse_uint(argv[++i], 65535, &port) < 0 || port == 0)
                return net_usage(LOOKUP_USAGE);
            files.port = (unsigned int)port;
        } else {
            return net_usage(LOOKUP_USAGE);
        }
    }
    if (i != argc - 1)
        return net_usage(LOOKUP_USAGE);
    ret = lookup(&files, argv[i], family, &res);
    if (ret == -1) {
        net_error("%s: not an address or a valid host name", argv[i]);
        return NET_USAGE;
    }
    if (ret < 0)
        return NET_FAIL;
    if (res.count == 0) {
        net_error("%s: %s", argv[i], lookup_status_text(res.status));
        return NET_FAIL;
    }
    if (res.canon[0] != '\0')
        (void)printf("%s cname %s\n", argv[i], res.canon);
    for (int k = 0; k < res.count; k++)
        (void)printf("%s %s %s\n", argv[i], res.addr[k].family == AF_INET ? "inet" : "inet6",
                     net_addr_text(&res.addr[k], text));
    return net_flush_stdout();
}
