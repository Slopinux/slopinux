#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

/*
 * Jobs and job control (D-030).
 *
 * Every asynchronous list (`&`) becomes a job. Job control ("monitor mode") is on in
 * an interactive shell that is the terminal's foreground process group: then each
 * foreground or background job gets its own process group, the foreground one owns
 * the terminal, and Ctrl-Z/Ctrl-C reach only that job. Without job control (scripts,
 * subshells) commands stay in the shell's process group, as before, and background
 * jobs ignore SIGINT/SIGQUIT and read /dev/null.
 *
 * A job records its processes, each one RUNNING, STOPPED or DONE with its wait status.
 * The shell only ever waits for pids it started, so it never reaps a pipeline stage
 * or command substitution that another part of the shell is waiting for.
 */

enum process_state { RUNNING, STOPPED, DONE };

struct process {
    pid_t pid;
    enum process_state state;
    int status;                        /* waitpid status when STOPPED or DONE */
};

struct sh_job {
    unsigned id;
    pid_t pgid;                        /* 0 without job control */
    size_t count;
    struct process *processes;
    char *text;
    unsigned long sequence;            /* larger: more recently started, stopped or bg'd */
    int reported;                      /* last state written by a notification */
    int selected;                      /* named by an operand of `jobs` */
    int has_modes;
    struct termios modes;              /* terminal modes saved when it stopped */
    struct sh_job *next;
};

enum { JOBS_MAX = 1024 };

static struct sh_job *jobs;
static unsigned long sequence;
static int monitor;
static int tty_fd = -1;
static pid_t shell_pgid;
static pid_t original_pgid;
static int have_shell_modes;
static struct termios shell_modes;

/* Job control needs the terminal and the foreground process group. */
static int enable_monitor(struct sh_state *shell)
{
    int fd = fcntl(0, F_DUPFD_CLOEXEC, SH_FD_MAX + 1);
    if (fd < 0) {
        (void)fprintf(stderr, "slopsh: no job control: %s\n", strerror(errno));
        return -1;
    }
    pid_t pgid = getpgrp();
    pid_t foreground = tcgetpgrp(fd);
    if (foreground != pgid) {
        (void)fputs("slopsh: no job control: not the terminal's foreground process "
                    "group\n", stderr);
        (void)close(fd);
        return -1;
    }
    original_pgid = pgid;
    if (pgid != shell->pid) {          /* lead a process group of our own */
        if (setpgid(0, 0) < 0 || tcsetpgrp(fd, shell->pid) < 0) {
            (void)fprintf(stderr, "slopsh: no job control: %s\n", strerror(errno));
            (void)close(fd);
            return -1;
        }
    }
    shell_pgid = shell->pid;
    tty_fd = fd;
    monitor = 1;
    sh_options |= SH_OPT_MONITOR;
    have_shell_modes = tcgetattr(tty_fd, &shell_modes) == 0;
    return 0;
}

void sh_jobs_init(struct sh_state *shell)
{
    if (shell->interactive)
        (void)enable_monitor(shell);
}

/* Turning job control off keeps the shell in its own process group and the
 * terminal descriptor (to hand the terminal back on exit); commands then run in
 * the shell's group and do not get the terminal of their own. */
int sh_jobs_monitor(struct sh_state *shell, int on)
{
    if (on == monitor)
        return 0;
    if (on && tty_fd < 0)
        return enable_monitor(shell);
    monitor = on;
    if (on)
        sh_options |= SH_OPT_MONITOR;
    else
        sh_options &= ~SH_OPT_MONITOR;
    return 0;
}

void sh_jobs_finish(void)
{
    if (tty_fd >= 0 && original_pgid != shell_pgid)
        (void)tcsetpgrp(tty_fd, original_pgid);
}

static void free_job(struct sh_job *job)
{
    free(job->processes);
    free(job->text);
    free(job);
}

static void forget_jobs(void)
{
    while (jobs != NULL) {
        struct sh_job *next = jobs->next;
        free_job(jobs);
        jobs = next;
    }
}

