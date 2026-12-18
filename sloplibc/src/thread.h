#ifndef SLOP_THREAD_H
#define SLOP_THREAD_H

#include "startup.h"

/* Private single-owner joinable worker (D-156). Zero-initialize the handle,
 * keep it at a stable address until join, and join only from the creator.
 * Public pthread handles wrap this private storage. */
struct slop_thread {
    void *stack;
    size_t length;
    size_t guard;
    struct slop_tls tls;
    int tid;
    int finished;
    void *(*run)(void *);
    void *arg;
    void *result;
};

/* Zero on success, negative errno on failure. A failed wait does not transfer
 * ownership or release the worker's mappings; the creator can retry join. */
int slop_thread_start(struct slop_thread *t, void *(*run)(void *), void *arg);
int slop_thread_launch(struct slop_thread *t, void *(*run)(void *), void *arg,
                       size_t stack, size_t guard);
extern _Thread_local struct slop_thread *slop_running;
extern unsigned long slop_live_threads;
int slop_thread_join(struct slop_thread *t, void **result);
void slop_thread_destroy_values(void);

#endif
