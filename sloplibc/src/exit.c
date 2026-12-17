/*
 * Process termination: exit and atexit (C17 7.22.4), D-016. abort is in abort.c, so
 * programs that never abort do not link it.
 */

#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

#include "mutex.h"
#include "startup.h"

/* C17 7.22.4.2: at least 32 registrations must be supported. */
#define ATEXIT_MAX 32

static void (*handlers[ATEXIT_MAX])(void);
static int handler_count;

/* Static ELF TLS destructors. There is no dynamic loader or DSO unloading. */
struct tls_dtor {
    void (*run)(void *);
    void *arg;
    struct tls_dtor *next;
};
static _Thread_local struct tls_dtor *dtors;

int __cxa_thread_atexit_impl(void (*run)(void *), void *arg, void *dso)
{
    (void)dso;
    if (run == NULL)
        return -1;
    struct tls_dtor *d = malloc(sizeof *d);
    if (d == NULL)
        return -1;
    *d = (struct tls_dtor){run, arg, dtors};
    dtors = d;
    return 0;
}

void slop_tls_destruct(void)
{
    while (dtors != NULL) {
        struct tls_dtor d = *dtors;
        free(dtors);
        dtors = d.next;
        d.run(d.arg);
    }
}

int atexit(void (*func)(void))
{
    slop_mutex_lock(&slop_exit_mutex);
    if (func == NULL || slop_exit_closed || handler_count >= ATEXIT_MAX) {
        slop_mutex_unlock(&slop_exit_mutex);
        return -1;
    }
    handlers[handler_count++] = func;
    slop_mutex_unlock(&slop_exit_mutex);
    return 0;
}

void exit(int status)
{
    /* Only the first caller drains callbacks. A recursive exit by that
     * thread continues where it left off. exit_group ends any waiters. */
    if (!slop_exiting) {
        slop_mutex_lock(&slop_exit_gate);
        slop_exiting = 1;
    }
    slop_tls_destruct();
    /* Reverse order of registration. Each handler is removed before it runs, so a
     * handler that registers another, or calls exit, never repeats one. */
    for (;;) {
        slop_mutex_lock(&slop_exit_mutex);
        if (handler_count == 0) {
            slop_exit_closed = 1;
            slop_mutex_unlock(&slop_exit_mutex);
            break;
        }
        void (*func)(void) = handlers[--handler_count];
        slop_mutex_unlock(&slop_exit_mutex);
        func();
    }
    void (*flush)(void) = __atomic_load_n(&slop_exit_flush, __ATOMIC_ACQUIRE);
    if (flush != NULL)
        flush();
    _exit(status);
}
