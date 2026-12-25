/*
 * Stage 2 libc test.
 *
 * Runs on the host under a controlled environment and as PID 1 inside QEMU. Checks
 * startup (argc/argv, environ, auxv), pid_t, the syscall error range, write() error
 * paths, the memory functions and the heap allocator; the string, ctype and file tests
 * live in libc-test-*.c and are linked into the same binary. File tests create files in
 * the current directory, which the host script points at build/. As PID 1 it prints
 * "libc-test: PASS" and powers the VM off. Harmless on the host.
 */

#include <dirent.h>
#include <errno.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "libc-test.h"
#include "slop_syscall.h"
#include "startup.h"
#include "userdb.h"

static int failures;

/* Deliberately larger alignment than a page, with a non-rounded .tbss end. */
_Alignas(8192) static _Thread_local volatile unsigned char tls_image[] = {23, 0, 91};
static _Thread_local volatile unsigned char tls_zero[37];

static unsigned char tls_source[64] __attribute__((aligned(64))) = {
    0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
    0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x01,
};

static void make_auxv(unsigned long *aux, const void *headers, unsigned long count,
                      unsigned long stride)
{
    aux[0] = AT_PHDR;
    aux[1] = (unsigned long)headers;
    aux[2] = AT_PHENT;
    aux[3] = stride;
    aux[4] = AT_PHNUM;
    aux[5] = count;
    aux[6] = 0;
    aux[7] = 0;
}

static int prepare_headers(const struct slop_phdr *headers, unsigned long count,
                           struct slop_tls *tls)
{
    unsigned long aux[8];

    make_auxv(aux, headers, count, sizeof *headers);
    return slop_tls_prepare(aux, tls);
}

static void expect_startup_127(const char *what, const struct slop_phdr *headers,
                               unsigned long count, unsigned long stride)
{
    struct {
        char *envp[1];
        unsigned long auxv[8];
    } startup;
    int fds[2];
    pid_t pid;
    int status = 0;
    char message[128];
    size_t used = 0;

    startup.envp[0] = NULL;
    make_auxv(startup.auxv, headers, count, stride);
    if (pipe(fds) != 0) {
        expect(0, "create static TLS startup failure pipe");
        return;
    }
    pid = fork();
    if (pid == 0) {
        (void)close(fds[0]);
        int output = dup2(fds[1], 2);
        if (output != 2)
            _exit(99);
        (void)close(fds[1]);
        slop_start_main(0, NULL, (char **)&startup.envp);
        _exit(close(output) == 0 ? 98 : 97);
    }
    (void)close(fds[1]);
    if (pid > 0) {
        ssize_t n;
        while (used < sizeof message) {
            n = read(fds[0], message + used, sizeof message - used);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            used += (size_t)n;
        }
        (void)close(fds[0]);
        if (waitpid(pid, &status, 0) != pid)
            status = 0;
    } else {
        (void)close(fds[0]);
    }
    static const char expected[] = "sloplibc: static TLS setup failed\n";
    expect(pid > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 127 &&
           used == sizeof expected - 1 && memcmp(message, expected, used) == 0, what);
}

