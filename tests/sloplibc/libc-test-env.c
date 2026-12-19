/*
 * Tests for getenv, setenv and unsetenv (Stage 2 #5, D-016).
 *
 * Runs after the startup checks in main(), so it may change the environment; every
 * name it sets is removed again and environ is restored at the end. On the host the
 * environment is the script's controlled one; as PID 1 it is the kernel's, so the
 * tests only rely on the names they create.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "env.h"
#include "libc-test.h"
#include "thread.h"

/* libc-test links with -Wl,--wrap=free so the environment cleanup can observe the
 * exact retired entry being released in a forked child as well as on worker exit. */
extern void __real_free(void *ptr);
static void *watched_entry;
static int watched_freed;

void __wrap_free(void *ptr)
{
    if (ptr != NULL && ptr == watched_entry) {
        watched_freed++;
        watched_entry = NULL;
    }
    __real_free(ptr);
}

struct retire_wait {
    const char *value;
    int ready;
    int release;
};

static void *pin_retired(void *arg)
{
    struct retire_wait *w = arg;
    const struct timespec tick = {0, 1000000};
    const char *old = getenv("SLOP_RETIRED");

    if (old != w->value)
        return NULL;
    __atomic_store_n(&w->ready, 1, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&w->release, __ATOMIC_ACQUIRE)) {
        if (nanosleep(&tick, NULL) != 0 && errno != EINTR)
            break;
    }
    return arg;
}

static void *replace_env(void *arg)
{
    const char *old = getenv("SLOP_SHARED");
    if (old != arg || unsetenv("SLOP_SHARED") != 0 ||
        setenv("SLOP_SHARED", "after!", 1) != 0 ||
        strcmp(old, "before") != 0)
        return NULL;
    if (libc_test_is_init) {
        int status;
        pid_t pid = fork();
        if (pid == 0) {
            /* Keep this worker's pin, discard the creator's copy in the child. */
            if (strcmp(old, "before") != 0)
                _exit(1);
            const char *now = getenv("SLOP_SHARED");
            _exit(now == NULL || strcmp(now, "after!") != 0);
        }
        if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
            WEXITSTATUS(status) != 0)
            return NULL;
    }
    return arg;
}

static void test_env_lifetime(void)
{
    struct slop_thread t = {0};
    void *result = NULL;
    if (setenv("SLOP_SHARED", "before", 1) != 0) {
        expect(0, "set shared variable");
        return;
    }
    char *old = getenv("SLOP_SHARED");
    if (old == NULL || slop_thread_start(&t, replace_env, old) != 0) {
        expect(0, "start environment worker");
        return;
    }
    if (slop_thread_join(&t, &result) != 0)
        _exit(1);
    expect(result == old && strcmp(old, "before") == 0,
           "last getenv survives removal, replacement and another reader exiting");
    expect(setenv("SLOP_COPY", old, 1) == 0, "use retained getenv value in setenv");
    const char *copy = getenv("SLOP_COPY");
    expect(copy != NULL && strcmp(copy, "before") == 0, "copied old value");
    const char *now = getenv("SLOP_SHARED");
    expect(now != NULL && strcmp(now, "after!") == 0, "new lookup sees replacement");
    expect(unsetenv("SLOP_SHARED") == 0 && unsetenv("SLOP_COPY") == 0,
           "clean up shared variables");
}

static void test_env_fork_cleanup(void)
{
    static const char name[] = "SLOP_RETIRED";
    struct slop_thread t = {0};
    struct retire_wait w = {0};
    void *result = NULL;
    int status = 0;
    pid_t pid;

    expect(unsetenv(name) == 0 && setenv(name, "before", 1) == 0,
           "prepare the retired environment entry");
    w.value = slop_getenv_locked(name);
    if (w.value == NULL) {
        expect(0, "look up the retired environment entry");
        return;
    }
    watched_entry = (char *)w.value - (sizeof name); /* "NAME=" prefix: 12 + 1 */
    watched_freed = 0;
    if (slop_thread_start(&t, pin_retired, &w) != 0) {
        expect(0, "start environment pin worker");
        watched_entry = NULL;
        return;
    }
    while (!__atomic_load_n(&w.ready, __ATOMIC_ACQUIRE)) {
        const struct timespec tick = {0, 1000000};

        if (nanosleep(&tick, NULL) != 0 && errno != EINTR)
            break;
    }
    expect(setenv(name, "after", 1) == 0 && watched_freed == 0,
           "retired environment entry stays while a worker pins it");
    pid = fork();
    if (pid == 0)
        _exit(watched_freed == 1 ? 0 : 1);
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0,
           "fork child frees the retired environment entry of another thread");
    expect(watched_freed == 0, "parent keeps the retired entry until its pinner exits");
    __atomic_store_n(&w.release, 1, __ATOMIC_RELEASE);
    if (slop_thread_join(&t, &result) != 0)
        _exit(1);
    expect(result == &w && watched_freed == 1,
           "worker exit frees the retired environment entry");
    expect(unsetenv(name) == 0 && getenv(name) == NULL, "remove the retired test variable");
    watched_entry = NULL;
}

