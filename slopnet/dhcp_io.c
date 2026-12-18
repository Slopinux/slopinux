/*
 * slopnet dhcp: keep an IPv4 lease on one interface (Stage 9 #8).
 *
 *   slopnet dhcp [IFACE]
 *
 * IFACE defaults to the one interface with `method = dhcp` in /etc/slop/slopnet. The
 * command runs until it is stopped (a `simple` service): it brings the link up, gets
 * a lease, applies the address, the default route (proto dhcp) and the nameservers
 * (/etc/resolv.conf), renews and rebinds it, and removes the address and route when
 * the lease ends or the server refuses it. It prints one line per change:
 *   slopnet dhcp: IFACE: bound ADDR/LEN [via ROUTER] lease SECONDS|infinite
 *   slopnet dhcp: IFACE: lease of ADDR ended; address removed
 * Exit 1 on errors that stop it (no interface, no socket), 2 on usage errors.
 *
 * Messages go over an ordinary UDP socket bound to port 68 on the interface
 * (SO_BINDTODEVICE); before an address exists the kernel sends the broadcasts from
 * 0.0.0.0 and the server is asked to broadcast its replies (flag in dhcp_build).
 */

#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "dhcp.h"
#include "netlink.h"
#include "slopnet.h"

#define DHCP_USAGE "dhcp [IFACE]"

static long long now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static void to_addr(const uint8_t b[4], struct slop_addr *a)
{
    memset(a, 0, sizeof *a);
    a->family = AF_INET;
    memcpy(a->bytes, b, 4);
}

/* Whether this process replaced /etc/resolv.conf with a lease's nameservers. */
static int wrote_resolv;

/* Put the nameservers configured in /etc/slop/slopnet back. If the configuration
 * cannot be read, an empty file is safer than leaving a lease's nameservers in
 * place. */
static void restore_resolver(void)
{
    struct slop_addr ns[DHCP_MAX_DNS];
    int count;
    int ret;

    if (!wrote_resolv)
        return;
    count = net_config_nameservers(ns, DHCP_MAX_DNS);
    if (count < 0)
        count = 0;
    ret = net_write_resolv(ns, count);
    if (ret < 0) {
        net_error("dhcp: restoring /etc/resolv.conf: %s", strerror(-ret));
        return;
    }
    wrote_resolv = 0;
}

static int open_socket(const char *iface)
{
    struct sockaddr_in me;
    int one = 1;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);

    if (fd < 0)
        return -errno;
    memset(&me, 0, sizeof me);
    me.sin_family = AF_INET;
    me.sin_port = htons(DHCP_CLIENT_PORT);
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, iface, (socklen_t)strlen(iface)) < 0 ||
        bind(fd, (struct sockaddr *)&me, sizeof me) < 0) {
        int saved = errno;

        (void)close(fd);
        return -saved;
    }
    return fd;
}

static void apply(const char *iface, unsigned int index, const struct dhcp_lease *l)
{
    struct slop_addr addr;
    struct slop_addr any = { AF_INET, { 0 } };
    struct slop_addr router;
    struct slop_addr dns[DHCP_MAX_DNS];
    char text[INET6_ADDRSTRLEN];
    char rtext[INET6_ADDRSTRLEN];
    int ret;

    to_addr(l->addr, &addr);
    ret = net_addr_change(1, &addr, l->prefix, index);
    if (ret < 0 && ret != -EEXIST)
        net_error("dhcp: %s: addr add %s/%d: %s", iface, net_addr_text(&addr, text),
                  l->prefix, strerror(-ret));
    if (l->have_router) {
        to_addr(l->router, &router);
        ret = net_route_change(1, &any, 0, &router, index, 0, RTPROT_DHCP);
        if (ret < 0 && ret != -EEXIST)
            net_error("dhcp: %s: route add default via %s: %s", iface,
                      net_addr_text(&router, rtext), strerror(-ret));
    }
    if (l->ndns > 0) {
        for (int i = 0; i < l->ndns; i++)
            to_addr(l->dns[i], &dns[i]);
        ret = net_write_resolv(dns, l->ndns);
        if (ret < 0)
            net_error("dhcp: writing /etc/resolv.conf: %s", strerror(-ret));
        else
            wrote_resolv = 1;
    } else {
        restore_resolver();
    }
    (void)printf("slopnet dhcp: %s: bound %s/%d", iface, net_addr_text(&addr, text),
                 l->prefix);
    if (l->have_router)
        (void)printf(" via %s", net_addr_text(&router, rtext));
    if (l->lease == DHCP_INFINITE)
        (void)printf(" lease infinite\n");
    else
        (void)printf(" lease %u\n", (unsigned int)l->lease);
    (void)fflush(stdout);
}

static void remove_lease(const char *iface, unsigned int index, const struct dhcp_lease *l)
{
    struct slop_addr addr;
    struct slop_addr any = { AF_INET, { 0 } };
    struct slop_addr router;
    char text[INET6_ADDRSTRLEN];
    int ret;

    /* Restore the configured resolver first: if a slow cleanup is interrupted
     * during the netlink requests, the lease's nameservers must not remain. */
    restore_resolver();
    to_addr(l->addr, &addr);
    if (l->have_router) {
        to_addr(l->router, &router);
        /* The kernel may have dropped the route already; that is fine. */
        (void)net_route_change(0, &any, 0, &router, index, 0, RTPROT_DHCP);
    }
    ret = net_addr_change(0, &addr, l->prefix, index);
    if (ret < 0 && ret != -EADDRNOTAVAIL)
        net_error("dhcp: %s: addr del %s/%d: %s", iface, net_addr_text(&addr, text),
                  l->prefix, strerror(-ret));
    (void)printf("slopnet dhcp: %s: lease of %s ended; address removed\n", iface,
                 net_addr_text(&addr, text));
    (void)fflush(stdout);
}

