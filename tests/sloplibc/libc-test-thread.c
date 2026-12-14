/* Internal worker tests. Only the creator reports failures or calls stdio. */
#include <errno.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"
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
        _exit(slop_thread_join(&t, NULL) == -EINVAL ? 0 : 3);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0, "stack allocation failure leaves handle idle and errno intact");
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
    test_exhaustion();
    if (libc_test_is_init)
        test_guard();
}
