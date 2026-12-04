#include "shell.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>

/*
 * Signals and traps (D-030). Slopsh installs no asynchronous handlers: a signal it
 * handles is blocked and read from a signalfd at safe points (after each pipeline, at
 * the prompt, inside `wait`). So trap actions run between commands, as POSIX
 * describes: a trap that arrives while a foreground command runs waits for it.
 *
 * Blocked, and read from the descriptor:
 *   - SIGCHLD whenever the descriptor exists, so `wait` cannot miss an exit;
 *   - every signal with a trap action;
 *   - in an interactive shell, SIGINT (cancels the prompt or the running command),
 *     and SIGQUIT, SIGTERM, SIGTSTP, SIGTTIN, SIGTTOU, which are ignored unless
 *     trapped.
 * `trap '' SIG` sets SIG_IGN, which commands inherit. A forked child drops the
 * actions (ignored signals stay ignored) and gets the mask Slopsh started with back.
 */

enum { SIGNAL_COUNT = 32 };            /* 0 is EXIT; 1..31 are the standard signals */

static const char *const names[SIGNAL_COUNT] = {
    "EXIT", "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1",
    "SEGV", "USR2", "PIPE", "ALRM", "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP",
    "TTIN", "TTOU", "URG", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "IO", "PWR", "SYS"
};

static char *actions[SIGNAL_COUNT];    /* NULL: default; "": ignored; else the action */
static unsigned long ignored_on_entry; /* non-interactive: cannot be trapped or reset */
static unsigned long pending;          /* received and not yet handled */
static sigset_t startup_mask;
static int interactive;
static int signal_fd = -1;
static int in_trap;

static unsigned long bit(int signum)
{
    return 1UL << (signum - 1);
}

static unsigned long interactive_set(void)
{
    return bit(SIGINT) | bit(SIGQUIT) | bit(SIGTERM) | bit(SIGTSTP) | bit(SIGTTIN) |
        bit(SIGTTOU);
}

static unsigned long trapped_set(void)
{
    unsigned long set = 0;
    for (int signum = 1; signum < SIGNAL_COUNT; signum++) {
        if (actions[signum] != NULL && actions[signum][0] != '\0')
            set |= bit(signum);
    }
    return set;
}

/* Applies the mask and keeps the descriptor in step with it. */
static int apply(int want_fd)
{
    sigset_t blocked = {trapped_set() | (interactive ? interactive_set() : 0)};
    if (blocked.bits != 0 || want_fd || signal_fd >= 0)
        blocked.bits |= bit(SIGCHLD);
    sigset_t mask = {startup_mask.bits | blocked.bits};

    if (sigprocmask(SIG_SETMASK, &mask, NULL) < 0) {
        (void)fprintf(stderr, "slopsh: sigprocmask: %s\n", strerror(errno));
        return -1;
    }
    if (blocked.bits == 0)
        return 0;
    int fd = signalfd(signal_fd, &blocked, SFD_NONBLOCK | SFD_CLOEXEC);
    if (fd < 0) {
        (void)fprintf(stderr, "slopsh: signalfd: %s\n", strerror(errno));
        return -1;
    }
    if (signal_fd < 0) {
        fd = sh_move_fd(fd, SH_FD_MAX + 1);
        if (fd < 0) {
            (void)fprintf(stderr, "slopsh: signalfd: %s\n", strerror(errno));
            return -1;
        }
        signal_fd = fd;
    }
    return 0;
}

int sh_signals_init(int is_interactive)
{
    interactive = is_interactive;
    if (sigprocmask(SIG_BLOCK, NULL, &startup_mask) < 0) {
        (void)fprintf(stderr, "slopsh: sigprocmask: %s\n", strerror(errno));
        return -1;
    }
    for (int signum = 1; signum < SIGNAL_COUNT; signum++) {
        struct sigaction old;
        if (sigaction(signum, NULL, &old) == 0 && old.sa_handler == SIG_IGN)
            ignored_on_entry |= bit(signum);
    }
    /* With SIGCHLD ignored the kernel reaps children itself and waitpid fails, so
     * the shell could report no exit status at all: restore the default (D-030). */
    if (ignored_on_entry & bit(SIGCHLD)) {
        struct sigaction defaults = {SIG_DFL, {0}, 0};
        if (sigaction(SIGCHLD, &defaults, NULL) < 0) {
            (void)fprintf(stderr, "slopsh: sigaction: %s\n", strerror(errno));
            return -1;
        }
        ignored_on_entry &= ~bit(SIGCHLD);
    }
    if (interactive)                   /* an interactive shell may trap them anyway */
        ignored_on_entry = 0;
    /* A script creates the descriptor only when `trap` or `wait` needs it. */
    return apply(interactive);
}

static void set_disposition(int signum, void (*handler)(int))
{
    struct sigaction action = {handler, {0}, 0};
    if (signum != SIGKILL && signum != SIGSTOP)
        (void)sigaction(signum, &action, NULL);
}

