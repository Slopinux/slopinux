/* Helpers shared by the slopnet commands. */

#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "slopnet.h"

void net_error(const char *format, ...)
{
    va_list ap;

    (void)fputs("slopnet: ", stderr);
    va_start(ap, format);
    (void)vfprintf(stderr, format, ap);
    va_end(ap);
    (void)fputc('\n', stderr);
}

int net_flush_stdout(void)
{
    /* Line-buffered output may already have failed inside printf, so check the
     * stream's error flag as well as the final flush. */
    if (fflush(stdout) != 0 || ferror(stdout)) {
        net_error("write: %s", strerror(errno != 0 ? errno : EIO));
        return NET_FAIL;
    }
    return NET_OK;
}

int net_usage(const char *usage)
{
    (void)fprintf(stderr, "usage: slopnet %s\n", usage);
    return NET_USAGE;
}

size_t net_addr_len(int family)
{
    return family == AF_INET6 ? 16 : 4;
}

int net_parse_addr(const char *text, struct slop_addr *addr)
{
    memset(addr, 0, sizeof *addr);
    if (inet_pton(AF_INET, text, addr->bytes) == 1) {
        addr->family = AF_INET;
        return 0;
    }
    if (inet_pton(AF_INET6, text, addr->bytes) == 1) {
        addr->family = AF_INET6;
        return 0;
    }
    return -1;
}

int net_parse_prefix(const char *text, struct slop_addr *addr, int *prefix)
{
    char copy[64];
    char *slash;
    unsigned long len;
    size_t n = strlen(text);

    if (strcmp(text, "default") == 0) {
        memset(addr, 0, sizeof *addr);
        addr->family = AF_INET;
        *prefix = 0;
        return 0;
    }
    if (n >= sizeof copy)
        return -1;
    memcpy(copy, text, n + 1);
    slash = strchr(copy, '/');
    if (slash != NULL)
        *slash = '\0';
    if (net_parse_addr(copy, addr) < 0)
        return -1;
    *prefix = -1;
    if (slash != NULL) {
        if (net_parse_uint(slash + 1, addr->family == AF_INET6 ? 128 : 32, &len) < 0)
            return -1;
        *prefix = (int)len;
    }
    return 0;
}

const char *net_addr_text(const struct slop_addr *addr, char *buf)
{
    if (inet_ntop(addr->family, addr->bytes, buf, INET6_ADDRSTRLEN) == NULL)
        (void)strcpy(buf, "?");
    return buf;
}

int net_parse_uint(const char *text, unsigned long max, unsigned long *value)
{
    unsigned long v = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        if (*text < '0' || *text > '9')
            return -1;
        if (v > (max - (unsigned long)(*text - '0')) / 10)
            return -1;
        v = v * 10 + (unsigned long)(*text - '0');
    }
    *value = v;
    return 0;
}

socklen_t net_sockaddr(const struct slop_addr *addr, unsigned int port,
                       struct sockaddr_storage *out)
{
    memset(out, 0, sizeof *out);
    if (addr->family == AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)out;

        sin->sin_family = AF_INET;
        sin->sin_port = htons((uint16_t)port);
        memcpy(&sin->sin_addr, addr->bytes, 4);
        return sizeof *sin;
    }
    struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)out;

    sin6->sin6_family = AF_INET6;
    sin6->sin6_port = htons((uint16_t)port);
    memcpy(&sin6->sin6_addr, addr->bytes, 16);
    return sizeof *sin6;
}

unsigned int net_ifindex(const char *name)
{
    unsigned int index = if_nametoindex(name);

    if (index == 0)
        net_error("%s: no such interface", name);
    return index;
}

void net_clean_name(const uint8_t *in, size_t len, char *out, size_t size)
{
    size_t i;

    for (i = 0; i < len && i + 1 < size && in[i] != '\0'; i++)
        out[i] = (in[i] >= 0x21 && in[i] <= 0x7e) ? (char)in[i] : '?';
    out[i] = '\0';
}
