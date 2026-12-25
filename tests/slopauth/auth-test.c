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

#include "attempts.h"
#include "auth.h"
#include "getty-terminal.h"
#include "login-request.h"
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

static int write_fixture(const char *path, const char *text, mode_t mode)
{
    size_t length = strlen(text);
    size_t done = 0;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);

    if (fd < 0)
        return -1;
    while (done < length) {
        ssize_t written = write(fd, text + done, length - done);

        if (written <= 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)written;
    }
    if (fchmod(fd, mode) != 0 || close(fd) != 0)
        return -1;
    return 0;
}

static int read_fixture(const char *path, char *buffer, size_t size)
{
    size_t used = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    if (fd < 0)
        return -1;
    while (used + 1 < size) {
        ssize_t got = read(fd, buffer + used, size - 1 - used);

        if (got < 0) {
            if (errno == EINTR)
                continue;
            (void)close(fd);
            return -1;
        }
        if (got == 0)
            break;
        used += (size_t)got;
    }
    if (close(fd) != 0)
        return -1;
    buffer[used] = '\0';
    return 0;
}

static int state_is(const char *path, const char *expected)
{
    char buffer[1024];

    return read_fixture(path, buffer, sizeof buffer) == 0 &&
           strcmp(buffer, expected) == 0;
}

static int attempt_begin_result(const char *root, const char *name, time_t now,
                                int expected, int expected_errno, const char *what)
{
    struct auth_attempt attempt;
    int result;
    int error = 0;

    errno = 0;
    result = auth_attempt_begin(root, name, 1, now, &attempt);
    if (result < 0)
        error = errno;
    if (result == 0)
        auth_attempt_abort(&attempt);
    check(result == expected &&
              (expected >= 0 || error == expected_errno),
          what);
    return result;
}

static int attempt_fail_n(const char *root, const char *name, time_t now,
                          unsigned long count)
{
    struct auth_attempt attempt;
    unsigned long i;

    for (i = 0; i < count; i++) {
        if (auth_attempt_begin(root, name, 1, now, &attempt) != 0)
            return -1;
        if (auth_attempt_finish(root, name, 1, now, 0, &attempt) != 0)
            return -1;
    }
    return 0;
}

