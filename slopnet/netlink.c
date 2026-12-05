/*
 * rtnetlink requests and reply parsing (Stage 9 #2). The kernel is the peer, but
 * replies are still parsed through bounds-checked cursors (D-069): every length
 * field is checked against the bytes actually received.
 */

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "netlink.h"

_Static_assert(sizeof(struct nlmsghdr) == 16, "nlmsghdr size");
_Static_assert(sizeof(struct sockaddr_nl) == 12, "sockaddr_nl size");
_Static_assert(sizeof(struct ifinfomsg) == 16, "ifinfomsg size");
_Static_assert(sizeof(struct ifaddrmsg) == 8, "ifaddrmsg size");
_Static_assert(sizeof(struct rtmsg) == 12, "rtmsg size");

#define NL_ALIGN(n) (((n) + 3U) & ~(size_t)3U)
#define NL_TIMEOUT_MS 5000
#define NL_RECV_SIZE 32768

static void set_len(struct nlreq *r)
{
    uint32_t len = (uint32_t)r->len;

    memcpy(r->buf, &len, sizeof len);
}

void nlreq_init(struct nlreq *r, uint16_t type, uint16_t flags)
{
    struct nlmsghdr h;

    memset(r, 0, sizeof *r);
    memset(&h, 0, sizeof h);
    h.nlmsg_type = type;
    h.nlmsg_flags = (uint16_t)(flags | NLM_F_REQUEST);
    memcpy(r->buf, &h, sizeof h);
    r->len = sizeof h;
    set_len(r);
}

static void append(struct nlreq *r, const void *data, size_t len)
{
    size_t padded = NL_ALIGN(len);

    if (r->overflow || padded > sizeof r->buf - r->len) {
        r->overflow = 1;
        return;
    }
    if (len > 0)
        memcpy(r->buf + r->len, data, len);
    memset(r->buf + r->len + len, 0, padded - len);
    r->len += padded;
    set_len(r);
}

void nlreq_put(struct nlreq *r, const void *data, size_t len)
{
    append(r, data, len);
}

void nlreq_attr(struct nlreq *r, uint16_t type, const void *data, size_t len)
{
    uint16_t head[2];

    if (len > 0xffff - 4) {
        r->overflow = 1;
        return;
    }
    head[0] = (uint16_t)(len + 4);
    head[1] = type;
    if (r->overflow || NL_ALIGN(len) + 4 > sizeof r->buf - r->len) {
        r->overflow = 1;
        return;
    }
    append(r, head, sizeof head);
    /* The 4-byte header is already aligned, so the value follows directly. */
    append(r, data, len);
}

int nl_attr_next(struct slop_cursor *attrs, struct nlattr *out)
{
    uint16_t len;
    size_t left = slop_cur_left(attrs);

    if (attrs->failed)
        return -1;
    if (left == 0)
        return 0;
    if (left < 4)
        return -1;
    len = slop_cur_ne16(attrs);
    out->type = slop_cur_ne16(attrs);
    if (len < 4 || (size_t)len - 4 > slop_cur_left(attrs))
        return -1;
    out->value = slop_cur_sub(attrs, (size_t)len - 4);
    /* Skip padding; the last attribute's padding may be cut off by the message. */
    left = slop_cur_left(attrs);
    slop_cur_skip(attrs, NL_ALIGN(len) - len < left ? NL_ALIGN(len) - len : left);
    return out->value.failed ? -1 : 1;
}

