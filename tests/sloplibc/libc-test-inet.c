/*
 * Internet sockets, address text conversion, byte order and interface names
 * (Stage 9 #1). The loopback tests need `lo` up: as /init in QEMU the test brings it
 * up itself through SIOCSIFFLAGS; a host run expects the host's loopback to be up.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netdb.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include "libc-test.h"

static void test_byte_order(void)
{
    uint16_t s = htons(0x1234);
    uint32_t l = htonl(0x12345678U);
    unsigned char b[4];

    memcpy(b, &s, 2);
    expect(b[0] == 0x12 && b[1] == 0x34, "htons stores the high byte first");
    memcpy(b, &l, 4);
    expect(b[0] == 0x12 && b[1] == 0x34 && b[2] == 0x56 && b[3] == 0x78,
           "htonl stores the high byte first");
    expect(ntohs(htons(0xbeef)) == 0xbeef, "ntohs undoes htons");
    expect(ntohl(htonl(0xdeadbeefU)) == 0xdeadbeefU, "ntohl undoes htonl");
    expect(sizeof(struct sockaddr_in) == 16 && sizeof(struct sockaddr_in6) == 28,
           "IPv4 and IPv6 socket addresses have the kernel sizes");
}

struct pton4_case {
    const char *text;
    unsigned char bytes[4];
};

struct pton6_case {
    const char *text;
    unsigned char bytes[16];
};

static void test_pton4(void)
{
    static const struct pton4_case good[] = {
        { "0.0.0.0", { 0, 0, 0, 0 } },
        { "127.0.0.1", { 127, 0, 0, 1 } },
        { "255.255.255.255", { 255, 255, 255, 255 } },
        { "10.0.2.15", { 10, 0, 2, 15 } },
        { "192.0.2.199", { 192, 0, 2, 199 } },
    };
    static const char *const bad[] = {
        "", "1.2.3", "1.2.3.4.5", "256.0.0.1", "01.2.3.4", "1.2.3.04", "00.0.0.0",
        "1.2.3.4 ", " 1.2.3.4", "1..2.3", "0x1.2.3.4", "1.2.3.-4", "1.2.3.4.",
        "1234.1.1.1", ".1.2.3", "1.2.3.4x", "1,2,3,4", "999.1.1.1",
    };
    unsigned char out[4];
    char what[96];

    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        memset(out, 0xaa, sizeof out);
        (void)snprintf(what, sizeof what, "inet_pton AF_INET accepts \"%s\"", good[i].text);
        expect(inet_pton(AF_INET, good[i].text, out) == 1, what);
        (void)snprintf(what, sizeof what, "inet_pton AF_INET bytes of \"%s\"", good[i].text);
        expect(memcmp(out, good[i].bytes, 4) == 0, what);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(out, 0xaa, sizeof out);
        (void)snprintf(what, sizeof what, "inet_pton AF_INET rejects \"%s\"", bad[i]);
        expect(inet_pton(AF_INET, bad[i], out) == 0, what);
        (void)snprintf(what, sizeof what, "rejected \"%s\" leaves the output alone", bad[i]);
        expect(out[0] == 0xaa && out[3] == 0xaa, what);
    }
}

static void test_pton6(void)
{
    /* The examples of RFC 4291 §2.2 and the edges of "::" placement. */
    static const struct pton6_case good[] = {
        { "2001:DB8:0:0:8:800:200C:417A",
          { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 8, 0x08, 0, 0x20, 0x0c, 0x41, 0x7a } },
        { "2001:DB8::8:800:200C:417A",
          { 0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 8, 0x08, 0, 0x20, 0x0c, 0x41, 0x7a } },
        { "FF01::101", { 0xff, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x01, 0x01 } },
        { "::1", { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 } },
        { "::", { 0 } },
        { "0:0:0:0:0:0:13.1.68.3", { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 13, 1, 68, 3 } },
        { "::13.1.68.3", { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 13, 1, 68, 3 } },
        { "0:0:0:0:0:FFFF:129.144.52.38",
          { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 129, 144, 52, 38 } },
        { "::FFFF:129.144.52.38",
          { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 129, 144, 52, 38 } },
        { "1:2:3:4:5:6:7::", { 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 0 } },
        { "::2:3:4:5:6:7:8", { 0, 0, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8 } },
        { "1::", { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
        { "1::8", { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8 } },
        { "fe80::1", { 0xfe, 0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 } },
        { "0001:0002:0003:0004:0005:0006:0007:0008",
          { 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8 } },
        { "1:2:3:4:5:6:1.2.3.4", { 0, 1, 0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 1, 2, 3, 4 } },
        { "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff",
          { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
            0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff } },
    };
    static const char *const bad[] = {
        "", ":", ":::", "1:::2", "1::2::3", ":1:2:3:4:5:6:7", "1:2:3:4:5:6:7:8:9",
        "1:2:3:4:5:6:7", "12345::", "1:2:3:4:5:6:7:8::", "::1:2:3:4:5:6:7:8", "::1.2.3",
        "::1.2.3.4.5", "1.2.3.4", "::ffff:256.1.1.1", "::ffff:01.1.1.1", "g::1",
        "1:2:3:4:5:6:7:1.2.3.4", "fe80::1%eth0", "1:", "::1 ", " ::1",
        "1:2:3:4:5:6:1.2.3.4:5", "1::2:", "1:2:3:4:5:6:7:8:", ":1::", "1.2.3.4::",
    };
    unsigned char out[16];
    char what[112];

    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        memset(out, 0xaa, sizeof out);
        (void)snprintf(what, sizeof what, "inet_pton AF_INET6 accepts \"%s\"", good[i].text);
        expect(inet_pton(AF_INET6, good[i].text, out) == 1, what);
        (void)snprintf(what, sizeof what, "inet_pton AF_INET6 bytes of \"%s\"", good[i].text);
        expect(memcmp(out, good[i].bytes, 16) == 0, what);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        memset(out, 0xaa, sizeof out);
        (void)snprintf(what, sizeof what, "inet_pton AF_INET6 rejects \"%s\"", bad[i]);
        expect(inet_pton(AF_INET6, bad[i], out) == 0, what);
        (void)snprintf(what, sizeof what, "rejected \"%s\" leaves the output alone", bad[i]);
        expect(out[0] == 0xaa && out[15] == 0xaa, what);
    }
    errno = 0;
    expect(inet_pton(AF_UNIX, "1.2.3.4", out) == -1 && errno == EAFNOSUPPORT,
           "inet_pton rejects an unknown family with EAFNOSUPPORT");
}

