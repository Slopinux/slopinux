/*
 * Filesystem commands for slopbox (Stage 4, D-021).
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "common.h"

extern char **environ;

static void sort_names(char **names, size_t count)
{
    for (size_t i = 1; i < count; i++) {
        char *current = names[i];
        size_t j = i;

        while (j > 0 && strcmp(names[j - 1], current) > 0) {
            names[j] = names[j - 1];
            j--;
        }
        names[j] = current;
    }
}

/* GCC's analyzer cannot follow pointers stored in a reallocated array. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wanalyzer-malloc-leak"
static char **collect_names(const char *directory, int all, size_t *count)
{
    DIR *dir = opendir(directory);
    struct dirent *entry;
    char **names = NULL;
    size_t used = 0;

    if (dir == NULL)
        return NULL;
    while ((entry = readdir(dir)) != NULL) {
        char **grown;

        if (!all && entry->d_name[0] == '.')
            continue;
        grown = realloc(names, (used + 1) * sizeof *names);
        if (grown == NULL) {
            (void)closedir(dir);
            for (size_t i = 0; i < used; i++)
                free(names[i]);
            free(names);
            errno = ENOMEM;
            return NULL;
        }
        names = grown;
        names[used] = strdup(entry->d_name);
        if (names[used] == NULL) {
            (void)closedir(dir);
            for (size_t i = 0; i < used; i++)
                free(names[i]);
            free(names);
            errno = ENOMEM;
            return NULL;
        }
        used++;
    }
    (void)closedir(dir);
    if (used > 1)
        sort_names(names, used);
    *count = used;
    return names;
}
#pragma GCC diagnostic pop

static void free_names(char **names, size_t count)
{
    for (size_t i = 0; i < count; i++)
        free(names[i]);
    free(names);
}

static int print_long(const char *path, const char *name)
{
    struct stat st;
    char mode[11];
    char when[32];
    char target[4096];
    ssize_t target_length = -1;
    struct tm tm;
    FILE *out = stdout;

    if (lstat(path, &st) != 0) {
        box_perror(path);
        return -1;
    }
    if (S_ISLNK(st.st_mode)) {
        target_length = readlink(path, target, sizeof target - 1);
        if (target_length < 0) {
            box_perror(path);
            return -1;
        }
        target[target_length] = '\0';
    }
    box_mode_string(st.st_mode, mode);
    if (localtime_r(&st.st_mtime, &tm) == NULL ||
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", &tm) == 0)
        (void)snprintf(when, sizeof when, "?");
    (void)fprintf(out, "%s %3lu %5u %5u %10lld %s %s", mode,
                  (unsigned long)st.st_nlink, (unsigned int)st.st_uid,
                  (unsigned int)st.st_gid, (long long)st.st_size, when, name);
    if (target_length >= 0)
        (void)fprintf(out, " -> %s", target);
    (void)fputc('\n', out);
    return 0;
}

static int list_directory(const char *path, int all, int long_format,
                          int show_header)
{
    char **names;
    size_t count;
    int result = 0;

    names = collect_names(path, all, &count);
    if (names == NULL) {
        box_perror(path);
        return 1;
    }
    if (show_header)
        (void)fprintf(stdout, "%s:\n", path);
    for (size_t i = 0; i < count; i++) {
        char *child = box_path_join(path, names[i]);

        if (child == NULL) {
            box_error("out of memory");
            result = 1;
            break;
        }
        if (long_format) {
            if (print_long(child, names[i]) != 0)
                result = 1;
        } else {
            (void)puts(names[i]);
        }
        free(child);
    }
    free_names(names, count);
    return result;
}

int cmd_ls(int argc, char **argv)
{
    int all = 0;
    int long_format = 0;
    int directory_only = 0;
    int first = 1;
    int result = 0;
    int paths;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--") == 0) {
            first = i + 1;
            break;
        }
        if (argv[i][0] != '-' || argv[i][1] == '\0')
            break;
        for (const char *p = argv[i] + 1; *p != '\0'; p++) {
            if (*p == 'a')
                all = 1;
            else if (*p == 'l')
                long_format = 1;
            else if (*p == 'd')
                directory_only = 1;
            else if (*p == '1')
                ;
            else
                return box_usage("[-a] [-1] [-d] [-l] [PATH...]");
        }
        first = i + 1;
    }
    paths = argc - first;
    if (paths == 0) {
        static char *dot[] = { (char *)"." };

        argv = dot;
        argc = 1;
        first = 0;
        paths = 1;
    }
    for (int i = first; i < argc; i++) {
        struct stat st;
        const char *path = argv[i];

        if (lstat(path, &st) != 0) {
            box_perror(path);
            result = 1;
            continue;
        }
        if (S_ISDIR(st.st_mode) && !directory_only) {
            int status = list_directory(path, all, long_format, paths > 1);

            if (status != 0)
                result = 1;
        } else if (long_format) {
            if (print_long(path, path) != 0)
                result = 1;
        } else {
            (void)puts(path);
        }
    }
    return result;
}

/* Returns 1 when the directory was created, 0 when it already existed. */
static int make_one(const char *path, mode_t mode, int explicit_mode)
{
    if (mkdir(path, 0777) == 0) {
        if (explicit_mode && chmod(path, mode) != 0) {
            box_perror(path);
            return -1;
        }
        return 1;
    }
    if (errno == EEXIST) {
        struct stat st;

        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
            return 0;
        box_error("%s: exists and is not a directory", path);
        return -1;
    }
    box_perror(path);
    return -1;
}

