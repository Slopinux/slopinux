/*
 * Stage 6 #9 test-only journal writer: send one managed record to the root-only
 * /run/slop/log.sock. It is installed only in the two-boot test image and proves that
 * a record written in boot 1 is returned by sloplog in boot 2.
 *
 * Usage: stage6-journal-record SERVICE MESSAGE
 */

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define INGEST_PATH "/run/slop/log.sock"

static int write_all(int fd, const void *buffer, size_t length)
{
    const unsigned char *bytes = buffer;
    size_t done = 0;

    while (done < length) {
        ssize_t n = write(fd, bytes + done, length - done);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        done += (size_t)n;
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct sockaddr_un address;
    struct timespec now;
    char header[256];
    int header_len;
    int fd;

    if (argc != 3 || argv[1][0] == '\0' || strlen(argv[1]) >= 64) {
        (void)fprintf(stderr, "usage: stage6-journal-record SERVICE MESSAGE\n");
        return 2;
    }
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        (void)fprintf(stderr, "stage6-journal-record: clock: %s\n",
                      strerror(errno));
        return 1;
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        (void)fprintf(stderr, "stage6-journal-record: socket: %s\n",
                      strerror(errno));
        return 1;
    }
    memset(&address, 0, sizeof address);
    address.sun_family = AF_UNIX;
    if (strlen(INGEST_PATH) >= sizeof address.sun_path) {
        (void)close(fd);
        return 1;
    }
    memcpy(address.sun_path, INGEST_PATH, strlen(INGEST_PATH) + 1);
    if (connect(fd, (struct sockaddr *)&address, sizeof address) != 0) {
        (void)fprintf(stderr, "stage6-journal-record: connect: %s\n",
                      strerror(errno));
        (void)close(fd);
        return 1;
    }
    header_len = snprintf(header, sizeof header, "RECORD %llu %d %s out %lu\n",
                          (unsigned long long)now.tv_sec * 1000000000ULL +
                              (unsigned long long)now.tv_nsec,
                          (int)getpid(), argv[1], (unsigned long)strlen(argv[2]));
    if (header_len < 0 || (size_t)header_len >= sizeof header ||
        write_all(fd, header, (size_t)header_len) != 0 ||
        write_all(fd, argv[2], strlen(argv[2])) != 0) {
        (void)fprintf(stderr, "stage6-journal-record: write: %s\n",
                      strerror(errno));
        (void)close(fd);
        return 1;
    }
    if (close(fd) != 0) {
        (void)fprintf(stderr, "stage6-journal-record: close: %s\n",
                      strerror(errno));
        return 1;
    }
    (void)printf("recorded %s: %s\n", argv[1], argv[2]);
    return 0;
}
