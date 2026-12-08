#ifndef SLOP_RESOLV_H
#define SLOP_RESOLV_H

/*
 * Host name resolution and TCP connections with a time limit (Stage 9, D-074).
 *
 * slop_resolve() looks a name up in the hosts file first; if that file has any
 * address of the requested family for the name, DNS is not asked. Otherwise it asks
 * the nameservers of resolv.conf: A and/or AAAA queries over UDP with a random ID
 * and port, retried across the servers, and over TCP when a reply is truncated.
 * There are no search domains, no cache, no EDNS and no DNSSEC.
 *
 * Both functions are re-entrant: they keep no static or global state, every buffer
 * is supplied by the caller, and nothing is allocated. They do not read environment
 * variables, so a caller running with privileges cannot be steered through them.
 *
 * The hosts and resolv.conf files must be regular files no larger than 64 KiB and not
 * writable by group or others. A file the caller names in the configuration must
 * also be owned by root or by the effective user. The defaults, /etc/hosts and
 * /etc/resolv.conf, may have any owner: only root can put a file or a symlink there,
 * and on some systems root points resolv.conf at a file that a resolver service
 * writes under its own account (D-084). Anything else is refused with a local error
 * (EINVAL, EFBIG or EACCES). A missing file means no entries. Opening never blocks,
 * so a FIFO in its place cannot hang the caller.
 *
 * Limit (D-086): the defaults are trusted wherever root's entry in /etc leads. Only
 * the file at the end is checked, not the directories on the way to it. Root must
 * therefore not point /etc/hosts or /etc/resolv.conf, directly or through a chain of
 * symlinks, at a path where any directory (including those of the symlinks on the
 * way) can be written by ordinary users, such as /tmp. If root does and the target
 * is missing (removed by a temp cleaner, or not yet created after a reboot), any user
 * can create a file or directory under that name, or a symlink to a mode 0644 file
 * of their own, and every lookup on the system, root's included, then uses that
 * user's hosts entries or nameservers. systemd-resolved's layout is not affected:
 * /run/systemd/resolve can be written only by the service's own account.
 */

#include <stddef.h>
#include <stdint.h>

/* An IPv4 (4 bytes used) or IPv6 address with its family (AF_INET or AF_INET6). */
struct slop_addr {
    int family;
    uint8_t bytes[16];
};

enum slop_resolve_status {
    SLOP_RESOLVE_FOUND = 0,       /* at least one address */
    SLOP_RESOLVE_NO_NAME,         /* the name does not exist (NXDOMAIN) */
    SLOP_RESOLVE_NO_DATA,         /* the name exists but has no address of the family */
    SLOP_RESOLVE_SERVER_FAILURE,  /* the servers answered with an error or bad replies */
    SLOP_RESOLVE_NO_REPLY,        /* no server answered in time */
    SLOP_RESOLVE_NO_SERVERS,      /* resolv.conf names no usable nameserver */
    SLOP_RESOLVE_BAD_NAME,        /* not an address and not a valid host name */
    SLOP_RESOLVE_LOCAL_ERROR,     /* a local failure; `error` in the result says which */
};

/* Where to look; NULL fields and a zero port take the defaults. A path given here,
 * even one that spells a default, is a file the caller names (see above). */
struct slop_resolve_config {
    const char *hosts_path;   /* default /etc/hosts */
    const char *resolv_path;  /* default /etc/resolv.conf */
    unsigned int port;        /* default 53 */
};

/* The name the addresses belong to after CNAMEs, without the final dot. */
#define SLOP_RESOLVE_NAME_MAX 254

struct slop_resolve_result {
    size_t count;                       /* addresses stored */
    char canonical[SLOP_RESOLVE_NAME_MAX]; /* "" unless DNS followed a CNAME */
    int error;                          /* errno for SLOP_RESOLVE_LOCAL_ERROR, else 0 */
};

/* Working memory for one call: room for the largest DNS reply over TCP. */
struct slop_resolve_buffer {
    uint8_t message[65535];
};

/*
 * Resolve `name` into at most `max` addresses of `family` (AF_INET, AF_INET6 or
 * AF_UNSPEC for both) in `addrs`. A numeric address is returned as it is. From the
 * hosts file addresses come in file order; from DNS, IPv4 before IPv6.
 *
 * `timeout_ms` bounds the whole call; 0 leaves only the per-query timeout and
 * attempt count of resolv.conf (`options timeout:N attempts:N`, default 5 s and 2).
 * `config` may be NULL. Every result field is set; SLOP_RESOLVE_FOUND means count > 0.
 */
enum slop_resolve_status slop_resolve(const struct slop_resolve_config *config,
                                      const char *name, int family, int timeout_ms,
                                      struct slop_addr *addrs, size_t max,
                                      struct slop_resolve_result *result,
                                      struct slop_resolve_buffer *buffer);

/* A fixed English text for each status, e.g. "no such name". Never NULL. */
const char *slop_resolve_text(enum slop_resolve_status status);

/* The nameservers of a resolv.conf file, as slop_resolve() reads them. */
#define SLOP_RESOLVE_MAX_SERVERS 3

struct slop_resolv_conf {
    int count;
    struct slop_addr server[SLOP_RESOLVE_MAX_SERVERS];
    int timeout_ms;  /* per query */
    int attempts;    /* rounds over all servers */
};

/* Read `path` (NULL: /etc/resolv.conf, which may have any owner; see above). 0 (a
 * missing file gives no servers) or a negative errno. */
int slop_resolv_conf_read(const char *path, struct slop_resolv_conf *conf);

/*
 * Open a TCP connection to `host` (a numeric address or a name for slop_resolve)
 * and `port` (1-65535). Every resolved address, IPv4 and IPv6, is tried in order
 * until one connects. `timeout_ms` (above 0) bounds the whole call: each address gets
 * an equal share of the time that is left, so one silent address cannot use it all.
 *
 * Returns a connected, blocking, close-on-exec socket, or a negative errno: the
 * last connect error, -ETIMEDOUT, or for a name that did not resolve -ENOENT (no such
 * name or no address, or no nameservers), -EAGAIN (server failure), -ETIMEDOUT (no
 * reply), -EINVAL (bad name or argument), or the local error. `status`, if not NULL,
 * gets the resolution result.
 *
 * `timeout_ms` bounds the connect only. The socket that is returned has no time
 * limit of its own: a read() or write() on it can wait forever on a peer that stops
 * answering. A caller that must not hang waits with poll() before each read and
 * write (and sends with MSG_DONTWAIT, since a blocking write of more than the socket
 * buffer holds waits for the peer even after poll() reported room), or sets
 * SO_RCVTIMEO and SO_SNDTIMEO with setsockopt(). docs/slopnet/README.md shows the first way.
 */
int slop_tcp_connect(const struct slop_resolve_config *config, const char *host,
                     unsigned int port, int timeout_ms,
                     enum slop_resolve_status *status,
                     struct slop_resolve_buffer *buffer);

/* The same for addresses already resolved: tried in order with the same rules. The
 * socket has no I/O time limit either. */
int slop_tcp_connect_addrs(const struct slop_addr *addrs, size_t count,
                           unsigned int port, int timeout_ms);

#endif
