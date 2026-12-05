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
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "auth.h"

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
    written = write(fds[1], "alice\r\n", 7);
    if (written != 7) {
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
          strcmp(line, "alice") == 0, "line reader strips CR and LF");
    (void)close(fds[0]);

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

/* A pipe whose read end returns `text` and then end of file, or -1. */
static int feed(const char *text)
{
    int fds[2];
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
    return fds[0];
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

/*
 * D-NEW-D1: the documented output buffers hold nothing of a password or hash after a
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
    char line[16];
    char hash[AUTH_HASH_MAX];
    char small[24];
    size_t i;
    int fd;

    memset(line, 'X', sizeof line);
    fd = feed("0123456789abcdefghij\n");
    check(fd >= 0 && auth_read_line(fd, "", line, sizeof line) == -1 &&
          errno == E2BIG && all_zero(line, sizeof line),
          "an over-long line is wiped from the output buffer");
    if (fd >= 0)
        (void)close(fd);

    memset(line, 'X', sizeof line);
    fd = feed("");
    check(fd >= 0 && auth_read_line(fd, "", line, sizeof line) == -1 &&
          errno == 0 && all_zero(line, sizeof line),
          "end of input leaves a zeroed output buffer");
    if (fd >= 0)
        (void)close(fd);

    memset(small, 'X', sizeof small);
    check(auth_hash_password("secret", small, sizeof small) == -1 && errno == E2BIG &&
          all_zero(small, sizeof small),
          "a hash that does not fit is wiped, not left truncated");

    fd = feed("correct horse\ncorrect horse\n");
    memset(hash, 'X', sizeof hash);
    check(fd >= 0 && auth_read_new_password(fd, hash, sizeof hash) == AUTH_NEW_OK &&
          auth_verify_password("correct horse", hash) == 1,
          "a confirmed new password is hashed");
    if (fd >= 0)
        (void)close(fd);

    for (i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char label[96];

        fd = feed(cases[i].input);
        memset(hash, 'X', sizeof hash);
        (void)snprintf(label, sizeof label, "%s is refused and the hash buffer wiped",
                       cases[i].what);
        check(fd >= 0 &&
              auth_read_new_password(fd, hash, sizeof hash) == cases[i].expected &&
              all_zero(hash, sizeof hash), label);
        if (fd >= 0)
            (void)close(fd);
    }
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
    test_roundtrip();
    test_line_reader();
    test_wipes();
    if (failures != 0) {
        (void)fprintf(stderr, "slopuser-auth-test: FAIL (%d of %d checks)\n",
                      failures, checks);
        return 1;
    }
    (void)printf("slopuser-auth-test: PASS (%d checks)\n", checks);
    return 0;
}
