/*
 * passwd: the only setuid-root binary in a Slopinux image (D-045, D-048).
 *
 * The real uid chooses the account: an unprivileged caller may change only their own
 * password and must first authenticate with the old one; root may change any account
 * without the old password. The shadow file is checked before it is trusted (not a
 * symlink, regular, one hard link, owner root, not writable by group or other), edited
 * under the slopuser lock and replaced atomically with fsync. Every password is read
 * before the lock is taken; under the lock the account and the stored hash are read
 * again and must be unchanged (D-083). No external command is ever run.
 *
 * Privileges (D-194/D-196): keep the caller's real uid at prompts. Protect both
 * verification and the transaction before locking. On success drop to the saved
 * caller identity before reporting; failures wipe secrets and exit directly.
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
#include <time.h>
#include <unistd.h>

#include "attempts.h"
#include "auth.h"
#include "db.h"
#include "slopcrypto.h"
#ifdef SLOPPASSWD_TEST
#include "userdb.h"
#endif

static const char *program = "passwd";

/*
 * Seconds to wait after a wrong old password before reporting it, as login does after
 * a failed login (D-083). This fixed delay is friction for someone typing guesses at
 * the prompt, not the guessing limit: a caller can still end it with a signal or run
 * several processes. The shared per-account failure policy in attempts.c (D-194)
 * bounds non-root reauthentication in passwd; PBKDF2 is the cost per guess.
 */
#define WRONG_PASSWORD_DELAY 2

#ifdef SLOPPASSWD_TEST
static const char *root = "/etc";
static int have_test_root;
static uid_t test_uid;
static uid_t test_euid;
static int have_test_uid;
static int have_test_euid;
static int fail_drop;
static int interrupt_verify;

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

static void wrong_password_delay(void)
{
    struct timespec remaining;

    remaining.tv_sec = WRONG_PASSWORD_DELAY;
    remaining.tv_nsec = 0;
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR)
        ;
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

/* One transaction per invocation. Capture transient lookup/db details now;
 * caller-controlled stderr may block indefinitely, so emit only at done. */
static char diagnostic[AUTH_NAME_MAX + 640];

/*
 * Describe a failed lookup. A lookup that finds nothing leaves errno alone (POSIX,
 * D-075); the callers clear errno first, so 0 here means "no such entry" and
 * anything else is a database that could not be read; the libc names the file and
 * line of the problem (D-077).
 */
static void lookup_failed(const char *what, int error)
{
    char where[320];

    if (error == 0) {
        (void)snprintf(diagnostic, sizeof diagnostic, "%s does not exist", what);
        return;
    }
    if (slop_userdb_error(where, sizeof where) != 0)
        (void)snprintf(where, sizeof where, "%s", strerror(error));
    (void)snprintf(diagnostic, sizeof diagnostic, "cannot look up %s: %s", what, where);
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

/* The account must exist and, for a non-root caller, still belong to the caller. */
static int check_account(const char *passwd_path, const char *name, uid_t uid)
{
    struct passwd *entry;

    errno = 0;
#ifdef SLOPPASSWD_TEST
    entry = slop_getpwnam_file(passwd_path, name);
#else
    (void)passwd_path;
    entry = getpwnam(name);
#endif
    if (entry == NULL) {
        int error = errno;
        char what[AUTH_NAME_MAX + 16];

        (void)snprintf(what, sizeof what, "the user %s", name);
        lookup_failed(what, error);
        return -1;
    }
    if (uid != 0 && entry->pw_uid != uid) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "only root may change another user's password");
        return -1;
    }
    return 0;
}

struct shadow_state {
    char hash[AUTH_HASH_MAX];
    long lstchg;
    long max;
    long inact;
    long expire;
};

static int read_shadow_entry(const char *shadow_path, const char *name,
                             struct shadow_state *state)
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
    if (snprintf(state->hash, sizeof state->hash, "%s", sp->sp_pwdp) < 0 ||
        strlen(sp->sp_pwdp) >= sizeof state->hash) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "shadow entry for %s is too long", name);
        slop_wipe(state, sizeof *state);
        return -1;
    }
    state->lstchg = sp->sp_lstchg;
    state->max = sp->sp_max;
    state->inact = sp->sp_inact;
    state->expire = sp->sp_expire;
    return 0;
}

static const char *shadow_disabled(const struct shadow_state *state)
{
    struct spwd aging;

    memset(&aging, 0, sizeof aging);
    aging.sp_lstchg = state->lstchg;
    aging.sp_max = state->max;
    aging.sp_inact = state->inact;
    aging.sp_expire = state->expire;
    return auth_account_disabled(&aging);
}

