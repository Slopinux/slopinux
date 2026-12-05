/*
 * slopnet addr: list, add and delete interface addresses (Stage 9 #3).
 *
 * Output, one line per address:
 *   IFACE inet|inet6 ADDR/LEN scope=global|link|host|site|N
 */

#include <errno.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "netlink.h"
#include "slopnet.h"

#define ADDR_USAGE "addr [show [IFACE]] | addr add|del ADDR/LEN dev IFACE"

struct addr_show {
    unsigned int only;
};

static const char *scope_name(uint8_t scope, char *buf)
{
    switch (scope) {
    case RT_SCOPE_UNIVERSE: return "global";
    case 200: return "site";
    case RT_SCOPE_LINK: return "link";
    case RT_SCOPE_HOST: return "host";
    default:
        (void)snprintf(buf, 8, "%u", scope);
        return buf;
    }
}

static int show_one(const struct nlmsg *msg, void *ctx)
{
    struct addr_show *show = ctx;
    struct slop_cursor body = msg->body;
    struct ifaddrmsg info;
    struct nlattr attr;
    struct slop_addr local;
    struct slop_addr address;
    int have_local = 0;
    int have_address = 0;
    char name[IF_NAMESIZE];
    char text[INET6_ADDRSTRLEN];
    char scope[8];
    int ret;

    if (msg->type != RTM_NEWADDR)
        return 0;
    slop_cur_bytes(&body, &info, sizeof info);
    if (body.failed)
        return -EBADMSG;
    if (info.ifa_family != AF_INET && info.ifa_family != AF_INET6)
        return 0;
    memset(&local, 0, sizeof local);
    memset(&address, 0, sizeof address);
    local.family = address.family = info.ifa_family;
    while ((ret = nl_attr_next(&body, &attr)) == 1) {
        if (attr.value.len != net_addr_len(info.ifa_family))
            continue;
        if (attr.type == IFA_LOCAL) {
            slop_cur_bytes(&attr.value, local.bytes, attr.value.len);
            have_local = 1;
        } else if (attr.type == IFA_ADDRESS) {
            slop_cur_bytes(&attr.value, address.bytes, attr.value.len);
            have_address = 1;
        }
    }
    if (ret < 0)
        return -EBADMSG;
    if (!have_local && !have_address)
        return 0;
    if (show->only != 0 && info.ifa_index != show->only)
        return 0;
    if (if_indextoname(info.ifa_index, name) == NULL)
        (void)snprintf(name, sizeof name, "if%u", (unsigned int)info.ifa_index);
    /* IFA_LOCAL is the interface's own address; IFA_ADDRESS is the peer on
     * point-to-point links, so the local one is shown when both exist. */
    (void)printf("%s %s %s/%u scope=%s\n", name, info.ifa_family == AF_INET ? "inet" : "inet6",
                 net_addr_text(have_local ? &local : &address, text),
                 (unsigned int)info.ifa_prefixlen, scope_name(info.ifa_scope, scope));
    return 0;
}

static int addr_show(const char *only)
{
    struct nl nl;
    struct nlreq req;
    struct ifaddrmsg info;
    struct addr_show show = { 0 };
    int ret;

    if (only != NULL) {
        show.only = net_ifindex(only);
        if (show.only == 0)
            return NET_FAIL;
    }
    ret = nl_open(&nl);
    if (ret < 0) {
        net_error("netlink: %s", strerror(-ret));
        return NET_FAIL;
    }
    memset(&info, 0, sizeof info);
    info.ifa_family = AF_UNSPEC;
    nlreq_init(&req, RTM_GETADDR, NLM_F_DUMP);
    nlreq_put(&req, &info, sizeof info);
    ret = nl_talk(&nl, &req, show_one, &show);
    nl_close(&nl);
    if (ret < 0) {
        net_error("listing addresses: %s", strerror(-ret));
        return NET_FAIL;
    }
    if (net_flush_stdout() != NET_OK)
        return NET_FAIL;
    return NET_OK;
}

int net_addr_change(int add, const struct slop_addr *addr, int prefix, unsigned int index)
{
    struct nl nl;
    struct nlreq req;
    struct ifaddrmsg info;
    size_t len = net_addr_len(addr->family);
    int ret = nl_open(&nl);

    if (ret < 0)
        return ret;
    memset(&info, 0, sizeof info);
    info.ifa_family = (uint8_t)addr->family;
    info.ifa_prefixlen = (uint8_t)prefix;
    info.ifa_index = index;
    nlreq_init(&req, add ? RTM_NEWADDR : RTM_DELADDR,
               (uint16_t)(NLM_F_ACK | (add ? NLM_F_CREATE | NLM_F_EXCL : 0)));
    nlreq_put(&req, &info, sizeof info);
    nlreq_attr(&req, IFA_LOCAL, addr->bytes, len);
    nlreq_attr(&req, IFA_ADDRESS, addr->bytes, len);
    ret = nl_talk(&nl, &req, NULL, NULL);
    nl_close(&nl);
    return ret;
}

int cmd_addr(int argc, char **argv)
{
    struct slop_addr addr;
    unsigned int index;
    int prefix;
    int add;
    int ret;

    if (argc == 1)
        return addr_show(NULL);
    if (strcmp(argv[1], "show") == 0) {
        if (argc > 3)
            return net_usage(ADDR_USAGE);
        return addr_show(argc == 3 ? argv[2] : NULL);
    }
    if (strcmp(argv[1], "add") == 0)
        add = 1;
    else if (strcmp(argv[1], "del") == 0)
        add = 0;
    else
        return net_usage(ADDR_USAGE);
    if (argc != 5 || strcmp(argv[3], "dev") != 0)
        return net_usage(ADDR_USAGE);
    if (net_parse_prefix(argv[2], &addr, &prefix) < 0 || prefix < 0 ||
        strcmp(argv[2], "default") == 0) {
        net_error("%s: expected ADDRESS/LENGTH", argv[2]);
        return NET_USAGE;
    }
    index = net_ifindex(argv[4]);
    if (index == 0)
        return NET_FAIL;
    ret = net_addr_change(add, &addr, prefix, index);
    if (ret < 0) {
        net_error("%s %s on %s: %s", add ? "add" : "del", argv[2], argv[4], strerror(-ret));
        return NET_FAIL;
    }
    return NET_OK;
}
