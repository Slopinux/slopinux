#ifndef SLOP_UNISTD_H
#define SLOP_UNISTD_H

#include <stddef.h>

typedef long ssize_t;
typedef int pid_t;

/* Process environment, set up by the startup code from the initial stack. */
extern char **environ;

/*
 * Write up to `count` bytes from `buf` to `fd`.
 * Returns the number of bytes written, or -1 with errno set.
 */
ssize_t write(int fd, const void *buf, size_t count);

/* Return the calling process ID, or -1 with errno set. */
pid_t getpid(void);

/* Terminate the process immediately. Never returns. */
void _exit(int status) __attribute__((noreturn));

#endif
