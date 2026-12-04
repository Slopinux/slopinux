/*
 * ioctl(2) and interface name/index lookup (POSIX <net/if.h>, netdevice(7);
 * Stage 9 #1). The lookups use the SIOCGIFINDEX/SIOCGIFNAME requests on a
 * temporary Unix datagram socket, which every kernel configuration has.
 */

#include <errno.h>
#include <net/if.h>
#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "slop_syscall.h"

_Static_assert(sizeof(struct ifreq) == 40, "struct ifreq size");
_Static_assert(offsetof(struct ifreq, ifr_ifindex) == 16, "ifr_ifindex offset");

int ioctl(int fd, unsigned long request, ...)
{
    va_list ap;
    void *arg;
    long ret;

    va_start(ap, request);
    arg = va_arg(ap, void *);
    va_end(ap);
    ret = slop_syscall3(SLOP_SYS_ioctl, (long)fd, (long)request, (long)arg);
    if (slop_syscall_failed(ret)) {
        errno = (int)-ret;
        return -1;
    }
    return (int)ret;
}

static int ifreq_call(unsigned long request, struct ifreq *req)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    int ret;
    int saved;

    if (fd < 0)
        return -1;
    ret = ioctl(fd, request, req);
    saved = errno;
    (void)close(fd);
    errno = saved;
    return ret;
}

unsigned int if_nametoindex(const char *name)
{
    struct ifreq req;
    size_t len = strlen(name);

    if (len == 0 || len >= IFNAMSIZ) {
        errno = ENODEV;
        return 0;
    }
    memset(&req, 0, sizeof req);
    memcpy(req.ifr_name, name, len);
    if (ifreq_call(SIOCGIFINDEX, &req) < 0 || req.ifr_ifindex <= 0)
        return 0;
    return (unsigned int)req.ifr_ifindex;
}

char *if_indextoname(unsigned int index, char *name)
{
    struct ifreq req;

    if (index == 0 || index > 0x7fffffffU) {
        errno = ENXIO;
        return NULL;
    }
    memset(&req, 0, sizeof req);
    req.ifr_ifindex = (int)index;
    if (ifreq_call(SIOCGIFNAME, &req) < 0) {
        if (errno == ENODEV)
            errno = ENXIO;
        return NULL;
    }
    req.ifr_name[IFNAMSIZ - 1] = '\0';
    memcpy(name, req.ifr_name, strlen(req.ifr_name) + 1);
    return name;
}
