/*
 * User, group and shadow database lookups (Stage 6 #2).
 *
 * The parsers read the whole file into a bounded heap buffer and split it in place.
 * Every line is checked for length, embedded NUL bytes, the exact number of fields,
 * user/group name syntax, numeric range and absolute home/shell paths. A malformed
 * entry fails the lookup with EINVAL instead of being skipped: a damaged identity
 * database must not silently change who a name or uid maps to.
 *
 * The returned pointers refer to static storage shared by all lookups in this file,
 * so the next lookup invalidates the previous result. Slopinux is single-threaded
 * (D-045).
 */

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <shadow.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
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

static char *file_data;
static size_t file_size;
static struct passwd pw_entry;
static struct group gr_entry;
static char *gr_members[USERDB_MAX_MEMBERS + 1];
static struct spwd sp_entry;

/* Read the whole file into file_data, NUL-terminated. At most USERDB_MAX_FILE bytes. */
static int load_file(const char *path)
{
    int fd;
    char *data = NULL;
    size_t cap = 0;
    size_t size = 0;
    int saved;

    free(file_data);
    file_data = NULL;
    file_size = 0;

    if (path == NULL) {
        errno = EINVAL;
        return -1;
    }

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;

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
    file_data = data;
    file_size = size;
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
static int next_line(char **cursor, char **line)
{
    char *start = *cursor;
    char *end;
    size_t length;

    if (start == NULL || start >= file_data + file_size)
        return 0;

    end = memchr(start, '\n', (size_t)(file_data + file_size - start));
    if (end != NULL) {
        length = (size_t)(end - start);
        *cursor = end + 1;
    } else {
        length = (size_t)(file_data + file_size - start);
        *cursor = file_data + file_size;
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

    if (length == 0 || length > USERDB_NAME_MAX || name[0] == '-')
        return 0;
    for (i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];

        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

/* A home or shell field is empty or absolute. */
static int valid_path(const char *path)
{
    return path[0] == '\0' || path[0] == '/';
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

struct passwd *slop_getpwnam_file(const char *path, const char *name)
{
    char *cursor;
    char *line;

    if (name == NULL || name[0] == '\0') {
        errno = EINVAL;
        return NULL;
    }
    if (load_file(path) != 0)
        return NULL;

    cursor = file_data;
    for (;;) {
        int status = next_line(&cursor, &line);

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
        if (strcmp(pw_entry.pw_name, name) == 0)
            return &pw_entry;
    }
    errno = ENOENT;
    return NULL;
}

struct passwd *slop_getpwuid_file(const char *path, uid_t uid)
{
    char *cursor;
    char *line;

    if (load_file(path) != 0)
        return NULL;

    cursor = file_data;
    for (;;) {
        int status = next_line(&cursor, &line);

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
        if (pw_entry.pw_uid == uid)
            return &pw_entry;
    }
    errno = ENOENT;
    return NULL;
}

struct group *slop_getgrnam_file(const char *path, const char *name)
{
    char *cursor;
    char *line;

    if (name == NULL || name[0] == '\0') {
        errno = EINVAL;
        return NULL;
    }
    if (load_file(path) != 0)
        return NULL;

    cursor = file_data;
    for (;;) {
        int status = next_line(&cursor, &line);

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
        if (strcmp(gr_entry.gr_name, name) == 0)
            return &gr_entry;
    }
    errno = ENOENT;
    return NULL;
}

struct group *slop_getgrgid_file(const char *path, gid_t gid)
{
    char *cursor;
    char *line;

    if (load_file(path) != 0)
        return NULL;

    cursor = file_data;
    for (;;) {
        int status = next_line(&cursor, &line);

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
        if (gr_entry.gr_gid == gid)
            return &gr_entry;
    }
    errno = ENOENT;
    return NULL;
}

int slop_getgrouplist_file(const char *path, const char *user, gid_t base,
                           gid_t *list, int max)
{
    char *cursor;
    char *line;
    int count = 0;

    if (user == NULL || user[0] == '\0' || list == NULL || max <= 0) {
        errno = EINVAL;
        return -1;
    }
    if (load_file(path) != 0)
        return -1;

    list[count++] = base;
    cursor = file_data;
    for (;;) {
        int status = next_line(&cursor, &line);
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
            if (strcmp(gr_entry.gr_mem[i], user) == 0) {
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

struct spwd *slop_getspnam_file(const char *path, const char *name)
{
    char *cursor;
    char *line;

    if (name == NULL || name[0] == '\0') {
        errno = EINVAL;
        return NULL;
    }
    if (load_file(path) != 0)
        return NULL;

    cursor = file_data;
    for (;;) {
        int status = next_line(&cursor, &line);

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
        if (strcmp(sp_entry.sp_namp, name) == 0)
            return &sp_entry;
    }
    errno = ENOENT;
    return NULL;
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

int initgroups(const char *user, gid_t group)
{
    gid_t list[USERDB_MAX_GROUPS];
    int count;

    if (user == NULL || user[0] == '\0') {
        errno = EINVAL;
        return -1;
    }
    count = slop_getgrouplist_file("/etc/group", user, group, list,
                                   USERDB_MAX_GROUPS);
    if (count < 0) {
        if (errno != ENOENT)
            return -1;
        list[0] = group;
        count = 1;
    }
    return setgroups((size_t)count, list);
}
