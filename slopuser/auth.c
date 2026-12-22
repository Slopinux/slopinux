/*
 * Shared authentication code for getty, login and passwd (Stage 6 #5b).
 *
 * The password hash format, PBKDF2 parameters and lock convention are recorded in
 * D-045. This file keeps parsing strict and comparisons constant-time; failure
 * journaling writes the same framed record slopinit uses (sloplog/protocol.h).
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <shadow.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "aging.h"
#include "auth.h"
#include "slopcrypto.h"

#define PBKDF2_PREFIX "$pbkdf2-sha256$"
#define PBKDF2_ITERATIONS 600000UL
#define PBKDF2_MAX_ITERATIONS 10000000UL
#define AUTH_FILE_MAX (1024UL * 1024UL)
#define JOURNAL_SOCKET "/run/slop/log.sock"

static const unsigned char dummy_salt[SLOP_PBKDF2_SALT_SIZE] = {
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
    0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f
};

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

static int hex_decode_exact(const char *text, size_t length, unsigned char *out,
                            size_t out_length)
{
    size_t i;

    if (length != out_length * 2)
        return -1;
    for (i = 0; i < out_length; i++) {
        int high = hex_value(text[2 * i]);
        int low = hex_value(text[2 * i + 1]);

        if (high < 0 || low < 0)
            return -1;
        out[i] = (unsigned char)((high << 4) | low);
    }
    return 0;
}

static void hex_encode(const unsigned char *input, size_t length, char *out)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < length; i++) {
        out[2 * i] = digits[input[i] >> 4];
        out[2 * i + 1] = digits[input[i] & 15];
    }
    out[2 * length] = '\0';
}

int auth_locked(const char *hash)
{
    return hash == NULL || hash[0] == '\0' || hash[0] == '!' || hash[0] == '*';
}

const char *auth_aging_at(const struct spwd *sp, long today, int *change)
{
    *change = 0;
    if (sp == NULL)
        return "missing shadow entry";
    if (today < 0)
        return "cannot read the clock";
    if (sp->sp_expire > 0 && today >= sp->sp_expire)
        return "account expired";
    if (sp->sp_lstchg == 0) {
        *change = 1;
    } else if (sp->sp_lstchg > 0 && today >= sp->sp_lstchg && sp->sp_max >= 0) {
        long age = today - sp->sp_lstchg;

        if (age >= sp->sp_max) {
            if (sp->sp_inact >= 0 && age - sp->sp_max >= sp->sp_inact)
                return "password inactive";
            /* With max=0, allow re-login on the day of a successful
             * change instead of requiring an endless series of changes. */
            *change = age != 0;
        }
    }
    return NULL;
}

const char *auth_aging(const struct spwd *sp, int *change)
{
    time_t now = aging_time();

    return auth_aging_at(sp, now < 0 ? -1 : (long)(now / 86400), change);
}

const char *auth_account_disabled(const struct spwd *sp)
{
    int change;

    return auth_aging(sp, &change);
}

static int parse_iterations(const char *text, size_t length, unsigned long *value)
{
    unsigned long result = 0;
    size_t i;

    if (length == 0 || length > 10)
        return -1;
    for (i = 0; i < length; i++) {
        unsigned long digit;

        if (text[i] < '0' || text[i] > '9')
            return -1;
        digit = (unsigned long)(text[i] - '0');
        if (result > (PBKDF2_MAX_ITERATIONS - digit) / 10)
            return -1;
        result = result * 10 + digit;
    }
    if (result == 0 || result > PBKDF2_MAX_ITERATIONS)
        return -1;
    *value = result;
    return 0;
}

int auth_verify_password(const char *password, const char *hash)
{
    const char *iterations;
    const char *iterations_end;
    const char *salt;
    const char *salt_end;
    const char *digest;
    unsigned long count;
    unsigned char salt_bytes[SLOP_PBKDF2_SALT_SIZE];
    unsigned char expected[SLOP_SHA256_DIGEST_SIZE];
    unsigned char derived[SLOP_SHA256_DIGEST_SIZE];
    int result = -1;

    if (password == NULL || hash == NULL)
        return -1;
    if (strncmp(hash, PBKDF2_PREFIX, sizeof PBKDF2_PREFIX - 1) != 0)
        return -1;
    iterations = hash + sizeof PBKDF2_PREFIX - 1;
    iterations_end = strchr(iterations, '$');
    if (iterations_end == NULL)
        return -1;
    if (parse_iterations(iterations, (size_t)(iterations_end - iterations),
                         &count) != 0)
        return -1;
    salt = iterations_end + 1;
    salt_end = strchr(salt, '$');
    if (salt_end == NULL)
        return -1;
    digest = salt_end + 1;
    if (strchr(digest, '$') != NULL)
        return -1;
    /* From here on the buffers may hold key material: one exit wipes them (D-082). */
    if (hex_decode_exact(salt, (size_t)(salt_end - salt), salt_bytes,
                         sizeof salt_bytes) != 0)
        goto done;
    if (hex_decode_exact(digest, strlen(digest), expected, sizeof expected) != 0)
        goto done;
    if (slop_pbkdf2_sha256((const unsigned char *)password, strlen(password),
                           salt_bytes, sizeof salt_bytes, count, derived,
                           sizeof derived) != 0)
        goto done;
    result = slop_constant_time_equal(expected, derived, sizeof expected);
done:
    slop_wipe(derived, sizeof derived);
    slop_wipe(expected, sizeof expected);
    slop_wipe(salt_bytes, sizeof salt_bytes);
    return result;
}

