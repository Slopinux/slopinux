/* DHCPv4 message building and parsing (RFC 2131 §2-3, RFC 2132; D-069). */

#include <string.h>

#include <slopcursor.h>
#include "dhcp.h"

#define BOOTREQUEST 1
#define BOOTREPLY   2
#define HTYPE_ETHER 1
#define FLAG_BROADCAST 0x8000
#define BOOTP_MIN_LEN 300  /* some servers drop shorter requests (RFC 1542 §3.1.1) */

#define OPT_PAD        0
#define OPT_MASK       1
#define OPT_ROUTER     3
#define OPT_DNS        6
#define OPT_REQUESTED  50
#define OPT_LEASE      51
#define OPT_TYPE       53
#define OPT_SERVER     54
#define OPT_PARAMS     55
#define OPT_MAX_SIZE   57
#define OPT_T1         58
#define OPT_T2         59
#define OPT_END        255

static const uint8_t cookie[4] = { 99, 130, 83, 99 };

static size_t put_opt(uint8_t *buf, size_t pos, uint8_t code, const void *data, uint8_t len)
{
    buf[pos++] = code;
    buf[pos++] = len;
    memcpy(buf + pos, data, len);
    return pos + len;
}

size_t dhcp_build(uint8_t *buf, size_t size, uint8_t type, uint32_t xid,
                  const uint8_t mac[6], uint16_t secs, const uint8_t *ciaddr,
                  const uint8_t *requested, const uint8_t *server)
{
    static const uint8_t params[] = { OPT_MASK, OPT_ROUTER, OPT_DNS, OPT_LEASE, OPT_T1,
                                      OPT_T2 };
    const uint8_t max_size[2] = { DHCP_MAX_LEN >> 8, DHCP_MAX_LEN & 0xff };
    size_t pos;

    if (size < DHCP_MAX_LEN)
        return 0;
    memset(buf, 0, DHCP_MAX_LEN);
    buf[0] = BOOTREQUEST;
    buf[1] = HTYPE_ETHER;
    buf[2] = 6;
    buf[4] = (uint8_t)(xid >> 24);
    buf[5] = (uint8_t)(xid >> 16);
    buf[6] = (uint8_t)(xid >> 8);
    buf[7] = (uint8_t)xid;
    buf[8] = (uint8_t)(secs >> 8);
    buf[9] = (uint8_t)secs;
    /* Without an address the reply cannot be unicast to us: ask for a broadcast. */
    if (ciaddr == NULL)
        buf[10] = FLAG_BROADCAST >> 8;
    else
        memcpy(buf + 12, ciaddr, 4);
    memcpy(buf + 28, mac, 6);
    memcpy(buf + DHCP_FIXED, cookie, 4);
    pos = DHCP_FIXED + 4;
    pos = put_opt(buf, pos, OPT_TYPE, &type, 1);
    if (requested != NULL)
        pos = put_opt(buf, pos, OPT_REQUESTED, requested, 4);
    if (server != NULL)
        pos = put_opt(buf, pos, OPT_SERVER, server, 4);
    pos = put_opt(buf, pos, OPT_PARAMS, params, sizeof params);
    pos = put_opt(buf, pos, OPT_MAX_SIZE, max_size, 2);
    buf[pos++] = OPT_END;
    return pos < BOOTP_MIN_LEN ? BOOTP_MIN_LEN : pos;
}

/* Netmask to prefix length; -1 if the mask is not contiguous. */
static int mask_prefix(const uint8_t m[4])
{
    uint32_t mask = ((uint32_t)m[0] << 24) | ((uint32_t)m[1] << 16) |
                    ((uint32_t)m[2] << 8) | m[3];
    int prefix = 0;

    while (prefix < 32 && (mask & (0x80000000U >> prefix)))
        prefix++;
    if (prefix < 32 && (mask << prefix) != 0)
        return -1;
    return prefix;
}

/* Bit i set once option i was seen: only the first copy of an option counts. */
struct seen {
    uint32_t bits[8];
};

static int first_time(struct seen *s, uint8_t code)
{
    uint32_t bit = 1U << (code & 31);

    if (s->bits[code >> 5] & bit)
        return 0;
    s->bits[code >> 5] |= bit;
    return 1;
}

