/* x86_64 little-endian wire words, never native structure padding. */
#include <errno.h>
#include <sys/socket.h>
#include <time.h>

#include "channel.h"

int64_t milliseconds(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts))
        return -1;
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int channel_send(int fd, struct message m)
{
    uint32_t words[6] = {sizeof words, m.op, m.op == HELLO ? 0U : 1U,
                         m.serial, m.x, m.y};
    ssize_t n;
    do {
        n = send(fd, words, sizeof words, MSG_NOSIGNAL | MSG_DONTWAIT);
    } while (n < 0 && errno == EINTR);
    return n == sizeof words ? 0 : -1;
}

int channel_read(int fd, struct message *m, int flags)
{
    uint32_t words[6];
    struct iovec vec = {words, sizeof words};
    /* No control buffer: Linux discards attached rights and sets MSG_CTRUNC. */
    struct msghdr msg = {.msg_iov = &vec, .msg_iovlen = 1};
    ssize_t n;
    do {
        n = recvmsg(fd, &msg, flags);
    } while (n < 0 && errno == EINTR);
    if (n != sizeof words || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
        words[0] != sizeof words || words[1] < HELLO || words[1] > UI_READ_ONLY ||
        words[2] != (words[1] == HELLO ? 0U : 1U) || !words[3])
        return -1;
    *m = (struct message){words[1], words[3], words[4], words[5]};
    return 0;
}