void auth_waste_time(const char *password)
{
    unsigned char derived[SLOP_SHA256_DIGEST_SIZE];

    if (password == NULL)
        password = "";
    (void)slop_pbkdf2_sha256((const unsigned char *)password, strlen(password),
                             dummy_salt, sizeof dummy_salt, PBKDF2_ITERATIONS,
                             derived, sizeof derived);
    slop_wipe(derived, sizeof derived);
}

int auth_hash_password(const char *password, char *out, size_t size)
{
    unsigned char salt[SLOP_PBKDF2_SALT_SIZE];
    unsigned char derived[SLOP_SHA256_DIGEST_SIZE];
    char salt_hex[SLOP_PBKDF2_SALT_SIZE * 2 + 1];
    char hash_hex[SLOP_SHA256_DIGEST_SIZE * 2 + 1];
    int length;
    int result = -1;
    int saved = 0;

    if (password == NULL || out == NULL || size == 0) {
        errno = EINVAL;
        return -1;
    }
    if (slop_getrandom(salt, sizeof salt) != 0) {
        saved = errno;
        goto done;
    }
    if (slop_pbkdf2_sha256((const unsigned char *)password, strlen(password), salt,
                           sizeof salt, PBKDF2_ITERATIONS, derived,
                           sizeof derived) != 0) {
        saved = errno;
        goto done;
    }
    hex_encode(salt, sizeof salt, salt_hex);
    hex_encode(derived, sizeof derived, hash_hex);
    length = snprintf(out, size, "%s%lu$%s$%s", PBKDF2_PREFIX,
                      PBKDF2_ITERATIONS, salt_hex, hash_hex);
    if (length < 0 || (size_t)length >= size) {
        saved = E2BIG;
        goto done;
    }
    result = 0;
done:
    slop_wipe(hash_hex, sizeof hash_hex);
    slop_wipe(salt_hex, sizeof salt_hex);
    slop_wipe(derived, sizeof derived);
    slop_wipe(salt, sizeof salt);
    if (result != 0) {
        /* A truncated hash is still key material. */
        slop_wipe(out, size);
        errno = saved;
    }
    return result;
}

static int write_all(int fd, const void *data, size_t length)
{
    const char *bytes = data;
    size_t done = 0;

    while (done < length) {
        ssize_t written = write(fd, bytes + done, length - done);

        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            return -1;
        done += (size_t)written;
    }
    return 0;
}

int auth_read_line(int fd, const char *prompt, char *out, size_t size)
{
    /* The tools read one stream sequentially. Never block looking ahead
     * after bare CR; consume an optional LF on the next call instead. */
    static int cr_fd = -1;
    static struct stat cr_source;
    struct stat source;
    int after_cr = 0;
    size_t used = 0;
    int overflow = 0;
    int result = -1;
    int saved = 0;
    char c = 0;

    if (out == NULL || size == 0) {
        errno = EINVAL;
        return -1;
    }
    if (prompt != NULL && write_all(2, prompt, strlen(prompt)) != 0) {
        saved = errno;
        goto done;
    }
    if (cr_fd == fd && fstat(fd, &source) == 0)
        after_cr = source.st_dev == cr_source.st_dev && source.st_ino == cr_source.st_ino;
    cr_fd = -1;
    for (;;) {
        ssize_t got = read(fd, &c, 1);

        if (got < 0) {
            if (errno == EINTR)
                continue;
            saved = errno;
            goto done;
        }
        if (got == 0) {
            if (used == 0 && !overflow) {
                saved = 0;
                goto done;
            }
            break;
        }
        if (after_cr) {
            after_cr = 0;
            if (c == '\n')
                continue;
        }
        if (c == '\r') {
            if (fstat(fd, &cr_source) == 0)
                cr_fd = fd;
            break;
        }
        if (c == '\n')
            break;
        if (used + 1 >= size) {
            overflow = 1;
            continue;
        }
        out[used++] = c;
    }
    out[used] = '\0';
    if (overflow)
        saved = E2BIG;
    else
        result = 0;
done:
    /* The line may be a password: a failed read leaves nothing of it behind, and the
     * one-byte read buffer is cleared on every path (D-082). */
    slop_wipe(&c, sizeof c);
    if (result != 0) {
        slop_wipe(out, size);
        errno = saved;
    }
    return result;
}