int nl_parse(const void *buf, size_t len, uint32_t seq, uint32_t pid,
             nl_msg_fn fn, void *ctx)
{
    struct slop_cursor c;

    slop_cur_init(&c, buf, len);
    while (slop_cur_left(&c) > 0) {
        struct nlmsghdr h;
        struct nlmsg msg;
        size_t body_len;
        size_t pad;

        if (slop_cur_left(&c) < sizeof h)
            return -EBADMSG;
        h.nlmsg_len = slop_cur_ne32(&c);
        h.nlmsg_type = slop_cur_ne16(&c);
        h.nlmsg_flags = slop_cur_ne16(&c);
        h.nlmsg_seq = slop_cur_ne32(&c);
        h.nlmsg_pid = slop_cur_ne32(&c);
        if (h.nlmsg_len < sizeof h || h.nlmsg_len - sizeof h > slop_cur_left(&c))
            return -EBADMSG;
        body_len = h.nlmsg_len - sizeof h;
        msg.type = h.nlmsg_type;
        msg.flags = h.nlmsg_flags;
        msg.body = slop_cur_sub(&c, body_len);
        pad = NL_ALIGN(h.nlmsg_len) - h.nlmsg_len;
        slop_cur_skip(&c, pad < slop_cur_left(&c) ? pad : slop_cur_left(&c));
        if (msg.body.failed)
            return -EBADMSG;
        if (h.nlmsg_seq != seq || h.nlmsg_pid != pid)
            continue; /* not a reply to this request */
        if (h.nlmsg_type == NLMSG_DONE)
            return 1;
        if (h.nlmsg_type == NLMSG_NOOP)
            continue;
        if (h.nlmsg_type == NLMSG_ERROR) {
            int32_t error;
            uint32_t raw = slop_cur_ne32(&msg.body);

            if (msg.body.failed)
                return -EBADMSG;
            memcpy(&error, &raw, sizeof error);
            if (error > 0 || error < -4095)
                return -EBADMSG;
            return error == 0 ? 1 : error;
        }
        if (h.nlmsg_type < 16)
            return -EBADMSG; /* reserved control types other than the three above */
        if (fn != NULL) {
            int ret = fn(&msg, ctx);

            if (ret < 0)
                return ret;
        }
        if ((h.nlmsg_flags & NLM_F_MULTI) == 0)
            return 1; /* a single-message reply is complete */
    }
    return 0;
}

int nl_open(struct nl *nl)
{
    struct sockaddr_nl addr;
    socklen_t len = sizeof addr;
    int fd;

    nl->fd = -1;
    fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0)
        return -errno;
    memset(&addr, 0, sizeof addr);
    addr.nl_family = AF_NETLINK;
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0 ||
        getsockname(fd, (struct sockaddr *)&addr, &len) < 0) {
        int saved = errno;

        (void)close(fd);
        return -saved;
    }
    nl->fd = fd;
    nl->pid = addr.nl_pid;
    nl->seq = 1;
    return 0;
}

void nl_close(struct nl *nl)
{
    if (nl->fd >= 0)
        (void)close(nl->fd);
    nl->fd = -1;
}

int nl_talk(struct nl *nl, struct nlreq *r, nl_msg_fn fn, void *ctx)
{
    static _Alignas(4) uint8_t reply[NL_RECV_SIZE];
    struct sockaddr_nl kernel;
    uint32_t seq;

    if (r->overflow)
        return -EMSGSIZE;
    seq = nl->seq++;
    memcpy(r->buf + offsetof(struct nlmsghdr, nlmsg_seq), &seq, sizeof seq);
    memset(&kernel, 0, sizeof kernel);
    kernel.nl_family = AF_NETLINK;
    if (sendto(nl->fd, r->buf, r->len, 0, (struct sockaddr *)&kernel, sizeof kernel) < 0)
        return -errno;
    for (;;) {
        struct pollfd pfd;
        struct sockaddr_nl from;
        socklen_t from_len = sizeof from;
        ssize_t n;
        int ret;

        pfd.fd = nl->fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        ret = poll(&pfd, 1, NL_TIMEOUT_MS);
        if (ret < 0)
            return -errno;
        if (ret == 0)
            return -ETIMEDOUT;
        n = recvfrom(nl->fd, reply, sizeof reply, MSG_TRUNC, (struct sockaddr *)&from,
                     &from_len);
        if (n < 0)
            return -errno;
        if ((size_t)n > sizeof reply)
            return -EMSGSIZE;
        if (from.nl_pid != 0)
            continue; /* only the kernel answers requests */
        ret = nl_parse(reply, (size_t)n, seq, nl->pid, fn, ctx);
        if (ret != 0)
            return ret < 0 ? ret : 0;
    }
}
