/*
 * slopnet lookup and the name resolution used by every command (Stage 9 #4). The
 * resolver itself is sloplibc's slop_resolve() (slopresolv.h, D-073).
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

#include <slopresolv.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "slopnet.h"

#define LOOKUP_USAGE "lookup [-4|-6] [-c RESOLV_CONF] [-H HOSTS] [-p PORT] NAME"
#define LOOKUP_MAX 16

/* Print why name did not resolve. */
static void lookup_error(const char *name, enum slop_resolve_status st,
                         const struct slop_resolve_result *res)
{
    if (st == SLOP_RESOLVE_LOCAL_ERROR)
        net_error("%s: %s: %s", name, slop_resolve_text(st), strerror(res->error));
    else
        net_error("%s: %s", name, slop_resolve_text(st));
}

int net_resolve_one(const char *host, struct slop_addr *addr)
{
    static struct slop_resolve_buffer buffer;
    struct slop_resolve_result res;
    enum slop_resolve_status st;

    st = slop_resolve(NULL, host, AF_UNSPEC, 0, addr, 1, &res, &buffer);
    if (st != SLOP_RESOLVE_FOUND) {
        lookup_error(host, st, &res);
        return -1;
    }
    return 0;
}

int cmd_lookup(int argc, char **argv)
{
    static struct slop_resolve_buffer buffer;
    struct slop_resolve_config config = { NULL, NULL, 0 };
    struct slop_addr addrs[LOOKUP_MAX];
    struct slop_resolve_result res;
    enum slop_resolve_status st;
    int family = AF_UNSPEC;
    char text[INET6_ADDRSTRLEN];
    unsigned long port;
    int i;

    for (i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "-4") == 0 && family == AF_UNSPEC) {
            family = AF_INET;
        } else if (strcmp(argv[i], "-6") == 0 && family == AF_UNSPEC) {
            family = AF_INET6;
        } else if (i + 1 < argc && strcmp(argv[i], "-c") == 0) {
            config.resolv_path = argv[++i];
        } else if (i + 1 < argc && strcmp(argv[i], "-H") == 0) {
            config.hosts_path = argv[++i];
        } else if (i + 1 < argc && strcmp(argv[i], "-p") == 0) {
            if (net_parse_uint(argv[++i], 65535, &port) < 0 || port == 0)
                return net_usage(LOOKUP_USAGE);
            config.port = (unsigned int)port;
        } else {
            return net_usage(LOOKUP_USAGE);
        }
    }
    if (i != argc - 1)
        return net_usage(LOOKUP_USAGE);
    st = slop_resolve(&config, argv[i], family, 0, addrs, LOOKUP_MAX, &res, &buffer);
    if (st == SLOP_RESOLVE_BAD_NAME) {
        net_error("%s: %s", argv[i], slop_resolve_text(st));
        return NET_USAGE;
    }
    if (st != SLOP_RESOLVE_FOUND) {
        lookup_error(argv[i], st, &res);
        return NET_FAIL;
    }
    if (res.canonical[0] != '\0')
        (void)printf("%s cname %s\n", argv[i], res.canonical);
    for (size_t k = 0; k < res.count; k++)
        (void)printf("%s %s %s\n", argv[i], addrs[k].family == AF_INET ? "inet" : "inet6",
                     net_addr_text(&addrs[k], text));
    return net_flush_stdout();
}
