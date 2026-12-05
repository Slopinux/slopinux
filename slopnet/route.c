/*
 * slopnet route: list, add and delete routes in the main table (Stage 9 #3).
 *
 * Output, one line per unicast route of the main table:
 *   inet|inet6 DEST [via=GATEWAY] dev=IFACE proto=P scope=S [src=ADDR] [metric=N]
 * DEST is "default" for a zero-length prefix.
 */

#include <errno.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "netlink.h"
#include "slopnet.h"

#define ROUTE_USAGE \
    "route [show] | route add|del DEST [via GATEWAY] [dev IFACE] [metric N]"

#define RT_SCOPE_NOWHERE 255

static const char *proto_name(uint8_t proto, char *buf)
{
    switch (proto) {
    case RTPROT_KERNEL: return "kernel";
    case RTPROT_BOOT: return "boot";
    case RTPROT_STATIC: return "static";
    case RTPROT_RA: return "ra";
    case RTPROT_DHCP: return "dhcp";
    default:
        (void)snprintf(buf, 8, "%u", proto);
        return buf;
    }
}

static const char *scope_name(uint8_t scope, char *buf)
{
    switch (scope) {
    case RT_SCOPE_UNIVERSE: return "global";
    case RT_SCOPE_LINK: return "link";
    case RT_SCOPE_HOST: return "host";
    default:
        (void)snprintf(buf, 8, "%u", scope);
        return buf;
    }
}

static int read_addr(struct slop_cursor *value, int family, struct slop_addr *out)
{
    if (value->len != net_addr_len(family))
        return 0;
    memset(out, 0, sizeof *out);
    out->family = family;
    slop_cur_bytes(value, out->bytes, value->len);
    return 1;
}

static int show_one(const struct nlmsg *msg, void *ctx)
{
    struct slop_cursor body = msg->body;
    struct rtmsg rt;
    struct nlattr attr;
    struct slop_addr dst;
    struct slop_addr gateway;
    struct slop_addr src;
    int have_gateway = 0;
    int have_src = 0;
    int have_metric = 0;
    uint32_t table;
    uint32_t oif = 0;
    uint32_t metric = 0;
    char name[IF_NAMESIZE];
    char text[INET6_ADDRSTRLEN];
    char buf[8];
    int ret;

    (void)ctx;
    if (msg->type != RTM_NEWROUTE)
        return 0;
    slop_cur_bytes(&body, &rt, sizeof rt);
    if (body.failed)
        return -EBADMSG;
    if (rt.rtm_family != AF_INET && rt.rtm_family != AF_INET6)
        return 0;
    memset(&dst, 0, sizeof dst);
    dst.family = rt.rtm_family;
    table = rt.rtm_table;
    while ((ret = nl_attr_next(&body, &attr)) == 1) {
        if (attr.type == RTA_DST) {
            (void)read_addr(&attr.value, rt.rtm_family, &dst);
        } else if (attr.type == RTA_GATEWAY) {
            have_gateway = read_addr(&attr.value, rt.rtm_family, &gateway);
        } else if (attr.type == RTA_PREFSRC) {
            have_src = read_addr(&attr.value, rt.rtm_family, &src);
        } else if (attr.type == RTA_OIF && attr.value.len == 4) {
            oif = slop_cur_ne32(&attr.value);
        } else if (attr.type == RTA_PRIORITY && attr.value.len == 4) {
            metric = slop_cur_ne32(&attr.value);
            have_metric = 1;
        } else if (attr.type == RTA_TABLE && attr.value.len == 4) {
            table = slop_cur_ne32(&attr.value);
        }
    }
    if (ret < 0)
        return -EBADMSG;
    if (table != RT_TABLE_MAIN || rt.rtm_type != RTN_UNICAST)
        return 0;
    (void)printf("%s ", rt.rtm_family == AF_INET ? "inet" : "inet6");
    if (rt.rtm_dst_len == 0)
        (void)fputs("default", stdout);
    else
        (void)printf("%s/%u", net_addr_text(&dst, text), (unsigned int)rt.rtm_dst_len);
    if (have_gateway)
        (void)printf(" via=%s", net_addr_text(&gateway, text));
    if (oif != 0) {
        if (if_indextoname(oif, name) == NULL)
            (void)snprintf(name, sizeof name, "if%u", (unsigned int)oif);
        (void)printf(" dev=%s", name);
    }
    (void)printf(" proto=%s", proto_name(rt.rtm_protocol, buf));
    (void)printf(" scope=%s", scope_name(rt.rtm_scope, buf));
    if (have_src)
        (void)printf(" src=%s", net_addr_text(&src, text));
    if (have_metric)
        (void)printf(" metric=%u", (unsigned int)metric);
    (void)putchar('\n');
    return 0;
}

static int route_show(void)
{
    struct nl nl;
    struct nlreq req;
    struct rtmsg rt;
    int ret = nl_open(&nl);

    if (ret < 0) {
        net_error("netlink: %s", strerror(-ret));
        return NET_FAIL;
    }
    memset(&rt, 0, sizeof rt);
    rt.rtm_family = AF_UNSPEC;
    nlreq_init(&req, RTM_GETROUTE, NLM_F_DUMP);
    nlreq_put(&req, &rt, sizeof rt);
    ret = nl_talk(&nl, &req, show_one, NULL);
    nl_close(&nl);
    if (ret < 0) {
        net_error("listing routes: %s", strerror(-ret));
        return NET_FAIL;
    }
    if (net_flush_stdout() != NET_OK)
        return NET_FAIL;
    return NET_OK;
}

