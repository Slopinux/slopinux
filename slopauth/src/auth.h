#ifndef SLOPUSER_AUTH_H
#define SLOPUSER_AUTH_H

#include <stddef.h>
#include <shadow.h>
#include <sys/types.h>

/*
 * Shared authentication helpers for getty, login and passwd (Stage 6 #5b).
 *
 * A password hash is the D-045 format
 *   $pbkdf2-sha256$<iterations>$<salt-hex>$<hash-hex>
 * with a 16-byte salt and a 32-byte derived key. Parsing is strict: the iteration
 * count is bounded, both hexadecimal fields have a fixed length and only lowercase
 * digits are accepted. A malformed or locked hash never authenticates.
 */

#define AUTH_NAME_MAX 256
#define AUTH_PASSWORD_MAX 128
#define AUTH_HASH_MAX 256

/* 1 when the password matches, 0 when it does not, -1 for a malformed hash. */
int auth_verify_password(const char *password, const char *hash);

/* Run one PBKDF2 derivation with a fixed salt: used for unknown accounts so they
 * take the same time as a wrong password. */
void auth_waste_time(const char *password);

/* Hash a password with a fresh 16-byte salt and 600,000 iterations. Returns 0 or -1
 * with errno set (E2BIG when the output does not fit, plus getrandom/PBKDF2 errors);
 * on failure all `size` bytes of `out` are wiped. */
int auth_hash_password(const char *password, char *out, size_t size);

/* 1 for an empty hash or one starting with '!' or '*' (D-045 lock convention). */
int auth_locked(const char *hash);

/* The shared shadow aging rule (issue #142): returns "account expired" when
 * sp_expire > 0 and today >= sp_expire, "password inactive" when the password has
 * been expired for sp_inact days (sp_lstchg > 0, sp_max >= 0, sp_inact >= 0 and
 * today >= sp_lstchg + sp_max + sp_inact), "cannot read the clock" when the day
 * cannot be determined, or NULL when the account may be used. Callers must check
 * only after authenticating the caller, and root may still reset a disabled
 * account. */
const char *auth_account_disabled(const struct spwd *sp);
/* A negative UTC day means the clock failed. A required change still
 * permits passwd, but login must not start a shell. */
const char *auth_aging_at(const struct spwd *sp, long today, int *change);
const char *auth_aging(const struct spwd *sp, int *change);

/* Read one line and a password from `fd` with read(2), never through stdio. A line
 * ends at CR, LF or CRLF (one input stream at a time), so login does not depend on ICRNL being set. The prompt is
 * written to stderr so a pipe on stdin still works. Lines longer than the buffer are
 * consumed and fail with E2BIG. Returns 0 or -1; on failure all `size` bytes of `out`
 * are wiped. On success `out` holds the line and the caller wipes it with slop_wipe()
 * when done (D-082). */
int auth_read_line(int fd, const char *prompt, char *out, size_t size);
int auth_read_password(int fd, const char *prompt, char *out, size_t size);

/* Prompt for a new password twice ("New password: ", "Retype new password: "), require
 * a non-empty match and write its hash to `hash`. Both plaintext copies are wiped
 * before the function returns, and `hash` is wiped on failure. Returns AUTH_NEW_OK or
 * the reason it failed (errno is kept for AUTH_NEW_UNHASHED). */
#define AUTH_NEW_OK 0
#define AUTH_NEW_UNREADABLE 1
#define AUTH_NEW_EMPTY 2
#define AUTH_NEW_MISMATCH 3
#define AUTH_NEW_UNHASHED 4
int auth_read_new_password(int fd, char *hash, size_t size);

/* Write a failure record to the root-only journal ingest socket with the fixed
 * service name "login". The caller must still be root. Best effort: returns 0 when
 * the record was sent, -1 otherwise; a missing journal never blocks for long. */
int auth_journal_failure(const char *user, const char *reason);

/* Refuse a symlinked, non-regular, hard-linked, writable-by-group/other or (unless
 * `allow_nonroot_owner`) non-root-owned database file. */
int auth_file_is_safe(const char *path, int allow_nonroot_owner);
int auth_dir_is_safe(const char *path, int allow_nonroot_owner);

/* setgroups(0)/setgid/setuid, then verify the resulting IDs. Returns 0 or -1. */
int auth_drop_privileges(uid_t uid, gid_t gid);
int auth_check_privileges(uid_t uid, gid_t gid);

/* A short terminal name for messages: "ttyS0" for /dev/ttyS0, "console" when the
 * link cannot be read. Never fails; the result is NUL-terminated. */
const char *auth_tty_label(char *buffer, size_t size);

/* The system SPAM profile's executables (D-093): on every login session's PATH. */
#define AUTH_SYSTEM_BIN "/var/lib/spam/profiles/default/current/tree/bin"

/* The login PATH (D-093 decision 11): HOME/.local/bin, then the system SPAM
 * profile's bin directory, then /bin. The user part is left out when `home` is
 * not absolute or contains ':' or a control character, so PATH never gains a
 * relative or split entry, and (owner answer d) when `home` is "/" or is not a
 * directory owned by `uid`: a no-follow stat of the home itself, where a home
 * that is missing or cannot be examined counts as not owned. Returns 0, or -1
 * (errno E2BIG) when `out` is too small. */
int auth_login_path(const char *home, uid_t uid, char *out, size_t size);

#ifdef SLOPPASSWD_TEST
/* Test-only privilege-drop failure injection (1 setgroups, 2 setgid, 3 setuid). */
void auth_test_fail_drop(int stage);
#endif

#endif