static int make_parents(const char *path, mode_t mode, int explicit_mode)
{
    char *copy = strdup(path);
    char *p;
    int result = 0;

    if (copy == NULL) {
        box_error("out of memory");
        return -1;
    }
    for (p = copy + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (make_one(copy, 0, 0) < 0) {
                result = -1;
                break;
            }
            *p = '/';
        }
    }
    if (result == 0 && make_one(copy, mode, explicit_mode) < 0)
        result = -1;
    free(copy);
    return result;
}

int cmd_mkdir(int argc, char **argv)
{
    int parents = 0;
    int explicit_mode = 0;
    mode_t mode = 0777;
    int first = 1;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "-p") == 0) {
            parents = 1;
        } else if (strcmp(argv[first], "-m") == 0) {
            unsigned int parsed;

            if (++first >= argc || box_parse_octal(argv[first], &parsed) != 0)
                return box_usage("[-p] [-m MODE] DIR...");
            mode = (mode_t)parsed;
            explicit_mode = 1;
        } else {
            return box_usage("[-p] [-m MODE] DIR...");
        }
        first++;
    }
    if (first >= argc)
        return box_usage("[-p] [-m MODE] DIR...");
    for (int i = first; i < argc; i++) {
        if (parents) {
            if (make_parents(argv[i], mode, explicit_mode) != 0)
                result = 1;
        } else if (mkdir(argv[i], 0777) != 0) {
            box_perror(argv[i]);
            result = 1;
        } else if (explicit_mode && chmod(argv[i], mode) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}

int cmd_rmdir(int argc, char **argv)
{
    int result = 0;

    if (argc < 2)
        return box_usage("DIR...");
    for (int i = 1; i < argc; i++) {
        if (rmdir(argv[i]) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}

static int safe_removal(const char *path)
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

int cmd_rm(int argc, char **argv)
{
    int force = 0;
    int recursive = 0;
    int first = 1;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "--") == 0) {
            first++;
            break;
        }
        for (const char *p = argv[first] + 1; *p != '\0'; p++) {
            if (*p == 'f')
                force = 1;
            else if (*p == 'r' || *p == 'R')
                recursive = 1;
            else
                return box_usage("[-f] [-r] PATH...");
        }
        first++;
    }
    if (first >= argc)
        return box_usage("[-f] [-r] PATH...");
    for (int i = first; i < argc; i++) {
        if (safe_removal(argv[i]) != 0) {
            result = 1;
            continue;
        }
        if (recursive) {
            if (box_remove_tree(argv[i], force) != 0)
                result = 1;
        } else {
            struct stat st;

            if (lstat(argv[i], &st) != 0) {
                if (!(force && errno == ENOENT)) {
                    box_perror(argv[i]);
                    result = 1;
                }
            } else if (S_ISDIR(st.st_mode)) {
                box_error("%s: is a directory (use -r)", argv[i]);
                result = 1;
            } else if (unlink(argv[i]) != 0) {
                if (!(force && errno == ENOENT)) {
                    box_perror(argv[i]);
                    result = 1;
                }
            }
        }
    }
    return result;
}

