/* Private locks for libc internals. Never allocate or change errno here. */
#include <errno.h>
#include <unistd.h>

#include "env.h"
#include "mutex.h"
#include "slop_syscall.h"

#define FUTEX_WAIT_PRIVATE 128
#define FUTEX_WAKE_PRIVATE 129

enum { UNLOCKED, LOCKED, CONTENDED };

struct slop_mutex slop_heap_mutex;
struct slop_mutex slop_keys_mutex;
struct slop_mutex slop_tz_mutex;
struct slop_mutex slop_env_mutex;
struct slop_mutex slop_streams_mutex;
void (*slop_stdio_child)(void);

void slop_before_fork(void)
{
    slop_mutex_lock(&slop_streams_mutex);
    slop_mutex_lock(&slop_tz_mutex);
    slop_mutex_lock(&slop_env_mutex);
    slop_mutex_lock(&slop_keys_mutex);
    slop_mutex_lock(&slop_heap_mutex);
}

void slop_after_fork(int child)
{
    slop_mutex_unlock(&slop_heap_mutex);
    slop_mutex_unlock(&slop_keys_mutex);
    if (child)
        slop_env_child_locked();
    slop_mutex_unlock(&slop_env_mutex);
    slop_mutex_unlock(&slop_tz_mutex);
    if (child) {
        void (*reset)(void) = __atomic_load_n(&slop_stdio_child, __ATOMIC_ACQUIRE);
        if (reset != NULL)
            reset();
    }
    slop_mutex_unlock(&slop_streams_mutex);
}

int slop_mutex_trylock(struct slop_mutex *lock)
{
    int expected = UNLOCKED;
    return __atomic_compare_exchange_n(&lock->state, &expected, LOCKED, 0,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

void slop_mutex_lock(struct slop_mutex *lock)
{
    if (slop_mutex_trylock(lock))
        return;

    /* A slow-path winner keeps CONTENDED so its unlock passes the wake
     * along. The kernel compares the word before sleeping, closing the
     * race with an unlock between exchange and wait. */
    while (__atomic_exchange_n(&lock->state, CONTENDED, __ATOMIC_ACQUIRE) != UNLOCKED) {
        long ret = slop_syscall4(SLOP_SYS_futex, (long)&lock->state,
                                 FUTEX_WAIT_PRIVATE, CONTENDED, 0);
        if (ret != 0 && ret != -EAGAIN && ret != -EINTR)
            _exit(134); /* No safe unlocked fallback for a broken internal lock. */
    }
}

void slop_mutex_unlock(struct slop_mutex *lock)
{
    int old = __atomic_exchange_n(&lock->state, UNLOCKED, __ATOMIC_RELEASE);
    if (old == CONTENDED) {
        long ret = slop_syscall3(SLOP_SYS_futex, (long)&lock->state, FUTEX_WAKE_PRIVATE, 1);
        if (ret < 0)
            _exit(134);
    } else if (old != LOCKED) {
        _exit(134);
    }
}
