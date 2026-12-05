/*
 * DHCPv4 client state machine (RFC 2131 §4.4, figure 5; Stage 9 #8). Pure: time comes
 * in as `now` (milliseconds on a monotonic clock) and every effect goes out through a
 * struct dhcp_action. Retransmission follows §4.1: 4 s, doubled up to 64 s, without
 * the optional random jitter. While RENEWING or REBINDING a request is repeated after
 * half the time left until T2 or the lease end, but not sooner than 60 s.
 */


#include <string.h>

#include "dhcp.h"

#define FIRST_BACKOFF_MS 4000LL
#define MAX_BACKOFF_MS 64000LL
#define MIN_RENEW_RETRY_MS 60000LL
#define REQUEST_TRIES 4
#define NAK_DELAY_MS 4000LL
#define NEVER 0x7fffffffffffffffLL

const char *dhcp_state_name(enum dhcp_state s)
{
    switch (s) {
    case DHCP_INIT: return "init";
    case DHCP_SELECTING: return "selecting";
    case DHCP_REQUESTING: return "requesting";
    case DHCP_BOUND: return "bound";
    case DHCP_RENEWING: return "renewing";
    case DHCP_REBINDING: return "rebinding";
    }
    return "?";
}

void dhcp_start(struct dhcp_client *c, const uint8_t mac[6], uint32_t xid, long long now)
{
    memset(c, 0, sizeof *c);
    memcpy(c->mac, mac, 6);
    c->xid = xid;
    c->state = DHCP_INIT;
    c->wake_ms = now;
}

void dhcp_set_xid(struct dhcp_client *c, uint32_t xid)
{
    c->xid = xid;
}

static long long backoff(int tries)
{
    long long ms = FIRST_BACKOFF_MS;

    for (int i = 1; i < tries && ms < MAX_BACKOFF_MS; i++)
        ms *= 2;
    return ms < MAX_BACKOFF_MS ? ms : MAX_BACKOFF_MS;
}

static uint16_t secs_since(const struct dhcp_client *c, long long now)
{
    long long s = (now - c->start_ms) / 1000;

    return s < 0 ? 0 : s > 0xffff ? 0xffff : (uint16_t)s;
}

/* Lease deadlines as absolute times; NEVER for an infinite lease. */
static long long at(const struct dhcp_client *c, uint32_t seconds)
{
    if (seconds == DHCP_INFINITE)
        return NEVER;
    return c->bound_ms + (long long)seconds * 1000LL;
}

static int usable_unicast(const uint8_t a[4])
{
    if (a[0] == 0 || a[0] == 127 || a[0] >= 224)
        return 0; /* this network, loopback, multicast, reserved and broadcast */
    return 1;
}

/* Turn an OFFER or ACK into a lease; 0, or -1 if it is not usable. */
static int lease_from(const struct dhcp_msg *m, struct dhcp_lease *l)
{
    memset(l, 0, sizeof *l);
    if (!usable_unicast(m->yiaddr) || !m->have_server || m->lease == 0)
        return -1;
    memcpy(l->addr, m->yiaddr, 4);
    memcpy(l->server, m->server, 4);
    if (m->prefix >= 1)
        l->prefix = m->prefix;
    else if (m->prefix == 0)
        return -1;
    else /* no subnet mask: the address class decides (RFC 2131 §4.3.1 leaves it open) */
        l->prefix = m->yiaddr[0] < 128 ? 8 : m->yiaddr[0] < 192 ? 16 : 24;
    if (m->have_router && usable_unicast(m->router)) {
        l->have_router = 1;
        memcpy(l->router, m->router, 4);
    }
    l->ndns = m->ndns;
    memcpy(l->dns, m->dns, sizeof l->dns);
    l->lease = m->lease;
    if (m->lease == DHCP_INFINITE) {
        l->t1 = l->t2 = DHCP_INFINITE;
        return 0;
    }
    /* Defaults 0.5 and 0.875 of the lease (§4.4.5); use the server's only if ordered. */
    l->t1 = m->lease / 2;
    l->t2 = (uint32_t)((uint64_t)m->lease * 7 / 8);
    if (m->t1 != 0 && m->t2 != 0 && m->t1 < m->t2 && m->t2 < m->lease) {
        l->t1 = m->t1;
        l->t2 = m->t2;
    } else if (m->t1 != 0 && m->t2 == 0 && m->t1 < l->t2) {
        l->t1 = m->t1;
    } else if (m->t2 != 0 && m->t1 == 0 && m->t2 < m->lease && l->t1 < m->t2) {
        l->t2 = m->t2;
    }
    return 0;
}

static void send_msg(struct dhcp_client *c, long long now, struct dhcp_action *a,
                     uint8_t type, const uint8_t *ciaddr, const uint8_t *requested,
                     const uint8_t *server, int broadcast)
{
    a->len = dhcp_build(a->buf, sizeof a->buf, type, c->xid, c->mac, secs_since(c, now),
                        ciaddr, requested, server);
    a->send = a->len > 0;
    a->broadcast = broadcast;
}

static void send_discover(struct dhcp_client *c, long long now, struct dhcp_action *a)
{
    send_msg(c, now, a, DHCPDISCOVER, NULL, NULL, NULL, 1);
    c->tries++;
    c->wake_ms = now + backoff(c->tries);
}

