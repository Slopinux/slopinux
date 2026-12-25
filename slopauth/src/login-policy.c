/* Account verification shared by local login front ends. */
#include <errno.h>
#include <pwd.h>
#include <shadow.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "login-policy.h"
#include "slopcrypto.h"

#define PASSWD_FILE "/etc/passwd"
#define SHADOW_FILE "/etc/shadow"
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

void login_failure_delay(void)
{
    struct timespec remaining;

    remaining.tv_sec = 2;
    remaining.tv_nsec = 0;
    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR)
        ;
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

/* Return 1 on success with the passwd entry copied to `account`, 0 on failure with a
 * journal reason in *reason, -1 when the identity database itself is unsafe or cannot
 * be read. Every failure does the same dummy PBKDF2 work or a real verification, and
 * the caller prints the same message after the same delay. */
static int authenticate(const char *user, const char *password,
                        struct passwd *account, const char **reason,
                        int *change_required)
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
    verified = auth_verify_password(password, sp->sp_pwdp);
    if (verified != 1) {
        *reason = verified < 0 ? "invalid password hash" : "authentication failure";
        return 0;
    }
    /* Checked only after a correct password, so the expiry state of an account is
     * not revealed to someone who does not know its password; the console sees the
     * same "Login incorrect" either way. */
    int change;

    *reason = auth_aging(sp, &change);
    if (*reason != NULL)
        return 0;
    if (change && change_required == NULL) {
        *reason = "password change required";
        return 0;
    }
    if (change_required != NULL)
        *change_required = change;
    *account = *pw;
    return 1;
}

int login_verify(const char *user, char password[static AUTH_PASSWORD_MAX+1],
                 struct passwd *account, int *change_required)
{
    const char *reason = "cannot enable trusted database reads";
    int ok = slop_userdb_require_trusted(0) == 0 &&
             authenticate(user, password, account, &reason, change_required) == 1;
    slop_wipe(password, AUTH_PASSWORD_MAX+1);
    if (!ok)
        (void)auth_journal_failure(valid_name(user) ? user : "(invalid)", reason);
    return ok;
}
