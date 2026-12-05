/*
 * slopnet link: list interfaces and set them up or down (Stage 9 #3).
 *
 * Output, one line per interface:
 *   NAME index=N state=up|down carrier=yes|no mtu=N mac=XX:XX:... flags=F,F,...
 */

#include <errno.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include "netlink.h"
#include "slopnet.h"

#define LINK_USAGE "link [show [IFACE]] | link set IFACE up|down"

struct link_show {
    const char *only;
    int found;
};

static void print_flags(uint32_t flags)
{
    static const struct {
        uint32_t bit;
        const char *name;
    } names[] = {
        { IFF_UP, "up" }, { IFF_BROADCAST, "broadcast" }, { IFF_LOOPBACK, "loopback" },
        { IFF_POINTOPOINT, "pointopoint" }, { IFF_RUNNING, "running" },
        { IFF_NOARP, "noarp" }, { IFF_MULTICAST, "multicast" },
        { IFF_LOWER_UP, "lower_up" },
    };
    int first = 1;

    (void)fputs(" flags=", stdout);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (flags & names[i].bit) {
            (void)printf("%s%s", first ? "" : ",", names[i].name);
            first = 0;
        }
    }
    if (first)
        (void)fputs("none", stdout);
}

static int show_one(const struct nlmsg *msg, void *ctx)
{
    struct link_show *show = ctx;
    struct slop_cursor body = msg->body;
    struct ifinfomsg info;
    struct nlattr attr;
    char name[IF_NAMESIZE] = "?";
    uint8_t mac[32];
    size_t mac_len = 0;
    uint32_t mtu = 0;
    int ret;

    if (msg->type != RTM_NEWLINK)
        return 0;
    slop_cur_bytes(&body, &info, sizeof info);
    if (body.failed)
        return -EBADMSG;
    while ((ret = nl_attr_next(&body, &attr)) == 1) {
        if (attr.type == IFLA_IFNAME) {
            net_clean_name(attr.value.data, attr.value.len, name, sizeof name);
        } else if (attr.type == IFLA_MTU && attr.value.len == 4) {
            mtu = slop_cur_ne32(&attr.value);
        } else if (attr.type == IFLA_ADDRESS && attr.value.len <= sizeof mac) {
            mac_len = attr.value.len;
            slop_cur_bytes(&attr.value, mac, mac_len);
        }
    }
    if (ret < 0)
        return -EBADMSG;
    if (show->only != NULL && strcmp(show->only, name) != 0)
        return 0;
    show->found = 1;
    (void)printf("%s index=%d state=%s carrier=%s mtu=%u mac=", name, (int)info.ifi_index,
                 (info.ifi_flags & IFF_UP) ? "up" : "down",
                 (info.ifi_flags & IFF_LOWER_UP) ? "yes" : "no", (unsigned int)mtu);
    if (mac_len == 0)
        (void)fputs("none", stdout);
    for (size_t i = 0; i < mac_len; i++)
        (void)printf("%s%02x", i ? ":" : "", mac[i]);
    print_flags(info.ifi_flags);
    (void)putchar('\n');
    return 0;
}

static int link_show(const char *only)
{
    struct nl nl;
    struct nlreq req;
    struct ifinfomsg info;
    struct link_show show = { only, 0 };
    int ret = nl_open(&nl);

    if (ret < 0) {
        net_error("netlink: %s", strerror(-ret));
        return NET_FAIL;
    }
    memset(&info, 0, sizeof info);
    info.ifi_family = AF_UNSPEC;
    nlreq_init(&req, RTM_GETLINK, NLM_F_DUMP);
    nlreq_put(&req, &info, sizeof info);
    ret = nl_talk(&nl, &req, show_one, &show);
    nl_close(&nl);
    if (ret < 0) {
        net_error("listing interfaces: %s", strerror(-ret));
        return NET_FAIL;
    }
    if (net_flush_stdout() != NET_OK)
        return NET_FAIL;
    if (only != NULL && !show.found) {
        net_error("%s: no such interface", only);
        return NET_FAIL;
    }
    return NET_OK;
}

struct link_mac {
    int32_t index;
    uint8_t *mac;
    size_t size;
    size_t len;
};

static int find_mac(const struct nlmsg *msg, void *ctx)
{
    struct link_mac *want = ctx;
    struct slop_cursor body = msg->body;
    struct ifinfomsg info;
    struct nlattr attr;
    int ret;

    if (msg->type != RTM_NEWLINK)
        return 0;
    slop_cur_bytes(&body, &info, sizeof info);
    if (body.failed)
        return -EBADMSG;
    if (info.ifi_index != want->index)
        return 0;
    while ((ret = nl_attr_next(&body, &attr)) == 1) {
        if (attr.type == IFLA_ADDRESS && attr.value.len <= want->size) {
            want->len = attr.value.len;
            slop_cur_bytes(&attr.value, want->mac, want->len);
        }
    }
    return ret < 0 ? -EBADMSG : 0;
}

int net_link_mac(unsigned int index, uint8_t *mac, size_t size)
{
    struct link_mac want = { (int32_t)index, mac, size, 0 };
    struct nl nl;
    struct nlreq req;
    struct ifinfomsg info;
    int ret = nl_open(&nl);

    if (ret < 0)
        return ret;
    memset(&info, 0, sizeof info);
    info.ifi_family = AF_UNSPEC;
    nlreq_init(&req, RTM_GETLINK, NLM_F_DUMP);
    nlreq_put(&req, &info, sizeof info);
    ret = nl_talk(&nl, &req, find_mac, &want);
    nl_close(&nl);
    if (ret < 0)
        return ret;
    return want.len == 0 ? -ENODEV : (int)want.len;
}

int net_link_set_up(unsigned int index, int up)
{
    struct nl nl;
    struct nlreq req;
    struct ifinfomsg info;
    int ret = nl_open(&nl);

    if (ret < 0)
        return ret;
    memset(&info, 0, sizeof info);
    info.ifi_family = AF_UNSPEC;
    info.ifi_index = (int32_t)index;
    info.ifi_flags = up ? IFF_UP : 0;
    info.ifi_change = IFF_UP;
    nlreq_init(&req, RTM_NEWLINK, NLM_F_ACK);
    nlreq_put(&req, &info, sizeof info);
    ret = nl_talk(&nl, &req, NULL, NULL);
    nl_close(&nl);
    return ret;
}

int cmd_link(int argc, char **argv)
{
    unsigned int index;
    int up;
    int ret;

    if (argc == 1)
        return link_show(NULL);
    if (strcmp(argv[1], "show") == 0) {
        if (argc > 3)
            return net_usage(LINK_USAGE);
        return link_show(argc == 3 ? argv[2] : NULL);
    }
    if (strcmp(argv[1], "set") != 0 || argc != 4)
        return net_usage(LINK_USAGE);
    if (strcmp(argv[3], "up") == 0)
        up = 1;
    else if (strcmp(argv[3], "down") == 0)
        up = 0;
    else
        return net_usage(LINK_USAGE);
    index = net_ifindex(argv[2]);
    if (index == 0)
        return NET_FAIL;
    ret = net_link_set_up(index, up);
    if (ret < 0) {
        net_error("%s: set %s: %s", argv[2], argv[3], strerror(-ret));
        return NET_FAIL;
    }
    return NET_OK;
}
