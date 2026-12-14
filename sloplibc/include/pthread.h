#ifndef SLOP_PTHREAD_H
#define SLOP_PTHREAD_H

/* Thread-specific data only (D-158). No public thread creation API yet.
 * Keys are process-wide; each thread starts with NULL for every key.
 * Errors are positive error numbers, not -1 and errno. */
typedef unsigned int pthread_key_t;
#define PTHREAD_KEYS_MAX 128
#define PTHREAD_DESTRUCTOR_ITERATIONS 4

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *));
/* Deletion and replacement never call a destructor. The caller owns cleanup. */
int pthread_key_delete(pthread_key_t key);
int pthread_setspecific(pthread_key_t key, const void *value);
void *pthread_getspecific(pthread_key_t key);

#endif
