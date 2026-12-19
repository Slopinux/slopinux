/* x86_64 little-endian wire words, never native structure padding. */
#include <errno.h>
#include <sys/socket.h>
#include <time.h>
#include <string.h>

#include "channel.h"
#include "fields.h"

int64_t milliseconds(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts))
        return -1;
    return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int channel_send(int fd, struct message m)
{
    return channel_write(fd, m, NULL);
}

static int carries_text(unsigned op)
{
    return op >= FIELD_COMMIT && op <= UI_FIELDS_READ;
}

enum { HEADER = 6*sizeof(uint32_t), PACKET = HEADER + sizeof(struct field_text) };

int channel_write(int fd, struct message m, const struct field_text *text)
{
    if (carries_text(m.op) != (text != NULL))
        return -1;
    unsigned size = text ? PACKET : HEADER;
    uint32_t words[PACKET/4] = {size, m.op, m.op == HELLO ? 0U : 1U,
                                m.serial, m.x, m.y};
    if (text)
        memcpy(words+6, text, sizeof *text);
    ssize_t n;
    do {
        n = send(fd, words, size, MSG_NOSIGNAL | MSG_DONTWAIT);
    } while (n < 0 && errno == EINTR);
    return n == size ? 0 : -1;
}

int channel_read(int fd, struct message *m, int flags)
{
    return channel_receive(fd, m, flags, NULL);
}

int channel_receive(int fd, struct message *m, int flags, struct field_text *text)
{
    uint32_t words[PACKET/4];
    struct iovec vec = {words, sizeof words};
    /* No control buffer: Linux discards attached rights and sets MSG_CTRUNC. */
    struct msghdr msg = {.msg_iov = &vec, .msg_iovlen = 1};
    ssize_t n;
    do {
        n = recvmsg(fd, &msg, flags);
    } while (n < 0 && errno == EINTR);
    if (n < HEADER || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
        words[0] != (unsigned)n || words[1] < HELLO || words[1] > TERM_SCROLL ||
        words[2] != (words[1] == HELLO ? 0U : 1U) || !words[3])
        return -1;
    if (carries_text(words[1])) {
        if (!text || n != PACKET)
            return -1;
        memcpy(text, words+6, sizeof *text);
        if (!field_valid(text->line[0]) || !field_valid(text->line[1]))
            return -1;
    } else if (n != HEADER)
        return -1;
    *m = (struct message){words[1], words[3], words[4], words[5]};
    return 0;
}
