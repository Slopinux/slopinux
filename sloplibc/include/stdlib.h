#ifndef SLOP_STDLIB_H
#define SLOP_STDLIB_H

#include <stddef.h>

/*
 * Single-threaded heap allocator on brk(2). malloc(0) returns NULL; free(NULL) is a
 * no-op. Errors set errno and return NULL (ENOMEM, EINVAL).
 */
void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

/* Environment (D-016). Names are non-empty and contain no '='; otherwise EINVAL. */
char *getenv(const char *name);
int setenv(const char *name, const char *value, int overwrite);
int unsetenv(const char *name);

/* Termination (D-016). exit runs the atexit handlers in reverse order, flushes stdio
 * and ends the process; returning from main does the same. abort raises SIGABRT and
 * does not flush. At least 32 handlers can be registered (atexit returns nonzero when
 * the table is full). */
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

void exit(int status) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
int atexit(void (*func)(void));

#endif