static void ntop6_case(const char *in, const char *want)
{
    unsigned char bytes[16];
    char text[INET6_ADDRSTRLEN];
    char what[128];

    (void)snprintf(what, sizeof what, "inet_ntop AF_INET6 \"%s\" -> \"%s\"", in, want);
    if (inet_pton(AF_INET6, in, bytes) != 1) {
        expect(0, what);
        return;
    }
    expect(inet_ntop(AF_INET6, bytes, text, sizeof text) == text &&
           strcmp(text, want) == 0, what);
}

static void test_ntop(void)
{
    static const unsigned char v4[4] = { 255, 255, 255, 255 };
    static const unsigned char zero4[4] = { 0, 0, 0, 0 };
    char text[INET6_ADDRSTRLEN];
    char small[16];

    expect(inet_ntop(AF_INET, v4, text, sizeof text) == text &&
           strcmp(text, "255.255.255.255") == 0, "inet_ntop AF_INET longest address");
    expect(inet_ntop(AF_INET, zero4, text, sizeof text) == text &&
           strcmp(text, "0.0.0.0") == 0, "inet_ntop AF_INET zero address");
    errno = 0;
    expect(inet_ntop(AF_INET, v4, small, 15) == NULL && errno == ENOSPC,
           "inet_ntop AF_INET fails with ENOSPC one byte short");
    expect(inet_ntop(AF_INET, v4, small, 16) == small, "inet_ntop AF_INET fits exactly");
    errno = 0;
    expect(inet_ntop(AF_UNIX, v4, text, sizeof text) == NULL && errno == EAFNOSUPPORT,
           "inet_ntop rejects an unknown family with EAFNOSUPPORT");

    /* RFC 5952 §4: lowercase, no leading zeros, longest zero run (first on a tie),
     * a single zero group never shortened; §5: IPv4-mapped in dotted form. */
    ntop6_case("2001:DB8:0:0:8:800:200C:417A", "2001:db8::8:800:200c:417a");
    ntop6_case("2001:0db8:0:0:0:0:2:1", "2001:db8::2:1");
    ntop6_case("2001:db8:0:1:1:1:1:1", "2001:db8:0:1:1:1:1:1");
    ntop6_case("2001:db8:0:0:1:0:0:1", "2001:db8::1:0:0:1");
    ntop6_case("2001:db8:0:0:1:0:0:0", "2001:db8:0:0:1::");
    ntop6_case("0:0:0:0:0:0:0:0", "::");
    ntop6_case("0:0:0:0:0:0:0:1", "::1");
    ntop6_case("1:0:0:0:0:0:0:0", "1::");
    ntop6_case("::ffff:192.0.2.1", "::ffff:192.0.2.1");
    ntop6_case("::13.1.68.3", "::d01:4403");
    ntop6_case("fe80:0000:0000:0000:0000:0000:0000:00ff", "fe80::ff");
    ntop6_case("1:2:3:4:5:6:7:8", "1:2:3:4:5:6:7:8");
    ntop6_case("0:1:0:1:0:1:0:1", "0:1:0:1:0:1:0:1");

    {
        unsigned char all[16];

        memset(all, 0xff, sizeof all);
        errno = 0;
        expect(inet_ntop(AF_INET6, all, text, 39) == NULL && errno == ENOSPC,
               "inet_ntop AF_INET6 fails with ENOSPC one byte short");
        expect(inet_ntop(AF_INET6, all, text, 40) == text &&
               strcmp(text, "ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff") == 0,
               "inet_ntop AF_INET6 longest address fits exactly");
    }
}

