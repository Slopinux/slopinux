/*
 * User, group and shadow database lookups (Stage 6 #2a).
 *
 * The parsers read a whole file into a bounded heap buffer and split it in place.
 * Every line is checked for length, embedded NUL bytes, the exact number of fields,
 * user/group name syntax, numeric range and absolute home/shell paths. A malformed
 * entry anywhere in the file fails the lookup with EINVAL instead of being skipped:
 * a damaged identity database must not silently change who a name or uid maps to.
 * The location and reason of the first problem are kept for slop_userdb_error();
 * the library itself never prints (D-077).
 *
 * A lookup that finds nothing returns NULL and leaves errno unchanged (POSIX,
 * D-075); only a real failure sets errno.
 *
 * Trusted mode (D-076): a process whose effective uid is 0, or one that called
 * slop_userdb_require_trusted(), reads a database only if the opened file (fstat on
 * the descriptor, not the path) is owned by the trusted owner (root), is not
 * writable by group or others, has exactly one hard link and, for shadow, grants no
 * access at all to group or others. A refused file fails with EPERM, never as "not
 * found". The containing directory and a symlink in the path are not checked here.
 *
 * Each thread owns a buffer per database (D-161). A caller may pass a name
 * from one of these buffers: the lookup copies it before replacing the buffer.
 */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <slopuserdb.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "userdb.h"

#define USERDB_MAX_FILE (1024UL * 1024UL)
#define USERDB_MAX_LINE 4096UL
#define USERDB_MAX_MEMBERS 256
#define USERDB_MAX_GROUPS 256
#define USERDB_ID_MAX 4294967294UL
#define USERDB_SHADOW_MAX 2147483647UL
#define USERDB_NAME_MAX 256
#define USERDB_PATH_MAX 256

static _Thread_local struct passwd pw_entry;
static _Thread_local struct group gr_entry;
static _Thread_local char *gr_members[USERDB_MAX_MEMBERS + 1];
static _Thread_local char *gr_found_members[USERDB_MAX_MEMBERS + 1];
static _Thread_local struct spwd sp_entry;

/* One process-wide atomic snapshot: bit 32 means enabled, low 32 bits
 * hold the owner. Every uid_t, including zero, is representable. */
#define TRUST_ENABLED (1UL << 32)
static unsigned long trust_policy;

/* The last failure, for slop_userdb_error(). `reason` is a fixed string or NULL,
 * in which case the text for `error` is used. */
static _Thread_local struct {
    int set;
    unsigned long line;
    const char *reason;
    int error;
    char path[USERDB_PATH_MAX];
} last_failure;

static void forget_failure(void)
{
    last_failure.set = 0;
}

/* Record a failure in `path` and set errno to `error`. The path is copied (and
 * truncated if needed) because it may point into a buffer the next load frees. */
static void record_failure(const char *path, unsigned long line, const char *reason,
                           int error)
{
    size_t length = path == NULL ? 0 : strlen(path);

    if (length >= sizeof last_failure.path)
        length = sizeof last_failure.path - 1;
    if (length > 0)
        memcpy(last_failure.path, path, length);
    last_failure.path[length] = '\0';
    last_failure.set = 1;
    last_failure.line = line;
    last_failure.reason = reason;
    last_failure.error = error;
    errno = error;
}

int slop_userdb_error(char *buffer, size_t size)
{
    const char *reason;
    int length;

    if (buffer == NULL || size == 0) {
        errno = EINVAL;
        return -1;
    }
    buffer[0] = '\0';
    if (!last_failure.set)
        return -1;
    reason = last_failure.reason != NULL ? last_failure.reason
                                         : strerror(last_failure.error);
    if (last_failure.line > 0)
        length = snprintf(buffer, size, "%s:%lu: %s", last_failure.path,
                          last_failure.line, reason);
    else
        length = snprintf(buffer, size, "%s: %s", last_failure.path, reason);
    if (length < 0) {
        buffer[0] = '\0';
        return -1;
    }
    return 0;
}

/* Copy a database path for failure records; `path` may alias a buffer that the next
 * load frees, and an over-long path is truncated. */