static void send_select_request(struct dhcp_client *c, long long now, struct dhcp_action *a)
{
    send_msg(c, now, a, DHCPREQUEST, NULL, c->offer.addr, c->offer.server, 1);
    c->tries++;
    c->wake_ms = now + backoff(c->tries);
}

/* Repeat after half the time left until `deadline`, at least 60 s, at most deadline. */
static long long renew_retry(long long now, long long deadline)
{
    long long wait;

    if (deadline == NEVER)
        return NEVER;
    wait = (deadline - now) / 2;
    if (wait < MIN_RENEW_RETRY_MS)
        wait = MIN_RENEW_RETRY_MS;
    return now + wait < deadline ? now + wait : deadline;
}

static void restart(struct dhcp_client *c, long long now, long long delay,
                    struct dhcp_action *a)
{
    if (c->have_lease) {
        a->remove = 1;
        a->removed = c->lease;
        c->have_lease = 0;
    }
    c->state = DHCP_INIT;
    c->tries = 0;
    c->wake_ms = now + delay;
}

static void bind_lease(struct dhcp_client *c, long long now, const struct dhcp_lease *l,
                       struct dhcp_action *a)
{
    /* A new address replaces the old one; the same address is only refreshed. */
    if (c->have_lease && memcmp(c->lease.addr, l->addr, 4) != 0) {
        a->remove = 1;
        a->removed = c->lease;
    }
    c->lease = *l;
    c->have_lease = 1;
    c->bound_ms = now;
    c->state = DHCP_BOUND;
    c->tries = 0;
    c->wake_ms = at(c, c->lease.t1);
    a->apply = 1;
}

void dhcp_tick(struct dhcp_client *c, long long now, struct dhcp_action *a)
{
    memset(a, 0, sizeof *a);
    if (now < c->wake_ms)
        return;
    switch (c->state) {
    case DHCP_INIT:
        c->state = DHCP_SELECTING;
        c->tries = 0;
        c->start_ms = now;
        send_discover(c, now, a);
        break;
    case DHCP_SELECTING:
        send_discover(c, now, a);
        break;
    case DHCP_REQUESTING:
        if (c->tries >= REQUEST_TRIES) {
            restart(c, now, 0, a);
            break;
        }
        send_select_request(c, now, a);
        break;
    case DHCP_BOUND:
        c->state = DHCP_RENEWING;
        c->start_ms = now;
        /* The first renewal goes out now. */
        __attribute__((fallthrough));
    case DHCP_RENEWING:
        if (now >= at(c, c->lease.t2)) {
            c->state = DHCP_REBINDING;
            send_msg(c, now, a, DHCPREQUEST, c->lease.addr, NULL, NULL, 1);
            c->wake_ms = renew_retry(now, at(c, c->lease.lease));
            break;
        }
        send_msg(c, now, a, DHCPREQUEST, c->lease.addr, NULL, NULL, 0);
        c->wake_ms = renew_retry(now, at(c, c->lease.t2));
        break;
    case DHCP_REBINDING:
        if (now >= at(c, c->lease.lease)) {
            restart(c, now, 0, a); /* the lease is over: give the address up */
            break;
        }
        send_msg(c, now, a, DHCPREQUEST, c->lease.addr, NULL, NULL, 1);
        c->wake_ms = renew_retry(now, at(c, c->lease.lease));
        break;
    }
}

void dhcp_receive(struct dhcp_client *c, long long now, const uint8_t *buf, size_t len,
                  struct dhcp_action *a)
{
    struct dhcp_msg m;
    struct dhcp_lease l;

    memset(a, 0, sizeof *a);
    if (c->state == DHCP_INIT || c->state == DHCP_BOUND)
        return;
    if (dhcp_parse(buf, len, c->xid, c->mac, &m) != DHCP_OK)
        return;
    switch (c->state) {
    case DHCP_SELECTING:
        /* The first usable offer wins (§4.4.1 allows any choice). */
        if (m.type != DHCPOFFER || lease_from(&m, &l) < 0)
            return;
        c->offer = l;
        c->state = DHCP_REQUESTING;
        c->tries = 0;
        send_select_request(c, now, a);
        return;
    case DHCP_REQUESTING:
        if (!m.have_server || memcmp(m.server, c->offer.server, 4) != 0)
            return; /* another server's answer: not the one we asked */
        if (m.type == DHCPNAK) {
            restart(c, now, NAK_DELAY_MS, a);
            return;
        }
        if (m.type != DHCPACK || lease_from(&m, &l) < 0)
            return;
        bind_lease(c, now, &l, a);
        return;
    case DHCP_RENEWING:
    case DHCP_REBINDING:
        /* While renewing only the leasing server may answer; rebinding, any server. */
        if (c->state == DHCP_RENEWING &&
            (!m.have_server || memcmp(m.server, c->lease.server, 4) != 0))
            return;
        if (m.type == DHCPNAK) {
            restart(c, now, NAK_DELAY_MS, a);
            return;
        }
        if (m.type != DHCPACK || lease_from(&m, &l) < 0)
            return;
        bind_lease(c, now, &l, a);
        return;
    default:
        return;
    }
}
