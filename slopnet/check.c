/*
 * slopnet check: one-line summary of the network state (Stage 9 #5).
 *
 *   slopnet check [-c RESOLV_CONF]
 *
 * Without -c the system's /etc/resolv.conf is read, under the resolver's rules for it
 * (slopresolv.h); a file named with -c must be owned by root or the caller.
 *
 * Output:
 *   links=UP/ALL addresses=N default=FAMILIES nameservers=N result=ok|problem
 *       [missing=WHAT,...]
 * UP counts interfaces other than loopback that are up with carrier, ALL every
 * interface other than loopback; addresses counts global and site-scope addresses;
 * FAMILIES lists the families with a default route in the main table ("inet",
 * "inet6", "inet,inet6" or "none"); nameservers comes from resolv.conf. The result is
 * ok when each is at least one; otherwise `missing=` names what is not there (link,
 * address, default-route, nameserver). Exit 0 for ok, 1 for a problem or an error,
 * 2 on usage errors.
 */

#include <errno.h>
#include <net/if.h>
#include <slopresolv.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "netlink.h"
#include "slopnet.h"

#define CHECK_USAGE "check [-c RESOLV_CONF]"
#define RT_SCOPE_SITE 200

struct summary {
    int links;
    int links_up;
    int addresses;
    int default4;
    int default6;
};

static int count_link(const struct nlmsg *msg, void *ctx)
{
    struct summary *s = ctx;
    struct slop_cursor body = msg->body;
    struct ifinfomsg info;

    if (msg->type != RTM_NEWLINK)
        return 0;
    slop_cur_bytes(&body, &info, sizeof info);
    if (body.failed)
        return -EBADMSG;
    if (info.ifi_flags & IFF_LOOPBACK)
        return 0;
    s->links++;
    if ((info.ifi_flags & IFF_UP) && (info.ifi_flags & IFF_LOWER_UP))
        s->links_up++;
    return 0;
}

static int count_addr(const struct nlmsg *msg, void *ctx)
{
    struct summary *s = ctx;
    struct slop_cursor body = msg->body;
    struct ifaddrmsg ifa;

    if (msg->type != RTM_NEWADDR)
        return 0;
    slop_cur_bytes(&body, &ifa, sizeof ifa);
    if (body.failed)
        return -EBADMSG;
    if (ifa.ifa_scope == RT_SCOPE_UNIVERSE || ifa.ifa_scope == RT_SCOPE_SITE)
        s->addresses++;
    return 0;
}

static int count_route(const struct nlmsg *msg, void *ctx)
{
    struct summary *s = ctx;
    struct slop_cursor body = msg->body;
    struct rtmsg rt;
    struct nlattr attr;
    uint32_t table;
    int ret;

    if (msg->type != RTM_NEWROUTE)
        return 0;
    slop_cur_bytes(&body, &rt, sizeof rt);
    if (body.failed)
        return -EBADMSG;
    table = rt.rtm_table;
    while ((ret = nl_attr_next(&body, &attr)) == 1) {
        if (attr.type == RTA_TABLE && attr.value.len == 4)
            table = slop_cur_ne32(&attr.value);
    }
    if (ret < 0)
        return -EBADMSG;
    if (table != RT_TABLE_MAIN || rt.rtm_type != RTN_UNICAST || rt.rtm_dst_len != 0)
        return 0;
    if (rt.rtm_family == AF_INET)
        s->default4 = 1;
    else if (rt.rtm_family == AF_INET6)
        s->default6 = 1;
    return 0;
}

/* Dump one kind of object; the family headers all start with the family byte. */
static int dump(struct nl *nl, uint16_t type, size_t header, nl_msg_fn fn, void *ctx)
{
    struct nlreq req;
    uint8_t zero[sizeof(struct rtmsg)];

    memset(zero, 0, sizeof zero);
    zero[0] = AF_UNSPEC;
    nlreq_init(&req, type, NLM_F_DUMP);
    nlreq_put(&req, zero, header);
    return nl_talk(nl, &req, fn, ctx);
}

int cmd_check(int argc, char **argv)
{
    struct summary s;
    struct slop_resolv_conf r;
    struct nl nl;
    const char *resolv = NULL; /* the system's file, with the resolver's own rules */
    const char *sep = "";
    int ret;

    if (argc == 3 && strcmp(argv[1], "-c") == 0)
        resolv = argv[2];
    else if (argc != 1)
        return net_usage(CHECK_USAGE);
    memset(&s, 0, sizeof s);
    ret = nl_open(&nl);
    if (ret == 0)
        ret = dump(&nl, RTM_GETLINK, sizeof(struct ifinfomsg), count_link, &s);
    if (ret >= 0)
        ret = dump(&nl, RTM_GETADDR, sizeof(struct ifaddrmsg), count_addr, &s);
    if (ret >= 0)
        ret = dump(&nl, RTM_GETROUTE, sizeof(struct rtmsg), count_route, &s);
    nl_close(&nl);
    if (ret < 0) {
        net_error("netlink: %s", strerror(-ret));
        return NET_FAIL;
    }
    ret = slop_resolv_conf_read(resolv, &r);
    if (ret < 0) {
        net_error("%s: %s", resolv != NULL ? resolv : "/etc/resolv.conf",
                  strerror(-ret));
        return NET_FAIL;
    }
    (void)printf("links=%d/%d addresses=%d default=%s nameservers=%d", s.links_up, s.links,
                 s.addresses,
                 s.default4 && s.default6 ? "inet,inet6" :
                 s.default4 ? "inet" : s.default6 ? "inet6" : "none", r.count);
    if (s.links_up > 0 && s.addresses > 0 && (s.default4 || s.default6) && r.count > 0) {
        (void)printf(" result=ok\n");
        return net_flush_stdout();
    }
    (void)printf(" result=problem missing=");
    if (s.links_up == 0) {
        (void)printf("%slink", sep);
        sep = ",";
    }
    if (s.addresses == 0) {
        (void)printf("%saddress", sep);
        sep = ",";
    }
    if (!s.default4 && !s.default6) {
        (void)printf("%sdefault-route", sep);
        sep = ",";
    }
    if (r.count == 0)
        (void)printf("%snameserver", sep);
    (void)putchar('\n');
    (void)net_flush_stdout();
    return NET_FAIL;
}