static void copy_path(char *where, const char *path)
{
    size_t length;

    if (path == NULL)
        path = "(null)";
    length = strlen(path);
    if (length >= USERDB_PATH_MAX)
        length = USERDB_PATH_MAX - 1;
    memcpy(where, path, length);
    where[length] = '\0';
}

int slop_userdb_require_trusted(uid_t owner)
{
    /* A privileged process always trusts only root's files; a relaxed owner can only
     * ever apply to an unprivileged (test) process. */
    if (geteuid() == 0 && owner != 0) {
        errno = EPERM;
        return -1;
    }
    __atomic_store_n(&trust_policy, TRUST_ENABLED | owner, __ATOMIC_RELEASE);
    return 0;
}

/* Return 1 with the required owner when the trust check applies to this load. */
static int trust_mode(int forced, uid_t *owner)
{
    if (geteuid() == 0) {
        *owner = 0;
        return 1;
    }
    unsigned long policy = __atomic_load_n(&trust_policy, __ATOMIC_ACQUIRE);
    if (policy & TRUST_ENABLED) {
        *owner = (uid_t)policy;
        return 1;
    }
    *owner = 0;
    return forced;
}

/* NULL when the opened file may be trusted, otherwise the reason it may not. */
static const char *trust_problem(int kind, const struct stat *st, uid_t owner)
{
    if (st->st_uid != owner)
        return owner == 0 ? "untrusted file: not owned by root"
                          : "untrusted file: not owned by the trusted owner";
    if ((st->st_mode & (S_IWGRP | S_IWOTH)) != 0)
        return "untrusted file: writable by group or others";
    if (kind == SLOP_USERDB_SHADOW && (st->st_mode & (S_IRWXG | S_IRWXO)) != 0)
        return "untrusted file: shadow is accessible by group or others";
    if (st->st_nlink != 1)
        return "untrusted file: more than one hard link";
    return NULL;
}

static void discard(int kind, char *data, size_t size)
{
    if (kind == SLOP_USERDB_SHADOW)
        slop_shadow_free(data, size);
    else
        free(data);
}

/*
 * Read the whole regular file into *slot, NUL-terminated, replacing the previous
 * buffer. At most USERDB_MAX_FILE bytes. Non-regular files fail without blocking.
 * `where` is the copy of the path used in the failure record. `forced` applies the
 * trust check even to an unprivileged process (initgroups).
 */
static int load_file(int kind, const char *path, const char *where, char **slot,
                     size_t *slot_size, int forced)
{
    uid_t owner;
    int fd;
    struct stat st;
    char *data = NULL;
    size_t cap = 0;
    size_t size = 0;
    const char *reason = NULL;
    int saved;

    if (path == NULL) {
        discard(kind, *slot, *slot_size);
        *slot = NULL;
        *slot_size = 0;
        record_failure(where, 0, "no database path", EINVAL);
        return -1;
    }

    /* Open before freeing: the internal path argument may alias the slot. O_NONBLOCK
     * keeps a FIFO without a writer from blocking before the regular-file check. */
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    discard(kind, *slot, *slot_size);
    *slot = NULL;
    *slot_size = 0;
    if (fd < 0) {
        record_failure(where, 0, NULL, errno);
        return -1;
    }

    if (fstat(fd, &st) != 0)
        goto fail;
    if (!S_ISREG(st.st_mode)) {
        if (S_ISDIR(st.st_mode)) {
            errno = EISDIR;
        } else {
            errno = EINVAL;
            reason = "not a regular file";
        }
        goto fail;
    }
    if (trust_mode(forced, &owner)) {
        reason = trust_problem(kind, &st, owner);
        if (reason != NULL) {
            errno = EPERM;
            goto fail;
        }
    }
    if (st.st_size > (off_t)USERDB_MAX_FILE) {
        errno = E2BIG;
        reason = "larger than 1 MiB";
        goto fail;
    }

    for (;;) {
        ssize_t got;

        if (size + 1 >= cap) {
            size_t newcap = cap == 0 ? 4096 : cap * 2;
            char *grown;

            if (newcap > USERDB_MAX_FILE + 2)
                newcap = USERDB_MAX_FILE + 2;
            if (newcap <= cap) {
                errno = E2BIG;
                reason = "larger than 1 MiB";
                goto fail;
            }
            /* realloc may release the old allocation before we can wipe it. */
            if (kind == SLOP_USERDB_SHADOW) {
                grown = malloc(newcap);
                if (grown != NULL && data != NULL) {
                    memcpy(grown, data, size);
                    slop_shadow_free(data, size);
                }
            } else {
                grown = realloc(data, newcap);
            }
            if (grown == NULL)
                goto fail;
            data = grown;
            cap = newcap;
        }

        got = read(fd, data + size, cap - size - 1);
        if (got < 0) {
            if (errno == EINTR)
                continue;
            goto fail;
        }
        if (got == 0)
            break;
        size += (size_t)got;
        if (size > USERDB_MAX_FILE) {
            errno = E2BIG;
            reason = "larger than 1 MiB";
            goto fail;
        }
    }

    if (close(fd) != 0) {
        fd = -1;
        goto fail;
    }
    fd = -1;
    data[size] = '\0';
    *slot = data;
    *slot_size = size;
    return 0;

fail:
    saved = errno;
    if (fd >= 0)
        (void)close(fd);
    discard(kind, data, size);
    record_failure(where, 0, reason, saved);
    return -1;
}

