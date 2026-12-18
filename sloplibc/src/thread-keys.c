/* Thread-specific data for static Slopinux programs (D-158). */
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include "mutex.h"
#include "thread.h"

/* A recycled slot has a new key. This invalidates old associations in every
 * thread without walking their TLS or keeping a global thread list. */
static struct {
    pthread_key_t key;
    int active;
    void (*destroy)(void *);
} keys[PTHREAD_KEYS_MAX];

static _Thread_local struct {
    pthread_key_t key;
    void *value;
} values[PTHREAD_KEYS_MAX];

int pthread_key_create(pthread_key_t *key, void (*destructor)(void *))
{
    if (key == NULL)
        return EINVAL;
    slop_mutex_lock(&slop_keys_mutex);
    for (unsigned i = 0; i < PTHREAD_KEYS_MAX; i++) {
        /* Retire an exhausted slot rather than wrap into an old generation. */
        if (keys[i].active || keys[i].key > UINT32_MAX - PTHREAD_KEYS_MAX)
            continue;
        if (keys[i].key == 0)
            keys[i].key = i;
        keys[i].key += PTHREAD_KEYS_MAX;
        keys[i].destroy = destructor;
        keys[i].active = 1;
        *key = keys[i].key;
        slop_mutex_unlock(&slop_keys_mutex);
        return 0;
    }
    slop_mutex_unlock(&slop_keys_mutex);
    return EAGAIN;
}

int pthread_key_delete(pthread_key_t key)
{
    unsigned i = key % PTHREAD_KEYS_MAX;
    slop_mutex_lock(&slop_keys_mutex);
    if (!keys[i].active || keys[i].key != key) {
        slop_mutex_unlock(&slop_keys_mutex);
        return EINVAL;
    }
    keys[i].active = 0;
    keys[i].destroy = NULL;
    slop_mutex_unlock(&slop_keys_mutex);
    return 0;
}

int pthread_setspecific(pthread_key_t key, const void *value)
{
    unsigned i = key % PTHREAD_KEYS_MAX;
    slop_mutex_lock(&slop_keys_mutex);
    if (!keys[i].active || keys[i].key != key) {
        slop_mutex_unlock(&slop_keys_mutex);
        return EINVAL;
    }
    values[i].key = value != NULL ? key : 0;
    values[i].value = (void *)value;
    slop_mutex_unlock(&slop_keys_mutex);
    return 0;
}

void *pthread_getspecific(pthread_key_t key)
{
    unsigned i = key % PTHREAD_KEYS_MAX;
    void *value = NULL;
    slop_mutex_lock(&slop_keys_mutex);
    if (keys[i].active && keys[i].key == key && values[i].key == key)
        value = values[i].value;
    slop_mutex_unlock(&slop_keys_mutex);
    return value;
}

void slop_thread_destroy_values(void)
{
    for (int pass = 0; pass < PTHREAD_DESTRUCTOR_ITERATIONS; pass++) {
        int called = 0;
        for (unsigned i = 0; i < PTHREAD_KEYS_MAX; i++) {
            if (values[i].key == 0)
                continue;
            slop_mutex_lock(&slop_keys_mutex);
            void (*destroy)(void *) = NULL;
            void *value = NULL;
            if (keys[i].active && keys[i].key == values[i].key && keys[i].destroy != NULL) {
                destroy = keys[i].destroy;
                value = values[i].value;
                /* Other destructors may still consult keys without callbacks. */
                values[i].key = 0;
                values[i].value = NULL;
            }
            slop_mutex_unlock(&slop_keys_mutex);
            /* A destructor may use this key again or allocate/free memory. */
            if (destroy != NULL) {
                called = 1;
                destroy(value);
            }
        }
        if (!called)
            break;
    }
}
