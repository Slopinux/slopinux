/* Host test of the request reader of login-verify (D-239), which reads it from a pipe. */

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "login-request.h"

static int failures;
static int checks;

static void check(int condition, const char *what)
{
    checks++;
    if (condition) {
        (void)printf("login-verify-test: PASS: %s\n", what);
    } else {
        failures++;
        (void)printf("login-verify-test: FAIL: %s\n", what);
    }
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

int main(void)
{
    test_login_request();
    if (failures != 0) {
        (void)fprintf(stderr, "login-verify-test: FAIL (%d of %d checks)\n", failures, checks);
        return 1;
    }
    (void)printf("login-verify-test: PASS (%d checks)\n", checks);
    return 0;
}