/*
 * Return 1 with the next line, 0 at end of file, -1 on a malformed or over-long line
 * with errno and *reason set. The newline and an optional preceding CR are replaced
 * with NUL bytes.
 */
static int next_line(char **cursor, char **line, const char *base, size_t size,
                     const char **reason)
{
    char *start = *cursor;
    char *end;
    size_t length;

    if (start == NULL || start < base || start >= base + size)
        return 0;

    end = memchr(start, '\n', size - (size_t)(start - base));
    if (end != NULL) {
        length = (size_t)(end - start);
        *cursor = end + 1;
    } else {
        length = size - (size_t)(start - base);
        *cursor = (char *)base + size;
    }

    if (length > USERDB_MAX_LINE) {
        *reason = "line longer than 4096 bytes";
        errno = EOVERFLOW;
        return -1;
    }
    if (memchr(start, '\0', length) != NULL) {
        *reason = "NUL byte in line";
        errno = EINVAL;
        return -1;
    }
    start[length] = '\0';
    if (length > 0 && start[length - 1] == '\r')
        start[length - 1] = '\0';
    *line = start;
    return 1;
}

/* Split exactly `count` colon-separated fields. Returns 0 or -1. */
static int split_fields(char *line, char **fields, size_t count)
{
    size_t n = 0;
    char *p = line;

    for (;;) {
        if (n == count)
            return -1;
        fields[n++] = p;
        p = strchr(p, ':');
        if (p == NULL)
            break;
        *p++ = '\0';
    }
    return n == count ? 0 : -1;
}

/* Conservative account name: 1..256 bytes of letters, digits, '.', '_' or '-'. */
static int valid_name(const char *name)
{
    size_t i;
    size_t length = strlen(name);

    if (length == 0 || length > USERDB_NAME_MAX)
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

/* A home or shell field is empty or an absolute path without control/.. components. */
static int valid_path(const char *path)
{
    size_t i;
    size_t length = strlen(path);

    if (length == 0)
        return 1;
    if (path[0] != '/')
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)path[i];

        if (c < 0x20 || c == 0x7f)
            return 0;
    }
    if (strstr(path, "/../") != NULL)
        return 0;
    if (length >= 3 && strcmp(path + length - 3, "/..") == 0)
        return 0;
    return 1;
}

/* Parse a non-empty decimal value no greater than `max`. Returns 0 or -1. */
static int parse_u32(const char *text, unsigned long max, unsigned long *out)
{
    unsigned long value = 0;

    if (*text == '\0')
        return -1;
    for (; *text != '\0'; text++) {
        unsigned long digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned long)(*text - '0');
        if (value > (max - digit) / 10)
            return -1;
        value = value * 10 + digit;
    }
    *out = value;
    return 0;
}

/* Shadow day fields: empty means -1; otherwise 0..2147483647 or the literal -1. */
static int parse_shadow_long(const char *text, long *out)
{
    unsigned long value = 0;
    int negative = 0;

    if (*text == '\0') {
        *out = -1;
        return 0;
    }
    if (*text == '-') {
        negative = 1;
        text++;
        if (*text == '\0')
            return -1;
    }
    if (parse_u32(text, USERDB_SHADOW_MAX, &value) != 0)
        return -1;
    if (negative) {
        if (value != 1)
            return -1;
        *out = -1;
        return 0;
    }
    *out = (long)value;
    return 0;
}

