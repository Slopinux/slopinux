#ifndef SLOP_UNISTD_H
#define SLOP_UNISTD_H

#include <stddef.h>
#include <sys/types.h>

/* lseek() origins (lseek(2)). */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* Process environment, set up by the startup code from the initial stack. */
extern char **environ;

/*
 * Thin wrappers over the system calls of the same name. Each returns the kernel's
 * result, or -1 with errno set. None retries on EINTR; callers that need that (stdio
 * does) loop themselves.
 */
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
int close(int fd);
off_t lseek(int fd, off_t offset, int whence);
int unlink(const char *path);

/* Sleep for the given seconds; returns the seconds left if a signal interrupted it. */
unsigned int sleep(unsigned int seconds);

/* Return the calling process ID, or -1 with errno set. */
pid_t getpid(void);

/* Terminate the process immediately, without flushing stdio. Never returns. */
void _exit(int status) __attribute__((noreturn));

#endif
