/*
 * Host unit tests for the password hash used by login and passwd (Stage 6 #5b).
 * The fixed SHA-256/PBKDF2 vectors live in tests/slopcrypto; this suite checks the
 * D-045 hash format, the lock convention and the prompt reader.
 *
 * `auth-test verify HASH PASSWORD` exits 0 when the password matches and is used by
 * the passwd scratch-root suite.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <shadow.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "auth.h"
#include "getty-terminal.h"
#include <poll.h>

static int failures;
static int checks;

static void check(int condition, const char *what)
{
    checks++;
    if (condition) {
        (void)printf("slopuser-auth-test: PASS: %s\n", what);
    } else {
        failures++;
        (void)printf("slopuser-auth-test: FAIL: %s\n", what);
    }
}

static void test_fixed_vectors(void)
{
    static const char alice[] =
        "$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2";
    static const char root[] =
        "$pbkdf2-sha256$600000$000102030405060708090a0b0c0d0e0f$"
        "cfeb644c6c843e330cd35b9c5499c988df8d6ac40bc47d077fa9b90cb8e49fd1";

    check(auth_verify_password("secret", alice) == 1, "fixed alice hash matches");
    check(auth_verify_password("wrong", alice) == 0,
          "fixed alice hash rejects a wrong password");
    check(auth_verify_password("rootpw", root) == 1, "fixed root hash matches");
}

static void test_malformed(void)
{
    static const char *const bad[] = {
        "",
        "x",
        "$pbkdf2-sha256$",
        "$pbkdf2-sha256$600000$",
        "$pbkdf2-sha256$600000$00$00",
        "$pbkdf2-sha256$0$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2",
        "$pbkdf2-sha256$10000001$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2",
        "$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2",
        "$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd",
        "$pbkdf2-sha256$600000$101112131415161718191A1B1C1D1E1F$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2",
        "$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2$",
        "$pbkdf2-sha256$60000x$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2",
        "pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2",
    };
    size_t i;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char label[64];

        (void)snprintf(label, sizeof label, "malformed hash %lu rejected",
                       (unsigned long)i);
        check(auth_verify_password("secret", bad[i]) == -1, label);
    }
}

static void test_locked(void)
{
    static const char hash[] =
        "$pbkdf2-sha256$600000$101112131415161718191a1b1c1d1e1f$"
        "101f52e78644f2f6047053c8bcfc635d0219c8b4fcd08cba0d435a49d0337dd2";

    check(auth_locked("") == 1, "empty hash is locked");
    check(auth_locked("!") == 1, "bare ! is locked");
    check(auth_locked("*") == 1, "bare * is locked");
    check(auth_locked("!$pbkdf2-sha256$600000$00") == 1,
          "!-prefixed hash is locked");
    check(auth_locked("*$pbkdf2-sha256$600000$00") == 1,
          "*-prefixed hash is locked");
    check(auth_locked(hash) == 0, "a normal hash is not locked");
    check(auth_locked(NULL) == 1, "a missing hash is locked");
}

static int disabled_is(const struct spwd *sp, const char *expected)
{
    const char *reason = auth_account_disabled(sp);

    if (expected == NULL)
        return reason == NULL;
    return reason != NULL && strcmp(reason, expected) == 0;
}

static void test_account_disabled(void)
{
    struct spwd sp;
    time_t now = time(NULL);
    long today;

    if (now == (time_t)-1) {
        check(0, "aging rule: read the clock");
        return;
    }
    today = (long)(now / 86400);
    memset(&sp, 0, sizeof sp);
    sp.sp_lstchg = -1;
    sp.sp_max = -1;
    sp.sp_inact = -1;
    sp.sp_expire = -1;
    check(disabled_is(&sp, NULL), "aging rule: unset fields allow the account");
    sp.sp_expire = 0;
    check(disabled_is(&sp, NULL), "aging rule: expiry 0 is ignored");
    sp.sp_expire = today + 1;
    check(disabled_is(&sp, NULL), "aging rule: expiry tomorrow allows the account");
    sp.sp_expire = today;
    check(disabled_is(&sp, "account expired"),
          "aging rule: expiry today is refused");
    sp.sp_expire = today - 1;
    check(disabled_is(&sp, "account expired"),
          "aging rule: expiry yesterday is refused");

    sp.sp_expire = -1;
    sp.sp_lstchg = today - 10;
    sp.sp_max = 0;
    sp.sp_inact = 10;
    check(disabled_is(&sp, "password inactive"),
          "aging rule: inactivity deadline today is refused");
    sp.sp_lstchg = today - 9;
    check(disabled_is(&sp, NULL),
          "aging rule: inactivity deadline tomorrow allows the account");
    sp.sp_inact = -1;
    check(disabled_is(&sp, NULL),
          "aging rule: unset inactivity disables the inactivity lockout");
    sp.sp_inact = 10;
    sp.sp_max = -1;
    check(disabled_is(&sp, NULL),
          "aging rule: unset maximum age disables the inactivity lockout");
    sp.sp_max = 0;
    sp.sp_inact = 0;
    sp.sp_lstchg = today - 1;
    check(disabled_is(&sp, "password inactive"),
          "aging rule: zero inactivity after the last change is refused");
    sp.sp_lstchg = 0;
    check(disabled_is(&sp, NULL),
          "aging rule: last-change day 0 disables the inactivity lockout");

    sp.sp_lstchg = today - 10;
    sp.sp_max = 0;
    sp.sp_inact = 10;
    sp.sp_expire = today;
    check(disabled_is(&sp, "account expired"),
          "aging rule: expiry is reported before inactivity");
    sp.sp_expire = 2147483647;
    sp.sp_lstchg = 2147483647;
    sp.sp_max = 2147483647;
    sp.sp_inact = 2147483647;
    check(disabled_is(&sp, NULL),
          "aging rule: maximum day fields do not overflow the deadline");
    {
        int change;

        check(auth_aging_at(&sp, 2147483647, &change) != NULL && !change,
              "maximum absolute expiry is enforced on its exact day");
        sp.sp_expire = -1;
        check(auth_aging_at(&sp, 2147483647, &change) == NULL && !change,
              "maximum age fields do not force renewal on the day of change");
        sp.sp_max = 0;
        sp.sp_inact = -1;
        check(auth_aging_at(&sp, 2147483647, &change) == NULL && !change,
              "maximum age zero allows re-login on the day of change");
        sp.sp_lstchg = 100;
        sp.sp_max = 10;
        sp.sp_inact = -1;
        check(auth_aging_at(&sp, 109, &change) == NULL && !change,
              "ordinary session before maximum age");
        check(auth_aging_at(&sp, 110, &change) == NULL && change,
              "renew at maximum age without inactivity");
        sp.sp_inact = 2;
        check(auth_aging_at(&sp, 111, &change) == NULL && change,
              "renew during grace period");
        check(auth_aging_at(&sp, 112, &change) != NULL && !change,
              "no renewal on inactivity deadline");
        sp.sp_inact = 0;
        check(auth_aging_at(&sp, 110, &change) != NULL && !change,
              "zero grace locks at maximum age");
        sp.sp_max = -1;
        check(auth_aging_at(&sp, 110, &change) == NULL && !change,
              "disabled maximum age");
        sp.sp_lstchg = 0;
        check(auth_aging_at(&sp, 110, &change) == NULL && change,
              "day zero forces renewal even without maximum age");
        check(auth_aging_at(&sp, -1, &change) != NULL && !change,
              "clock failure blocks both shell and renewal");
        sp.sp_expire = 110;
        check(auth_aging_at(&sp, 110, &change) != NULL && !change,
              "absolute expiry precedes forced change");
    }
}

static void test_roundtrip(void)
{
    char hash[AUTH_HASH_MAX];
    char long_password[AUTH_PASSWORD_MAX + 1];
    size_t i;

    check(auth_hash_password("correct horse", hash, sizeof hash) == 0,
          "hash a new password");
    check(strncmp(hash, "$pbkdf2-sha256$600000$", 22) == 0,
          "new hash has the D-045 format");
    check(auth_verify_password("correct horse", hash) == 1,
          "new hash verifies its password");
    check(auth_verify_password("Correct horse", hash) == 0,
          "new hash rejects a different password");

    for (i = 0; i < AUTH_PASSWORD_MAX; i++)
        long_password[i] = (char)('a' + (i % 26));
    long_password[AUTH_PASSWORD_MAX] = '\0';
    check(auth_hash_password(long_password, hash, sizeof hash) == 0,
          "hash a maximum-length password");
    check(auth_verify_password(long_password, hash) == 1,
          "maximum-length password verifies");
}

static void test_line_reader(void)
{
    int fds[2];
    char line[16];
    ssize_t written;

    if (pipe2(fds, O_CLOEXEC) != 0) {
        check(0, "create a pipe for the line reader");
        return;
    }
    written = write(fds[1], "alice\r\nbob\r\n", 12);
    if (written != 12) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        check(0, "write the line fixture");
        return;
    }
    if (close(fds[1]) != 0) {
        (void)close(fds[0]);
        check(0, "close the line fixture");
        return;
    }
    check(auth_read_line(fds[0], "", line, sizeof line) == 0 &&
          strcmp(line, "alice") == 0, "line reader ends a CRLF line without the CR");
    check(auth_read_line(fds[0], "", line, sizeof line) == 0 &&
          strcmp(line, "bob") == 0, "CRLF is a single delimiter across reads");
    (void)close(fds[0]);

    /* Without ICRNL a terminal delivers CR, and the writer stays open while a user
     * is still at the prompt: auth_read_line() must finish at CR by itself. */
    {
        int input[2];
        int result[2];
        pid_t child;
        struct pollfd pfd;
        char status = 0;
        int reaped = 0;
        int ok = 0;

        if (pipe2(input, O_CLOEXEC) != 0) {
            check(0, "create the CR input pipe");
            return;
        }
        if (pipe2(result, O_CLOEXEC) != 0) {
            (void)close(input[0]);
            (void)close(input[1]);
            check(0, "create the CR result pipe");
            return;
        }
        if (write(input[1], "alice\r", 6) == 6) {
            child = fork();
            if (child == 0) {
                char cr_line[16];
                char byte = 0;

                (void)close(input[1]);
                (void)close(result[0]);
                if (auth_read_line(input[0], "", cr_line, sizeof cr_line) == 0 &&
                    strcmp(cr_line, "alice") == 0)
                    byte = 1;
                if (write(result[1], &byte, 1) != 1)
                    _exit(1);
                _exit(0);
            }
            (void)close(input[0]);
            (void)close(result[1]);
            if (child > 0) {
                pfd.fd = result[0];
                pfd.events = POLLIN;
                pfd.revents = 0;
                if (poll(&pfd, 1, 2000) > 0)
                    ok = read(result[0], &status, 1) == 1 && status == 1;
                if (!ok)
                    (void)kill(child, SIGKILL);
                if (waitpid(child, NULL, 0) == child)
                    reaped = 1;
            }
        } else {
            (void)close(input[0]);
            (void)close(result[1]);
        }
        (void)close(input[1]);
        (void)close(result[0]);
        check(ok && reaped, "line reader ends at CR without waiting for LF");
    }

    if (pipe2(fds, O_CLOEXEC) == 0) {
        written = write(fds[1], "0123456789abcdefghij\n", 21);
        if (written == 21) {
            (void)close(fds[1]);
            check(auth_read_line(fds[0], "", line, sizeof line) == -1 &&
                  errno == E2BIG, "line reader rejects an over-long line");
        } else {
            (void)close(fds[1]);
            check(0, "write the over-long line fixture");
        }
        (void)close(fds[0]);
    }
}