pid_t sh_fork(struct sh_state *shell, struct sh_launch *launch)
{
    int grouped = monitor && launch->job;
    /* Nothing may arrive in the child before it has set its dispositions and mask
     * (a background job must already ignore SIGINT when it first runs). */
    sigset_t all, saved;
    (void)sigfillset(&all);
    if (sigprocmask(SIG_BLOCK, &all, &saved) < 0) {
        if (!launch->quiet)
            (void)fprintf(stderr, "slopsh: sigprocmask: %s\n", strerror(errno));
        return -1;
    }
    pid_t pid = fork();
    int error = errno;

    if (pid != 0)
        (void)sigprocmask(SIG_SETMASK, &saved, NULL);
    if (pid < 0) {
        if (!launch->quiet)
            (void)fprintf(stderr, "slopsh: fork: %s\n", strerror(error));
        return -1;
    }
    if (pid == 0) {
        int was_monitor = monitor;
        if (grouped) {
            pid_t pgid = launch->pgid != 0 ? launch->pgid : getpid();
            (void)setpgid(0, pgid);
            if (launch->foreground)    /* signals, SIGTTOU included, are blocked here */
                (void)tcsetpgrp(tty_fd, pgid);
        }
        if (tty_fd >= 0)
            (void)close(tty_fd);
        tty_fd = -1;
        monitor = 0;
        sh_options &= ~SH_OPT_MONITOR;
        forget_jobs();
        shell->interactive = 0;
        sh_signals_child(launch->background && !was_monitor);
        if (launch->background && !was_monitor) {
            /* POSIX: an asynchronous list without job control reads /dev/null. */
            int null = open("/dev/null", O_RDONLY | O_CLOEXEC);
            if (null < 0 || sh_dup(null, 0) < 0) {
                (void)fprintf(stderr, "slopsh: /dev/null: %s\n", strerror(errno));
                _exit(1);
            }
            if (null != 0)
                (void)close(null);
        }
        return 0;
    }
    if (grouped) {
        if (launch->pgid == 0)
            launch->pgid = pid;
        /* Also done by the child; whichever runs first wins (EACCES after exec). */
        (void)setpgid(pid, launch->pgid);
        if (launch->foreground)
            (void)tcsetpgrp(tty_fd, launch->pgid);
    }
    return pid;
}

static int exit_status(int status)
{
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    if (WIFSTOPPED(status))
        return 128 + WSTOPSIG(status);
    return 1;
}

static enum process_state job_state(const struct sh_job *job)
{
    int stopped = 0;
    for (size_t i = 0; i < job->count; i++) {
        if (job->processes[i].state == RUNNING)
            return RUNNING;
        if (job->processes[i].state == STOPPED)
            stopped = 1;
    }
    return stopped ? STOPPED : DONE;
}

/* The status of a job is that of its last process; with `set -o pipefail`, of
 * the last process that failed. */
static int job_status(const struct sh_job *job)
{
    if (sh_option(SH_OPT_PIPEFAIL)) {
        for (size_t i = job->count; i > 0; i--) {
            int status = exit_status(job->processes[i - 1].status);
            if (status != 0)
                return status;
        }
    }
    return exit_status(job->processes[job->count - 1].status);
}

static void record(struct sh_job *job, pid_t pid, int status)
{
    for (size_t i = 0; i < job->count; i++) {
        if (job->processes[i].pid != pid)
            continue;
        if (WIFSTOPPED(status)) {
            job->processes[i].state = STOPPED;
        } else if (WIFCONTINUED(status)) {
            job->processes[i].state = RUNNING;
            continue;
        } else {
            job->processes[i].state = DONE;
        }
        job->processes[i].status = status;
    }
}

static unsigned long changes;          /* status changes collected by poll_jobs() */

/* Collects every status change of the jobs' processes without blocking. */
static void poll_jobs(void)
{
    for (struct sh_job *job = jobs; job != NULL; job = job->next) {
        for (size_t i = 0; i < job->count; i++) {
            struct process *process = &job->processes[i];
            int status;
            pid_t result;
            if (process->state == DONE)
                continue;
            do {
                result = waitpid(process->pid, &status, WNOHANG | WUNTRACED | WCONTINUED);
            } while (result < 0 && errno == EINTR);
            if (result == process->pid) {
                record(job, result, status);
                changes++;
            } else if (result < 0 && errno == ECHILD) {
                process->state = DONE;  /* not ours any more: nothing to report */
                process->status = 0;
            }
        }
    }
}

static void remove_job(struct sh_job *target)
{
    for (struct sh_job **link = &jobs; *link != NULL; link = &(*link)->next) {
        if (*link == target) {
            *link = target->next;
            free_job(target);
            return;
        }
    }
}

