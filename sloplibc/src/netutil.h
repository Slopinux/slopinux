#ifndef SLOP_NETUTIL_H
#define SLOP_NETUTIL_H

/* Helpers shared by the resolver and slop_tcp_connect (internal to sloplibc). */

#include <slopresolv.h>
#include <sys/socket.h>

/* No deadline: a time far beyond any real one. */
#define SLOP_NO_DEADLINE 0x7fffffffffffffffLL

/* Milliseconds on the monotonic clock. */
long long slop_now_ms(void);

/* Wait for events on fd until deadline (slop_now_ms() time). 1 ready, 0 timed out,
 * or a negative errno. EINTR is retried. */
int slop_wait_fd(int fd, short events, long long deadline);

/* Parse a numeric IPv4 or IPv6 address. 0 or -1. */
int slop_addr_parse(const char *text, struct slop_addr *addr);

/* The socket address for addr and port; returns its length (0 for a bad family). */
socklen_t slop_addr_sockaddr(const struct slop_addr *addr, unsigned int port,
                             struct sockaddr_storage *out);

#endif
