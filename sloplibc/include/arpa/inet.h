#ifndef SLOP_ARPA_INET_H
#define SLOP_ARPA_INET_H

/* Text and byte-order conversion of Internet addresses (POSIX <arpa/inet.h>). */

#include <netinet/in.h>

/*
 * inet_pton: AF_INET takes exactly four decimal parts 0-255 without leading zeros
 * (no octal or hex, no shortened forms); AF_INET6 takes the RFC 4291 §2.2 forms,
 * including "::" and a trailing dotted IPv4 part. Returns 1, 0 for malformed text,
 * or -1 with errno EAFNOSUPPORT.
 * inet_ntop: RFC 5952 canonical text. Returns dst, or NULL with errno ENOSPC or
 * EAFNOSUPPORT.
 */
int inet_pton(int af, const char *src, void *dst);
const char *inet_ntop(int af, const void *src, char *dst, socklen_t size);

#endif
