/*
 * Boot-time rescue shell (D-077).
 *
 * With the word `slop.rescue` on the kernel command line, PID 1 starts a root slopsh
 * on the console after it has mounted /dev, /proc, /sys, /run and /tmp and before it
 * reads any unit or account database. The shell needs no login, so a broken
 * /etc/passwd, /etc/group or /etc/shadow can be repaired with the tools in the image.
 * When the shell exits, every process it left running (background jobs, daemons
 * started by hand; all of them root) is stopped first: SIGTERM and SIGCONT to every
 * process, at most RESCUE_TERM_WAIT_MS to exit, then SIGKILL and at most
 * RESCUE_KILL_WAIT_MS. Only then does the normal boot continue: units are loaded from
 * the repaired files and the login prompt appears. A SIGTERM or SIGINT sent to PID 1 from the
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
#include <slopio.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "logfwd.h"
#include "rescue.h"
#include "util.h"

#define RESCUE_OPTION "slop.rescue"
#define RESCUE_SHELL "/bin/slopsh"
#define CMDLINE_MAX 4096
/* How long the processes left by the rescue shell get to exit after SIGTERM, and how
 * long PID 1 waits for them after SIGKILL, in milliseconds. */
#define RESCUE_TERM_WAIT_MS 3000L
#define RESCUE_KILL_WAIT_MS 5000L
#define RESCUE_POLL_MS 50L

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
    console = slop_open_console_tty();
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

/*
 * Reap children until PID 1 has none left (1) or `wait_ms` milliseconds have passed
 * (0). Nothing else runs yet, so every process left is a child of PID 1: the shell's
 * orphans are reparented to it, and their own children when they die.
 */
static int reap_all(long wait_ms, unsigned long *reaped)
{
    long waited = 0;

    for (;;) {
        int status;
        pid_t done = waitpid(-1, &status, WNOHANG);
        struct timespec pause;

        if (done > 0) {
            (*reaped)++;
            continue;
        }
        if (done < 0) {
            if (errno == EINTR)
                continue;
            if (errno == ECHILD)
                return 1;
            slop_log("slopinit: rescue: waitpid failed: errno %d\n", errno);
            return 0;
        }
        if (waited >= wait_ms)
            return 0;
        pause.tv_sec = 0;
        pause.tv_nsec = RESCUE_POLL_MS * 1000000L;
        (void)nanosleep(&pause, NULL);
        waited += RESCUE_POLL_MS;
    }
}

/*
 * Stop everything the rescue shell left running before the normal boot starts units:
 * those processes run as root with no login, and nothing would ever stop them
 * (D-077). kill(-1, ...) from PID 1 reaches every process but PID 1 itself; kernel
 * threads ignore it. Bounded by RESCUE_TERM_WAIT_MS + RESCUE_KILL_WAIT_MS.
 */
static void stop_leftovers(void)
{
    unsigned long reaped = 0;

    if (reap_all(0, &reaped))
        return;
    slop_log("slopinit: rescue: stopping the processes the rescue shell left running\n");
    if (kill(-1, SIGTERM) != 0 && errno != ESRCH)
        slop_log("slopinit: rescue: SIGTERM to all failed: errno %d\n", errno);
    /* A stopped process acts on SIGTERM only once it is continued. */
    if (kill(-1, SIGCONT) != 0 && errno != ESRCH)
        slop_log("slopinit: rescue: SIGCONT to all failed: errno %d\n", errno);
    if (!reap_all(RESCUE_TERM_WAIT_MS, &reaped)) {
        slop_log("slopinit: rescue: processes still running %ld ms after SIGTERM; "
                 "sending SIGKILL\n", RESCUE_TERM_WAIT_MS);
        if (kill(-1, SIGKILL) != 0 && errno != ESRCH)
            slop_log("slopinit: rescue: SIGKILL to all failed: errno %d\n", errno);
        if (!reap_all(RESCUE_KILL_WAIT_MS, &reaped))
            slop_log("slopinit: rescue: processes still running %ld ms after SIGKILL; "
                     "continuing the boot\n", RESCUE_KILL_WAIT_MS);
    }
    slop_log("slopinit: rescue: %lu leftover process(es) ended\n", reaped);
}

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
    stop_leftovers();
}