/* The current job (`%+`) is the most recent; the previous (`%-`) the one before. */
static struct sh_job *ranked(int rank)
{
    struct sh_job *best = NULL;
    struct sh_job *second = NULL;
    for (struct sh_job *job = jobs; job != NULL; job = job->next) {
        if (best == NULL || job->sequence > best->sequence) {
            second = best;
            best = job;
        } else if (second == NULL || job->sequence > second->sequence) {
            second = job;
        }
    }
    return rank == 0 ? best : second;
}

static char *copy_text(const char *text, const char *end)
{
    if (text == NULL || end == NULL || end < text)
        text = end = "";
    while (end > text && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\n'))
        end--;
    size_t length = (size_t)(end - text);
    char *copy = malloc(length + 1);
    if (copy != NULL) {
        memcpy(copy, text, length);
        copy[length] = '\0';
        for (char *c = copy; *c != '\0'; c++) {
            if (*c == '\n')
                *c = ' ';              /* one job per line in listings */
        }
    }
    return copy;
}

static unsigned next_id(void)
{
    unsigned id = 0;
    for (struct sh_job *job = jobs; job != NULL; job = job->next) {
        if (job->id > id)
            id = job->id;
    }
    return id + 1;
}

/* Keeps the table bounded: forget the oldest finished jobs first. */
static int make_room(void)
{
    size_t count = 0;
    for (struct sh_job *job = jobs; job != NULL; job = job->next)
        count++;
    while (count >= JOBS_MAX) {
        struct sh_job *oldest = NULL;
        for (struct sh_job *job = jobs; job != NULL; job = job->next) {
            if (job_state(job) == DONE && (oldest == NULL || job->sequence < oldest->sequence))
                oldest = job;
        }
        if (oldest == NULL)
            return -1;
        remove_job(oldest);
        count--;
    }
    return 0;
}

static struct sh_job *new_job(const pid_t *pids, size_t count, pid_t pgid,
                           const char *text, const char *end)
{
    struct sh_job *job = calloc(1, sizeof *job);
    if (job == NULL)
        return NULL;
    job->processes = calloc(count, sizeof *job->processes);
    job->text = copy_text(text, end);
    if (job->processes == NULL || job->text == NULL) {
        free_job(job);
        return NULL;
    }
    for (size_t i = 0; i < count; i++)
        job->processes[i] = (struct process){pids[i], RUNNING, 0};
    job->count = count;
    job->pgid = pgid;
    job->reported = RUNNING;
    return job;
}

static void add_job(struct sh_job *job)
{
    job->id = next_id();
    job->sequence = ++sequence;
    struct sh_job **link = &jobs;
    while (*link != NULL)
        link = &(*link)->next;
    *link = job;
}

/* "Running", "Stopped (SIGTSTP)", "Done", "Done(3)" or "Terminated (SIGTERM)". */
static void describe(const struct sh_job *job, char *buffer, size_t size)
{
    enum process_state state = job_state(job);
    if (state == RUNNING) {
        (void)snprintf(buffer, size, "Running");
        return;
    }
    if (state == STOPPED) {
        int signum = SIGTSTP;
        for (size_t i = 0; i < job->count; i++) {
            if (job->processes[i].state == STOPPED) {
                signum = WSTOPSIG(job->processes[i].status);
                break;
            }
        }
        (void)snprintf(buffer, size, "Stopped (SIG%s)", sh_signal_name(signum));
        return;
    }
    int status = job->processes[job->count - 1].status;
    if (WIFSIGNALED(status))
        (void)snprintf(buffer, size, "Terminated (SIG%s)", sh_signal_name(WTERMSIG(status)));
    else if (WEXITSTATUS(status) != 0)
        (void)snprintf(buffer, size, "Done(%d)", WEXITSTATUS(status));
    else
        (void)snprintf(buffer, size, "Done");
}

/* POSIX `jobs` format: "[%d] %c %s %s\n". */
static void print_job(FILE *stream, const struct sh_job *job, int with_pid)
{
    char state[48];
    char current = job == ranked(0) ? '+' : job == ranked(1) ? '-' : ' ';
    describe(job, state, sizeof state);
    if (with_pid)
        (void)fprintf(stream, "[%u] %c %d %s %s\n", job->id, current,
                      (int)job->processes[0].pid, state, job->text);
    else
        (void)fprintf(stream, "[%u] %c %s %s\n", job->id, current, state, job->text);
}

/* Takes the terminal back after a foreground job stopped or ended. */
static void reclaim_terminal(struct sh_job *job, int stopped)
{
    (void)tcsetpgrp(tty_fd, shell_pgid);
    if (stopped)
        job->has_modes = tcgetattr(tty_fd, &job->modes) == 0;
    if (have_shell_modes)
        (void)tcsetattr(tty_fd, TCSADRAIN, &shell_modes);
}

/*
 * Waits for a job that owns the terminal until it ends or stops. A stopped job is
 * kept in the table; an ended one is removed. Returns its status.
 */
static int wait_owned(struct sh_state *shell, struct sh_job *job, int listed)
{
    while (job_state(job) == RUNNING) {
        int status;
        pid_t pid = waitpid(-job->pgid, &status, WUNTRACED);
        if (pid < 0) {
            if (errno == EINTR)
                continue;
            for (size_t i = 0; i < job->count; i++) {
                if (job->processes[i].state != DONE)
                    job->processes[i] = (struct process){job->processes[i].pid, DONE, 0};
            }
            break;
        }
        record(job, pid, status);
    }
    enum process_state state = job_state(job);
    reclaim_terminal(job, state == STOPPED);
    int status = job_status(job);
    if (state == STOPPED) {
        job->sequence = ++sequence;
        if (!listed)
            add_job(job);
        job->reported = STOPPED;
        (void)fputc('\n', stderr);
        print_job(stderr, job, 0);
        for (size_t i = 0; i < job->count; i++) {
            if (job->processes[i].state == STOPPED)
                status = 128 + WSTOPSIG(job->processes[i].status);
        }
        return status;
    }
    for (size_t i = 0; i < job->count; i++) {
        int raw = job->processes[i].status;
        if (WIFSIGNALED(raw) && WTERMSIG(raw) == SIGINT) {
            shell->interrupted = 1;    /* Ctrl-C ends the whole command line */
            (void)fputc('\n', stderr);
            break;
        }
    }
    if (listed)
        remove_job(job);
    else
        free_job(job);
    return status;
}

static int wait_all(const pid_t *pids, size_t count)
{
    int status = 0;
    int failed = 0;
    for (size_t i = 0; i < count; i++) {
        status = sh_wait(pids[i]);
        if (status != 0)
            failed = status;
    }
    return sh_option(SH_OPT_PIPEFAIL) ? failed : status;
}

int sh_wait_foreground(struct sh_state *shell, const pid_t *pids, size_t count, pid_t pgid)
{
    if (!monitor || pgid == 0)
        return wait_all(pids, count);
    struct sh_job *job = new_job(pids, count, pgid, shell->job_text, shell->job_text_end);
    if (job == NULL) {
        /* Cannot track a stop: still wait, so nothing is left behind. */
        (void)fprintf(stderr, "slopsh: %s\n", strerror(ENOMEM));
        int status = wait_all(pids, count);
        (void)tcsetpgrp(tty_fd, shell_pgid);
        return status;
    }
    return wait_owned(shell, job, 0);
}

/*
 * The job's record is made before the fork, so a job that cannot be recorded (the
 * table is full of unfinished jobs, or memory ran out) is never started: a job the
 * shell does not know about could never be waited for (PR #28 review).
 */
struct sh_job *sh_job_reserve(const char *text, const char *end)
{
    pid_t none = 0;
    poll_jobs();
    if (make_room() < 0) {
        (void)fprintf(stderr, "slopsh: too many unfinished jobs (%d)\n", JOBS_MAX);
        return NULL;
    }
    struct sh_job *job = new_job(&none, 1, 0, text, end);
    if (job == NULL)
        (void)fprintf(stderr, "slopsh: cannot record a job: %s\n", strerror(ENOMEM));
    return job;
}

unsigned long sh_jobs_poll(void)
{
    poll_jobs();
    return changes;
}

void sh_job_discard(struct sh_job *job)
{
    free_job(job);
}

void sh_job_started(struct sh_state *shell, struct sh_job *job, pid_t pid, pid_t pgid)
{
    shell->last_background = pid;
    job->processes[0].pid = pid;
    job->pgid = pgid;
    add_job(job);
    if (shell->interactive)
        (void)fprintf(stderr, "[%u] %d\n", job->id, (int)pid);
}

/* Before a prompt, or while waiting at one with `set -b`. */
int sh_jobs_notify(struct sh_state *shell, const char *before)
{
    (void)shell;
    int reported = 0;
    poll_jobs();
    struct sh_job *job = jobs;
    while (job != NULL) {
        struct sh_job *next = job->next;
        int state = job_state(job);
        if (state != job->reported) {
            if (state != RUNNING) {
                if (reported++ == 0 && before != NULL)
                    (void)fputs(before, stderr);
                print_job(stderr, job, 0);
            }
            job->reported = state;
            if (state == STOPPED)
                job->sequence = ++sequence;
        }
        if (state == DONE)
            remove_job(job);
        job = next;
    }
    return reported;
}

/* A positive decimal number up to 2^31 - 1; 0 if `text` is anything else. */
static long number(const char *text)
{
    long value = 0;
    if (*text == '\0')
        return 0;
    for (; *text != '\0'; text++) {
        if (*text < '0' || *text > '9' || value > (2147483647L - (*text - '0')) / 10)
            return 0;
        value = value * 10 + (*text - '0');
    }
    return value;
}

/* %N, %%, %+, %-, %PREFIX, %?TEXT; without `%`, a process ID (for `wait`). */
static struct sh_job *find_job(const char *spec, const char *builtin)
{
    struct sh_job *found = NULL;
    if (spec[0] != '%') {
        long pid = number(spec);
        if (pid > 0) {
            for (struct sh_job *job = jobs; job != NULL; job = job->next) {
                for (size_t i = 0; i < job->count; i++) {
                    if (job->processes[i].pid == (pid_t)pid)
                        return job;
                }
            }
            return NULL;
        }
        (void)fprintf(stderr, "slopsh: %s: %s: not a job or process ID\n", builtin, spec);
        return NULL;
    }
    const char *name = spec + 1;
    if (*name == '\0' || strcmp(name, "%") == 0 || strcmp(name, "+") == 0) {
        found = ranked(0);
    } else if (strcmp(name, "-") == 0) {
        found = ranked(1);
    } else if (*name >= '0' && *name <= '9') {
        long id = number(name);
        for (struct sh_job *job = jobs; id > 0 && job != NULL; job = job->next) {
            if (job->id == (unsigned long)id)
                found = job;
        }
    } else {
        int contains = *name == '?';
        const char *text = name + contains;
        for (struct sh_job *job = jobs; job != NULL; job = job->next) {
            int match = contains ? strstr(job->text, text) != NULL
                                 : strncmp(job->text, text, strlen(text)) == 0;
            if (!match)
                continue;
            if (found != NULL) {
                (void)fprintf(stderr, "slopsh: %s: %s: ambiguous job\n", builtin, spec);
                return NULL;
            }
            found = job;
        }
    }
    if (found == NULL)
        (void)fprintf(stderr, "slopsh: %s: %s: no such job\n", builtin, spec);
    return found;
}

/* jobs [-l | -p] [JOB...] */
int sh_jobs(struct sh_state *shell, char **argv)
{
    (void)shell;
    int with_pid = 0;
    int pids_only = 0;
    size_t first = 1;
    for (; argv[first] != NULL && argv[first][0] == '-' && argv[first][1] != '\0'; first++) {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        }
        if (strcmp(argv[first], "-l") == 0) {
            with_pid = 1;
        } else if (strcmp(argv[first], "-p") == 0) {
            pids_only = 1;
        } else {
            (void)fputs("slopsh: usage: jobs [-l | -p] [JOB...]\n", stderr);
            return 2;
        }
    }
    poll_jobs();
    int status = 0;
    for (struct sh_job *job = jobs; job != NULL; job = job->next)
        job->selected = argv[first] == NULL;
    for (size_t i = first; argv[i] != NULL; i++) {
        struct sh_job *job = find_job(argv[i], "jobs");
        if (job == NULL)
            status = 1;
        else
            job->selected = 1;
    }
    for (struct sh_job *job = jobs; job != NULL; job = job->next) {
        if (!job->selected)
            continue;
        if (pids_only)
            (void)printf("%d\n", (int)(job->pgid != 0 ? job->pgid : job->processes[0].pid));
        else
            print_job(stdout, job, with_pid);
        job->reported = job_state(job);
    }
    /* Finished jobs are forgotten once listed. */
    struct sh_job *job = jobs;
    while (job != NULL) {
        struct sh_job *next = job->next;
        if (job->reported == DONE)
            remove_job(job);
        job = next;
    }
    return status;
}