static void test_static_tls(void)
{
    volatile unsigned long address = (unsigned long)tls_image;
    /* Even slophello now links errno, so exercise the TLS-free path explicitly. */
    const struct slop_phdr load_only = {.type = 1}; /* PT_LOAD only */
    unsigned long no_tls[] = {AT_PHDR, (unsigned long)&load_only, AT_PHNUM, 1,
                              AT_PHENT, sizeof load_only, 0, 0};
    int *slot = &errno;
    unsigned long missing[] = {0, 0};
    unsigned long wrong_stride[] = {AT_PHDR, getauxval(AT_PHDR), AT_PHNUM, 1,
                                    AT_PHENT, 1, 0, 0};
    unsigned long bad_aux[8];
    struct slop_phdr headers[3];
    struct slop_tls tls = {0};

    expect(address % 8192 == 0, "static TLS honors large alignment");
    expect(tls_image[0] == 23 && tls_image[1] == 0 && tls_image[2] == 91,
           "static TLS copies the initial image");
    for (size_t i = 0; i < sizeof tls_zero; i++)
        expect(tls_zero[i] == 0, "static TLS zeroes the remaining bytes");
    tls_zero[36] = 77;
    tls_image[0] = 11;
    expect(*(volatile unsigned char *)address == 11 && tls_zero[36] == 77,
           "TLS addresses and direct accesses refer to the same writable data");
    expect(slop_static_tls(NULL) == -1 && slop_static_tls(missing) == -1 &&
           slop_static_tls(wrong_stride) == -1, "reject missing or invalid program header metadata");
    expect(slop_static_tls(no_tls) == 0 && &errno == slot && tls_image[0] == 11,
           "startup without PT_TLS leaves the thread pointer alone");

    /* Synthetic program-header table for slop_tls_prepare (#230). */
    const struct slop_phdr load = {
        .type = 1, .flags = 4, .offset = 0, .vaddr = (uint64_t)tls_source,
        .filesz = sizeof tls_source, .memsz = sizeof tls_source, .align = 4096,
    };
    const struct slop_phdr pt_tls = {
        .type = 7, .flags = 4, .offset = 0, .vaddr = (uint64_t)tls_source,
        .filesz = 8, .memsz = 16, .align = 8,
    };

    expect(slop_tls_prepare(NULL, &tls) == -EINVAL && slop_tls_prepare(no_tls, NULL) == -EINVAL,
           "TLS prepare rejects null arguments");
    expect(prepare_headers(&load_only, 1, &tls) == 0 && tls.base == NULL,
           "TLS prepare handles a header table without PT_TLS");
    make_auxv(bad_aux, &load_only, 1, sizeof load_only);
    bad_aux[1] = 0;
    expect(slop_tls_prepare(bad_aux, &tls) == -EINVAL, "TLS prepare rejects missing AT_PHDR");
    make_auxv(bad_aux, &load_only, 1, 0);
    expect(slop_tls_prepare(bad_aux, &tls) == -EINVAL, "TLS prepare rejects a zero AT_PHENT");
    make_auxv(bad_aux, &load_only, 0, sizeof load_only);
    expect(slop_tls_prepare(bad_aux, &tls) == -EINVAL, "TLS prepare rejects AT_PHNUM 0");
    make_auxv(bad_aux, &load_only, 65536UL, sizeof load_only);
    expect(slop_tls_prepare(bad_aux, &tls) == -EINVAL, "TLS prepare rejects AT_PHNUM above 65535");
    make_auxv(bad_aux, (const void *)((const char *)&load_only + 1), 1, sizeof load_only);
    expect(slop_tls_prepare(bad_aux, &tls) == -EINVAL, "TLS prepare rejects a misaligned AT_PHDR");
    make_auxv(bad_aux, (const void *)(UINTPTR_MAX - 7UL), 1, sizeof load_only);
    expect(slop_tls_prepare(bad_aux, &tls) == -EINVAL, "TLS prepare rejects AT_PHDR range overflow");

    headers[0] = load; headers[1] = pt_tls; headers[2] = pt_tls;
    expect(prepare_headers(headers, 3, &tls) == -EINVAL, "TLS prepare rejects two PT_TLS headers");

    headers[0] = load; headers[1] = pt_tls; headers[1].filesz = 17;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects filesz above memsz");
    headers[1] = pt_tls; headers[1].vaddr = UINTPTR_MAX - 4;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects vaddr overflow");

    headers[0] = load; headers[1] = pt_tls; headers[0].flags = 0;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare requires a readable PT_LOAD");
    headers[0] = load; headers[0].filesz = sizeof tls_source + 1;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects load filesz above memsz");
    headers[0] = load; headers[0].memsz = sizeof tls_source - 1;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects load memsz below filesz");
    headers[0] = load; headers[1] = pt_tls; headers[1].vaddr = (uint64_t)tls_source + 60;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects an image outside its load");
    headers[0] = load; headers[1] = pt_tls; headers[1].vaddr = (uint64_t)tls_source - 8;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects TLS before its load");
    headers[0] = load; headers[1] = pt_tls; headers[0].vaddr = (uint64_t)tls_source + 1;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects a load after its TLS");
    headers[0] = load; headers[1] = pt_tls; headers[0].offset = 1;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects an offset above the TLS offset");
    headers[0] = load; headers[1] = pt_tls; headers[1].offset = 4;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects mismatched file/vaddr offsets");
    headers[0] = load; headers[1] = pt_tls; headers[0].filesz = 0;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects an image not covered by a load");

    headers[0] = load; headers[1] = pt_tls; headers[1].align = 3;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects a non-power-of-two alignment");
    headers[0] = load; headers[1] = pt_tls;
    headers[0].offset = 0; headers[0].filesz = sizeof tls_source;
    headers[1].offset = 8; headers[1].vaddr = (uint64_t)tls_source + 8; headers[1].align = 16;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects a misaligned TLS vaddr");
    headers[0] = load; headers[1] = pt_tls;
    headers[1].filesz = 0; headers[1].vaddr = (uint64_t)tls_source;
    headers[1].memsz = SIZE_MAX; headers[1].align = 64;
    expect(prepare_headers(headers, 2, &tls) == -EINVAL, "TLS prepare rejects a memsz alignment overflow");
    headers[1].memsz = (size_t)INTPTR_MAX + 1;
    headers[1].align = 16;
    expect(prepare_headers(headers, 2, &tls) == -ENOMEM, "TLS prepare rejects a span above address space");

    headers[0] = load; headers[1] = pt_tls;
    tls = (struct slop_tls){0};
    expect(prepare_headers(headers, 2, &tls) == 0 && tls.base != NULL && tls.tp != 0 &&
           tls.tp % 16 == 0 &&
           memcmp((void *)(tls.tp - 16), tls_source, 8) == 0 &&
           *(uintptr_t *)tls.tp == tls.tp &&
           ((unsigned char *)tls.tp - 16)[15] == 0,
           "TLS prepare copies and aligns a synthetic image");
    if (tls.base != NULL)
        expect(munmap(tls.base, tls.length) == 0, "release the synthetic TLS image");

    /* Startup failure exits 127 with the diagnostic, both for malformed metadata
     * and for a mapping refused under the limited address-space run. */
    expect_startup_127("startup exits 127 on invalid program header metadata",
                       &load_only, 1, 1);
    if (getenv("SLOP_TEST_MALLOC_LIMIT") != NULL) {
        struct slop_phdr huge[2];
        huge[0] = load;
        huge[1] = pt_tls;
        huge[1].filesz = 0;
        huge[1].vaddr = (uint64_t)tls_source;
        huge[1].memsz = 1024UL * 1024UL * 1024UL;
        huge[1].align = 64;
        huge[0].filesz = 0;
        huge[0].memsz = 0;
        expect(prepare_headers(huge, 2, &tls) == -ENOMEM,
               "TLS prepare reports mmap failure under limited address space");
        expect_startup_127("startup exits 127 when TLS mmap fails under limited address space",
                           huge, 2, sizeof huge[0]);
    }
}

