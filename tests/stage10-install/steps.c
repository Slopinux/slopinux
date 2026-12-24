/*
 * stage10-install without a disk, for test_install.py: the program's own source, with every
 * function that would reach a file or the system replaced. The image and the disk exist only as
 * positions: each block of the image has its number in it, and a write to the disk must be that
 * of the image at the same position. So it is safe on the build host. Only standard input is real.
 *
 * usage: stage10-install-steps PID [FAILING]
 *   PID      1, or something else to run it as another process
 *   FAILING  what is wrong: a word of the calls to `wrong` below, or `message` and how the
 *            text begins that cannot be written
 */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <unistd.h>

enum { IMAGE = 100, DISK = 101 };
#define SIZE (321L * 1024 * 1024)
#define BLOCK 65536L

static pid_t test_pid;
static const char *failing = "";
static off_t position[2];
static off_t written;       /* the first `written` bytes of the disk are the image's */
static int cached;          /* the kernel would still answer a read from memory */
static int from_cache;      /* bytes were compared that did not come from the disk */
static off_t compared;

static int wrong(const char *what)
{
    return strcmp(failing, what) == 0;
}

static void say(const char *what)
{
    if (printf("%s\n", what) < 0 || fflush(stdout))
        _exit(99);
}

static pid_t test_getpid(void)
{
    return test_pid;
}

static int test_mount(const char *source, const char *target, const char *type,
                      unsigned long flags, const void *data)
{
    if (strcmp(source, "devtmpfs") || strcmp(target, "/dev") || strcmp(type, "devtmpfs") ||
        flags || data)
        _exit(99);
    say("mount /dev");
    return wrong("mount") ? -1 : 0;
}

static int test_fprintf(FILE *stream, const char *format, ...)
{
    va_list values;

    if (strncmp(failing, "message ", 8) == 0 && strncmp(format, failing + 8, strlen(failing + 8)) == 0)
        return -1;
    va_start(values, format);
    int length = vfprintf(stream, format, values);
    va_end(values);
    return length;
}

static int test_open(const char *path, int flags)
{
    if (strcmp(path, "/disk.img") == 0 && flags == (O_RDONLY | O_NOFOLLOW))
        return wrong("no image") ? -1 : IMAGE;
    if (strcmp(path, "/dev/vda") == 0 && flags == (O_RDWR | O_EXCL | O_NOFOLLOW))
        return wrong("no disk") ? -1 : DISK;
    _exit(99);
}

static int test_close(int fd)
{
    return (fd == DISK && wrong("close")) || (fd == IMAGE && wrong("close image")) ? -1 : 0;
}

static int test_fstat(int fd, struct stat *st)
{
    memset(st, 0, sizeof *st);
    if (fd == IMAGE) {
        st->st_mode = wrong("image is a directory") ? S_IFDIR | 0755 : S_IFREG | 0400;
        st->st_size = wrong("short image") ? SIZE - 512 :
                      wrong("large image") ? SIZE + 512 : SIZE;
    } else {
        st->st_mode = wrong("disk is a file") ? S_IFREG | 0600 : S_IFBLK | 0600;
    }
    /* What it could not find out is right, so only the result says that it failed. */
    return wrong(fd == IMAGE ? "image unknown" : "disk unknown") ? -1 : 0;
}

static int test_ioctl(int fd, unsigned long request, void *argument)
{
    if (fd != DISK)
        _exit(99);
    if (request == 0x1268) {                /* BLKSSZGET */
        *(int *)argument = wrong("large sectors") ? 4096 :
                             wrong("small sectors") ? 256 : 512;
        return wrong("sectors unknown") ? -1 : 0;
    } else if (request == 0x80081272) {     /* BLKGETSIZE64 */
        *(unsigned long *)argument = wrong("small disk") ? SIZE - 512 :
                                     wrong("large disk") ? SIZE + 512 : SIZE;
        return wrong("disk size unknown") ? -1 : 0;
    } else if (request == 0x1261) {         /* BLKFLSBUF */
        if (wrong("flush"))
            return -1;
        cached = 0;
    } else {
        _exit(99);
    }
    return 0;
}