/* The line parsers return NULL for a valid entry or a fixed reason for the record. */
static const char *parse_passwd_line(char *line, struct passwd *entry)
{
    char *field[7];
    unsigned long uid;
    unsigned long gid;

    if (split_fields(line, field, 7) != 0)
        return "expected 7 colon-separated fields";
    if (!valid_name(field[0]))
        return "invalid user name";
    if (parse_u32(field[2], USERDB_ID_MAX, &uid) != 0)
        return "invalid uid";
    if (parse_u32(field[3], USERDB_ID_MAX, &gid) != 0)
        return "invalid gid";
    if (!valid_path(field[5]))
        return "invalid home directory";
    if (!valid_path(field[6]))
        return "invalid shell";

    entry->pw_name = field[0];
    entry->pw_passwd = field[1];
    entry->pw_uid = (uid_t)uid;
    entry->pw_gid = (gid_t)gid;
    entry->pw_gecos = field[4];
    entry->pw_dir = field[5];
    entry->pw_shell = field[6];
    return NULL;
}

/* `members` has room for USERDB_MAX_MEMBERS names and the terminating NULL. */
static const char *parse_group_line(char *line, struct group *entry, char **members)
{
    char *field[4];
    unsigned long gid;
    char *member;
    size_t count = 0;

    if (split_fields(line, field, 4) != 0)
        return "expected 4 colon-separated fields";
    if (!valid_name(field[0]))
        return "invalid group name";
    if (parse_u32(field[2], USERDB_ID_MAX, &gid) != 0)
        return "invalid gid";

    member = field[3];
    if (*member == '\0') {
        members[0] = NULL;
    } else {
        for (;;) {
            char *comma = strchr(member, ',');

            if (comma != NULL)
                *comma = '\0';
            if (!valid_name(member))
                return "invalid member name";
            if (count == USERDB_MAX_MEMBERS)
                return "more than 256 members";
            members[count++] = member;
            if (comma == NULL)
                break;
            member = comma + 1;
        }
        members[count] = NULL;
    }

    entry->gr_name = field[0];
    entry->gr_passwd = field[1];
    entry->gr_gid = (gid_t)gid;
    entry->gr_mem = members;
    return NULL;
}

static const char *parse_shadow_line(char *line, struct spwd *entry)
{
    static const char *const day_fields[7] = {
        "invalid last-change day", "invalid minimum age", "invalid maximum age",
        "invalid warning period", "invalid inactivity period", "invalid expiry day",
        "invalid flag field"
    };
    char *field[9];
    long values[7];
    size_t i;

    if (split_fields(line, field, 9) != 0)
        return "expected 9 colon-separated fields";
    if (!valid_name(field[0]))
        return "invalid user name";
    for (i = 0; i < 7; i++) {
        if (parse_shadow_long(field[i + 2], &values[i]) != 0)
            return day_fields[i];
    }

    entry->sp_namp = field[0];
    entry->sp_pwdp = field[1];
    entry->sp_lstchg = values[0];
    entry->sp_min = values[1];
    entry->sp_max = values[2];
    entry->sp_warn = values[3];
    entry->sp_inact = values[4];
    entry->sp_expire = values[5];
    entry->sp_flag = values[6];
    return NULL;
}

static int is_ignored_line(const char *line)
{
    return line[0] == '\0' || line[0] == '#';
}

/* Copy a lookup name before load_file() can free a buffer it may point into. */
static int copy_lookup_name(const char *name, char *buffer)
{
    size_t length;

    if (name == NULL) {
        errno = EINVAL;
        return -1;
    }
    length = strlen(name);
    if (length == 0 || length > USERDB_NAME_MAX) {
        errno = EINVAL;
        return -1;
    }
    memcpy(buffer, name, length + 1);
    return 0;
}

/*
 * Lookup names are checked before any file is read: a name the parser would reject
 * cannot be in a valid database. Records the failure against `path`.
 */
static int prepare_lookup_name(const char *path, const char *name, char *buffer)
{
    if (copy_lookup_name(name, buffer) != 0 || !valid_name(buffer)) {
        record_failure(path, 0, "invalid lookup name", EINVAL);
        return -1;
    }
    return 0;
}