static void continue_job(struct sh_job *job)
{
    for (size_t i = 0; i < job->count; i++) {
        if (job->processes[i].state == STOPPED)
            job->processes[i].state = RUNNING;
    }
    job->reported = RUNNING;
    if (kill(-job->pgid, SIGCONT) < 0)
        (void)fprintf(stderr, "slopsh: continue job %u: %s\n", job->id, strerror(errno));
}

static struct sh_job *operand_job(char **argv, const char *builtin)
{
    if (!monitor) {
        (void)fprintf(stderr, "slopsh: %s: no job control\n", builtin);
        return NULL;
    }
    if (argv[1] != NULL && argv[2] != NULL) {
        (void)fprintf(stderr, "slopsh: usage: %s [JOB]\n", builtin);
        return NULL;
    }
    poll_jobs();
    return find_job(argv[1] != NULL ? argv[1] : "%%", builtin);
}

/* fg [JOB]: continue a job in the foreground and wait for it. */
int sh_fg(struct sh_state *shell, char **argv)
{
    struct sh_job *job = operand_job(argv, "fg");
    if (job == NULL)
        return 1;
    if (job_state(job) == DONE) {
        (void)fprintf(stderr, "slopsh: fg: job %u has ended\n", job->id);
        int status = job_status(job);
        remove_job(job);
        return status;
    }
    /* The job owns the terminal before its name is shown, so a Ctrl-C typed after
     * seeing it reaches the job. */
    if (tcsetpgrp(tty_fd, job->pgid) < 0) {
        (void)fprintf(stderr, "slopsh: fg: %s\n", strerror(errno));
        return 1;
    }
    (void)printf("%s\n", job->text);
    (void)fflush(stdout);
    if (job->has_modes)
        (void)tcsetattr(tty_fd, TCSADRAIN, &job->modes);
    continue_job(job);
    return wait_owned(shell, job, 1);
}

