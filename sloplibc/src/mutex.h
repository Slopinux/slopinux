#ifndef SLOP_MUTEX_H
#define SLOP_MUTEX_H

/* Process-private, non-recursive, zero-initialized. Only the owner unlocks;
 * the object must remain at a fixed address until all users have finished. */
struct slop_mutex {
    int state;
};

int slop_mutex_trylock(struct slop_mutex *lock);
void slop_mutex_lock(struct slop_mutex *lock);
void slop_mutex_unlock(struct slop_mutex *lock);

/* Process-copy paths also take this lock to snapshot a consistent arena. */
extern struct slop_mutex slop_heap_mutex;
extern struct slop_mutex slop_keys_mutex;
extern struct slop_mutex slop_threads_mutex;
extern struct slop_pthread *slop_threads;
extern struct slop_mutex slop_tz_mutex;
extern struct slop_mutex slop_env_mutex;
extern struct slop_mutex slop_streams_mutex;
extern struct slop_mutex slop_exit_mutex;
extern struct slop_mutex slop_exit_gate;
extern _Thread_local int slop_exiting;
extern int slop_exit_closed;
extern void (*slop_stdio_child)(void);

/* Snapshot shared libc metadata in the same lock order on both fork paths. */
void slop_before_fork(void);
void slop_after_fork(int child);

#endif
