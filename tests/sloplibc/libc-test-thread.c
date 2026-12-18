/* Internal worker tests. Only the creator reports failures or calls stdio. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"
#include "mutex.h"
#include "slop_syscall.h"
#include "thread.h"

static _Thread_local volatile int marker = 17;

struct exchange {
    struct slop_thread thread;
    int ready;
    int resume;
    long tid;
    uintptr_t slot;
    uintptr_t local;
    int initial;
};

static int await(int *flag)
{
    const struct timespec delay = {0, 1000000};

    for (int i = 0; i < 3000; i++) {
        if (__atomic_load_n(flag, __ATOMIC_ACQUIRE))
            return 1;
        if (nanosleep(&delay, NULL) != 0 && errno != EINTR)
            break;
    }
    return 0;
}

static void *worker(void *arg)
{
    struct exchange *e = arg;
    int local;

    e->local = (uintptr_t)&local;
    e->slot = (uintptr_t)&errno;
    e->tid = slop_syscall0(SLOP_SYS_gettid);
    e->initial = marker == 17 && errno == 0;
    marker = 42;
    errno = EINVAL;
    __atomic_store_n(&e->ready, 1, __ATOMIC_RELEASE);
    if (!await(&e->resume) || marker != 42 || errno != EINVAL)
        return NULL;
    if (close(-1) != -1 || errno != EBADF)
        return NULL;
    return e;
}

static void *quick(void *arg)
{
    if (marker != 17 || errno != 0)
        return NULL;
    marker = 99;
    errno = EIO;
    return arg;
}

static void *touch_guard(void *arg)
{
    struct slop_thread *t = arg;
    *(volatile unsigned char *)t->stack = 1;
    return NULL;
}

static unsigned char emergency[SIGSTKSZ];
static _Atomic uintptr_t guard_byte;

static void fault(int signal, siginfo_t *info, void *ctx)
{
    _exit(signal == SIGSEGV && ctx && (uintptr_t)info->si_addr == guard_byte &&
          (uintptr_t)&signal - (uintptr_t)emergency < sizeof emergency ? 42 : 1);
}

static void *guard_worker(void *arg)
{
    pthread_attr_t attr;
    void *base;
    size_t size, guard;
    stack_t stack = {emergency, 0, sizeof emergency};
    struct sigaction action = {.sa_sigaction = fault, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    if (pthread_getattr_np(pthread_self(), &attr) != 0 ||
        pthread_attr_getstack(&attr, &base, &size) != 0 ||
        pthread_attr_getguardsize(&attr, &guard) != 0 || guard != 4096 ||
        (uintptr_t)&attr - (uintptr_t)base >= size || pthread_attr_destroy(&attr) != 0 ||
        sigaltstack(&stack, NULL) != 0 || sigaction(SIGSEGV, &action, NULL) != 0)
        _exit(2);
    /* Publish before the faulting store, even under optimization. */
    guard_byte = (uintptr_t)base - 1;
    *(volatile unsigned char *)guard_byte = 1;
    return arg;
}

static void test_guard(void)
{
    int status;
    pid_t pid = fork();

    if (pid == 0) {
        struct slop_thread t = {0};
        if (slop_thread_start(&t, touch_guard, &t) != 0)
            _exit(1);
        _exit(slop_thread_join(&t, NULL) == 0 ? 2 : 3);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) &&
           WTERMSIG(status) == SIGSEGV, "worker stack has an inaccessible low guard page");
    pid = fork();
    if (pid == 0) {
        pthread_t id;
        if (pthread_create(&id, NULL, guard_worker, NULL) != 0)
            _exit(3);
        _exit(pthread_join(id, NULL) == 0 ? 4 : 5);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 42, "alternate stack receives the worker guard fault address");
}

static void *plain_worker(void *arg)
{
    return arg;
}

static unsigned long parse_hex(const char *p, const char **end)
{
    unsigned long value = 0;

    while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f') ||
           (*p >= 'A' && *p <= 'F')) {
        unsigned digit = *p <= '9' ? (unsigned)(*p - '0')
                        : *p <= 'F' ? (unsigned)(*p - 'A' + 10)
                                    : (unsigned)(*p - 'a' + 10);

        value = value * 16 + digit;
        p++;
    }
    *end = p;
    return value;
}

/* VMA count and total mapped bytes from /proc/self/maps, or -1 if proc is
 * unavailable. In QEMU the initramfs has no /proc yet, so PID 1 mounts it once. */
