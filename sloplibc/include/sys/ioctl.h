#ifndef SLOP_SYS_IOCTL_H
#define SLOP_SYS_IOCTL_H

/*
 * Terminal ioctls used by login and the shell (Stage 6 #2b). Slopinux passes the third
 * argument as a pointer, not as the variadic integer form of POSIX ioctl(2); every
 * caller in the tree uses a pointer or NULL.
 */

struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

_Static_assert(sizeof(struct winsize) == 8, "struct winsize is 8 bytes");

/* x86_64 Linux tty ioctl requests (ioctl_tty(2)). */
#define TIOCSCTTY  0x540EUL
#define TIOCGWINSZ 0x5413UL
#define TIOCSWINSZ 0x5414UL
#define TIOCSPTLCK 0x40045431UL
#define TIOCGPTN   0x80045430UL

int ioctl(int fd, unsigned long request, void *arg);

#endif
