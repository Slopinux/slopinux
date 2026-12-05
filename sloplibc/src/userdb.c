/*
 * User, group and shadow database lookups (Stage 6 #2a).
 *
 * The parsers read a whole file into a bounded heap buffer and split it in place.
 * Every line is checked for length, embedded NUL bytes, the exact number of fields,
 * user/group name syntax, numeric range and absolute home/shell paths. A malformed
 * entry anywhere in the file fails the lookup with EINVAL instead of being skipped:
 * a damaged identity database must not silently change who a name or uid maps to.
 *
 * Each database has its own static buffer, so a passwd result stays valid across a
 * group or shadow lookup; the next lookup in the same database invalidates it. The
 * process is single-threaded (D-013). A caller may pass a name that points into one of
 * these buffers: the lookup copies the name before replacing the buffer.
 */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <stddef.h>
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

static char *passwd_data;
static size_t passwd_size;
static char *group_data;
static size_t group_size;
static char *shadow_data;
static size_t shadow_size;
static struct passwd pw_entry;
static struct group gr_entry;
static char *gr_members[USERDB_MAX_MEMBERS + 1];
static char *gr_found_members[USERDB_MAX_MEMBERS + 1];
static struct spwd sp_entry;

/*
 * Read the whole regular file into *slot, NUL-terminated, replacing the previous
 * buffer. At most USERDB_MAX_FILE bytes. Non-regular files fail without blocking.
 */
static int load_file(const char *path, char **slot, size_t *slot_size,
                     int trusted)
{
    int fd;
    struct stat st;
    char *data = NULL;
    size_t cap = 0;
    size_t size = 0;
    int saved;

    if (path == NULL) {
        free(*slot);
        *slot = NULL;
        *slot_size = 0;
        errno = EINVAL;
        return -1;
    }

    /* Open before freeing: the internal path argument may alias the slot. O_NONBLOCK
     * keeps a FIFO without a writer from blocking before the regular-file check. */
    fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    free(*slot);
    *slot = NULL;
    *slot_size = 0;
    if (fd < 0)
        return -1;

    if (fstat(fd, &st) != 0)
        goto fail;
    if (!S_ISREG(st.st_mode)) {
        errno = S_ISDIR(st.st_mode) ? EISDIR : EINVAL;
        goto fail;
    }
    if (trusted && (st.st_uid != 0 || (st.st_mode & (S_IWGRP | S_IWOTH)) != 0 ||
                    st.st_nlink != 1)) {
        errno = EPERM;
        goto fail;
    }
    if (st.st_size > (off_t)USERDB_MAX_FILE) {
        errno = E2BIG;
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
                goto fail;
            }
            grown = realloc(data, newcap);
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
    free(data);
    errno = saved;
    return -1;
}

/*
 * Return 1 with the next line, 0 at end of file, -1 on a malformed or over-long line.
 * The newline and an optional preceding CR are replaced with NUL bytes.
 */