/* The final path component of SOURCE, with trailing slashes removed. */
static char *source_name(const char *source)
{
    size_t end = strlen(source);
    size_t start;
    size_t length;
    char *name;

    while (end > 1 && source[end - 1] == '/')
        end--;
    start = end;
    while (start > 0 && source[start - 1] != '/')
        start--;
    length = end - start;
    if (length == 0) {
        errno = EINVAL;
        return NULL;
    }
    name = malloc(length + 1);
    if (name == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    memcpy(name, source + start, length);
    name[length] = '\0';
    return name;
}

int cmd_cp(int argc, char **argv)
{
    int preserve = 0;
    int first = 1;
    const char *source;
    const char *destination;
    char *target;
    struct stat st;
    int result;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        if (strcmp(argv[first], "-p") == 0) {
            preserve = 1;
        } else {
            return box_usage("[-p] SOURCE DEST");
        }
        first++;
    }
    if (argc - first != 2)
        return box_usage("[-p] SOURCE DEST");
    source = argv[first];
    destination = argv[first + 1];
    if (stat(destination, &st) == 0 && S_ISDIR(st.st_mode)) {
        char *name = source_name(source);

        if (name == NULL) {
            if (errno == ENOMEM)
                box_error("out of memory");
            else
                box_error("%s: cannot determine the file name", source);
            return 1;
        }
        target = box_path_join(destination, name);
        free(name);
        if (target == NULL) {
            box_error("out of memory");
            return 1;
        }
    } else {
        target = strdup(destination);
        if (target == NULL) {
            box_error("out of memory");
            return 1;
        }
    }
    result = box_copy_file(source, target, preserve);
    free(target);
    return result == 0 ? 0 : 1;
}

int cmd_mv(int argc, char **argv)
{
    struct stat st;
    char *target;
    int result;

    if (argc != 3)
        return box_usage("SOURCE DEST");
    target = NULL;
    if (stat(argv[2], &st) == 0 && S_ISDIR(st.st_mode)) {
        char *name = source_name(argv[1]);

        if (name == NULL) {
            if (errno == ENOMEM)
                box_error("out of memory");
            else
                box_error("%s: cannot determine the file name", argv[1]);
            return 1;
        }
        target = box_path_join(argv[2], name);
        free(name);
        if (target == NULL) {
            box_error("out of memory");
            return 1;
        }
    }
    result = rename(argv[1], target == NULL ? argv[2] : target);
    if (result != 0) {
        box_perror(argv[1]);
        free(target);
        return 1;
    }
    free(target);
    return 0;
}

int cmd_ln(int argc, char **argv)
{
    int symbolic = 0;
    int force = 0;
    int first = 1;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        for (const char *p = argv[first] + 1; *p != '\0'; p++) {
            if (*p == 's')
                symbolic = 1;
            else if (*p == 'f')
                force = 1;
            else
                return box_usage("[-s] [-f] TARGET LINK");
        }
        first++;
    }
    if (argc - first != 2)
        return box_usage("[-s] [-f] TARGET LINK");
    if (force && unlink(argv[first + 1]) != 0 && errno != ENOENT) {
        box_perror(argv[first + 1]);
        return 1;
    }
    if (symbolic) {
        if (symlink(argv[first], argv[first + 1]) != 0) {
            box_perror(argv[first + 1]);
            return 1;
        }
    } else if (link(argv[first], argv[first + 1]) != 0) {
        box_perror(argv[first + 1]);
        return 1;
    }
    return 0;
}

int cmd_readlink(int argc, char **argv)
{
    size_t capacity = 256;
    char *buffer;
    ssize_t length;

    if (argc != 2)
        return box_usage("PATH");
    buffer = malloc(capacity);
    if (buffer == NULL) {
        box_error("out of memory");
        return 1;
    }
    for (;;) {
        length = readlink(argv[1], buffer, capacity - 1);
        if (length < 0) {
            box_perror(argv[1]);
            free(buffer);
            return 1;
        }
        if ((size_t)length + 1 < capacity) {
            buffer[length] = '\0';
            (void)puts(buffer);
            free(buffer);
            return 0;
        }
        {
            char *grown;

            if (capacity > (size_t)-1 / 2) {
                free(buffer);
                box_error("out of memory");
                return 1;
            }
            capacity *= 2;
            grown = realloc(buffer, capacity);
            if (grown == NULL) {
                free(buffer);
                box_error("out of memory");
                return 1;
            }
            buffer = grown;
        }
    }
}

