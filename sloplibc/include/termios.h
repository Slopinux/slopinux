#ifndef SLOP_TERMIOS_H
#define SLOP_TERMIOS_H

/*
 * Terminal attributes (termios(3)). struct termios is the x86_64 Linux kernel layout
 * read and written by the TCGETS/TCSETS ioctls (36 bytes); Slopinux defines no
 * separate user-space layout. Flag constants are added as components need them.
 */

typedef unsigned int tcflag_t;
typedef unsigned char cc_t;

#define NCCS 19

struct termios {
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t c_line;
    cc_t c_cc[NCCS];
};

/* Input and local flags, and c_cc indices (Linux x86_64). */
#define IXON    0002000
#define ICANON  0000002
#define ECHO    0000010
#define ECHONL  0000100
#define IEXTEN  0100000
#define VTIME   5
#define VMIN    6

/* tcsetattr() actions. */
#define TCSANOW   0
#define TCSADRAIN 1
#define TCSAFLUSH 2

/* Each returns 0, or -1 with errno set (ENOTTY if fd is not a terminal). */
int tcgetattr(int fd, struct termios *termios_p);
int tcsetattr(int fd, int optional_actions, const struct termios *termios_p);

#endif
