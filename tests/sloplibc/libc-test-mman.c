/* mmap/munmap tests for the display workstream (G1, D-123). */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libc-test.h"

#define MMAN_FILE "slop-mman-file"
#define MMAN_PAGE 4096

static void test_anonymous(void)
{
    unsigned char *p = mmap(NULL, MMAN_PAGE, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    expect(p != MAP_FAILED, "mmap anonymous private succeeds");
    if (p == MAP_FAILED)
        return;
    memset(p, 0x5a, MMAN_PAGE);
    expect(p[0] == 0x5a && p[MMAN_PAGE - 1] == 0x5a,
           "an anonymous mapping is readable and writable");
    expect(munmap(p, MMAN_PAGE) == 0, "munmap releases the anonymous mapping");
}

static void test_guard_page(void)
{
    size_t page = getauxval(AT_PAGESZ);
    unsigned char *p;

    expect(page == MMAN_PAGE, "x86_64 base page size");
    if (page != MMAN_PAGE)
        return;
    p = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    expect(p != MAP_FAILED, "map guard and data pages");
    if (p == MAP_FAILED)
        return;
    p[0] = 17;
    errno = 0;
    expect(mprotect(p + 1, page, PROT_NONE) == -1 && errno == EINVAL,
           "mprotect rejects an unaligned base");
    expect(mprotect(p, page, PROT_NONE) == 0, "protect first page");
    *(volatile unsigned char *)(p + page) = 42;
    /* Deliberate fault only in the VM, never on the host. */
    if (libc_test_is_init) {
        int status;
        pid_t child = fork();

        if (child == 0) {
            *(volatile unsigned char *)p = 1;
            _exit(1);
        }
        expect(child > 0 && waitpid(child, &status, 0) == child &&
               WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV,
               "guard page stops the child with SIGSEGV");
    }
    if (mprotect(p, page, PROT_READ | PROT_WRITE) == 0) {
        expect(p[0] == 17 && p[page] == 42, "mprotect preserves contents and adjacent page");
        *(volatile unsigned char *)p = 23;
    } else {
        expect(0, "restore guard page permissions");
    }
    expect(munmap(p, 2 * page) == 0, "release guarded mapping");
}

static void test_file(void)
{
    unsigned char page[MMAN_PAGE];
    unsigned char *p;
    int fd;
    ssize_t n;

    memset(page, 0x11, sizeof page);
    fd = open(MMAN_FILE, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "open creates the mmap test file");
    if (fd < 0)
        return;
    n = write(fd, page, sizeof page);
    expect(n == (ssize_t)sizeof page, "the mmap test file is written");
    expect(lseek(fd, 0, SEEK_SET) == 0, "rewind the mmap test file");

    p = mmap(NULL, MMAN_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    expect(p != MAP_FAILED, "mmap of a file succeeds");
    if (p != MAP_FAILED) {
        expect(p[0] == 0x11 && p[MMAN_PAGE - 1] == 0x11,
               "a file mapping reads the file contents");
        p[0] = 0x22;
        expect(munmap(p, MMAN_PAGE) == 0, "munmap releases the file mapping");
        expect(lseek(fd, 0, SEEK_SET) == 0, "rewind before reading the change");
        n = read(fd, page, 1);
        expect(n == 1 && page[0] == 0x22,
               "MAP_SHARED writes reach the file");
    }
    expect(close(fd) == 0, "close the mmap test file");
    expect(unlink(MMAN_FILE) == 0, "unlink the mmap test file");
}

static void test_errors(void)
{
    void *p;

    errno = 0;
    p = mmap(NULL, 0, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    expect(p == MAP_FAILED && errno == EINVAL, "mmap of zero bytes sets EINVAL");

    errno = 0;
    p = mmap(NULL, MMAN_PAGE, PROT_READ, MAP_PRIVATE, -1, 0);
    expect(p == MAP_FAILED && errno == EBADF,
           "a non-anonymous mapping without a file sets EBADF");

    errno = 0;
    expect(munmap((void *)1, MMAN_PAGE) == -1 && errno == EINVAL,
           "munmap of an unaligned address sets EINVAL");

    errno = 0;
    expect(munmap(NULL, 0) == -1 && errno == EINVAL,
           "munmap of an empty mapping sets EINVAL");
}

static void test_ioctl_int(void)
{
    int fd;

    errno = 0;
    expect(ioctl_int(-1, KDSETMODE, KD_GRAPHICS) == -1 && errno == EBADF,
           "ioctl_int reports EBADF for a bad descriptor");
    fd = open("slop-ioctl-file", O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    expect(fd >= 0, "create a regular file for the ioctl_int error test");
    if (fd >= 0) {
        errno = 0;
        expect(ioctl_int(fd, KDSETMODE, KD_GRAPHICS) == -1 && errno == ENOTTY,
               "ioctl_int passes an integer request and reports ENOTTY");
        (void)close(fd);
        (void)unlink("slop-ioctl-file");
    }
}

void test_mman(void)
{
    test_anonymous();
    test_guard_page();
    test_file();
    test_errors();
    test_ioctl_int();
}
