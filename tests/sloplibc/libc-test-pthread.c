/* Test the public ABI only; no private handles or cleanup hooks. */
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"
#include "slop_syscall.h"

static int wait_for(int *word, int value)
{
    const struct timespec delay = {0, 1000000};
    for (int i = 0; i < 3000; i++) {
        if (__atomic_load_n(word, __ATOMIC_ACQUIRE) == value)
            return 1;
        if (nanosleep(&delay, NULL) != 0 && errno != EINTR)
            break;
    }
    return 0;
}

static pthread_key_t key;
static _Thread_local int local = 7;

struct job {
    pthread_t seen;
    int order;
    int explicit_exit;
};

static void late(void *arg)
{
    struct job *j = arg;
    j->order = j->order * 10 + 3;
}

static void second(void *arg)
{
    struct job *j = arg;
    j->order = j->order * 10 + 2;
    if (__cxa_thread_atexit_impl(late, arg, NULL) != 0)
        j->order = -100;
}

static void first(void *arg)
{
    struct job *j = arg;
    j->order = j->order * 10 + 1;
}

static void destroy_key(void *arg)
{
    struct job *j = arg;
    if (local != 42 || pthread_getspecific(key) != NULL ||
        __cxa_thread_atexit_impl(late, arg, NULL) != 0)
        j->order = -100;
    j->order = j->order * 10 + 4;
}

static void *exercise(void *arg)
{
    struct job *j = arg;
    j->seen = pthread_self();
    if (local != 7 || errno != 0 || pthread_join(j->seen, NULL) != EDEADLK ||
        pthread_setspecific(key, j) != 0 || __cxa_thread_atexit_impl(first, j, NULL) != 0 ||
        __cxa_thread_atexit_impl(second, j, NULL) != 0)
        return NULL;
    local = 42;
    errno = EIO;
    unsigned char *p = malloc(513);
    if (p == NULL)
        return NULL;
    p[512] = 45;
    unsigned char *grown = realloc(p, 8192);
    if (grown == NULL) {
        free(p);
        return NULL;
    }
    int ok = grown[512] == 45 && errno == EIO;
    free(grown);
    if (!ok)
        return NULL;
    if (j->explicit_exit)
        pthread_exit(j);
    return j;
}

static int batch(const pthread_attr_t *attr)
{
    struct job jobs[4] = {0};
    pthread_t ids[4];
    int n = 0, ok = 1;
    errno = EBADF;
    for (; n < 4; n++) {
        jobs[n].explicit_exit = n & 1;
        if (pthread_create(&ids[n], attr, exercise, &jobs[n]) != 0)
            break;
    }
    for (int i = n - 1; i >= 0; i--) {
        void *out = NULL;
        if (pthread_join(ids[i], &out) != 0)
            _exit(1);
        if (out != &jobs[i] || jobs[i].order != 23143 || !pthread_equal(ids[i], jobs[i].seen) ||
            pthread_equal(ids[i], pthread_self()) || pthread_join(ids[i], NULL) != ESRCH)
            ok = 0;
    }
    return ok && n == 4 && local == 7 && errno == EBADF;
}

static int resume;
static int completed;

static void notify(void *arg)
{
    (void)arg;
    __atomic_add_fetch(&completed, 1, __ATOMIC_RELEASE);
}

static void *detached(void *arg)
{
    if (__cxa_thread_atexit_impl(notify, NULL, NULL) != 0 || !wait_for(&resume, 1))
        _exit(1);
    return arg;
}

static void *echo(void *arg)
{
    return arg;
}

static void check_fork(pthread_t id)
{
    int status;
    pid_t pid = fork();
    if (pid == 0) {
        pthread_t child;
        void *out = NULL;
        if (pthread_join(id, NULL) != ESRCH || pthread_create(&child, NULL, echo, &child) != 0 ||
            pthread_join(child, &out) != 0 || out != &child)
            _exit(1);
        _exit(0);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0, "fork discards other thread IDs and allows fresh workers");
}

static void *publish_tid(void *arg)
{
    __atomic_store_n((int *)arg, (int)slop_syscall0(SLOP_SYS_gettid), __ATOMIC_RELEASE);
    return NULL;
}

static int late_detach(void)
{
    pthread_t id;
    int tid = 0;
    if (pthread_create(&id, NULL, publish_tid, &tid) != 0)
        return 0;
    for (int i = 0; i < 3000; i++) {
        int task = __atomic_load_n(&tid, __ATOMIC_ACQUIRE);
        if (task > 0) {
            long r = slop_syscall3(SLOP_SYS_tgkill, getpid(), task, 0);
            if (r == -ESRCH)
                return pthread_detach(id) == 0;
            if (r != 0)
                break;
        }
        const struct timespec delay = {0, 1000000};
        if (nanosleep(&delay, NULL) != 0 && errno != EINTR)
            break;
    }
    _exit(1);
}

static void test_detach(pthread_attr_t *attr)
{
    pthread_t id;
    if (pthread_create(&id, attr, detached, NULL) != 0) {
        expect(0, "create detach target");
        return;
    }
    expect(pthread_detach(id) == 0 && pthread_join(id, NULL) == EINVAL &&
           pthread_detach(id) == EINVAL, "detached live thread rejects join and second detach");
    if (libc_test_is_init)
        check_fork(id);
    __atomic_store_n(&resume, 1, __ATOMIC_RELEASE);
    int ok = wait_for(&completed, 1);
    int rounds = libc_test_malloc_limited || libc_test_is_init ? 160 : 8;
    for (int i = 0; ok && i < rounds; i++) {
        int state = i & 1 ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE;
        ok = pthread_attr_setdetachstate(attr, state) == 0 &&
             pthread_create(&id, attr, detached, NULL) == 0 && wait_for(&completed, i + 2);
        if (ok && state == PTHREAD_CREATE_JOINABLE)
            ok = pthread_detach(id) == 0;
    }
    expect(ok, "detached workers run TLS destructors and reclaim stack mappings");
    /* A leak of 20 default stacks would exceed the 32 MiB address limit. */
    for (int i = 0; ok && i < (libc_test_malloc_limited ? 20 : 1); i++)
        ok = late_detach();
    expect(ok, "detach reclaims workers after kernel task exit");
}