/* As /init, bring the loopback interface up (it starts down), testing ioctl. */
static void bring_loopback_up(void)
{
    struct ifreq req;
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);

    expect(fd >= 0, "socket for interface ioctls");
    if (fd < 0)
        return;
    memset(&req, 0, sizeof req);
    memcpy(req.ifr_name, "lo", 3);
    expect(ioctl(fd, SIOCGIFFLAGS, &req) == 0, "SIOCGIFFLAGS reads the loopback flags");
    expect((req.ifr_flags & IFF_LOOPBACK) != 0, "loopback flags include IFF_LOOPBACK");
    req.ifr_flags = (short)(req.ifr_flags | IFF_UP);
    expect(ioctl(fd, SIOCSIFFLAGS, &req) == 0, "SIOCSIFFLAGS brings the loopback up");
    expect(close(fd) == 0, "close the ioctl socket");
}

static void test_ifnames(void)
{
    char name[IF_NAMESIZE];
    unsigned int lo;

    lo = if_nametoindex("lo");
    expect(lo != 0, "if_nametoindex finds lo");
    memset(name, 0, sizeof name);
    expect(if_indextoname(lo, name) == name && strcmp(name, "lo") == 0,
           "if_indextoname maps the index back to lo");
    errno = 0;
    expect(if_nametoindex("slop-none0") == 0 && errno == ENODEV,
           "if_nametoindex of a missing interface is 0 with ENODEV");
    errno = 0;
    expect(if_nametoindex("abcdefghijklmnop") == 0 && errno == ENODEV,
           "if_nametoindex of a 16-byte name is 0 with ENODEV");
    errno = 0;
    expect(if_nametoindex("") == 0 && errno == ENODEV, "if_nametoindex of \"\" is 0");
    errno = 0;
    expect(if_indextoname(0x7ffffff0U, name) == NULL && errno == ENXIO,
           "if_indextoname of a missing index fails with ENXIO");
    errno = 0;
    expect(if_indextoname(0, name) == NULL && errno == ENXIO,
           "if_indextoname of index 0 fails with ENXIO");
    errno = 0;
    expect(ioctl(-1, SIOCGIFFLAGS, name) == -1 && errno == EBADF, "ioctl on -1 is EBADF");
}

static void loopback4(struct sockaddr_in *addr)
{
    memset(addr, 0, sizeof *addr);
    addr->sin_family = AF_INET;
    addr->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
}

