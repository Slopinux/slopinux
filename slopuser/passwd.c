/*
 * passwd: the only setuid-root binary in a Slopinux image (D-045, D-048).
 *
 * The real uid chooses the account: an unprivileged caller may change only their own
 * password and must first authenticate with the old one; root may change any account
 * without the old password. The shadow file is checked before it is trusted (not a
 * symlink, regular, one hard link, owner root, not writable by group or other), edited
 * under the slopuser lock and replaced atomically with fsync. No external command is
 * ever run, and privileges are dropped before the program exits.
 *
 * The test build (SLOPPASSWD_TEST) accepts --root DIR on a scratch database and can
 * simulate the real/effective IDs. It is never installed in an image.
 */

#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <shadow.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "auth.h"
#include "db.h"
#ifdef SLOPPASSWD_TEST
#include "userdb.h"
#endif

static const char *program = "passwd";

#ifdef SLOPPASSWD_TEST
static const char *root = "/etc";
static uid_t test_uid;
static uid_t test_euid;
static int have_test_uid;
static int have_test_euid;
static int fail_drop;

static uid_t real_uid(void)
{
    return have_test_uid ? test_uid : getuid();
}

static uid_t effective_uid(void)
{
    return have_test_euid ? test_euid : geteuid();
}

static int allow_owner(void)
{
    return 1;
}
#else
#define root "/etc"

static uid_t real_uid(void)
{
    return getuid();
}

static uid_t effective_uid(void)
{
    return geteuid();
}

static int allow_owner(void)
{
    return 0;
}
#endif

/*
 * A setuid program inherits its caller's descriptor table. If fd 0, 1 or 2 is closed,
 * the next open() (the lock file, a database or the temporary shadow file) would take
 * that number and prompts or diagnostics would be written into it. Occupy every
 * closed standard descriptor with /dev/null before anything else is opened; fail
 * closed if that is not possible.
 */
static int standard_fd_guard[3] = { -1, -1, -1 };

static int secure_standard_fds(void)
{
    int fd;

    for (fd = 0; fd <= 2; fd++) {
        int opened;

        if (fcntl(fd, F_GETFD) >= 0)
            continue;
        if (errno != EBADF)
            return -1;
        opened = open("/dev/null", O_RDWR | O_NOFOLLOW);
        if (opened != fd) {
            if (opened >= 0)
                (void)close(opened);
            return -1;
        }
        /* Held for the life of the process: it is the standard descriptor now. */
        standard_fd_guard[fd] = opened;
    }
    return 0;
}

static void usage(void)
{
#ifdef SLOPPASSWD_TEST
    (void)fprintf(stderr,
                  "usage: %s [--root DIR] [--uid N] [--euid N] "
                  "[--fail-drop setgroups|setgid|setuid] [USER]\n",
                  program);
#else
    (void)fprintf(stderr, "usage: %s [USER]\n", program);
#endif
}

#ifdef SLOPPASSWD_TEST
static int parse_id(const char *text, uid_t *value)
{
    unsigned long result = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        unsigned long digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned long)(*text - '0');
        if (result > (4294967294UL - digit) / 10)
            return -1;
        result = result * 10 + digit;
    }
    *value = (uid_t)result;
    return 0;
}
#endif

static int make_path(char *out, size_t size, const char *name)
{
    int length = snprintf(out, size, "%s/%s", root, name);

    return length >= 0 && (size_t)length < size ? 0 : -1;
}