/* A fork by itself only copies the address space. Install a fresh TLS image
 * inside the child and compare both slots there, while both mappings live. */
static void test_errno_tls(void)
{
    int *old = &errno;
    int status;
    pid_t pid;

    *old = EIO;
    pid = fork();
    if (pid == 0) {
        const char *inherited = strerror(12345);
        if (errno != EIO || slop_static_tls(slop_auxv) != 0)
            _exit(1);
        if (&errno == old || errno != 0)
            _exit(2);
        if (close(-1) != -1 || errno != EBADF || *old != EIO)
            _exit(3);
        if (strcmp(strerror(54321), "54321") != 0 || strcmp(inherited, "12345") != 0)
            _exit(4);
        _exit(0);
    }
    expect(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0, "fresh TLS has a distinct zeroed errno");
    expect(&errno == old && errno == EIO, "parent keeps its errno after child TLS setup");
}

/* Host modes for exit/atexit (scripts/tests/libc-test.sh checks stdout and status). */
static void at_first(void)
{
    (void)printf("[first]");
}

static void at_second(void)
{
    (void)printf("[second]");
}

static void at_late(void)
{
    (void)printf("[late]");
}

/* Registered during exit: must still run, after the handler that registered it. */
static void at_registers(void)
{
    (void)printf("[registers]");
    (void)atexit(at_late);
}

