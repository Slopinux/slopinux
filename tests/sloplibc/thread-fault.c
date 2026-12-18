/* Host-only fault injection at the link boundary; no production test hooks. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "thread.h"
#include "userdb.h"

static int fail_clone, fail_read, dirty, wiped, zone_reads;
static void *tls_base;
static size_t tls_length;
static unsigned char *watched;
static size_t bytes;

long __real_slop_thread_clone(long, void *, int *, uintptr_t, struct slop_thread *);
long __wrap_slop_thread_clone(long flags, void *top, int *tid, uintptr_t tp,
                              struct slop_thread *t)
{
    if (!fail_clone)
        return __real_slop_thread_clone(flags, top, tid, tp, t);
    tls_base = t->tls.base;
    tls_length = t->tls.length;
    t->tls.length = 0; /* munmap fails with EINVAL after the EAGAIN launch failure */
    return -EAGAIN;
}

ssize_t __real_read(int, void *, size_t);
ssize_t __wrap_read(int fd, void *buf, size_t n)
{
    zone_reads++;
    if (fail_read && watched) {
        errno = EIO;
        return -1;
    }
    ssize_t got = __real_read(fd, buf, n);
    if (got >= 6 && memcmp(buf, "alice:", 6) == 0) {
        watched = buf;
        bytes = (size_t)got;
    }
    return got;
}

void __real_free(void *);
void __wrap_free(void *ptr)
{
    if (ptr && ptr == watched) {
        for (size_t i = 0; i < bytes; i++)
            if (watched[i] != 0)
                dirty = 1;
        watched = NULL;
        wiped++;
    }
    __real_free(ptr);
}

static void *lookup(void *arg)
{
    if (!slop_getspnam_file("shadow", "alice") || !slop_getspnam_file("shadow", "alice"))
        return NULL;
    return arg;
}

int main(void)
{
    struct slop_thread t = {0};
    int failed = 0;
    void *result = NULL;
    fail_clone = 1;
    int rc = slop_thread_start(&t, lookup, &t);
    fail_clone = 0;
    if (rc != -EAGAIN || t.stack != NULL) {
        fprintf(stderr, "thread-fault: launch error %d, busy=%d\n", rc, t.stack != NULL);
        failed = 1;
    }
    if (!tls_base || munmap(tls_base, tls_length) != 0)
        return 1;
    if (t.stack && munmap(t.stack, t.length) != 0)
        return 1;
    static const char line[] = "alice:fixture:19000::::::\n";
    int fd = open("shadow", O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0 || write(fd, line, sizeof line - 1) != sizeof line - 1 || close(fd) != 0)
        return 1;
    struct slop_thread worker = {0};
    if (slop_thread_start(&worker, lookup, &worker) || slop_thread_join(&worker, &result) ||
        result != &worker)
        return 1;
    fail_read = 1;
    if (slop_getspnam_file("shadow", "alice") || errno != EIO)
        return 1;
    fail_read = 0;
    /* Fill the first read buffer. Its contents must be wiped on growth,
     * even if the new allocation stays live in the initial thread. */
    char padding[4095 - (sizeof line - 1)];
    memset(padding, '\n', sizeof padding);
    fd = open("shadow", O_WRONLY | O_APPEND);
    if (fd < 0 || write(fd, padding, sizeof padding) != sizeof padding || close(fd) ||
        !slop_getspnam_file("shadow", "alice") || unlink("shadow"))
        return 1;
    if (dirty || wiped != 4) {
        fprintf(stderr, "thread-fault: shadow dirty=%d, frees=%d\n", dirty, wiped);
        failed = 1;
    }
    if (mknod("zone", S_IFIFO | 0600, 0) || setenv("TZ", ":/proc/self/cwd/zone", 1))
        return 1;
    zone_reads = 0;
    tzset(); /* runner timeout catches a blocking open without a writer */
    if (unlink("zone") || zone_reads || strcmp(tzname[0], "UTC"))
        return 1;
    return failed;
}
