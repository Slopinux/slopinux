/*
 * Boot-time rescue shell (D-NEW-C2).
 *
 * With the word `slop.rescue` on the kernel command line, PID 1 starts a root Slopsh
 * on the console after it has mounted /dev, /proc, /sys, /run and /tmp and before it
 * reads any unit or account database. The shell needs no login, so a broken
 * /etc/passwd, /etc/group or /etc/shadow can be repaired with the tools in the image.
 * When the shell exits, the normal boot continues: units are loaded from the repaired
 * files and the login prompt appears. A SIGTERM or SIGINT sent to PID 1 from the
 * shell (kill -TERM 1 / kill -INT 1) is acted on when the shell exits instead: power
 * off or reboot without starting any unit.
 *
 * This adds no privilege: whoever can edit the kernel command line can already boot
 * with init=/bin/slopsh. The option only makes that path usable (mounts, a
 * controlling terminal, a clean way back to a normal boot).
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "logfwd.h"
#include "rescue.h"
#include "util.h"

#define RESCUE_OPTION "slop.rescue"
#define RESCUE_SHELL "/bin/slopsh"
#define CMDLINE_MAX 4096

int rescue_requested(void)
{
    char cmdline[CMDLINE_MAX];
    size_t used = 0;
    size_t option = strlen(RESCUE_OPTION);
    size_t i = 0;
    int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        slop_log("slopinit: cannot read /proc/cmdline: errno %d\n", errno);
        return 0;
    }
    while (used < sizeof cmdline - 1) {
        ssize_t got = read(fd, cmdline + used, sizeof cmdline - 1 - used);

        if (got < 0) {
            if (errno == EINTR)
                continue;
            slop_log("slopinit: cannot read /proc/cmdline: errno %d\n", errno);
            (void)close(fd);
            return 0;
        }
        if (got == 0)
            break;
        used += (size_t)got;
    }
    if (close(fd) != 0)
        slop_log("slopinit: close /proc/cmdline failed: errno %d\n", errno);
    cmdline[used] = '\0';

    /* Whole words only: "slop.rescue=0" or "xslop.rescue" do not count. */
    while (i < used) {
        size_t start;

        while (i < used && (cmdline[i] == ' ' || cmdline[i] == '\t' ||
                            cmdline[i] == '\n'))
            i++;
        start = i;
        while (i < used && cmdline[i] != ' ' && cmdline[i] != '\t' &&
               cmdline[i] != '\n')
            i++;
        if (i - start == option && memcmp(cmdline + start, RESCUE_OPTION, option) == 0)
            return 1;
    }
    return 0;
}

/*
 * The console's real tty (for example /dev/ttyS0), the last entry of
 * /sys/class/tty/console/active. /dev/console itself can never become a controlling
 * terminal. The same lookup as the interactive units in supervise.c.
 */
static int open_console_tty(void)
{
    char active[128];
    char path[160];
    int fd = open("/sys/class/tty/console/active", O_RDONLY | O_CLOEXEC);

    if (fd >= 0) {
        ssize_t n = read(fd, active, sizeof active - 1);
        int closed = close(fd);

        if (n > 0 && closed == 0) {
            size_t end = (size_t)n;
            size_t start;
            int valid = 1;

            while (end > 0 && (active[end - 1] == '\n' || active[end - 1] == ' '))
                end--;
            start = end;
            while (start > 0 && active[start - 1] != ' ')
                start--;
            for (size_t i = start; i < end; i++) {
                char c = active[i];

                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9')))
                    valid = 0;
            }
            active[end] = '\0';
            if (valid && end > start &&
                snprintf(path, sizeof path, "/dev/%s", active + start) <
                    (int)sizeof path) {
                fd = open(path, O_RDWR);
                if (fd >= 0)
                    return fd;
            }
        }
    }
    return open("/dev/console", O_RDWR);
}

/* -fanalyzer does not model dup2 replacing the standard descriptors. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-fd-leak"
static void child_exec_shell(void)
{
    static const char message[] = "slopinit: rescue shell: cannot start /bin/slopsh\n";
    char *argv[2];
    sigset_t empty;
    int console;

    if (setsid() < 0)
        goto fail;
    if (sigemptyset(&empty) != 0 || sigprocmask(SIG_SETMASK, &empty, NULL) != 0)
        goto fail;
    console = open_console_tty();
    if (console < 0)
        goto fail;
    if (dup2(console, 0) != 0 || dup2(console, 1) != 1 || dup2(console, 2) != 2)
        goto fail;
    if (console > 2 && close(console) != 0)
        goto fail;
    if (chdir("/root") != 0 && chdir("/") != 0)
        goto fail;
    argv[0] = (char *)RESCUE_SHELL;
    argv[1] = NULL;
    execve(RESCUE_SHELL, argv, environ);
fail:
    (void)slop_write_all(2, message, sizeof message - 1);
    _exit(127);
}
#pragma GCC diagnostic pop

void rescue_run(void)
{
    pid_t pid;
    int status = 0;

    slop_log("slopinit: rescue mode (" RESCUE_OPTION "): root shell on the console, "
             "no login and no units\n");
    slop_log("slopinit: repair the databases, run 'slopuser check', then exit the "
             "shell to continue the boot\n");
    pid = fork();
    if (pid < 0) {
        slop_log("slopinit: rescue shell: fork failed: errno %d\n", errno);
        return;
    }
    if (pid == 0)
        child_exec_shell();

    /* Reap everything until the shell itself exits: orphans of the shell's commands
     * are reparented to PID 1 while it waits here. */
    for (;;) {
        pid_t done = waitpid(-1, &status, 0);

        if (done == pid)
            break;
        if (done < 0) {
            if (errno == EINTR)
                continue;
            slop_log("slopinit: rescue shell: waitpid failed: errno %d\n", errno);
            return;
        }
    }
    if (WIFEXITED(status))
        slop_log("slopinit: rescue shell exited with status %d; continuing the boot\n",
                 WEXITSTATUS(status));
    else
        slop_log("slopinit: rescue shell ended by signal %d; continuing the boot\n",
                 WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}