static void test_attempt_policy(void)
{
    static const struct {
        unsigned long failures;
        unsigned long cooldown;
    } schedule[] = {
        {0, 0}, {1, 0}, {4, 0}, {5, 30}, {6, 60}, {7, 120},
        {8, 240}, {9, 300}, {10, 300}, {20, 300}, {999, 300},
    };
    static const char *const malformed[] = {
        "",
        "slopuser-attempts 2\n",
        "slopuser-attempts 1",
        "slopuser-attempts 1\nalice 0 100\n",
        "slopuser-attempts 1\nalice 1000 100\n",
        "slopuser-attempts 1\nalice 05 100\n",
        "slopuser-attempts 1\nalice 5 0100\n",
        "slopuser-attempts 1\nalice 5 x\n",
        "slopuser-attempts 1\nalice 5 100 extra\n",
        "slopuser-attempts 1\n-alice 1 5\n",
        "slopuser-attempts 1\n.alice 1 5\n",
        "slopuser-attempts 1\nalice 1 5\nalice 2 6\n",
        "slopuser-attempts 1\nbob 1 5\nalice 1 6\n",
        "slopuser-attempts 1\r\nalice 1 5\r\n",
        "slopuser-attempts 1\nbad/name 1 5\n",
    };
    static const unsigned long cooldowns[] = {30, 60, 120, 240, 300, 300};
    static char huge[70000];
    char root[] = "attempts-root";
    char state[128];
    char lock[128];
    char target[128];
    char hard[128];
    char stale[180];
    struct auth_attempt attempt;
    struct stat st;
    unsigned long long last = 1000000;
    unsigned long count;
    unsigned long i;
    char label[160];
    char expected_state[160];

    (void)snprintf(state, sizeof state, "%s/.slopuser.attempts", root);
    (void)snprintf(lock, sizeof lock, "%s/.slopuser.attempts.lock", root);
    (void)snprintf(target, sizeof target, "%s/target", root);
    (void)snprintf(hard, sizeof hard, "%s/hard", root);
    (void)snprintf(stale, sizeof stale, "%s/.slopuser.attempts.tmp.42.0123456789abcdef",
                   root);
    if (mkdir(root, 0700) != 0 && errno != EEXIST) {
        check(0, "attempt policy: create scratch root");
        return;
    }
    (void)chmod(root, 0700);
    (void)unlink(state);
    (void)unlink(lock);
    (void)unlink(target);
    (void)unlink(hard);
    (void)unlink(stale);

    for (i = 0; i < sizeof schedule / sizeof schedule[0]; i++) {
        (void)snprintf(label, sizeof label,
                       "attempt cooldown for %lu failure(s) is %lu s",
                       schedule[i].failures, schedule[i].cooldown);
        check(auth_attempt_cooldown(schedule[i].failures) ==
                  schedule[i].cooldown, label);
    }

    check(write_fixture(stale, "leftover\n", 0600) == 0,
          "attempt policy: create a stale temporary fixture");
    check(auth_attempt_begin(root, "alice", 1, (time_t)last, &attempt) == 0,
          "attempt policy: begin a new account");
    check(stat(stale, &st) != 0 && errno == ENOENT,
          "attempt policy: a stale state temporary file is removed under the lock");
    check(auth_attempt_finish(root, "alice", 1, (time_t)last, 0, &attempt) == 0,
          "attempt policy: record the first failure");
    check(state_is(state, "slopuser-attempts 1\nalice 1 1000000\n"),
          "attempt policy: state file has the header and record");
    check(stat(state, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
              (st.st_mode & (mode_t)07777) == 0600,
          "attempt policy: state file is a regular mode-0600 file");
    check(stat(lock, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
              (st.st_mode & (mode_t)07777) == 0600,
          "attempt policy: lock file is a regular mode-0600 file");

    check(auth_attempt_begin(root, "alice", 1, (time_t)last + 1, &attempt) == 0 &&
              auth_attempt_finish(root, "alice", 1, (time_t)last + 1, 1,
                                  &attempt) == 0,
          "attempt policy: successful authentication resets the account");
    check(state_is(state, "slopuser-attempts 1\n"),
          "attempt policy: reset removes the account record");
    check(auth_attempt_begin(root, "alice", 1, (time_t)last + 2, &attempt) == 0,
          "attempt policy: a reset account can begin again");
    auth_attempt_abort(&attempt);
    check(state_is(state, "slopuser-attempts 1\nalice 1 1000002\n"),
          "attempt policy: an interrupted verification stays charged");

    (void)unlink(state);
    if (attempt_fail_n(root, "alice", (time_t)last, 5) != 0)
        check(0, "attempt policy: record five failures");
    check(state_is(state, "slopuser-attempts 1\nalice 5 1000000\n"),
          "attempt policy: five failures are stored");
    count = 5;
    last = 1000000;
    for (i = 0; i < sizeof cooldowns / sizeof cooldowns[0]; i++) {
        (void)snprintf(label, sizeof label,
                       "attempt policy: failure %lu blocks for %lu s",
                       count, cooldowns[i]);
        check(auth_attempt_begin(root, "alice", 1,
                                 (time_t)(last + cooldowns[i] - 1),
                                 &attempt) == 1, label);
        (void)snprintf(label, sizeof label,
                       "attempt policy: failure %lu allows after %lu s",
                       count, cooldowns[i]);
        check(auth_attempt_begin(root, "alice", 1,
                                 (time_t)(last + cooldowns[i]),
                                 &attempt) == 0, label);
        last += cooldowns[i];
        count++;
        if (auth_attempt_finish(root, "alice", 1, (time_t)last, 0,
                                &attempt) != 0)
            check(0, "attempt policy: record the next failure");
        (void)snprintf(expected_state, sizeof expected_state,
                       "slopuser-attempts 1\nalice %lu %llu\n", count, last);
        check(state_is(state, expected_state),
              "attempt policy: failure count and timestamp advance");
    }

    (void)snprintf(label, sizeof label,
                   "attempt policy: a cooldown refusal does not count");
    check(auth_attempt_begin(root, "alice", 1, (time_t)(last + 10),
                             &attempt) == 1 &&
              state_is(state, expected_state), label);
    check(auth_attempt_begin(root, "alice", 1,
                             (time_t)(last + AUTH_ATTEMPTS_COOLDOWN_MAX),
                             &attempt) == 0 &&
              auth_attempt_finish(root, "alice", 1,
                                  (time_t)(last + AUTH_ATTEMPTS_COOLDOWN_MAX),
                                  1, &attempt) == 0 &&
              state_is(state, "slopuser-attempts 1\n"),
          "attempt policy: success after a cooldown clears the record");

    last = 2000000;
    (void)unlink(state);
    if (attempt_fail_n(root, "alice", (time_t)last, 5) != 0)
        check(0, "attempt policy: five failures before the 15-minute case");
    check(auth_attempt_begin(root, "alice", 1, (time_t)(last + 899),
                             &attempt) == 0 &&
              auth_attempt_finish(root, "alice", 1, (time_t)(last + 899), 0,
                                  &attempt) == 0 &&
              state_is(state, "slopuser-attempts 1\nalice 6 2000899\n"),
          "attempt policy: 899 s without a failure keeps the count");

    (void)unlink(state);
    if (attempt_fail_n(root, "alice", (time_t)last, 5) != 0)
        check(0, "attempt policy: five failures before the expiry case");
    check(auth_attempt_begin(root, "alice", 1, (time_t)(last + 900),
                             &attempt) == 0 &&
              auth_attempt_finish(root, "alice", 1, (time_t)(last + 900), 0,
                                  &attempt) == 0 &&
              state_is(state, "slopuser-attempts 1\nalice 1 2000900\n"),
          "attempt policy: 15 minutes without a failure resets the count");

    check(write_fixture(state, "slopuser-attempts 1\nalice 5 999999999999\n",
                        0600) == 0 &&
              auth_attempt_begin(root, "alice", 1, (time_t)last + 5000,
                                 &attempt) == 0 &&
              auth_attempt_finish(root, "alice", 1, (time_t)last + 5000, 1,
                                  &attempt) == 0 &&
              state_is(state, "slopuser-attempts 1\n"),
          "attempt policy: a future timestamp cannot cause a permanent lockout");

    for (i = 0; i < sizeof malformed / sizeof malformed[0]; i++) {
        int result;

        (void)snprintf(label, sizeof label,
                       "attempt policy: malformed state %lu is refused", i);
        if (write_fixture(state, malformed[i], 0600) != 0) {
            check(0, label);
            continue;
        }
        errno = 0;
        result = auth_attempt_begin(root, "alice", 1, (time_t)last, &attempt);
        check(result == -1 && errno == EINVAL, label);
    }

    check(write_fixture(state, "slopuser-attempts 1\n", 0644) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, EPERM,
                                   "attempt policy: a mode-0644 state file is refused") == -1,
          "attempt policy: a mode-0644 state file is refused");
    check(write_fixture(state, "slopuser-attempts 1\n", 0600) == 0 &&
              chmod(state, 0660) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, EPERM,
                                   "attempt policy: a group-writable state file is refused") == -1,
          "attempt policy: a group-writable state file is refused");

    (void)unlink(state);
    check(write_fixture(target, "slopuser-attempts 1\n", 0600) == 0 &&
              symlink("target", state) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, ELOOP,
                                   "attempt policy: a symlinked state file is refused") == -1,
          "attempt policy: a symlinked state file is refused");
    (void)unlink(state);
    (void)unlink(target);

    check(write_fixture(state, "slopuser-attempts 1\n", 0600) == 0 &&
              link(state, hard) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, EPERM,
                                   "attempt policy: a hard-linked state file is refused") == -1,
          "attempt policy: a hard-linked state file is refused");
    (void)unlink(hard);

    memcpy(huge, "slopuser-attempts 1\n", sizeof "slopuser-attempts 1\n" - 1);
    memset(huge + sizeof "slopuser-attempts 1\n" - 1, 'a',
           sizeof huge - sizeof "slopuser-attempts 1\n");
    huge[sizeof huge - 1] = '\0';
    check(write_fixture(state, huge, 0600) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, E2BIG,
                                   "attempt policy: an oversized state file is refused") == -1,
          "attempt policy: an oversized state file is refused");

    (void)unlink(state);
    check(write_fixture(target, "slopuser-attempts 1\n", 0600) == 0 &&
              unlink(lock) == 0 && symlink("target", lock) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, ELOOP,
                                   "attempt policy: a symlinked lock file is refused") == -1,
          "attempt policy: a symlinked lock file is refused");
    (void)unlink(lock);
    (void)unlink(target);

    check(chmod(root, 0777) == 0 &&
              attempt_begin_result(root, "alice", (time_t)last, -1, EPERM,
                                   "attempt policy: an unsafe state directory is refused") == -1,
          "attempt policy: an unsafe state directory is refused");
    (void)chmod(root, 0700);

    {
        int started[2];
        int result_pipe[2];
        pid_t child;
        int status;
        int child_result = -1;
        struct pollfd wait_for_result;
        char started_byte = 0;

        (void)unlink(state);
        (void)unlink(lock);
        if (write_fixture(state, "slopuser-attempts 1\nalice 4 1000000\n",
                          0600) != 0 ||
            auth_attempt_begin(root, "alice", 1, 1000010, &attempt) != 0) {
            check(0, "attempt policy: prepare the parallel verification");
        } else if (pipe2(started, O_CLOEXEC) != 0 ||
                   pipe2(result_pipe, O_CLOEXEC) != 0) {
            auth_attempt_abort(&attempt);
            check(0, "attempt policy: create the parallel pipes");
        } else {
            child = fork();
            if (child == 0) {
                struct auth_attempt second;
                int result;
                char signal_byte = 's';

                (void)close(started[0]);
                (void)close(result_pipe[0]);
                if (write(started[1], &signal_byte, 1) != 1)
                    _exit(2);
                result = auth_attempt_begin(root, "alice", 1, 1000010, &second);
                if (result == 0)
                    auth_attempt_abort(&second);
                if (write(result_pipe[1], &result, sizeof result) !=
                    (ssize_t)sizeof result)
                    _exit(3);
                _exit(0);
            }
            if (child < 0) {
                auth_attempt_abort(&attempt);
                check(0, "attempt policy: fork the parallel verification");
            } else {
                (void)close(started[1]);
                (void)close(result_pipe[1]);
                wait_for_result.fd = result_pipe[0];
                wait_for_result.events = POLLIN;
                wait_for_result.revents = 0;
                check(read(started[0], &started_byte, 1) == 1 &&
                          started_byte == 's',
                      "attempt policy: the parallel verification started");
                check(poll(&wait_for_result, 1, 200) == 0,
                      "attempt policy: a second verification waits for the pending lock");
                check(auth_attempt_finish(root, "alice", 1, 1000010, 0,
                                          &attempt) == 0,
                      "attempt policy: the first verification records failure 5");
                check(read(result_pipe[0], &child_result, sizeof child_result) ==
                              (ssize_t)sizeof child_result &&
                          child_result == 1,
                      "attempt policy: the waiting verification sees the shared cooldown");
                check(waitpid(child, &status, 0) == child &&
                          WIFEXITED(status) && WEXITSTATUS(status) == 0,
                      "attempt policy: the parallel verification exits cleanly");
                check(state_is(state,
                               "slopuser-attempts 1\nalice 5 1000010\n"),
                      "attempt policy: parallel attempts record only one budgeted failure");
                (void)close(started[0]);
                (void)close(result_pipe[0]);
            }
        }
    }

    (void)unlink(state);
    (void)unlink(lock);
    (void)unlink(target);
    (void)unlink(hard);
    (void)rmdir(root);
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