static int next_line(char **cursor, char **line, const char *base, size_t size)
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
        errno = EOVERFLOW;
        return -1;
    }
    if (memchr(start, '\0', length) != NULL) {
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

static int parse_passwd_line(char *line, struct passwd *entry)
{
    char *field[7];
    unsigned long uid;
    unsigned long gid;

    if (split_fields(line, field, 7) != 0)
        return -1;
    if (!valid_name(field[0]))
        return -1;
    if (parse_u32(field[2], USERDB_ID_MAX, &uid) != 0)
        return -1;
    if (parse_u32(field[3], USERDB_ID_MAX, &gid) != 0)
        return -1;
    if (!valid_path(field[5]) || !valid_path(field[6]))
        return -1;

    entry->pw_name = field[0];
    entry->pw_passwd = field[1];
    entry->pw_uid = (uid_t)uid;
    entry->pw_gid = (gid_t)gid;
    entry->pw_gecos = field[4];
    entry->pw_dir = field[5];
    entry->pw_shell = field[6];
    return 0;
}

static int parse_group_line(char *line, struct group *entry)
{
    char *field[4];
    unsigned long gid;
    char *member;
    size_t count = 0;

    if (split_fields(line, field, 4) != 0)
        return -1;
    if (!valid_name(field[0]))
        return -1;
    if (parse_u32(field[2], USERDB_ID_MAX, &gid) != 0)
        return -1;

    member = field[3];
    if (*member == '\0') {
        gr_members[0] = NULL;
    } else {
        for (;;) {
            char *comma = strchr(member, ',');

            if (comma != NULL)
                *comma = '\0';
            if (!valid_name(member))
                return -1;
            if (count == USERDB_MAX_MEMBERS)
                return -1;
            gr_members[count++] = member;
            if (comma == NULL)
                break;
            member = comma + 1;
        }
        gr_members[count] = NULL;
    }

    entry->gr_name = field[0];
    entry->gr_passwd = field[1];
    entry->gr_gid = (gid_t)gid;
    entry->gr_mem = gr_members;
    return 0;
}

static int parse_shadow_line(char *line, struct spwd *entry)
{
    char *field[9];
    long values[7];
    size_t i;

    if (split_fields(line, field, 9) != 0)
        return -1;
    if (!valid_name(field[0]))
        return -1;
    for (i = 0; i < 7; i++) {
        if (parse_shadow_long(field[i + 2], &values[i]) != 0)
            return -1;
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
    return 0;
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

struct passwd *slop_getpwnam_file(const char *path, const char *name)
{
    char lookup[USERDB_NAME_MAX + 1];
    char *cursor;
    char *line;
    struct passwd found;
    int have = 0;
    int saved_errno = errno;

    if (copy_lookup_name(name, lookup) != 0)
        return NULL;
    if (!valid_name(lookup)) {
        errno = EINVAL;
        return NULL;
    }
    if (load_file(path, &passwd_data, &passwd_size, 0) != 0)
        return NULL;

    cursor = passwd_data;
    for (;;) {
        int status = next_line(&cursor, &line, passwd_data, passwd_size);

        if (status < 0)
            return NULL;
        if (status == 0)
            break;
        if (is_ignored_line(line))
            continue;
        if (parse_passwd_line(line, &pw_entry) != 0) {
            errno = EINVAL;
            return NULL;
        }
        if (!have && strcmp(pw_entry.pw_name, lookup) == 0) {
            found = pw_entry;
            have = 1;
        }
    }
    if (!have) {
        /* POSIX: no entry is not an error; errno keeps the caller's value. */
        errno = saved_errno;
        return NULL;
    }
    pw_entry = found;
    return &pw_entry;
}

struct passwd *slop_getpwuid_file(const char *path, uid_t uid)
{
    char *cursor;
    char *line;
    struct passwd found;
    int have = 0;
    int saved_errno = errno;

    if (load_file(path, &passwd_data, &passwd_size, 0) != 0)
        return NULL;

    cursor = passwd_data;
    for (;;) {
        int status = next_line(&cursor, &line, passwd_data, passwd_size);

        if (status < 0)
            return NULL;
        if (status == 0)
            break;
        if (is_ignored_line(line))
            continue;
        if (parse_passwd_line(line, &pw_entry) != 0) {
            errno = EINVAL;
            return NULL;
        }
        if (!have && pw_entry.pw_uid == uid) {
            found = pw_entry;
            have = 1;
        }
    }
    if (!have) {
        /* POSIX: no entry is not an error; errno keeps the caller's value. */
        errno = saved_errno;
        return NULL;
    }
    pw_entry = found;
    return &pw_entry;
}

struct group *slop_getgrnam_file(const char *path, const char *name)
{
    char lookup[USERDB_NAME_MAX + 1];
    char *cursor;
    char *line;
    struct group found;
    int have = 0;
    int saved_errno = errno;

    if (copy_lookup_name(name, lookup) != 0)
        return NULL;
    if (!valid_name(lookup)) {
        errno = EINVAL;
        return NULL;
    }
    if (load_file(path, &group_data, &group_size, 0) != 0)
        return NULL;

    cursor = group_data;
    for (;;) {
        int status = next_line(&cursor, &line, group_data, group_size);

        if (status < 0)
            return NULL;
        if (status == 0)
            break;
        if (is_ignored_line(line))
            continue;
        if (parse_group_line(line, &gr_entry) != 0) {
            errno = EINVAL;
            return NULL;
        }
        if (!have && strcmp(gr_entry.gr_name, lookup) == 0) {
            size_t i;

            for (i = 0; gr_members[i] != NULL; i++)
                gr_found_members[i] = gr_members[i];
            gr_found_members[i] = NULL;
            found = gr_entry;
            found.gr_mem = gr_found_members;
            have = 1;
        }
    }
    if (!have) {
        /* POSIX: no entry is not an error; errno keeps the caller's value. */
        errno = saved_errno;
        return NULL;
    }
    gr_entry = found;
    gr_entry.gr_mem = gr_found_members;
    return &gr_entry;
}

struct group *slop_getgrgid_file(const char *path, gid_t gid)
{
    char *cursor;
    char *line;
    struct group found;
    int have = 0;
    int saved_errno = errno;

    if (load_file(path, &group_data, &group_size, 0) != 0)
        return NULL;

    cursor = group_data;
    for (;;) {
        int status = next_line(&cursor, &line, group_data, group_size);

        if (status < 0)
            return NULL;
        if (status == 0)
            break;
        if (is_ignored_line(line))
            continue;
        if (parse_group_line(line, &gr_entry) != 0) {
            errno = EINVAL;
            return NULL;
        }
        if (!have && gr_entry.gr_gid == gid) {
            size_t i;

            for (i = 0; gr_members[i] != NULL; i++)
                gr_found_members[i] = gr_members[i];
            gr_found_members[i] = NULL;
            found = gr_entry;
            found.gr_mem = gr_found_members;
            have = 1;
        }
    }
    if (!have) {
        /* POSIX: no entry is not an error; errno keeps the caller's value. */
        errno = saved_errno;
        return NULL;
    }
    gr_entry = found;
    gr_entry.gr_mem = gr_found_members;
    return &gr_entry;
}

static int grouplist(const char *path, const char *user, gid_t base,
                     gid_t *list, int max, int trusted)
{
    char lookup[USERDB_NAME_MAX + 1];
    char *cursor;
    char *line;
    int count = 0;

    if (user == NULL || list == NULL || max <= 0) {
        errno = EINVAL;
        return -1;
    }
    if (copy_lookup_name(user, lookup) != 0)
        return -1;
    if (!valid_name(lookup)) {
        errno = EINVAL;
        return -1;
    }
    if (load_file(path, &group_data, &group_size, trusted) != 0)
        return -1;

    list[count++] = base;
    cursor = group_data;
    for (;;) {
        int status = next_line(&cursor, &line, group_data, group_size);
        size_t i;
        int found = 0;
        int duplicate = 0;

        if (status < 0)
            return -1;
        if (status == 0)
            break;
        if (is_ignored_line(line))
            continue;
        if (parse_group_line(line, &gr_entry) != 0) {
            errno = EINVAL;
            return -1;
        }
        for (i = 0; gr_entry.gr_mem[i] != NULL; i++) {
            if (strcmp(gr_entry.gr_mem[i], lookup) == 0) {
                found = 1;
                break;
            }
        }
        if (!found)
            continue;
        for (i = 0; i < (size_t)count; i++) {
            if (list[i] == gr_entry.gr_gid) {
                duplicate = 1;
                break;
            }
        }
        if (duplicate)
            continue;
        if (count == max) {
            errno = E2BIG;
            return -1;
        }
        list[count++] = gr_entry.gr_gid;
    }
    return count;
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

struct spwd *slop_getspnam_file(const char *path, const char *name)
{
    char lookup[USERDB_NAME_MAX + 1];
    char *cursor;
    char *line;
    struct spwd found;
    int have = 0;
    int saved_errno = errno;

    if (copy_lookup_name(name, lookup) != 0)
        return NULL;
    if (!valid_name(lookup)) {
        errno = EINVAL;
        return NULL;
    }
    if (load_file(path, &shadow_data, &shadow_size, 0) != 0)
        return NULL;

    cursor = shadow_data;
    for (;;) {
        int status = next_line(&cursor, &line, shadow_data, shadow_size);

        if (status < 0)
            return NULL;
        if (status == 0)
            break;
        if (is_ignored_line(line))
            continue;
        if (parse_shadow_line(line, &sp_entry) != 0) {
            errno = EINVAL;
            return NULL;
        }
        if (!have && strcmp(sp_entry.sp_namp, lookup) == 0) {
            found = sp_entry;
            have = 1;
        }
    }
    if (!have) {
        /* POSIX: no entry is not an error; errno keeps the caller's value. */
        errno = saved_errno;
        return NULL;
    }
    sp_entry = found;
    return &sp_entry;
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
