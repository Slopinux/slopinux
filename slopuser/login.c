/*
 * login: authenticate a user against the shadow database and start their shell
 * (Stage 6 #5b). slopinit runs getty on the console; getty execs login with the
 * user name, and login replaces itself with the shell after dropping privileges.
 * A failed attempt is journaled through the root-only ingest socket with the fixed
 * service name "login" and ends after a two-second delay. The shared per-account
 * attempt policy in attempts.c (D-179) bounds failures and adds cooldowns; the
 * fixed delay remains friction. Exiting the shell ends the login process, so
 * slopinit restarts getty and the login prompt returns.
 */

#include <errno.h>
#include <pwd.h>
#include <shadow.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "attempts.h"
#include "auth.h"
#include "slopcrypto.h"

#define PASSWD_FILE "/etc/passwd"
#define SHADOW_FILE "/etc/shadow"
#define ATTEMPTS_FILE "/etc/.slopuser.attempts"
#define DEFAULT_SHELL "/bin/slopsh"
#define FAILURE_DELAY 2

static const char *program = "login";

static void usage(void)
{
    (void)fprintf(stderr, "usage: %s [USER]\n", program);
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

static void failure_delay(void)
{
    struct timespec remaining;

    remaining.tv_sec = FAILURE_DELAY;
    remaining.tv_nsec = 0;
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR)
        ;
}

static void sleep_retry(void)
{
    struct timespec remaining;

    remaining.tv_sec = 1;
    remaining.tv_nsec = 0;
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR)
        ;
}

static int read_user_name(char *name, size_t size)
{
    for (;;) {
        if (auth_read_line(0, "login: ", name, size) != 0) {
            if (errno == E2BIG)
                (void)fputs("login: user name too long\n", stderr);
            else if (errno == 0)
                return -1;
            sleep_retry();
            continue;
        }
        if (name[0] != '\0')
            return 0;
    }
}

static char database_reason[200];

/* A journal reason for a database that could not be read, as opposed to an account
 * that does not exist: "identity database error: /etc/passwd:3: REASON" (D-077).
 * The console never sees it (D-048). */
static const char *database_failure(const char *path, int error)
{
    char where[160];

    if (slop_userdb_error(where, sizeof where) != 0)
        (void)snprintf(where, sizeof where, "%s: %s", path, strerror(error));
    (void)snprintf(database_reason, sizeof database_reason,
                   "identity database error: %s", where);
    return database_reason;
}

static const char *unsafe_database(const char *path, int error)
{
    (void)snprintf(database_reason, sizeof database_reason,
                   "unsafe identity database: %s: %s", path, strerror(error));
    return database_reason;
}

static const char *attempt_state_failure(int error)
{
    const char *detail;

    if (error == EINVAL)
        detail = "malformed state";
    else if (error == EPERM)
        detail = "unsafe state file";
    else if (error == E2BIG)
        detail = "state file too large";
    else
        detail = strerror(error);
    (void)snprintf(database_reason, sizeof database_reason,
                   "unsafe attempt state: %s: %s", ATTEMPTS_FILE, detail);
    return database_reason;
}

/* Return 1 on success with the passwd entry copied to `account`, 0 on failure with a
 * journal reason in *reason, -1 when the identity database itself is unsafe or cannot
 * be read. Every failure does the same dummy PBKDF2 work or a real verification, and
 * the caller prints the same message after the same delay. */
static int authenticate(const char *user, const char *password,
                        struct passwd *account, const char **reason)
{
    struct passwd *pw;
    struct spwd *sp;
    int verified;
    int error;

    if (!valid_name(user)) {
        auth_waste_time(password);
        *reason = "invalid user name";
        return 0;
    }
    if (auth_dir_is_safe("/etc", 0) != 0) {
        *reason = unsafe_database("/etc", errno);
        auth_waste_time(password);
        return -1;
    }
    /* Not found leaves errno alone (POSIX, D-075): clear it to tell an unknown
     * user from an unreadable or malformed database. */
    errno = 0;
    pw = getpwnam(user);
    if (pw == NULL) {
        error = errno;
        auth_waste_time(password);
        if (error != 0) {
            *reason = database_failure(PASSWD_FILE, error);
            return -1;
        }
        *reason = "unknown user";
        return 0;
    }
    errno = 0;
    sp = getspnam(user);
    if (sp == NULL) {
        error = errno;
        auth_waste_time(password);
        if (error != 0) {
            *reason = database_failure(SHADOW_FILE, error);
            return -1;
        }
        *reason = "missing shadow entry";
        return 0;
    }
    /* The lookups checked the opened files (D-076); these path checks also refuse a
     * symlinked database (D-048). */
    if (auth_file_is_safe(PASSWD_FILE, 0) != 0) {
        *reason = unsafe_database(PASSWD_FILE, errno);
        auth_waste_time(password);
        return -1;
    }
    if (auth_file_is_safe(SHADOW_FILE, 0) != 0) {
        *reason = unsafe_database(SHADOW_FILE, errno);
        auth_waste_time(password);
        return -1;
    }
    if (auth_locked(sp->sp_pwdp)) {
        auth_waste_time(password);
        *reason = "account is locked";
        return 0;
    }
    {
        struct auth_attempt attempt;
        int state;

        state = auth_attempt_begin_now("/etc", user, 0, &attempt);
        if (state < 0) {
            auth_waste_time(password);
            *reason = attempt_state_failure(errno);
            return 0;
        }
        if (state > 0) {
            /* Active cooldown: keep the uniform dummy work and failure delay, do
             * not verify this password or count another failure (D-179). */
            auth_waste_time(password);
            *reason = "too many failed attempts";
            return 0;
        }
        verified = auth_verify_password(password, sp->sp_pwdp);
        if (auth_attempt_finish_now("/etc", user, 0, verified == 1, &attempt) != 0) {
            if (verified == 1) {
                *reason = attempt_state_failure(errno);
                return 0;
            }
            *reason = verified < 0 ? "invalid password hash" : "authentication failure";
            return 0;
        }
    }
    if (verified != 1) {
        *reason = verified < 0 ? "invalid password hash" : "authentication failure";
        return 0;
    }
    /* Checked only after a correct password, so the expiry state of an account is
     * not revealed to someone who does not know its password; the console sees the
     * same "Login incorrect" either way. */
    *reason = auth_account_disabled(sp);
    if (*reason != NULL)
        return 0;
    *account = *pw;
    return 1;
}