/* D-093 decision 11 and owner answer (d): the login PATH puts ~/.local/bin first,
 * then the system SPAM profile, then /bin; ~/.local/bin only for a home that is not
 * "/" and is a real directory (no-follow) owned by the account. The fixtures live in
 * the working directory (the runner's scratch directory under build/). */
static void test_login_path(void)
{
    static const char *system_part =
        "/var/lib/spam/profiles/default/current/tree/bin:/bin";
    static const char *unusable[] = {"", "home/alice", "/home/a:b", "/home/a\nb",
                                     "/home/a\x7f", ".", "/", "//", NULL};
    char base[1024];
    char owned[1200];
    char slashed[1200];
    char expected[1400];
    char other[1200];
    char path[4300];
    char tiny[16];
    char long_home[4096];
    uid_t me = geteuid();
    size_t i;
    int fd;

    if (getcwd(base, sizeof base) == NULL) {
        check(0, "login PATH: working directory");
        return;
    }
    (void)snprintf(owned, sizeof owned, "%s/login-home", base);
    (void)snprintf(slashed, sizeof slashed, "%s/login-home//", base);
    (void)snprintf(expected, sizeof expected, "%s/.local/bin:%s", owned, system_part);
    check(mkdir(owned, 0700) == 0 || errno == EEXIST, "login PATH: home fixture");
    check(auth_login_path(owned, me, path, sizeof path) == 0 && strcmp(path, expected) == 0,
          "login PATH: ~/.local/bin, then the system profile, then /bin");
    check(auth_login_path(slashed, me, path, sizeof path) == 0 && strcmp(path, expected) == 0,
          "login PATH: trailing slashes are dropped");
    check(auth_login_path(owned, me + 1, path, sizeof path) == 0 && strcmp(path, system_part) == 0,
          "login PATH: a home owned by another user adds no user entry");
    (void)snprintf(other, sizeof other, "%s/login-missing", base);
    check(auth_login_path(other, me, path, sizeof path) == 0 && strcmp(path, system_part) == 0,
          "login PATH: a home that does not exist adds no user entry");
    (void)snprintf(other, sizeof other, "%s/login-link", base);
    (void)unlink(other);
    check(symlink("login-home", other) == 0, "login PATH: symlink fixture");
    check(auth_login_path(other, me, path, sizeof path) == 0 && strcmp(path, system_part) == 0,
          "login PATH: a home that is a symbolic link adds no user entry");
    (void)snprintf(other, sizeof other, "%s/login-file", base);
    fd = open(other, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    check(fd >= 0 && close(fd) == 0, "login PATH: file fixture");
    check(auth_login_path(other, me, path, sizeof path) == 0 && strcmp(path, system_part) == 0,
          "login PATH: a home that is not a directory adds no user entry");
    check(auth_login_path("/", 0, path, sizeof path) == 0 && strcmp(path, system_part) == 0,
          "login PATH: a home of / adds no user entry, also for root");
    for (i = 0; i < sizeof unusable / sizeof unusable[0]; i++)
        check(auth_login_path(unusable[i], me, path, sizeof path) == 0 &&
                  strcmp(path, system_part) == 0,
              "login PATH: an unusable home adds no user entry");
    errno = 0;
    check(auth_login_path(owned, me, tiny, sizeof tiny) == -1 &&
              errno == E2BIG && tiny[0] == '\0',
          "login PATH: a short buffer fails with E2BIG and an empty string");
    /* The longest home (4095 bytes, nested owned directories) still fits. */
    i = (size_t)snprintf(long_home, sizeof long_home, "%s", owned);
    while (i + 2 < sizeof long_home) {
        size_t part = sizeof long_home - 2 - i;

        if (part > 200)
            part = 200;
        long_home[i] = '/';
        memset(long_home + i + 1, 'd', part);
        i += 1 + part;
        long_home[i] = '\0';
        if (mkdir(long_home, 0700) != 0 && errno != EEXIST)
            break;
    }
    check(strlen(long_home) == sizeof long_home - 1 &&
              auth_login_path(long_home, me, path, sizeof path) == 0 &&
              strlen(path) == 4095 + strlen("/.local/bin:") + strlen(system_part),
          "login PATH: the longest home still fits login's buffer");
}

/* Write `text` into a new pipe and close its write end, so reading fds[0] returns
 * `text` and then end of file. 0, or -1 with both ends closed. */
static int feed(int fds[2], const char *text)
{
    size_t length = strlen(text);

    if (pipe2(fds, O_CLOEXEC) != 0)
        return -1;
    if (length > 0 && write(fds[1], text, length) != (ssize_t)length) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        return -1;
    }
    if (close(fds[1]) != 0) {
        (void)close(fds[0]);
        return -1;
    }
    return 0;
}