static void test_udp4(void)
{
    struct sockaddr_in a;
    struct sockaddr_in b;
    struct sockaddr_in from;
    socklen_t len;
    int sa = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int sb = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    char buf[16];
    ssize_t n;

    expect(sa >= 0 && sb >= 0, "two IPv4 UDP sockets");
    if (sa < 0 || sb < 0)
        goto out;
    loopback4(&a);
    loopback4(&b);
    expect(bind(sa, (struct sockaddr *)&a, sizeof a) == 0, "bind UDP to 127.0.0.1:0");
    expect(bind(sb, (struct sockaddr *)&b, sizeof b) == 0, "bind second UDP socket");
    len = sizeof a;
    expect(getsockname(sa, (struct sockaddr *)&a, &len) == 0, "getsockname of UDP socket");
    expect(len == sizeof a && a.sin_family == AF_INET && a.sin_port != 0 &&
           a.sin_addr.s_addr == htonl(INADDR_LOOPBACK),
           "getsockname reports family, a chosen port and the address");
    len = sizeof b;
    expect(getsockname(sb, (struct sockaddr *)&b, &len) == 0, "getsockname of second socket");

    expect(sendto(sb, "ping", 4, 0, (struct sockaddr *)&a, sizeof a) == 4,
           "sendto sends a datagram");
    memset(&from, 0, sizeof from);
    len = sizeof from;
    memset(buf, 0, sizeof buf);
    n = recvfrom(sa, buf, sizeof buf, 0, (struct sockaddr *)&from, &len);
    expect(n == 4 && memcmp(buf, "ping", 4) == 0, "recvfrom receives the datagram");
    expect(len == sizeof from && from.sin_port == b.sin_port &&
           from.sin_addr.s_addr == htonl(INADDR_LOOPBACK), "recvfrom reports the sender");

    errno = 0;
    expect(recvfrom(sa, buf, sizeof buf, MSG_DONTWAIT, NULL, NULL) == -1 &&
           errno == EAGAIN, "recvfrom with MSG_DONTWAIT and no data fails with EAGAIN");

    /* A short buffer truncates the datagram; MSG_TRUNC returns its real length. */
    expect(sendto(sb, "0123456789", 10, 0, (struct sockaddr *)&a, sizeof a) == 10,
           "sendto a 10-byte datagram");
    n = recvfrom(sa, buf, 4, MSG_TRUNC, NULL, NULL);
    expect(n == 10 && memcmp(buf, "0123", 4) == 0,
           "recvfrom with MSG_TRUNC returns the full length and the first bytes");

    errno = 0;
    expect(sendto(sb, "x", 1, 0, (struct sockaddr *)&a, 4) == -1 && errno == EINVAL,
           "sendto with a short address length fails with EINVAL");
    errno = 0;
    expect(sendto(-1, "x", 1, 0, (struct sockaddr *)&a, sizeof a) == -1 && errno == EBADF,
           "sendto on -1 fails with EBADF");
    {
        int fds[2];

        if (pipe(fds) == 0) {
            errno = 0;
            expect(sendto(fds[1], "x", 1, 0, NULL, 0) == -1 && errno == ENOTSOCK,
                   "sendto on a pipe fails with ENOTSOCK");
            errno = 0;
            len = sizeof a;
            expect(getsockname(fds[0], (struct sockaddr *)&a, &len) == -1 &&
                   errno == ENOTSOCK, "getsockname on a pipe fails with ENOTSOCK");
            (void)close(fds[0]);
            (void)close(fds[1]);
        } else {
            expect(0, "pipe for the ENOTSOCK checks");
        }
    }
out:
    if (sa >= 0)
        expect(close(sa) == 0, "close first UDP socket");
    if (sb >= 0)
        expect(close(sb) == 0, "close second UDP socket");
}

