/* ISO initramfs only. No target arguments, no overwrite mode. */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <unistd.h>

#define BLKFLSBUF 0x1261
#define BLKSSZGET 0x1268
#define BLKGETSIZE64 0x80081272
static unsigned char block[65536];
static unsigned char expected[sizeof block];

static int confirm(void)
{
    static const char answer[] = "INSTALL vda\n";
    if (fprintf(stderr, "Slopinux installer: write the blank /dev/vda (321 MiB).\n"
               "Type INSTALL vda to confirm: ") < 0)
        return -1;
    for (size_t i = 0; i < sizeof answer - 1; ++i) {
        char c;
        if (read(0, &c, 1) != 1 || c != answer[i])
            return -1;
    }
    return 0;
}

static int install(int src, int dst)
{
    struct stat st;
    int sector;
    unsigned long bytes;
    if (fstat(src, &st) || !S_ISREG(st.st_mode) || st.st_size != 321 * 1024 * 1024 ||
        fstat(dst, &st) || !S_ISBLK(st.st_mode) ||
        ioctl(dst, BLKSSZGET, &sector) || sector != 512 ||
        ioctl(dst, BLKGETSIZE64, &bytes) || bytes != 321 * 1024 * 1024) {
        (void)fprintf(stderr, "Need a 321 MiB virtio disk with 512-byte sectors.\n");
        return -1;
    }
    for (size_t pos = 0; pos < bytes; pos += sizeof block) {
        if (read(dst, block, sizeof block) != sizeof block ||
            memcmp(block, expected, sizeof block)) {
            (void)fprintf(stderr, "Disk not blank or unreadable; refusing install.\n");
            return -1;
        }
    }
    if (confirm() || lseek(dst, 0, SEEK_SET) != 0)
        return -1;
    for (size_t pos = 0; pos < bytes; pos += sizeof block)
        if (read(src, block, sizeof block) != sizeof block ||
            write(dst, block, sizeof block) != sizeof block)
            return -1;
    /* Discard guest page-cache copies before reading the virtio disk back. */
    if (fsync(dst) || ioctl(dst, BLKFLSBUF, NULL) ||
        lseek(dst, 0, SEEK_SET) != 0 || lseek(src, 0, SEEK_SET) != 0)
        return -1;
    for (size_t pos = 0; pos < bytes; pos += sizeof block)
        if (read(src, expected, sizeof expected) != sizeof expected ||
            read(dst, block, sizeof block) != sizeof block ||
            memcmp(block, expected, sizeof block))
            return -1;
    return 0;
}

int main(void)
{
    if (getpid() != 1)
        return 1;
    int result = -1;
    if (!mount("devtmpfs", "/dev", "devtmpfs", 0, NULL)) {
        int src = open("/disk.img", O_RDONLY | O_NOFOLLOW);
        int dst = open("/dev/vda", O_RDWR | O_EXCL | O_NOFOLLOW);
        if (src >= 0 && dst >= 0)
            result = install(src, dst);
        if (dst >= 0 && close(dst))
            result = -1;
        if (src >= 0 && close(src))
            result = -1;
    }
    (void)fprintf(stderr, "%s\n", result ? "Installation aborted." :
                 "Installation verified. Remove ISO and boot the disk.");
    if (slop_reboot(SLOP_REBOOT_POWER_OFF) < 0)
        (void)fprintf(stderr, "Poweroff failed\n");
    for (;;)
        sleep(60);
}
