/* Thread-specific data and worker exit (D-158). */
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <unistd.h>

#include "libc-test.h"
#include "thread.h"

struct binding {
    pthread_key_t key;
    pthread_key_t plain;
    int calls;
    int repeat;
    int failed;
};

static void destroy(void *arg)
{
    struct binding *b = arg;
    b->calls++;
    if (pthread_getspecific(b->key) != NULL)
        b->failed = 1;
    if (b->plain && pthread_getspecific(b->plain) != b)
        b->failed = 1;
    if (b->repeat && pthread_setspecific(b->key, b) != 0)
        b->failed = 1;
}

static int bind_value(struct binding *b)
{
    return pthread_getspecific(b->key) == NULL && pthread_setspecific(b->key, b) == 0 &&
           pthread_getspecific(b->key) == b;
}

static void *bind_worker(void *arg)
{
    struct binding *b = arg;
    if (b->plain && pthread_setspecific(b->plain, b) != 0)
        return NULL;
    return bind_value(arg) ? arg : NULL;
}

static void *replace_worker(void *arg)
{
    struct binding *b = arg;
    pthread_key_t old = b->key;
    if (!bind_value(b) || pthread_key_delete(old) != 0 ||
        pthread_key_create(&b->key, destroy) != 0 || b->key == old ||
        pthread_getspecific(b->key) != NULL || pthread_setspecific(old, b) != EINVAL ||
        pthread_key_delete(old) != EINVAL)
        return NULL;
    return b; /* No destructor for the old binding, even after slot reuse. */
}

static int run(void *(*worker)(void *), struct binding *b)
{
    struct slop_thread t = {0};
    void *result = NULL;
    if (slop_thread_start(&t, worker, b) != 0)
        return 0;
    if (slop_thread_join(&t, &result) != 0)
        _exit(1);
    return result == b;
}

static void test_capacity(void)
{
    pthread_key_t keys[PTHREAD_KEYS_MAX];
    pthread_key_t extra = 0;
    int n = 0;

    errno = EIO;
    while (n < PTHREAD_KEYS_MAX && pthread_key_create(&keys[n], NULL) == 0)
        n++;
    expect(n == PTHREAD_KEYS_MAX && pthread_key_create(&extra, NULL) == EAGAIN &&
           extra == 0 && errno == EIO, "key limit preserves output and errno");
    while (n > 0) {
        n--;
        expect(pthread_key_delete(keys[n]) == 0, "release key after exhaustion");
    }
}

void test_keys(void)
{
    struct binding parent = {0}, worker = {0};

    expect(pthread_key_create(NULL, destroy) == EINVAL &&
           pthread_setspecific(0, &parent) == EINVAL && pthread_getspecific(0) == NULL,
           "invalid key arguments");
    test_capacity();
    expect(pthread_key_create(&worker.plain, NULL) == 0, "create earlier key without destructor");
    if (pthread_key_create(&parent.key, destroy) != 0) {
        expect(0, "create key after freeing all slots");
        return;
    }
    worker.key = parent.key;
    expect(pthread_setspecific(parent.key, &parent) == 0 &&
           pthread_setspecific(parent.key, NULL) == 0 && pthread_getspecific(parent.key) == NULL &&
           pthread_setspecific(parent.key, &parent) == 0 && !parent.calls,
           "clearing a value does not destroy it");
    expect(run(bind_worker, &worker) && worker.calls == 1 && !worker.failed &&
           pthread_getspecific(parent.key) == &parent && !parent.calls,
           "destructor sees its cleared key and the earlier key without destructor");
    worker.calls = 0;
    worker.repeat = 1;
    expect(run(bind_worker, &worker) && worker.calls == PTHREAD_DESTRUCTOR_ITERATIONS &&
           !worker.failed, "bound destructor re-registration");
    worker.calls = 0;
    worker.repeat = 0;
    expect(run(replace_worker, &worker) && !worker.calls && !parent.calls &&
           pthread_getspecific(parent.key) == NULL && pthread_getspecific(worker.key) == NULL,
           "key reuse invalidates values in both threads without destruction");
    expect(pthread_key_delete(worker.key) == 0, "delete replacement key");
    expect(pthread_key_delete(worker.plain) == 0, "delete key without destructor");
}
