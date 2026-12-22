/*
 * Shared helpers for the slopbox commands: diagnostics, numeric parsing, paths and
 * small filesystem operations. Nothing here uses a shell.
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"

const char *box_progname = "slopbox";

/* A command and the final stdout check can observe the same failed write.
 * Each slopbox process dispatches exactly one command. */
void box_write_error(void)
{
    static int reported;

    if (!reported) {
        reported = 1;
        box_error("write error");
    }
}

void box_error(const char *format, ...)
{
    va_list ap;

    (void)fprintf(stderr, "%s: ", box_progname);
    va_start(ap, format);
    (void)vfprintf(stderr, format, ap);
    va_end(ap);
    (void)fputc('\n', stderr);
}

void box_perror(const char *path)
{
    (void)fprintf(stderr, "%s: %s: %s\n", box_progname, path, strerror(errno));
}

int box_usage(const char *usage)
{
    (void)fprintf(stderr, "usage: %s %s\n", box_progname, usage);
    return 2;
}

int box_parse_uint(const char *text, unsigned int *value)
{
    unsigned long long number = 0;

    if (text == NULL || *text == '\0')
        return -1;
    while (*text != '\0') {
        unsigned int digit;

        if (*text < '0' || *text > '9')
            return -1;
        digit = (unsigned int)(*text - '0');
        if (number > (0xffffffffULL - digit) / 10ULL)
            return -1;
        number = number * 10ULL + digit;
        text++;
    }
    *value = (unsigned int)number;
    return 0;
}

int box_parse_octal(const char *text, unsigned int *value)
{
    unsigned long long number = 0;
    int any = 0;

    if (text == NULL || *text == '\0')
        return -1;
    while (*text != '\0') {
        unsigned int digit;

        if (*text < '0' || *text > '7')
            return -1;
        digit = (unsigned int)(*text - '0');
        if (number > (0xffffffffULL - digit) / 8ULL)
            return -1;
        number = number * 8ULL + digit;
        any = 1;
        text++;
    }
    if (!any)
        return -1;
    *value = (unsigned int)number;
    return 0;
}

int box_parse_number(const char *text, long long *value)
{
    const unsigned long long max = ~0ULL >> 1;
    int negative = 0;
    unsigned long long number = 0;
    unsigned int base = 10;
    int any = 0;

    if (text == NULL || *text == '\0') {
        errno = EINVAL;
        return -1;
    }
    if (*text == '+' || *text == '-') {
        negative = *text == '-';
        text++;
    }
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        text += 2;
    }
    while (*text != '\0') {
        unsigned int digit;

        if (*text >= '0' && *text <= '9')
            digit = (unsigned int)(*text - '0');
        else if (base == 16 && *text >= 'a' && *text <= 'f')
            digit = (unsigned int)(*text - 'a' + 10);
        else if (base == 16 && *text >= 'A' && *text <= 'F')
            digit = (unsigned int)(*text - 'A' + 10);
        else {
            errno = EINVAL;
            return -1;
        }
        if (digit >= base) {
            errno = EINVAL;
            return -1;
        }
        if (number > (0xffffffffffffffffULL - digit) / base) {
            errno = ERANGE;
            return -1;
        }
        number = number * base + digit;
        any = 1;
        text++;
    }
    if (!any) {
        errno = EINVAL;
        return -1;
    }
    if (negative) {
        if (number > max + 1ULL) {
            errno = ERANGE;
            return -1;
        }
        *value = number == max + 1ULL ? (-(long long)max) - 1 :
                                        -(long long)number;
    } else {
        if (number > max) {
            errno = ERANGE;
            return -1;
        }
        *value = (long long)number;
    }
    return 0;
}

int box_parse_owner(const char *text, uid_t *uid, gid_t *gid)
{
    char copy[128];
    char *colon;
    unsigned int owner;
    unsigned int group = (unsigned int)-1;
    size_t length = strlen(text);

    if (length >= sizeof copy)
        return -1;
    (void)strcpy(copy, text);
    colon = strchr(copy, ':');
    if (colon != NULL) {
        *colon = '\0';
        if (colon[1] != '\0' && box_parse_uint(colon + 1, &group) != 0)
            return -1;
    }
    if (copy[0] == '\0')
        owner = (unsigned int)-1;
    else if (box_parse_uint(copy, &owner) != 0)
        return -1;
    *uid = (uid_t)owner;
    *gid = (gid_t)group;
    return 0;
}

FILE *box_open_input(const char *path, int *close_it)
{
    if (strcmp(path, "-") == 0) {
        *close_it = 0;
        return stdin;
    }
    *close_it = 1;
    return fopen(path, "rb");
}