/* Read `length` bytes as a login-verify request, written `step` bytes at a time by a
 * child. -1 refused and wiped, 0 accepted, -2 refused with something left behind. */
static int request_result(const char *bytes, size_t length, size_t step,
                          char request[static LOGIN_REQUEST_SIZE], size_t *password)
{
    int ends[2];
    int result;
    int status;
    size_t i;
    pid_t child;

    if (pipe2(ends, O_CLOEXEC) != 0)
        return -3;
    child = fork();
    if (child == 0) {
        /* The reader may stop early. */
        (void)close(ends[0]);
        for (i = 0; i < length; i += step) {
            size_t part = length - i < step ? length - i : step;

            if (write(ends[1], bytes + i, part) != (ssize_t)part)
                _exit(1);
        }
        _exit(0);
    }
    (void)close(ends[1]);
    memset(request, 'z', LOGIN_REQUEST_SIZE);
    result = child < 0 ? -3 : login_read_request(ends[0], request, password);
    (void)close(ends[0]);
    if (child > 0 && waitpid(child, &status, 0) != child)
        return -3;
    for (i = 0; result == -1 && i < LOGIN_REQUEST_SIZE; i++) {
        if (request[i] != '\0')
            result = -2;
    }
    return result;
}

static void test_login_request(void)
{
    static const struct {
        const char *bytes;
        size_t length;
        const char *what;
    } refused[] = {
        {"", 0, "nothing"},
        {"\0", 1, "a single terminator"},
        {"alice", 5, "a name without a terminator"},
        {"alice\0", 6, "a name without a password"},
        {"alice\0secret", 12, "an unterminated password"},
        {"alice\0secret\0x", 14, "a byte after the password"},
        {"alice\0secret\0\0", 14, "a second terminator after the password"},
        {"alice\0secret\0bob\0", 17, "a third string"},
        {"alice\nsecret\n", 13, "lines instead of strings"},
    };
    char request[LOGIN_REQUEST_SIZE];
    char bytes[2 * LOGIN_REQUEST_SIZE];
    size_t password = 0;
    size_t i;

    for (i = 0; i < sizeof refused / sizeof refused[0]; i++) {
        char what[96];

        (void)snprintf(what, sizeof what, "login request: refuse and wipe %s",
                       refused[i].what);
        check(request_result(refused[i].bytes, refused[i].length, 64, request,
                             &password) == -1, what);
    }
    check(request_result("alice\0secret\0", 13, 64, request, &password) == 0 &&
              strcmp(request, "alice") == 0 && strcmp(request + password, "secret") == 0,
          "login request: name and password");
    check(request_result("alice\0secret\0", 13, 1, request, &password) == 0 &&
              strcmp(request, "alice") == 0 && strcmp(request + password, "secret") == 0,
          "login request: one byte at a time");
    check(request_result("\0\0", 2, 64, request, &password) == 0 &&
              request[0] == '\0' && request[password] == '\0',
          "login request: empty strings are for login_verify to refuse");

    memset(bytes, 'a', sizeof bytes);
    bytes[AUTH_NAME_MAX] = '\0';
    bytes[AUTH_NAME_MAX + 1 + AUTH_PASSWORD_MAX] = '\0';
    check(request_result(bytes, LOGIN_REQUEST_SIZE - 1, 64, request, &password) == 0 &&
              strlen(request) == AUTH_NAME_MAX &&
              strlen(request + password) == AUTH_PASSWORD_MAX &&
              password + AUTH_PASSWORD_MAX + 1 <= sizeof request,
          "login request: the longest name and password");
    check(request_result(bytes, LOGIN_REQUEST_SIZE, 64, request, &password) == -1,
          "login request: refuse and wipe one byte more than the longest");
    memset(bytes, 'a', sizeof bytes);
    bytes[AUTH_NAME_MAX + 1] = '\0';
    bytes[AUTH_NAME_MAX + 3] = '\0';
    check(request_result(bytes, AUTH_NAME_MAX + 4, 64, request, &password) == -1,
          "login request: refuse and wipe a name one byte too long");
    memset(bytes, 'a', sizeof bytes);
    bytes[1] = '\0';
    bytes[1 + AUTH_PASSWORD_MAX + 2] = '\0';
    check(request_result(bytes, 1 + AUTH_PASSWORD_MAX + 3, 64, request, &password) == -1,
          "login request: refuse and wipe a password one byte too long");
    memset(bytes, 'a', sizeof bytes);
    check(request_result(bytes, sizeof bytes, sizeof bytes, request, &password) == -1,
          "login request: refuse and wipe an endless name");
    memset(request, 'z', sizeof request);
    check(login_read_request(-1, request, &password) == -1 && request[0] == '\0' &&
              request[sizeof request - 1] == '\0',
          "login request: refuse and wipe when reading fails");
}