/* The block of the image at a position: its number, again and again. */
static void image_block(unsigned long *words, off_t where)
{
    for (size_t i = 0; i < BLOCK / sizeof *words; ++i)
        words[i] = (unsigned long)(where / BLOCK) + 1;
}

static ssize_t test_read(int fd, void *buffer, size_t size)
{
    if (fd == 0) {
        ssize_t found = read(0, buffer, size);
        if (found != 1)     /* only the result says that there is nothing: this is the last byte */
            *(char *)buffer = '\n';
        return found == 0 && wrong("read answer") ? -1 : found;
    }
    if ((fd != IMAGE && fd != DISK) || size != BLOCK || position[fd - IMAGE] + BLOCK > SIZE)
        _exit(99);
    off_t *where = &position[fd - IMAGE];
    if (fd == IMAGE) {
        image_block(buffer, *where);
        if (*where == SIZE - BLOCK && wrong(written == SIZE ? "reread image" : "read image"))
            return BLOCK / 2;
    } else if (*where < written) {
        image_block(buffer, *where);
        from_cache |= cached;
        compared += BLOCK;
        if (wrong("read back") && *where == SIZE - BLOCK)
            ((char *)buffer)[BLOCK - 1] ^= 1;
        if (wrong("short read back") && *where == SIZE - BLOCK)
            return BLOCK / 2;
    } else {
        memset(buffer, 0, BLOCK);
        if ((wrong("first byte used") && *where == 0) ||
            (wrong("last byte used") && *where == SIZE - BLOCK))
            ((char *)buffer)[*where ? BLOCK - 1 : 0] = 1;
        if (wrong("unreadable disk") && *where == SIZE - BLOCK)
            return -1;
        if (wrong("short disk") && *where == SIZE - BLOCK)
            return BLOCK / 2;
    }
    *where += BLOCK;
    return BLOCK;
}

static ssize_t test_write(int fd, const void *buffer, size_t size)
{
    static unsigned long expected[BLOCK / sizeof(unsigned long)];
    off_t *where = &position[1];

    if (fd != DISK || size != BLOCK || *where != written || written + BLOCK > SIZE)
        _exit(99);
    image_block(expected, *where);
    if (memcmp(buffer, expected, BLOCK))
        _exit(99);
    if (wrong("write") && *where == SIZE - BLOCK)
        return BLOCK / 2;
    *where += BLOCK;
    written += BLOCK;
    cached = 1;
    return BLOCK;
}

static off_t test_lseek(int fd, off_t offset, int whence)
{
    if ((fd != IMAGE && fd != DISK) || offset || whence != SEEK_SET)
        _exit(99);
    position[fd - IMAGE] = 0;
    /* Again only the result says that it went wrong: an error, or another position. */
    static char seek[] = "seek 0";
    ++seek[5];
    return wrong(seek) ? -1 : strncmp(failing, seek, 6) == 0 ? BLOCK : 0;
}

static int test_fsync(int fd)
{
    if (fd != DISK)
        _exit(99);
    say("fsync");
    return wrong("fsync") ? -1 : 0;
}

static int test_reboot(unsigned int command)
{
    if (printf("written %ld, compared %ld%s\n", (long)written, (long)compared,
               from_cache ? " from memory" : "") < 0)
        _exit(99);
    say(command == SLOP_REBOOT_POWER_OFF ? "power off" : "another reboot");
    if (wrong("power off"))
        return -1;
    _exit(0);
}

static unsigned int test_sleep(unsigned int seconds)
{
    (void)seconds;
    say("sleep");
    _exit(0);
}

#define main install_main
#define getpid test_getpid
#define mount test_mount
#define fprintf test_fprintf
#define open test_open
#define close test_close
#define fstat test_fstat
#define ioctl test_ioctl
#define read test_read
#define write test_write
#define lseek test_lseek
#define fsync test_fsync
#define slop_reboot test_reboot
#define sleep test_sleep
#include "../../stage10-install/install.c"
#undef main

int main(int argc, char *argv[])
{
    if (argc < 2 || argc > 3)
        return 99;
    test_pid = strcmp(argv[1], "1") == 0 ? 1 : 7;
    if (argc == 3)
        failing = argv[2];
    return install_main();
}
