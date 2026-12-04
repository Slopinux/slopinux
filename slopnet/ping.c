/*
 * slopnet ping: ICMP and ICMPv6 echo (RFC 792, RFC 4443; Stage 9 #5).
 *
 * Uses an unprivileged ping socket (SOCK_DGRAM, IPPROTO_ICMP[V6]) when the kernel's
 * ping_group_range allows it, otherwise a raw socket (needs CAP_NET_RAW). Output:
 *   reply from ADDR: seq=N time=T ms
 *   ADDR: S sent, R received
 * Exit 0 if any reply arrived, 1 if none did, 2 on usage errors.
 */

#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "cursor.h"
#include "slopnet.h"

#define PING_USAGE "ping [-c COUNT] [-W SECONDS] HOST"
#define PING_PAYLOAD 56
#define ICMP_ECHO_REPLY 0
#define ICMP_ECHO 8
#define ICMP6_ECHO 128
#define ICMP6_ECHO_REPLY 129

static long long now_us(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long long)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

/* RFC 1071 Internet checksum. */
static uint16_t checksum(const uint8_t *data, size_t len)
{
    uint32_t sum = 0;

    for (size_t i = 0; i + 1 < len; i += 2)
        sum += (uint32_t)((data[i] << 8) | data[i + 1]);
    if (len & 1)
        sum += (uint32_t)data[len - 1] << 8;
    while (sum >> 16)
        sum = (sum & 0xffff) + (sum >> 16);
    return (uint16_t)~sum;
}

struct pinger {
    int fd;
    int raw;
    int family;
    uint16_t id;
    struct sockaddr_storage to;
    socklen_t to_len;
};

static int open_pinger(struct pinger *p, const struct net_addr *dst)
{
    int proto = dst->family == AF_INET ? IPPROTO_ICMP : IPPROTO_ICMPV6;

    memset(&p->to, 0, sizeof p->to);
    p->family = dst->family;
    if (dst->family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)&p->to;

        sin->sin_family = AF_INET;
        memcpy(&sin->sin_addr, dst->bytes, 4);
        p->to_len = sizeof *sin;
    } else {
        struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&p->to;

        sin6->sin6_family = AF_INET6;
        memcpy(&sin6->sin6_addr, dst->bytes, 16);
        p->to_len = sizeof *sin6;
    }
    p->raw = 0;
    p->fd = socket(dst->family, SOCK_DGRAM | SOCK_CLOEXEC, proto);
    if (p->fd < 0 && (errno == EACCES || errno == EPERM || errno == EPROTONOSUPPORT)) {
        p->raw = 1;
        p->fd = socket(dst->family, SOCK_RAW | SOCK_CLOEXEC, proto);
    }
    if (p->fd < 0)
        return -errno;
    /* A ping socket's id is chosen by the kernel; a raw socket uses ours. */
    p->id = (uint16_t)(getpid() & 0xffff);
    return 0;
}

static int send_echo(struct pinger *p, uint16_t seq)
{
    uint8_t packet[8 + PING_PAYLOAD];
    uint16_t sum;

    memset(packet, 0, sizeof packet);
    packet[0] = p->family == AF_INET ? ICMP_ECHO : ICMP6_ECHO;
    packet[4] = (uint8_t)(p->id >> 8);
    packet[5] = (uint8_t)p->id;
    packet[6] = (uint8_t)(seq >> 8);
    packet[7] = (uint8_t)seq;
    for (size_t i = 8; i < sizeof packet; i++)
        packet[i] = (uint8_t)i;
    /* The kernel fills in ICMPv6 and ping-socket checksums itself. */
    if (p->family == AF_INET && p->raw) {
        sum = checksum(packet, sizeof packet);
        packet[2] = (uint8_t)(sum >> 8);
        packet[3] = (uint8_t)sum;
    }
    if (sendto(p->fd, packet, sizeof packet, 0, (struct sockaddr *)&p->to, p->to_len) < 0)
        return -errno;
    return 0;
}

/* 1 if buf is the echo reply for seq, 0 if it is some other packet. */
static int is_reply(const struct pinger *p, const uint8_t *buf, size_t len, uint16_t seq)
{
    struct cursor c;
    uint8_t type;
    uint16_t id;

    cur_init(&c, buf, len);
    if (p->family == AF_INET && p->raw) {
        /* Raw IPv4 sockets deliver the IP header first; its length is in words. */
        uint8_t first = cur_u8(&c);

        if ((first >> 4) != 4 || (first & 0x0f) < 5)
            return 0;
        cur_seek(&c, (size_t)(first & 0x0f) * 4);
    }
    type = cur_u8(&c);
    (void)cur_u8(&c);
    (void)cur_be16(&c);
    id = cur_be16(&c);
    if (c.failed)
        return 0;
    if (type != (p->family == AF_INET ? ICMP_ECHO_REPLY : ICMP6_ECHO_REPLY))
        return 0;
    if (p->raw && id != p->id)
        return 0;
    return cur_be16(&c) == seq && !c.failed;
}

