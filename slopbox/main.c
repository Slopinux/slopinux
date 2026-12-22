/*
 * slopbox: one binary for the Slopinux core utilities (Stage 4, D-021).
 * Invoke as `slopbox CMD ...` or through a symlink named after CMD.
 */

#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

int cmd_base64(int argc, char **argv);
int cmd_cat(int argc, char **argv);
int cmd_chmod(int argc, char **argv);
int cmd_chown(int argc, char **argv);
int cmd_cp(int argc, char **argv);
int cmd_cut(int argc, char **argv);
int cmd_date(int argc, char **argv);
int cmd_df(int argc, char **argv);
int cmd_dmesg(int argc, char **argv);
int cmd_echo(int argc, char **argv);
int cmd_env(int argc, char **argv);
int cmd_find(int argc, char **argv);
int cmd_grep(int argc, char **argv);
int cmd_head(int argc, char **argv);
int cmd_hexdump(int argc, char **argv);
int cmd_id(int argc, char **argv);
int cmd_insmod(int argc, char **argv);
int cmd_kill(int argc, char **argv);
int cmd_ln(int argc, char **argv);
int cmd_ls(int argc, char **argv);
int cmd_mkdir(int argc, char **argv);
int cmd_mount(int argc, char **argv);
int cmd_mv(int argc, char **argv);
int cmd_printf(int argc, char **argv);
int cmd_ps(int argc, char **argv);
int cmd_pwd(int argc, char **argv);
int cmd_readlink(int argc, char **argv);
int cmd_rm(int argc, char **argv);
int cmd_rmdir(int argc, char **argv);
int cmd_seq(int argc, char **argv);
int cmd_sleep(int argc, char **argv);
int cmd_sort(int argc, char **argv);
int cmd_stat(int argc, char **argv);
int cmd_strings(int argc, char **argv);
int cmd_tail(int argc, char **argv);
int cmd_tee(int argc, char **argv);
int cmd_touch(int argc, char **argv);
int cmd_umount(int argc, char **argv);
int cmd_uname(int argc, char **argv);
int cmd_uniq(int argc, char **argv);
int cmd_wc(int argc, char **argv);
int cmd_xxd(int argc, char **argv);
int cmd_whoami(int argc, char **argv);

/*
 * Help flags the dispatcher answers for a lone second argument. Applets that use
 * -h themselves or take literal arguments declare only what they do not handle.
 */
enum {
    HELP_NONE = 0,
    HELP_LONG = 1u << 0,   /* --help prints this applet's usage */
    HELP_SHORT = 1u << 1,  /* -h prints this applet's usage */
    HELP_DEFAULT = HELP_LONG | HELP_SHORT
};

struct command {
    const char *name;
    int (*run)(int argc, char **argv);
    const char *usage;
    unsigned int help;
};

static const struct command commands[] = {
    { "base64",   cmd_base64,   "[-d] [FILE...]", HELP_DEFAULT },
    { "cat",      cmd_cat,      "FILE...", HELP_DEFAULT },
    { "chmod",    cmd_chmod,    "MODE FILE...", HELP_DEFAULT },
    { "chown",    cmd_chown,    "OWNER[:GROUP] FILE...", HELP_DEFAULT },
    { "cp",       cmd_cp,       "[-p] SOURCE DEST", HELP_DEFAULT },
    { "cut",      cmd_cut,      "[-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]", HELP_DEFAULT },
    { "date",     cmd_date,     "[-u] [+FORMAT]", HELP_DEFAULT },
    { "df",       cmd_df,       "[-h] [PATH...]", HELP_LONG }, /* -h: human-readable */
    { "dmesg",    cmd_dmesg,    "[-c]", HELP_DEFAULT },
    { "echo",     cmd_echo,     "[-n] [-e] [STRING...]", HELP_NONE }, /* args are text */
    { "env",      cmd_env,      "", HELP_DEFAULT },
    { "find",     cmd_find,     "[PATH...] [-name PATTERN] [-type f|d|l]", HELP_DEFAULT },
    { "grep",     cmd_grep,     "[-c] [-F] [-i] [-l] [-n] [-q] [-v] PATTERN [FILE...]", HELP_DEFAULT },
    { "head",     cmd_head,     "[-n COUNT] [FILE...]", HELP_DEFAULT },
    { "hexdump",  cmd_hexdump,  "[-C] [-b] [-x] [-n LENGTH] [-s OFFSET] [-v] [FILE]", HELP_DEFAULT },
    { "id",       cmd_id,       "", HELP_DEFAULT },
    { "insmod",   cmd_insmod,   "FILE [PARAM...]", HELP_DEFAULT },
    { "kill",     cmd_kill,     "[-SIGNAL] PID...", HELP_DEFAULT },
    { "ln",       cmd_ln,       "[-s] [-f] TARGET LINK", HELP_DEFAULT },
    { "ls",       cmd_ls,       "[-a] [-1] [-d] [-l] [PATH...]", HELP_DEFAULT },
    { "mkdir",    cmd_mkdir,    "[-p] [-m MODE] DIR...", HELP_DEFAULT },
    { "mount",    cmd_mount,    "[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET", HELP_DEFAULT },
    { "mv",       cmd_mv,       "SOURCE DEST", HELP_DEFAULT },
    { "printf",   cmd_printf,   "FORMAT [ARG...]", HELP_DEFAULT },
    { "ps",       cmd_ps,       "[-e]", HELP_DEFAULT },
    { "pwd",      cmd_pwd,      "", HELP_DEFAULT },
    { "readlink", cmd_readlink, "PATH", HELP_DEFAULT },
    { "rm",       cmd_rm,       "[-f] [-r] PATH...", HELP_DEFAULT },
    { "rmdir",    cmd_rmdir,    "DIR...", HELP_DEFAULT },
    { "seq",      cmd_seq,      "[FIRST [INCREMENT]] LAST", HELP_DEFAULT },
    { "sleep",    cmd_sleep,    "SECONDS", HELP_DEFAULT },
    { "sort",     cmd_sort,     "[-n] [-r] [-u] [FILE...]", HELP_DEFAULT },
    { "stat",     cmd_stat,     "PATH...", HELP_DEFAULT },
    { "strings",  cmd_strings,  "[-n LENGTH] [-t FORMAT] [FILE...]", HELP_DEFAULT },
    { "tail",     cmd_tail,     "[-n COUNT] [FILE...]", HELP_DEFAULT },
    { "tee",      cmd_tee,      "[-a] [FILE...]", HELP_DEFAULT },
    { "touch",    cmd_touch,    "[-a] [-c] [-m] FILE...", HELP_DEFAULT },
    { "umount",   cmd_umount,   "[-f] [-l] TARGET...", HELP_DEFAULT },
    { "uname",    cmd_uname,    "[-a] [-s] [-n] [-r] [-v] [-m]", HELP_DEFAULT },
    { "uniq",     cmd_uniq,     "[-c] [-d] [-u] [FILE]", HELP_DEFAULT },
    { "wc",       cmd_wc,       "[-c] [-l] [-w] [FILE...]", HELP_DEFAULT },
    { "whoami",   cmd_whoami,   "", HELP_DEFAULT },
    { "xxd",      cmd_xxd,      "[-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]", HELP_DEFAULT },
};

