/*
 * Stage 6 #1 persistence probe.
 *
 * The kernel runs this binary as /init from an ext4 image on a virtio disk. On the
 * first boot /persist/marker is absent: the program creates it, syncs and powers off.
 * On the second boot the marker must contain the exact bytes written by the first boot.
 *
 * The program refuses to run unless it is PID 1. This is a guard against an accidental
 * host invocation, not a security boundary: a process in a PID namespace can also be
 * PID 1, so the QEMU test runner is the actual place that keeps it off the host's root.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define MARKER_PATH "/persist/marker"
#define MARKER_DIR "/persist"

static const char marker[] = "slopinux-stage6-persistence\n";

static int print_line(const char *line)
{
    size_t len = strlen(line);

    return write(1, line, len) == (ssize_t)len ? 0 : -1;
}

static int create_marker(void)
{
    int fd;
    ssize_t written;

    if (mkdir(MARKER_DIR, 0755) != 0 && errno != EEXIST)
        return -1;

    fd = open(MARKER_PATH, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return -1;

    written = write(fd, marker, sizeof marker - 1);
    if (written != (ssize_t)(sizeof marker - 1)) {
        close(fd);
        return -1;
    }
    if (close(fd) != 0)
        return -1;

    /* Flush the filesystem before the power-off; there is no fsync wrapper yet. */
    sync();
    return 0;
}

static int verify_marker(void)
{
    char buf[sizeof marker];
    ssize_t got;
    int fd;

    fd = open(MARKER_PATH, O_RDONLY);
    if (fd < 0)
        return -1;

    got = read(fd, buf, sizeof buf);
    if (got != (ssize_t)(sizeof marker - 1) ||
        memcmp(buf, marker, sizeof marker - 1) != 0) {
        close(fd);
        return -1;
    }
    if (close(fd) != 0)
        return -1;
    return 0;
}

int main(void)
{
    int exists;

    if (getpid() != 1) {
        print_line("disk-test: FAIL: must run as PID 1 inside QEMU\n");
        return 1;
    }

    exists = access(MARKER_PATH, F_OK) == 0;
    if (!exists && errno != ENOENT) {
        print_line("disk-test: FAIL: cannot inspect the marker path\n");
        return 1;
    }

    if (exists) {
        if (verify_marker() != 0) {
            print_line("disk-test: FAIL: marker content did not survive\n");
            return 1;
        }
        if (print_line("disk-test: phase 2 verified marker\n") != 0)
            return 1;
    } else {
        if (create_marker() != 0) {
            print_line("disk-test: FAIL: cannot create the marker\n");
            return 1;
        }
        if (print_line("disk-test: phase 1 wrote marker\n") != 0)
            return 1;
    }

    if (slop_reboot(SLOP_REBOOT_POWER_OFF) != 0) {
        print_line("disk-test: FAIL: poweroff failed\n");
        return 1;
    }
    return 0;
}