/*
 * One parsed entry is in the database's thread-local entry (pw_entry, gr_entry with
 * gr_members, sp_entry) while the visitor runs. A visitor returns 0 to continue or -1
 * with errno set to fail the scan.
 */
typedef int (*visit_fn)(void *context);

/*
 * Load `path` into the buffer of database `kind` and parse every line. Fails on the
 * first malformed line, recording its 1-based number: a damaged file is never used,
 * even when the wanted entry comes before the damage.
 */
static int scan_database(int kind, const char *path, int forced, visit_fn visit,
                         void *context)
{
    char where[USERDB_PATH_MAX];
    char **slot;
    size_t size = 0;
    char *cursor;
    char *line;
    unsigned long number = 0;

    switch (kind) {
    case SLOP_USERDB_PASSWD:
        slot = &slop_userdb_buffers.passwd;
        break;
    case SLOP_USERDB_GROUP:
        slot = &slop_userdb_buffers.group;
        break;
    default:
        slot = &slop_userdb_buffers.shadow;
        size = slop_userdb_buffers.shadow_size;
        slop_userdb_buffers.shadow_size = 0;
        break;
    }
    /* `path` may alias *slot, which load_file() replaces: records use the copy. */
    copy_path(where, path);
    if (load_file(kind, path, where, slot, &size, forced) != 0)
        return -1;
    if (kind == SLOP_USERDB_SHADOW)
        slop_userdb_buffers.shadow_size = size;

    cursor = *slot;
    for (;;) {
        const char *reason = NULL;
        int status = next_line(&cursor, &line, *slot, size, &reason);

        if (status == 0)
            break;
        number++;
        if (status < 0) {
            record_failure(where, number, reason, errno);
            return -1;
        }
        if (is_ignored_line(line))
            continue;
        if (kind == SLOP_USERDB_PASSWD)
            reason = parse_passwd_line(line, &pw_entry);
        else if (kind == SLOP_USERDB_GROUP)
            reason = parse_group_line(line, &gr_entry, gr_members);
        else
            reason = parse_shadow_line(line, &sp_entry);
        if (reason != NULL) {
            record_failure(where, number, reason, EINVAL);
            return -1;
        }
        if (visit(context) != 0) {
            record_failure(where, 0, NULL, errno);
            return -1;
        }
    }
    return 0;
}

struct passwd_match {
    const char *name;
    uid_t uid;
    int by_uid;
    int have;
    struct passwd found;
};

static int visit_passwd(void *context)
{
    struct passwd_match *match = context;

    if (!match->have &&
        (match->by_uid ? pw_entry.pw_uid == match->uid
                       : strcmp(pw_entry.pw_name, match->name) == 0)) {
        match->found = pw_entry;
        match->have = 1;
    }
    return 0;
}

struct group_match {
    const char *name;
    gid_t gid;
    int by_gid;
    int have;
    struct group found;
};

static int visit_group(void *context)
{
    struct group_match *match = context;

    if (!match->have &&
        (match->by_gid ? gr_entry.gr_gid == match->gid
                       : strcmp(gr_entry.gr_name, match->name) == 0)) {
        size_t i;

        /* gr_members is rewritten for every line; keep the match's own copy. */
        for (i = 0; gr_members[i] != NULL; i++)
            gr_found_members[i] = gr_members[i];
        gr_found_members[i] = NULL;
        match->found = gr_entry;
        match->found.gr_mem = gr_found_members;
        match->have = 1;
    }
    return 0;
}

struct shadow_match {
    const char *name;
    int have;
    struct spwd found;
};

static int visit_shadow(void *context)
{
    struct shadow_match *match = context;

    if (!match->have && strcmp(sp_entry.sp_namp, match->name) == 0) {
        match->found = sp_entry;
        match->have = 1;
    }
    return 0;
}

static struct passwd *passwd_lookup(const char *path, struct passwd_match *match)
{
    int saved_errno = errno;

    if (scan_database(SLOP_USERDB_PASSWD, path, 0, visit_passwd, match) != 0)
        return NULL;
    if (!match->have) {
        /* POSIX: no entry is not an error; errno keeps the caller's value. */
        errno = saved_errno;
        return NULL;
    }
    pw_entry = match->found;
    return &pw_entry;
}