/* One option's value. 0, or -1 if a known option has a malformed length or value. */
static int take_option(struct dhcp_msg *msg, uint8_t code, struct slop_cursor *v)
{
    size_t len = v->len;

    switch (code) {
    case OPT_TYPE:
        if (len != 1)
            return -1;
        msg->type = slop_cur_u8(v);
        break;
    case OPT_SERVER:
        if (len != 4)
            return -1;
        slop_cur_bytes(v, msg->server, 4);
        msg->have_server = 1;
        break;
    case OPT_MASK: {
        uint8_t m[4];

        if (len != 4)
            return -1;
        slop_cur_bytes(v, m, 4);
        msg->prefix = mask_prefix(m);
        if (msg->prefix < 0)
            return -1;
        break;
    }
    case OPT_ROUTER:
        if (len < 4 || len % 4 != 0)
            return -1;
        slop_cur_bytes(v, msg->router, 4);
        msg->have_router = 1;
        break;
    case OPT_DNS:
        if (len < 4 || len % 4 != 0)
            return -1;
        while (slop_cur_left(v) >= 4 && msg->ndns < DHCP_MAX_DNS)
            slop_cur_bytes(v, msg->dns[msg->ndns++], 4);
        break;
    case OPT_LEASE:
    case OPT_T1:
    case OPT_T2: {
        uint32_t value;

        if (len != 4)
            return -1;
        value = slop_cur_be32(v);
        if (code == OPT_LEASE)
            msg->lease = value;
        else if (code == OPT_T1)
            msg->t1 = value;
        else
            msg->t2 = value;
        break;
    }
    default:
        break; /* unknown, or overload (52), which is not supported */
    }
    return v->failed ? -1 : 0;
}

enum dhcp_parse_result dhcp_parse(const uint8_t *buf, size_t len, uint32_t xid,
                                  const uint8_t mac[6], struct dhcp_msg *msg)
{
    struct slop_cursor c;
    struct seen seen;
    uint8_t op;
    uint8_t htype;
    uint8_t hlen;
    uint8_t chaddr[6];
    uint8_t magic[4];

    memset(msg, 0, sizeof *msg);
    memset(&seen, 0, sizeof seen);
    msg->prefix = -1;
    slop_cur_init(&c, buf, len);
    op = slop_cur_u8(&c);
    htype = slop_cur_u8(&c);
    hlen = slop_cur_u8(&c);
    (void)slop_cur_u8(&c); /* hops */
    msg->xid = slop_cur_be32(&c);
    slop_cur_skip(&c, 2 + 2 + 4);        /* secs, flags, ciaddr */
    slop_cur_bytes(&c, msg->yiaddr, 4);
    slop_cur_skip(&c, 4 + 4);            /* siaddr, giaddr */
    slop_cur_bytes(&c, chaddr, 6);
    slop_cur_skip(&c, 10 + 64 + 128);    /* chaddr padding, sname, file */
    slop_cur_bytes(&c, magic, 4);
    if (c.failed)
        return DHCP_BAD;
    if (op != BOOTREPLY || htype != HTYPE_ETHER || hlen != 6 || msg->xid != xid ||
        memcmp(chaddr, mac, 6) != 0)
        return DHCP_NOT_OURS;
    if (memcmp(magic, cookie, 4) != 0)
        return DHCP_BAD;
    while (slop_cur_left(&c) > 0) {
        uint8_t code = slop_cur_u8(&c);
        uint8_t olen;
        struct slop_cursor value;

        if (code == OPT_PAD)
            continue;
        if (code == OPT_END)
            break;
        olen = slop_cur_u8(&c);
        value = slop_cur_sub(&c, olen);
        if (c.failed)
            return DHCP_BAD;
        if (first_time(&seen, code) && take_option(msg, code, &value) < 0)
            return DHCP_BAD;
    }
    /* A missing END option is tolerated: the options simply end with the datagram. */
    if (msg->type == 0)
        return DHCP_BAD; /* a plain BOOTP reply */
    return DHCP_OK;
}
