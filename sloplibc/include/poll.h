#ifndef SLOP_POLL_H
#define SLOP_POLL_H

/* poll(2) event flags (poll(2); D-019). */
#define POLLIN   0x001
#define POLLPRI  0x002
#define POLLOUT  0x004
#define POLLERR  0x008
#define POLLHUP  0x010
#define POLLNVAL 0x020

struct pollfd {
    int fd;
    short events;
    short revents;
};

typedef unsigned long nfds_t;

/* Wait for events; timeout is milliseconds, -1 means forever. */
int poll(struct pollfd *fds, nfds_t nfds, int timeout);

#endif
