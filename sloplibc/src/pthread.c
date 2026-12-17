/* Native thread handles are IDs, never pointers supplied by callers. */
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

#include "env.h"
#include "mutex.h"
#include "slop_syscall.h"
#include "thread.h"
#include "userdb.h"

struct slop_pthread {
    struct slop_thread worker;
    struct slop_pthread *next;
    pthread_t id;
    int detached;
    int joining;
    int finishing;
    void *(*run)(void *);
    void *arg;
};

static _Thread_local pthread_t self;
static pthread_t next_id;

static pthread_t new_id(void)
{
    pthread_t id = __atomic_add_fetch(&next_id, 1, __ATOMIC_RELAXED);
    if (id == 0)
        _exit(134); /* Never reuse a stale ID on wrap. */
    return id;
}

pthread_t pthread_self(void)
{
    if (self == 0)
        self = new_id();
    return self;
}

int pthread_equal(pthread_t a, pthread_t b)
{
    return a == b;
}

/* Access the registry only under slop_threads_mutex. */
static struct slop_pthread **find(pthread_t id)
{
    struct slop_pthread **link = &slop_threads;
    while (*link != NULL && (*link)->id != id)
        link = &(*link)->next;
    return link;
}

int pthread_getattr_np(pthread_t id, pthread_attr_t *attr)
{
    if (!attr)
        return EINVAL;
    struct slop_thread *t = slop_running;
    if (!t || id != pthread_self())
        return EOPNOTSUPP;
    slop_mutex_lock(&slop_threads_mutex);
    struct slop_pthread *p = *find(id);
    *attr = (pthread_attr_t){
        .stack_size = t->length - t->guard,
        .stack_addr = (unsigned char *)t->stack + t->guard,
        .guard_size = t->guard,
        .detach_state = p && p->detached ? PTHREAD_CREATE_DETACHED : PTHREAD_CREATE_JOINABLE,
    };
    slop_mutex_unlock(&slop_threads_mutex);
    return 0;
}

static void *start(void *arg)
{
    struct slop_pthread *p = arg;
    self = p->id;
    return p->run(p->arg);
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*run)(void *), void *arg)
{
    pthread_attr_t defaults;
    if (thread == NULL || run == NULL)
        return EINVAL;
    if (attr == NULL) {
        pthread_attr_init(&defaults);
        attr = &defaults;
    }
    if (attr->detach_state != PTHREAD_CREATE_JOINABLE &&
        attr->detach_state != PTHREAD_CREATE_DETACHED)
        return EINVAL;
    int saved = errno;
    struct slop_pthread *p = calloc(1, sizeof *p);
    errno = saved;
    if (p == NULL)
        return EAGAIN;
    p->id = new_id();
    p->run = run;
    p->arg = arg;
    p->detached = attr->detach_state == PTHREAD_CREATE_DETACHED;
    /* A fast child cannot retire its handle before publication. */
    slop_mutex_lock(&slop_threads_mutex);
    int ret = slop_thread_launch(&p->worker, start, p, attr->stack_size, attr->guard_size);
    if (ret == 0) {
        p->next = slop_threads;
        slop_threads = p;
        *thread = p->id;
    }
    slop_mutex_unlock(&slop_threads_mutex);
    if (ret != 0)
        free(p);
    return ret == -ENOMEM ? EAGAIN : -ret;
}

static int collect(pthread_t id, void **result, int detach)
{
    if (!detach && id == pthread_self())
        return EDEADLK;
    slop_mutex_lock(&slop_threads_mutex);
    struct slop_pthread *p = *find(id);
    if (p == NULL || p->joining || p->detached) {
        int error = p == NULL ? ESRCH : EINVAL;
        slop_mutex_unlock(&slop_threads_mutex);
        return error;
    }
    if (detach && !p->finishing) {
        p->detached = 1;
        slop_mutex_unlock(&slop_threads_mutex);
        return 0;
    }
    /* A late detach reaps the already finishing thread like a join. */
    p->joining = 1;
    slop_mutex_unlock(&slop_threads_mutex);
    int ret = slop_thread_join(&p->worker, result);
    slop_mutex_lock(&slop_threads_mutex);
    if (ret == 0)
        *find(id) = p->next;
    else
        p->joining = 0;
    slop_mutex_unlock(&slop_threads_mutex);
    if (ret == 0)
        free(p);
    return -ret;
}

int pthread_join(pthread_t thread, void **result)
{
    return collect(thread, result, 0);
}

int pthread_detach(pthread_t thread)
{
    return collect(thread, NULL, 1);
}

void slop_thread_retire(void *tls, size_t tls_size, void *stack, size_t stack_size)
    __attribute__((noreturn));

void pthread_exit(void *result)
{
    slop_tls_destruct();
    slop_thread_destroy_values();
    slop_tls_destruct(); /* A key destructor may have initialized more TLS. */
    if (__atomic_sub_fetch(&slop_live_threads, 1, __ATOMIC_ACQ_REL) == 0) {
        /* Workers joined by an exit handler must not enter exit themselves. */
        __atomic_store_n(&slop_live_threads, 1, __ATOMIC_RELEASE);
        exit(0); /* Keep this thread's libc buffers live for atexit handlers. */
    }
    slop_userdb_thread_exit();
    slop_env_thread_exit();
    struct slop_thread *t = slop_running;
    if (t != NULL) {
        slop_mutex_lock(&slop_threads_mutex);
        struct slop_pthread **link = find(self);
        struct slop_pthread *p = *link;
        if (p != NULL && p->detached) {
            *link = p->next;
            slop_mutex_unlock(&slop_threads_mutex);
            struct slop_tls tls = t->tls;
            void *stack = t->stack;
            size_t length = t->length;
            /* The kernel must not clear a word in a freed handle. No
             * userspace signal frame may be installed during self-unmap. */
            unsigned long mask = ~0UL;
            if (slop_syscall4(SLOP_SYS_rt_sigprocmask, 0, (long)&mask, 0, sizeof mask) != 0 ||
                slop_syscall1(SLOP_SYS_set_tid_address, 0) <= 0)
                _exit(134);
            free(p);
            slop_thread_retire(tls.base, tls.length, stack, length);
        }
        if (p != NULL)
            p->finishing = 1;
        slop_mutex_unlock(&slop_threads_mutex);
        t->result = result;
        __atomic_store_n(&t->finished, 1, __ATOMIC_RELEASE);
    }
    (void)slop_syscall1(SLOP_SYS_exit, 0);
    _exit(134);
}
