/* The second UART belongs exclusively to the experimental QEMU bridge. */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

enum { MAX_PROMPT = 4096 };

static int append_input(char *buf, const char *prompt)
{
    size_t len = strlen(prompt);
    if (!len || len >= MAX_PROMPT)
        return -1;
    memcpy(buf, prompt, len);
    buf[len++] = '\n';
    for (;;) {
        ssize_t n = read(0, buf + len, MAX_PROMPT + 1 - len);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 || (size_t)n > MAX_PROMPT - len || memchr(buf + len, 0, (size_t)n))
            return -1;
        if (!n) {
            buf[len] = 0;
            return 0;
        }
        len += (size_t)n;
    }
}

static int transfer(int fd, void *data, size_t len, int sending)
{
    unsigned char *p = data;
    while (len) {
        struct pollfd f = {fd, sending ? POLLOUT : POLLIN, 0};
        int ready = poll(&f, 1, 180000);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready <= 0 || !(f.revents & f.events))
            return -1;
        ssize_t n = sending ? write(fd, p, len) : read(fd, p, len);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Request: big-endian size and UTF-8 prompt (zero means version).
 * Reply: exit status, big-endian size, terminal text. */
static int request(int fd, char *prompt)
{
    static unsigned char text[65535];
    size_t len = strlen(prompt);
    unsigned char header[3] = {len >> 8, len & 255, 0};
    if (transfer(fd, header, 2, 1) || transfer(fd, prompt, len, 1) ||
        transfer(fd, header, 3, 0))
        return -1;
    len = header[1] * 256u + header[2];
    if (transfer(fd, text, len, 0))
        return -1;
    for (size_t i = 0; i < len; ++i)
        if ((text[i] < 32 && text[i] != '\n' && text[i] != '\t') || text[i] == 127)
            text[i] = '?';
    if (transfer(header[0] ? 2 : 1, text, len, 1))
        return -1;
    return header[0];
}

int main(int argc, char **argv)
{
    char input[MAX_PROMPT + 1], *prompt;
    if (argc == 2 && !strcmp(argv[1], "--version"))
        prompt = "";
    else if (argc == 3 && !strcmp(argv[1], "run") && *argv[2] && strlen(argv[2]) <= MAX_PROMPT)
        prompt = argv[2];
    else if (argc == 4 && !strcmp(argv[1], "run") && !strcmp(argv[2], "--stdin")) {
        if (append_input(input, argv[3])) {
            fprintf(stderr, "opencode: invalid input or prompt exceeds 4096 bytes\n");
            return 2;
        }
        prompt = input;
    } else {
        int help = argc == 2 && !strcmp(argv[1], "--help");
        fprintf(help ? stdout : stderr,
                "Slopinux OpenCode client 0.1.0 (agent runs on host via ttyS1)\n"
                "usage: opencode --version | opencode run [--stdin] \"prompt\" (1-4096 bytes)\n");
        return help ? 0 : 2;
    }
    int fd = open("/dev/ttyS1", O_RDWR | O_NOCTTY | O_NOFOLLOW);
    struct termios saved;
    int result = -1;
    if (fd >= 0 && tcgetattr(fd, &saved) == 0) {
        struct termios raw = saved;
        raw.c_iflag = raw.c_oflag = raw.c_lflag = 0;
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(fd, TCSAFLUSH, &raw) == 0) {
            result = request(fd, prompt);
            if (tcsetattr(fd, TCSANOW, &saved) < 0)
                result = -1;
        }
    }
    if (fd >= 0 && close(fd) < 0)
        result = -1;
    if (result < 0) {
        fprintf(stderr, "opencode: ttyS1 bridge unavailable or interrupted\n");
        return 1;
    }
    return result;
}
