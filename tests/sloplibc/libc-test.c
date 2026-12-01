/*
 * Stage 2 startup and syscall-layer test.
 *
 * Runs on the host under a controlled environment and as PID 1 inside QEMU. In both
 * cases it checks argc/argv, environ, the auxv handoff, pid_t and the syscall error
 * range, plus real error paths for write(). As PID 1 it prints "libc-test: PASS" and
 * powers the VM off. Prints the PASS line and exits 0 on the host; harmless.
 */

#include <errno.h>
#include <stddef.h>
#include <sys/reboot.h>
#include <unistd.h>

#include "slop_syscall.h"
#include "startup.h"

#define AT_PAGESZ 6UL

static int failures;

static size_t slen(const char *s)
{
    size_t n = 0;

    while (s[n] != '\0')
        n++;
    return n;
}

static int streq(const char *a, const char *b)
{
    size_t i = 0;

    while (a[i] != '\0' && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static void fail(const char *what)
{
    static const char prefix[] = "libc-test: FAIL: ";
    static const char newline[] = "\n";

    failures++;
    (void)!write(2, prefix, sizeof prefix - 1);
    (void)!write(2, what, slen(what));
    (void)!write(2, newline, sizeof newline - 1);
}

static void expect(int condition, const char *what)
{
    if (!condition)
        fail(what);
}

static int env_has(char **env, const char *entry)
{
    for (; env != NULL && *env != NULL; env++) {
        if (streq(*env, entry))
            return 1;
    }
    return 0;
}

int main(int argc, char **argv, char **envp)
{
    unsigned long *aux = slop_auxv;
    unsigned long pagesz = 0;
    pid_t pid = getpid();
    /* PID 1 alone is not enough: the kernel runs the initramfs /init with argv[0]
     * exactly "/init". Requiring both keeps the power-off path deliberate. */
    int is_init = (pid == 1) && argv != NULL && argv[0] != NULL &&
                  streq(argv[0], "/init");
    int found_null = 0;
    int arg_count = 0;
    int env_count = 0;
    int i;

    while (argv != NULL && argv[arg_count] != NULL)
        arg_count++;
    while (envp != NULL && envp[env_count] != NULL)
        env_count++;

    expect(argc >= 1, "argc is positive");
    expect(argv != NULL && argv[0] != NULL && argv[0][0] != '\0',
           "argv[0] is present");
    expect(arg_count == argc, "argc matches the argv count");
    expect(argv[argc] == NULL, "argv is NULL-terminated at argc");
    if (!is_init) {
        if (argc >= 2)
            expect(streq(argv[1], "slop-argv-sentinel"),
                   "argv[1] is the sentinel argument");
        expect(envp != NULL, "envp is present");
        expect(environ == envp, "environ equals envp");
        expect(env_count == 2, "environment has the two controlled entries");
        expect(env_has(envp, "SLOP_TEST_ENV=ok"),
               "environment contains SLOP_TEST_ENV=ok");
        expect(env_has(envp, "SLOP_SECOND=yes"),
               "environment contains SLOP_SECOND=yes");
    } else {
        /* PID 1 gets the kernel's environment; only the pointer chain is fixed. */
        expect(environ == envp, "environ equals the kernel envp");
    }

    expect(aux == (unsigned long *)(envp + env_count + 1),
           "auxv starts right after the envp terminator");
    if (aux != NULL) {
        for (i = 0; i < 512; i += 2) {
            if (aux[i] == 0) {
                found_null = 1;
                break;
            }
            if (aux[i] == AT_PAGESZ)
                pagesz = aux[i + 1];
        }
        expect(found_null, "auxv has an AT_NULL terminator");
        expect(pagesz > 0, "auxv reports a page size");
    }

    expect(pid > 0, "getpid returns a positive pid_t");
    expect(write(1, "", 0) == 0, "write of zero bytes returns 0");

    errno = 0;
    expect(write(-1, "x", 1) == -1, "write to a bad fd fails");
    expect(errno == EBADF, "write to a bad fd sets EBADF");

    expect(slop_syscall_failed(-1), "-1 is a syscall error");
    expect(slop_syscall_failed(-4095), "-4095 is a syscall error");
    expect(!slop_syscall_failed(-4096), "-4096 is not a syscall error");
    expect(!slop_syscall_failed(-123456), "a large negative value is not an error");
    expect(!slop_syscall_failed(0), "0 is not a syscall error");
    expect(!slop_syscall_failed(42), "a positive value is not a syscall error");

    expect(slop_syscall6(999999L, 0, 0, 0, 0, 0, 0) == -ENOSYS,
           "an unknown syscall returns -ENOSYS");

    if (failures != 0) {
        if (is_init)
            (void)slop_reboot(SLOP_REBOOT_POWER_OFF);
        return 1;
    }

    (void)!write(1, "libc-test: PASS\n", 16);
    if (is_init) {
        if (slop_reboot(SLOP_REBOOT_POWER_OFF) != 0)
            return 1;
    }
    return 0;
}