struct passwd *slop_getpwnam_file(const char *path, const char *name)
{
    char lookup[USERDB_NAME_MAX + 1];
    struct passwd_match match;

    forget_failure();
    if (prepare_lookup_name(path, name, lookup) != 0)
        return NULL;
    memset(&match, 0, sizeof match);
    match.name = lookup;
    return passwd_lookup(path, &match);
}

struct passwd *slop_getpwuid_file(const char *path, uid_t uid)
{
    struct passwd_match match;

    forget_failure();
    memset(&match, 0, sizeof match);
    match.uid = uid;
    match.by_uid = 1;
    return passwd_lookup(path, &match);
}

static struct group *group_lookup(const char *path, struct group_match *match)
{
    int saved_errno = errno;

    if (scan_database(SLOP_USERDB_GROUP, path, 0, visit_group, match) != 0)
        return NULL;
    if (!match->have) {
        errno = saved_errno;
        return NULL;
    }
    gr_entry = match->found;
    gr_entry.gr_mem = gr_found_members;
    return &gr_entry;
}

struct group *slop_getgrnam_file(const char *path, const char *name)
{
    char lookup[USERDB_NAME_MAX + 1];
    struct group_match match;

    forget_failure();
    if (prepare_lookup_name(path, name, lookup) != 0)
        return NULL;
    memset(&match, 0, sizeof match);
    match.name = lookup;
    return group_lookup(path, &match);
}

struct group *slop_getgrgid_file(const char *path, gid_t gid)
{
    struct group_match match;

    forget_failure();
    memset(&match, 0, sizeof match);
    match.gid = gid;
    match.by_gid = 1;
    return group_lookup(path, &match);
}

struct spwd *slop_getspnam_file(const char *path, const char *name)
{
    char lookup[USERDB_NAME_MAX + 1];
    struct shadow_match match;
    int saved_errno = errno;

    forget_failure();
    if (prepare_lookup_name(path, name, lookup) != 0)
        return NULL;
    memset(&match, 0, sizeof match);
    match.name = lookup;
    if (scan_database(SLOP_USERDB_SHADOW, path, 0, visit_shadow, &match) != 0)
        return NULL;
    if (!match.have) {
        errno = saved_errno;
        return NULL;
    }
    sp_entry = match.found;
    return &sp_entry;
}

struct grouplist_state {
    const char *user;
    gid_t *list;
    int max;
    int count;
};

static int visit_grouplist(void *context)
{
    struct grouplist_state *state = context;
    size_t i;
    int found = 0;

    for (i = 0; gr_entry.gr_mem[i] != NULL; i++) {
        if (strcmp(gr_entry.gr_mem[i], state->user) == 0) {
            found = 1;
            break;
        }
    }
    if (!found)
        return 0;
    for (i = 0; i < (size_t)state->count; i++) {
        if (state->list[i] == gr_entry.gr_gid)
            return 0;
    }
    if (state->count == state->max) {
        errno = E2BIG;
        return -1;
    }
    state->list[state->count++] = gr_entry.gr_gid;
    return 0;
}

static int grouplist(const char *path, const char *user, gid_t base,
                     gid_t *list, int max, int forced)
{
    char lookup[USERDB_NAME_MAX + 1];
    struct grouplist_state state;

    forget_failure();
    if (user == NULL || list == NULL || max <= 0) {
        record_failure(path, 0, "invalid argument", EINVAL);
        return -1;
    }
    if (prepare_lookup_name(path, user, lookup) != 0)
        return -1;
    state.user = lookup;
    state.list = list;
    state.max = max;
    state.count = 0;
    list[state.count++] = base;
    if (scan_database(SLOP_USERDB_GROUP, path, forced, visit_grouplist, &state) != 0)
        return -1;
    return state.count;
}

int slop_getgrouplist_file(const char *path, const char *user, gid_t base,
                           gid_t *list, int max)
{
    return grouplist(path, user, base, list, max, 0);
}

int slop_getgrouplist_checked_file(const char *path, const char *user, gid_t base,
                                   gid_t *list, int max)
{
    return grouplist(path, user, base, list, max, 1);
}

