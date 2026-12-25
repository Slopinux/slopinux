#ifndef SLOPAUTH_H
#define SLOPAUTH_H

/*
 * The public interface of slopauth, the library that getty, login, login-verify, passwd and
 * slopuser share (D-266, D-270). A program that uses it also links libslopcrypto.a and
 * libsloplibc.a.
 */

#include <pwd.h>
#include <shadow.h>
#include <stddef.h>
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

/* 1 for a valid name of an account or group: 1 to AUTH_NAME_MAX letters, digits, '.', '_' or
 * '-', and neither '.' nor '-' first. 0 for anything else, also NULL. */
int auth_valid_name(const char *name);

/* 1 when the password matches, 0 when it does not, -1 for a malformed hash. */
int auth_verify_password(const char *password, const char *hash);

/* Run one PBKDF2 derivation with a fixed salt: used for unknown accounts so they
 * take the same time as a wrong password. */
void auth_waste_time(const char *password);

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

/* A short terminal name for messages: "ttyS0" for /dev/ttyS0, "console" when the
 * link cannot be read. Never fails; the result is NUL-terminated. */
const char *auth_tty_label(char *buffer, size_t size);

/* The login PATH (D-093 decision 11): HOME/.local/bin, then the system SPAM
 * profile's bin directory, then /bin. The user part is left out when `home` is
 * not absolute or contains ':' or a control character, so PATH never gains a
 * relative or split entry, and (owner answer d) when `home` is "/" or is not a
 * directory owned by `uid`: a no-follow stat of the home itself, where a home
 * that is missing or cannot be examined counts as not owned. Returns 0, or -1
 * (errno E2BIG) when `out` is too small. */
int auth_login_path(const char *home, uid_t uid, char *out, size_t size);

/* Single-threaded login front ends only. Password must be a NUL-terminated
 * AUTH_PASSWORD_MAX+1 byte buffer. Consumes and wipes the full buffer before
 * recording failures. On success account borrows the passwd
 * lookup storage; copy it before the next lookup. Returns 1 or 0.
 * Pass NULL to reject accounts requiring a password change. Otherwise
 * on success, *change_required == 1 permits only passwd, never a session;
 * *change_required == 0 permits a normal session. */
int login_verify(const char *user, char password[static AUTH_PASSWORD_MAX+1],
                 struct passwd *account, int *change_required);
/* After reporting a generic rejection, before accepting another attempt. */
void login_failure_delay(void);

/*
 * Per-account policy for non-root passwd reauthentication
 * (issue #118, D-194).
 *
 * State is the root-owned, mode-0600 file /etc/.slopuser.attempts: a versioned
 * header followed by sorted "NAME FAILURES LAST_UNIX_TIME" lines. A separate
 * root-owned lock file /etc/.slopuser.attempts.lock serializes short state
 * updates with flock(2) and holds one byte-range record lock per account while
 * that account's verification is pending (so two concurrent verifications of
 * one account cannot both read the old failure count). PBKDF2 never runs while
 * the state lock is held.
 */

/* An in-progress allowed verification; holds the account's pending lock. */
struct auth_attempt {
    int lock_fd;
};

/*
 * Begin a verification for `name`: take the per-account pending lock, then
 * durably charge an allowed attempt before releasing the state lock.
 * Returns 1 when the account is in an active cooldown (the caller must not
 * run PBKDF2 and must not count the attempt), 0 when verification may proceed
 * (the pending lock stays held in `attempt` until finish), or -1 on
 * an unsafe/malformed state or lock failure (errno set; nothing is held).
 * It reads the wall clock after acquiring the pending lock, so a wait never
 * makes the time check stale.
 */
int auth_attempt_begin_now(const char *root, const char *name,
                           int allow_nonroot_owner,
                           struct auth_attempt *attempt);

/*
 * Finish an allowed attempt: retain the charge when `success` is 0, reset the
 * account when `success` is nonzero, persist the state, and release the
 * pending lock. Returns 0, or -1 (errno set; the lock is still released).
 * It reads the wall clock after acquiring the state lock.
 */
int auth_attempt_finish_now(const char *root, const char *name,
                            int allow_nonroot_owner, int success,
                            struct auth_attempt *attempt);

/* Check the lock and state before changing shadow, preserving all charges. */
int auth_attempt_validate(const char *root, const char *name, int allow_nonroot_owner);

/*
 * Clear the account's failure state after a successful password change. Takes
 * the account pending lock, validates the state, and writes it only if the
 * account had a record. Returns 0, or -1 on an unsafe/malformed state or
 * write failure.
 */
int auth_attempt_reset(const char *root, const char *name, int allow_nonroot_owner);

/* strerror(), except for the errors with which the attempt functions refuse a state. */
const char *auth_attempt_error_text(int error);

/* The writer of passwd, group and shadow (D-077, D-083). `root` is the directory of the files. */

/* strerror(), except that the EINVAL of a refused (invalid) database write is
 * explained as "refusing to write an invalid database: FILE:LINE: REASON" and the
 * ETIMEDOUT of a lock that stayed busy names the lock. */
const char *db_strerror(int error);
/* What db_lock() repaired before returning (D-083). */
struct db_recovery {
    unsigned long published; /* staged files of an interrupted change published now */
    int record_removed;      /* an intent record was found and removed */
    unsigned long removed;   /* stale temporary files removed */
};

/* Take the exclusive slopuser lock in `root`, waiting at most 10 seconds (ETIMEDOUT),
 * defer the blockable termination and job-control signals until db_unlock(), finish
 * an interrupted multi-file change and remove the temporary files an edit killed
 * earlier left behind (D-083).
 * `recovery` may be NULL. */
int db_lock(const char *root, struct db_recovery *recovery);
/* A shared lock for a read-only check, so a running edit is not reported as an
 * interrupted one. No lock file means no edit ever ran: 0 without a lock. */
int db_lock_shared(const char *root);
void db_unlock(void);
/* Report the files an interrupted edit left in `root` (call with a lock held). Returns
 * the number reported, or -1. */
typedef void (*db_leftover_fn)(void *context, const char *path, const char *reason);
long db_check_leftovers(const char *root, db_leftover_fn report, void *context);

/* A decimal number of digits only, at most `max`. Returns 0 or -1. */
int db_parse_uint(const char *text, unsigned long max, unsigned long *value);

int db_etc_path(char *out, size_t size, const char *root, const char *name);

int db_user_exists(const char *root, const char *name);
int db_add_user(const char *root, const char *name, uid_t uid, gid_t gid,
                const char *gecos, const char *home, const char *shell);
int db_del_user(const char *root, const char *name);
int db_add_group(const char *root, const char *name, gid_t gid);
int db_del_group(const char *root, const char *name);
int db_set_shadow(const char *root, const char *name, const char *hash);
int db_lock_user(const char *root, const char *name);
int db_unlock_user(const char *root, const char *name);
int db_next_uid(const char *root, uid_t *uid);
int db_next_gid(const char *root, gid_t *gid);

#endif