static void test_msg(void)
{
    struct sockaddr_in a;
    struct sockaddr_in from;
    struct iovec iov[2];
    struct msghdr msg;
    socklen_t len = sizeof a;
    int sa = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int sb = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    char head[3];
    char tail[8];
    ssize_t n;

    expect(sa >= 0 && sb >= 0, "two UDP sockets for sendmsg/recvmsg");
    if (sa < 0 || sb < 0)
        goto out;
    loopback4(&a);
    expect(bind(sa, (struct sockaddr *)&a, sizeof a) == 0 &&
           getsockname(sa, (struct sockaddr *)&a, &len) == 0, "bind the receiver");

    iov[0].iov_base = (void *)"abc";
    iov[0].iov_len = 3;
    iov[1].iov_base = (void *)"defgh";
    iov[1].iov_len = 5;
    memset(&msg, 0, sizeof msg);
    msg.msg_name = &a;
    msg.msg_namelen = sizeof a;
    msg.msg_iov = iov;
    msg.msg_iovlen = 2;
    expect(sendmsg(sb, &msg, 0) == 8, "sendmsg gathers two buffers into one datagram");

    memset(head, 0, sizeof head);
    memset(tail, 0, sizeof tail);
    iov[0].iov_base = head;
    iov[0].iov_len = sizeof head;
    iov[1].iov_base = tail;
    iov[1].iov_len = 3;
    memset(&msg, 0, sizeof msg);
    memset(&from, 0, sizeof from);
    msg.msg_name = &from;
    msg.msg_namelen = sizeof from;
    msg.msg_iov = iov;
    msg.msg_iovlen = 2;
    n = recvmsg(sa, &msg, 0);
    expect(n == 6, "recvmsg fills the buffers it was given");
    expect(memcmp(head, "abc", 3) == 0 && memcmp(tail, "def", 3) == 0,
           "recvmsg scatters the datagram in order");
    expect((msg.msg_flags & MSG_TRUNC) != 0, "recvmsg flags a truncated datagram");
    expect(msg.msg_namelen == sizeof from && from.sin_family == AF_INET,
           "recvmsg reports the sender address");
    errno = 0;
    expect(recvmsg(sa, &msg, MSG_DONTWAIT) == -1 && errno == EAGAIN,
           "recvmsg with no data and MSG_DONTWAIT fails with EAGAIN");
out:
    if (sa >= 0)
        (void)close(sa);
    if (sb >= 0)
        (void)close(sb);
}

static void test_sockopt(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int value = 1;
    socklen_t len = sizeof value;

    expect(fd >= 0, "UDP socket for socket options");
    if (fd < 0)
        return;
    expect(setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &value, sizeof value) == 0,
           "setsockopt SO_BROADCAST");
    value = 0;
    expect(getsockopt(fd, SOL_SOCKET, SO_BROADCAST, &value, &len) == 0 && value == 1 &&
           len == sizeof value, "getsockopt reads SO_BROADCAST back");
    value = 4096;
    expect(setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &value, sizeof value) == 0,
           "setsockopt SO_RCVBUF");
    value = 0;
    len = sizeof value;
    expect(getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &value, &len) == 0 && value >= 4096,
           "getsockopt SO_RCVBUF is at least the requested size");
    len = sizeof value;
    expect(getsockopt(fd, SOL_SOCKET, SO_TYPE, &value, &len) == 0 && value == SOCK_DGRAM,
           "getsockopt SO_TYPE is SOCK_DGRAM");
    len = sizeof value;
    expect(getsockopt(fd, SOL_SOCKET, SO_ERROR, &value, &len) == 0 && value == 0,
           "getsockopt SO_ERROR is 0 on a fresh socket");
    errno = 0;
    expect(setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &value, 1) == -1 && errno == EINVAL,
           "setsockopt with a 1-byte int fails with EINVAL");
    errno = 0;
    len = sizeof value;
    expect(getsockopt(fd, SOL_SOCKET, 9999, &value, &len) == -1 && errno == ENOPROTOOPT,
           "getsockopt of an unknown option fails with ENOPROTOOPT");
    errno = 0;
    expect(setsockopt(-1, SOL_SOCKET, SO_BROADCAST, &value, sizeof value) == -1 &&
           errno == EBADF, "setsockopt on -1 fails with EBADF");
    expect(close(fd) == 0, "close the option socket");
}

