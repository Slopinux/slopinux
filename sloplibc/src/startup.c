#include <stddef.h>
#include <stdlib.h>
#include <unistd.h>

#include "startup.h"

/* Set from the initial stack by slop_start_main, used by getenv/setenv later. */
char **environ = NULL;

/* First auxv entry (after the NULL that terminates envp). */
unsigned long *slop_auxv = NULL;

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

    /* Returning from main is equivalent to calling exit with its value (C17
     * 5.1.2.2.3): atexit handlers run and stdio is flushed. */
    exit(main((int)argc, argv, envp));
}
