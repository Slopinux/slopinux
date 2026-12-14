/*
 * Process termination: exit and atexit (C17 7.22.4), D-016. abort is in abort.c, so
 * programs that never abort do not link it.
 */

#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

#include "startup.h"

/* C17 7.22.4.2: at least 32 registrations must be supported. */
#define ATEXIT_MAX 32

static void (*handlers[ATEXIT_MAX])(void);
static int handler_count;

int atexit(void (*func)(void))
{
    if (func == NULL || handler_count >= ATEXIT_MAX)
        return -1;
    handlers[handler_count++] = func;
    return 0;
}

void exit(int status)
{
    /* Reverse order of registration. Each handler is removed before it runs, so a
     * handler that registers another, or calls exit, never repeats one. */
    while (handler_count > 0) {
        void (*func)(void) = handlers[--handler_count];

        func();
    }
    void (*flush)(void) = __atomic_load_n(&slop_exit_flush, __ATOMIC_ACQUIRE);
    if (flush != NULL)
        flush();
    _exit(status);
}
