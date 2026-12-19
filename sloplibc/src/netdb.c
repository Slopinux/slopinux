#include <netinet/in.h>
#include <errno.h>
#include <netdb.h>
#include <slopresolv.h>
#include <stdlib.h>
#include "netutil.h"

#define MAX_ADDRS 64

struct entry {
    struct addrinfo info;
    struct sockaddr_storage address;
};

void freeaddrinfo(struct addrinfo *list)
{
    while (list) {
        struct addrinfo *next = list->ai_next;
        free(list);
        list = next;
    }
}

static int lookup(const char *node, int family, int flags, struct slop_addr *out, size_t *n)
{
    if (!node) {
        if (family != AF_INET6) {
            out[*n].family = AF_INET;
            if (!(flags & AI_PASSIVE)) {
                out[*n].bytes[0] = 127;
                out[*n].bytes[3] = 1;
            }
            (*n)++;
        }
        if (family != AF_INET) {
            out[*n].family = AF_INET6;
            out[*n].bytes[15] = !(flags & AI_PASSIVE);
            (*n)++;
        }
        return 0;
    }
    if (slop_addr_parse(node, out) == 0) {
        *n = 1;
        return family && family != out->family ? EAI_NONAME : 0;
    }
    if (flags & AI_NUMERICHOST)
        return EAI_NONAME;
    struct slop_resolve_buffer *buf = malloc(sizeof *buf);
    if (!buf)
        return EAI_MEMORY;
    struct slop_resolve_result result;
    enum slop_resolve_status status =
        slop_resolve(NULL, node, family, 0, out, MAX_ADDRS, &result, buf);
    free(buf);
    switch (status) {
    case SLOP_RESOLVE_FOUND:
        *n = result.count;
        return 0;
    case SLOP_RESOLVE_LOCAL_ERROR:
        errno = result.error;
        return EAI_SYSTEM;
    case SLOP_RESOLVE_NO_REPLY:
    case SLOP_RESOLVE_NO_SERVERS:
        return EAI_AGAIN;
    case SLOP_RESOLVE_SERVER_FAILURE:
        return EAI_FAIL;
    default:
        return EAI_NONAME;
    }
}

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints,
                struct addrinfo **result)
{
    if (!result) {
        errno = EINVAL;
        return EAI_SYSTEM;
    }
    *result = NULL;
    if ((!node && !service) || (node && !*node))
        return EAI_NONAME;
    int flags = hints ? hints->ai_flags : 0;
    int family = hints ? hints->ai_family : AF_UNSPEC;
    int type = hints ? hints->ai_socktype : 0;
    int protocol = hints ? hints->ai_protocol : 0;
    if (flags & ~(AI_PASSIVE | AI_NUMERICHOST | AI_NUMERICSERV))
        return EAI_BADFLAGS;
    if (family && family != AF_INET && family != AF_INET6)
        return EAI_FAMILY;
    if (type && type != SOCK_STREAM && type != SOCK_DGRAM)
        return EAI_SOCKTYPE;
    if (protocol) {
        int implied = protocol == IPPROTO_TCP ? SOCK_STREAM : SOCK_DGRAM;
        if ((protocol != IPPROTO_TCP && protocol != IPPROTO_UDP) || (type && type != implied))
            return EAI_SERVICE;
        type = implied;
    }
    unsigned port = 0;
    if (service) {
        if (!*service)
            return EAI_SERVICE;
        for (; *service; service++) {
            if (*service < '0' || *service > '9')
                return flags & AI_NUMERICSERV ? EAI_NONAME : EAI_SERVICE;
            port = port * 10 + (*service - '0');
            if (port > 65535)
                return EAI_SERVICE;
        }
    }
    struct slop_addr addresses[MAX_ADDRS] = {0};
    size_t count = 0;
    int error = lookup(node, family, flags, addresses, &count);
    if (error)
        return error;
    struct addrinfo **tail = result;
    for (size_t i = 0; i < count; i++) {
        for (int kind = SOCK_STREAM; kind <= SOCK_DGRAM; kind++) {
            if (type && type != kind)
                continue;
            struct entry *e = calloc(1, sizeof *e);
            if (!e) {
                freeaddrinfo(*result);
                *result = NULL;
                return EAI_MEMORY;
            }
            e->info.ai_family = addresses[i].family;
            e->info.ai_socktype = kind;
            e->info.ai_protocol = kind == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP;
            e->info.ai_addrlen = slop_addr_sockaddr(&addresses[i], port, &e->address);
            e->info.ai_addr = (struct sockaddr *)&e->address;
            *tail = &e->info;
            tail = &e->info.ai_next;
        }
    }
    return 0;
}

const char *gai_strerror(int error)
{
    switch (error) {
    case 0: return "Success";
    case EAI_BADFLAGS: return "Invalid lookup flags";
    case EAI_NONAME: return "Name or service not known";
    case EAI_AGAIN: return "Temporary lookup failure";
    case EAI_FAIL: return "Resolver failure";
    case EAI_FAMILY: return "Unsupported address family";
    case EAI_SOCKTYPE: return "Unsupported socket type";
    case EAI_SERVICE: return "Unsupported service";
    case EAI_MEMORY: return "Out of memory";
    case EAI_SYSTEM: return "System error";
    default: return "Unknown lookup error";
    }
}
