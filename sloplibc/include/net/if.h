#ifndef SLOP_NET_IF_H
#define SLOP_NET_IF_H

/* Network interface names and indexes (POSIX <net/if.h>, netdevice(7)). */

#include <sys/socket.h>

#define IF_NAMESIZE 16
#define IFNAMSIZ    IF_NAMESIZE

/* Interface flags (netdevice(7)), as reported in struct ifreq and by rtnetlink. */
#define IFF_UP          0x1
#define IFF_BROADCAST   0x2
#define IFF_LOOPBACK    0x8
#define IFF_POINTOPOINT 0x10
#define IFF_RUNNING     0x40
#define IFF_NOARP       0x80
#define IFF_MULTICAST   0x1000
#define IFF_LOWER_UP    0x10000

/* Interface ioctls (netdevice(7)). */
#define SIOCGIFNAME  0x8910
#define SIOCGIFFLAGS 0x8913
#define SIOCSIFFLAGS 0x8914
#define SIOCGIFINDEX 0x8933

/* struct ifreq in the x86_64 kernel layout (40 bytes). */
struct ifreq {
    char ifr_name[IFNAMSIZ];
    union {
        struct sockaddr ifr_addr;
        short ifr_flags;
        int ifr_ifindex;
        char slop_pad[24];
    };
};

unsigned int if_nametoindex(const char *name);
char *if_indextoname(unsigned int index, char *name);

#endif