static void at_noop(void)
{
}
int libc_test_is_init;
int libc_test_malloc_limited;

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

/* Host-only fuzz harness: parse every generated file in `directory`. */
static int userdb_fuzz(const char *directory)
{
    DIR *dir;
    struct dirent *entry;
    char path[4096];
    unsigned long files = 0;

    dir = opendir(directory);
    if (dir == NULL)
        return 1;
    for (;;) {
        int length;
        struct stat st;

        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) {
            if (errno != 0) {
                (void)closedir(dir);
                return 1;
            }
            break;
        }
        if (streq(entry->d_name, ".") || streq(entry->d_name, ".."))
            continue;
        length = snprintf(path, sizeof path, "%s/%s", directory, entry->d_name);
        if (length < 0 || (size_t)length >= sizeof path) {
            (void)closedir(dir);
            return 1;
        }
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        (void)slop_getpwnam_file(path, "alice");
        (void)slop_getgrnam_file(path, "users");
        (void)slop_getspnam_file(path, "alice");
        (void)slop_userdb_check_file(SLOP_USERDB_PASSWD, path, NULL, NULL);
        (void)slop_userdb_check_file(SLOP_USERDB_GROUP, path, NULL, NULL);
        (void)slop_userdb_check_file(SLOP_USERDB_SHADOW, path, NULL, NULL);
        files++;
    }
    if (closedir(dir) != 0 || files == 0)
        return 1;
    (void)fprintf(stderr, "userdb-fuzz: parsed %lu files\n", files);
    return 0;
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

