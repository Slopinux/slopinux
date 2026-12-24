/*
 * stage10-firstboot without its effects, for test_firstboot.py: the program's own source, with
 * every function that would change the system replaced by one that only prints its name. So it is
 * safe on the build host. fork, waitpid and read from standard input are the real ones.
 *
 * usage: stage10-firstboot-steps PID USER [FAILING]
 *   PID      1, or something else to run it as another process
 *   USER     the account with the user ID 1000, `none`, or `broken` for an unreadable database
 *   FAILING  the printed step that fails
 */
#include <errno.h>
#include <pwd.h>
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

static int test_execve(const char *path, char *const args[], char *const environment[])
{
    if (strcmp(path, args[0]) != 0 || environment[0])
        _exit(99);
    int fails = step((const char *const *)args);
    if (strcmp(path, "/init") == 0 && fails)
        return -1;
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

static int test_reboot(unsigned int command)
{
    (void)step((const char *const[]){
        command == SLOP_REBOOT_POWER_OFF ? "power off" : "another reboot", NULL});
    _exit(0);
}

static unsigned int test_sleep(unsigned int seconds)
{
    (void)seconds;
    _exit(99);
}

#define main firstboot_main
#define getpid test_getpid
#define getpwuid test_getpwuid
#define execve test_execve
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
    return firstboot_main();
}
