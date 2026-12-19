#ifndef SLOP_SYS_IOCTL_H
#define SLOP_SYS_IOCTL_H

/*
 * Terminal and virtual-terminal ioctls used by login, the shell and the framebuffer
 * tool. `ioctl` passes the third argument as a pointer, the form every existing caller
 * uses; `ioctl_int` passes an integer for VT requests that take a value
 * (KDSETMODE and future VT_ACTIVATE; D-125).
 */

struct winsize {
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

_Static_assert(sizeof(struct winsize) == 8, "struct winsize is 8 bytes");

/* x86_64 Linux tty ioctl requests (ioctl_tty(2)). */
#define TIOCGETD   0x5424UL
#define TIOCSETD   0x5423UL
#define N_TTY      0
#define TIOCSCTTY  0x540EUL
#define TIOCGWINSZ 0x5413UL
#define TIOCSWINSZ 0x5414UL
#define TIOCSPTLCK 0x40045431UL
#define TIOCGPTN   0x80045430UL

/* Virtual-terminal requests (vt_ioctl(4), fbcon). */
#define KDSETMODE     0x4B3AUL
#define KDGETMODE     0x4B3BUL
#define KD_TEXT       0x0UL
#define KD_GRAPHICS   0x1UL

int ioctl(int fd, unsigned long request, void *arg);
int ioctl_int(int fd, unsigned long request, unsigned long arg);

#endif
