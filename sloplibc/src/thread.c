/* Minimal x86_64 thread lifecycle. No heap allocation or global thread list. */
#include <errno.h>
#include <pthread.h>
#include <sys/auxv.h>
#include <sys/mman.h>

#include "slop_syscall.h"
#include "thread.h"

#define STACK_BYTES (256UL * 1024)
#define CLONE_VM             0x00000100
#define CLONE_FS             0x00000200
#define CLONE_FILES          0x00000400
#define CLONE_SIGHAND        0x00000800
#define CLONE_THREAD         0x00010000
#define CLONE_SYSVSEM        0x00040000
#define CLONE_SETTLS         0x00080000
#define CLONE_PARENT_SETTID  0x00100000
#define CLONE_CHILD_CLEARTID 0x00200000
#define FUTEX_WAIT 0

long slop_thread_clone(long flags, void *top, int *tid, uintptr_t tp, struct slop_thread *t);

/* Called on the new stack by thread-start.S. */
void slop_thread_run(struct slop_thread *t)
{
    slop_running = t;
    pthread_exit(t->run(t->arg));
}

static int release(struct slop_thread *t, int failed_start)
{
    long tls_error = 0;

    if (t->tls.base != NULL) {
        tls_error = slop_syscall2(SLOP_SYS_munmap, (long)t->tls.base, (long)t->tls.length);
        if (tls_error != 0 && !failed_start)
            return (int)tls_error;
        if (tls_error == 0)
            t->tls.base = NULL;
    }
    long ret = slop_syscall2(SLOP_SYS_munmap, (long)t->stack, (long)t->length);
    if (ret != 0 && !failed_start)
        return (int)ret;
    *t = (struct slop_thread){0};
    return (int)(tls_error != 0 ? tls_error : ret);
}

int slop_thread_start(struct slop_thread *t, void *(*run)(void *), void *arg)
{
    return slop_thread_launch(t, run, arg, STACK_BYTES, 4096);
}

int slop_thread_launch(struct slop_thread *t, void *(*run)(void *), void *arg,
                       size_t stack, size_t guard)
{
    const long flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                       CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS |
                       CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    size_t page = getauxval(AT_PAGESZ);
    long base, ret;

    if (t == NULL || run == NULL || page != 4096 || stack < PTHREAD_STACK_MIN ||
        stack > INTPTR_MAX - page || guard > INTPTR_MAX - page)
        return -EINVAL;
    stack = (stack + page - 1) & ~(page - 1);
    guard = (guard + page - 1) & ~(page - 1);
    if (stack > INTPTR_MAX - guard)
        return -EINVAL;
    if (t->stack != NULL)
        return -EBUSY;
    base = slop_syscall6(SLOP_SYS_mmap, 0, stack + guard, PROT_NONE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (slop_syscall_failed(base))
        return (int)base;
    t->stack = (void *)base;
    t->length = stack + guard;
    t->guard = guard;
    ret = slop_syscall3(SLOP_SYS_mprotect, base + guard, stack, PROT_READ | PROT_WRITE);
    if (ret == 0)
        ret = slop_tls_prepare(slop_auxv, &t->tls);
    if (ret == 0 && !t->tls.tp)
        ret = -EINVAL;
    if (ret == 0) {
        t->run = run;
        t->arg = arg;
        __atomic_add_fetch(&slop_live_threads, 1, __ATOMIC_RELAXED);
        ret = slop_thread_clone(flags, (unsigned char *)t->stack + t->length,
                                &t->tid, t->tls.tp, t);
        /* Never store the returned tid: the kernel may have cleared it already. */
        if (ret > 0)
            return 0;
        __atomic_sub_fetch(&slop_live_threads, 1, __ATOMIC_RELAXED);
    }
    /* No worker exists. Unlike join, there is no owner to retry a failed
     * cleanup. Attempt both mappings and preserve the original start error. */
    (void)release(t, 1);
    return (int)ret;
}

int slop_thread_join(struct slop_thread *t, void **result)
{
    void *value;
    int tid, ret;

    if (t == NULL || t->stack == NULL)
        return -EINVAL;
    /* Linux clears child_tid at exit and wakes a shared (not PRIVATE) futex.
     * The expected-value check covers exit between the load and the wait. */
    while ((tid = __atomic_load_n(&t->tid, __ATOMIC_ACQUIRE)) != 0) {
        ret = (int)slop_syscall4(SLOP_SYS_futex, (long)&t->tid, FUTEX_WAIT, tid, 0);
        if (ret != 0 && ret != -EAGAIN && ret != -EINTR)
            return ret;
    }
    if (!__atomic_load_n(&t->finished, __ATOMIC_ACQUIRE))
        return -EIO;
    value = t->result;
    ret = release(t, 0);
    if (ret == 0 && result != NULL)
        *result = value;
    return ret;
}
