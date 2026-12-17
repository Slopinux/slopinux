/*
 * Environment: getenv, setenv, unsetenv (C17 7.22.4.6, POSIX), D-016.
 *
 * environ starts as the kernel's array on the initial stack. The first setenv copies
 * the pointer array into the heap (the strings stay where they are) and tracks which
 * strings it allocated, so a replaced or removed string is freed only if sloplibc
 * made it. If the program assigns environ itself, the next setenv copies that array
 * instead and keeps the old one, which the program may restore. unsetenv never allocates: it removes entries in place, from whichever array
 * environ points to. D-160 also protects the latest lookup in each thread.
 */

#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "env.h"
#include "mutex.h"

static char **own_array;      /* the array setenv manages, or NULL */
static unsigned char *own_str; /* own_str[i]: own_array[i] was allocated here */
static size_t own_cap;        /* entries own_array can hold, terminator included */

/* One non-allocating pin per thread, linked only for managed strings. A
 * removed entry belongs to exactly one reader until its last reader leaves. */
struct reader {
    struct reader *next;
    char *entry;
    int retired;
};
static _Thread_local struct reader current;
static struct reader *readers;

static void retire(char *entry)
{
    for (struct reader *r = readers; r != NULL; r = r->next) {
        if (r->entry == entry) {
            r->retired = 1;
            return;
        }
    }
    free(entry);
}

static void release_reader(struct reader **link)
{
    struct reader *r = *link;
    *link = r->next;
    if (r->retired)
        retire(r->entry);
    *r = (struct reader){0};
}

static void unpin(void)
{
    if (current.entry == NULL)
        return;
    struct reader **link = &readers;
    while (*link != &current)
        link = &(*link)->next;
    release_reader(link);
}

void slop_env_thread_exit(void)
{
    slop_mutex_lock(&slop_env_mutex);
    unpin();
    slop_mutex_unlock(&slop_env_mutex);
}

/* Called after the child releases its copy of the heap lock. */
void slop_env_child_locked(void)
{
    struct reader **link = &readers;
    while (*link != NULL) {
        if (*link == &current)
            link = &current.next;
        else
            release_reader(link);
    }
}

/* A valid name is non-empty and has no '='. Returns its length, or 0. */
static size_t name_length(const char *name)
{
    size_t n = 0;

    if (name == NULL)
        return 0;
    while (name[n] != '\0') {
        if (name[n] == '=')
            return 0;
        n++;
    }
    return n;
}

/* Does entry ("NAME=value") define the name of length n? */
static int entry_matches(const char *entry, const char *name, size_t n)
{
    return strncmp(entry, name, n) == 0 && entry[n] == '=';
}

static size_t env_count(char **env)
{
    size_t n = 0;

    while (env != NULL && env[n] != NULL)
        n++;
    return n;
}

/* Makes environ an array setenv owns, with room for one more entry. */
static int own_environ(void)
{
    size_t count = env_count(environ);
    char **array;
    unsigned char *flags;
    size_t cap;
    size_t i;

    if (environ == own_array && own_array != NULL && count + 2 <= own_cap)
        return 0;

    cap = (count + 2) * 2;
    if (count > ((size_t)-1 / sizeof(char *)) / 4) {
        errno = ENOMEM;
        return -1;
    }
    array = malloc(cap * sizeof(char *));
    if (array == NULL)
        return -1;
    flags = malloc(cap);
    if (flags == NULL) {
        free(array);
        return -1;
    }
    for (i = 0; i < count; i++) {
        array[i] = environ[i];
        flags[i] = environ == own_array && own_array != NULL ? own_str[i] : 0;
    }
    array[count] = NULL;

    /* Growing: the old managed array is replaced, so it is freed. If the program
     * assigned environ instead, it may have saved the old managed array to restore
     * later, so that array and the strings this file allocated are kept. */
    if (environ == own_array)
        free(own_array);
    free(own_str);
    own_array = array;
    own_str = flags;
    own_cap = cap;
    environ = array;
    return 0;
}

static char *lookup(const char *name, int pin)
{
    size_t n = name_length(name);
    char *entry = NULL;
    int managed = 0;

    if (n != 0 && environ != NULL) {
        for (size_t i = 0; environ[i] != NULL; i++) {
            if (entry_matches(environ[i], name, n)) {
                entry = environ[i];
                managed = environ == own_array && own_str[i];
                break;
            }
        }
    }
    if (pin) {
        /* name itself may point inside the previous result. */
        unpin();
        if (managed) {
            current.entry = entry;
            current.next = readers;
            readers = &current;
        }
    }
    return entry == NULL ? NULL : entry + n + 1;
}

char *slop_getenv_locked(const char *name)
{
    return lookup(name, 0);
}

char *getenv(const char *name)
{
    slop_mutex_lock(&slop_env_mutex);
    char *value = lookup(name, 1);
    slop_mutex_unlock(&slop_env_mutex);
    return value;
}

/* Rust FFI can read the pointer safely; dereferencing it still requires
 * excluding writers for the entire traversal, as for C environ. */
char **slop_environ(void)
{
    slop_mutex_lock(&slop_env_mutex);
    char **env = environ;
    slop_mutex_unlock(&slop_env_mutex);
    return env;
}

static int set_locked(const char *name, const char *value, int overwrite)
{
    size_t n = name_length(name);
    size_t vlen;
    size_t i;
    size_t count;
    char *entry;

    if (n == 0 || value == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (!overwrite && slop_getenv_locked(name) != NULL)
        return 0;

    vlen = strlen(value);
    if (vlen > (size_t)-1 - n - 2) {
        errno = ENOMEM;
        return -1;
    }
    entry = malloc(n + vlen + 2);
    if (entry == NULL)
        return -1;
    memcpy(entry, name, n);
    entry[n] = '=';
    memcpy(entry + n + 1, value, vlen + 1);

    if (own_environ() != 0) {
        free(entry);
        return -1;
    }

    count = env_count(own_array);
    for (i = 0; i < count; i++) {
        if (entry_matches(own_array[i], name, n)) {
            if (own_str[i])
                retire(own_array[i]);
            own_array[i] = entry;
            own_str[i] = 1;
            return 0;
        }
    }
    own_array[count] = entry;
    own_str[count] = 1;
    own_array[count + 1] = NULL;
    return 0;
}

int setenv(const char *name, const char *value, int overwrite)
{
    slop_mutex_lock(&slop_env_mutex);
    int ret = set_locked(name, value, overwrite);
    slop_mutex_unlock(&slop_env_mutex);
    return ret;
}

static int unset_locked(const char *name)
{
    size_t n = name_length(name);
    int managed = environ != NULL && environ == own_array;
    size_t from;
    size_t to = 0;

    if (n == 0) {
        errno = EINVAL;
        return -1;
    }
    if (environ == NULL)
        return 0;

    /* Removes every definition of name (the initial environment may repeat one). */
    for (from = 0; environ[from] != NULL; from++) {
        if (entry_matches(environ[from], name, n)) {
            if (managed && own_str[from])
                retire(environ[from]);
            continue;
        }
        environ[to] = environ[from];
        if (managed)
            own_str[to] = own_str[from];
        to++;
    }
    environ[to] = NULL;
    return 0;
}

int unsetenv(const char *name)
{
    slop_mutex_lock(&slop_env_mutex);
    int ret = unset_locked(name);
    slop_mutex_unlock(&slop_env_mutex);
    return ret;
}