void expect(int condition, const char *what)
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

    if (!is_init && argc == 2 && streq(argv[1], "r4-exec-child"))
        return env_has(envp, "R4_CHILD=ok") && write(1, "exec", 4) == 4 ? 37 : 1;

    /* Separate host mode for the script: stderr must be unbuffered, so the formatted
     * text reaches fd 2 before the raw write that follows it. */
    if (!is_init && argc == 2 && streq(argv[1], "slop-stderr-order")) {
        if (fprintf(stderr, "libc-test: stderr ") != 18)
            return 1;
        return write(2, "order\n", 6) == 6 ? 0 : 1;
    }
    /* Separate host modes for process termination (D-016). */
    if (!is_init && argc == 2 && streq(argv[1], "slop-parallel-exit"))
        return test_parallel_exit();
    if (!is_init && argc == 2 && streq(argv[1], "slop-last-thread")) {
        test_last_thread();
        return 1;
    }
    if (!is_init && argc == 2 && streq(argv[1], "slop-exit")) {
        int n;

        /* Handlers run in reverse order, then stdio is flushed: "[buffered]" was
         * printed first but only reaches the file at exit, after the handlers' text
         * in the same buffer. 32 registrations fit, the 33rd fails. */
        (void)printf("[buffered]");
        if (atexit(at_first) != 0 || atexit(at_second) != 0 || atexit(at_registers) != 0)
            return 1;
        for (n = 3; n < 32; n++) {
            if (atexit(at_noop) != 0)
                return 1;
        }
        if (atexit(at_noop) == 0)
            return 1;
        exit(3);
    }
    if (!is_init && argc == 2 && streq(argv[1], "slop-exit-return")) {
        if (atexit(at_first) != 0)
            return 1;
        (void)printf("[returned]");
        return 5;
    }
    if (!is_init && argc == 2 && (streq(argv[1], "slop-abort") ||
                                  streq(argv[1], "slop-abort-blocked"))) {
        if (streq(argv[1], "slop-abort-blocked")) {
            unsigned long set = 1UL << (6 - 1); /* SIGABRT */

            /* rt_sigprocmask(SIG_BLOCK = 0, &set, NULL, 8) */
            if (slop_syscall6(14, 0, (long)&set, 0, 8, 0, 0) != 0)
                return 1;
        }
        /* Must not appear: abort does not flush stdio. */
        (void)printf("[unflushed]");
        abort();
    }

    /* Separate host mode: a large fread from stdin (direct read, bypassing the
     * buffer) must also flush the pending prompt first. */
    if (!is_init && argc == 2 && streq(argv[1], "slop-stdin-fread")) {
        static char big[2 * BUFSIZ];
        size_t got;

        if (printf("libc-test: fread-prompt A") != 25)
            return 1;
        got = fread(big, 1, sizeof big, stdin);
        if (write(1, "B\n", 2) != 2)
            return 1;
        return got == 18 && feof(stdin) ? 0 : 1;
    }
    if (!is_init && argc == 3 && streq(argv[1], "slop-userdb-fuzz"))
        return userdb_fuzz(argv[2]);
    if (!is_init && argc == 3 && streq(argv[1], "slop-config-fuzz"))
        return libc_test_config_fuzz(argv[2]);
    /* Host mode: only the build-sandbox calls (D-112), to check them quickly where the
     * whole suite cannot run (for example under a container's system-call filter). */
    if (!is_init && argc == 2 && streq(argv[1], "slop-sandbox")) {
        test_sandbox();
        (void)printf("libc-test: sandbox calls: %s (%d failure(s))%s\n",
                     failures == 0 ? "PASS" : "FAIL", failures,
                     access("libc-test-skips", F_OK) == 0 ? "; skips in libc-test-skips" : "");
        return failures == 0 ? 0 : 1;
    }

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
        expect(env_count == 2 || env_count == 3,
               "environment has the two or three controlled entries");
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
        errno = EIO;
        expect(getauxval(AT_PAGESZ) == pagesz && errno == EIO,
               "getauxval matches the initial stack and preserves errno");
        expect(getauxval(~0UL) == 0 && errno == ENOENT, "getauxval missing key");
        errno = 0;
        expect(getauxval(0) == 0 && errno == ENOENT, "AT_NULL is not an entry");
    }

    test_static_tls();
    test_errno_tls();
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

    /* Memory functions. */
    {
        char src[8] = "abcdefg";
        char dst[8];
        char ov[8] = "abcdefg";
        int ok;

        expect(memcpy(dst, src, sizeof src) == dst, "memcpy returns dest");
        expect(memcmp(dst, src, sizeof src) == 0, "memcpy copied every byte");
        expect(memset(dst, 'z', 4) == dst, "memset returns dest");
        expect(dst[0] == 'z' && dst[3] == 'z' && dst[4] == 'e',
               "memset wrote exactly the requested range");
        expect(memcmp("abc", "abd", 3) < 0, "memcmp orders a smaller byte first");
        expect(memcmp("abc", "abc", 3) == 0, "memcmp equal buffers");
        expect(memcmp("abd", "abc", 3) > 0, "memcmp orders a larger byte first");
        expect(memcmp("abcX", "abcY", 3) == 0, "memcmp stops at count");
        expect(memcmp("abcX", "abcY", 4) != 0, "memcmp compares the last byte");
        {
            const char ma[3] = {'a', '\0', 'b'};
            const char mb[3] = {'a', '\0', 'c'};

            expect(memcmp(ma, mb, 3) < 0, "memcmp handles embedded NUL bytes");
        }

        expect(memmove(ov + 2, ov, 5) == ov + 2, "memmove returns dest");
        expect(memcmp(ov, "ababcde", 8) == 0, "memmove forwards overlap");
        memmove(ov, ov + 2, 5);
        expect(memcmp(ov, "abcdede", 8) == 0, "memmove backwards overlap");

        ok = 1;
        memset(dst, 0, sizeof dst);
        for (i = 0; i < (int)sizeof dst; i++) {
            if (dst[i] != 0)
                ok = 0;
        }
        expect(ok, "memset zeroed the whole buffer");

        /* Zero-length calls must not touch the buffer. */
        memcpy(dst, "abcdefg", 8);
        expect(memcpy(dst, "ZZZ", 0) == dst && dst[0] == 'a',
               "memcpy with count 0 changes nothing");
        expect(memmove(dst, "ZZZ", 0) == dst && dst[0] == 'a',
               "memmove with count 0 changes nothing");
        expect(memset(dst, 'q', 0) == dst && dst[0] == 'a',
               "memset with count 0 changes nothing");
        expect(memcmp(dst, "ZZZ", 0) == 0, "memcmp with count 0 is equal");
    }

    /* Heap allocator. */
    {
        unsigned char *p;
        unsigned char *q;
        unsigned char *r;
        unsigned char *blocker;
        int ok;

        /* Splitting a fresh chunk must leave the next payload 96 bytes further on. */
        p = malloc(64);
        q = malloc(64);
        expect(p != NULL && q != NULL, "malloc two small blocks");
        if (p != NULL && q != NULL) {
#ifndef SLOP_MALLOC_DEBUG
            expect(q == p + 96, "split leaves adjacent payloads");
#endif
            expect(((unsigned long)q & 15UL) == 0, "split keeps 16-byte alignment");
            free(p);
            free(q);
        }

        /*
         * A blocker right after the block forces realloc through malloc + copy + free.
         * No free block of 80 bytes is left by the checks above, so both come from the
         * same free block, back to back; that premise is checked, not assumed (the
         * placement order is the allocator's, D-121). Next payload: 80 bytes plus the
         * 32-byte header, or in debug mode 80 plus 32 bytes of canaries plus the
         * 64-byte header.
         */
        p = malloc(80);
        blocker = malloc(80);
        expect(p != NULL && blocker != NULL, "malloc for forced realloc move");
        if (p != NULL && blocker != NULL) {
#ifdef SLOP_MALLOC_DEBUG
            expect(blocker == p + 176, "the blocker follows the block");
#else
            expect(blocker == p + 112, "the blocker follows the block");
#endif
            for (i = 0; i < 64; i++)
                p[i] = (unsigned char)i;
            q = realloc(p, 4096);
            expect(q != NULL && q != p, "realloc moves when the neighbour is used");
            if (q != NULL) {
                ok = 1;
                for (i = 0; i < 64; i++) {
                    if (q[i] != (unsigned char)i)
                        ok = 0;
                }
                expect(ok, "moving realloc preserves the old bytes");
                free(q);
            } else {
                free(p);
            }
            free(blocker);
        }

        /* Odd sizes split at 16-byte boundaries. */
        p = malloc(64);
        q = malloc(17);
        r = malloc(33);
        blocker = malloc(49);
        expect(p != NULL && q != NULL && r != NULL && blocker != NULL,
               "malloc odd sizes");
        if (p != NULL && q != NULL && r != NULL && blocker != NULL) {
            expect(((unsigned long)p & 15UL) == 0, "odd sizes: first aligned");
            expect(((unsigned long)q & 15UL) == 0, "odd sizes: second aligned");
            expect(((unsigned long)r & 15UL) == 0, "odd sizes: third aligned");
            expect(((unsigned long)blocker & 15UL) == 0, "odd sizes: fourth aligned");
            free(p);
            free(q);
            free(r);
            free(blocker);
        }

        /* Shrinking in place must keep the pointer and the first bytes. */
        p = malloc(4096);
        expect(p != NULL, "malloc for realloc shrink");
        if (p != NULL) {
            for (i = 0; i < 32; i++)
                p[i] = (unsigned char)i;
            q = realloc(p, 32);
            expect(q == p, "realloc shrinks in place");
            if (q != NULL) {
                ok = 1;
                for (i = 0; i < 32; i++) {
                    if (q[i] != (unsigned char)i)
                        ok = 0;
                }
                expect(ok, "shrinking realloc preserves the bytes");
                free(q);
            }
        }

        p = malloc(64);
        expect(p != NULL, "malloc returns memory");
        if (p != NULL) {
            expect(((unsigned long)p & 15UL) == 0, "malloc is 16-byte aligned");
            for (i = 0; i < 64; i++)
                p[i] = (unsigned char)i;
            free(p);
        }
        free(NULL);
        expect(malloc(0) == NULL, "malloc(0) returns NULL");

        p = calloc(16, 8);
        expect(p != NULL, "calloc returns memory");
        if (p != NULL) {
            ok = 1;
            for (i = 0; i < 128; i++) {
                if (p[i] != 0)
                    ok = 0;
            }
            expect(ok, "calloc zeroes the allocation");
            free(p);
        }

        errno = 0;
        p = malloc((size_t)-1);
        expect(p == NULL, "a SIZE_MAX malloc fails");
        expect(errno == ENOMEM, "a SIZE_MAX malloc sets ENOMEM");

        errno = 0;
        p = malloc((size_t)-1 / 2); /* PTRDIFF_MAX: must not crash */
        expect(p == NULL, "a PTRDIFF_MAX malloc fails");
        expect(errno == ENOMEM, "a PTRDIFF_MAX malloc sets ENOMEM");

        errno = 0;
        p = malloc((size_t)-1 - 4095);
        expect(p == NULL, "a near-SIZE_MAX malloc fails");
        expect(errno == ENOMEM, "a near-SIZE_MAX malloc sets ENOMEM");

        errno = 0;
        p = malloc(0xFFFFFFFFFFFFEFE0UL); /* old signed-overflow crash */
        expect(p == NULL, "a wrapping-size malloc fails");
        expect(errno == ENOMEM, "a wrapping-size malloc sets ENOMEM");

        errno = 0;
        p = calloc((size_t)-1, 2);
        expect(p == NULL, "calloc overflow fails");
        expect(errno == ENOMEM, "calloc overflow sets ENOMEM");

        /* 4 * ((SIZE_MAX / 4) + 1) wraps to zero; without the check malloc(0)
         * would return NULL without setting ENOMEM. */
        errno = 0;
        p = calloc(4, (size_t)-1 / 4 + 1);
        expect(p == NULL, "calloc wrapping product fails");
        expect(errno == ENOMEM, "calloc wrapping product sets ENOMEM");

        p = realloc(NULL, 16);
        expect(p != NULL, "realloc(NULL, n) allocates");
        if (p != NULL)
            free(p);
        p = malloc(16);
        expect(p != NULL, "malloc for realloc(p, 0)");
        if (p != NULL)
            expect(realloc(p, 0) == NULL, "realloc(p, 0) returns NULL");

        /* Two adjacent 4 KiB blocks, freed together, must satisfy a 6 KiB request.
         * The debug allocator deliberately does not coalesce, so this is default-only. */
#ifndef SLOP_MALLOC_DEBUG
        p = malloc(4096);
        q = malloc(4096);
        expect(p != NULL && q != NULL, "malloc two large blocks");
        if (p != NULL && q != NULL) {
            free(p);
            free(q);
            r = malloc(6000);
            expect(r == p, "free coalesces adjacent blocks");
            if (r != NULL)
                free(r);
        }
#endif

        /* Run under a low RLIMIT_AS by the test script, so brk(2) really fails. */
        if (env_has(envp, "SLOP_TEST_MALLOC_LIMIT=1")) {
            errno = 0;
            p = malloc(64UL * 1024UL * 1024UL);
            expect(p == NULL, "malloc fails when brk is limited");
            expect(errno == ENOMEM, "a limited malloc sets ENOMEM");
            if (p != NULL)
                free(p);
        }
    }

    {
        int marker;
        void *out = &marker;
        errno = EIO;
        expect(posix_memalign(&out, 0, 1) == EINVAL &&
               posix_memalign(&out, 4, 1) == EINVAL &&
               posix_memalign(&out, 24, 0) == EINVAL && out == &marker && errno == EIO,
               "posix_memalign rejects invalid alignment before zero size");
        expect(posix_memalign(&out, 64, (size_t)-1) == ENOMEM &&
               posix_memalign(&out, 1UL << 63, 1) == ENOMEM && out == &marker && errno == EIO,
               "posix_memalign rejects overflow without changing output or errno");
        if (env_has(envp, "SLOP_TEST_MALLOC_LIMIT=1"))
            expect(posix_memalign(&out, 4096, 64UL << 20) == ENOMEM &&
                   out == &marker && errno == EIO, "posix_memalign limited brk");
        expect(posix_memalign(&out, 64, 0) == 0 && out == NULL, "posix_memalign zero");
        for (size_t align = 8; align <= 4096; align *= 2) {
            void *other = NULL;
            out = NULL;
            expect(posix_memalign(&out, align, 73) == 0 && out != NULL &&
                   (unsigned long)out % align == 0, "posix_memalign odd size");
            if (out == NULL)
                continue;
            memset(out, 0x55, 73);
            expect(posix_memalign(&other, align, 73) == 0 && other != NULL &&
                   (unsigned long)other % align == 0, "posix_memalign second block");
            if (other != NULL)
                memset(other, 0xaa, 73);
            free(other);
            expect(((unsigned char *)out)[0] == 0x55 && ((unsigned char *)out)[72] == 0x55,
                   "aligned allocations are independent");
            free(out);
        }
    }

    libc_test_is_init = is_init;
    libc_test_malloc_limited = !is_init && env_has(envp, "SLOP_TEST_MALLOC_LIMIT=1");
    test_strings();
    test_ctype();
    test_files();
    test_process();
    test_paths(argv[0]);
    test_thread();
    test_keys();
    test_pthread();
    test_fork_locks();
    test_signals();
    test_sockets();
    test_slopio();
    test_inet();
    test_filesystem();
    test_mman();
    test_userdb();
    test_identity();
    test_config();
    test_sandbox();
    test_math();
    test_mtrans();
    test_time();
    test_printf();
    test_float();
    test_stdio_threads();
    /* Last: in the limited run these exhaust the heap. Afterwards the debug allocator
     * re-checks the poison of every freed byte on each call, which would make the
     * allocation-heavy tests above take minutes. */
    test_env();
    test_stdio();
    if (!is_init)
        test_std_streams();

    if (failures != 0) {
        if (is_init) {
            (void)fflush(NULL);
            (void)slop_reboot(SLOP_REBOOT_POWER_OFF);
        }
        return 1;
    }

    (void)!write(1, "libc-test: PASS\n", 16);
    if (is_init) {
        (void)fflush(NULL);
        if (slop_reboot(SLOP_REBOOT_POWER_OFF) != 0)
            return 1;
        return 0;
    }
    /* Left in the buffer on purpose: the startup code must flush it after main
     * returns, and the script checks that stdout ends with it. */
    (void)printf("libc-test: exit-flush");
    return 0;
}