static int mapping_stats(int *count, unsigned long *bytes)
{
    static int proc_mounted;
    char buf[4096];
    char line[256];
    size_t used = 0;
    int fd;
    int lines = 0;
    unsigned long total = 0;
    ssize_t n;

    if (libc_test_is_init && !proc_mounted) {
        (void)mkdir("/proc", 0555);
        if (mount("proc", "/proc", "proc", 0, NULL) != 0 && errno != EBUSY)
            return -1;
        proc_mounted = 1;
    }
    fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    while ((n = read(fd, buf, sizeof buf)) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] != '\n') {
                if (used + 1 < sizeof line)
                    line[used++] = buf[i];
                continue;
            }
            line[used] = '\0';
            used = 0;
            if (line[0] == '\0')
                continue;
            const char *end;
            unsigned long start = parse_hex(line, &end);
            if (*end != '-')
                continue;
            unsigned long finish = parse_hex(end + 1, &end);
            if (*end == ' ' && finish >= start) {
                lines++;
                total += finish - start;
            }
        }
    }
    int failed = n < 0;
    if (close(fd) != 0 || failed)
        return -1;
    *count = lines;
    *bytes = total;
    return 0;
}

static void test_failed_start(void)
{
    int status;
    pid_t pid = fork();

    if (pid == 0) {
        struct slop_thread t = {0};
        struct rlimit saved;
        struct rlimit zero;
        void *result = NULL;
        int marker;
        int before, after;
        unsigned long before_bytes, after_bytes;

        if (geteuid() == 0 && setuid(65534) != 0)
            _exit(2);
        if (getrlimit(RLIMIT_NPROC, &saved) != 0)
            _exit(3);
        zero.rlim_cur = 0;
        zero.rlim_max = saved.rlim_max;
        if (setrlimit(RLIMIT_NPROC, &zero) != 0)
            _exit(3);
        if (mapping_stats(&before, &before_bytes) != 0)
            _exit(5);
        errno = EIO;
        int ret = slop_thread_start(&t, plain_worker, &marker);
        if (ret != -EAGAIN || errno != EIO)
            _exit(4);
        if (mapping_stats(&after, &after_bytes) != 0 ||
            before <= 0 || after != before || after_bytes != before_bytes)
            _exit(5);
        if (setrlimit(RLIMIT_NPROC, &saved) != 0)
            _exit(6);
        if (slop_thread_start(&t, plain_worker, &marker) != 0)
            _exit(7);
        if (slop_thread_join(&t, &result) != 0 || result != &marker)
            _exit(8);
        _exit(0);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0,
           "failed clone releases stack and TLS and leaves the handle reusable");
}

static void test_exhaustion(void)
{
    int status;
    pid_t pid = fork();

    if (pid == 0) {
        struct slop_thread t = {0};
        struct rlimit limit = {0, 0};
        if (setrlimit(RLIMIT_AS, &limit) != 0)
            _exit(1);
        errno = EIO;
        if (slop_thread_start(&t, quick, NULL) != -ENOMEM || errno != EIO)
            _exit(2);
        pthread_t id = 123;
        if (pthread_create(&id, NULL, quick, NULL) != EAGAIN || id != 123 || errno != EIO)
            _exit(4);
        _exit(slop_thread_join(&t, NULL) == -EINVAL ? 0 : 3);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0, "stack allocation failure leaves handle idle and errno intact");
}

struct counter {
    struct slop_mutex lock;
    int ready;
    unsigned long value;
};

static void *increment(void *arg)
{
    struct counter *c = arg;
    errno = EIO;
    __atomic_add_fetch(&c->ready, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < 2048; i++) {
        slop_mutex_lock(&c->lock);
        c->value++;
        slop_mutex_unlock(&c->lock);
    }
    return errno == EIO ? c : NULL;
}

static void test_mutex(void)
{
    struct counter c = {0};
    struct slop_thread threads[3] = {0};
    int started = 0;
    int ok = 1;
    const struct timespec delay = {0, 1000000};

    slop_mutex_lock(&c.lock);
    while (started < 3 && slop_thread_start(&threads[started], increment, &c) == 0)
        started++;
    /* Hold the lock until the workers have started contending for it. */
    for (int i = 0; i < 3000 && __atomic_load_n(&c.ready, __ATOMIC_ACQUIRE) != 3; i++) {
        if (nanosleep(&delay, NULL) != 0 && errno != EINTR)
            break;
    }
    ok = started == 3 && __atomic_load_n(&c.ready, __ATOMIC_ACQUIRE) == 3 && c.value == 0;
    slop_mutex_unlock(&c.lock);
    for (int i = 0; i < started; i++) {
        void *result = NULL;
        if (slop_thread_join(&threads[i], &result) != 0)
            _exit(1);
        if (result != &c)
            ok = 0;
    }
    expect(ok && c.value == 3 * 2048, "contended mutex protects increments and preserves errno");
}

struct allocation_job {
    int *start;
    unsigned char tag;
};