static const char *attempt_error_text(int error)
{
    if (error == EINVAL)
        return "malformed state";
    if (error == EPERM)
        return "unsafe state file";
    if (error == E2BIG)
        return "state file too large";
    return strerror(error);
}

/* A terminal can generate signals independently of kill(2) permissions.
 * Save dispositions only when we will return to an interactive prompt. */
static const int protected_signals[] = {SIGTSTP, SIGTTIN, SIGTTOU, SIGINT, SIGQUIT};
#define SIGNAL_COUNT (sizeof protected_signals / sizeof protected_signals[0])

static int protect_transaction(struct sigaction *saved)
{
    struct sigaction ignore = {.sa_handler = SIG_IGN};

    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        if (sigaction(protected_signals[i], &ignore, saved ? &saved[i] : NULL) != 0)
            return -1;
    }
#ifndef SLOPPASSWD_TEST
    /* Only QEMU exercises the installed setuid binary. */
    if (setresuid(0, 0, 0) != 0)
        return -1;
#endif
    return 0;
}

static int restore_prompt(const struct sigaction *saved, uid_t caller)
{
    for (size_t i = 0; i < SIGNAL_COUNT; i++) {
        if (sigaction(protected_signals[i], &saved[i], NULL) != 0)
            return -1;
    }
#ifdef SLOPPASSWD_TEST
    (void)caller;
    return 0;
#else
    return setresuid(caller, 0, 0);
#endif
}

static int verify_old_password(const char *root_dir, const char *hash, const char *name,
                               uid_t caller)
{
    char password[AUTH_PASSWORD_MAX + 1];
    struct sigaction saved[SIGNAL_COUNT];
    struct auth_attempt attempt;
    int status;
    int state_error = 0;

    if (auth_locked(hash)) {
        (void)fprintf(stderr, "%s: the account %s is locked\n", program, name);
        return -1;
    }
    status = auth_read_password(0, "Current password: ", password, sizeof password);
    if (status != 0) {
        /* The old password ends here on every path (D-082). */
        slop_wipe(password, sizeof password);
        (void)fprintf(stderr, "%s: cannot read the current password\n", program);
        return -1;
    }
    if (protect_transaction(saved) != 0) {
        slop_wipe(password, sizeof password);
        (void)fprintf(stderr, "%s: cannot protect verification: %s\n", program,
                      strerror(errno));
        return -1;
    }
    status = auth_attempt_begin_now(root_dir, name, allow_owner(), &attempt);
    if (status < 0) {
        state_error = errno;
    } else if (status > 0) {
        /* Active cooldown: same dummy work, delay and message as a wrong password. */
        auth_waste_time(password);
        status = 0;
    } else {
        status = auth_verify_password(password, hash) == 1;
#ifdef SLOPPASSWD_TEST
        if (interrupt_verify) {
            if (kill(getpid(), SIGKILL) != 0)
                _exit(125);
            _exit(126);
        }
#endif
        if (auth_attempt_finish_now(root_dir, name, allow_owner(), status, &attempt) != 0) {
            state_error = errno;
            status = -1;
        }
    }
    slop_wipe(password, sizeof password);
    if (restore_prompt(saved, caller) != 0) {
        (void)fprintf(stderr, "%s: cannot restore prompt: %s\n", program, strerror(errno));
        return -1;
    }
    if (status < 0) {
        (void)fprintf(stderr, "%s: cannot use the attempt state: %s\n", program,
                      attempt_error_text(state_error));
        return -1;
    }
    if (!status) {
        wrong_password_delay();
        (void)fprintf(stderr, "%s: authentication failure\n", program);
        return -1;
    }
    return 0;
}

/* Read the new password twice and hash it into `hash`; the plaintext never leaves
 * auth_read_new_password(). */
static int new_password_hash(char *hash, size_t size)
{
    switch (auth_read_new_password(0, hash, size)) {
    case AUTH_NEW_OK:
        return 0;
    case AUTH_NEW_EMPTY:
        (void)fprintf(stderr, "%s: the password may not be empty\n", program);
        return -1;
    case AUTH_NEW_MISMATCH:
        (void)fprintf(stderr, "%s: the passwords do not match\n", program);
        return -1;
    case AUTH_NEW_UNHASHED:
        (void)fprintf(stderr, "%s: cannot hash the password: %s\n", program,
                      strerror(errno));
        return -1;
    default:
        (void)fprintf(stderr, "%s: cannot read the new password\n", program);
        return -1;
    }
}