/* bg [JOB]: continue a stopped job in the background. */
int sh_bg(struct sh_state *shell, char **argv)
{
    (void)shell;
    struct sh_job *job = operand_job(argv, "bg");
    if (job == NULL)
        return 1;
    if (job_state(job) == DONE) {
        (void)fprintf(stderr, "slopsh: bg: job %u has ended\n", job->id);
        return 1;
    }
    job->sequence = ++sequence;
    continue_job(job);
    (void)printf("[%u] %s &\n", job->id, job->text);
    return 0;
}

/*
 * wait [JOB | PID...]: wait for the jobs to end. Returns the status of the last
 * operand (127 if it is unknown), or 0 without operands. A trapped signal, or Ctrl-C
 * in an interactive shell, interrupts the wait with 128 + the signal number; the trap
 * then runs after `wait` returns.
 */
int sh_wait_builtin(struct sh_state *shell, char **argv)
{
    int fd = sh_signals_fd();          /* blocks SIGCHLD before the first check */
    if (fd < 0)
        return 1;
    size_t first = argv[1] != NULL && strcmp(argv[1], "--") == 0 ? 2 : 1;
    int status = 0;
    size_t operand = first;
    for (;;) {
        poll_jobs();
        int remaining = 0;
        if (argv[first] == NULL) {
            for (struct sh_job *job = jobs; job != NULL; job = job->next)
                remaining |= job_state(job) != DONE;
            if (!remaining) {
                forget_jobs();
                return 0;
            }
        } else {
            /* Operands are handled in order; each finished one sets the status. */
            while (argv[operand] != NULL) {
                const char *spec = argv[operand];
                struct sh_job *job = spec[0] == '%' || (spec[0] >= '0' && spec[0] <= '9')
                    ? find_job(spec, "wait") : NULL;
                if (job == NULL) {
                    if (spec[0] != '%' && !(spec[0] >= '0' && spec[0] <= '9'))
                        (void)fprintf(stderr, "slopsh: wait: %s: not a job or process "
                                      "ID\n", spec);
                    status = 127;
                    operand++;
                    continue;
                }
                if (job_state(job) != DONE) {
                    remaining = 1;
                    break;
                }
                status = job_status(job);
                remove_job(job);
                operand++;
            }
            if (!remaining)
                return status;
        }
        struct pollfd event = {fd, POLLIN, 0};
        if (poll(&event, 1, -1) < 0 && errno != EINTR) {
            (void)fprintf(stderr, "slopsh: wait: %s\n", strerror(errno));
            return 1;
        }
        (void)sh_signals_read();
        int trapped = sh_signals_trap_pending();
        if (trapped != 0)
            return 128 + trapped;
        if (sh_signals_take_interrupt()) {
            shell->interrupted = 1;
            return 128 + SIGINT;
        }
    }
}
