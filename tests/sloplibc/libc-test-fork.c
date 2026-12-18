/*
 * Shared lock stress across fork and slop_clone (#233, #234, #235).
 *
 * Three workers keep using the heap, pthread-key and timezone APIs while the main
 * thread repeatedly forks and clones. Each child uses the same APIs before exiting.
 * A lock taken on one of the fork paths but not released in the child deadlocks its
 * caller; the child's alarm turns that into a failed test instead of a hung suite.
 */

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc-test.h"
#include "thread.h"

#define STRESS_TZ "CET-1CEST,M3.5.0,M10.5.0/3"

struct stress {
    int started;
    int stop;
    int errors;
};

static void stress_failure(struct stress *s)
{
    __atomic_store_n(&s->errors, 1, __ATOMIC_RELEASE);
}

static void *heap_loop(void *arg)
{
    struct stress *s = arg;

    __atomic_add_fetch(&s->started, 1, __ATOMIC_ACQ_REL);
    while (!__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE)) {
        /* One reused size keeps the debug allocator's free list constant. */
        unsigned char *p = malloc(256);

        if (p == NULL) {
            stress_failure(s);
            break;
        }
        memset(p, 0x11, 256);
        if (p[0] != 0x11 || p[255] != 0x11) {
            stress_failure(s);
            free(p);
            break;
        }
        free(p);
    }
    return arg;
}

static void *key_loop(void *arg)
{
    struct stress *s = arg;

    __atomic_add_fetch(&s->started, 1, __ATOMIC_ACQ_REL);
    while (!__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE)) {
        pthread_key_t key;

        if (pthread_key_create(&key, NULL) != 0 ||
            pthread_setspecific(key, &key) != 0 ||
            pthread_getspecific(key) != &key ||
            pthread_key_delete(key) != 0) {
            stress_failure(s);
            break;
        }
    }
    return arg;
}

static int zone_ok(void)
{
    const time_t winter = 1700000000L;
    const time_t summer = 1720000000L;
    struct tm a;
    struct tm b;

    return localtime_r(&winter, &a) == &a && localtime_r(&summer, &b) == &b &&
           a.tm_gmtoff == 3600 && strcmp(a.tm_zone, "CET") == 0 &&
           b.tm_gmtoff == 7200 && strcmp(b.tm_zone, "CEST") == 0 &&
           mktime(&a) == winter && mktime(&b) == summer;
}

static void *time_loop(void *arg)
{
    struct stress *s = arg;

    __atomic_add_fetch(&s->started, 1, __ATOMIC_ACQ_REL);
    while (!__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE)) {
        tzset();
        if (!zone_ok()) {
            stress_failure(s);
            break;
        }
    }
    return arg;
}

static int wait_child(pid_t pid)
{
    const struct timespec tick = {0, 1000000};
    int status = 0;

    for (int i = 0; i < 20000; i++) {
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid)
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        if (done < 0)
            return 0;
        if (nanosleep(&tick, NULL) != 0 && errno != EINTR)
            break;
    }
    (void)kill(pid, SIGKILL);
    (void)waitpid(pid, &status, 0);
    return 0;
}

static int child_smoke(void)
{
    unsigned char *a = malloc(53);
    void *b = NULL;
    unsigned char *c;
    pthread_key_t key;
    int ok;

    if (a == NULL)
        return 0;
    memset(a, 0x5a, 53);
    if (posix_memalign(&b, 128, 77) != 0 || b == NULL || (uintptr_t)b % 128 != 0) {
        free(a);
        free(b);
        return 0;
    }
    memset(b, 0xa5, 77);
    c = realloc(a, 150);
    if (c == NULL || c[0] != 0x5a || c[52] != 0x5a || ((unsigned char *)b)[76] != 0xa5) {
        free(c != NULL ? c : a);
        free(b);
        return 0;
    }
    free(c);
    free(b);
    if (pthread_key_create(&key, NULL) != 0 ||
        pthread_setspecific(key, &key) != 0 ||
        pthread_getspecific(key) != &key ||
        pthread_key_delete(key) != 0)
        return 0;
    tzset();
    ok = zone_ok();
    return ok;
}

void test_fork_locks(void)
{
    struct stress s = {0};
    struct slop_thread threads[3] = {{0}};
    int started = 0;
    int ok = 1;

    if (setenv("TZ", STRESS_TZ, 1) != 0 ||
        setenv("TZDIR", "./slop-no-zoneinfo", 1) != 0) {
        expect(0, "configure the fork-lock stress timezone");
        return;
    }
    tzset();
    if (slop_thread_start(&threads[0], heap_loop, &s) != 0 ||
        slop_thread_start(&threads[1], key_loop, &s) != 0 ||
        slop_thread_start(&threads[2], time_loop, &s) != 0) {
        expect(0, "start fork-lock stress workers");
        __atomic_store_n(&s.stop, 1, __ATOMIC_RELEASE);
    } else {
        const struct timespec tick = {0, 1000000};
        for (int i = 0; i < 3000; i++) {
            if (__atomic_load_n(&s.started, __ATOMIC_ACQUIRE) == 3)
                break;
            if (nanosleep(&tick, NULL) != 0 && errno != EINTR)
                break;
        }
        started = __atomic_load_n(&s.started, __ATOMIC_ACQUIRE) == 3;
        for (int i = 0; started && ok && i < 32; i++) {
            pid_t pid = (i & 1) ? slop_clone(0) : fork();

            if (pid < 0) {
                ok = 0;
                break;
            }
            if (pid == 0) {
                if (!child_smoke())
                    _exit(2);
                _exit(0);
            }
            if (!wait_child(pid))
                ok = 0;
        }
        __atomic_store_n(&s.stop, 1, __ATOMIC_RELEASE);
    }
    for (int i = 0; i < 3; i++) {
        void *result = NULL;

        if (threads[i].stack != NULL) {
            if (slop_thread_join(&threads[i], &result) != 0)
                _exit(1);
            if (result != &s)
                ok = 0;
        }
    }
    if (__atomic_load_n(&s.errors, __ATOMIC_ACQUIRE) != 0)
        ok = 0;
    expect(started && ok, "heap, key and timezone locks survive fork and slop_clone");
}