static int set_env(char *buffer, size_t size, const char *name, const char *value)
{
    int length = snprintf(buffer, size, "%s=%s", name, value);

    return length >= 0 && (size_t)length < size ? 0 : -1;
}

static int valid_term(const char *term)
{
    size_t i;
    size_t length = strlen(term);

    if (length == 0 || length > 63)
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)term[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    const char *user = NULL;
    const char *reason = NULL;
    struct passwd account;
    char name[AUTH_NAME_MAX + 1];
    int authenticated = 0;
    char home[4096];
    char shell[4096];
    char home_env[4200];
    char shell_env[4200];
    char user_env[AUTH_NAME_MAX + 16];
    char logname_env[AUTH_NAME_MAX + 16];
    char term_env[80];
    char term_value[64];
    char pwd_env[4200];
    char path_value[4300];
    char path_env[4320];
    char *envp[8];
    char *shell_argv[2];
    const char *term;

    if (argc > 1 && strcmp(argv[1], "--help") == 0) {
        usage();
        return 0;
    }
    if (argc > 2 || (argc == 2 && argv[1][0] == '-' && argv[1][1] != '\0')) {
        usage();
        return 2;
    }
    /* login runs as root and reads only root-owned, safe databases (D-076). */
    if (slop_userdb_require_trusted(0) != 0) {
        (void)fputs("login: cannot enable trusted database reads\n", stderr);
        return 1;
    }
    if (argc == 2)
        user = argv[1];
    if (user == NULL) {
        if (read_user_name(name, sizeof name) != 0)
            return 1;
        user = name;
    }
    {
        char password[AUTH_PASSWORD_MAX + 1];
        int read_status;

        read_status = auth_read_password(0, "Password: ", password, sizeof password);
        if (read_status == 0)
            authenticated = authenticate(user, password, &account, &reason);
        /* The plaintext ends here on every path: before the journal record, the
         * failure delay and the shell (D-082). */
        slop_wipe(password, sizeof password);
        if (read_status != 0) {
            (void)fputs("Login incorrect\n", stderr);
            return 1;
        }
    }

    if (authenticated != 1) {
        (void)auth_journal_failure(valid_name(user) ? user : "(invalid)", reason);
        (void)fputs("Login incorrect\n", stderr);
        failure_delay();
        return 1;
    }

    if (account.pw_dir[0] == '\0')
        (void)snprintf(home, sizeof home, "/");
    else
        (void)snprintf(home, sizeof home, "%s", account.pw_dir);
    if (account.pw_shell[0] == '\0')
        (void)snprintf(shell, sizeof shell, "%s", DEFAULT_SHELL);
    else
        (void)snprintf(shell, sizeof shell, "%s", account.pw_shell);
    term = getenv("TERM");
    if (term == NULL || !valid_term(term))
        term = "linux";
    (void)snprintf(term_value, sizeof term_value, "%s", term);

    if (set_env(home_env, sizeof home_env, "HOME", home) != 0 ||
        set_env(shell_env, sizeof shell_env, "SHELL", shell) != 0 ||
        set_env(user_env, sizeof user_env, "USER", account.pw_name) != 0 ||
        set_env(logname_env, sizeof logname_env, "LOGNAME", account.pw_name) != 0 ||
        set_env(term_env, sizeof term_env, "TERM", term_value) != 0 ||
        set_env(pwd_env, sizeof pwd_env, "PWD", home) != 0 ||
        auth_login_path(home, account.pw_uid, path_value, sizeof path_value) != 0 ||
        set_env(path_env, sizeof path_env, "PATH", path_value) != 0) {
        (void)fputs("login: environment too long\n", stderr);
        return 1;
    }
    envp[0] = home_env;
    envp[1] = shell_env;
    envp[2] = user_env;
    envp[3] = logname_env;
    envp[4] = path_env;
    envp[5] = term_env;
    envp[6] = pwd_env;
    envp[7] = NULL;

    if (auth_drop_privileges(account.pw_uid, account.pw_gid) != 0) {
        (void)fprintf(stderr, "login: cannot drop privileges: %s\n",
                      strerror(errno));
        return 1;
    }
    if (chdir(home) != 0) {
        (void)fprintf(stderr, "login: cannot change to %s: %s\n", home,
                      strerror(errno));
        return 1;
    }
    (void)umask(022);
    shell_argv[0] = shell;
    shell_argv[1] = NULL;
    execve(shell, shell_argv, envp);
    (void)fprintf(stderr, "login: %s: %s\n", shell, strerror(errno));
    return 126;
}
