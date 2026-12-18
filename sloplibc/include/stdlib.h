#ifndef SLOP_STDLIB_H
#define SLOP_STDLIB_H

#include <stddef.h>

/* Pass a 4096-byte buffer or NULL for a malloc-owned result. */
char *realpath(const char *path, char *resolved);

/*
 * Mutex-protected heap allocator on brk(2). malloc(0) returns NULL; free(NULL) is a
 * no-op. Errors set errno and return NULL (ENOMEM, EINVAL).
 */
void *malloc(size_t size);
/* Power-of-two multiple of sizeof(void *). Returns EINVAL or ENOMEM without
 * changing *out or errno. Success: free(*out) is valid; size zero gives NULL. */
int posix_memalign(void **out, size_t alignment, size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

/* Environment (D-016, D-160). Names are non-empty and contain no '='.
 * The latest getenv result stays readable across setenv/unsetenv until
 * this thread's next getenv (even a miss) or exit; if the program installs
 * its own environ array, those arrays and strings remain caller-managed
 * (D-160). Copy for longer use. Do not modify the returned string. */
char *getenv(const char *name);
int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);

/* Static ELF destructor ABI: run(arg) at thread return or exit, newest first.
 * The DSO argument is unused. Returns zero on success or -1 on failure. */
int __cxa_thread_atexit_impl(void (*run)(void *), void *arg, void *dso);

/* Termination (D-016). exit runs the atexit handlers in reverse order, flushes stdio
 * and ends the process; returning from main does the same. abort raises SIGABRT and
 * does not flush. At least 32 handlers can be registered (atexit returns nonzero when
 * the table is full). */
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

void exit(int status) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
int atexit(void (*func)(void));

/* Integer arithmetic (C17 7.22.6). */
typedef struct {
    int quot;
    int rem;
} div_t;
typedef struct {
    long quot;
    long rem;
} ldiv_t;
typedef struct {
    long long quot;
    long long rem;
} lldiv_t;

int abs(int j);
long labs(long j);
long long llabs(long long j);
div_t div(int numer, int denom);
ldiv_t ldiv(long numer, long denom);
lldiv_t lldiv(long long numer, long long denom);

#endif