char *box_path_join(const char *directory, const char *name)
{
    size_t dir_len = strlen(directory);
    size_t name_len = strlen(name);
    int slash = dir_len != 0 && directory[dir_len - 1] != '/';
    char *path;

    if (name_len > (size_t)-1 - dir_len - 2)
        return NULL;
    path = malloc(dir_len + (size_t)slash + name_len + 1);
    if (path == NULL)
        return NULL;
    memcpy(path, directory, dir_len);
    if (slash)
        path[dir_len++] = '/';
    memcpy(path + dir_len, name, name_len + 1);
    return path;
}

const char *box_basename(const char *path)
{
    const char *slash = strrchr(path, '/');

    return slash == NULL ? path : slash + 1;
}

int box_is_dot(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

/* Shell-style matching with `*` and `?`; brackets are literal. */
int box_glob_match(const char *pattern, const char *text)
{
    const char *star = NULL;
    const char *retry = NULL;

    while (*text != '\0') {
        if (*pattern == '?' || (*pattern != '*' && *pattern == *text)) {
            pattern++;
            text++;
        } else if (*pattern == '*') {
            star = pattern++;
            retry = text;
        } else if (star != NULL) {
            pattern = star + 1;
            text = ++retry;
        } else {
            return 0;
        }
    }
    while (*pattern == '*')
        pattern++;
    return *pattern == '\0';
}

void box_mode_string(mode_t mode, char result[11])
{
    static const char *const rwx = "rwxrwxrwx";
    int i;

    result[0] = S_ISDIR(mode) ? 'd' :
                S_ISLNK(mode) ? 'l' :
                S_ISCHR(mode) ? 'c' :
                S_ISBLK(mode) ? 'b' :
                S_ISFIFO(mode) ? 'p' :
                S_ISSOCK(mode) ? 's' : '-';
    for (i = 0; i < 9; i++)
        result[i + 1] = (mode & (1U << (8 - i))) ? rwx[i] : '-';
    result[10] = '\0';
}

int box_read_all(FILE *stream, char **data, size_t *length)
{
    size_t capacity = 4096;
    size_t used = 0;
    char *buffer = malloc(capacity);

    if (buffer == NULL) {
        errno = ENOMEM;
        return -1;
    }
    for (;;) {
        size_t got;

        if (used == capacity) {
            char *grown;

            if (capacity > (size_t)-1 / 2) {
                free(buffer);
                errno = ENOMEM;
                return -1;
            }
            capacity *= 2;
            grown = realloc(buffer, capacity);
            if (grown == NULL) {
                free(buffer);
                errno = ENOMEM;
                return -1;
            }
            buffer = grown;
        }
        got = fread(buffer + used, 1, capacity - used, stream);
        used += got;
        if (got == 0)
            break;
    }
    if (ferror(stream)) {
        free(buffer);
        return -1;
    }
    *data = buffer;
    *length = used;
    return 0;
}

int box_safe_removal(const char *path)
{
    size_t end = strlen(path);
    size_t start;
    size_t name_length;

    while (end > 1 && path[end - 1] == '/')
        end--;
    if (end == 1 && path[0] == '/') {
        box_error("refusing to remove '%s'", path);
        return -1;
    }
    start = end;
    while (start > 0 && path[start - 1] != '/')
        start--;
    name_length = end - start;
    if ((name_length == 1 && path[start] == '.') ||
        (name_length == 2 && path[start] == '.' && path[start + 1] == '.')) {
        box_error("refusing to remove '%s'", path);
        return -1;
    }
    return 0;
}

/* Resolve each child only inside its open parent. Neither a rename nor
 * replacing a directory with a symlink can redirect the next lookup. */
static int remove_at(int parent, const char *path, int force, int require_dir)
{
    struct stat st;

    if (fstatat(parent, path, &st, AT_SYMLINK_NOFOLLOW) != 0) {
        if (force && errno == ENOENT)
            return 0;
        box_perror(path);
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        int fd = openat(parent, path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        DIR *dir;
        struct dirent *entry;
        struct stat opened;

        if (fd < 0 || fstat(fd, &opened) != 0) {
            box_perror(path);
            if (fd >= 0)
                (void)close(fd);
            return -1;
        }
        if (opened.st_dev != st.st_dev || opened.st_ino != st.st_ino) {
            box_error("%s: directory changed", path);
            (void)close(fd);
            return -1;
        }
        dir = fdopendir(fd);
        if (dir == NULL) {
            box_perror(path);
            (void)close(fd);
            return -1;
        }
        for (;;) {
            errno = 0;
            entry = readdir(dir);
            if (entry == NULL)
                break;
            if (!box_is_dot(entry->d_name) &&
                remove_at(fd, entry->d_name, force, 0) != 0) {
                (void)closedir(dir);
                return -1;
            }
        }
        if (errno != 0) {
            box_perror(path);
            (void)closedir(dir);
            return -1;
        }
        if (closedir(dir) != 0) {
            box_perror(path);
            return -1;
        }
    } else if (require_dir) {
        box_error("%s: not a directory", path);
        return -1;
    }
    if (unlinkat(parent, path, S_ISDIR(st.st_mode) ? AT_REMOVEDIR : 0) != 0) {
        if (!(force && errno == ENOENT)) {
            box_perror(path);
            return -1;
        }
    }
    return 0;
}

int box_remove_tree(const char *path, int force)
{
    size_t n = strlen(path);
    char *copy = strdup(path);
    char *base;
    int parent = AT_FDCWD, result;

    if (copy == NULL) {
        box_perror(path);
        return -1;
    }
    while (n > 1 && copy[n - 1] == '/')
        copy[--n] = '\0';
    base = strrchr(copy, '/');
    if (base != NULL) {
        *base++ = '\0';
        parent = open(*copy ? copy : "/", O_PATH | O_DIRECTORY | O_CLOEXEC);
        if (parent < 0) {
            int missing = force && errno == ENOENT;
            if (!missing)
                box_perror(path);
            free(copy);
            return missing ? 0 : -1;
        }
    } else {
        base = copy;
    }
    result = remove_at(parent, base, force, path[n] == '/');
    free(copy);
    if (parent != AT_FDCWD && close(parent) != 0) {
        box_perror(path);
        return -1;
    }
    return result;
}

int box_copy_file(const char *source, const char *destination, int preserve)
{
    struct stat src;
    struct stat dst;
    char buffer[8192];
    int input = -1;
    int output = -1;
    int parent = -1;
    const char *leaf = destination;
    int result = -1;

    input = open(source, O_RDONLY | O_CLOEXEC);
    if (input < 0) {
        box_perror(source);
        return -1;
    }
    if (fstat(input, &src) != 0) {
        box_perror(source);
        goto done;
    }
    if (!S_ISREG(src.st_mode)) {
        box_error("%s: not a regular file", source);
        goto done;
    }
    /* Existing files retain their inode. For a new name, pin the directory
     * and publish only the completed inode. Never unlink a path on error. */
    output = open(destination, O_WRONLY | O_CLOEXEC | O_NONBLOCK);
    if (output < 0 && errno == ENOENT) {
        const char *slash = strrchr(destination, '/');
        char *dir = strdup(slash ? destination : ".");
        if (dir == NULL) {
            box_perror(destination);
            goto done;
        }
        if (slash != NULL) {
            dir[slash - destination + 1] = '\0';
            leaf = slash + 1;
        }
        parent = open(dir, O_PATH | O_DIRECTORY | O_CLOEXEC);
        free(dir);
        if (parent < 0) {
            box_perror(destination);
            goto done;
        }
        output = openat(parent, ".", O_WRONLY | O_TMPFILE | O_CLOEXEC,
                        preserve ? 0600 : 0666);
    }
    if (output < 0 || fstat(output, &dst) != 0) {
        box_perror(destination);
        goto done;
    }
    if (!S_ISREG(dst.st_mode)) {
        box_error("%s: not a regular file", destination);
        goto done;
    }
    if (dst.st_dev == src.st_dev && dst.st_ino == src.st_ino) {
        box_error("%s and %s are the same file", source, destination);
        goto done;
    }
    if (((dst.st_mode & 06000) && fchmod(output, dst.st_mode & 01777) != 0) ||
        ftruncate(output, 0) != 0) {
        box_perror(destination);
        goto done;
    }
    {
        ssize_t got;

        while ((got = read(input, buffer, sizeof buffer)) > 0) {
            ssize_t written = 0;

            while (written < got) {
                ssize_t n = write(output, buffer + written,
                                  (size_t)(got - written));

                if (n < 0) {
                    if (errno == EINTR)
                        continue;
                    box_perror(destination);
                    goto done;
                }
                if (n == 0) {
                    box_error("%s: short write", destination);
                    goto done;
                }
                written += n;
            }
        }
        if (got < 0) {
            box_perror(source);
            goto done;
        }
    }
    /* cp does not preserve ownership, so never transfer set-ID bits. */
    if (preserve && fchmod(output, src.st_mode & 01777) != 0) {
        box_perror(destination);
        goto done;
    }
    result = 0;
done:
    if (input >= 0 && close(input) != 0) {
        box_perror(source);
        result = -1;
    }
    if (result == 0 && parent >= 0 && linkat(output, "", parent, leaf, AT_EMPTY_PATH) != 0) {
        box_perror(destination);
        result = -1;
    }
    if (output >= 0 && close(output) != 0) {
        box_perror(destination);
        result = -1;
    }
    if (parent >= 0 && close(parent) != 0) {
        box_perror(destination);
        result = -1;
    }
    return result;
}