/* The rule for an account name, for every byte as the first and as a later one. */
static void test_valid_name(void)
{
    char name[AUTH_NAME_MAX + 2];
    int wrong_first = 0;
    int wrong_later = 0;
    int c;

    for (c = 1; c < 256; c++) {
        int alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        char one[2] = {(char)c, '\0'};
        char two[3] = {'a', (char)c, '\0'};

        if (auth_valid_name(one) != (alnum || c == '_'))
            wrong_first++;
        if (auth_valid_name(two) != (alnum || c == '_' || c == '.' || c == '-'))
            wrong_later++;
    }
    check(wrong_first == 0, "account name: the allowed first characters");
    check(wrong_later == 0, "account name: the allowed later characters");
    check(!auth_valid_name(NULL) && !auth_valid_name(""), "account name: refuse NULL and empty");
    check(!auth_valid_name("..") && !auth_valid_name("a/b") && !auth_valid_name("a "),
          "account name: refuse .., a slash and a space at the end");
    check(auth_valid_name("a..") && auth_valid_name("0") && auth_valid_name("_-"),
          "account name: accept dots and hyphens at the end, a digit and an underscore first");
    memset(name, 'a', sizeof name);
    name[AUTH_NAME_MAX] = '\0';
    check(auth_valid_name(name), "account name: accept the longest");
    name[AUTH_NAME_MAX] = 'a';
    name[AUTH_NAME_MAX + 1] = '\0';
    check(!auth_valid_name(name), "account name: refuse one byte more");
    check(auth_valid_name_bytes("ab:c", 2) && !auth_valid_name_bytes("ab:c", 3) &&
              !auth_valid_name_bytes("ab\0c", 4) && !auth_valid_name_bytes("ab", 0),
          "account name: only the given bytes count");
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
    test_valid_name();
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
    test_login_request();
    test_attempt_policy();
    if (failures != 0) {
        (void)fprintf(stderr, "slopuser-auth-test: FAIL (%d of %d checks)\n",
                      failures, checks);
        return 1;
    }
    (void)printf("slopuser-auth-test: PASS (%d checks)\n", checks);
    return 0;
}