static int valid_name(const char *name)
{
    size_t i;
    size_t length = strlen(name);

    if (length == 0 || length > AUTH_NAME_MAX)
        return 0;
    if (name[0] == '-' || name[0] == '.')
        return 0;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

/*
 * Report a failed lookup. A lookup that finds nothing leaves errno alone (POSIX,
 * D-NEW-C3); the callers clear errno first, so 0 here means "no such entry" and
 * anything else is a database that could not be read; the libc names the file and
 * line of the problem (D-NEW-C2).
 */
static void lookup_failed(const char *what, int error)
{
    char where[320];

    if (error == 0) {
        (void)fprintf(stderr, "%s: %s does not exist\n", program, what);
        return;
    }
    if (slop_userdb_error(where, sizeof where) != 0)
        (void)snprintf(where, sizeof where, "%s", strerror(error));
    (void)fprintf(stderr, "%s: cannot look up %s: %s\n", program, what, where);
}

/* Copy the name of the account with `uid` to `out`. Returns -1 with errno 0 when no
 * account has the uid, or with the lookup's errno. */
static int target_name_for(uid_t uid, char *out, size_t size)
{
#ifdef SLOPPASSWD_TEST
    char passwd_path[4096];
    struct passwd *self;

    if (make_path(passwd_path, sizeof passwd_path, "passwd") != 0) {
        errno = ENAMETOOLONG;
        return -1;
    }
    errno = 0;
    self = slop_getpwuid_file(passwd_path, uid);
#else
    struct passwd *self;

    errno = 0;
    self = getpwuid(uid);
#endif
    if (self == NULL)
        return -1;
    if (snprintf(out, size, "%s", self->pw_name) < 0 ||
        strlen(self->pw_name) >= size) {
        errno = E2BIG;
        return -1;
    }
    return 0;
}

static int read_shadow_hash(const char *shadow_path, const char *name,
                            char *hash, size_t size)
{
    struct spwd *sp;
    char what[AUTH_NAME_MAX + 32];

    errno = 0;
#ifdef SLOPPASSWD_TEST
    sp = slop_getspnam_file(shadow_path, name);
#else
    (void)shadow_path;
    sp = getspnam(name);
#endif
    if (sp == NULL) {
        int error = errno;

        (void)snprintf(what, sizeof what, "the shadow entry for %s", name);
        lookup_failed(what, error);
        return -1;
    }
    if (snprintf(hash, size, "%s", sp->sp_pwdp) < 0 ||
        strlen(sp->sp_pwdp) >= size) {
        (void)fprintf(stderr, "%s: shadow entry for %s is too long\n", program,
                      name);
        return -1;
    }
    return 0;
}

static int verify_old_password(const char *hash, const char *name)
{
    char password[AUTH_PASSWORD_MAX + 1];

    if (auth_locked(hash)) {
        (void)fprintf(stderr, "%s: the account %s is locked\n", program, name);
        return -1;
    }
    if (auth_read_password(0, "Current password: ", password, sizeof password)
        != 0) {
        (void)fprintf(stderr, "%s: cannot read the current password\n", program);
        return -1;
    }
    if (auth_verify_password(password, hash) != 1) {
        (void)fprintf(stderr, "%s: authentication failure\n", program);
        return -1;
    }
    return 0;
}

static int read_new_password(char *out, size_t size)
{
    char first[AUTH_PASSWORD_MAX + 1];
    char second[AUTH_PASSWORD_MAX + 1];

    if (auth_read_password(0, "New password: ", first, sizeof first) != 0 ||
        auth_read_password(0, "Retype new password: ", second, sizeof second)
            != 0) {
        (void)fprintf(stderr, "%s: cannot read the new password\n", program);
        return -1;
    }
    if (first[0] == '\0') {
        (void)fprintf(stderr, "%s: the password may not be empty\n", program);
        return -1;
    }
    if (strcmp(first, second) != 0) {
        (void)fprintf(stderr, "%s: the passwords do not match\n", program);
        return -1;
    }
    if (snprintf(out, size, "%s", first) < 0 || strlen(first) >= size) {
        (void)fprintf(stderr, "%s: the password is too long\n", program);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    char names[AUTH_NAME_MAX + 1];
    char password[AUTH_PASSWORD_MAX + 1];
    char shadow_path[4096];
    char passwd_path[4096];
    char hash[AUTH_HASH_MAX];
    const char *argument = NULL;
    struct passwd *entry;
    uid_t uid;
    int index = 1;
    int result = 1;
    struct sigaction ignore;

    if (secure_standard_fds() != 0)
        return 1;

    /* Make RLIMIT_FSIZE a write error (EFBIG) instead of a fatal SIGXFSZ that would
     * leave the temporary shadow file behind. */
    memset(&ignore, 0, sizeof ignore);
    ignore.sa_handler = SIG_IGN;
    (void)sigaction(SIGXFSZ, &ignore, NULL);

    for (; index < argc; index++) {
        const char *option = argv[index];

        if (strcmp(option, "--help") == 0 || strcmp(option, "-h") == 0) {
            usage();
            return 0;
        }
        if (strcmp(option, "--") == 0) {
            index++;
            break;
        }
#ifdef SLOPPASSWD_TEST
        if (strcmp(option, "--root") == 0 && index + 1 < argc) {
            root = argv[++index];
            continue;
        }
        if (strcmp(option, "--uid") == 0 && index + 1 < argc) {
            if (parse_id(argv[++index], &test_uid) != 0) {
                (void)fprintf(stderr, "%s: invalid uid: %s\n", program,
                              argv[index]);
                return 2;
            }
            have_test_uid = 1;
            continue;
        }
        if (strcmp(option, "--euid") == 0 && index + 1 < argc) {
            if (parse_id(argv[++index], &test_euid) != 0) {
                (void)fprintf(stderr, "%s: invalid euid: %s\n", program,
                              argv[index]);
                return 2;
            }
            have_test_euid = 1;
            continue;
        }
        if (strcmp(option, "--fail-drop") == 0 && index + 1 < argc) {
            const char *stage = argv[++index];

            if (strcmp(stage, "setgroups") == 0)
                fail_drop = 1;
            else if (strcmp(stage, "setgid") == 0)
                fail_drop = 2;
            else if (strcmp(stage, "setuid") == 0)
                fail_drop = 3;
            else {
                (void)fprintf(stderr, "%s: invalid drop stage: %s\n", program,
                              stage);
                return 2;
            }
            continue;
        }
#endif
        if (option[0] == '-' && option[1] != '\0') {
            usage();
            return 2;
        }
        if (argument != NULL) {
            usage();
            return 2;
        }
        argument = option;
    }
    if (index < argc) {
        if (argument != NULL) {
            usage();
            return 2;
        }
        argument = argv[index++];
    }
    if (index != argc) {
        usage();
        return 2;
    }

#ifdef SLOPPASSWD_TEST
    if (slop_userdb_require_trusted(geteuid()) != 0) {
#else
    if (slop_userdb_require_trusted(0) != 0) {
#endif
        (void)fprintf(stderr, "%s: cannot enable trusted database reads: %s\n",
                      program, strerror(errno));
        return 1;
    }
    uid = real_uid();
    if (effective_uid() != 0) {
        (void)fprintf(stderr, "%s: must be setuid root\n", program);
        return 1;
    }
    if (argument != NULL) {
        if (snprintf(names, sizeof names, "%s", argument) < 0 ||
            strlen(argument) >= sizeof names) {
            (void)fprintf(stderr, "%s: user name too long\n", program);
            return 2;
        }
    } else if (target_name_for(uid, names, sizeof names) != 0) {
        int error = errno;
        char what[64];

        (void)snprintf(what, sizeof what, "the account for uid %lu",
                       (unsigned long)uid);
        lookup_failed(what, error);
        return 1;
    }
    if (!valid_name(names)) {
        (void)fprintf(stderr, "%s: invalid user name\n", program);
        return 2;
    }

    if (uid != 0) {
        char self[AUTH_NAME_MAX + 1];

        if (target_name_for(uid, self, sizeof self) != 0) {
            int error = errno;
            char what[64];

            (void)snprintf(what, sizeof what, "the account for uid %lu",
                           (unsigned long)uid);
            lookup_failed(what, error);
            return 1;
        }
        if (strcmp(self, names) != 0) {
            (void)fprintf(stderr,
                          "%s: only root may change another user's password\n",
                          program);
            return 1;
        }
    }

    if (make_path(shadow_path, sizeof shadow_path, "shadow") != 0 ||
        make_path(passwd_path, sizeof passwd_path, "passwd") != 0) {
        (void)fprintf(stderr, "%s: database path too long\n", program);
        return 1;
    }

    if (auth_dir_is_safe(root, allow_owner()) != 0 ||
        auth_file_is_safe(passwd_path, allow_owner()) != 0 ||
        auth_file_is_safe(shadow_path, allow_owner()) != 0) {
        (void)fprintf(stderr, "%s: unsafe identity database: %s\n", program,
                      strerror(errno));
        return 1;
    }
    if (db_lock(root) != 0) {
        (void)fprintf(stderr, "%s: cannot lock the database: %s\n", program,
                      strerror(errno));
        return 1;
    }
    errno = 0;
#ifdef SLOPPASSWD_TEST
    entry = slop_getpwnam_file(passwd_path, names);
#else
    entry = getpwnam(names);
#endif
    if (entry == NULL) {
        int error = errno;
        char what[AUTH_NAME_MAX + 16];

        (void)snprintf(what, sizeof what, "the user %s", names);
        lookup_failed(what, error);
        goto done;
    }
    if (uid != 0 && entry->pw_uid != uid) {
        (void)fprintf(stderr,
                      "%s: only root may change another user's password\n",
                      program);
        goto done;
    }
    if (read_shadow_hash(shadow_path, names, hash, sizeof hash) != 0)
        goto done;
    if (uid != 0 && verify_old_password(hash, names) != 0)
        goto done;
    if (read_new_password(password, sizeof password) != 0)
        goto done;
    if (auth_hash_password(password, hash, sizeof hash) != 0) {
        (void)fprintf(stderr, "%s: cannot hash the password: %s\n", program,
                      strerror(errno));
        goto done;
    }
    /* Keep only the encoded hash from this point on. */
    memset(password, 0, sizeof password);
    if (db_set_shadow(root, names, hash) != 0) {
        (void)fprintf(stderr, "%s: cannot update the password for %s: %s\n",
                      program, names, db_strerror(errno));
        goto done;
    }
#ifdef SLOPPASSWD_TEST
    auth_test_fail_drop(fail_drop);
#endif
    if (auth_drop_privileges(getuid(), getgid()) != 0) {
        (void)fprintf(stderr, "%s: cannot drop privileges: %s\n", program,
                      strerror(errno));
        goto done;
    }
    (void)printf("%s: password updated for %s\n", program, names);
    result = 0;

done:
    db_unlock();
    return result;
}