int net_route_change(int add, const struct slop_addr *dst, int dst_len,
                     const struct slop_addr *gateway, unsigned int index,
                     unsigned int metric, int protocol)
{
    struct nl nl;
    struct nlreq req;
    struct rtmsg rt;
    size_t len = net_addr_len(dst->family);
    uint32_t value;
    int ret = nl_open(&nl);

    if (ret < 0)
        return ret;
    memset(&rt, 0, sizeof rt);
    rt.rtm_family = (uint8_t)dst->family;
    rt.rtm_dst_len = (uint8_t)dst_len;
    rt.rtm_table = RT_TABLE_MAIN;
    rt.rtm_type = RTN_UNICAST;
    if (add) {
        rt.rtm_protocol = (uint8_t)protocol;
        rt.rtm_scope = gateway != NULL ? RT_SCOPE_UNIVERSE : RT_SCOPE_LINK;
    } else {
        /* Delete matches any protocol and scope. */
        rt.rtm_scope = RT_SCOPE_NOWHERE;
    }
    nlreq_init(&req, add ? RTM_NEWROUTE : RTM_DELROUTE,
               (uint16_t)(NLM_F_ACK | (add ? NLM_F_CREATE | NLM_F_EXCL : 0)));
    nlreq_put(&req, &rt, sizeof rt);
    if (dst_len > 0)
        nlreq_attr(&req, RTA_DST, dst->bytes, len);
    if (gateway != NULL)
        nlreq_attr(&req, RTA_GATEWAY, gateway->bytes, len);
    if (index != 0) {
        value = index;
        nlreq_attr(&req, RTA_OIF, &value, sizeof value);
    }
    if (metric != 0) {
        value = metric;
        nlreq_attr(&req, RTA_PRIORITY, &value, sizeof value);
    }
    ret = nl_talk(&nl, &req, NULL, NULL);
    nl_close(&nl);
    return ret;
}

/* Zero the host bits so "10.0.2.15/24" names the network 10.0.2.0/24. */
static int host_bits_set(const struct slop_addr *addr, int prefix)
{
    size_t len = net_addr_len(addr->family);

    for (size_t i = 0; i < len; i++) {
        int bits = prefix - (int)(i * 8);
        uint8_t mask = bits >= 8 ? 0xff : bits <= 0 ? 0 : (uint8_t)(0xff << (8 - bits));

        if (addr->bytes[i] & (uint8_t)~mask)
            return 1;
    }
    return 0;
}

int cmd_route(int argc, char **argv)
{
    struct slop_addr dst;
    struct slop_addr gateway;
    int have_gateway = 0;
    const char *dev = NULL;
    unsigned int index = 0;
    unsigned long metric = 0;
    int prefix;
    int add;
    int ret;

    if (argc == 1 || (argc == 2 && strcmp(argv[1], "show") == 0))
        return route_show();
    if (strcmp(argv[1], "add") == 0)
        add = 1;
    else if (strcmp(argv[1], "del") == 0)
        add = 0;
    else
        return net_usage(ROUTE_USAGE);
    if (argc < 3)
        return net_usage(ROUTE_USAGE);
    if (net_parse_prefix(argv[2], &dst, &prefix) < 0) {
        net_error("%s: expected default or ADDRESS[/LENGTH]", argv[2]);
        return NET_USAGE;
    }
    if (prefix < 0)
        prefix = (int)net_addr_len(dst.family) * 8;
    for (int i = 3; i < argc; i += 2) {
        if (i + 1 >= argc)
            return net_usage(ROUTE_USAGE);
        if (strcmp(argv[i], "via") == 0 && !have_gateway) {
            if (net_parse_addr(argv[i + 1], &gateway) < 0) {
                net_error("%s: not an address", argv[i + 1]);
                return NET_USAGE;
            }
            have_gateway = 1;
        } else if (strcmp(argv[i], "dev") == 0 && dev == NULL) {
            dev = argv[i + 1];
        } else if (strcmp(argv[i], "metric") == 0 && metric == 0) {
            if (net_parse_uint(argv[i + 1], 0xffffffffUL, &metric) < 0 || metric == 0) {
                net_error("%s: metric must be 1-4294967295", argv[i + 1]);
                return NET_USAGE;
            }
        } else {
            return net_usage(ROUTE_USAGE);
        }
    }
    /* "default" with an IPv6 gateway means the IPv6 default route. */
    if (strcmp(argv[2], "default") == 0 && have_gateway)
        dst.family = gateway.family;
    if (have_gateway && gateway.family != dst.family) {
        net_error("%s: gateway family differs from the destination", argv[2]);
        return NET_USAGE;
    }
    if (host_bits_set(&dst, prefix)) {
        net_error("%s: host bits are set; give the network address", argv[2]);
        return NET_USAGE;
    }
    if (add && !have_gateway && dev == NULL) {
        net_error("route add needs via GATEWAY or dev IFACE");
        return NET_USAGE;
    }
    if (dev != NULL) {
        index = net_ifindex(dev);
        if (index == 0)
            return NET_FAIL;
    }
    ret = net_route_change(add, &dst, prefix, have_gateway ? &gateway : NULL, index,
                           (unsigned int)metric, RTPROT_STATIC);
    if (ret < 0) {
        net_error("route %s %s: %s", add ? "add" : "del", argv[2], strerror(-ret));
        return NET_FAIL;
    }
    return NET_OK;
}
