#ifndef SLOPNET_NETLINK_H
#define SLOPNET_NETLINK_H

/*
 * rtnetlink client (Stage 9 #2). Message layouts and constants are Slopinux's own
 * definitions from netlink(7) and rtnetlink(7), in the x86_64 kernel layout; no
 * kernel UAPI header is included (D-006).
 */

#include <stddef.h>
#include <stdint.h>

#include <slopcursor.h>

#define NETLINK_ROUTE 0

#define NLMSG_NOOP  1
#define NLMSG_ERROR 2
#define NLMSG_DONE  3

#define NLM_F_REQUEST 0x1
#define NLM_F_MULTI   0x2
#define NLM_F_ACK     0x4
#define NLM_F_DUMP    0x300
#define NLM_F_REPLACE 0x100
#define NLM_F_EXCL    0x200
#define NLM_F_CREATE  0x400

#define RTM_NEWLINK  16
#define RTM_GETLINK  18
#define RTM_NEWADDR  20
#define RTM_DELADDR  21
#define RTM_GETADDR  22
#define RTM_NEWROUTE 24
#define RTM_DELROUTE 25
#define RTM_GETROUTE 26

#define IFLA_ADDRESS   1
#define IFLA_IFNAME    3
#define IFLA_MTU       4
#define IFLA_OPERSTATE 16

#define IFA_ADDRESS 1
#define IFA_LOCAL   2
#define IFA_LABEL   3

#define RTA_DST      1
#define RTA_OIF      4
#define RTA_GATEWAY  5
#define RTA_PRIORITY 6
#define RTA_PREFSRC  7
#define RTA_TABLE    15

#define RT_TABLE_MAIN 254
#define RTPROT_KERNEL 2
#define RTPROT_BOOT   3
#define RTPROT_STATIC 4
#define RTPROT_DHCP   16
#define RTPROT_RA     9
#define RT_SCOPE_UNIVERSE 0
#define RT_SCOPE_LINK     253
#define RT_SCOPE_HOST     254
#define RTN_UNICAST 1

struct nlmsghdr {
    uint32_t nlmsg_len;
    uint16_t nlmsg_type;
    uint16_t nlmsg_flags;
    uint32_t nlmsg_seq;
    uint32_t nlmsg_pid;
};

struct sockaddr_nl {
    uint16_t nl_family;
    uint16_t nl_pad;
    uint32_t nl_pid;
    uint32_t nl_groups;
};

struct ifinfomsg {
    uint8_t ifi_family;
    uint8_t ifi_pad;
    uint16_t ifi_type;
    int32_t ifi_index;
    uint32_t ifi_flags;
    uint32_t ifi_change;
};

struct ifaddrmsg {
    uint8_t ifa_family;
    uint8_t ifa_prefixlen;
    uint8_t ifa_flags;
    uint8_t ifa_scope;
    uint32_t ifa_index;
};

struct rtmsg {
    uint8_t rtm_family;
    uint8_t rtm_dst_len;
    uint8_t rtm_src_len;
    uint8_t rtm_tos;
    uint8_t rtm_table;
    uint8_t rtm_protocol;
    uint8_t rtm_scope;
    uint8_t rtm_type;
    uint32_t rtm_flags;
};

/* A request under construction; requests are small, so the buffer is fixed. */
struct nlreq {
    _Alignas(4) uint8_t buf[512];
    size_t len;
    int overflow;
};

void nlreq_init(struct nlreq *r, uint16_t type, uint16_t flags);
/* Append the family header (ifinfomsg, ifaddrmsg or rtmsg). */
void nlreq_put(struct nlreq *r, const void *data, size_t len);
void nlreq_attr(struct nlreq *r, uint16_t type, const void *data, size_t len);

/* One message of a reply: its type and the bytes after the netlink header. */
struct nlmsg {
    uint16_t type;
    uint16_t flags;
    struct slop_cursor body;
};

/* Called for each reply message; a negative return stops and is returned. */
typedef int (*nl_msg_fn)(const struct nlmsg *msg, void *ctx);

/*
 * Process one received datagram (pure, no I/O; the fuzz test drives it). Messages
 * whose sequence number or port id differ are ignored. Returns 0 to keep reading,
 * 1 when the reply is complete (NLMSG_DONE, or an acknowledgement), a negative
 * errno from an NLMSG_ERROR, or -EBADMSG for malformed input.
 */
int nl_parse(const void *buf, size_t len, uint32_t seq, uint32_t pid,
             nl_msg_fn fn, void *ctx);

/* One attribute of a family message; nl_attr_next returns 1, 0 at the end or -1. */
struct nlattr {
    uint16_t type;
    struct slop_cursor value;
};
int nl_attr_next(struct slop_cursor *attrs, struct nlattr *out);

struct nl {
    int fd;
    uint32_t pid;
    uint32_t seq;
};

/* Open a NETLINK_ROUTE socket. Returns 0 or a negative errno. */
int nl_open(struct nl *nl);
void nl_close(struct nl *nl);
/*
 * Send a request and read its whole reply. fn sees each data message (NULL for
 * requests that only expect an acknowledgement). Returns 0 or a negative errno.
 */
int nl_talk(struct nl *nl, struct nlreq *r, nl_msg_fn fn, void *ctx);

#endif