static int all_zero(const char *buffer, size_t size)
{
    size_t i;

    for (i = 0; i < size; i++) {
        if (buffer[i] != 0)
            return 0;
    }
    return 1;
}

/* 1 when auth_read_line() on a pipe holding `text` fails with `error` and leaves its
 * output buffer all zero. */
static int line_fails_wiped(const char *text, int error)
{
    char line[16];
    int fds[2];
    int ok;

    if (feed(fds, text) != 0)
        return 0;
    memset(line, 'X', sizeof line);
    ok = auth_read_line(fds[0], "", line, sizeof line) == -1 && errno == error &&
         all_zero(line, sizeof line);
    (void)close(fds[0]);
    return ok;
}

/* auth_read_new_password() on a pipe holding `text`, or -1 without a pipe. */
static int new_password_from(const char *text, char *hash, size_t size)
{
    int fds[2];
    int result;

    if (feed(fds, text) != 0)
        return -1;
    memset(hash, 'X', size);
    result = auth_read_new_password(fds[0], hash, size);
    (void)close(fds[0]);
    return result;
}

/*
 * D-082: the documented output buffers hold nothing of a password or hash after a
 * failed call. (The stack scratch buffers inside the functions cannot be inspected
 * from here; slopuser-auth-test.sh checks that every function calls slop_wipe.)
 */