static void test_tcp4(void)
{
    struct sockaddr_in addr;
    struct sockaddr_in peer;
    struct sockaddr_in local;
    socklen_t len = sizeof addr;
    int server = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int client = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int conn = -1;
    char buf[8];

    expect(server >= 0 && client >= 0, "two IPv4 TCP sockets");
    if (server < 0 || client < 0)
        goto out;
    loopback4(&addr);
    expect(bind(server, (struct sockaddr *)&addr, sizeof addr) == 0 &&
           listen(server, 1) == 0 &&
           getsockname(server, (struct sockaddr *)&addr, &len) == 0,
           "TCP server listens on 127.0.0.1 with a chosen port");
    expect(connect(client, (struct sockaddr *)&addr, sizeof addr) == 0,
           "TCP client connects over loopback");
    conn = accept4(server, NULL, NULL, SOCK_CLOEXEC);
    expect(conn >= 0, "TCP server accepts");
    len = sizeof peer;
    expect(getpeername(client, (struct sockaddr *)&peer, &len) == 0 &&
           peer.sin_port == addr.sin_port, "getpeername names the server port");
    len = sizeof local;
    expect(getsockname(client, (struct sockaddr *)&local, &len) == 0, "client address");
    len = sizeof peer;
    expect(conn >= 0 && getpeername(conn, (struct sockaddr *)&peer, &len) == 0 &&
           peer.sin_port == local.sin_port, "the server sees the client's port");
    if (conn >= 0) {
        expect(send(client, "tcp!", 4, MSG_NOSIGNAL) == 4, "send over TCP");
        memset(buf, 0, sizeof buf);
        expect(recv(conn, buf, 4, MSG_WAITALL) == 4, "recv over TCP");
        expect(memcmp(buf, "tcp!", 4) == 0, "TCP bytes arrive in order");
    }
    errno = 0;
    len = sizeof peer;
    expect(getpeername(server, (struct sockaddr *)&peer, &len) == -1 && errno == ENOTCONN,
           "getpeername on a listening socket fails with ENOTCONN");
    {
        int refused = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

        /* The server socket is closed below; a fresh port on loopback refuses. */
        if (refused >= 0) {
            struct sockaddr_in none;

            loopback4(&none);
            none.sin_port = htons(1); /* tcpmux: nothing listens on loopback */
            errno = 0;
            expect(connect(refused, (struct sockaddr *)&none, sizeof none) == -1 &&
                   errno == ECONNREFUSED, "connect to a closed port fails with ECONNREFUSED");
            (void)close(refused);
        }
    }
out:
    if (conn >= 0)
        (void)close(conn);
    if (client >= 0)
        (void)close(client);
    if (server >= 0)
        (void)close(server);
}

static void test_udp6(void)
{
    struct sockaddr_in6 a;
    struct sockaddr_in6 from;
    socklen_t len = sizeof a;
    int sa = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int sb = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    char buf[8];
    char text[INET6_ADDRSTRLEN];
    int one = 1;

    expect(sa >= 0 && sb >= 0, "two IPv6 UDP sockets");
    if (sa < 0 || sb < 0)
        goto out;
    expect(setsockopt(sa, IPPROTO_IPV6, IPV6_V6ONLY, &one, sizeof one) == 0,
           "setsockopt IPV6_V6ONLY");
    memset(&a, 0, sizeof a);
    a.sin6_family = AF_INET6;
    a.sin6_addr.s6_addr[15] = 1;
    expect(bind(sa, (struct sockaddr *)&a, sizeof a) == 0 &&
           getsockname(sa, (struct sockaddr *)&a, &len) == 0,
           "bind IPv6 UDP to [::1]:0");
    expect(len == sizeof a && a.sin6_family == AF_INET6 && a.sin6_port != 0,
           "IPv6 getsockname reports family and port");
    expect(inet_ntop(AF_INET6, &a.sin6_addr, text, sizeof text) != NULL &&
           strcmp(text, "::1") == 0, "the bound IPv6 address is ::1");
    expect(sendto(sb, "six", 3, 0, (struct sockaddr *)&a, sizeof a) == 3,
           "sendto over IPv6 loopback");
    len = sizeof from;
    expect(recvfrom(sa, buf, sizeof buf, 0, (struct sockaddr *)&from, &len) == 3 &&
           memcmp(buf, "six", 3) == 0 && from.sin6_family == AF_INET6,
           "recvfrom over IPv6 loopback");
out:
    if (sa >= 0)
        (void)close(sa);
    if (sb >= 0)
        (void)close(sb);
}