struct passwd *getpwnam(const char *name)
{
    return slop_getpwnam_file("/etc/passwd", name);
}

struct passwd *getpwuid(uid_t uid)
{
    return slop_getpwuid_file("/etc/passwd", uid);
}

struct group *getgrnam(const char *name)
{
    return slop_getgrnam_file("/etc/group", name);
}

struct group *getgrgid(gid_t gid)
{
    return slop_getgrgid_file("/etc/group", gid);
}

struct spwd *getspnam(const char *name)
{
    return slop_getspnam_file("/etc/shadow", name);
}

int slop_initgroups_file(const char *path, const char *user, gid_t group)
{
    gid_t list[USERDB_MAX_GROUPS];
    int count;

    if (user == NULL || user[0] == '\0') {
        errno = EINVAL;
        return -1;
    }
    count = slop_getgrouplist_checked_file(path, user, group, list,
                                           USERDB_MAX_GROUPS);
    if (count < 0)
        return -1;
    return setgroups((size_t)count, list);
}

int initgroups(const char *user, gid_t group)
{
    return slop_initgroups_file("/etc/group", user, group);
}

/*
 * Validate a private, writable copy of a whole file with the lookups' own line
 * splitter and parsers, but check and report every line. Local entries keep the
 * lookups' thread-local results intact.
 */
static long validate_buffer(int kind, const char *where, char *data, size_t length,
                            slop_userdb_report_fn report, void *context)
{
    char *members[USERDB_MAX_MEMBERS + 1];
    struct passwd pw;
    struct group gr;
    struct spwd sp;
    char *cursor = data;
    char *line = NULL;
    unsigned long number = 0;
    long problems = 0;

    for (;;) {
        const char *reason = NULL;
        int error = EINVAL;
        int status = next_line(&cursor, &line, data, length, &reason);

        if (status == 0)
            break;
        number++;
        if (status < 0)
            error = errno;
        else if (is_ignored_line(line))
            continue;
        else if (kind == SLOP_USERDB_PASSWD)
            reason = parse_passwd_line(line, &pw);
        else if (kind == SLOP_USERDB_GROUP)
            reason = parse_group_line(line, &gr, members);
        else
            reason = parse_shadow_line(line, &sp);
        if (reason == NULL)
            continue;
        if (problems == 0)
            record_failure(where, number, reason, error);
        problems++;
        if (report != NULL)
            report(context, where, number, reason);
    }
    return problems;
}

static int valid_kind(int kind)
{
    return kind == SLOP_USERDB_PASSWD || kind == SLOP_USERDB_GROUP ||
           kind == SLOP_USERDB_SHADOW;
}

long slop_userdb_validate(int kind, const char *path, const char *data, size_t length,
                          slop_userdb_report_fn report, void *context)
{
    char where[USERDB_PATH_MAX];
    char *copy;
    long problems;

    forget_failure();
    copy_path(where, path);
    if (!valid_kind(kind) || (data == NULL && length > 0)) {
        errno = EINVAL;
        return -1;
    }
    if (length > USERDB_MAX_FILE) {
        record_failure(where, 0, "larger than 1 MiB", E2BIG);
        if (report != NULL)
            report(context, where, 0, "larger than 1 MiB");
        return 1;
    }
    copy = malloc(length + 1);
    if (copy == NULL)
        return -1;
    if (length > 0)
        memcpy(copy, data, length);
    copy[length] = '\0';
    problems = validate_buffer(kind, where, copy, length, report, context);
    discard(kind, copy, length);
    return problems;
}

long slop_userdb_check_file(int kind, const char *path,
                            slop_userdb_report_fn report, void *context)
{
    char where[USERDB_PATH_MAX];
    char *data = NULL;
    size_t size = 0;
    long problems;

    forget_failure();
    copy_path(where, path);
    if (!valid_kind(kind) || path == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (load_file(kind, path, where, &data, &size, 0) != 0) {
        if (last_failure.error == ENOMEM)
            return -1;
        if (report != NULL)
            report(context, where, 0,
                   last_failure.reason != NULL ? last_failure.reason
                                               : strerror(last_failure.error));
        return 1;
    }
    problems = validate_buffer(kind, where, data, size, report, context);
    discard(kind, data, size);
    return problems;
}
