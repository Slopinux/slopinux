#ifndef SLOP_SYS_WAIT_H
#define SLOP_SYS_WAIT_H

#include <sys/types.h>

/* waitpid(2) options and status decoding (wait(2), D-018). */
#define WNOHANG    1
#define WUNTRACED  2
#define WCONTINUED 8

#define WIFEXITED(status)   (((status) & 0x7f) == 0)
#define WEXITSTATUS(status) (((status) & 0xff00) >> 8)
#define WIFSIGNALED(status) (((status) & 0x7f) != 0 && ((status) & 0x7f) != 0x7f)
#define WTERMSIG(status)    ((status) & 0x7f)
#define WCOREDUMP(status)   ((status) & 0x80)
#define WIFSTOPPED(status)  (((status) & 0xff) == 0x7f)
#define WSTOPSIG(status)    WEXITSTATUS(status)
#define WIFCONTINUED(status) ((status) == 0xffff)

/*
 * Wait for a child. `pid` is -1 for any child, > 0 for one pid, 0 for the caller's
 * process group or < -1 for a group. Returns the pid, 0 with WNOHANG when no child is
 * ready, or -1 with errno set (ECHILD when there are no children).
 */
pid_t waitpid(pid_t pid, int *status, int options);

/* wait4(2) with the kernel rusage structure; Slopinux passes NULL for rusage today. */
pid_t wait4(pid_t pid, int *status, int options, void *rusage);

#endif