int auth_read_password(int fd, const char *prompt, char *out, size_t size)
{
    struct termios old;
    int hidden = 0;
    int result;

    if (isatty(fd) && tcgetattr(fd, &old) == 0) {
        struct termios quiet = old;

        quiet.c_lflag &= ~(tcflag_t)ECHO;
        if (tcsetattr(fd, TCSANOW, &quiet) == 0)
            hidden = 1;
    }
    result = auth_read_line(fd, prompt, out, size);
    if (hidden) {
        (void)tcsetattr(fd, TCSANOW, &old);
        (void)write_all(2, "\n", 1);
    }
    return result;
}

int auth_read_new_password(int fd, char *hash, size_t size)
{
    char first[AUTH_PASSWORD_MAX + 1];
    char second[AUTH_PASSWORD_MAX + 1];
    int result;

    if (hash == NULL || size == 0) {
        errno = EINVAL;
        return AUTH_NEW_UNREADABLE;
    }
    if (auth_read_password(fd, "New password: ", first, sizeof first) != 0 ||
        auth_read_password(fd, "Retype new password: ", second, sizeof second)
            != 0)
        result = AUTH_NEW_UNREADABLE;
    else if (first[0] == '\0')
        result = AUTH_NEW_EMPTY;
    else if (strcmp(first, second) != 0)
        result = AUTH_NEW_MISMATCH;
    else if (auth_hash_password(first, hash, size) != 0)
        result = AUTH_NEW_UNHASHED;
    else
        result = AUTH_NEW_OK;
    {
        int saved = errno;

        /* Both plaintext copies end here, on every path (D-082). */
        slop_wipe(first, sizeof first);
        slop_wipe(second, sizeof second);
        if (result != AUTH_NEW_OK)
            slop_wipe(hash, size);
        errno = saved;
    }
    return result;
}

int auth_journal_failure(const char *user, const char *reason)
{
    struct sockaddr_un addr;
    struct timespec now;
    struct pollfd pfd;
    char record[512];
    char message[256];
    socklen_t length;
    unsigned long payload;
    unsigned long long stamp = 0;
    size_t total;
    size_t sent = 0;
    int attempts = 0;
    int fd;

    if (user == NULL || reason == NULL)
        return -1;
    if (snprintf(message, sizeof message, "login: %s for '%s'\n", reason, user)
        < 0)
        return -1;
    payload = (unsigned long)strlen(message);
    if (clock_gettime(CLOCK_REALTIME, &now) == 0)
        stamp = (unsigned long long)now.tv_sec * 1000000000ULL +
                (unsigned long long)now.tv_nsec;
    if (snprintf(record, sizeof record, "RECORD %llu %d login err %lu\n",
                 stamp, (int)getpid(), payload) < 0)
        return -1;
    total = strlen(record) + payload;
    if (total > sizeof record)
        return -1;
    memcpy(record + strlen(record), message, payload);

    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(JOURNAL_SOCKET) >= sizeof addr.sun_path) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(addr.sun_path, JOURNAL_SOCKET, strlen(JOURNAL_SOCKET) + 1);
    length = (socklen_t)(offsetof(struct sockaddr_un, sun_path) +
                         strlen(JOURNAL_SOCKET) + 1);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;
    if (connect(fd, (struct sockaddr *)&addr, length) != 0) {
        if (errno == EINPROGRESS) {
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            if (poll(&pfd, 1, 100) <= 0) {
                (void)close(fd);
                return -1;
            }
        } else {
            (void)close(fd);
            return -1;
        }
    }
    pfd.fd = fd;
    pfd.events = POLLOUT;
    pfd.revents = 0;
    while (sent < total) {
        ssize_t written = send(fd, record + sent, total - sent, MSG_NOSIGNAL);

        if (written > 0) {
            sent += (size_t)written;
            continue;
        }
        if (written < 0 && errno == EINTR)
            continue;
        if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
            attempts++ < 2) {
            pfd.revents = 0;
            if (poll(&pfd, 1, 100) > 0)
                continue;
        }
        (void)close(fd);
        return -1;
    }
    (void)close(fd);
    return 0;
}