static int same_source(const struct pinger *p, const struct sockaddr_storage *from)
{
    if (p->family == AF_INET)
        return memcmp(&((const struct sockaddr_in *)from)->sin_addr,
                      &((const struct sockaddr_in *)&p->to)->sin_addr, 4) == 0;
    return memcmp(&((const struct sockaddr_in6 *)from)->sin6_addr,
                  &((const struct sockaddr_in6 *)&p->to)->sin6_addr, 16) == 0;
}

/* Wait until the reply arrives or the deadline passes. Returns 1, 0 or -errno. */
static int wait_reply(struct pinger *p, uint16_t seq, long long deadline)
{
    for (;;) {
        uint8_t buf[1500];
        struct sockaddr_storage from;
        socklen_t from_len = sizeof from;
        struct pollfd pfd;
        long long left = deadline - now_us();
        ssize_t n;
        int ret;

        if (left <= 0)
            return 0;
        pfd.fd = p->fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        ret = poll(&pfd, 1, (int)((left + 999) / 1000));
        if (ret < 0 && errno != EINTR)
            return -errno;
        if (ret <= 0)
            continue;
        n = recvfrom(p->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &from_len);
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN)
                continue;
            return -errno;
        }
        if (same_source(p, &from) && is_reply(p, buf, (size_t)n, seq))
            return 1;
    }
}

int cmd_ping(int argc, char **argv)
{
    unsigned long count = 3;
    unsigned long wait_s = 2;
    struct net_addr dst;
    struct pinger p;
    char text[INET6_ADDRSTRLEN];
    unsigned long sent = 0;
    unsigned long received = 0;
    int i;
    int ret;

    for (i = 1; i < argc && argv[i][0] == '-'; i += 2) {
        if (i + 1 >= argc)
            return net_usage(PING_USAGE);
        if (strcmp(argv[i], "-c") == 0) {
            if (net_parse_uint(argv[i + 1], 1000, &count) < 0 || count == 0)
                return net_usage(PING_USAGE);
        } else if (strcmp(argv[i], "-W") == 0) {
            if (net_parse_uint(argv[i + 1], 60, &wait_s) < 0 || wait_s == 0)
                return net_usage(PING_USAGE);
        } else {
            return net_usage(PING_USAGE);
        }
    }
    if (i != argc - 1)
        return net_usage(PING_USAGE);
    if (net_resolve_one(argv[i], &dst) < 0)
        return NET_FAIL;
    ret = open_pinger(&p, &dst);
    if (ret < 0) {
        net_error("ping socket: %s", strerror(-ret));
        return NET_FAIL;
    }
    (void)net_addr_text(&dst, text);
    for (unsigned long seq = 1; seq <= count; seq++) {
        long long start = now_us();

        ret = send_echo(&p, (uint16_t)seq);
        if (ret < 0) {
            net_error("%s: send: %s", text, strerror(-ret));
        } else {
            sent++;
            ret = wait_reply(&p, (uint16_t)seq, start + (long long)wait_s * 1000000LL);
            if (ret < 0) {
                net_error("%s: receive: %s", text, strerror(-ret));
            } else if (ret == 1) {
                long long us = now_us() - start;

                received++;
                (void)printf("reply from %s: seq=%lu time=%lld.%03lld ms\n", text, seq,
                             us / 1000, us % 1000);
                (void)fflush(stdout);
            } else {
                (void)printf("no reply from %s: seq=%lu\n", text, seq);
            }
        }
        /* One request per second, as ping(8) does by default. */
        if (seq < count) {
            long long left = start + 1000000LL - now_us();

            if (left > 0) {
                struct timespec ts = { (time_t)(left / 1000000), (long)(left % 1000000) * 1000 };

                (void)nanosleep(&ts, NULL);
            }
        }
    }
    (void)close(p.fd);
    (void)printf("%s: %lu sent, %lu received\n", text, sent, received);
    if (net_flush_stdout() != NET_OK)
        return NET_FAIL;
    return received > 0 ? NET_OK : NET_FAIL;
}