static int finish_output(int status)
{
    /* A line-buffered write may already have failed and emptied the buffer. */
    if (fflush(stdout) != 0 || ferror(stdout)) {
        box_write_error();
        return status == 0 ? 1 : status;
    }
    return status;
}

static int run_command(const struct command *command, int argc, char **argv)
{
    box_progname = command->name;
    if (argc == 2 &&
        (((command->help & HELP_LONG) && strcmp(argv[1], "--help") == 0) ||
         ((command->help & HELP_SHORT) && strcmp(argv[1], "-h") == 0))) {
        if (command->usage[0] != '\0')
            (void)fprintf(stdout, "usage: %s %s\n", command->name,
                          command->usage);
        else
            (void)fprintf(stdout, "usage: %s\n", command->name);
        return finish_output(0);
    }
    return finish_output(command->run(argc, argv));
}

/*
 * With stderr closed, the first file an applet opens could become descriptor 2
 * and collect its messages. Hold the number with a descriptor that refuses
 * writes, as a closed one does; "/" exists even before /dev is mounted.
 */
static int stderr_guard = -1; /* held for the life of the process */

static void reserve_stderr(void)
{
    int fd;

    if (fcntl(2, F_GETFD) >= 0)
        return;
    fd = open("/", O_RDONLY | O_DIRECTORY);
    if (fd >= 0 && fd != 2) {
        /* Descriptors 0 and 1 stay closed if they were. */
        stderr_guard = dup2(fd, 2);
        (void)close(fd);
        return;
    }
    stderr_guard = fd;
}

int main(int argc, char **argv)
{
    const char *name;
    size_t i;
    int shift = 0;

    reserve_stderr();
    if (argc == 0 || argv == NULL) {
        box_error("missing argv");
        return 2;
    }
    name = box_basename(argv[0]);
    if (strcmp(name, "slopbox") == 0) {
        if (argc < 2) {
            (void)fprintf(stderr,
                          "usage: slopbox COMMAND [ARG...]\ncommands:");
            for (i = 0; i < sizeof commands / sizeof commands[0]; i++)
                (void)fprintf(stderr, " %s", commands[i].name);
            (void)fputc('\n', stderr);
            return 2;
        }
        name = argv[1];
        shift = 1;
    }
    if (strcmp(name, "--help") == 0 || strcmp(name, "-h") == 0) {
        (void)fprintf(stdout, "usage: slopbox COMMAND [ARG...]\ncommands:");
        for (i = 0; i < sizeof commands / sizeof commands[0]; i++)
            (void)fprintf(stdout, " %s", commands[i].name);
        (void)fputc('\n', stdout);
        return finish_output(0);
    }
    for (i = 0; i < sizeof commands / sizeof commands[0]; i++) {
        if (strcmp(name, commands[i].name) == 0)
            return run_command(&commands[i], argc - shift, argv + shift);
    }
    box_error("unknown command '%s'", name);
    return 2;
}