int auth_file_is_safe(const char *path, int allow_nonroot_owner)
{
    struct stat st;
    int fd;
    int result = -1;

    fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0)
        goto done;
    if (!S_ISREG(st.st_mode)) {
        errno = EINVAL;
        goto done;
    }
    if (st.st_nlink != 1) {
        errno = EPERM;
        goto done;
    }
    if (!allow_nonroot_owner && st.st_uid != 0) {
        errno = EPERM;
        goto done;
    }
    if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        errno = EPERM;
        goto done;
    }
    if (st.st_size < 0 || (unsigned long long)st.st_size > AUTH_FILE_MAX) {
        errno = E2BIG;
        goto done;
    }
    result = 0;
done:
    {
        int saved = errno;

        if (close(fd) != 0 && result == 0) {
            result = -1;
            saved = errno;
        }
        errno = saved;
    }
    return result;
}

int auth_dir_is_safe(const char *path, int allow_nonroot_owner)
{
    struct stat st;

    if (lstat(path, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    if (!allow_nonroot_owner && st.st_uid != 0) {
        errno = EPERM;
        return -1;
    }
    if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        errno = EPERM;
        return -1;
    }
    return 0;
}

#ifdef SLOPPASSWD_TEST
static int fail_drop_stage;

void auth_test_fail_drop(int stage)
{
    fail_drop_stage = stage;
}
#endif

int auth_drop_privileges(uid_t uid, gid_t gid)
{
#ifdef SLOPPASSWD_TEST
    int simulated = geteuid() != 0;

    if (fail_drop_stage == 1) {
        errno = EPERM;
        return -1;
    }
    if (simulated) {
        if (fail_drop_stage != 0) {
            errno = EPERM;
            return -1;
        }
        return 0;
    }
#endif
    if (setgroups(0, NULL) != 0)
        return -1;
#ifdef SLOPPASSWD_TEST
    if (fail_drop_stage == 2) {
        errno = EPERM;
        return -1;
    }
#endif
    if (setgid(gid) != 0)
        return -1;
#ifdef SLOPPASSWD_TEST
    if (fail_drop_stage == 3) {
        errno = EPERM;
        return -1;
    }
#endif
    if (setuid(uid) != 0)
        return -1;
    return auth_check_privileges(uid, gid);
}

int auth_check_privileges(uid_t uid, gid_t gid)
{
#ifdef SLOPPASSWD_TEST
    if (geteuid() != 0)
        return 0;
#endif
    if (getuid() != uid || geteuid() != uid)
        return -1;
    if (getgid() != gid || getegid() != gid)
        return -1;
    if (getgroups(0, NULL) != 0)
        return -1;
    return 0;
}

const char *auth_tty_label(char *buffer, size_t size)
{
    char path[128];
    ssize_t length;
    const char *name;
    const char *slash;

    if (buffer == NULL || size == 0)
        return "console";
    length = readlink("/proc/self/fd/0", path, sizeof path - 1);
    if (length <= 0) {
        snprintf(buffer, size, "console");
        return buffer;
    }
    path[length] = '\0';
    slash = strrchr(path, '/');
    name = slash == NULL ? path : slash + 1;
    if (*name == '\0')
        name = "console";
    (void)snprintf(buffer, size, "%s", name);
    return buffer;
}

int auth_login_path(const char *home, uid_t uid, char *out, size_t size)
{
    char directory[4096];
    struct stat st;
    size_t length = 0;
    size_t i;
    int usable;
    int written;

    usable = home != NULL && home[0] == '/';
    if (usable) {
        length = strlen(home);
        for (i = 0; i < length; i++) {
            unsigned char c = (unsigned char)home[i];

            if (c == ':' || c < 0x20 || c == 0x7f)
                usable = 0;
        }
        while (length > 0 && home[length - 1] == '/')
            length--;
        /* The root directory is nobody's home for PATH purposes. */
        if (length == 0 || length >= sizeof directory)
            usable = 0;
    }
    if (usable) {
        /* Only a real directory (not followed) that the account owns; without
         * the trailing slashes, which would make the stat follow a link. */
        memcpy(directory, home, length);
        directory[length] = '\0';
        if (fstatat(AT_FDCWD, directory, &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISDIR(st.st_mode) || st.st_uid != uid)
            usable = 0;
    }
    if (usable)
        written = snprintf(out, size, "%.*s/.local/bin:%s:/bin", (int)length, home,
                           AUTH_SYSTEM_BIN);
    else
        written = snprintf(out, size, "%s:/bin", AUTH_SYSTEM_BIN);
    if (written < 0 || (size_t)written >= size) {
        if (size > 0)
            out[0] = '\0';
        errno = E2BIG;
        return -1;
    }
    return 0;
}