static int send_action(int fd, const struct dhcp_client *c, const struct dhcp_action *a)
{
    struct sockaddr_in to;

    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(DHCP_SERVER_PORT);
    if (a->broadcast)
        to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    else
        memcpy(&to.sin_addr, c->lease.server, 4);
    if (sendto(fd, a->buf, a->len, 0, (struct sockaddr *)&to, sizeof to) < 0)
        return -errno;
    return 0;
}

static void act(int fd, const char *iface, unsigned int index, const struct dhcp_client *c,
                const struct dhcp_action *a)
{
    if (a->remove)
        remove_lease(iface, index, &a->removed);
    if (a->apply)
        apply(iface, index, &c->lease);
    if (a->send) {
        int ret = send_action(fd, c, a);

        /* A failed send is retried by the state machine's own timer. */
        if (ret < 0)
            net_error("dhcp: %s: send: %s", iface, strerror(-ret));
    }
}

static uint32_t new_xid(void)
{
    uint32_t xid = 0;

    while (getrandom(&xid, sizeof xid, 0) != (ssize_t)sizeof xid) {
        if (errno != EINTR)
            return (uint32_t)now_ms() * 2654435761U; /* never expected; still unique enough */
    }
    return xid;
}

/* Block SIGTERM and SIGINT and return a signalfd that reports them. */
static int open_signal_fd(void)
{
    sigset_t set;
    int fd;

    if (sigemptyset(&set) < 0 || sigaddset(&set, SIGTERM) < 0 ||
        sigaddset(&set, SIGINT) < 0) {
        net_error("dhcp: signal set: %s", strerror(errno));
        return -1;
    }
    if (sigprocmask(SIG_BLOCK, &set, NULL) < 0) {
        net_error("dhcp: blocking signals: %s", strerror(errno));
        return -1;
    }
    fd = signalfd(-1, &set, SFD_CLOEXEC | SFD_NONBLOCK);
    if (fd < 0) {
        net_error("dhcp: signalfd: %s", strerror(errno));
        return -1;
    }
    return fd;
}

int cmd_dhcp(int argc, char **argv)
{
    static struct dhcp_client c;
    static struct dhcp_action a;
    static uint8_t buf[1500];
    char iface[IF_NAMESIZE];
    uint8_t mac[16];
    unsigned int index;
    int fd;
    int sigfd;
    int stopped = 0;
    int ret;

    if (argc > 2 || (argc == 2 && argv[1][0] == '-'))
        return net_usage(DHCP_USAGE);
    if (argc == 2) {
        if (strlen(argv[1]) >= sizeof iface) {
            net_error("%s: no such interface", argv[1]);
            return NET_FAIL;
        }
        (void)snprintf(iface, sizeof iface, "%s", argv[1]);
    } else {
        ret = net_config_dhcp_iface(iface, sizeof iface);
        if (ret <= 0) {
            if (ret == 0)
                net_error("dhcp: no interface has method = dhcp in /etc/slop/slopnet");
            return NET_FAIL;
        }
    }
    index = net_ifindex(iface);
    if (index == 0)
        return NET_FAIL;
    ret = net_link_mac(index, mac, sizeof mac);
    if (ret != 6) {
        net_error("dhcp: %s: %s", iface,
                  ret < 0 ? strerror(-ret) : "not an Ethernet interface");
        return NET_FAIL;
    }
    ret = net_link_set_up(index, 1);
    if (ret < 0) {
        net_error("dhcp: %s: link up: %s", iface, strerror(-ret));
        return NET_FAIL;
    }
    fd = open_socket(iface);
    if (fd < 0) {
        net_error("dhcp: %s: socket: %s", iface, strerror(-fd));
        return NET_FAIL;
    }
    sigfd = open_signal_fd();
    if (sigfd < 0) {
        (void)close(fd);
        return NET_FAIL;
    }
    dhcp_start(&c, mac, new_xid(), now_ms());
    for (;;) {
        long long now = now_ms();
        struct pollfd pfd[2] = { { fd, POLLIN, 0 }, { sigfd, POLLIN, 0 } };
        long long wait;
        ssize_t n;

        if (now >= c.wake_ms) {
            if (c.state == DHCP_INIT)
                dhcp_set_xid(&c, new_xid());
            dhcp_tick(&c, now, &a);
            act(fd, iface, index, &c, &a);
            continue;
        }
        wait = c.wake_ms - now;
        ret = poll(pfd, 2, wait > 3600000 ? 3600000 : (int)wait);
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            net_error("dhcp: poll: %s", strerror(errno));
            break;
        }
        if (ret == 0)
            continue;
        if (pfd[1].revents != 0) {
            stopped = 1;
            break;
        }
        n = recv(fd, buf, sizeof buf, 0);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            net_error("dhcp: %s: receive: %s", iface, strerror(errno));
            break;
        }
        dhcp_receive(&c, now_ms(), buf, (size_t)n, &a);
        act(fd, iface, index, &c, &a);
    }
    if (c.have_lease)
        remove_lease(iface, index, &c.lease);
    else
        restore_resolver();
    (void)close(sigfd);
    (void)close(fd);
    return stopped ? NET_OK : NET_FAIL;
}
