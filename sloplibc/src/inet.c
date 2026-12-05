/*
 * Byte order and Internet address text conversion (POSIX <arpa/inet.h>, Stage 9 #1).
 * Parsing follows RFC 4291 §2.2 (text forms of IPv6 addresses) and the POSIX
 * inet_pton description; output follows RFC 5952 (canonical IPv6 text).
 */

#include <arpa/inet.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

_Static_assert(sizeof(struct sockaddr_in) == 16, "sockaddr_in size");
_Static_assert(sizeof(struct sockaddr_in6) == 28, "sockaddr_in6 size");
_Static_assert(offsetof(struct sockaddr_in6, sin6_scope_id) == 24, "sin6_scope_id offset");
_Static_assert(sizeof(struct sockaddr_storage) == 128, "sockaddr_storage size");
_Static_assert(sizeof(struct msghdr) == 56, "msghdr size");
_Static_assert(offsetof(struct msghdr, msg_flags) == 48, "msg_flags offset");

uint32_t htonl(uint32_t host)
{
    return __builtin_bswap32(host);
}

uint16_t htons(uint16_t host)
{
    return __builtin_bswap16(host);
}

uint32_t ntohl(uint32_t net)
{
    return __builtin_bswap32(net);
}

uint16_t ntohs(uint16_t net)
{
    return __builtin_bswap16(net);
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Exactly "d.d.d.d", each part 0-255 in decimal without leading zeros. */
static int pton4(const char *src, unsigned char *dst)
{
    unsigned char out[4];
    const char *p = src;

    for (int part = 0; part < 4; part++) {
        unsigned int value = 0;
        int digits = 0;

        if (part > 0) {
            if (*p != '.')
                return 0;
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            if (digits > 0 && value == 0)
                return 0; /* leading zero */
            value = value * 10 + (unsigned int)(*p - '0');
            if (++digits > 3 || value > 255)
                return 0;
            p++;
        }
        if (digits == 0)
            return 0;
        out[part] = (unsigned char)value;
    }
    if (*p != '\0')
        return 0;
    memcpy(dst, out, sizeof out);
    return 1;
}

static int pton6(const char *src, unsigned char *dst)
{
    unsigned char buf[16];
    size_t n = 0;
    int gap = -1;
    const char *p = src;

    memset(buf, 0, sizeof buf);
    /* A leading "::" is the only place a colon may start the text. */
    if (*p == ':') {
        if (p[1] != ':')
            return 0;
        p++;
    }
    for (;;) {
        const char *start;
        unsigned int value = 0;
        int digits = 0;
        int h;

        if (*p == ':') {
            /* Second colon of "::": the run of zero groups goes here. */
            if (gap >= 0)
                return 0;
            gap = (int)n;
            p++;
            if (*p == '\0')
                break;
        }
        start = p;
        while ((h = hex_value(*p)) >= 0) {
            if (++digits > 4)
                return 0;
            value = value * 16 + (unsigned int)h;
            p++;
        }
        if (*p == '.') {
            /* A dotted IPv4 part ends the address. */
            if (n + 4 > sizeof buf || pton4(start, buf + n) != 1)
                return 0;
            n += 4;
            break;
        }
        if (digits == 0 || n + 2 > sizeof buf)
            return 0;
        buf[n++] = (unsigned char)(value >> 8);
        buf[n++] = (unsigned char)(value & 0xff);
        if (*p == '\0')
            break;
        if (*p != ':')
            return 0;
        p++;
        if (*p == '\0')
            return 0; /* a single trailing colon */
    }
    if (gap >= 0) {
        size_t tail = n - (size_t)gap;

        if (n == sizeof buf)
            return 0; /* "::" must stand for at least one group */
        memmove(buf + sizeof buf - tail, buf + gap, tail);
        memset(buf + gap, 0, sizeof buf - tail - (size_t)gap);
    } else if (n != sizeof buf) {
        return 0;
    }
    memcpy(dst, buf, sizeof buf);
    return 1;
}

int inet_pton(int af, const char *src, void *dst)
{
    if (af == AF_INET)
        return pton4(src, dst);
    if (af == AF_INET6)
        return pton6(src, dst);
    errno = EAFNOSUPPORT;
    return -1;
}

/* Append text to a bounded buffer; *len tracks the length written so far. */
static void put(char *buf, size_t *len, const char *text)
{
    while (*text != '\0' && *len < INET6_ADDRSTRLEN - 1)
        buf[(*len)++] = *text++;
    buf[*len] = '\0';
}

static void put_decimal(char *buf, size_t *len, unsigned int value)
{
    char digits[4];
    int i = 3;

    digits[3] = '\0';
    do {
        digits[--i] = (char)('0' + value % 10);
        value /= 10;
    } while (value != 0 && i > 0);
    put(buf, len, digits + i);
}

static void ntop4_text(const unsigned char *a, char *buf, size_t *len)
{
    for (int i = 0; i < 4; i++) {
        if (i > 0)
            put(buf, len, ".");
        put_decimal(buf, len, a[i]);
    }
}

static void ntop6_text(const unsigned char *a, char *buf, size_t *len)
{
    static const char hex[] = "0123456789abcdef";
    unsigned int group[8];
    int best = -1;
    int best_len = 0;
    int groups = 8;

    for (int i = 0; i < 8; i++)
        group[i] = ((unsigned int)a[2 * i] << 8) | a[2 * i + 1];
    /* RFC 5952 §4.2: the longest run of two or more zero groups, the first if tied. */
    for (int i = 0; i < 8;) {
        int j = i;

        while (j < 8 && group[j] == 0)
            j++;
        if (j - i > best_len && j - i >= 2) {
            best = i;
            best_len = j - i;
        }
        i = (j == i) ? i + 1 : j;
    }
    /* RFC 5952 §5: an IPv4-mapped address (::ffff:0:0/96) ends in dotted decimal. */
    if (best == 0 && best_len == 5 && group[5] == 0xffff)
        groups = 6;
    for (int i = 0; i < groups; i++) {
        char text[5];
        int t = 0;
        int started = 0;

        if (i == best) {
            put(buf, len, "::");
            i += best_len - 1;
            continue;
        }
        if (i > 0 && i != best + best_len)
            put(buf, len, ":");
        for (int shift = 12; shift >= 0; shift -= 4) {
            unsigned int nibble = (group[i] >> shift) & 0xf;

            if (nibble != 0 || started || shift == 0) {
                text[t++] = hex[nibble];
                started = 1;
            }
        }
        text[t] = '\0';
        put(buf, len, text);
    }
    if (groups == 6) {
        put(buf, len, ":");
        ntop4_text(a + 12, buf, len);
    }
}

const char *inet_ntop(int af, const void *src, char *dst, socklen_t size)
{
    char buf[INET6_ADDRSTRLEN];
    size_t len = 0;

    buf[0] = '\0';
    if (af == AF_INET) {
        ntop4_text(src, buf, &len);
    } else if (af == AF_INET6) {
        ntop6_text(src, buf, &len);
    } else {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    if (len >= size) {
        errno = ENOSPC;
        return NULL;
    }
    memcpy(dst, buf, len + 1);
    return dst;
}