static void test_wipes(void)
{
    static const struct {
        const char *input;
        int expected;
        const char *what;
    } cases[] = {
        { "abc\nabd\n", AUTH_NEW_MISMATCH, "mismatched new passwords" },
        { "\n\n", AUTH_NEW_EMPTY, "an empty new password" },
        { "abc\n", AUTH_NEW_UNREADABLE, "a missing retyped password" },
        { "", AUTH_NEW_UNREADABLE, "no input" },
    };
    char hash[AUTH_HASH_MAX];
    char small[24];
    size_t i;

    check(line_fails_wiped("0123456789abcdefghij\n", E2BIG),
          "an over-long line is wiped from the output buffer");
    check(line_fails_wiped("", 0), "end of input leaves a zeroed output buffer");

    memset(small, 'X', sizeof small);
    check(auth_hash_password("secret", small, sizeof small) == -1 && errno == E2BIG &&
          all_zero(small, sizeof small),
          "a hash that does not fit is wiped, not left truncated");

    check(new_password_from("correct horse\ncorrect horse\n", hash, sizeof hash) ==
              AUTH_NEW_OK && auth_verify_password("correct horse", hash) == 1,
          "a confirmed new password is hashed");

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char label[96];

        (void)snprintf(label, sizeof label, "%s is refused and the hash buffer wiped",
                       cases[i].what);
        check(new_password_from(cases[i].input, hash, sizeof hash) ==
                  cases[i].expected && all_zero(hash, sizeof hash), label);
    }
}