struct race {
    pthread_t target;
    int ready;
    int release;
    int claimed;
};

static void *wait_release(void *arg)
{
    struct race *r = arg;
    return wait_for(&r->release, 1) ? arg : NULL;
}

static void *try_join(void *arg)
{
    struct race *r = arg;
    void *result = NULL;
    __atomic_add_fetch(&r->ready, 1, __ATOMIC_RELEASE);
    if (!wait_for(&r->ready, 2))
        return NULL;
    int ret = pthread_join(r->target, &result);
    if (ret == EINVAL) {
        __atomic_store_n(&r->release, 1, __ATOMIC_RELEASE);
        return arg;
    }
    if (ret == 0 && result == arg) {
        __atomic_add_fetch(&r->claimed, 1, __ATOMIC_RELAXED);
        return arg;
    }
    return NULL;
}

static void test_join_race(void)
{
    struct race r = {0};
    pthread_t a, b;
    void *x = NULL, *y = NULL;
    if (pthread_create(&r.target, NULL, wait_release, &r) != 0 ||
        pthread_create(&a, NULL, try_join, &r) != 0 ||
        pthread_create(&b, NULL, try_join, &r) != 0 ||
        pthread_join(a, &x) != 0 || pthread_join(b, &y) != 0)
        _exit(1);
    expect(x == &r && y == &r && r.claimed == 1 && pthread_detach(r.target) == ESRCH,
           "only one competing joiner can reap a live worker");
}

void test_pthread(void)
{
    pthread_attr_t attr;
    pthread_t id = 0;
    size_t size;
    int state;
    expect(pthread_create(&id, NULL, NULL, NULL) == EINVAL && id == 0 &&
           pthread_join(0, NULL) == ESRCH && pthread_join(pthread_self(), NULL) == EDEADLK &&
           __cxa_thread_atexit_impl(NULL, NULL, NULL) != 0, "reject invalid thread operations");
    expect(pthread_getattr_np(pthread_self(), &attr) == EOPNOTSUPP &&
           pthread_getattr_np(pthread_self(), NULL) == EINVAL,
           "pthread_getattr_np rejects the initial thread with EOPNOTSUPP");
    expect(pthread_attr_init(&attr) == 0 && pthread_attr_getstacksize(&attr, &size) == 0 &&
           size == 2 * 1024 * 1024 && pthread_attr_getdetachstate(&attr, &state) == 0 &&
           state == PTHREAD_CREATE_JOINABLE && pthread_attr_setdetachstate(&attr, 3) == EINVAL &&
           pthread_attr_setstacksize(&attr, 1) == EINVAL &&
           pthread_attr_setguardsize(&attr, (size_t)-1) == EINVAL &&
           pthread_attr_setstacksize(&attr, 256 * 1024 + 1) == 0 &&
           pthread_attr_setguardsize(&attr, 8192) == 0 &&
           pthread_attr_getguardsize(&attr, &size) == 0 && size == 8192,
           "pthread defaults and checked stack/guard attributes");
    if (pthread_key_create(&key, destroy_key) != 0) {
        expect(0, "allocate stress key");
        return;
    }
    int ok = batch(NULL);
    int rounds = libc_test_is_init ? 64 : 8;
    for (int i = 0; ok && i < rounds; i++)
        ok = batch(&attr);
    expect(ok, "public thread stress: joins, explicit exit, TLS and key destructor order");
    expect(pthread_key_delete(key) == 0, "delete stress key");
    test_join_race();
    test_detach(&attr);
    expect(pthread_attr_destroy(&attr) == 0 && pthread_create(&id, &attr, exercise, NULL) == EINVAL,
           "destroyed attributes rejected");
}

static int registrations;
static int registrars;
static void count_exit(void)
{
    registrations++;
    if (registrations == 32)
        (void)printf("32");
}

static void *register_handlers(void *arg)
{
    __atomic_add_fetch(&registrars, 1, __ATOMIC_RELEASE);
    if (!wait_for(&registrars, 4))
        return NULL;
    for (int i = 0; i < 8; i++)
        if (atexit(count_exit) != 0)
            return NULL;
    return arg;
}

static void main_tls(void *arg)
{
    (void)arg;
    (void)printf("TLS:");
}

int test_parallel_exit(void)
{
    pthread_t ids[4];
    for (int i = 0; i < 4; i++)
        if (pthread_create(&ids[i], NULL, register_handlers, &registrations) != 0)
            _exit(1);
    for (int i = 0; i < 4; i++) {
        void *result;
        if (pthread_join(ids[i], &result) != 0 || result != &registrations)
            _exit(1);
    }
    return atexit(count_exit) == 0 || __cxa_thread_atexit_impl(main_tls, NULL, NULL) != 0;
}

static void last_handler(void)
{
    pthread_t id;
    void *result;
    if (pthread_create(&id, NULL, echo, &id) != 0 ||
        pthread_join(id, &result) != 0 || result != &id)
        _exit(1);
    (void)printf("done");
}

static void *last_worker(void *arg)
{
    (void)printf("last:");
    return arg;
}

void test_last_thread(void)
{
    pthread_t id;
    if (atexit(last_handler) == 0 && pthread_create(&id, NULL, last_worker, NULL) == 0)
        pthread_exit(NULL);
}
