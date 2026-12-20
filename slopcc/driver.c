/*
 * slopcc -c: the assembler run as a child process (the owners' decision of 2026-12-19,
 * D-145 choice 2; docs/slopcc/README.md §15 "slopcc -c").
 *
 * The slopas that runs is the one in the directory of this program's own file, which the
 * kernel names in /proc/self/exe: not where a symbolic link or argv[0] points, no search
 * of PATH, no option and no other assembler. The assembly and the object are anonymous
 * files in memory (memfd_create(2)), which slopas opens as /proc/self/fd/N: no temporary
 * file has a name, so nothing is left behind however either program ends, and main.c
 * writes the output file only after slopas has succeeded.
 */

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "driver.h"

#define SLOPAS_PATH_MAX 4096   /* the longest path a system call takes, with its NUL */
#define EXIT_NOT_RUN 127       /* the child's status when it could not run slopas */

/* A new file in memory, inherited by slopas; its descriptor, or -1 after a message. */
int driver_memory_file(void)
{
    int fd = memfd_create("slopcc", 0);

    if (fd < 0)
        (void)fprintf(stderr, "slopcc: cannot create a file in memory: %s\n", strerror(errno));
    return fd;
}

/* The path of the slopas beside this program's own file: 0, or -1 after a message. */
static int slopas_path(char *path, size_t size)
{
    static const char name[] = "slopas";
    ssize_t n = readlink("/proc/self/exe", path, size);
    size_t dir;

    if (n < 0) {
        (void)fprintf(stderr, "slopcc: cannot find slopcc's own directory: /proc/self/exe: %s\n",
                      strerror(errno));
        return -1;
    }
    for (dir = (size_t)n; dir != 0 && path[dir - 1] != '/'; dir--)
        ;
    /* no absolute path, or cut short */
    if (dir == 0 || path[0] != '/' || (size_t)n == size || size - dir < sizeof name) {
        (void)fprintf(stderr, "slopcc: cannot find slopcc's own directory: /proc/self/exe "
                              "is no usable path\n");
        return -1;
    }
    memcpy(path + dir, name, sizeof name);
    return 0;
}

/* In the child: becomes slopas, or exits. */
static void exec_slopas(const char *path, int asm_fd, int obj_fd)
{
    char asm_name[40], obj_name[40], name[] = "slopas", opt[] = "-o";
    char *argv[] = { name, opt, obj_name, asm_name, NULL };
    char *envp[] = { NULL };

    (void)snprintf(asm_name, sizeof asm_name, "/proc/self/fd/%d", asm_fd);
    (void)snprintf(obj_name, sizeof obj_name, "/proc/self/fd/%d", obj_fd);
    (void)execve(path, argv, envp);
    (void)fprintf(stderr, "slopcc: cannot run %s: %s\n", path, strerror(errno));
    _exit(EXIT_NOT_RUN);
}

/* Runs slopas on the assembly in asm_fd, which writes the object into obj_fd; `input` is
 * the C source, for messages. 0, or -1 after a message. */
int driver_assemble(const char *input, int asm_fd, int obj_fd)
{
    char path[SLOPAS_PATH_MAX];
    struct sigaction dfl;
    struct stat st;
    int status;
    pid_t pid;

    if (slopas_path(path, sizeof path) < 0)
        return -1;
    /* A caller may have left SIGCHLD ignored; the kernel would then discard slopas's
     * status and waitpid() fail. */
    memset(&dfl, 0, sizeof dfl);
    dfl.sa_handler = SIG_DFL;
    if (sigaction(SIGCHLD, &dfl, NULL) < 0) {
        (void)fprintf(stderr, "slopcc: cannot set SIGCHLD: %s\n", strerror(errno));
        return -1;
    }
    (void)fflush(stderr);
    pid = fork();
    if (pid < 0) {
        (void)fprintf(stderr, "slopcc: cannot start %s: %s\n", path, strerror(errno));
        return -1;
    }
    if (pid == 0)
        exec_slopas(path, asm_fd, obj_fd);
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            (void)fprintf(stderr, "slopcc: cannot wait for %s: %s\n", path, strerror(errno));
            return -1;
        }
    }
    if (WIFSIGNALED(status)) {
        (void)fprintf(stderr, "slopcc: %s failed (killed by signal %d) on the assembly of %s\n",
                      path, WTERMSIG(status), input);
        return -1;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        (void)fprintf(stderr, "slopcc: %s failed (exit status %d) on the assembly of %s\n",
                      path, WEXITSTATUS(status), input);
        return -1;
    }
    if (fstat(obj_fd, &st) < 0 || st.st_size == 0) {
        (void)fprintf(stderr, "slopcc: %s wrote no object for %s\n", path, input);
        return -1;
    }
    return 0;
}
