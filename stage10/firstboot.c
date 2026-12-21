/* Only on a fresh ext4 root. Commit by replacing ourselves with slopinit. */
#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

static int run(char *const args[])
{
    int status;
    pid_t pid = fork();
    if (pid < 0)
        return -1;
    if (!pid) {
        execve(args[0], args, (char *[]){NULL});
        _exit(127);
    }
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status)
        && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static int setup(void)
{
    char name[33];
    errno = 0;
    struct passwd *existing = getpwuid(1000);
    if (existing) {
        if (strlen(existing->pw_name) >= sizeof name)
            return -1;
        strcpy(name, existing->pw_name);
    } else {
        if (errno || fprintf(stderr, "Slopinux setup - new username: ") < 0)
            return -1;
        size_t i = 0;
        for (;;) {
            char c;
            if (read(0, &c, 1) != 1)
                return -1;
            if (c == '\n')
                break;
            if (i == sizeof name - 1 || !((c >= 'a' && c <= 'z') ||
                (i && (c == '_' || (c >= '0' && c <= '9')))))
                return -1;
            name[i++] = c;
        }
        name[i] = '\0';
        if (!i || run((char *[]){"/bin/slopuser", "add", name, NULL}))
            return -1;
    }
    if (fprintf(stderr, "Set password for %s\n", name) < 0 ||
        run((char *[]){"/bin/passwd", name, NULL}) ||
        fprintf(stderr, "Set password for root\n") < 0 ||
        run((char *[]){"/bin/passwd", "root", NULL}))
        return -1;
    sync();
    if (rename("/bin/slopinit", "/init"))
        return -1;
    sync();
    return execve("/init", (char *[]){"/init", NULL}, (char *[]){NULL});
}

int main(void)
{
    if (getpid() != 1)
        return 1;
    if (setup() < 0)
        (void)fprintf(stderr, "Setup failed. Powering off; retry on next boot.\n");
    sync();
    if (slop_reboot(SLOP_REBOOT_POWER_OFF) < 0)
        (void)fprintf(stderr, "Poweroff failed\n");
    for (;;)
        sleep(60);
}