/* Stop a private pty exactly as the serial STOP character does. */
static void test_output_restart(int switch_discipline)
{
    int master = open("/dev/ptmx", O_RDWR | O_NOCTTY | O_CLOEXEC);
    int tty = -1, zero = 0, ok = 0;
    unsigned int number;
    char path[64];

    if (master >= 0 && ioctl(master, TIOCSPTLCK, &zero) == 0 &&
        ioctl(master, TIOCGPTN, &number) == 0) {
        (void)snprintf(path, sizeof path, "/dev/pts/%u", number);
        tty = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    }
    if (tty >= 0 && reset_terminal(tty) == 0 && write(master, "\023", 1) == 1) {
        struct pollfd out = {.fd = tty, .events = POLLOUT};
        struct timespec tick = {.tv_nsec = 1000000};

        for (int i = 0; i < 100 && poll(&out, 1, 0) == 1; i++)
            (void)nanosleep(&tick, NULL);
        int null_discipline = 27; /* Linux N_NULL */
        int current = -1;
        ok = poll(&out, 1, 0) == 0 &&
             (!switch_discipline || ioctl(tty, TIOCSETD, &null_discipline) == 0) &&
             reset_terminal(tty) == 0 && ioctl(tty, TIOCGETD, &current) == 0 &&
             current == N_TTY && write(tty, "login", 5) == 5;
    }
    if (tty >= 0)
        (void)close(tty);
    if (master >= 0)
        (void)close(master);
    check(ok, switch_discipline ? "getty reset restarts Ctrl-S output after N_NULL" :
                                 "getty reset restarts output stopped by Ctrl-S");
}

int main(int argc, char **argv)
{
    if (argc == 4 && strcmp(argv[1], "verify") == 0) {
        int result = auth_verify_password(argv[3], argv[2]);

        if (result == 1)
            return 0;
        (void)fprintf(stderr, "auth-test: password does not match\n");
        return 1;
    }
    if (argc != 1) {
        (void)fprintf(stderr, "usage: %s [verify HASH PASSWORD]\n", argv[0]);
        return 2;
    }
    test_fixed_vectors();
    test_malformed();
    test_locked();
    test_account_disabled();
    test_roundtrip();
    test_line_reader();
    test_output_restart(0);
    test_output_restart(1);
    test_login_path();
    test_wipes();
    if (failures != 0) {
        (void)fprintf(stderr, "slopuser-auth-test: FAIL (%d of %d checks)\n",
                      failures, checks);
        return 1;
    }
    (void)printf("slopuser-auth-test: PASS (%d checks)\n", checks);
    return 0;
}
