/*
 * stage10-firstboot without its effects, for test_firstboot.py: the program's own source, with
 * every function that would change the system replaced by one that only prints its name. So it is
 * safe on the build host. fork, waitpid and read from standard input are the real ones, unless one
 * of them is to fail.
 *
 * usage: stage10-firstboot-steps PID USER [FAILING]
 *   PID      1, or something else to run it as another process
 *   USER     the account with the user ID 1000, `none`, or `broken` for an unreadable database
 *   FAILING  the printed step that fails; `killed`, `missing`, `no fork` or `no waitpid` and a
 *            command, for how it goes wrong; `read` for an error at the end of the input; or
 *            `message` and how the text begins that cannot be written
 */
#include <errno.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t test_pid;
static const char *user;
static const char *failing = "";

/* Prints a step. One write, so that the order is right in all processes. Returns whether it fails. */
static int step(const char *const words[])
{
    char line[256];
    size_t length = 0;

    for (size_t i = 0; words[i]; ++i) {
        size_t more = strlen(words[i]);
        if (length + more + 2 > sizeof line)
            _exit(99);
        if (i)
            line[length++] = ' ';
        memcpy(line + length, words[i], more);
        length += more;
    }
    line[length] = '\0';
    int fails = strcmp(line, failing) == 0;
    line[length++] = '\n';
    if (write(1, line, length) != (ssize_t)length)
        _exit(99);
    return fails;
}

static pid_t test_getpid(void)
{
    return test_pid;
}

static struct passwd *test_getpwuid(uid_t uid)
{
    static struct passwd found;
    static char name[64];

    if (uid != 1000 || strcmp(user, "broken") == 0) {
        errno = EIO;
        return NULL;
    }
    if (strcmp(user, "none") == 0)
        return NULL;
    if (strlen(user) >= sizeof name)
        _exit(99);
    strcpy(name, user);
    found.pw_name = name;
    return &found;
}

/* Whether FAILING is `how` and then this command. */
static int goes_wrong(const char *how, const char *const words[])
{
    char line[256];
    size_t length = 0;

    if (strncmp(failing, how, strlen(how)) || failing[strlen(how)] != ' ')
        return 0;
    for (size_t i = 0; words[i]; ++i) {
        if (length + strlen(words[i]) + 2 > sizeof line)
            _exit(99);
        if (i)
            line[length++] = ' ';
        strcpy(line + length, words[i]);
        length += strlen(words[i]);
    }
    return strcmp(line, failing + strlen(how) + 1) == 0;
}

static char *const *command;    /* what `run` starts now */

static pid_t test_fork(void)
{
    return goes_wrong("no fork", (const char *const *)command) ? -1 : fork();
}

static pid_t test_waitpid(pid_t pid, int *status, int options)
{
    pid_t found = waitpid(pid, status, options);
    return goes_wrong("no waitpid", (const char *const *)command) ? -1 : found;
}

static int test_fprintf(FILE *stream, const char *format, ...)
{
    va_list values;

    if (strncmp(failing, "message ", 8) == 0 && strncmp(format, failing + 8, strlen(failing + 8)) == 0)
        return -1;
    va_start(values, format);
    int length = vfprintf(stream, format, values);
    va_end(values);
    return length;
}

/* Without a byte the caller's one is a line feed, so only the result says that there is none. */
static ssize_t test_read(int fd, char *byte, size_t size)
{
    ssize_t found = read(fd, byte, size);
    if (found != 1)
        *byte = '\n';
    return found == 0 && strcmp(failing, "read") == 0 ? -1 : found;
}

static int test_execve(const char *path, char *const args[], char *const environment[])
{
    if (strcmp(path, args[0]) != 0 || environment[0])
        _exit(99);
    int fails = step((const char *const *)args);
    if (strcmp(path, "/init") == 0 && fails)
        return -1;
    if (goes_wrong("missing", (const char *const *)args))
        return -1;
    if (goes_wrong("killed", (const char *const *)args))
        __builtin_trap();
    _exit(fails);
}

static void test_sync(void)
{
    (void)step((const char *const[]){"sync", NULL});
}

static int test_rename(const char *from, const char *to)
{
    return step((const char *const[]){"rename", from, to, NULL}) ? -1 : 0;
}

static int test_reboot(unsigned int how)
{
    if (step((const char *const[]){
            how == SLOP_REBOOT_POWER_OFF ? "power off" : "another reboot", NULL}))
        return -1;
    _exit(0);
}

static unsigned int test_sleep(unsigned int seconds)
{
    (void)seconds;
    (void)step((const char *const[]){"sleep", NULL});
    _exit(0);
}

#define main firstboot_main
#define getpid test_getpid
#define getpwuid test_getpwuid
#define fork() (command = args, test_fork())
#define waitpid test_waitpid
#define fprintf test_fprintf
#define execve test_execve
#define read test_read
#define sync test_sync
#define rename test_rename
#define slop_reboot test_reboot
#define sleep test_sleep
#include "../../stage10-firstboot/firstboot.c"
#undef main

int main(int argc, char *argv[])
{
    if (argc < 3 || argc > 4)
        return 99;
    test_pid = strcmp(argv[1], "1") == 0 ? 1 : 7;
    user = argv[2];
    if (argc == 4)
        failing = argv[3];
    errno = EIO;    /* an old error, which says nothing about the account database */
    return firstboot_main();
}