static size_t count_env(void)
{
    size_t n = 0;

    while (environ != NULL && environ[n] != NULL)
        n++;
    return n;
}

/* How many entries are exactly `entry`. */
static size_t occurrences(const char *entry)
{
    size_t n = 0;
    size_t i;

    for (i = 0; environ != NULL && environ[i] != NULL; i++) {
        if (strcmp(environ[i], entry) == 0)
            n++;
    }
    return n;
}

static void test_getenv(void)
{
    if (!libc_test_is_init) {
        const char *v = getenv("SLOP_TEST_ENV");

        expect(v != NULL && strcmp(v, "ok") == 0, "getenv finds an initial variable");
        expect(getenv("SLOP_TEST") == NULL, "getenv does not match a prefix of a name");
        expect(getenv("SLOP_TEST_ENVX") == NULL, "getenv does not match a longer name");
    }
    expect(getenv("SLOP_NO_SUCH_VARIABLE") == NULL, "getenv of a missing name is NULL");
    expect(getenv("") == NULL, "getenv of an empty name is NULL");
    expect(getenv(NULL) == NULL, "getenv(NULL) is NULL");
    expect(getenv("SLOP_TEST_ENV=ok") == NULL, "getenv of a name with '=' is NULL");
}

static void test_setenv(void)
{
    size_t before = count_env();
    char **initial = environ;
    const char *v;

    expect(setenv("SLOP_NEW", "one", 1) == 0, "setenv adds a variable");
    v = getenv("SLOP_NEW");
    expect(v != NULL && strcmp(v, "one") == 0, "getenv sees the added variable");
    expect(count_env() == before + 1, "setenv adds exactly one entry");
    expect(occurrences("SLOP_NEW=one") == 1, "environ holds NAME=value");
    expect(environ[before + 1] == NULL, "environ stays NULL-terminated");
    if (initial != NULL && initial[0] != NULL)
        expect(environ[0] == initial[0], "setenv keeps the original strings");

    expect(setenv("SLOP_NEW", "two", 0) == 0, "setenv without overwrite succeeds");
    v = getenv("SLOP_NEW");
    expect(v != NULL && strcmp(v, "one") == 0, "setenv without overwrite keeps the value");
    expect(setenv("SLOP_NEW", "three", 1) == 0, "setenv with overwrite succeeds");
    v = getenv("SLOP_NEW");
    expect(v != NULL && strcmp(v, "three") == 0, "setenv with overwrite replaces the value");
    expect(count_env() == before + 1, "replacing does not add an entry");

    expect(setenv("SLOP_EMPTY", "", 1) == 0, "setenv with an empty value");
    v = getenv("SLOP_EMPTY");
    expect(v != NULL && v[0] == '\0', "an empty value is set, not removed");
    expect(setenv("SLOP_EQ", "a=b=c", 1) == 0, "setenv with '=' in the value");
    v = getenv("SLOP_EQ");
    expect(v != NULL && strcmp(v, "a=b=c") == 0, "a value may contain '='");

    if (!libc_test_is_init) {
        expect(setenv("SLOP_SECOND", "changed", 1) == 0, "setenv replaces an initial variable");
        v = getenv("SLOP_SECOND");
        expect(v != NULL && strcmp(v, "changed") == 0, "the initial variable is replaced");
        expect(setenv("SLOP_SECOND", "yes", 1) == 0, "setenv restores the initial value");
    }

    /* Growth: many variables force the managed array to be reallocated. */
    {
        char name[16];
        int i;
        int ok = 1;

        memcpy(name, "SLOP_MANY_", 10);
        for (i = 0; i < 200; i++) {
            name[10] = (char)('A' + i / 26 % 26);
            name[11] = (char)('A' + i % 26);
            name[12] = (char)('0' + i / 100);
            name[13] = '\0';
            if (setenv(name, name, 1) != 0)
                ok = 0;
        }
        expect(ok, "setenv of 200 variables");
        expect(count_env() == before + 3 + 200, "all 200 variables are present");
        v = getenv("SLOP_NEW");
        expect(v != NULL && strcmp(v, "three") == 0, "earlier variables survive growth");
        for (i = 0; i < 200; i++) {
            name[10] = (char)('A' + i / 26 % 26);
            name[11] = (char)('A' + i % 26);
            name[12] = (char)('0' + i / 100);
            name[13] = '\0';
            if (unsetenv(name) != 0 || getenv(name) != NULL)
                ok = 0;
        }
        expect(ok, "unsetenv of 200 variables");
    }

    /* Replacing one variable many times frees each old string (the debug allocator
     * would report a double free or a write after free). */
    {
        int i;
        int ok = 1;

        for (i = 0; i < 1000; i++) {
            if (setenv("SLOP_NEW", (i & 1) ? "odd" : "even", 1) != 0)
                ok = 0;
        }
        v = getenv("SLOP_NEW");
        expect(ok && v != NULL && strcmp(v, "odd") == 0, "1000 replacements");
    }

    expect(unsetenv("SLOP_NEW") == 0 && getenv("SLOP_NEW") == NULL, "unsetenv removes");
    expect(unsetenv("SLOP_NEW") == 0, "unsetenv of a missing name succeeds");
    expect(unsetenv("SLOP_EMPTY") == 0 && unsetenv("SLOP_EQ") == 0, "unsetenv the rest");
    expect(count_env() == before, "the environment is back to its size");
}