int main(int argc, char **argv)
{
    char names[AUTH_NAME_MAX + 1];
    char shadow_path[4096];
    char passwd_path[4096];
    struct shadow_state stored;
    char hash[AUTH_HASH_MAX];
    const char *argument = NULL;
    uid_t uid;
    uid_t caller_uid = getuid();
    gid_t caller_gid = getgid();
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
        if (strcmp(option, "--interrupt-verify") == 0) {
            interrupt_verify = 1;
            continue;
        }
        if (strcmp(option, "--root") == 0 && index + 1 < argc) {
            root = argv[++index];
            have_test_root = 1;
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
    /* Never fall back to the real /etc: a test run as root would edit it. */
    if (!have_test_root) {
        (void)fprintf(stderr, "%s: the test build requires --root DIR\n", program);
        return 2;
    }
#endif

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
        goto done;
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
            goto done;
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
    /*
     * Everything the caller types is read and checked before the lock is taken, so a
     * prompt left open (or a stopped passwd) never holds up another passwd or slopuser
     * (D-083).
     */
    if (check_account(passwd_path, names, uid) != 0 ||
        read_shadow_entry(shadow_path, names, &stored) != 0)
        goto done;
    if (uid != 0 && verify_old_password(root, stored.hash, names, caller_uid) != 0)
        goto done;
    if (uid != 0) {
        const char *disabled = shadow_disabled(&stored);

        if (disabled != NULL) {
            (void)fprintf(stderr,
                          "%s: the account %s may not change its password: %s\n",
                          program, names, disabled);
            goto done;
        }
    }
    if (new_password_hash(hash, sizeof hash) != 0)
        goto done;

    if (protect_transaction(NULL) != 0) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "cannot protect the password update: %s", strerror(errno));
        goto done;
    }
    if (db_lock(root, NULL) != 0) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "cannot lock the database: %s", db_strerror(errno));
        goto done;
    }
    /*
     * Under the lock the files may differ from what was read before. The account must
     * still be the caller's, and the stored hash must be byte for byte the one the old
     * password was verified against: verification is a function of the password and
     * that string alone, so the earlier check then holds for what is in the file now.
     * A changed hash (root reset it, or it was locked) refuses the change.
     */
    if (check_account(passwd_path, names, uid) != 0)
        goto done;
    if (uid != 0) {
        struct shadow_state current;
        int status = read_shadow_entry(shadow_path, names, &current);
        int unchanged = status == 0 && strcmp(current.hash, stored.hash) == 0;
        const char *disabled = unchanged ? shadow_disabled(&current) : NULL;

        slop_wipe(&current, sizeof current);
        if (status != 0)
            goto done;
        if (disabled != NULL) {
            (void)snprintf(diagnostic, sizeof diagnostic,
                           "the account %s may not change its password: %s",
                           names, disabled);
            goto done;
        }
        if (!unchanged) {
            (void)snprintf(diagnostic, sizeof diagnostic,
                           "the password of %s was changed while passwd was "
                           "running; nothing was written", names);
            goto done;
        }
    }
    /* Reject malformed state now, but keep the cooldown until shadow commits. */
    if (auth_attempt_validate(root, names, allow_owner()) != 0) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "cannot reset the attempt state: %s", attempt_error_text(errno));
        goto done;
    }
    if (db_set_shadow(root, names, hash) != 0) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "cannot update the password for %s: %s", names, db_strerror(errno));
        goto done;
    }
    if (auth_attempt_reset(root, names, allow_owner()) != 0) {
        (void)snprintf(diagnostic, sizeof diagnostic,
                       "password updated, cannot reset the attempt state: %s",
                       attempt_error_text(errno));
        goto done;
    }
    result = 0;

done:
    db_unlock();
    slop_wipe(hash, sizeof hash);
    slop_wipe(&stored, sizeof stored);
    if (diagnostic[0] != '\0')
        (void)fprintf(stderr, "%s: %s\n", program, diagnostic);
    if (result != 0)
        return result;
#ifdef SLOPPASSWD_TEST
    auth_test_fail_drop(fail_drop);
#endif
    if (auth_drop_privileges(caller_uid, caller_gid) != 0) {
        (void)fprintf(stderr, "%s: cannot drop privileges: %s\n", program,
                      strerror(errno));
        return 1;
    }
    (void)printf("%s: password updated for %s\n", program, names);
    return 0;
}
