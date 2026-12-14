/* Minimal x86_64 thread lifecycle. No heap allocation or global thread list. */
#include <errno.h>
#include <sys/auxv.h>
#include <sys/mman.h>

#include "env.h"
#include "slop_syscall.h"
#include "thread.h"
#include "userdb.h"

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

/* Called on the new stack by thread-start.S. Publishing the result and
 * relinquishing the stack are separate events; join needs both. */
void slop_thread_run(struct slop_thread *t)
{
    t->result = t->run(t->arg);
    slop_thread_destroy_values();
    slop_userdb_thread_exit();
    slop_env_thread_exit();
    __atomic_store_n(&t->finished, 1, __ATOMIC_RELEASE);
}

static int release(struct slop_thread *t)
{
    long ret;

    if (t->tls.base != NULL) {
        ret = slop_syscall2(SLOP_SYS_munmap, (long)t->tls.base, (long)t->tls.length);
        if (ret != 0)
            return (int)ret;
        t->tls.base = NULL;
    }
    ret = slop_syscall2(SLOP_SYS_munmap, (long)t->stack, (long)t->length);
    if (ret != 0)
        return (int)ret;
    *t = (struct slop_thread){0};
    return 0;
}

int slop_thread_start(struct slop_thread *t, void *(*run)(void *), void *arg)
{
    const long flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                       CLONE_THREAD | CLONE_SYSVSEM | CLONE_SETTLS |
                       CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    size_t page = getauxval(AT_PAGESZ);
    long base, ret;
    int cleanup;

    if (t == NULL || run == NULL || page != 4096)
        return -EINVAL;
    if (t->stack != NULL)
        return -EBUSY;
    base = slop_syscall6(SLOP_SYS_mmap, 0, STACK_BYTES + page, PROT_NONE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (slop_syscall_failed(base))
        return (int)base;
    t->stack = (void *)base;
    t->length = STACK_BYTES + page;
    /* Leave the low page inaccessible beneath the downward-growing stack. */
    ret = slop_syscall3(SLOP_SYS_mprotect, base + page, STACK_BYTES, PROT_READ | PROT_WRITE);
    if (ret == 0)
        ret = slop_tls_prepare(slop_auxv, &t->tls);
    if (ret == 0 && !t->tls.tp)
        ret = -EINVAL;
    if (ret == 0) {
        t->run = run;
        t->arg = arg;
        ret = slop_thread_clone(flags, (unsigned char *)t->stack + t->length,
                                &t->tid, t->tls.tp, t);
        /* Never store the returned tid: the kernel may have cleared it already. */
        if (ret > 0)
            return 0;
    }
    cleanup = release(t);
    return cleanup != 0 ? cleanup : (int)ret;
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
    ret = release(t);
    if (ret == 0 && result != NULL)
        *result = value;
    return ret;
}