static void test_errors(void)
{
    size_t before = count_env();

    errno = 0;
    expect(setenv(NULL, "x", 1) == -1 && errno == EINVAL, "setenv(NULL) fails with EINVAL");
    errno = 0;
    expect(setenv("", "x", 1) == -1 && errno == EINVAL, "setenv(\"\") fails with EINVAL");
    errno = 0;
    expect(setenv("A=B", "x", 1) == -1 && errno == EINVAL,
           "setenv of a name with '=' fails with EINVAL");
    errno = 0;
    expect(setenv("SLOP_NULLVAL", NULL, 1) == -1 && errno == EINVAL,
           "setenv with a NULL value fails with EINVAL");
    errno = 0;
    expect(unsetenv(NULL) == -1 && errno == EINVAL, "unsetenv(NULL) fails with EINVAL");
    errno = 0;
    expect(unsetenv("") == -1 && errno == EINVAL, "unsetenv(\"\") fails with EINVAL");
    errno = 0;
    expect(unsetenv("A=B") == -1 && errno == EINVAL,
           "unsetenv of a name with '=' fails with EINVAL");
    expect(count_env() == before, "failed calls change nothing");
}

/* A program may assign environ; the functions must follow it, and unsetenv must
 * remove every duplicate. */
static void test_replaced_environ(void)
{
    static char e1[] = "SLOP_DUP=1";
    static char e2[] = "SLOP_KEEP=k";
    static char e3[] = "SLOP_DUP=2";
    static char *custom[] = {e1, e2, e3, NULL};
    char **saved = environ;
    const char *v;

    environ = custom;
    v = getenv("SLOP_DUP");
    expect(v != NULL && strcmp(v, "1") == 0, "getenv reads an assigned environ");
    expect(unsetenv("SLOP_DUP") == 0, "unsetenv on an assigned environ");
    expect(environ == custom && custom[0] == e2 && custom[1] == NULL,
           "unsetenv removes every duplicate in place");
    expect(setenv("SLOP_ADD", "x", 1) == 0, "setenv on an assigned environ");
    expect(environ != custom && count_env() == 2 && getenv("SLOP_KEEP") != NULL &&
           getenv("SLOP_ADD") != NULL, "setenv copies an assigned environ");
    expect(unsetenv("SLOP_ADD") == 0, "unsetenv after the copy");
    environ = saved;
}

/* Under the low RLIMIT_AS run: with the heap exhausted, setenv fails with ENOMEM and
 * leaves the environment alone. */
static void test_enomem(void)
{
    void *chain = NULL;
    size_t size;
    size_t before;

    if (!libc_test_malloc_limited)
        return;
    for (size = 1024 * 1024; size >= 16; size /= 2) {
        void *p;

        while ((p = malloc(size)) != NULL) {
            *(void **)p = chain;
            chain = p;
        }
    }
    before = count_env();
    errno = 0;
    expect(setenv("SLOP_NOMEM", "value", 1) == -1 && errno == ENOMEM,
           "setenv with no memory fails with ENOMEM");
    expect(getenv("SLOP_NOMEM") == NULL && count_env() == before,
           "a failed setenv changes nothing");
    while (chain != NULL) {
        void *next = *(void **)chain;

        free(chain);
        chain = next;
    }
}

void test_env(void)
{
    char **saved = environ;

    test_getenv();
    test_setenv();
    test_env_lifetime();
    test_env_fork_cleanup();
    test_errors();
    test_replaced_environ();
    test_enomem();
    /* Later tests (and the exit path) see the original array again. */
    environ = saved;
}