int cmd_stat(int argc, char **argv)
{
    int result = 0;

    if (argc < 2)
        return box_usage("PATH...");
    for (int i = 1; i < argc; i++) {
        struct stat st;
        char mode[11];

        if (stat(argv[i], &st) != 0) {
            box_perror(argv[i]);
            result = 1;
            continue;
        }
        box_mode_string(st.st_mode, mode);
        (void)fprintf(stdout, "  File: %s\n", argv[i]);
        (void)fprintf(stdout, "  Size: %lld\n", (long long)st.st_size);
        (void)fprintf(stdout, "  Mode: (%04o) %s\n",
                      (unsigned int)(st.st_mode & 07777), mode);
        (void)fprintf(stdout, "  Links: %lu\n", (unsigned long)st.st_nlink);
        (void)fprintf(stdout, "  Uid: %u Gid: %u\n",
                      (unsigned int)st.st_uid, (unsigned int)st.st_gid);
        (void)fprintf(stdout, "  Device: %lu Inode: %lu\n",
                      (unsigned long)st.st_dev, (unsigned long)st.st_ino);
    }
    return result;
}

int cmd_touch(int argc, char **argv)
{
    int no_create = 0;
    int set_atime = 0;
    int set_mtime = 0;
    int first = 1;
    int result = 0;

    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        for (const char *p = argv[first] + 1; *p != '\0'; p++) {
            if (*p == 'c')
                no_create = 1;
            else if (*p == 'a')
                set_atime = 1;
            else if (*p == 'm')
                set_mtime = 1;
            else
                return box_usage("[-a] [-c] [-m] FILE...");
        }
        first++;
    }
    if (first >= argc)
        return box_usage("[-a] [-c] [-m] FILE...");
    if (!set_atime && !set_mtime) {
        set_atime = 1;
        set_mtime = 1;
    }
    for (int i = first; i < argc; i++) {
        struct stat st;
        struct timespec times[2];
        struct timespec now;

        if (stat(argv[i], &st) != 0) {
            int fd;

            if (no_create && errno == ENOENT)
                continue;
            if (errno != ENOENT) {
                box_perror(argv[i]);
                result = 1;
                continue;
            }
            fd = open(argv[i], O_WRONLY | O_CREAT | O_CLOEXEC, 0666);
            if (fd < 0) {
                box_perror(argv[i]);
                result = 1;
                continue;
            }
            if (close(fd) != 0) {
                box_perror(argv[i]);
                result = 1;
                continue;
            }
        }
        if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
            box_perror("clock_gettime");
            result = 1;
            continue;
        }
        times[0].tv_sec = 0;
        times[0].tv_nsec = UTIME_OMIT;
        times[1].tv_sec = 0;
        times[1].tv_nsec = UTIME_OMIT;
        if (set_atime)
            times[0] = now;
        if (set_mtime)
            times[1] = now;
        if (utimensat(AT_FDCWD, argv[i], times, 0) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}

int cmd_chmod(int argc, char **argv)
{
    unsigned int mode;
    int result = 0;

    if (argc < 3)
        return box_usage("MODE FILE...");
    if (box_parse_octal(argv[1], &mode) != 0)
        return box_usage("MODE FILE...");
    for (int i = 2; i < argc; i++) {
        if (chmod(argv[i], (mode_t)mode) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}

int cmd_chown(int argc, char **argv)
{
    uid_t uid;
    gid_t gid;
    int result = 0;

    if (argc < 3 || box_parse_owner(argv[1], &uid, &gid) != 0)
        return box_usage("OWNER[:GROUP] FILE...");
    for (int i = 2; i < argc; i++) {
        if (chown(argv[i], uid, gid) != 0) {
            box_perror(argv[i]);
            result = 1;
        }
    }
    return result;
}

int cmd_pwd(int argc, char **argv)
{
    size_t capacity = 256;
    char *buffer;

    (void)argv;
    if (argc != 1)
        return box_usage("");
    buffer = malloc(capacity);
    if (buffer == NULL) {
        box_error("out of memory");
        return 1;
    }
    for (;;) {
        if (getcwd(buffer, capacity) != NULL) {
            (void)puts(buffer);
            free(buffer);
            return 0;
        }
        if (errno != ERANGE) {
            box_perror("getcwd");
            free(buffer);
            return 1;
        }
        {
            char *grown;

            if (capacity > (size_t)-1 / 2) {
                free(buffer);
                box_error("out of memory");
                return 1;
            }
            capacity *= 2;
            grown = realloc(buffer, capacity);
            if (grown == NULL) {
                free(buffer);
                box_error("out of memory");
                return 1;
            }
            buffer = grown;
        }
    }
}
