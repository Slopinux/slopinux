/*
 * slopbox: one binary for the Slopinux core utilities (Stage 4, D-021).
 * Invoke as `slopbox CMD ...` or through a symlink named after CMD.
 */

#include <stddef.h>
#include <string.h>

#include "common.h"

int cmd_cat(int argc, char **argv);
int cmd_cp(int argc, char **argv);
int cmd_df(int argc, char **argv);
int cmd_dmesg(int argc, char **argv);
int cmd_echo(int argc, char **argv);
int cmd_head(int argc, char **argv);
int cmd_insmod(int argc, char **argv);
int cmd_ln(int argc, char **argv);
int cmd_ls(int argc, char **argv);
int cmd_mkdir(int argc, char **argv);
int cmd_mount(int argc, char **argv);
int cmd_mv(int argc, char **argv);
int cmd_pwd(int argc, char **argv);
int cmd_printf(int argc, char **argv);
int cmd_ps(int argc, char **argv);
int cmd_readlink(int argc, char **argv);
int cmd_rm(int argc, char **argv);
int cmd_rmdir(int argc, char **argv);
int cmd_sleep(int argc, char **argv);
int cmd_sort(int argc, char **argv);
int cmd_stat(int argc, char **argv);
int cmd_tail(int argc, char **argv);
int cmd_touch(int argc, char **argv);
int cmd_umount(int argc, char **argv);
int cmd_wc(int argc, char **argv);
int cmd_chmod(int argc, char **argv);
int cmd_chown(int argc, char **argv);
int cmd_uname(int argc, char **argv);
int cmd_env(int argc, char **argv);
int cmd_find(int argc, char **argv);
int cmd_grep(int argc, char **argv);
int cmd_date(int argc, char **argv);
int cmd_id(int argc, char **argv);
int cmd_kill(int argc, char **argv);
int cmd_whoami(int argc, char **argv);

struct command {
    const char *name;
    int (*run)(int argc, char **argv);
    const char *usage;
};

static const struct command commands[] = {
    { "cat",      cmd_cat,      "FILE..." },
    { "chmod",    cmd_chmod,    "MODE FILE..." },
    { "chown",    cmd_chown,    "OWNER[:GROUP] FILE..." },
    { "cp",       cmd_cp,       "[-p] SOURCE DEST" },
    { "date",     cmd_date,     "[-u] [+FORMAT]" },
    { "df",       cmd_df,       "[-h] [PATH...]" },
    { "dmesg",    cmd_dmesg,    "[-c]" },
    { "echo",     cmd_echo,     "[-n] [-e] [STRING...]" },
    { "env",      cmd_env,      "" },
    { "find",     cmd_find,     "[PATH...] [-name PATTERN] [-type f|d|l]" },
    { "grep",     cmd_grep,     "[-c] [-F] [-i] [-l] [-n] [-q] [-v] PATTERN [FILE...]" },
    { "head",     cmd_head,     "[-n COUNT] [FILE...]" },
    { "id",       cmd_id,       "" },
    { "insmod",   cmd_insmod,   "FILE [PARAM...]" },
    { "kill",     cmd_kill,     "[-SIGNAL] PID..." },
    { "ln",       cmd_ln,       "[-s] [-f] TARGET LINK" },
    { "ls",       cmd_ls,       "[-a] [-1] [-d] [-l] [PATH...]" },
    { "mkdir",    cmd_mkdir,    "[-p] [-m MODE] DIR..." },
    { "mount",    cmd_mount,    "[-r] [-t TYPE] [-o OPTIONS] SOURCE TARGET" },
    { "mv",       cmd_mv,       "SOURCE DEST" },
    { "printf",   cmd_printf,   "FORMAT [ARG...]" },
    { "ps",       cmd_ps,       "[-e]" },
    { "pwd",      cmd_pwd,      "" },
    { "readlink", cmd_readlink, "PATH" },
    { "rm",       cmd_rm,       "[-f] [-r] PATH..." },
    { "rmdir",    cmd_rmdir,    "DIR..." },
    { "sleep",    cmd_sleep,    "SECONDS" },
    { "sort",     cmd_sort,     "[-n] [-r] [-u] [FILE...]" },
    { "stat",     cmd_stat,     "PATH..." },
    { "tail",     cmd_tail,     "[-n COUNT] [FILE...]" },
    { "touch",    cmd_touch,    "[-a] [-c] [-m] FILE..." },
    { "umount",   cmd_umount,   "[-f] [-l] TARGET..." },
    { "uname",    cmd_uname,    "[-a] [-s] [-n] [-r] [-v] [-m]" },
    { "wc",       cmd_wc,       "[-c] [-l] [-w] [FILE...]" },
    { "whoami",   cmd_whoami,   "" },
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
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 ||
                      strcmp(argv[1], "-h") == 0)) {
        if (command->usage[0] != '\0')
            (void)fprintf(stdout, "usage: %s %s\n", command->name,
                          command->usage);
        else
            (void)fprintf(stdout, "usage: %s\n", command->name);
        return finish_output(0);
    }
    return finish_output(command->run(argc, argv));
}

int main(int argc, char **argv)
{
    const char *name;
    size_t i;
    int shift = 0;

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