void sh_signals_child(int ignore_interrupts)
{
    for (int signum = 0; signum < SIGNAL_COUNT; signum++) {
        if (actions[signum] != NULL && actions[signum][0] != '\0') {
            free(actions[signum]);
            actions[signum] = NULL;
        }
    }
    if (signal_fd >= 0)
        (void)close(signal_fd);
    signal_fd = -1;
    pending = 0;
    interactive = 0;
    in_trap = 0;
    if (ignore_interrupts) {           /* asynchronous lists without job control */
        set_disposition(SIGINT, SIG_IGN);
        set_disposition(SIGQUIT, SIG_IGN);
    }
    (void)sigprocmask(SIG_SETMASK, &startup_mask, NULL);
}

void sh_signals_exec(void)
{
    (void)sigprocmask(SIG_SETMASK, &startup_mask, NULL);
}

int sh_signals_fd(void)
{
    if (signal_fd < 0 && apply(1) < 0)
        return -1;
    return signal_fd;
}

unsigned long sh_signals_read(void)
{
    unsigned long received = 0;
    struct signalfd_siginfo info;

    if (signal_fd < 0)
        return 0;
    for (;;) {
        ssize_t count = read(signal_fd, &info, sizeof info);
        if (count != (ssize_t)sizeof info)
            break;                     /* EAGAIN: nothing more */
        if (info.ssi_signo >= 1 && info.ssi_signo < SIGNAL_COUNT)
            received |= bit((int)info.ssi_signo);
    }
    unsigned long kept = received & trapped_set();
    if (interactive && (received & bit(SIGINT)) && actions[SIGINT] == NULL)
        kept |= bit(SIGINT);
    pending |= kept;
    return received;
}

int sh_signals_take_interrupt(void)
{
    /* A trapped or ignored (`trap '' INT`) SIGINT does not cancel anything. */
    if (!interactive || !(pending & bit(SIGINT)) || actions[SIGINT] != NULL)
        return 0;
    pending &= ~bit(SIGINT);
    return 1;
}

/* Did `received` hold a trapped (not ignored) SIGINT? Ctrl-C then still cancels the
 * input being typed at the prompt, after the action runs. */
int sh_signals_cancels_input(unsigned long received)
{
    return (received & bit(SIGINT)) && actions[SIGINT] != NULL && actions[SIGINT][0] != '\0';
}

void sh_child_exit(struct sh_state *shell, int status)
{
    _exit(sh_signals_exit(shell, status));
}

int sh_signals_trap_pending(void)
{
    unsigned long trapped = pending & trapped_set();
    for (int signum = 1; signum < SIGNAL_COUNT; signum++) {
        if (trapped & bit(signum))
            return signum;
    }
    return 0;
}

/* Runs `text` as commands; `$?` and the unwinding state are kept around it. */
static void run_action(struct sh_state *shell, const char *text)
{
    struct sh_state saved = *shell;
    struct sh_syntax_error error = {0};
    struct sh_pipeline *list;
    struct sh_source *source = sh_source_new(text, strlen(text));

    if (source == NULL) {
        (void)fprintf(stderr, "slopsh: trap: %s\n", strerror(errno));
        return;
    }
    shell->breaking = 0;
    shell->continuing = 0;
    shell->returning = 0;
    shell->aborting = 0;
    shell->interrupted = 0;
    shell->loop_depth = 0;
    in_trap = 1;
    if (sh_parse(source->text, &source->arena, &list, &error) == 0) {
        struct sh_source *outer = sh_current_source;
        sh_current_source = source;
        (void)sh_execute(shell, list);
        sh_current_source = outer;
    } else {
        (void)fprintf(stderr, "slopsh: trap: %s\n", error.message);
    }
    in_trap = 0;
    sh_source_release(source);
    shell->breaking = saved.breaking;
    shell->continuing = saved.continuing;
    shell->returning = saved.returning;
    shell->aborting = saved.aborting;
    shell->interrupted |= saved.interrupted;
    shell->loop_depth = saved.loop_depth;
    if (!shell->exiting)
        shell->status = saved.status;
}

void sh_signals_run_traps(struct sh_state *shell)
{
    if (in_trap)
        return;
    int signum;
    while (!shell->exiting && (signum = sh_signals_trap_pending()) != 0) {
        pending &= ~bit(signum);
        char *action = actions[signum];
        if (action == NULL || action[0] == '\0')
            continue;
        /* The action may replace itself with `trap`; run a private copy. */
        char *copy = malloc(strlen(action) + 1);
        if (copy == NULL) {
            (void)fprintf(stderr, "slopsh: trap: %s\n", strerror(ENOMEM));
            continue;
        }
        strcpy(copy, action);
        unsigned long jobs_before = signum == SIGCHLD ? sh_jobs_poll() : 0;
        run_action(shell, copy);
        free(copy);
        if (signum == SIGCHLD) {
            /* Children of the action itself raise SIGCHLD again; acting on that
             * would run the action forever (PR #28 review). Discard it, but run the
             * action once more if a background job changed state meanwhile: the
             * action's own foreground commands are reaped by now, so only the
             * shell's jobs can still have one to report. */
            (void)sh_signals_read();
            pending &= ~bit(SIGCHLD);
            if (sh_jobs_poll() != jobs_before)
                pending |= bit(SIGCHLD);
        }
    }
}

