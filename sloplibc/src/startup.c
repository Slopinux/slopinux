#include <stddef.h>
#include <unistd.h>

#include "startup.h"

/* Set from the initial stack by slop_start_main, used by getenv/setenv later. */
char **environ = NULL;

/* First auxv entry (after the NULL that terminates envp). */
unsigned long *slop_auxv = NULL;

/* Provided by the program; the third argument is ignored by two-argument mains. */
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

    _exit(main((int)argc, argv, envp));
}