static void *allocate_blocks(void *arg)
{
    struct allocation_job *job = arg;
    unsigned char *p;
    if (!await(job->start))
        return NULL;
    for (size_t i = 0; i < 128; i++) {
        size_t n = 21 + i;
        void *aligned = NULL;
        p = calloc(n, 1);
        if (p == NULL)
            return NULL;
        if (p[0] != 0 || p[n - 1] != 0) {
            free(p);
            return NULL;
        }
        memset(p, job->tag, n);
        if (posix_memalign(&aligned, 64, n) != 0 || (uintptr_t)aligned % 64 != 0) {
            free(aligned);
            free(p);
            return NULL;
        }
        memset(aligned, job->tag, n);
        unsigned char *grown = realloc(p, n * 3);
        int ok = grown != NULL && memcmp(grown, aligned, n) == 0 && grown[0] == job->tag;
        free(aligned);
        free(grown != NULL ? grown : p);
        if (!ok)
            return NULL;
    }
    p = malloc(1);
    if (p != NULL)
        *p = job->tag;
    return p;
}

static void test_shared_heap(void)
{
    int start = 0;
    struct allocation_job jobs[3] = {{&start, 11}, {&start, 22}, {&start, 33}};
    struct slop_thread threads[3] = {0};
    int started = 0;
    int ok = 1;
    while (started < 3 && slop_thread_start(&threads[started], allocate_blocks, &jobs[started]) == 0)
        started++;
    __atomic_store_n(&start, 1, __ATOMIC_RELEASE);
    if (libc_test_is_init) {
        for (int kind = 0; kind < 2; kind++) {
            int status;
            pid_t pid = kind == 0 ? fork() : slop_clone(0);
            if (pid == 0) {
                unsigned char *child = calloc(64, 1);
                void *aligned = NULL;
                if (child == NULL ||
                    posix_memalign(&aligned, 64, 80) != 0 || aligned == NULL) {
                    free(child);
                    _exit(1);
                }
                free(aligned);
                free(child);
                _exit(0);
            }
            if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
                WEXITSTATUS(status) != 0)
                ok = 0;
        }
    }
    for (int i = 0; i < started; i++) {
        void *p = NULL;
        if (slop_thread_join(&threads[i], &p) != 0)
            _exit(1);
        if (p == NULL || *(unsigned char *)p != jobs[i].tag)
            ok = 0;
        free(p); /* Ownership passes to the creator at join. */
    }
    expect(ok && started == 3, "concurrent calloc, aligned allocation, realloc and cross-thread free");
}

void test_thread(void)
{
    struct exchange e = {0};
    struct slop_thread *t = &e.thread;
    long parent = slop_syscall0(SLOP_SYS_gettid);
    void *result = NULL;
    int live, intact, busy, joined;

    expect(slop_thread_join(t, NULL) == -EINVAL && slop_thread_start(t, NULL, NULL) == -EINVAL,
           "reject inactive join and missing worker function");
    marker = 31;
    errno = EIO;
    if (slop_thread_start(t, worker, &e) != 0) {
        expect(0, "start guarded worker");
        return;
    }
    live = await(&e.ready);
    intact = live && parent > 0 && e.tid > 0 && e.tid != parent &&
             e.slot != (uintptr_t)&errno && e.initial && errno == EIO && marker == 31 &&
             e.local >= (uintptr_t)t->stack + 4096 && e.local < (uintptr_t)t->stack + t->length;
    busy = slop_thread_start(t, quick, &e);
    errno = ENOENT;
    marker = 23;
    __atomic_store_n(&e.resume, 1, __ATOMIC_RELEASE);
    joined = slop_thread_join(t, &result);
    expect(joined == 0 && result == &e, "join returns worker result after TLS handshake");
    if (joined != 0)
        _exit(1); /* Never let the handle go out of scope under a live worker. */
    expect(intact && errno == ENOENT && marker == 23, "live threads have independent TLS and errno");
    expect(busy == -EBUSY && slop_thread_join(t, NULL) == -EINVAL,
           "reject duplicate start and duplicate join");
    /* A leak of the 256 KiB stack per join would exceed the 32 MiB host limit. */
    int rounds = libc_test_malloc_limited ? 160 : 64;
    int maps_before, maps_after;
    unsigned long bytes_before, bytes_after;
    int stats_ok = mapping_stats(&maps_before, &bytes_before) == 0;
    for (int i = 0; i < rounds; i++) {
        result = NULL;
        if (slop_thread_start(t, quick, &e) != 0) {
            expect(0, "reuse joined handle");
            break;
        }
        joined = slop_thread_join(t, &result);
        expect(joined == 0 && result == &e, "short-lived worker has fresh TLS");
        if (joined != 0)
            _exit(1);
    }
    stats_ok &= mapping_stats(&maps_after, &bytes_after) == 0;
    expect(stats_ok && maps_before > 0 && maps_after == maps_before &&
           bytes_after == bytes_before,
           "joining workers releases their TLS and stack mappings");
    test_exhaustion();
    test_failed_start();
    test_mutex();
    test_shared_heap();
    if (libc_test_is_init)
        test_guard();
}
