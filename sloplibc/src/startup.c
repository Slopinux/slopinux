#include <errno.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/auxv.h>
#include <unistd.h>

#include "startup.h"
#include "slop_syscall.h"

/* Set from the initial stack by slop_start_main, used by getenv/setenv later. */
char **environ = NULL;

/* First auxv entry (after the NULL that terminates envp). */
unsigned long *slop_auxv = NULL;

unsigned long getauxval(unsigned long key)
{
    const unsigned long *entry = slop_auxv;

    /* Kernel-supplied (type, value) pairs, terminated by AT_NULL. */
    if (entry != NULL) {
        for (; entry[0] != 0; entry += 2) {
            if (entry[0] == key)
                return entry[1];
        }
    }
    errno = ENOENT;
    return 0;
}

void (*slop_exit_flush)(void) = NULL;

/* Provided by the program. A two-argument main is ABI-compatible: the third argument
 * is simply ignored on x86_64 SysV. The mismatch is deliberate, as in other libcs; it
 * would need attention if LTO type checking is ever enabled. */
extern int main(int argc, char **argv, char **envp);

void slop_start_main(long argc, char **argv, char **envp)
{
    char **env = envp;

    environ = envp;
    if (env != NULL) {
        while (*env != NULL)
            env++;
        slop_auxv = (unsigned long *)(env + 1);
    }

    if (slop_static_tls(slop_auxv) != 0) {
        static const char message[] = "sloplibc: static TLS setup failed\n";
        /* Best effort only: no stdio, errno or exit handlers before TLS. */
        size_t sent = 0;
        while (sent < sizeof message - 1) {
            long n = slop_syscall3(SLOP_SYS_write, 2, (long)(message + sent),
                                    (long)(sizeof message - 1 - sent));
            if (n == -EINTR)
                continue;
            if (n <= 0)
                break;
            sent += (size_t)n;
        }
        _exit(127);
    }

    /* Returning from main is equivalent to calling exit with its value (C17
     * 5.1.2.2.3): atexit handlers run and stdio is flushed. */
    exit(main((int)argc, argv, envp));
}