void sh_signals_check(struct sh_state *shell)
{
    if (signal_fd < 0)
        return;
    (void)sh_signals_read();
    if (sh_signals_take_interrupt())
        shell->interrupted = 1;
    sh_signals_run_traps(shell);
}

int sh_signals_exit(struct sh_state *shell, int status)
{
    char *action = actions[0];
    if (action == NULL || in_trap)
        return status;
    actions[0] = NULL;                 /* runs once, even if it calls `exit` */
    shell->status = status;
    shell->exiting = 0;
    run_action(shell, action);
    free(action);
    return shell->exiting ? shell->status : status;
}

const char *sh_signal_name(int signum)
{
    return signum >= 1 && signum < SIGNAL_COUNT ? names[signum] : "?";
}

/* EXIT, 0, a name with or without SIG, or a number; -1 if unknown. */
static int parse_condition(const char *text)
{
    if (text[0] >= '0' && text[0] <= '9') {
        int value = 0;
        for (const char *digit = text; *digit != '\0'; digit++) {
            if (*digit < '0' || *digit > '9' || value >= SIGNAL_COUNT)
                return -1;
            value = value * 10 + (*digit - '0');
        }
        return value < SIGNAL_COUNT ? value : -1;
    }
    if (strncmp(text, "SIG", 3) == 0 && strcmp(text, "SIGEXIT") != 0)
        text += 3;
    for (int signum = 0; signum < SIGNAL_COUNT; signum++) {
        if (strcmp(text, names[signum]) == 0)
            return signum;
    }
    return -1;
}

static int all_digits(const char *text)
{
    if (*text == '\0')
        return 0;
    for (; *text != '\0'; text++) {
        if (*text < '0' || *text > '9')
            return 0;
    }
    return 1;
}

/* Writes `text` in single quotes so the line can be read back by the shell. */
static void print_quoted(const char *text)
{
    (void)putchar('\'');
    for (; *text != '\0'; text++) {
        if (*text == '\'')
            (void)fputs("'\\''", stdout);
        else
            (void)putchar(*text);
    }
    (void)putchar('\'');
}

static void list_traps(void)
{
    for (int signum = 0; signum < SIGNAL_COUNT; signum++) {
        if (actions[signum] == NULL)
            continue;
        (void)fputs("trap -- ", stdout);
        print_quoted(actions[signum]);
        (void)printf(" %s\n", names[signum]);
    }
}

static int set_trap(int signum, const char *action)
{
    if (signum == SIGKILL || signum == SIGSTOP)
        return -1;
    if (signum != 0 && (ignored_on_entry & bit(signum)))
        return 0;                      /* POSIX: silently left ignored */
    char *copy = NULL;
    if (action != NULL) {
        copy = malloc(strlen(action) + 1);
        if (copy == NULL)
            return -2;
        strcpy(copy, action);
    }
    free(actions[signum]);
    actions[signum] = copy;
    /* SIGCHLD keeps its default disposition: SIG_IGN would make the kernel reap
     * children, and the shell could no longer wait for them (PR #28 review).
     * `trap '' CHLD` is only recorded. */
    if (signum != 0 && signum != SIGCHLD)
        set_disposition(signum, action != NULL && action[0] == '\0' ? SIG_IGN : SIG_DFL);
    return 0;
}

/*
 * trap                       list the traps
 * trap ACTION CONDITION...   set an action ("" ignores, "-" restores the default)
 * trap N CONDITION...        when the first operand is a number, reset them all
 */
int sh_trap(struct sh_state *shell, char **argv)
{
    (void)shell;
    size_t first = 1;
    if (argv[1] != NULL && strcmp(argv[1], "--") == 0)
        first = 2;
    if (argv[first] == NULL) {
        list_traps();
        return 0;
    }
    const char *action = argv[first];
    size_t conditions = first + 1;
    if (all_digits(action)) {
        action = "-";
        conditions = first;
    } else if (argv[conditions] == NULL) {
        (void)fputs("slopsh: usage: trap [ACTION CONDITION...]\n", stderr);
        return 2;
    }
    if (strcmp(action, "-") == 0)
        action = NULL;

    int status = 0;
    for (size_t i = conditions; argv[i] != NULL; i++) {
        int signum = parse_condition(argv[i]);
        int result = signum < 0 ? -1 : set_trap(signum, action);
        if (result == -1) {
            (void)fprintf(stderr, "slopsh: trap: %s: %s\n", argv[i],
                          signum < 0 ? "invalid signal" : "cannot be trapped");
            status = 1;
        } else if (result == -2) {
            (void)fprintf(stderr, "slopsh: trap: %s\n", strerror(ENOMEM));
            status = 1;
        }
    }
    if (apply(0) < 0)
        status = 1;
    return status;
}