/* getrandom(2): the resolver's query IDs and DHCP transaction IDs come from it. */
static void test_getrandom(void)
{
    unsigned char a[32];
    unsigned char b[32];
    unsigned char c[8];
    ssize_t n;

    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    expect(getrandom(a, sizeof a, 0) == (ssize_t)sizeof a, "getrandom fills 32 bytes");
    expect(getrandom(b, sizeof b, 0) == (ssize_t)sizeof b, "getrandom fills 32 more bytes");
    expect(memcmp(a, b, sizeof a) != 0, "two getrandom results differ");
    expect(getrandom(a, 0, 0) == 0, "getrandom of 0 bytes returns 0");
    errno = 0;
    n = getrandom(c, sizeof c, GRND_NONBLOCK);
    expect(n == (ssize_t)sizeof c || (n == -1 && errno == EAGAIN),
           "getrandom with GRND_NONBLOCK fills the buffer or fails with EAGAIN");
    errno = 0;
    expect(getrandom(c, sizeof c, 0x100) == -1 && errno == EINVAL,
           "getrandom with an unknown flag fails with EINVAL");
    errno = 0;
    expect(getrandom(NULL, 4, 0) == -1 && errno == EFAULT,
           "getrandom into a NULL buffer fails with EFAULT");
}

static void test_lookup(void)
{
    struct addrinfo hints = {.ai_socktype = SOCK_STREAM, .ai_flags = AI_NUMERICHOST};
    struct addrinfo *list = NULL;
    expect(getaddrinfo("::1", "443", &hints, &list) == 0 && list &&
           list->ai_family == AF_INET6 && list->ai_protocol == IPPROTO_TCP &&
           list->ai_addrlen == sizeof(struct sockaddr_in6) && !list->ai_next &&
           ((struct sockaddr_in6 *)list->ai_addr)->sin6_port == htons(443) &&
           ((struct sockaddr_in6 *)list->ai_addr)->sin6_addr.s6_addr[15] == 1,
           "numeric IPv6 stream lookup");
    freeaddrinfo(list);
    expect(getaddrinfo("example.invalid", NULL, &hints, &list) == EAI_NONAME && !list &&
           getaddrinfo("127.0.0.1", "65536", &hints, &list) == EAI_SERVICE && !list &&
           *gai_strerror(EAI_SERVICE), "numeric-only lookup rejects names and invalid ports");
    hints.ai_flags = AI_PASSIVE;
    expect(getaddrinfo(NULL, "0", &hints, &list) == 0 && list && list->ai_next &&
           ((struct sockaddr_in *)list->ai_addr)->sin_addr.s_addr == 0 &&
           list->ai_next->ai_family == AF_INET6, "passive wildcard addresses");
    freeaddrinfo(list);
    if (!libc_test_is_init)
        return;
    list = NULL;
    int made = mkdir("/etc", 0755) == 0;
    const char hosts[] = "192.0.2.1 r4.test\n2001:db8::1 r4.test\n";
    int fd = open("/etc/hosts", O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        expect(0, "create guest hosts fixture");
        return;
    }
    hints.ai_flags = 0;
    expect(write(fd, hosts, sizeof hosts - 1) == sizeof hosts - 1 && close(fd) == 0 &&
           getaddrinfo("r4.test", NULL, &hints, &list) == 0 && list &&
           list->ai_family == AF_INET && list->ai_next && list->ai_next->ai_family == AF_INET6 &&
           !list->ai_next->ai_next, "Rust-style stream hints resolve guest hosts in order");
    freeaddrinfo(list);
    expect(unlink("/etc/hosts") == 0 && (!made || rmdir("/etc") == 0), "remove guest hosts");
}

void test_inet(void)
{
    test_lookup();
    test_getrandom();
    test_byte_order();
    test_pton4();
    test_pton6();
    test_ntop();
    if (libc_test_is_init)
        bring_loopback_up();
    test_ifnames();
    test_udp4();
    test_msg();
    test_sockopt();
    test_tcp4();
    test_udp6();
}
